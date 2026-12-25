/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::boxes::BoxHeader;
use super::streamer::Streamer;
use crate::decoder_error::DecoderErrorOr;

pub const MAXIMUM_INIT_DATA_BYTES: usize = 64 * 1024;
const COMMON_SYSTEM_ID: [u8; 16] = [
    0x10, 0x77, 0xef, 0xec, 0xc0, 0xb2, 0x4d, 0x02, 0xac, 0xe3, 0x3c, 0x1e, 0x52, 0xe2, 0xfb, 0x4b,
];

/// Each run of adjacent PSSH boxes is one EME initialization data value.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct PsshBoxes {
    groups: Vec<Vec<u8>>,
    last_box_end: Option<usize>,
    byte_count: usize,
}

impl PsshBoxes {
    pub fn collect(&mut self, stream: &mut Streamer<'_>, header: &BoxHeader) -> DecoderErrorOr<()> {
        let Some(end) = header.end_position() else {
            return Ok(());
        };
        let size = end - header.position;
        if !(32..=MAXIMUM_INIT_DATA_BYTES - self.byte_count).contains(&size)
            || (self.groups.len() >= 32 && self.last_box_end != Some(header.position))
        {
            self.last_box_end = None;
            return Ok(());
        }

        stream.seek_to_position(header.position)?;
        let bytes = stream.read_bytes(size)?;
        if self.last_box_end == Some(header.position)
            && let Some(group) = self.groups.last_mut()
        {
            group.extend(bytes);
        } else {
            self.groups.push(bytes.into_vec());
        }
        self.byte_count += size;
        self.last_box_end = Some(end);
        Ok(())
    }

    pub fn groups(&self) -> &[Vec<u8>] {
        &self.groups
    }

    pub fn into_groups(self) -> Vec<Vec<u8>> {
        self.groups
    }
}

pub enum PsshError {
    Invalid,
    Unsupported,
}

fn read_u32(input: &[u8]) -> Result<usize, PsshError> {
    let bytes = input.first_chunk::<4>().ok_or(PsshError::Invalid)?;
    Ok(u32::from_be_bytes(*bytes) as usize)
}

/// Extract the key IDs from the first supported Common SystemID version 1 box.
/// Other systems' data remains opaque and is only carried to the application.
pub fn common_system_key_ids(mut input: &[u8]) -> Result<Vec<[u8; 16]>, PsshError> {
    let mut selected = None;
    while !input.is_empty() {
        let (header_size, box_size) = match read_u32(input)? {
            0 => (8, input.len()),
            1 => {
                let extended = input.get(8..16).ok_or(PsshError::Invalid)?;
                let size = usize::try_from(u64::from_be_bytes(extended.try_into().unwrap()))
                    .map_err(|_| PsshError::Invalid)?;
                (16, size)
            }
            size => (8, size),
        };
        if box_size < header_size + 20 || input.get(4..8) != Some(b"pssh") {
            return Err(PsshError::Invalid);
        }
        let (pssh, rest) = input.split_at_checked(box_size).ok_or(PsshError::Invalid)?;
        input = rest;
        let payload = &pssh[header_size..];
        if payload[1..4] != [0, 0, 0] {
            return Err(PsshError::Invalid);
        }
        let version = payload[0];
        let is_common = payload[4..20] == COMMON_SYSTEM_ID;
        let extra = &payload[20..];
        let (ids, data_field) = match version {
            0 => (&[][..], extra),
            1 => {
                let count = read_u32(extra)?;
                let bytes = count.checked_mul(16).ok_or(PsshError::Invalid)?;
                extra[4..].split_at_checked(bytes).ok_or(PsshError::Invalid)?
            }
            _ => continue,
        };
        let data_size = read_u32(data_field)?;
        if data_field.len() - 4 != data_size {
            return Err(PsshError::Invalid);
        }
        if is_common && version == 1 && selected.is_none() {
            if ids.is_empty() {
                return Err(PsshError::Invalid);
            }
            selected = Some(ids.chunks_exact(16).map(|id| id.try_into().unwrap()).collect());
        }
    }
    selected.ok_or(PsshError::Unsupported)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn pssh(system: [u8; 16], version: u8, key_ids: &[[u8; 16]]) -> Vec<u8> {
        let mut bytes = vec![0; 4];
        bytes.extend_from_slice(b"pssh");
        bytes.extend_from_slice(&[version, 0, 0, 0]);
        bytes.extend(system);
        if version == 1 {
            bytes.extend((key_ids.len() as u32).to_be_bytes());
            for key_id in key_ids {
                bytes.extend(key_id);
            }
        }
        bytes.extend([0; 4]);
        let length = (bytes.len() as u32).to_be_bytes();
        bytes[..4].copy_from_slice(&length);
        bytes
    }

    #[test]
    fn selects_the_first_common_system_box() {
        let mut data = pssh([0x55; 16], 0, &[]);
        data.extend(pssh(COMMON_SYSTEM_ID, 1, &[[0x42; 16], [0x43; 16]]));
        data.extend(pssh(COMMON_SYSTEM_ID, 1, &[[0x44; 16]]));
        assert!(matches!(common_system_key_ids(&data), Ok(ids) if ids == [[0x42; 16], [0x43; 16]]));
    }

    #[test]
    fn distinguishes_malformed_and_unsupported_init_data() {
        let mut malformed = pssh(COMMON_SYSTEM_ID, 1, &[[0x42; 16]]);
        malformed[28..32].copy_from_slice(&u32::MAX.to_be_bytes());
        assert!(matches!(common_system_key_ids(&malformed), Err(PsshError::Invalid)));
        let unsupported = pssh([0x55; 16], 0, &[]);
        assert!(matches!(
            common_system_key_ids(&unsupported),
            Err(PsshError::Unsupported)
        ));
    }
}
