/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "ProtectedMedia.h"
#include "CdmMediaClientEndpoint.h"
#include "CdmMediaServerEndpoint.h"
#include <AK/Array.h>
#include <AK/Memory.h>
#include <AK/NumericLimits.h>
#include <AK/ScopeGuard.h>
#include <LibIPC/ConnectionFromClient.h>
#include <LibIPC/Transport.h>

namespace ContentDecryptionModule {

enum class DecodeResult : u8 {
    OutputAccepted,
    NeedMoreData,
    NoKey,
    OutputUnavailable,
    InvalidSample,
    OutputRestricted,
};

class LocalBuffer final : public cdm::Buffer {
public:
    explicit LocalBuffer(ByteBuffer bytes)
        : m_bytes(move(bytes))
    {
    }

    void Destroy() override
    {
        secure_zero(m_bytes.data(), m_bytes.size());
        delete this;
    }
    u32 Capacity() const override { return m_bytes.size(); }
    u8* Data() override { return m_bytes.data(); }
    u32 Size() const override { return m_size; }
    void SetSize(u32 size) override { m_size = size <= Capacity() ? size : 0; }

private:
    ByteBuffer m_bytes;
    u32 m_size { 0 };
};

class LocalAudioFrames final : public cdm::AudioFrames {
public:
    ~LocalAudioFrames() { SetFrameBuffer(nullptr); }

    void SetFrameBuffer(cdm::Buffer* buffer) override
    {
        if (m_buffer && m_buffer != buffer)
            m_buffer->Destroy();
        m_buffer = buffer;
    }
    cdm::Buffer* FrameBuffer() override { return m_buffer; }
    void SetFormat(cdm::AudioFormat format) override { m_format = format; }
    cdm::AudioFormat Format() const override { return m_format; }

    bool validate(u32 channels)
    {
        if (m_format != cdm::kAudioFormatS16 || !m_buffer || m_buffer->Size() > m_buffer->Capacity())
            return false;
        ReadonlyBytes bytes { m_buffer->Data(), m_buffer->Size() };
        if (bytes.is_empty())
            return false;
        while (!bytes.is_empty()) {
            constexpr size_t header_size = 2 * sizeof(i64);
            if (bytes.size() < header_size)
                return false;
            i64 length;
            memcpy(&length, bytes.data() + sizeof(i64), sizeof(length));
            bytes = bytes.slice(header_size);
            if (length <= 0 || static_cast<u64>(length) > bytes.size() || length % (channels * sizeof(i16)) != 0)
                return false;
            bytes = bytes.slice(length);
        }
        return true;
    }

private:
    cdm::Buffer* m_buffer { nullptr };
    cdm::AudioFormat m_format { cdm::kUnknownAudioFormat };
};

class LocalVideoFrame final : public cdm::VideoFrame {
public:
    ~LocalVideoFrame() { SetFrameBuffer(nullptr); }

    void SetFormat(cdm::VideoFormat format) override { m_format = format; }
    cdm::VideoFormat Format() const override { return m_format; }
    void SetSize(cdm::Size size) override { m_size = size; }
    cdm::Size Size() const override { return m_size; }
    void SetFrameBuffer(cdm::Buffer* buffer) override
    {
        if (m_buffer && m_buffer != buffer)
            m_buffer->Destroy();
        m_buffer = buffer;
    }
    cdm::Buffer* FrameBuffer() override { return m_buffer; }
    void SetPlaneOffset(cdm::VideoPlane plane, u32 offset) override
    {
        if (plane < cdm::kMaxPlanes)
            m_offsets[plane] = offset;
    }
    u32 PlaneOffset(cdm::VideoPlane plane) override { return plane < cdm::kMaxPlanes ? m_offsets[plane] : 0; }
    void SetStride(cdm::VideoPlane plane, u32 stride) override
    {
        if (plane < cdm::kMaxPlanes)
            m_strides[plane] = stride;
    }
    u32 Stride(cdm::VideoPlane plane) override { return plane < cdm::kMaxPlanes ? m_strides[plane] : 0; }
    void SetTimestamp(i64 timestamp) override { m_timestamp = timestamp; }
    i64 Timestamp() const override { return m_timestamp; }

