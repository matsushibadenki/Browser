/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "OutputRoute.h"
#include "ProbeProtocol.h"
#include <LibCore/ArgsParser.h>
#include <LibCore/EventLoop.h>
#include <LibCore/InheritedHandles.h>
#include <LibCore/Process.h>
#include <LibCore/System.h>
#include <LibIPC/StartupTransport.h>
#include <LibIPC/Transport.h>
#include <LibMain/Main.h>
#include <LibSandbox/Sandbox.h>

#if defined(AK_OS_LINUX)
#    include <LibSandbox/Seccomp.h>
#endif

#if defined(LADYBIRD_HAS_WIDEVINE_PROBE)
#    include "ModuleConfig.h"
#    include "WidevineProbe.h"
#endif

namespace ContentDecryptionModule {

static ErrorOr<void> enter_sandbox(StringView mach_server_name, bool serve_session)
{
    TRY(Sandbox::configure_runtime());

#if defined(AK_OS_MACOS)
    Vector<Sandbox::SeatbeltPath> paths;
#    if defined(LADYBIRD_HAS_WIDEVINE_PROBE)
    TRY(Sandbox::add_seatbelt_path_if_exists(paths, LADYBIRD_WIDEVINE_MODULE_PATH ""sv, Sandbox::Access::ReadAndExecute));
    for (auto const& host_file : approved_host_files) {
        TRY(Sandbox::add_seatbelt_path_if_exists(paths, host_file.path, Sandbox::Access::ReadOnly));
        TRY(Sandbox::add_seatbelt_path_if_exists(paths, host_file.signature, Sandbox::Access::ReadOnly));
    }
#    endif
    auto services = serve_session ? session_output_services : Sandbox::SystemService::None;
#    if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    if (serve_session) {
        auto window = Core::take_inherited_handle(fixture_window_handle_name);
        if (!window.is_error()) {
            services = services | Sandbox::SystemService::Display;
            Core::add_inherited_handle(fixture_window_handle_name, window.release_value());
        }
    }
#    endif
    return Sandbox::apply_macos_sandbox({
        .paths = paths.span(),
        .mach_server_name = mach_server_name,
        .system_services = services,
    });
#else
    (void)mach_server_name;
    TRY(Sandbox::install_no_new_privileges());
    Vector<Sandbox::PathRule> paths;
#    if defined(LADYBIRD_HAS_WIDEVINE_PROBE)
    TRY(Sandbox::add_path_if_exists(paths, LADYBIRD_WIDEVINE_MODULE_PATH ""sv, Sandbox::Access::ReadAndExecute));
    for (auto const& host_file : approved_host_files) {
        TRY(Sandbox::add_path_if_exists(paths, host_file.path, Sandbox::Access::ReadOnly));
        TRY(Sandbox::add_path_if_exists(paths, host_file.signature, Sandbox::Access::ReadOnly));
    }
#    endif
    TRY(Sandbox::restrict_filesystem(paths.span()));
    Sandbox::SeccompPolicy policy;
    policy.allow_readonly_file_opens();
    policy.allow_filesystem_metadata_queries();
    policy.allow_file_descriptor_operations();
    if (serve_session)
        policy.allow_ipc();
    policy.allow_common_runtime();
    policy.allow_executable_memory_mappings();
    return policy.install();
#endif
}

}

ErrorOr<int> ladybird_main(Main::Arguments arguments)
{
    using namespace ContentDecryptionModule;
    StringView mach_server_name;
    bool serve_session = false;
    bool unused_disable_sandbox = false;
    bool wait_for_debugger = false;
    int unused_crash_report_fd = -1;
    Core::ArgsParser parser;
    parser.add_option(serve_session, "Serve one private CDM session", "serve-session");
    parser.add_option(mach_server_name, "Browser transport bootstrap service", "mach-server-name", 0, "name");
    parser.add_option(unused_disable_sandbox, "Ignored for this process", "disable-sandbox");
    parser.add_option(wait_for_debugger, "Wait for the debugger", "wait-for-debugger");
    parser.add_option(unused_crash_report_fd, "Inherited crash report descriptor", "crash-report-fd", 0, "fd");
    parser.parse(arguments);
    if (unused_crash_report_fd >= 0)
        TRY(Core::System::close(unused_crash_report_fd));

    auto& loop = Core::EventLoop::initialize_for_current_thread();
    if (serve_session) {
#if defined(LADYBIRD_HAS_WIDEVINE_PROBE)
        TRY(enter_sandbox(mach_server_name, true));
        if (wait_for_debugger)
            Core::Process::wait_for_debugger_and_break();
        Core::Handle output_route_signal;
#    if defined(AK_OS_MACOS)
        output_route_signal = TRY(Core::take_inherited_handle(output_route_handle_name));
#    endif
        return run_configured_session(loop, TRY(IPC::take_over_startup_transport(mach_server_name)), move(output_route_signal));
#else
        return 1;
#endif
    }

    auto report = TRY(Core::take_inherited_handle(report_handle_name));
    auto status = ProbeStatus::NotConfigured;
    if (auto result = enter_sandbox({}, false); result.is_error()) {
        status = ProbeStatus::SandboxFailed;
    } else {
#if defined(LADYBIRD_HAS_WIDEVINE_PROBE)
        status = probe_configured_module(loop);
#else
        (void)loop;
#endif
    }
    ProbeReply reply { protocol_version, to_underlying(status) };
    if (TRY(Core::System::write(report.fd(), reply.span())) != reply.size())
        return Error::from_errno(EIO);
    return 0;
}
