/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::box_types::FourCC;
use super::boxes::{
    BoxHeader, FullBoxHeader, RunAuxiliaryEncryption, SampleAuxiliaryRecord, TrackCipher, TrackEncryption, TrackEntry,
    TrackRun,
};
use super::encryption_sample_groups::{EncryptionGroupBoxes, EncryptionGroupDescriptions};
use super::reader::{
    CBCS_SCHEME, CENC_SCHEME, Reader, SAMPLE_ENCRYPTION_BOX, SAMPLE_GROUP_DESCRIPTION_BOX, SAMPLE_TO_GROUP_BOX,
};
use super::sample_iterator::SampleTableIterator;
use super::streamer::Streamer;
use crate::decoder_error::{DecoderError, DecoderErrorOr, try_copy_bytes};
use crate::decoder_try_alloc;
use crate::readonly_bytes_cursor::ReadonlyBytesCursor;
use crate::sample_encryption::SampleEncryption;
use std::sync::Arc;

const AUXILIARY_SIZES_BOX: FourCC = FourCC::from_characters(b"saiz");
const AUXILIARY_OFFSETS_BOX: FourCC = FourCC::from_characters(b"saio");
const MAX_SAMPLES: u32 = 4 * 1024 * 1024;
pub(super) const MAX_FRAGMENT_ENCRYPTED_SAMPLES: u32 = 65_536;
const MAX_INLINE_BYTES: usize = 64 * 1024 * 1024;