    bool validate(u32 width, u32 height)
    {
        if (m_format != cdm::kI420 || m_size.width <= 0 || m_size.height <= 0
            || static_cast<u32>(m_size.width) > width || static_cast<u32>(m_size.height) > height
            || !m_buffer || m_buffer->Size() > m_buffer->Capacity())
            return false;
        for (u32 plane = 0; plane < cdm::kMaxPlanes; ++plane) {
            auto plane_width = plane == cdm::kYPlane ? m_size.width : (m_size.width + 1) / 2;
            auto plane_height = plane == cdm::kYPlane ? m_size.height : (m_size.height + 1) / 2;
            auto end = static_cast<u64>(m_offsets[plane]) + static_cast<u64>(m_strides[plane]) * (plane_height - 1) + plane_width;
            if (m_strides[plane] < static_cast<u32>(plane_width) || end > m_buffer->Size())
                return false;
        }
        return true;
    }

private:
    cdm::Buffer* m_buffer { nullptr };
    cdm::VideoFormat m_format { cdm::kUnknownVideoFormat };
    cdm::Size m_size {};
    Array<u32, cdm::kMaxPlanes> m_offsets {};
    Array<u32, cdm::kMaxPlanes> m_strides {};
    i64 m_timestamp { 0 };
};

class MediaDecoder final : public IPC::ConnectionFromClient<CdmMediaClientEndpoint, CdmMediaServerEndpoint> {
public:
    MediaDecoder(Cdm& instance, NonnullOwnPtr<IPC::Transport> transport, OutputProtection& output_protection, FixtureOutputReceived consume)
        : IPC::ConnectionFromClient<CdmMediaClientEndpoint, CdmMediaServerEndpoint>(*this, move(transport), 0)
        , m_instance(instance)
        , m_output_protection(output_protection)
        , m_consume_fixture_output(consume)
    {
    }

    ~MediaDecoder()
    {
        reset_decoder(0);
        reset_decoder(1);
    }

    void revoke_output()
    {
        if (m_output_revoked)
            return;
        m_output_revoked = true;
        for (u8 stream = 0; stream < m_decoders.size(); ++stream) {
            if (m_decoders[stream].initialized)
                m_instance.ResetDecoder(stream ? cdm::kStreamTypeVideo : cdm::kStreamTypeAudio);
            reset_decoder(stream);
        }
        // Also notify an idle MediaServer. It may be paused, at end of input, or waiting for a key.
        async_output_revoked();
    }

    cdm::Buffer* allocate(u32 capacity)
    {
        if (m_output_revoked || !m_consume_fixture_output || !m_output_protection.may_use_fixture_sink() || capacity == 0 || capacity > m_allocation_budget)
            return nullptr;
        auto buffer = ByteBuffer::create_zeroed(capacity);
        if (buffer.is_error())
            return nullptr;
        m_allocation_budget -= capacity;
        return new (nothrow) LocalBuffer(buffer.release_value());
    }

private:
    struct DecoderState {
        u64 track { 0 };
        u32 seek { 0 };
        cdm::EncryptionScheme scheme { cdm::EncryptionScheme::kUnencrypted };
        u32 width { 0 };
        u32 height { 0 };
        u32 channels { 0 };
        u32 rate { 0 };
        ByteBuffer configuration;
        bool initialized { false };
    };

    void die() override { }

    void set_playback_state([[maybe_unused]] bool playing, [[maybe_unused]] i64 position_us) override
    {
#if defined(AK_OS_MACOS) && defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
        if (m_consume_fixture_output && !m_output_revoked && m_output_protection.may_use_fixture_sink())
            m_output_protection.set_fixture_playback_state(playing, position_us);
#endif
    }

    void reset_decoder(u8 stream)
    {
        auto& state = m_decoders[stream];
        if (state.initialized) {
            m_instance.DeinitializeDecoder(stream ? cdm::kStreamTypeVideo : cdm::kStreamTypeAudio);
            state.initialized = false;
        }
    }

    static cdm::VideoCodecProfile h264_profile(ReadonlyBytes configuration)
    {
        if (configuration.size() < 4 || configuration[0] != 1)
            return cdm::kUnknownVideoCodecProfile;
        switch (configuration[1]) {
        case 66:
            return cdm::kH264ProfileBaseline;
        case 77:
            return cdm::kH264ProfileMain;
        case 100:
            return cdm::kH264ProfileHigh;
        default:
            return cdm::kUnknownVideoCodecProfile;
        }
    }

