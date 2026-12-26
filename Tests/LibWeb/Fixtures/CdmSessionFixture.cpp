/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <chrono>
#include <content_decryption_module.h>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <thread>

using namespace cdm;

// A synthetic implementation of the public CDM ABI for the EME control path.
class SessionFixture final : public ContentDecryptionModule_11 {
public:
    explicit SessionFixture(Host_11& host)
        : m_host(host)
    {
    }

    void Initialize(bool identifier, bool persistence, bool secure) override
    {
        if (identifier || persistence || secure)
            return m_host.OnInitialized(false);
        m_host.SetTimer(1, this);
    }

    void TimerExpired(void* context) override
    {
        if (context == &m_output_route_timer) {
            simulate_route_change();
            return;
        }
        if (!m_initialized) {
            m_initialized = true;
            m_host.OnInitialized(true);
            return;
        }
        m_host.OnSessionMessage(m_id.data(), m_id.size(), kLicenseRenewal, m_id.data(), m_id.size());
    }

    void CreateSessionAndGenerateRequest(uint32_t promise, SessionType type, InitDataType init_type, uint8_t const* data, uint32_t size) override
    {
        if (type != kTemporary || init_type != kCenc || size != 33)
            return reject(promise);
        char label = static_cast<char>(data[32]);
        if (label == 'q')
            std::abort();
        if (label == 't') {
            std::this_thread::sleep_for(std::chrono::seconds(60));
            return;
        }
        m_id = std::string("fixture-") + label;
        m_host.OnResolveNewSessionPromise(promise, m_id.data(), m_id.size());
        m_host.OnSessionMessage(m_id.data(), m_id.size(), kLicenseRequest, m_id.data(), m_id.size());
        if (label == 'v')
            request_protection();
        if (label == 'o')
            m_host.QueryOutputProtectionStatus();
    }