#[derive(Clone, Debug, PartialEq, Eq)]
pub(super) enum SampleTableEncryption {
    Inline {
        bytes: Box<[u8]>,
        sample_offsets: Box<[u32]>,
        has_subsamples: bool,
    },
    Auxiliary {
        default_size: u8,
        sizes: Box<[u8]>,
        chunk_offsets: Box<[usize]>,
    },
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(super) enum TableEncryptionRecord {
    Inline { start: u32, end: u32 },
    Auxiliary(SampleAuxiliaryRecord),
}

impl SampleTableEncryption {
    pub(super) fn record(
        &self,
        start: u32,
        end: u32,
        encryption: TrackEncryption,
        sample_size: usize,
    ) -> DecoderErrorOr<Arc<SampleEncryption>> {
        let Self::Inline {
            bytes, has_subsamples, ..
        } = self
        else {
            unreachable!("an inline record belongs to an inline table");
        };
        let bytes = &bytes[start as usize..end as usize];
        let mut cursor = ReadonlyBytesCursor::new(bytes);
        let mut record = Streamer::new(&mut cursor);
        let result =
            Reader::read_sample_encryption_record(&mut record, bytes.len(), encryption, *has_subsamples, sample_size)?;
        if record.position() != bytes.len() {
            return Err(DecoderError::corrupted("Unexpected bytes in the CENC sample record"));
        }
        Ok(result)
    }
}

impl SampleAuxiliaryRecord {
    pub(super) fn read(
        self,
        stream: &mut Streamer<'_>,
        encryption: TrackEncryption,
        sample_size: usize,
    ) -> DecoderErrorOr<Arc<SampleEncryption>> {
        let end = self.position + usize::from(self.size);
        stream.seek_to_position(self.position)?;
        let result = Reader::read_sample_encryption_record(
            stream,
            end,
            encryption,
            self.size > encryption.iv_size(),
            sample_size,
        )?;
        if stream.position() != end {
            return Err(DecoderError::corrupted("Unexpected bytes in the CENC auxiliary record"));
        }
        Ok(result)
    }
}

impl TrackRun {
    /// Resolve the run while its auxiliary bytes are still retained by the MSE input cursor.
    pub fn read_auxiliary_encryption(&mut self, stream: &mut Streamer<'_>) -> DecoderErrorOr<()> {
        let Some(auxiliary) = self.auxiliary_encryption.as_ref() else {
            return Ok(());
        };
        let mut records = Vec::new();
        decoder_try_alloc!(records.try_reserve_exact(self.sample_count as usize));
        let mut position = auxiliary.start;
        for index in 0..self.sample_count {
            let size = auxiliary.size_of_sample(index);
            let record = self
                .protection_at(index)
                .map(|encryption| {
                    SampleAuxiliaryRecord { position, size }.read(
                        stream,
                        encryption,
                        self.size_of_sample(index) as usize,
                    )
                })
                .transpose()?;
            records.push(record);
            position += usize::from(size);
        }
        self.sample_encryption = records;
        self.auxiliary_encryption = None;
        Ok(())
    }
}

#[derive(Default)]
pub(super) struct EncryptionBoxes {
    inline: Option<BoxHeader>,
    untyped: AuxiliaryBoxes,
    cenc: AuxiliaryBoxes,
    cbcs: AuxiliaryBoxes,
    groups: Option<EncryptionGroupBoxes>,
}

#[derive(Default)]
struct AuxiliaryBoxes {
    sizes: Option<BoxHeader>,
    offsets: Option<BoxHeader>,
    unsupported_format: bool,
}

impl EncryptionBoxes {
    /// Keep the relevant box locations until the sample count and descriptions are available.
    pub(super) fn collect(&mut self, stream: &mut Streamer<'_>, header: &BoxHeader) -> DecoderErrorOr<bool> {
        if header.r#type == SAMPLE_ENCRYPTION_BOX {
            if self.inline.replace(*header).is_some() {
                return Err(DecoderError::corrupted("Duplicate Sample Encryption box"));
            }
        } else if matches!(header.r#type, AUXILIARY_SIZES_BOX | AUXILIARY_OFFSETS_BOX) {
            if let Some((_, format, parameter)) = auxiliary_header(stream, header)? {
                let auxiliary = match format {
                    Some(CENC_SCHEME) => &mut self.cenc,
                    Some(CBCS_SCHEME) => &mut self.cbcs,
                    _ => &mut self.untyped,
                };
                if parameter != 0 {
                    auxiliary.unsupported_format = true;
                    return Ok(true);
                }
                let slot = if header.r#type == AUXILIARY_SIZES_BOX {
                    &mut auxiliary.sizes
                } else {
                    &mut auxiliary.offsets
                };
                if slot.replace(*header).is_some() {
                    return Err(DecoderError::corrupted("Duplicate CENC auxiliary table"));
                }
            }
        } else if matches!(header.r#type, SAMPLE_GROUP_DESCRIPTION_BOX | SAMPLE_TO_GROUP_BOX)
            && header.content_size.unwrap_or(0) >= 8
        {
            self.groups.get_or_insert_with(EncryptionGroupBoxes::default).collect(
                stream,
                header,
                header.r#type == SAMPLE_GROUP_DESCRIPTION_BOX,
            )?;
        } else {
            return Ok(false);
        }
        Ok(true)
    }

    pub(super) fn parse(
        mut self,
        stream: &mut Streamer<'_>,
        track: &mut TrackEntry,
    ) -> DecoderErrorOr<Option<SampleTableEncryption>> {
        let descriptions = || track.sample_entries.iter().filter_map(|entry| entry.encryption);
        let has_cenc = descriptions().any(|description| matches!(description.cipher, TrackCipher::Cenc { .. }));
        let has_cbcs = descriptions().any(|description| matches!(description.cipher, TrackCipher::Cbcs { .. }));
        let count = track
            .sample_tables
            .sample_sizes
            .as_ref()
            .map_or(0, |sizes| sizes.sample_count);
        if let Some(groups) = self.groups.take() {
            let tables = Arc::get_mut(&mut track.sample_tables).expect("sample tables are unshared during parsing");
            tables.encryption_groups = groups.resolve(stream, count, None)?;
            tables.encryption_group_descriptions = groups.descriptions;
        }
        if !has_cenc && !has_cbcs {
            if self.inline.is_some() {
                return Err(DecoderError::corrupted(
                    "Sample encryption without a protected track description",
                ));
            }
            return Ok(None);
        }

        let end = stream.position();
        let result = if let Some(header) = self.inline {
            Some(parse_inline(stream, &header, track, count)?)
        } else if count != 0 {
            self.auxiliary_boxes(has_cenc, has_cbcs)?
                .map(|(sizes, offsets)| -> DecoderErrorOr<_> {
                    let chunks = track.sample_tables.chunk_offsets.as_ref().map_or(0, Vec::len);
                    let auxiliary = parse_auxiliary(stream, &sizes, &offsets, count, chunks, 0)?;
                    Ok(SampleTableEncryption::Auxiliary {
                        default_size: auxiliary.default_size,
                        sizes: auxiliary.sizes,
                        chunk_offsets: auxiliary.offsets,
                    })
                })
                .transpose()?
        } else {
            None
        };
        stream.seek_to_position(end)?;
        Ok(result)
    }

