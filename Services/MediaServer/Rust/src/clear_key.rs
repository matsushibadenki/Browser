/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use libmedia_rust::coded_frame::{CodedFrame, EncryptedSample};
use libmedia_rust::decoder_error::{DecoderError, DecoderErrorOr, try_copy_bytes};
use libmedia_rust::decoder_try_alloc;
use libmedia_rust::sample_encryption::{CLEAR_KEY_ENTRY_BYTES, EncryptionPattern, InitializationVector, SampleCipher};
use std::collections::HashMap;
use std::sync::{Arc, RwLock};
use zeroize::Zeroizing;

pub(crate) type ContentKey = Zeroizing<[u8; 16]>;

/// One in-memory key set per playback session. A key ID in media only selects a key from this session.
#[derive(Default)]
pub(crate) struct ClearKeyStore(RwLock<HashMap<[u8; 16], Arc<ContentKey>>>);

impl ClearKeyStore {
    pub(crate) fn replace(&self, entries: &[u8]) {
        let keys = entries
            .chunks_exact(CLEAR_KEY_ENTRY_BYTES)
            .map(|entry| {
                let (id, key) = entry.split_at(16);
                (
                    id.try_into().unwrap(),
                    Arc::new(Zeroizing::new(key.try_into().unwrap())),
                )
            })
            .collect();
        *self.0.write().unwrap() = keys;
    }

    pub(crate) fn key(&self, id: &[u8; 16]) -> Option<Arc<ContentKey>> {
        self.0.read().unwrap().get(id).cloned()
    }
}

/// Decrypt only a validated CENC sample, using the key provided by the attached Clear Key session.
pub(crate) fn decrypt_sample(mut frame: CodedFrame, key: &ContentKey) -> DecoderErrorOr<CodedFrame> {
    let sample = frame.encrypted_sample().expect("the sample is encrypted");
    let plaintext = match sample.encryption.cipher {
        SampleCipher::Cenc(iv) => decrypt_cenc(sample, key, iv)?,
        SampleCipher::Cbcs { iv, pattern } => decrypt_cbcs(sample, key, &iv, pattern)?,
    };
    frame.replace_encrypted_payload(plaintext);
    Ok(frame)
}

fn decrypt_cenc(sample: &EncryptedSample, key: &ContentKey, iv: InitializationVector) -> DecoderErrorOr<Box<[u8]>> {
    let mut counter = [0; 16];
    match iv {
        InitializationVector::EightBytes(iv) => counter[..8].copy_from_slice(&iv),
        InitializationVector::SixteenBytes(iv) => counter = iv,
    }
    let decrypt = |ciphertext: &[u8]| {
        libcrypto_rust::aes_ctr_cipher(false, &key[..], ciphertext, &counter, 128)
            .map_err(|_| DecoderError::corrupted("Failed to decrypt the CENC sample"))
    };

    if sample.encryption.subsamples.is_empty() {
        return Ok(decrypt(&sample.ciphertext)?.into_boxed_slice());
    }

    // Only encrypted bytes advance the stream cipher. Concatenate those bytes before calling the cipher once.
    let mut cursor = 0;
    let mut ciphertext = Vec::new();
    for part in &sample.encryption.subsamples {
        cursor += usize::from(part.clear_bytes);
        let end = cursor + part.encrypted_bytes as usize;
        ciphertext.extend_from_slice(&sample.ciphertext[cursor..end]);
        cursor = end;
    }
    let decrypted = Zeroizing::new(decrypt(&ciphertext)?);
    let mut output = try_copy_bytes(&sample.ciphertext)?;
    let mut cursor = 0;
    let mut from = 0;
    for part in &sample.encryption.subsamples {
        cursor += usize::from(part.clear_bytes);
        let length = part.encrypted_bytes as usize;
        output[cursor..cursor + length].copy_from_slice(&decrypted[from..from + length]);
        cursor += length;
        from += length;
    }
    Ok(output)
}

fn decrypt_cbcs(
    sample: &EncryptedSample,
    key: &ContentKey,
    iv: &[u8; 16],
    pattern: EncryptionPattern,
) -> DecoderErrorOr<Box<[u8]>> {
    let mut output = try_copy_bytes(&sample.ciphertext)?;
    if sample.encryption.subsamples.is_empty() {
        decrypt_cbcs_region(&mut output, key, iv, pattern)?;
        return Ok(output);
    }
    let mut cursor = 0;
    for part in &sample.encryption.subsamples {
        cursor += usize::from(part.clear_bytes);
        let end = cursor + part.encrypted_bytes as usize;
        // Each subsample restarts the pattern and the AES-CBC chain from the sample IV.
        decrypt_cbcs_region(&mut output[cursor..end], key, iv, pattern)?;
        cursor = end;
    }
    Ok(output)
}

fn decrypt_cbcs_region(
    bytes: &mut [u8],
    key: &ContentKey,
    iv: &[u8; 16],
    pattern: EncryptionPattern,
) -> DecoderErrorOr<()> {
    const BLOCK_SIZE: usize = 16;
    let length = bytes.len() / BLOCK_SIZE * BLOCK_SIZE;
    if length == 0 {
        return Ok(());
    }
    // A trailing partial block stays clear. A zero skip count includes the unpatterned 0:0 case.
    let bytes = &mut bytes[..length];
    let decrypt = |ciphertext: &[u8]| {
        libcrypto_rust::aes_cbc_cipher_without_padding(false, &key[..], ciphertext, iv)
            .map(Zeroizing::new)
            .map_err(|_| DecoderError::corrupted("Failed to decrypt the CBCS sample"))
    };
    if pattern.skip_blocks == 0 {
        bytes.copy_from_slice(&decrypt(bytes)?);
        return Ok(());
    }

    let crypt_bytes = usize::from(pattern.crypt_blocks) * BLOCK_SIZE;
    if crypt_bytes == 0 {
        return Ok(());
    }
    let cycle_bytes = crypt_bytes + usize::from(pattern.skip_blocks) * BLOCK_SIZE;
    let selected = length / cycle_bytes * crypt_bytes + (length % cycle_bytes).min(crypt_bytes);
    let mut ciphertext = Vec::new();
    decoder_try_alloc!(ciphertext.try_reserve_exact(selected));
    // Skipped blocks stay clear and do not participate in the CBC chain.
    for cycle in bytes.chunks(cycle_bytes) {
        ciphertext.extend_from_slice(&cycle[..cycle.len().min(crypt_bytes)]);
    }
    let plaintext = decrypt(&ciphertext)?;
    for (cycle, decrypted) in bytes.chunks_mut(cycle_bytes).zip(plaintext.chunks(crypt_bytes)) {
        cycle[..decrypted.len()].copy_from_slice(decrypted);
    }
    Ok(())
}
