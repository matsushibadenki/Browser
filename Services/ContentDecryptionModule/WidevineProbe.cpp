/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "WidevineProbe.h"
#include "CdmSessionClientEndpoint.h"
#include "CdmSessionServerEndpoint.h"
#include "ProtectedMedia.h"
#include "SessionProtocol.h"
#include <AK/HashMap.h>
#include <AK/Hex.h>
#include <AK/ScopeGuard.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Handle.h>
#include <LibCore/System.h>
#include <LibCore/Timer.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibGfx/Rect.h>
#include <LibIPC/ConnectionFromClient.h>
#include <LibIPC/Transport.h>
#include <content_decryption_module.h>
#include <content_decryption_module_ext.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

namespace ContentDecryptionModule {

static constexpr auto module_path = LADYBIRD_WIDEVINE_MODULE_PATH ""sv;
static constexpr auto key_system = "com.widevine.alpha"sv;
static_assert(Cdm::kIsStable);

static ErrorOr<Core::Handle> open_regular_file(StringView path)
{
    auto file = Core::Handle::adopt(TRY(Core::System::open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)));
    if (!S_ISREG(TRY(Core::System::fstat(file.fd())).st_mode))
        return Error::from_string_literal("CDM verification input must be a regular file");
    return file;
}

static ErrorOr<Core::Handle> verify_module()
{
    auto file = TRY(open_regular_file(module_path));
    auto identity = TRY(Core::System::fstat(file.fd()));
    if (identity.st_size <= 0 || static_cast<u64>(identity.st_size) > 128 * MiB)
        return Error::from_string_literal("Invalid CDM module file");

    Crypto::Hash::Hasher digest(Crypto::Hash::HashKind::SHA256);
    Array<u8, 16 * KiB> bytes;
    auto remaining = static_cast<size_t>(identity.st_size);
    while (remaining > 0) {
        auto count = TRY(Core::System::read(file.fd(), bytes.span().trim(min(remaining, bytes.size()))));
        if (count == 0)
            return Error::from_string_literal("CDM module truncated");
        digest.update(bytes.span().trim(count));
        remaining -= count;
    }
    auto module_digest = digest.finish();
    if (encode_hex(module_digest.bytes()) != LADYBIRD_WIDEVINE_MODULE_SHA256 ""sv)
        return Error::from_string_literal("CDM module digest mismatch");

    // Deploy the provider-approved file in a trusted, non-writable package directory. Check that the path to be
    // handed to the platform loader still identifies the file that was just examined.
    auto path_identity = TRY(Core::System::lstat(module_path));
    if (identity.st_dev != path_identity.st_dev || identity.st_ino != path_identity.st_ino
        || identity.st_size != path_identity.st_size || identity.st_mtime != path_identity.st_mtime
        || identity.st_ctime != path_identity.st_ctime)
        return Error::from_string_literal("CDM module changed while being verified");
    return file;
}

static ErrorOr<bool> verify_host(decltype(&VerifyCdmHost_0) verify)
{
    Vector<Core::Handle> files;
    Vector<cdm::HostFile> host_files;
    for (auto const& approved : approved_host_files) {
        auto file = TRY(open_regular_file(approved.path));
        auto signature = TRY(open_regular_file(approved.signature));
        TRY(host_files.try_empend(approved.path.characters_without_null_termination(), file.fd(), signature.fd()));
        TRY(files.try_append(move(file)));
        TRY(files.try_append(move(signature)));
    }
    // The CDM takes ownership of every descriptor, including if it rejects verification.
    for (auto& file : files)
        (void)file.release();
    return verify(host_files.data(), static_cast<uint32_t>(host_files.size()));
}

class SessionHost;

