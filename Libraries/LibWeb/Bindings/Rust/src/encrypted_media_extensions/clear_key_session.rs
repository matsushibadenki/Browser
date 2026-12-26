/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use base64::Engine;
use base64::engine::general_purpose::URL_SAFE_NO_PAD;
use libmedia_rust::containers::isobmff::pssh::{PsshError, common_system_key_ids};
use libmedia_rust::sample_encryption::MAX_CLEAR_KEYS_PER_SESSION;
use serde::Deserialize;
use zeroize::Zeroizing;

use super::media_key_session::{InitDataType, LicenseRequestError, TemporaryLicenseSession};
use super::media_key_status_map::KeyId;

const MAX_KEY_ID_BYTES: usize = 512;

// https://www.w3.org/TR/encrypted-media/#clear-key
#[derive(Default)]
pub(crate) struct ClearKeySession {
    keys: Vec<(KeyId, Zeroizing<Vec<u8>>)>,
}

#[derive(Deserialize)]
struct InitializationData<'a> {
    #[serde(borrow)]
    kids: Vec<&'a str>,
}

#[derive(Deserialize)]
struct License<'a> {
    #[serde(borrow)]
    keys: Vec<JsonWebKey<'a>>,
    #[serde(rename = "type")]
    session_type: Option<&'a str>,
}

#[derive(Deserialize)]
struct JsonWebKey<'a> {
    kid: &'a str,
    kty: &'a str,
    k: &'a str,
}

fn decode_key_id(encoded: &str) -> Result<KeyId, ()> {
    // CENC key IDs are 16-byte UUIDs, but the keyids initialization format also permits other IDs.
    let id = URL_SAFE_NO_PAD.decode(encoded).map_err(|_| ())?;
    if id.is_empty() || id.len() > MAX_KEY_ID_BYTES {
        return Err(());
    }
    Ok(KeyId(id))
}

impl TemporaryLicenseSession for ClearKeySession {
    fn license_request(&mut self, kind: InitDataType, data: &[u8]) -> Result<Vec<u8>, LicenseRequestError> {
        let ids = match kind {
            InitDataType::KeyIds => {
                let decoded: InitializationData<'_> =
                    serde_json::from_slice(data).map_err(|_| LicenseRequestError::Invalid)?;
                if decoded.kids.is_empty() || decoded.kids.len() > MAX_CLEAR_KEYS_PER_SESSION {
                    return Err(LicenseRequestError::Invalid);
                }
                let mut ids = Vec::new();
                for encoded in decoded.kids {
                    decode_key_id(encoded).map_err(|_| LicenseRequestError::Invalid)?;
                    if !ids.iter().any(|id| id == encoded) {
                        ids.push(encoded.to_owned());
                    }
                }
                ids
            }
            InitDataType::Cenc => {
                let keys = common_system_key_ids(data).map_err(|error| match error {
                    PsshError::Invalid => LicenseRequestError::Invalid,
                    PsshError::Unsupported => LicenseRequestError::Unsupported,
                })?;
                if keys.len() > MAX_CLEAR_KEYS_PER_SESSION {
                    return Err(LicenseRequestError::Invalid);
                }
                let mut ids = Vec::new();
                for key in keys {
                    let id = URL_SAFE_NO_PAD.encode(key);
                    if !ids.contains(&id) {
                        ids.push(id);
                    }
                }
                ids
            }
        };
        serde_json::to_vec(&serde_json::json!({ "kids": ids, "type": "temporary" }))
            .map_err(|_| LicenseRequestError::Invalid)
    }

    fn update_license(&mut self, response: &[u8]) -> Result<Vec<KeyId>, ()> {
        let license: License<'_> = serde_json::from_slice(response).map_err(|_| ())?;
        if license.keys.is_empty()
            || license.keys.len() > MAX_CLEAR_KEYS_PER_SESSION
            || license.session_type.is_some_and(|kind| kind != "temporary")
        {
            return Err(());
        }

        // Validate the entire response before changing the session. The JSON strings borrow the response buffer.
        let mut updates = Vec::<(KeyId, Zeroizing<Vec<u8>>)>::new();
        for entry in license.keys {
            if entry.kty != "oct" || entry.k.len() != 22 {
                return Err(());
            }
            let key_id = decode_key_id(entry.kid)?;
            if updates.iter().any(|(id, _)| *id == key_id) {
                return Err(());
            }
            let mut key = Zeroizing::new(Vec::with_capacity(16));
            URL_SAFE_NO_PAD.decode_vec(entry.k, &mut key).map_err(|_| ())?;
            if key.len() != 16 {
                return Err(());
            }
            updates.push((key_id, key));
        }
        let additional_keys = updates
            .iter()
            .filter(|(id, _)| !self.keys.iter().any(|(old_id, _)| old_id == id))
            .count();
        if self.keys.len() + additional_keys > MAX_CLEAR_KEYS_PER_SESSION {
            return Err(());
        }
        for (id, key) in updates {
            if let Some((_, old_key)) = self.keys.iter_mut().find(|(old_id, _)| *old_id == id) {
                *old_key = key;
            } else {
                self.keys.push((id, key));
            }
        }
        Ok(self.keys.iter().map(|(id, _)| id.clone()).collect())
    }

    fn for_each_cenc_key(&self, visit: &mut dyn FnMut([u8; 16], &[u8])) {
        for (id, key) in &self.keys {
            if let Ok(id) = id.0.as_slice().try_into() {
                visit(id, key);
            }
        }
    }

    fn clear_license(&mut self) {
        self.keys.clear();
    }
}