    cdm::Status initialize_decoder(u8 stream, DecoderState& state)
    {
        if (stream == 0) {
            return m_instance.InitializeAudioDecoder({
                cdm::kCodecAac,
                static_cast<i32>(state.channels),
                16,
                static_cast<i32>(state.rate),
                state.configuration.data(),
                static_cast<u32>(state.configuration.size()),
                state.scheme,
            });
        }
        auto profile = h264_profile(state.configuration.bytes());
        if (profile == cdm::kUnknownVideoCodecProfile)
            return cdm::kInitializationError;
        return m_instance.InitializeVideoDecoder({
            cdm::kCodecH264,
            profile,
            cdm::kI420,
            { static_cast<i32>(state.width), static_cast<i32>(state.height) },
            state.configuration.data(),
            static_cast<u32>(state.configuration.size()),
            state.scheme,
        });
    }

    bool configure_decoder(u8 stream, u64 track, u32 seek, cdm::EncryptionScheme scheme, u32 width, u32 height, u32 channels, u32 rate, ByteBuffer configuration)
    {
        auto& state = m_decoders[stream];
        if (state.track != track && configuration.is_empty())
            return false;
        if (state.initialized && state.track == track && state.scheme == scheme && state.width == width && state.height == height
            && state.channels == channels && state.rate == rate && (configuration.is_empty() || configuration == state.configuration)) {
            if (seek != state.seek) {
#if defined(AK_OS_MACOS) && defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
                m_output_protection.reset_fixture_stream(stream);
#else
                m_output_protection.flush();
#endif
                m_instance.ResetDecoder(stream ? cdm::kStreamTypeVideo : cdm::kStreamTypeAudio);
                state.seek = seek;
            }
            return true;
        }
        reset_decoder(stream);
        if (!configuration.is_empty())
            state.configuration = move(configuration);
        if (state.configuration.is_empty())
            return false;
        state.track = track;
        state.seek = seek;
        state.scheme = scheme;
        state.width = width;
        state.height = height;
        state.channels = channels;
        state.rate = rate;
        state.initialized = initialize_decoder(stream, state) == cdm::kSuccess;
        return state.initialized;
    }

