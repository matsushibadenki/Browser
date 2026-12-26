/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::boxes::{BoxHeader, TrackCipher, TrackEncryption};
use super::reader::Reader;
use super::streamer::Streamer;
use crate::decoder_error::{DecoderError, DecoderErrorOr};
use crate::decoder_try_alloc;
use crate::sample_encryption::EncryptionPattern;

const FRAGMENT_GROUP_INDEX_BASE: u32 = 0x10000;
const MAX_GROUP_ENTRIES: u32 = FRAGMENT_GROUP_INDEX_BASE - 1;
const MAX_GROUP_RUNS: u32 = 4 * 1024 * 1024;
const MINIMUM_GROUP_ENTRY_SIZE: usize = 20;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum EncryptionGroup {
    Clear,
    Protected {
        pattern: EncryptionPattern,
        iv_size: u8,
        key_id: [u8; 16],
        constant_iv: Option<[u8; 16]>,
    },
}

impl EncryptionGroup {
    fn read(stream: &mut Streamer<'_>, end: usize) -> DecoderErrorOr<Self> {
        if end.saturating_sub(stream.position()) < MINIMUM_GROUP_ENTRY_SIZE {
            return Err(DecoderError::corrupted("Truncated seig group description"));
        }
        if stream.read_u8()? != 0 {
            // Multi-key entries use a different auxiliary record format.
            return Err(DecoderError::not_implemented());
        }
        let pattern = stream.read_u8()?;
        let is_protected = stream.read_u8()?;
        let iv_size = stream.read_u8()?;
        let key_id = stream.read_array()?;
        if is_protected == 0 && iv_size == 0 {
            return Ok(Self::Clear);
        }
        if is_protected != 1 || !matches!(iv_size, 0 | 8 | 16) {
            return Err(DecoderError::corrupted("Invalid protection parameters in seig"));
        }
        let constant_iv = if iv_size == 0 {
            if end.saturating_sub(stream.position()) < 17 || stream.read_u8()? != 16 {
                return Err(DecoderError::corrupted("Invalid constant IV in seig"));
            }
            Some(stream.read_array()?)
        } else {
            None
        };
        Ok(Self::Protected {
            pattern: EncryptionPattern {
                crypt_blocks: pattern >> 4,
                skip_blocks: pattern & 0x0f,
            },
            iv_size,
            key_id,
            constant_iv,
        })
    }

    fn protection(self, default: Option<TrackEncryption>) -> DecoderErrorOr<Option<TrackEncryption>> {
        let Self::Protected {
            pattern,
            iv_size,
            key_id,
            constant_iv,
        } = self
        else {
            return Ok(None);
        };
        let cipher = match default.map(|value| value.cipher) {
            Some(TrackCipher::Cenc { .. }) if matches!(iv_size, 8 | 16) && pattern == EncryptionPattern::default() => {
                TrackCipher::Cenc { iv_size }
            }
            Some(TrackCipher::Cbcs { .. }) if matches!(iv_size, 0 | 16) => TrackCipher::Cbcs { pattern, constant_iv },
            _ => {
                return Err(DecoderError::corrupted(
                    "seig does not match the sample description's protection scheme",
                ));
            }
        };
        Ok(Some(TrackEncryption { key_id, cipher }))
    }
}

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub(super) struct EncryptionGroupDescriptions {
    entries: Box<[EncryptionGroup]>,
    default_index: u32,
}

impl EncryptionGroupDescriptions {
    pub(super) fn has_default(&self) -> bool {
        self.default_index != 0
    }

    fn get(&self, index: u32) -> DecoderErrorOr<Option<EncryptionGroup>> {
        if index == 0 {
            return Ok(None);
        }
        self.entries
            .get((index - 1) as usize)
            .copied()
            .map(Some)
            .ok_or_else(|| DecoderError::corrupted("Invalid seig group description index"))
    }