    fn auxiliary_boxes(&self, has_cenc: bool, has_cbcs: bool) -> DecoderErrorOr<Option<(BoxHeader, BoxHeader)>> {
        let tables = [(true, &self.untyped), (has_cenc, &self.cenc), (has_cbcs, &self.cbcs)];
        let mut candidates = tables.iter().filter_map(|(matches, table)| {
            (*matches && (table.sizes.is_some() || table.offsets.is_some())).then_some(*table)
        });
        match (candidates.next(), candidates.next()) {
            (
                Some(AuxiliaryBoxes {
                    sizes: Some(sizes),
                    offsets: Some(offsets),
                    ..
                }),
                None,
            ) => Ok(Some((*sizes, *offsets))),
            (None, _)
                if tables
                    .iter()
                    .any(|(matches, table)| *matches && table.unsupported_format) =>
            {
                Err(DecoderError::not_implemented())
            }
            (None, _) => Ok(None),
            _ => Err(DecoderError::corrupted(
                "Expected one matching pair of sample auxiliary boxes",
            )),
        }
    }

    pub(super) fn parse_fragment(
        mut self,
        stream: &mut Streamer<'_>,
        track: Option<&TrackEntry>,
        description_index: u32,
        base_position: usize,
        runs: &mut [TrackRun],
    ) -> DecoderErrorOr<()> {
        let encryption = track
            .and_then(|track| track.sample_entry_for_description_index(description_index))
            .and_then(|entry| entry.encryption);
        let empty = EncryptionGroupDescriptions::default();
        let descriptions = track.map_or(&empty, |track| &track.sample_tables.encryption_group_descriptions);
        let groups = self.groups.take().unwrap_or_default();
        let count: u64 = runs.iter().map(|run| u64::from(run.sample_count)).sum();
        let (group_count, groups) = if groups.has_mapping() || descriptions.has_default() {
            let count = u32::try_from(count).map_err(|_| DecoderError::corrupted("Too many samples in seig groups"))?;
            (count, groups.resolve(stream, count, Some(descriptions))?)
        } else {
            (0, None)
        };
        if let Some(groups) = &groups {
            groups.validate(encryption)?;
        }
        let groups = groups.map(Arc::new);
        let mut offset = 0;
        for run in runs.iter_mut() {
            run.default_encryption = encryption;
            if let Some(groups) = &groups {
                run.encryption_groups = Some(groups.clone());
                run.group_sample_offset = offset;
                offset += run.sample_count;
            }
        }
        let Some(encryption) = encryption else {
            if self.inline.is_some() {
                return Err(DecoderError::corrupted(
                    "Sample encryption without a protected track description",
                ));
            }
            return Ok(());
        };
        let position = stream.position();
        if let Some(header) = self.inline {
            stream.seek_to_position(header.content_position)?;
            Reader::read_fragment_sample_encryption(stream, &header, runs)?;
        } else {
            let is_cenc = matches!(encryption.cipher, TrackCipher::Cenc { .. });
            if let Some((sizes, offsets)) = self.auxiliary_boxes(is_cenc, !is_cenc)? {
                if count > u64::from(MAX_FRAGMENT_ENCRYPTED_SAMPLES) {
                    return Err(DecoderError::corrupted(
                        "Too many encrypted samples in a track fragment",
                    ));
                }
                let auxiliary = parse_auxiliary(stream, &sizes, &offsets, count as u32, runs.len(), base_position)?;
                auxiliary.assign_to_runs(runs)?;
            } else if count != 0
                && groups.as_ref().map_or(encryption.iv_size() != 0, |groups| {
                    groups.needs_per_sample_iv(group_count, Some(encryption))
                })
            {
                return Err(DecoderError::corrupted(
                    "Protected fragment has no CENC encryption information",
                ));
            }
        }
        stream.seek_to_position(position)
    }
}

