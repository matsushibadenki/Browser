/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/Mutex.h>
#include <AK/NeverDestroyed.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreGraphics/CoreGraphics.h>
#include <LibCore/System.h>
#include <LibWebView/CdmOutputRouteMonitorMac.h>
#include <fcntl.h>
#include <unistd.h>

namespace WebView {

namespace {

struct Watch {
    u64 renderer;
    Core::Handle writer;
};

// Core Graphics and Core Audio can call off the Browser's event loop. Send only an
// invalidation, with no device names or claimed protection state, directly to each helper.
struct OutputRouteMonitor {
    Mutex mutex;
    HashMap<u64, Watch> watches;

    void invalidate(Optional<u64> renderer = {})
    {
        MutexLocker locker(mutex);
        watches.remove_all_matching([&](auto const&, Watch const& watch) {
            if (renderer.has_value() && watch.renderer != *renderer)
                return false;
            u8 signal = 1;
            for (;;) {
                if (::write(watch.writer.fd(), &signal, sizeof(signal)) == sizeof(signal))
                    return false;
                if (errno == EINTR)
                    continue;
                // A full pipe already carries an invalidation. Close on other write failures
                // so that the helper sees EOF and loses its authorization to output.
                return errno != EAGAIN && errno != EWOULDBLOCK;
            }
        });
    }
};

static NeverDestroyed<OutputRouteMonitor> s_monitor;

static void display_reconfigured(CGDirectDisplayID, CGDisplayChangeSummaryFlags, void*)
{
    // Also invalidate at the beginning of reconfiguration, before the new route can present.
    s_monitor->invalidate();
}

static OSStatus audio_route_changed(AudioObjectID, UInt32, AudioObjectPropertyAddress const*, void*)
{
    s_monitor->invalidate();
    return noErr;
}

static bool install_platform_watchers()
{
    if (CGDisplayRegisterReconfigurationCallback(display_reconfigured, nullptr) != kCGErrorSuccess)
        return false;
    AudioObjectPropertyAddress default_output { kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    if (AudioObjectAddPropertyListener(kAudioObjectSystemObject, &default_output, audio_route_changed, nullptr) != noErr) {
        CGDisplayRemoveReconfigurationCallback(display_reconfigured, nullptr);
        return false;
    }
    return true;
}

}

ErrorOr<Array<Core::Handle, 2>> create_cdm_output_route_pipe()
{
    auto pipe = TRY(Core::System::pipe2(O_CLOEXEC | O_NONBLOCK, Core::System::PipeReadEnd::ReadExternally));
    TRY(Core::System::fcntl(pipe[1].fd(), F_SETNOSIGPIPE, 1));
    // One pair of OS registrations per Browser process. The callbacks refer to the process-lifetime monitor.
    static bool const watching = install_platform_watchers();
    if (!watching)
        return Error::from_string_literal("Unable to watch macOS protected output routes");
    return pipe;
}

void watch_cdm_output_route(u64 child, u64 renderer, Core::Handle writer)
{
    MutexLocker locker(s_monitor->mutex);
    s_monitor->watches.set(child, Watch { renderer, move(writer) });
}

void forget_cdm_output_route(u64 child)
{
    MutexLocker locker(s_monitor->mutex);
    s_monitor->watches.remove(child);
}

void cdm_window_display_changed(u64 renderer)
{
    s_monitor->invalidate(renderer);
}

}