    fn read(stream: &mut Streamer<'_>, header: &BoxHeader, version: u8) -> DecoderErrorOr<Self> {
        let end = header.end_position().unwrap();
        let header_bytes = match version {
            0 => 4,
            1 => 8,
            2 => 12,
            _ => return Err(DecoderError::not_implemented()),
        };
        if end.saturating_sub(stream.position()) < header_bytes {
            return Err(DecoderError::corrupted("Truncated seig description table"));
        }
        let default_length = if version >= 1 { stream.read_u32()? as usize } else { 0 };
        let default_index = if version == 2 { stream.read_u32()? } else { 0 };
        let count = stream.read_u32()?;
        if count > MAX_GROUP_ENTRIES
            || default_index > count
            || count as usize > end.saturating_sub(stream.position()) / MINIMUM_GROUP_ENTRY_SIZE
        {
            return Err(DecoderError::corrupted("Invalid seig description table count"));
        }
        let mut entries = Vec::new();
        decoder_try_alloc!(entries.try_reserve_exact(count as usize));
        for _ in 0..count {
            if version == 0 {
                entries.push(EncryptionGroup::read(stream, end)?);
                continue;
            }
            let length = if default_length == 0 {
                if end.saturating_sub(stream.position()) < 4 {
                    return Err(DecoderError::corrupted("Truncated seig description length"));
                }
                stream.read_u32()? as usize
            } else {
                default_length
            };
            if length > end.saturating_sub(stream.position()) {
                return Err(DecoderError::corrupted(
                    "seig group description extends outside its box",
                ));
            }
            let entry_end = stream.position() + length;
            entries.push(EncryptionGroup::read(stream, entry_end)?);
            stream.seek_to_position(entry_end)?;
        }
        Ok(Self {
            entries: entries.into_boxed_slice(),
            default_index,
        })
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct EncryptionGroupRun {
    end: u32,
    group: Option<EncryptionGroup>,
}

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub(super) struct EncryptionGroupMap {
    runs: Box<[EncryptionGroupRun]>,
}

impl EncryptionGroupMap {
    pub(super) fn protection_at(
        &self,
        index: u32,
        default: Option<TrackEncryption>,
    ) -> DecoderErrorOr<Option<TrackEncryption>> {
        let run = self.runs.partition_point(|item| item.end <= index);
        match self.runs.get(run).and_then(|item| item.group) {
            Some(group) => group.protection(default),
            None => Ok(default),
        }
    }

    pub(super) fn validate(&self, default: Option<TrackEncryption>) -> DecoderErrorOr<()> {
        for group in self.runs.iter().filter_map(|run| run.group) {
            group.protection(default)?;
        }
        Ok(())
    }

    pub(super) fn needs_per_sample_iv(&self, count: u32, default: Option<TrackEncryption>) -> bool {
        let needs_iv = |protection: Option<TrackEncryption>| protection.is_some_and(|value| value.iv_size() != 0);
        self.runs.iter().any(|run| {
            let protection = match run.group {
                Some(group) => group
                    .protection(default)
                    .expect("fragment encryption groups have been validated"),
                None => default,
            };
            needs_iv(protection)
        }) || (self.runs.last().is_none_or(|run| run.end < count) && needs_iv(default))
    }
}

#[derive(Default)]
pub(super) struct EncryptionGroupBoxes {
    pub(super) descriptions: EncryptionGroupDescriptions,
    has_descriptions: bool,
    mapping: Option<(BoxHeader, u8)>,
}

impl EncryptionGroupBoxes {
    pub(super) fn has_mapping(&self) -> bool {
        self.mapping.is_some() || self.descriptions.has_default()
    }

    pub(super) fn collect(
        &mut self,
        stream: &mut Streamer<'_>,
        header: &BoxHeader,
        is_description: bool,
    ) -> DecoderErrorOr<()> {
        let full = Reader::read_full_box_header(stream)?;
        if stream.read_four_cc()? != super::reader::SAMPLE_ENCRYPTION_INFORMATION_GROUP {
            return Ok(());
        }
        if full.flags != 0 {
            return Err(DecoderError::not_implemented());
        }
        if is_description {
            if self.has_descriptions {
                return Err(DecoderError::corrupted("Duplicate seig description table"));
            }
            self.descriptions = EncryptionGroupDescriptions::read(stream, header, full.version)?;
            self.has_descriptions = true;
        } else if self.mapping.replace((*header, full.version)).is_some() {
            return Err(DecoderError::corrupted("Duplicate seig sample-to-group table"));
        }
        Ok(())
    }

    pub(super) fn resolve(
        &self,
        stream: &mut Streamer<'_>,
        count: u32,
        track_descriptions: Option<&EncryptionGroupDescriptions>,
    ) -> DecoderErrorOr<Option<EncryptionGroupMap>> {
        let track_entries = track_descriptions.unwrap_or(&self.descriptions);
        let default_group = self
            .descriptions
            .get(self.descriptions.default_index)?
            .or(track_entries.get(track_entries.default_index)?);
        if self.mapping.is_none() && (default_group.is_none() || count == 0) {
            return Ok(None);
        }
        let mut sample = 0u32;
        let mut runs = Vec::new();
        if let Some((header, version)) = self.mapping {
            let position = stream.position();
            let end = header.end_position().unwrap();
            stream.seek_to_position(header.content_position + 8)?;
            match version {
                0 if end.saturating_sub(stream.position()) >= 4 => (),
                1 if end.saturating_sub(stream.position()) >= 8 => {
                    if stream.read_u32()? != 0 {
                        return Err(DecoderError::not_implemented());
                    }
                }
                _ => return Err(DecoderError::corrupted("Invalid seig sample-to-group table header")),
            }
            let entries = stream.read_u32()?;
            if entries > MAX_GROUP_RUNS
                || entries as usize != end.saturating_sub(stream.position()) / 8
                || !end.saturating_sub(stream.position()).is_multiple_of(8)
            {
                return Err(DecoderError::corrupted("Invalid seig sample-to-group table count"));
            }
            decoder_try_alloc!(runs.try_reserve_exact(entries as usize + 1));
            for _ in 0..entries {
                let samples = stream.read_u32()?;
                let index = stream.read_u32()?;
                sample = sample
                    .checked_add(samples)
                    .filter(|end| *end <= count && samples != 0)
                    .ok_or_else(|| DecoderError::corrupted("Invalid sample count in seig group"))?;
                let group = if track_descriptions.is_some() && index > FRAGMENT_GROUP_INDEX_BASE {
                    self.descriptions.get(index - FRAGMENT_GROUP_INDEX_BASE)?
                } else {
                    track_entries.get(index)?
                };
                runs.push(EncryptionGroupRun { end: sample, group });
            }
            stream.seek_to_position(position)?;
        }
        if sample < count && default_group.is_some() {
            decoder_try_alloc!(runs.try_reserve(1));
            runs.push(EncryptionGroupRun {
                end: count,
                group: default_group,
            });
        }
        Ok((!runs.is_empty()).then(|| EncryptionGroupMap {
            runs: runs.into_boxed_slice(),
        }))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::readonly_bytes_cursor::ReadonlyBytesCursor;

    fn with_mapping<T>(mapping: &[(u32, u32)], test: impl FnOnce(&mut Streamer<'_>, BoxHeader) -> T) -> T {
        let mut bytes = Vec::from([0, 0, 0, 0, b's', b'e', b'i', b'g']);
        bytes.extend_from_slice(&(mapping.len() as u32).to_be_bytes());
        for (count, index) in mapping {
            bytes.extend_from_slice(&count.to_be_bytes());
            bytes.extend_from_slice(&index.to_be_bytes());
        }
        let mut cursor = ReadonlyBytesCursor::new(&bytes);
        let mut stream = Streamer::new(&mut cursor);
        test(
            &mut stream,
            BoxHeader {
                content_size: Some(bytes.len()),
                ..Default::default()
            },
        )
    }

    fn group(key: u8, iv_size: u8) -> EncryptionGroup {
        EncryptionGroup::Protected {
            pattern: EncryptionPattern::default(),
            iv_size,
            key_id: [key; 16],
            constant_iv: None,
        }
    }

    #[test]
    fn fragment_resolves_track_and_local_groups_and_the_unmapped_default() {
        let track = EncryptionGroupDescriptions {
            entries: Box::new([group(2, 8)]),
            default_index: 1,
        };
        with_mapping(
            &[
                (1, 1),
                (2, FRAGMENT_GROUP_INDEX_BASE + 1),
                (1, FRAGMENT_GROUP_INDEX_BASE + 2),
                (1, 0),
            ],
            |stream, header| {
                let groups = EncryptionGroupBoxes {
                    descriptions: EncryptionGroupDescriptions {
                        entries: Box::new([group(3, 16), EncryptionGroup::Clear]),
                        default_index: 1,
                    },
                    has_descriptions: true,
                    mapping: Some((header, 0)),
                };
                let map = groups.resolve(stream, 6, Some(&track)).unwrap().unwrap();
                let default = Some(TrackEncryption {
                    key_id: [1; 16],
                    cipher: TrackCipher::Cenc { iv_size: 8 },
                });
                map.validate(default).unwrap();
                let matches = [(2, 8), (3, 16), (3, 16), (0, 0), (1, 8), (3, 16)];
                for (index, (key, iv_size)) in matches.into_iter().enumerate() {
                    let actual = map.protection_at(index as u32, default).unwrap();
                    assert_eq!(
                        actual,
                        (key != 0).then_some(TrackEncryption {
                            key_id: [key; 16],
                            cipher: TrackCipher::Cenc { iv_size },
                        })
                    );
                }
            },
        );
    }

    #[test]
    fn rejects_an_invalid_group_index_or_a_run_past_the_sample_count() {
        for mapping in [[(1, FRAGMENT_GROUP_INDEX_BASE)], [(3, 0)]] {
            with_mapping(&mapping, |stream, header| {
                let groups = EncryptionGroupBoxes {
                    mapping: Some((header, 0)),
                    ..Default::default()
                };
                let track = EncryptionGroupDescriptions::default();
                let error = groups.resolve(stream, 2, Some(&track)).unwrap_err();
                assert_eq!(error.category(), crate::decoder_error::DecoderErrorCategory::Corrupted);
            });
        }
    }
}