class SessionServer final : public IPC::ConnectionFromClient<CdmSessionClientEndpoint, CdmSessionServerEndpoint> {
public:
    SessionServer(Core::EventLoop& loop, SessionHost& host, NonnullOwnPtr<IPC::Transport> transport)
        : IPC::ConnectionFromClient<CdmSessionClientEndpoint, CdmSessionServerEndpoint>(*this, move(transport), 0)
        , m_loop(loop)
        , m_host(host)
    {
        set_peer_owns_this_process(true);
    }

private:
    void generate_request(u32 request, u8 kind, ByteBuffer data) override;
    void update(u32 request, ByteBuffer response) override;
    void close_session(u32 request) override;
    void attach_media(IPC::TransportHandle) override;
    void set_video_rect(Gfx::IntRect, Gfx::IntRect, Gfx::IntRect, u64, u64, u64, ByteBuffer) override;
    void die() override { m_loop.quit(0); }

    Core::EventLoop& m_loop;
    SessionHost& m_host;
};

// Both entry points use the same verified module and host. The probe supplies no session connection.
class SessionHost final : public Cdm::Host {
public:
    explicit SessionHost(Core::EventLoop& loop)
        : m_loop(loop)
    {
    }

    void set_instance(Cdm* cdm) { m_instance = cdm; }

    void watch_output_route(Core::Handle signal)
    {
        m_output_protection.watch_route(move(signal), [this] { output_route_changed(); });
    }

    void simulate_output_route_change() { m_output_protection.route_changed(); }
    Optional<ProbeStatus> status() const { return m_status; }
    void attach(NonnullOwnPtr<IPC::Transport> transport)
    {
        m_server = adopt_ref(*new SessionServer(m_loop, *this, move(transport)));
    }

    void generate_request(u32 request, u8 kind, ByteBuffer data)
    {
        if (m_generate_request.has_value() || !m_session_id.is_empty() || m_closed
            || kind != 0 || !valid_input(data) || request == 0) {
            finish(ProbeStatus::InitializationFailed);
            return;
        }
        m_generate_request = request;
        m_initial_data = move(data);
        start_session_if_ready();
    }

    void update(u32 request, ByteBuffer response)
    {
        if (!valid_input(response) || !begin_operation(request, SessionOperation::Update))
            return finish(ProbeStatus::InitializationFailed);
        m_instance->UpdateSession(request, m_session_id.characters(), m_session_id.length(), response.data(), response.size());
    }

    void close_session(u32 request)
    {
        if (!begin_operation(request, SessionOperation::Close))
            return finish(ProbeStatus::InitializationFailed);
        m_closing = true;
        detach_media();
        m_instance->CloseSession(request, m_session_id.characters(), m_session_id.length());
    }

    void set_fixture_output(FixtureOutputReceived fixture_output) { m_fixture_output = fixture_output; }

    void set_video_rect([[maybe_unused]] Gfx::IntRect image, [[maybe_unused]] Gfx::IntRect clip, [[maybe_unused]] Gfx::IntRect controls, [[maybe_unused]] u64 root_namespace, [[maybe_unused]] u64 root_id, [[maybe_unused]] u64 sink, [[maybe_unused]] ReadonlyBytes mask)
    {
#if defined(AK_OS_MACOS) && defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
        if (m_media_decoder && m_fixture_output && !m_failed && !m_closed && !m_closing)
            m_output_protection.set_fixture_video_rect(image, clip, controls, root_namespace, root_id, sink, mask);
#endif
    }

    void attach_media(IPC::TransportHandle handle)
    {
        detach_media();
        if (m_session_id.is_empty() || m_closing || m_closed || m_failed)
            return;
        auto transport = handle.create_transport();
        if (transport.is_error())
            return;
        // A real session needs a provider-bound destination before its first decode.
        // Keep the control channel alive to report the restriction to MediaServer.
        if (!m_fixture_output)
            m_output_protection.request_native_output();
        m_media_decoder = attach_media_decoder(*m_instance, transport.release_value(), m_output_protection, m_fixture_output);
#if defined(AK_OS_MACOS) && defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
        if (m_fixture_output && m_output_protection.has_fixture_window())
            m_server->async_request_video_rect(getenv("LADYBIRD_TEST_CDM_MASK") != nullptr);
#endif
        // An initial denial is returned with the first sample. An unsolicited
        // revocation here can arrive before MediaServer has installed its observer.
        if (!m_output_protection.may_use_fixture_sink())
            check_current_output_route();
        if (m_route_revoked)
            revoke_media_output(*m_media_decoder);
    }