    void decode_sample(u8 stream, u64 track, u32 seek, u8 scheme, i64 timestamp, u32 width, u32 height, u32 channels, u32 rate, ByteBuffer configuration,
        ByteBuffer key_id, ByteBuffer iv, u8 crypt_blocks, u8 skip_blocks, Vector<u32> clear_bytes, Vector<u32> cipher_bytes, ByteBuffer ciphertext) override
    {
        auto finish = [&](DecodeResult result) { async_decode_result(to_underlying(result)); };
        if (m_output_revoked || !m_consume_fixture_output || !m_output_protection.may_use_fixture_sink())
            return finish(DecodeResult::OutputRestricted);
        if (stream > 1 || scheme > 1 || key_id.size() != 16
            || (iv.size() != 16 && !(scheme == 0 && iv.size() == 8))
            || crypt_blocks > 15 || skip_blocks > 15 || (scheme == 0 && (crypt_blocks || skip_blocks))
            || clear_bytes.size() != cipher_bytes.size() || clear_bytes.size() > 4096
            || ciphertext.is_empty() || ciphertext.size() > 4 * MiB || configuration.size() > 64 * KiB)
            return finish(DecodeResult::InvalidSample);

        bool valid_configuration = stream == 0
            ? width == 0 && height == 0 && channels > 0 && channels <= 8 && rate >= 8000 && rate <= 192000
            : channels == 0 && rate == 0 && width > 0 && height > 0 && width <= 8192 && height <= 8192;
        if (!valid_configuration)
            return finish(DecodeResult::InvalidSample);

        Vector<cdm::SubsampleEntry, 16> subsamples;
        u64 sample_size = 0;
        for (size_t i = 0; i < clear_bytes.size(); ++i) {
            if (clear_bytes[i] > NumericLimits<u16>::max())
                return finish(DecodeResult::InvalidSample);
            sample_size += static_cast<u64>(clear_bytes[i]) + cipher_bytes[i];
            subsamples.append({ clear_bytes[i], cipher_bytes[i] });
        }
        if (!subsamples.is_empty() && sample_size != ciphertext.size())
            return finish(DecodeResult::InvalidSample);

        auto encryption_scheme = scheme == 0 ? cdm::EncryptionScheme::kCenc : cdm::EncryptionScheme::kCbcs;
        // Allocation is restricted to decoder calls on the helper's event thread.
        m_allocation_budget = 16 * MiB;
        ScopeGuard reset_budget = [&] { m_allocation_budget = 0; };
        auto decoder_ready = configure_decoder(stream, track, seek, encryption_scheme, width, height, channels, rate, move(configuration));
        if (!m_output_protection.may_use_fixture_sink())
            return finish(DecodeResult::OutputRestricted);
        if (!decoder_ready)
            return finish(DecodeResult::OutputUnavailable);

        cdm::InputBuffer_2 input {
            ciphertext.data(),
            static_cast<u32>(ciphertext.size()),
            encryption_scheme,
            key_id.data(),
            static_cast<u32>(key_id.size()),
            iv.data(),
            static_cast<u32>(iv.size()),
            subsamples.is_empty() ? nullptr : subsamples.data(),
            static_cast<u32>(subsamples.size()),
            { crypt_blocks, skip_blocks },
            timestamp,
        };
        cdm::Status status;
        bool valid_output = false;
        if (stream == 0) {
            LocalAudioFrames audio;
            status = m_instance.DecryptAndDecodeSamples(input, &audio);
            valid_output = status == cdm::kSuccess && audio.validate(channels);
#if defined(AK_OS_MACOS) && defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
            if (valid_output && m_output_protection.may_use_fixture_sink()) {
                auto* buffer = audio.FrameBuffer();
                if (!m_output_protection.enqueue_fixture_audio({ buffer->Data(), buffer->Size() }, channels, rate))
                    m_output_protection.route_changed();
            }
#endif
        } else {
            LocalVideoFrame video;
            status = m_instance.DecryptAndDecodeFrame(input, &video);
            valid_output = status == cdm::kSuccess && video.validate(width, height);
#if defined(AK_OS_MACOS) && defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
            if (valid_output && m_output_protection.may_use_fixture_sink()) {
                auto* buffer = video.FrameBuffer();
                if (!m_output_protection.enqueue_fixture_video({ buffer->Data(), buffer->Size() }, video.Timestamp()))
                    m_output_protection.route_changed();
            }
#endif
        }
        // A CDM can ask for protection during decode. Local frame destructors have already
        // discarded any buffers, so no output survives a late protection request.
        if (!m_output_protection.may_use_fixture_sink())
            return finish(DecodeResult::OutputRestricted);
        if (valid_output) {
            // Only the fixture is notified, and only after the local buffer has been validated and destroyed.
            m_consume_fixture_output(&m_instance, stream);
            return finish(DecodeResult::OutputAccepted);
        }
        if (status == cdm::kNoKey)
            return finish(DecodeResult::NoKey);
        if (status == cdm::kNeedMoreData)
            return finish(DecodeResult::NeedMoreData);
        return finish(DecodeResult::InvalidSample);
    }

    Cdm& m_instance;
    OutputProtection& m_output_protection;
    FixtureOutputReceived m_consume_fixture_output;
    Array<DecoderState, 2> m_decoders;
    u32 m_allocation_budget { 0 };
    bool m_output_revoked { false };
};

NonnullRefPtr<IPC::ConnectionBase> attach_media_decoder(Cdm& instance, NonnullOwnPtr<IPC::Transport> transport, OutputProtection& output_protection, FixtureOutputReceived consume)
{
    return adopt_ref(*new MediaDecoder(instance, move(transport), output_protection, consume));
}

void detach_media_decoder(RefPtr<IPC::ConnectionBase>& decoder)
{
    if (auto previous = move(decoder))
        previous->shutdown();
}

void revoke_media_output(IPC::ConnectionBase& decoder)
{
    static_cast<MediaDecoder&>(decoder).revoke_output();
}

cdm::Buffer* allocate_fixture_decode_buffer(IPC::ConnectionBase& decoder, u32 capacity)
{
    return static_cast<MediaDecoder&>(decoder).allocate(capacity);
}

}