fn parse_inline(
    stream: &mut Streamer<'_>,
    header: &BoxHeader,
    track: &TrackEntry,
    count: u32,
) -> DecoderErrorOr<SampleTableEncryption> {
    if !matches!(header.content_size, Some(8..=MAX_INLINE_BYTES)) || count > MAX_SAMPLES {
        return Err(DecoderError::corrupted("Invalid CENC sample encryption box size"));
    }
    stream.seek_to_position(header.content_position)?;
    let (declared_count, has_subsamples) = Reader::read_sample_encryption_header(stream, header)?;
    if declared_count != count {
        return Err(DecoderError::corrupted(
            "CENC sample count does not match the sample table",
        ));
    }

    // Retain one copy of the metadata with compact seek offsets. Only materialize a record when decoding its sample.
    let bytes = stream.read_bytes(header.content_size.unwrap() - 8)?;
    let mut sample_offsets = Vec::new();
    decoder_try_alloc!(sample_offsets.try_reserve_exact(count as usize + 1));
    let mut cursor = ReadonlyBytesCursor::new(&bytes);
    let mut records = Streamer::new(&mut cursor);
    let mut samples = SampleTableIterator::create(track)?;
    while let Some(sample) = samples.next(track)? {
        sample_offsets.push(records.position() as u32);
        if let Some(encryption) = sample.protection {
            let (_, count) =
                Reader::read_sample_encryption_record_header(&mut records, bytes.len(), encryption, has_subsamples)?;
            records.skip(count * 6)?;
        } else {
            Reader::read_clear_sample_encryption_record(&mut records, bytes.len(), has_subsamples)?;
        }
    }
    if records.position() != bytes.len() {
        return Err(DecoderError::corrupted(
            "Unexpected bytes in the CENC sample encryption table",
        ));
    }
    sample_offsets.push(records.position() as u32);
    Ok(SampleTableEncryption::Inline {
        bytes,
        sample_offsets: sample_offsets.into_boxed_slice(),
        has_subsamples,
    })
}

fn auxiliary_header(
    stream: &mut Streamer<'_>,
    header: &BoxHeader,
) -> DecoderErrorOr<Option<(FullBoxHeader, Option<FourCC>, u32)>> {
    if header.content_size.unwrap_or(0) < 4 {
        return Err(DecoderError::corrupted("Truncated sample auxiliary header"));
    }
    let full = Reader::read_full_box_header(stream)?;
    if full.flags & 1 != 0 {
        if header.content_size.unwrap_or(0) < 12 {
            return Err(DecoderError::corrupted("Truncated sample auxiliary type"));
        }
        let format = stream.read_four_cc()?;
        let parameter = stream.read_u32()?;
        if !matches!(format, CENC_SCHEME | CBCS_SCHEME) {
            return Ok(None);
        }
        return Ok(Some((full, Some(format), parameter)));
    }
    Ok(Some((full, None, 0)))
}

struct AuxiliaryTables {
    default_size: u8,
    sizes: Box<[u8]>,
    offsets: Box<[usize]>,
}