    void detach_media()
    {
        m_output_protection.flush();
        detach_media_decoder(m_media_decoder);
    }

    cdm::Buffer* Allocate(uint32_t capacity) override
    {
        return m_media_decoder ? allocate_fixture_decode_buffer(*m_media_decoder, capacity) : nullptr;
    }
    cdm::Time GetCurrentWallTime() override
    {
        timespec now {};
        if (clock_gettime(CLOCK_REALTIME, &now) < 0)
            return 0;
        return static_cast<double>(now.tv_sec) + static_cast<double>(now.tv_nsec) / 1'000'000'000;
    }
    void SetTimer(int64_t delay_ms, void* context) override
    {
        if (m_timers.size() >= 64 || delay_ms < 0 || delay_ms > 24 * 60 * 60 * 1000)
            return finish(ProbeStatus::InitializationFailed);
        auto id = ++m_timer_id;
        auto timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(delay_ms), [this, id, context] {
            auto timer = m_timers.take(id);
            if (m_instance && !m_failed)
                m_instance->TimerExpired(context);
        });
        m_timers.set(id, timer);
        timer->start();
    }

    void OnInitialized(bool success) override
    {
        if (!success || m_status.has_value())
            return finish(ProbeStatus::InitializationFailed);
        if (!m_server)
            return finish(ProbeStatus::Initialized);
        m_status = ProbeStatus::Initialized;
        start_session_if_ready();
    }

    void OnResolveKeyStatusPromise(uint32_t, cdm::KeyStatus) override { unexpected_media_callback(); }

    void OnResolveNewSessionPromise(uint32_t request, char const* id, uint32_t size) override
    {
        if (!m_server || m_failed || m_generate_request != request || !m_session_id.is_empty()
            || !id || size == 0 || size > maximum_session_id_bytes)
            return unexpected_media_callback();
        auto bytes = ByteBuffer::copy({ reinterpret_cast<u8 const*>(id), size });
        if (bytes.is_error())
            return unexpected_media_callback();
        m_session_id = ByteString(id, size);
        m_generate_request.clear();
        m_server->async_operation_complete(request, to_underlying(SessionError::None), bytes.value().bytes());
    }

    void OnResolvePromise(uint32_t request) override
    {
        if (!m_server || m_failed || !m_pending_operations.remove(request))
            return unexpected_media_callback();
        m_server->async_operation_complete(request, to_underlying(SessionError::None), {});
    }

    void OnRejectPromise(uint32_t request, cdm::Exception exception, uint32_t, char const*, uint32_t) override
    {
        if (!m_server || m_failed)
            return unexpected_media_callback();
        if (m_generate_request == request) {
            m_generate_request.clear();
        } else if (auto operation = m_pending_operations.take(request); operation.has_value()) {
            if (*operation == SessionOperation::Close)
                m_closing = false;
        } else {
            return unexpected_media_callback();
        }
        SessionError error = SessionError::InvalidState;
        switch (exception) {
        case cdm::kExceptionTypeError:
            error = SessionError::TypeError;
            break;
        case cdm::kExceptionNotSupportedError:
            error = SessionError::NotSupported;
            break;
        case cdm::kExceptionInvalidStateError:
            break;
        case cdm::kExceptionQuotaExceededError:
            error = SessionError::QuotaExceeded;
            break;
        }
        m_server->async_operation_complete(request, to_underlying(error), {});
    }

    void OnSessionMessage(char const* id, uint32_t size, cdm::MessageType type, char const* message, uint32_t message_size) override
    {
        if (!matches_session(id, size) || !message || message_size == 0 || message_size > maximum_license_bytes
            || type > cdm::kIndividualizationRequest)
            return unexpected_media_callback();
        auto bytes = ByteBuffer::copy({ reinterpret_cast<u8 const*>(message), message_size });
        if (bytes.is_error())
            return unexpected_media_callback();
        m_server->async_license_message(static_cast<u8>(type), bytes.value().bytes());
    }

    void OnSessionKeysChange(char const* id, uint32_t size, bool, cdm::KeyInformation const* keys, uint32_t count) override
    {
        if (!matches_session(id, size) || count > maximum_key_count || (count > 0 && !keys))
            return unexpected_media_callback();
        Vector<ByteBuffer> ids;
        Vector<u8> statuses;
        for (u32 i = 0; i < count; ++i) {
            auto const& key = keys[i];
            if (!key.key_id || key.key_id_size == 0 || key.key_id_size > maximum_key_id_bytes)
                return unexpected_media_callback();
            auto data = ByteBuffer::copy({ key.key_id, key.key_id_size });
            if (data.is_error())
                return unexpected_media_callback();
            ids.append(data.release_value());
            auto status = key.status <= cdm::kReleased ? key.status : cdm::kInternalError;
            statuses.append(static_cast<u8>(status));
        }
        m_server->async_keys_changed(move(ids), move(statuses));
    }

    void OnExpirationChange(char const* id, uint32_t size, cdm::Time expiry) override
    {
        if (!matches_session(id, size))
            return unexpected_media_callback();
        m_server->async_expiration_changed(expiry);
    }

    void OnSessionClosed(char const* id, uint32_t size) override
    {
        if (!matches_session(id, size))
            return unexpected_media_callback();
        m_closed = true;
        m_output_protection.flush();
        if (m_media_decoder)
            m_media_decoder->shutdown();
        m_server->async_session_closed();
    }

    void OnDeferredInitializationDone(cdm::StreamType, cdm::Status) override { unexpected_media_callback(); }
    void SendPlatformChallenge(char const*, uint32_t, char const*, uint32_t) override { finish(ProbeStatus::HostCapabilityUnavailable); }
    void EnableOutputProtection(uint32_t) override
    {
        if (!m_server)
            return finish(ProbeStatus::HostCapabilityUnavailable);
        m_output_protection.request_native_output();
    }

    void QueryOutputProtectionStatus() override
    {
        if (!m_server)
            return finish(ProbeStatus::HostCapabilityUnavailable);
        m_output_protection.request_native_output();
        if (m_pending_output_queries >= maximum_pending_operations)
            return finish(ProbeStatus::HostCapabilityUnavailable);
        ++m_pending_output_queries;
        // The CDM can call this from inside InitializeDecoder or DecryptAndDecode. Keep the
        // callback out of the initiating ABI call. The loop is owned by this host's entry point.
        m_loop.deferred_invoke([this] {
            if (m_failed || m_closed || !m_instance)
                return;
            check_current_output_route();
            --m_pending_output_queries;
            m_instance->OnQueryOutputProtectionStatus(cdm::kQueryFailed, 0, 0);
        });
    }
    cdm::FileIO* CreateFileIO(cdm::FileIOClient*) override { return nullptr; }
    void RequestStorageId(uint32_t) override { finish(ProbeStatus::HostCapabilityUnavailable); }
