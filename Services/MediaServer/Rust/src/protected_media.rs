/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::clear_key::{ClearKeyStore, ContentKey, decrypt_sample};
use crate::ipc_types::{cdm_media_client, cdm_media_server};
use ak::time::{Duration, MonotonicTime};
use libipc_rust::transport::Transport;
use libipc_rust::{Connection, EndpointMessage, TransportHandle};
use libmedia_rust::codec_id::CodecID;
use libmedia_rust::coded_frame::CodedFrame;
use libmedia_rust::decoder_error::{DecoderError, DecoderErrorCategory, DecoderErrorOr};
use libmedia_rust::sample_encryption::{InitializationVector, SampleCipher};
use libmedia_rust::track::Track;
use libmedia_rust::track_type::TrackType;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex, RwLock};

#[derive(Default)]
struct Route {
    playing: bool,
    protected: bool,
    cdm: Option<Arc<CdmMedia>>,
    revision: u64,
}

#[derive(Default)]
pub(crate) struct PlaybackDecryption {
    clear_keys: ClearKeyStore,
    route: RwLock<Route>,
}

pub(crate) enum SampleAccess {
    ClearKey(Arc<ContentKey>),
    Protected(Arc<CdmMedia>, u64),
}

pub(crate) enum SampleDelivery {
    Clear(CodedFrame),
    Protected,
    WaitForKey(u64),
}

impl PlaybackDecryption {
    pub(crate) fn set_clear_keys(&self, entries: &[u8]) {
        let route = self.route.read().unwrap();
        if !route.protected {
            self.clear_keys.replace(entries);
        }
    }

    pub(crate) fn set_cdm(
        &self,
        protected: bool,
        handle: Option<TransportHandle>,
        on_revoked: impl Fn() + Send + Sync + 'static,
    ) {
        let cdm = handle
            .and_then(|handle| Transport::from_handle(handle.0).ok())
            .map(|transport| CdmMedia::new(transport, on_revoked));
        let previous = {
            let mut route = self.route.write().unwrap();
            if route.protected != protected {
                // A route switch must never make a previous Clear Key snapshot available to the new route.
                self.clear_keys.replace(&[]);
            }
            route.protected = protected;
            if let Some(cdm) = &cdm {
                cdm.set_playback_state(route.playing, None);
            }
            route.revision = route.revision.wrapping_add(1);
            std::mem::replace(&mut route.cdm, cdm)
        };
        if let Some(previous) = previous {
            previous.connection.close();
        }
    }

    pub(crate) fn keys_changed(&self) {
        let mut route = self.route.write().unwrap();
        route.revision = route.revision.wrapping_add(1);
    }

    pub(crate) fn set_playing(&self, playing: bool) {
        let mut route = self.route.write().unwrap();
        route.playing = playing;
        if let Some(cdm) = &route.cdm {
            cdm.set_playback_state(playing, None);
        }
    }

    pub(crate) fn seek(&self, position: Duration) {
        let route = self.route.read().unwrap();
        if let Some(cdm) = &route.cdm {
            cdm.accepted_ends.lock().unwrap().fill(None);
            cdm.set_playback_state(route.playing, Some(position));
        }
    }

    // The ordinary sinks never see decoded protected frames. They can reach
    // EOF while the CDM still has several seconds of timed samples to present.
    pub(crate) fn protected_end_time(&self) -> Option<Duration> {
        let route = self.route.read().unwrap();
        let cdm = route.cdm.as_ref()?;
        if cdm.revoked.load(Ordering::Acquire) {
            return None;
        }
        let ends = cdm.accepted_ends.lock().unwrap();
        ends.iter().flatten().map(|(_, end)| *end).max()
    }

    pub(crate) fn is_revoked(&self) -> bool {
        self.route
            .read()
            .unwrap()
            .cdm
            .as_ref()
            .is_some_and(|cdm| cdm.revoked.load(Ordering::Acquire))
    }

    pub(crate) fn is_protected(&self) -> bool {
        self.route.read().unwrap().protected
    }

    pub(crate) fn access(&self, key_id: &[u8; 16], wait_after: Option<u64>) -> Option<SampleAccess> {
        let route = self.route.read().unwrap();
        if route.protected {
            if wait_after == Some(route.revision) {
                return None;
            }
            return route
                .cdm
                .as_ref()
                .map(|cdm| SampleAccess::Protected(cdm.clone(), route.revision));
        }
        self.clear_keys.key(key_id).map(SampleAccess::ClearKey)
    }
}

impl SampleAccess {
    pub(crate) fn deliver(self, track: &Track, frame: CodedFrame, seek: u32) -> DecoderErrorOr<SampleDelivery> {
        match self {
            Self::ClearKey(key) => Ok(SampleDelivery::Clear(decrypt_sample(frame, &key)?)),
            Self::Protected(cdm, revision) => cdm.decode(track, &frame, seek, revision),
        }
    }
}

type MediaConnection = Connection<cdm_media_client::Endpoint, cdm_media_server::Endpoint>;

pub(crate) struct CdmMedia {
    connection: Arc<MediaConnection>,
    revoked: Arc<AtomicBool>,
    // Decode workers share a channel. Each waits for its own reply outside the main event loop.
    in_flight: Mutex<()>,
    accepted_ends: Mutex<[Option<(u32, Duration)>; 2]>,
}

