/*
 * Copyright (c) 2023-2026, Gregory Bertilson <gregory@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Atomic.h>
#include <AK/NeverDestroyed.h>
#include <AudioServer/PlatformAudio.h>
#include <AudioServer/PlaybackPCM.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Timer.h>
#include <LibTest/TestCase.h>

static bool play_silence(Audio::PlaybackQuality quality)
{
    static NeverDestroyed<Core::EventLoop> event_loop;

    Atomic<u32> request_count { 0 };
    RefPtr<Audio::PlaybackStream> stream;
    bool created = false;
    bool rejected = false;
    Audio::create_platform_playback_stream(Audio::OutputState::Suspended, 10, [&](Span<float> buffer, MonotonicTime) -> ReadonlySpan<float> {
        buffer.fill(0);
        request_count.fetch_add(1);
        return buffer;
    }, quality)->when_resolved([&](auto& created_stream) {
          stream = created_stream;
          created = true;
      }).when_rejected([&](Error const& error) {
        warnln("Skipping: no output device to open ({})", error);
        rejected = true;
    });

    event_loop->spin_until([&] { return created || rejected; });
    if (rejected)
        return false;
    EXPECT(stream->sample_specification().is_valid());
    if (quality == Audio::PlaybackQuality::HighResolution)
        EXPECT_EQ(stream->sample_specification().sample_rate(), Audio::HIGH_RESOLUTION_SAMPLE_RATE);

    Atomic<bool> resumed { false };
    stream->resume()
        ->when_resolved([&] { resumed.store(true); })
        .when_rejected([](Error const&) { VERIFY_NOT_REACHED(); });

    auto poll_timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(1), [] { });
    poll_timer->start();
    event_loop->spin_until([&] { return resumed.load() && request_count.load() > 0; });

    Atomic<bool> suspended { false };
    stream->discard_buffer_and_suspend()
        ->when_resolved([&] { suspended.store(true); })
        .when_rejected([](Error const&) { VERIFY_NOT_REACHED(); });
    event_loop->spin_until([&] { return suspended.load(); });
    poll_timer->stop();
    return true;
}

TEST_CASE(platform_playback_stream_can_be_created_and_suspended)
{
    (void)play_silence(Audio::PlaybackQuality::System);
}

#if defined(AK_OS_MACOS)
TEST_CASE(platform_playback_stream_accepts_high_resolution_pcm)
{
    if (play_silence(Audio::PlaybackQuality::System))
        EXPECT(play_silence(Audio::PlaybackQuality::HighResolution));
}
#endif

TEST_CASE(pack_high_aligned_24_bit_pcm)
{
    EXPECT_EQ(Audio::pack_high_aligned_24_bit_pcm_sample(0.0f), 0u);
    EXPECT_EQ(Audio::pack_high_aligned_24_bit_pcm_sample(1.0f / (1 << 23)), 0x00000100u);
    EXPECT_EQ(Audio::pack_high_aligned_24_bit_pcm_sample(-1.0f / (1 << 23)), 0xffffff00u);
    EXPECT_EQ(Audio::pack_high_aligned_24_bit_pcm_sample(0.5f), 0x40000000u);
    EXPECT_EQ(Audio::pack_high_aligned_24_bit_pcm_sample(-0.5f), 0xc0000000u);
    EXPECT_EQ(Audio::pack_high_aligned_24_bit_pcm_sample(1.5f), 0x7fffff00u);
    EXPECT_EQ(Audio::pack_high_aligned_24_bit_pcm_sample(-1.5f), 0x80000000u);
}