#if LADYBIRD_WIDEVINE_INTERFACE_VERSION >= 11
    void ReportMetrics(cdm::MetricName, uint64_t) override { }
#endif

private:
    void check_current_output_route()
    {
        switch (m_output_protection.check()) {
        case NativeOutputBlock::NoAuthorizedRoute:
            dbgln("CDM output protection: no provider-approved presentation route");
            break;
        case NativeOutputBlock::CaptureProtectionUnavailable:
            dbgln("CDM output protection: macOS capture protection unavailable");
            break;
        case NativeOutputBlock::ExternalProtectionInsufficient:
            dbgln("CDM output protection: macOS obscures the protected video output");
            break;
        case NativeOutputBlock::AudioRendererUnavailable:
            dbgln("CDM output protection: macOS audio renderer unavailable");
            break;
        case NativeOutputBlock::VideoRendererUnavailable:
            dbgln("CDM output protection: macOS video renderer unavailable");
            break;
        case NativeOutputBlock::SynchronizerUnavailable:
            dbgln("CDM output protection: macOS renderer synchronization unavailable");
            break;
        }
    }

    void output_route_changed()
    {
        if (m_route_revoked || m_route_check_pending)
            return;

        m_route_check_pending = true;
        // The pipe may be noticed by Allocate or at the end of a decode. Leave the ABI
        // call first, so no decoder is reset while vendor code still holds its output.
        m_loop.deferred_invoke([this] {
            m_route_check_pending = false;
            if (m_failed || m_closing || m_closed || !m_instance)
                return;
            check_current_output_route();
            m_route_revoked = true;
            if (m_media_decoder)
                revoke_media_output(*m_media_decoder);
        });
    }

    static bool valid_input(ByteBuffer const& buffer)
    {
        return !buffer.is_empty() && buffer.size() <= maximum_license_bytes;
    }

    bool matches_session(char const* id, u32 size) const
    {
        return m_server && !m_failed && !m_closed && !m_session_id.is_empty() && id
            && size == m_session_id.length() && m_session_id.view() == StringView(id, size);
    }

    bool begin_operation(u32 request, SessionOperation operation)
    {
        if (request == 0 || m_closing || m_closed || m_session_id.is_empty() || m_failed
            || m_pending_operations.size() >= maximum_pending_operations || m_pending_operations.contains(request))
            return false;
        m_pending_operations.set(request, operation);
        return true;
    }

    void start_session_if_ready()
    {
        if (m_status != ProbeStatus::Initialized || !m_generate_request.has_value() || m_initial_data.is_empty())
            return;
        auto data = move(m_initial_data);
        m_instance->CreateSessionAndGenerateRequest(*m_generate_request, cdm::kTemporary, cdm::kCenc, data.data(), data.size());
    }

    void unexpected_media_callback() { finish(ProbeStatus::InitializationFailed); }

    void finish(ProbeStatus status)
    {
        if (m_failed || (!m_server && m_status.has_value()))
            return;
        m_failed = status != ProbeStatus::Initialized;
        m_status = status;
        m_loop.quit(0);
    }

    Core::EventLoop& m_loop;
    Cdm* m_instance { nullptr };
    Optional<ProbeStatus> m_status;
    RefPtr<SessionServer> m_server;
    OutputProtection m_output_protection;
    RefPtr<IPC::ConnectionBase> m_media_decoder;
    size_t m_pending_output_queries { 0 };
    FixtureOutputReceived m_fixture_output { nullptr };
    bool m_route_check_pending { false };
    bool m_route_revoked { false };
    bool m_failed { false };
    bool m_closing { false };
    bool m_closed { false };
    Optional<u32> m_generate_request;
    ByteBuffer m_initial_data;
    ByteString m_session_id;
    HashMap<u32, SessionOperation> m_pending_operations;
    HashMap<u64, NonnullRefPtr<Core::Timer>> m_timers;
    u64 m_timer_id { 0 };
};

