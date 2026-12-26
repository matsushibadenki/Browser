/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "ProbeClient.h"
#include <AK/ScopeGuard.h>
#include <AK/Time.h>
#include <LibCore/Process.h>
#include <LibCore/System.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

namespace ContentDecryptionModule {

static ErrorOr<Core::Process> spawn_probe(Core::Handle const& report)
{
    Core::ProcessSpawnOptions options { .name = "ladybird-cdm"sv };
    options.environment = Vector<ByteString> {};
    options.die_with_parent = true;
    options.inherited_handles.append({ report_handle_name, report });
    auto last_error = Error::from_string_literal("CDM helper not found");
    for (auto const& path : TRY(WebView::get_paths_for_helper_process(options.name))) {
        options.executable = path;
        auto process = Core::Process::spawn(options);
        if (!process.is_error())
            return process.release_value();
        last_error = process.release_error();
    }
    return last_error;
}

ErrorOr<ProbeStatus> probe_widevine()
{
    auto pipe = TRY(Core::System::pipe2(O_CLOEXEC));
    auto process = TRY(spawn_probe(pipe[1]));
    pipe[1].close();
    // The helper may fail to load, or hang in vendor code. Retain a bounded diagnostic lifetime.
    ArmedScopeGuard terminate = [&] {
        (void)process.terminate(Core::Process::TerminationMode::Forceful);
        (void)waitpid(process.pid(), nullptr, WNOHANG);
    };
    auto const deadline = MonotonicTime::now() + AK::Duration::from_milliseconds(deadline_ms);
    ProbeReply reply {};
    size_t received = 0;
    while (received < reply.size()) {
        auto remaining = (deadline - MonotonicTime::now()).to_milliseconds();
        if (remaining <= 0)
            return Error::from_errno(ETIMEDOUT);
        pollfd descriptor { .fd = pipe[0].fd(), .events = POLLIN, .revents = 0 };
        auto ready = Core::System::poll({ &descriptor, 1 }, remaining);
        if (ready.is_error() && ready.error().code() == EINTR)
            continue;
        if (TRY(move(ready)) == 0)
            return Error::from_errno(ETIMEDOUT);
        auto result = Core::System::read(pipe[0].fd(), reply.span().slice(received));
        if (result.is_error() && result.error().code() == EINTR)
            continue;
        auto count = TRY(move(result));
        if (count == 0)
            return Error::from_string_literal("CDM helper exited without a probe reply");
        received += count;
    }

    int status;
    for (;;) {
        auto result = waitpid(process.pid(), &status, WNOHANG);
        if (result == process.pid())
            break;
        if (result < 0 && errno != EINTR) {
            if (errno == ECHILD)
                terminate.disarm();
            return Error::from_syscall("waitpid"sv, errno);
        }
        if (MonotonicTime::now() >= deadline)
            return Error::from_errno(ETIMEDOUT);
        usleep(1000);
    }
    terminate.disarm();
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || reply[0] != protocol_version
        || reply[1] > to_underlying(ProbeStatus::Initialized))
        return Error::from_string_literal("Invalid CDM helper probe reply");
    return static_cast<ProbeStatus>(reply[1]);
}

}
