/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <ContentDecryptionModule/OutputProtection.h>
#include <ContentDecryptionModule/OutputRoute.h>
#include <LibCore/EventLoop.h>
#include <LibCore/System.h>
#include <LibMain/Main.h>
#include <LibSandbox/Sandbox.h>
#include <fcntl.h>

ErrorOr<int> ladybird_main(Main::Arguments)
{
    using namespace ContentDecryptionModule;
    Core::EventLoop::initialize_for_current_thread();
    auto pipe = TRY(Core::System::pipe2(O_CLOEXEC | O_NONBLOCK));
    TRY(Sandbox::configure_runtime());
    TRY(Sandbox::apply_macos_sandbox({ .system_services = session_output_services }));

    OutputProtection output;
    bool invalidated = false;
    output.watch_route(move(pipe[0]), [&] { invalidated = true; });
    VERIFY(output.check() == NativeOutputBlock::NoAuthorizedRoute);

    // A 2x2 I420 image and one silent stereo S16 frame with a CDM timestamp and byte count.
    u8 video[] { 16, 82, 145, 235, 128, 128 };
    u8 audio[20] {};
    audio[8] = 4;
    VERIFY(output.enqueue_fixture_video(video, 100000));
    VERIFY(output.enqueue_fixture_audio(audio, 2, 48000));
    output.flush();
    VERIFY(output.enqueue_fixture_audio(audio, 2, 48000));
    VERIFY(output.enqueue_fixture_video(video, 100000));

    // A pending notification must block the next submission before the event loop wakes up.
    u8 signal = 1;
    auto written = TRY(Core::System::write(pipe[1].fd(), { &signal, 1 }));
    VERIFY(written == 1);
    VERIFY(!output.enqueue_fixture_video(video, 200000));
    VERIFY(invalidated);
    VERIFY(!output.enqueue_fixture_audio(audio, 2, 48000));
    VERIFY(output.check() == NativeOutputBlock::NoAuthorizedRoute);
    return 0;
}
