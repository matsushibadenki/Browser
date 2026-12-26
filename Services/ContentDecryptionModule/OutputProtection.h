/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/OwnPtr.h>
#include <AK/Span.h>
#include <LibCore/Handle.h>
#include <LibCore/Notifier.h>
#include <LibGfx/Rect.h>

namespace ContentDecryptionModule {

enum class NativeOutputBlock : u8 {
    NoAuthorizedRoute,
    CaptureProtectionUnavailable,
    ExternalProtectionInsufficient,
    AudioRendererUnavailable,
    VideoRendererUnavailable,
    SynchronizerUnavailable,
};

class OutputProtection {
public:
    OutputProtection();
    ~OutputProtection();
    void watch_route(Core::Handle, Function<void()>);
    void route_changed();
    void request_native_output();
    void flush();

    // A session that requests platform protection cannot return to the synthetic sink.
    bool may_use_fixture_sink();

    // Even a healthy renderer pair cannot attest a provider-approved output route.
    NativeOutputBlock check();

#if defined(AK_OS_MACOS) && defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    bool has_fixture_window();
    void set_fixture_video_rect(Gfx::IntRect const&, Gfx::IntRect const&, Gfx::IntRect const&, u64, u64, u64, ReadonlyBytes);
    void set_fixture_playback_state(bool playing, i64 position_us);
    void reset_fixture_stream(u8 stream);
    bool enqueue_fixture_video(ReadonlyBytes, i64 timestamp);
    bool enqueue_fixture_audio(ReadonlyBytes, u32 channels, u32 rate);
#endif

private:
    void read_route_signal();

#if defined(AK_OS_MACOS)
    struct MacOutput;
    MacOutput& mac_output();
    OwnPtr<MacOutput> m_output;
#endif
    Core::Handle m_route_signal;
    RefPtr<Core::Notifier> m_route_notifier;
    Function<void()> m_route_changed;
    bool m_native_required { false };
};

}