    void UpdateSession(uint32_t promise, char const* id, uint32_t id_size, uint8_t const* response, uint32_t size) override
    {
        if (m_id != std::string_view(id, id_size) || m_id != std::string_view(reinterpret_cast<char const*>(response), size))
            return reject(promise);
        uint8_t key_id[] { static_cast<uint8_t>(m_id.back()) };
        uint8_t second_key[] { 0x12, static_cast<uint8_t>(m_id.back()) };
        KeyInformation keys[] {
            { key_id, sizeof(key_id), kUsable, 0 },
            { second_key, sizeof(second_key), kOutputRestricted, 0 },
        };
        m_media_key_usable = true;
        m_host.OnExpirationChange(id, id_size, 2'000'000'000);
        m_host.OnSessionKeysChange(id, id_size, true, keys, 2);
        m_host.OnResolvePromise(promise);
        m_host.SetTimer(15, this);
    }

    void CloseSession(uint32_t promise, char const* id, uint32_t size) override
    {
        if (m_id != std::string_view(id, size))
            return reject(promise);
        if (m_id.back() == 'b') {
            m_host.OnResolvePromise(promise);
            m_host.OnSessionClosed(id, size);
        } else {
            m_host.OnSessionClosed(id, size);
            m_host.OnResolvePromise(promise);
        }
    }

    void Destroy() override { delete this; }
    void GetStatusForPolicy(uint32_t promise, Policy const&) override { reject(promise); }
    void SetServerCertificate(uint32_t promise, uint8_t const*, uint32_t) override { reject(promise); }
    void LoadSession(uint32_t promise, SessionType, char const*, uint32_t) override { reject(promise); }
    void RemoveSession(uint32_t promise, char const*, uint32_t) override { reject(promise); }
    Status Decrypt(InputBuffer_2 const&, DecryptedBlock*) override { return kDecryptError; }
    Status InitializeAudioDecoder(AudioDecoderConfig_2 const& config) override
    {
        if (config.codec != kCodecAac || config.channel_count < 1 || config.extra_data_size < 2)
            return kInitializationError;
        m_channels = config.channel_count;
        return kSuccess;
    }

    Status InitializeVideoDecoder(VideoDecoderConfig_2 const& config) override
    {
        if (config.codec != kCodecH264 || config.coded_size.width < 2 || config.coded_size.height < 2
            || config.extra_data_size < 4)
            return kInitializationError;
        if (m_id.back() == 'i')
            request_protection();
        return kSuccess;
    }

    void DeinitializeDecoder(StreamType) override { }
    void ResetDecoder(StreamType stream) override
    {
        if (m_route_changed)
            fixture_message(stream == kStreamTypeVideo ? "route-video-flushed" : "route-audio-flushed");
    }

    Status DecryptAndDecodeFrame(InputBuffer_2 const& input, VideoFrame* video) override
    {
        auto status = validate_sample(input, true);
        if (status != kSuccess)
            return status;
        auto* buffer = m_host.Allocate(6);
        if (!buffer)
            return kDecodeError;
        // Two-by-two I420 test image. The output marker is sent after the host consumes this buffer.
        uint8_t pixels[] { 16, 82, 145, 235, 128, 128 };
        if (m_id.back() == 'w')
            pixels[0] = static_cast<uint8_t>(16 + (input.timestamp / 125000 % 8) * 30);
        std::memcpy(buffer->Data(), pixels, sizeof(pixels));
        buffer->SetSize(sizeof(pixels));
        video->SetFrameBuffer(buffer);
        video->SetFormat(kI420);
        video->SetSize({ 2, 2 });
        video->SetStride(kYPlane, 2);
        video->SetStride(kUPlane, 1);
        video->SetStride(kVPlane, 1);
        video->SetPlaneOffset(kUPlane, 4);
        video->SetPlaneOffset(kVPlane, 5);
        video->SetTimestamp(input.timestamp);
        if (m_id.back() == 'l') {
            fixture_message("decoded-before-protection");
            request_protection();
        }
        if (m_id.back() == 'g' && m_reported_output[1]) {
            fixture_message("route-change-during-video");
            simulate_route_change();
        }
        return kSuccess;
    }

    Status DecryptAndDecodeSamples(InputBuffer_2 const& input, AudioFrames* audio) override
    {
        if (m_id.back() == 'n' && m_reported_output[0]) {
            if (!m_reported_audio_held) {
                fixture_message("route-audio-held");
                m_reported_audio_held = true;
            }
            // Hold the next sample. The output-revoked event must end playback even when
            // the decoder worker will not send another decode request.
            return kNoKey;
        }
        auto status = validate_sample(input, false);
        if (status != kSuccess)
            return status;
        int64_t length = sizeof(int16_t) * m_channels * (m_id.back() == 'w' ? 1024 : 1);
        uint32_t size = 2 * sizeof(int64_t) + length;
        auto* buffer = m_host.Allocate(size);
        if (!buffer)
            return kDecodeError;
        std::memcpy(buffer->Data(), &input.timestamp, sizeof(input.timestamp));
        std::memcpy(buffer->Data() + sizeof(input.timestamp), &length, sizeof(length));
        std::memset(buffer->Data() + 2 * sizeof(int64_t), 0, length);
        buffer->SetSize(size);
        audio->SetFrameBuffer(buffer);
        audio->SetFormat(kAudioFormatS16);
        if (m_id.back() == 'u') {
            fixture_message("decoded-before-protection");
            request_protection();
        }
        return kSuccess;
    }

    void register_route_change(void (*callback)(void*), void* context)
    {
        m_route_change_callback = callback;
        m_route_change_context = context;
    }

    void fixture_output_consumed(uint8_t stream)
    {
        if (m_route_changed) {
            fixture_message("unexpected-output-after-route-change");
            return;
        }
        if (m_reported_output[stream])
            return;
        m_reported_output[stream] = true;
        auto name = stream ? "local-video" : "local-audio";
        m_host.OnSessionMessage(m_id.data(), m_id.size(), kLicenseRenewal, name, std::strlen(name));
        if (m_id.back() == 'n')
            m_host.SetTimer(50, &m_output_route_timer);
    }

    void OnPlatformChallengeResponse(PlatformChallengeResponse const&) override { }
    void OnQueryOutputProtectionStatus(QueryResult result, uint32_t links, uint32_t protection) override
    {
        // Dropping an HDCP preference cannot convert this session back to the synthetic output.
        if (m_id.back() == 'v')
            m_host.EnableOutputProtection(kProtectionNone);
        fixture_message(result == kQueryFailed && links == 0 && protection == 0
                ? "protection-query-failed"
                : "unexpected-protection-status");
    }
    void OnStorageId(uint32_t, uint8_t const*, uint32_t) override { }

private:
    void fixture_message(std::string_view message)
    {
        m_host.OnSessionMessage(m_id.data(), m_id.size(), kLicenseRenewal, message.data(), message.size());
    }

    void simulate_route_change()
    {
        if (!m_route_change_callback) {
            fixture_message("route-injection-unavailable");
            return;
        }
        m_route_changed = true;
        m_route_change_callback(m_route_change_context);
        m_host.QueryOutputProtectionStatus();
    }

    void request_protection()
    {
        m_host.EnableOutputProtection(kProtectionHDCP);
        m_host.QueryOutputProtectionStatus();
    }

    void reject(uint32_t promise) { m_host.OnRejectPromise(promise, kExceptionTypeError, 0, nullptr, 0); }

    Status validate_sample(InputBuffer_2 const& input, bool video)
    {
        if (m_id.empty() || !input.data || input.data_size == 0 || input.key_id_size != 16
            || (input.iv_size != 8 && input.iv_size != 16))
            return kDecodeError;
        for (uint32_t i = 0; i < input.key_id_size; ++i) {
            if (input.key_id[i] != 0x42)
                return kDecodeError;
        }
        if (m_id.back() == 'v' || m_id.back() == 'o' || m_id.back() == 'i')
            fixture_message("unexpected-decode");
        auto expected = m_id.back() == 's' ? EncryptionScheme::kCbcs : EncryptionScheme::kCenc;
        if (input.encryption_scheme != expected || (video && input.num_subsamples == 0))
            return kDecodeError;
        if (expected == EncryptionScheme::kCbcs && video
            && (input.pattern.crypt_byte_block != 1 || input.pattern.skip_byte_block != 9))
            return kDecodeError;
        if (input.num_subsamples != 0) {
            uint64_t size = 0;
            for (uint32_t i = 0; i < input.num_subsamples; ++i)
                size += static_cast<uint64_t>(input.subsamples[i].clear_bytes) + input.subsamples[i].cipher_bytes;
            if (size != input.data_size)
                return kDecodeError;
        }
        if (!m_media_key_usable) {
            if (!m_reported_no_key) {
                m_reported_no_key = true;
                constexpr std::string_view message = "sample-needs-key";
                m_host.OnSessionMessage(m_id.data(), m_id.size(), kLicenseRenewal, message.data(), message.size());
            }
            return kNoKey;
        }
        return kSuccess;
    }

    Host_11& m_host;
    bool m_initialized { false };
    bool m_media_key_usable { false };
    bool m_reported_no_key { false };
    bool m_reported_output[2] {};
    bool m_reported_audio_held { false };
    bool m_route_changed { false };
    int m_output_route_timer { 0 };
    void (*m_route_change_callback)(void*) { nullptr };
    void* m_route_change_context { nullptr };
    uint32_t m_channels { 0 };
    std::string m_id;
};

extern "C" CDM_API void INITIALIZE_CDM_MODULE() { }
extern "C" CDM_API void DeinitializeCdmModule() { }
extern "C" CDM_API void LadybirdCdmSessionFixtureV1() { }

extern "C" CDM_API void* CreateCdmInstance(int version, char const* system, uint32_t size, GetCdmHostFunc get_host, void* context)
{
    if (version != ContentDecryptionModule_11::kVersion || std::string_view(system, size) != "com.widevine.alpha")
        return nullptr;
    auto* host = static_cast<Host_11*>(get_host(Host_11::kVersion, context));
    return host ? new SessionFixture(*host) : nullptr;
}

extern "C" CDM_API void LadybirdCdmFixtureDidConsumeOutputV1(ContentDecryptionModule_11* instance, uint8_t stream)
{
    static_cast<SessionFixture*>(instance)->fixture_output_consumed(stream);
}

extern "C" CDM_API void LadybirdCdmFixtureRegisterRouteChangeV1(ContentDecryptionModule_11* instance, void (*callback)(void*), void* context)
{
    static_cast<SessionFixture*>(instance)->register_route_change(callback, context);
}
