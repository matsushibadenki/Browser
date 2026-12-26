/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::clear_key::decrypt_sample;
use ak::time::Duration;
use libmedia_rust::codec_id::CodecID;
use libmedia_rust::coded_frame::CodedFrame;
use libmedia_rust::frame_flags::FrameFlags;
use libmedia_rust::sample_encryption::{EncryptionPattern, SampleCipher, SampleEncryption, Subsample};
use std::sync::Arc;
use zeroize::Zeroizing;

// AES-128 CBC known-answer blocks from NIST SP 800-38A, section F.2.2.
const KEY: [u8; 16] = 0x2b7e151628aed2a6abf7158809cf4f3cu128.to_be_bytes();
const IV: [u8; 16] = 0x000102030405060708090a0b0c0d0e0fu128.to_be_bytes();
const P1: [u8; 16] = 0x6bc1bee22e409f96e93d7e117393172au128.to_be_bytes();
const P2: [u8; 16] = 0xae2d8a571e03ac9c9eb76fac45af8e51u128.to_be_bytes();
const P3: [u8; 16] = 0x30c81c46a35ce411e5fbc1191a0a52efu128.to_be_bytes();
const C1: [u8; 16] = 0x7649abac8119b246cee98e9b12e9197du128.to_be_bytes();
const C2: [u8; 16] = 0x5086cb9b507219ee95db113a917678b2u128.to_be_bytes();
const C3: [u8; 16] = 0x73bed6b8e3c1743b7116e69e22229516u128.to_be_bytes();

fn protect_frame(ciphertext: Box<[u8]>, pattern: EncryptionPattern, subsamples: Box<[Subsample]>) -> CodedFrame {
    let mut frame = CodedFrame::new(
        CodecID::H264,
        Duration::zero(),
        Duration::zero(),
        Duration::zero(),
        FrameFlags::default(),
        ciphertext,
        None,
    );
    frame
        .set_encryption(Arc::new(SampleEncryption {
            key_id: [0x42; 16],
            cipher: SampleCipher::Cbcs { iv: IV, pattern },
            subsamples,
        }))
        .unwrap();
    frame
}

#[test]
fn cbcs_chains_selected_blocks_and_restarts_at_each_subsample() {
    let prefix = [0x11; 3];
    let skipped = [0x22; 16];
    let tail = [0x33; 7];
    let ciphertext = [&prefix[..], &C1, &C2, &skipped, &C3, &tail, &prefix, &C1, &C2].concat();
    let frame = protect_frame(
        ciphertext.into_boxed_slice(),
        EncryptionPattern {
            crypt_blocks: 2,
            skip_blocks: 1,
        },
        Box::new([
            Subsample {
                clear_bytes: 3,
                encrypted_bytes: 71,
            },
            Subsample {
                clear_bytes: 3,
                encrypted_bytes: 32,
            },
        ]),
    );
    let decrypted = decrypt_sample(frame, &Zeroizing::new(KEY)).unwrap();
    let expected = [&prefix[..], &P1, &P2, &skipped, &P3, &tail, &prefix, &P1, &P2].concat();
    assert_eq!(decrypted.data(), expected);
}

#[test]
fn cbcs_whole_sample_preserves_the_partial_final_block() {
    let tail = [0x55; 15];
    let ciphertext = [&C1[..], &C2, &tail].concat();
    let frame = protect_frame(
        ciphertext.into_boxed_slice(),
        EncryptionPattern::default(),
        Box::default(),
    );
    let decrypted = decrypt_sample(frame, &Zeroizing::new(KEY)).unwrap();
    assert_eq!(decrypted.data(), [&P1[..], &P2, &tail].concat());
}