impl AuxiliaryTables {
    fn assign_to_runs(self, runs: &mut [TrackRun]) -> DecoderErrorOr<()> {
        if self.offsets.is_empty() {
            return Ok(());
        }
        let mut position = self.offsets[0];
        let mut sample_index = 0;
        for (run_index, run) in runs.iter_mut().enumerate() {
            if self.offsets.len() > 1 {
                position = self.offsets[run_index];
            }
            let count = run.sample_count as usize;
            if count == 0 {
                continue;
            }
            let sizes = if self.default_size == 0 {
                &self.sizes[sample_index..sample_index + count]
            } else {
                &[]
            };
            sample_index += count;
            let mut length = 0;
            for index in 0..run.sample_count {
                let size = sizes.get(index as usize).copied().unwrap_or(self.default_size);
                match run.protection_at(index) {
                    Some(protection) if size < protection.iv_size() => {
                        return Err(DecoderError::corrupted("CENC auxiliary data is smaller than its IV"));
                    }
                    None if size != 0 => return Err(DecoderError::corrupted("Clear sample has CENC auxiliary data")),
                    _ => length += usize::from(size),
                }
            }
            if length == 0 {
                continue;
            }
            let end = position
                .checked_add(length)
                .filter(|end| *end <= i64::MAX as usize)
                .ok_or_else(|| DecoderError::corrupted("CENC auxiliary data range overflows"))?;
            run.auxiliary_encryption = Some(RunAuxiliaryEncryption {
                start: position,
                end,
                default_size: self.default_size,
                sizes: try_copy_bytes(sizes)?,
            });
            position = end;
        }
        Ok(())
    }
}

fn parse_auxiliary(
    stream: &mut Streamer<'_>,
    size_header: &BoxHeader,
    offset_header: &BoxHeader,
    count: u32,
    block_count: usize,
    base_position: usize,
) -> DecoderErrorOr<AuxiliaryTables> {
    stream.seek_to_position(size_header.content_position)?;
    let (full, _, _) = auxiliary_header(stream, size_header)?.expect("only CENC auxiliary sizes are collected");
    let end = size_header.end_position().unwrap();
    if full.version != 0 || full.flags & !1 != 0 || end.saturating_sub(stream.position()) < 5 {
        return Err(DecoderError::corrupted("Invalid CENC auxiliary sizes header"));
    }
    let default_size = stream.read_u8()?;
    let declared_count = stream.read_u32()?;
    let size_bytes = if default_size == 0 { count as usize } else { 0 };
    if count > MAX_SAMPLES || declared_count != count || end.saturating_sub(stream.position()) != size_bytes {
        return Err(DecoderError::corrupted(
            "CENC auxiliary size count does not match the sample count",
        ));
    }
    let sizes = stream.read_bytes(size_bytes)?;

    stream.seek_to_position(offset_header.content_position)?;
    let (full, _, _) = auxiliary_header(stream, offset_header)?.expect("only CENC auxiliary offsets are collected");
    let end = offset_header.end_position().unwrap();
    if full.version > 1 || full.flags & !1 != 0 || end.saturating_sub(stream.position()) < 4 {
        return Err(DecoderError::corrupted("Invalid CENC auxiliary offsets header"));
    }
    let offsets_count = stream.read_u32()? as usize;
    let offset_width = if full.version == 0 { 4 } else { 8 };
    // One offset describes a continuous block. Otherwise there is one per chunk or per track run.
    let valid_offset_count = match offsets_count {
        0 => count == 0,
        1 => true,
        n => n == block_count,
    };
    if !valid_offset_count || offsets_count.checked_mul(offset_width) != Some(end.saturating_sub(stream.position())) {
        return Err(DecoderError::corrupted("Invalid number of CENC auxiliary offsets"));
    }
    let mut offsets = Vec::new();
    decoder_try_alloc!(offsets.try_reserve_exact(offsets_count));
    for _ in 0..offsets_count {
        let offset = if full.version == 0 {
            u64::from(stream.read_u32()?)
        } else {
            stream.read_u64()?
        };
        let position = usize::try_from(offset)
            .ok()
            .and_then(|offset| base_position.checked_add(offset))
            .filter(|position| *position <= i64::MAX as usize)
            .ok_or_else(|| DecoderError::corrupted("CENC auxiliary offset is too large"))?;
        offsets.push(position);
    }

    Ok(AuxiliaryTables {
        default_size,
        sizes,
        offsets: offsets.into_boxed_slice(),
    })
}