void SessionServer::generate_request(u32 request, u8 kind, ByteBuffer data)
{
    m_host.generate_request(request, kind, move(data));
}

void SessionServer::update(u32 request, ByteBuffer response)
{
    m_host.update(request, move(response));
}

void SessionServer::close_session(u32 request)
{
    m_host.close_session(request);
}

void SessionServer::set_video_rect(Gfx::IntRect image, Gfx::IntRect clip, Gfx::IntRect controls, u64 root_namespace, u64 root_id, u64 sink, ByteBuffer mask)
{
    m_host.set_video_rect(image, clip, controls, root_namespace, root_id, sink, mask);
}

void SessionServer::attach_media(IPC::TransportHandle handle)
{
    m_host.attach_media(move(handle));
}

static ProbeStatus run_configured_module(Core::EventLoop& loop, OwnPtr<IPC::Transport> transport, Core::Handle output_route_signal = {})
{
    auto verified = verify_module();
    if (verified.is_error())
        return ProbeStatus::ModuleUntrusted;
    auto* library = dlopen(module_path.characters_without_null_termination(), RTLD_LOCAL | RTLD_NOW);
    if (!library)
        return ProbeStatus::ModuleLoadFailed;
    ScopeGuard close_library = [&] { dlclose(library); };

#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    // The test-only EME key system must never open sessions against a licensed module.
    if (transport && !dlsym(library, "LadybirdCdmSessionFixtureV1"))
        return ProbeStatus::IncompatibleModule;
#endif

#define CDM_STRINGIFY_IMPL(name) #name
#define CDM_STRINGIFY(name) CDM_STRINGIFY_IMPL(name)
    auto initialize = reinterpret_cast<decltype(&INITIALIZE_CDM_MODULE)>(dlsym(library, CDM_STRINGIFY(INITIALIZE_CDM_MODULE)));
#undef CDM_STRINGIFY
#undef CDM_STRINGIFY_IMPL
    auto deinitialize = reinterpret_cast<decltype(&DeinitializeCdmModule)>(dlsym(library, "DeinitializeCdmModule"));
    auto create = reinterpret_cast<decltype(&CreateCdmInstance)>(dlsym(library, "CreateCdmInstance"));
    if (!initialize || !deinitialize || !create)
        return ProbeStatus::IncompatibleModule;

    auto verify = reinterpret_cast<decltype(&VerifyCdmHost_0)>(dlsym(library, "VerifyCdmHost_0"));
    if (verify) {
        if (approved_host_files.empty())
            return ProbeStatus::HostVerificationRequired;
        auto accepted = verify_host(verify);
        if (accepted.is_error() || !accepted.value())
            return ProbeStatus::HostVerificationFailed;
    } else if (!approved_host_files.empty()) {
        return ProbeStatus::IncompatibleModule;
    }
    initialize();
    ScopeGuard shutdown_module = [&] { deinitialize(); };

    SessionHost host(loop);
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    if (transport)
        host.set_fixture_output(reinterpret_cast<FixtureOutputReceived>(dlsym(library, "LadybirdCdmFixtureDidConsumeOutputV1")));
#endif
    bool serve_session = !!transport;
    if (transport) {
        host.attach(transport.release_nonnull());
        host.watch_output_route(move(output_route_signal));
    }
    auto get_host = [](int version, void* context) -> void* {
        return version == Cdm::Host::kVersion ? static_cast<Cdm::Host*>(static_cast<SessionHost*>(context)) : nullptr;
    };
    auto* instance = static_cast<Cdm*>(create(Cdm::kVersion, key_system.characters_without_null_termination(), key_system.length(), get_host, &host));
    if (!instance)
        return ProbeStatus::IncompatibleModule;
    ScopeGuard destroy_instance = [&] {
        host.detach_media();
        instance->Destroy();
    };
    host.set_instance(instance);
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    if (serve_session) {
        using RegisterFixtureRouteChange = void (*)(Cdm*, void (*)(void*), void*);
        if (auto register_change = reinterpret_cast<RegisterFixtureRouteChange>(dlsym(library, "LadybirdCdmFixtureRegisterRouteChangeV1"))) {
            register_change(instance, [](void* context) { static_cast<SessionHost*>(context)->simulate_output_route_change(); }, &host);
        }
    }
#endif
    instance->Initialize(false, false, false);
    if (!host.status().has_value() || (serve_session && host.status() == ProbeStatus::Initialized))
        loop.exec();
    return host.status().value_or(ProbeStatus::InitializationFailed);
}

ProbeStatus probe_configured_module(Core::EventLoop& loop)
{
    return run_configured_module(loop, {});
}

int run_configured_session(Core::EventLoop& loop, NonnullOwnPtr<IPC::Transport> transport, Core::Handle output_route_signal)
{
    // The process exists for this connection alone. The IO thread can end it if vendor code has
    // blocked the main thread when the renderer drops the channel.
    transport->set_incoming_message_observer([](ReadonlyBytes message) {
        if (message.is_empty())
            _exit(0);
    });
    return run_configured_module(loop, move(transport), move(output_route_signal)) == ProbeStatus::Initialized ? 0 : 1;
}

}