impl CdmMedia {
    fn set_playback_state(&self, playing: bool, position: Option<Duration>) {
        if !self.revoked.load(Ordering::Acquire) {
            let _ = self.connection.post(cdm_media_server::messages::SetPlaybackState {
                playing,
                position_us: position.map_or(-1, |time| time.to_microseconds().max(0)),
            });
        }
    }

    fn new(transport: Transport, on_revoked: impl Fn() + Send + Sync + 'static) -> Arc<Self> {
        let revoked = Arc::new(AtomicBool::new(false));
        _ = transport.set_incoming_message_observer(Some(Box::new({
            let revoked = revoked.clone();
            move |bytes| {
                type Revoked = cdm_media_client::messages::OutputRevoked;
                // A status notification may arrive while the decode workers are idle.
                // Look without dequeuing anything that a decode worker is waiting for.
                if bytes.len() == 8
                    && bytes[..4] == Revoked::ENDPOINT_MAGIC.to_ne_bytes()
                    && bytes[4..] == Revoked::MESSAGE_ID.to_ne_bytes()
                    && !revoked.swap(true, Ordering::AcqRel)
                {
                    on_revoked();
                }
            }
        })));
        let (connection, _) = MediaConnection::new(transport, |_| {});
        Arc::new(Self {
            connection,
            revoked,
            in_flight: Mutex::new(()),
            accepted_ends: Mutex::new([None; 2]),
        })
    }

    fn decode(&self, track: &Track, frame: &CodedFrame, seek: u32, revision: u64) -> DecoderErrorOr<SampleDelivery> {
        let sample = frame.encrypted_sample().expect("the frame is encrypted");
        let encryption = &sample.encryption;
        let configuration = frame.new_codec_configuration().unwrap_or_default();
        if sample.ciphertext.is_empty()
            || sample.ciphertext.len() > 4 * 1024 * 1024
            || configuration.len() > 64 * 1024
            || encryption.subsamples.len() > 4096
        {
            return Err(DecoderError::corrupted("Invalid protected media sample size"));
        }
        let (stream, width, height, channels, rate) = match (track.r#type(), frame.codec_id()) {
            (TrackType::Video, CodecID::H264) => (
                1,
                track.video_data().pixel_width.min(u32::MAX.into()) as u32,
                track.video_data().pixel_height.min(u32::MAX.into()) as u32,
                0,
                0,
            ),
            (TrackType::Audio, CodecID::AAC) => {
                let specification = track.audio_data().sample_specification;
                (
                    0,
                    0,
                    0,
                    u32::from(specification.channel_count()),
                    specification.sample_rate(),
                )
            }
            _ => {
                return Err(DecoderError::with_description(
                    DecoderErrorCategory::NotImplemented,
                    "CDM track codec unavailable",
                ));
            }
        };
        let (scheme, iv, crypt_blocks, skip_blocks) = match &encryption.cipher {
            SampleCipher::Cenc(InitializationVector::EightBytes(iv)) => (0, iv.as_slice(), 0, 0),
            SampleCipher::Cenc(InitializationVector::SixteenBytes(iv)) => (0, iv.as_slice(), 0, 0),
            SampleCipher::Cbcs { iv, pattern } => (1, iv.as_slice(), pattern.crypt_blocks, pattern.skip_blocks),
        };
        let (clear_bytes, cipher_bytes) = encryption
            .subsamples
            .iter()
            .map(|entry| (u32::from(entry.clear_bytes), entry.encrypted_bytes))
            .unzip();

        let _slot = self.in_flight.lock().unwrap();
        if self.revoked.load(Ordering::Acquire) {
            return Err(output_restricted());
        }
        self.connection
            .post(cdm_media_server::messages::DecodeSample {
                stream_kind: stream,
                track: track.identifier() as u64,
                seek,
                scheme,
                timestamp: frame.presentation_timestamp().to_microseconds(),
                width,
                height,
                channels,
                rate,
                configuration: configuration.to_vec(),
                key_id: encryption.key_id.to_vec(),
                iv: iv.to_vec(),
                crypt_blocks,
                skip_blocks,
                clear_bytes,
                cipher_bytes,
                ciphertext: sample.ciphertext.to_vec(),
            })
            .map_err(|_| output_unavailable())?;
        let result = self
            .connection
            .wait_for_message::<cdm_media_client::messages::DecodeResult>(Some(
                MonotonicTime::now() + Duration::from_seconds(5),
            ));
        let Ok(result) = result else {
            self.connection.close();
            return Err(output_unavailable());
        };
        if self.revoked.load(Ordering::Acquire) {
            return Err(output_restricted());
        }
        match result.status {
            0 => {
                let mut ends = self.accepted_ends.lock().unwrap();
                let end = &mut ends[stream as usize];
                let timestamp = frame.presentation_timestamp() + frame.duration();
                if end.is_none_or(|(id, previous)| id != seek || timestamp > previous) {
                    *end = Some((seek, timestamp));
                }
                Ok(SampleDelivery::Protected)
            }
            1 => Ok(SampleDelivery::Protected),
            2 => Ok(SampleDelivery::WaitForKey(revision)),
            3 => Err(output_unavailable()),
            5 => Err(output_restricted()),
            _ => Err(DecoderError::corrupted("CDM rejected an encrypted sample")),
        }
    }
}

pub(crate) fn output_restricted() -> DecoderError {
    DecoderError::with_description(
        DecoderErrorCategory::NotImplemented,
        "CDM output protection requirements were not met",
    )
}

fn output_unavailable() -> DecoderError {
    DecoderError::with_description(
        DecoderErrorCategory::NotImplemented,
        "Protected media output is unavailable",
    )
}
