/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::decoder_error::{DecoderError, DecoderErrorOr};

/// A CENC subsample in media byte order. A sample without a subsample table is encrypted in full.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Subsample {
    pub clear_bytes: u16,
    pub encrypted_bytes: u32,
}

/// The information an authorized CDM needs beside a CENC sample. This never contains a content key.
#[derive(Debug, PartialEq, Eq)]
pub struct SampleEncryption {
    pub key_id: [u8; 16],
    pub initialization_vector: InitializationVector,
    pub subsamples: Box<[Subsample]>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum InitializationVector {
    EightBytes([u8; 8]),
    SixteenBytes([u8; 16]),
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
