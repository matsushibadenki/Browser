/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::decoder_error::{DecoderError, DecoderErrorOr};

pub const MAX_CLEAR_KEY_SESSIONS: usize = 32;
pub const MAX_CLEAR_KEYS_PER_SESSION: usize = 128;
pub const CLEAR_KEY_ENTRY_BYTES: usize = 32; // 16-byte key ID and 16-byte AES key
pub const MAX_CLEAR_KEY_SET_BYTES: usize = MAX_CLEAR_KEY_SESSIONS * MAX_CLEAR_KEYS_PER_SESSION * CLEAR_KEY_ENTRY_BYTES;

/// A CENC subsample in media byte order. Without a subsample table, the scheme applies to the whole sample.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Subsample {
    pub clear_bytes: u16,
    pub encrypted_bytes: u32,
}

/// The information an authorized CDM needs beside a CENC sample. This never contains a content key.
#[derive(Debug, PartialEq, Eq)]
pub struct SampleEncryption {
    pub key_id: [u8; 16],
    pub cipher: SampleCipher,
    pub subsamples: Box<[Subsample]>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum InitializationVector {
    EightBytes([u8; 8]),
    SixteenBytes([u8; 16]),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SampleCipher {
    Cenc(InitializationVector),
    Cbcs { iv: [u8; 16], pattern: EncryptionPattern },
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct EncryptionPattern {
    pub crypt_blocks: u8,
    pub skip_blocks: u8,
}

impl SampleEncryption {
    pub(crate) fn validate_size(&self, data_size: usize) -> DecoderErrorOr<()> {
        if self.subsamples.is_empty() {
            return Ok(());
        }
        let described = self.subsamples.iter().try_fold(0u64, |size, sample| {
            size.checked_add(u64::from(sample.clear_bytes) + u64::from(sample.encrypted_bytes))
        });
        if described != Some(data_size as u64) {
            return Err(DecoderError::corrupted("CENC subsamples do not cover the coded sample"));
        }
        Ok(())
    }
}
