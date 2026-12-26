/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "OutputProtection.h"
#include <AK/AtomicRefCounted.h>
#include <AK/ScopeGuard.h>
#include <LibCore/EventLoop.h>

#import <AVFoundation/AVFoundation.h>

#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
#    include "OutputRoute.h"
#    include <CoreAudio/CoreAudio.h>
#    include <LibCore/InheritedHandles.h>
#    include <LibCore/Timer.h>
#    include <dlfcn.h>
#    include <unistd.h>

// Match the remote Core Animation hosting API used by PageHostMac. Its availability
// is checked at runtime and it is used only for the synthetic window test.
@protocol CdmLayerContext <NSObject>
+ (instancetype)contextWithCGSConnection:(uint32_t)connection options:(NSDictionary*)options;
@property (readonly) uint32_t contextId;
@property (strong) CALayer* layer;
@end
#endif

namespace ContentDecryptionModule {

#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
static NSString* default_audio_uid()
{
    AudioObjectPropertyAddress address { kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    AudioDeviceID device = kAudioObjectUnknown;
    UInt32 size = sizeof(device);
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &address, 0, nullptr, &size, &device) != noErr || device == kAudioObjectUnknown)
        return nil;
    address.mSelector = kAudioDevicePropertyDeviceUID;
    CFStringRef uid = nullptr;
    size = sizeof(uid);
    if (AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, &uid) != noErr)
        return nil;
    return CFBridgingRelease(uid);
}
#endif

// AVFoundation can notify on any thread. Latch invalidation there, and only touch
// the session on its event loop. Teardown clears the owner on that same loop.
struct OutputObserver : public AtomicRefCounted<OutputObserver> {
    NonnullRefPtr<Core::WeakEventLoopReference> loop { Core::EventLoop::current_weak() };
    Atomic<bool> invalidated { false };
    OutputProtection* owner { nullptr };
};

struct OutputProtection::MacOutput {
    AK_ALLOC_WITH_KMALLOC;

    explicit MacOutput(OutputProtection& owner)
    {
        observer->owner = &owner;
        video.preventsCapture = YES;
        audio.muted = YES;
        if (!video.sampleBufferRenderer || !audio || !synchronizer)
            return;

#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
        auto inherited = Core::take_inherited_handle(fixture_window_handle_name);
        if (!inherited.is_error()) {
            window = inherited.release_value();
            if (!attach_window())
                return;
        }
#endif
        [synchronizer addRenderer:audio];
        [synchronizer addRenderer:video.sampleBufferRenderer];
        synchronizer.rate = 0;
        watch(AVSampleBufferDisplayLayerOutputObscuredDueToInsufficientExternalProtectionDidChangeNotification, video);
        watch(AVSampleBufferVideoRendererDidFailToDecodeNotification, video.sampleBufferRenderer);
        watch(AVSampleBufferAudioRendererWasFlushedAutomaticallyNotification, audio);
        watch(AVSampleBufferAudioRendererOutputConfigurationDidChangeNotification, audio);
    }

    ~MacOutput()
    {
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
        if (monitor)
            monitor->stop();
        context.layer = nil;
#endif
        observer->owner = nullptr;
        for (id token in tokens)
            [NSNotificationCenter.defaultCenter removeObserver:token];
        flush();
    }

    void watch(NSNotificationName name, id source)
    {
        auto state = observer;
        auto invalidate = ^(NSNotification*) {
            if (state->invalidated.exchange(true))
                return;
            state->loop->deferred_invoke([state] {
                if (state->owner)
                    state->owner->route_changed();
            });
        };
        auto token = [NSNotificationCenter.defaultCenter addObserverForName:name object:source queue:nil usingBlock:invalidate];
        [tokens addObject:token];
    }

    Optional<NativeOutputBlock> renderer_failure() const
    {
        if (!video.preventsCapture)
            return NativeOutputBlock::CaptureProtectionUnavailable;
        if (video.outputObscuredDueToInsufficientExternalProtection)
            return NativeOutputBlock::ExternalProtectionInsufficient;
        if (!video.sampleBufferRenderer || video.sampleBufferRenderer.status == AVQueuedSampleBufferRenderingStatusFailed || video.sampleBufferRenderer.requiresFlushToResumeDecoding)
            return NativeOutputBlock::VideoRendererUnavailable;
        if (!audio || audio.status == AVQueuedSampleBufferRenderingStatusFailed)
            return NativeOutputBlock::AudioRendererUnavailable;
        if (![synchronizer.renderers containsObject:audio] || ![synchronizer.renderers containsObject:video.sampleBufferRenderer])
            return NativeOutputBlock::SynchronizerUnavailable;
        return {};
    }

    void flush()
    {
        synchronizer.rate = 0;
        audio.muted = YES;
        [audio flush];
        [video.sampleBufferRenderer flushWithRemovalOfDisplayedImage:YES completionHandler:nil];
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
        [pending_audio removeAllObjects];
        [pending_video removeAllObjects];
        preroll_image = nil;
        if (queued_audio || queued_video)
            dbgln("CDM fixture: flushed AVFoundation queues (audio={}, video={})", queued_audio, queued_video);
        queued_audio = false;
        queued_video = false;
#endif
    }

    NonnullRefPtr<OutputObserver> observer { adopt_ref(*new OutputObserver) };
    NSMutableArray* tokens { [NSMutableArray new] };
    AVSampleBufferDisplayLayer* video { [AVSampleBufferDisplayLayer new] };
    AVSampleBufferAudioRenderer* audio { [AVSampleBufferAudioRenderer new] };
    AVSampleBufferRenderSynchronizer* synchronizer { [AVSampleBufferRenderSynchronizer new] };
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    bool attach_window()
    {
        Class<CdmLayerContext> context_class = NSClassFromString(@"CAContext");
        auto connection = reinterpret_cast<u32 (*)()>(dlsym(RTLD_DEFAULT, "CGSMainConnectionID"));
        auto uid = default_audio_uid();
        if (!connection || !uid || ![context_class respondsToSelector:@selector(contextWithCGSConnection:options:)])
            return false;
        audio.audioOutputDeviceUniqueID = uid;
        if (![audio.audioOutputDeviceUniqueID isEqualToString:uid] || !video.preventsCapture)
            return false;
        context = [context_class contextWithCGSConnection:connection() options:@ {}];
        if (![context respondsToSelector:@selector(setLayer:)] || ![context respondsToSelector:@selector(contextId)])
            return false;
        video.hidden = YES;
        context.layer = video;
        [CATransaction flush];
        if (!context.contextId)
            return false;
        synchronizer.delaysRateChangeUntilHasSufficientMediaData = NO;
        monitor = Core::Timer::create_repeating(AK::Duration::from_milliseconds(50), [this] {
            @autoreleasepool {
                if (!observer->owner->may_use_fixture_sink()) {
                    monitor->stop();
                    return;
                }
                if (observer->invalidated.load() || renderer_failure().has_value()) {
                    monitor->stop();
                    observer->owner->route_changed();
                    return;
                }
                // AVFoundation schedules timebase changes on the main dispatch queue.
                CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.001, false);
                [CATransaction flush];
                drain(audio, pending_audio);
                drain(video.sampleBufferRenderer, pending_video);
                auto audio_time = CMTimebaseGetTime(audio.timebase);
                auto video_time = CMTimebaseGetTime(video.sampleBufferRenderer.timebase);
                if (CMTIME_IS_NUMERIC(audio_time) && CMTIME_IS_NUMERIC(video_time))
                    dbgln("CDM window: audio_us={} video_us={} visible={} rendering={} rate={} effective={}", CMTimeConvertScale(audio_time, 1'000'000, kCMTimeRoundingMethod_Default).value, CMTimeConvertScale(video_time, 1'000'000, kCMTimeRoundingMethod_Default).value, !!video.readyForDisplay, audio.status == AVQueuedSampleBufferRenderingStatusRendering, synchronizer.rate, CMTimebaseGetEffectiveRate(synchronizer.timebase));
            }
        });
        monitor->start();
        dbgln("CDM window: bound default audio device and remote display layer");
        return true;
    }

    static void drain(id<AVQueuedSampleBufferRendering> renderer, NSMutableArray* samples)
    {
        while (samples.count && renderer.readyForMoreMediaData) {
            [renderer enqueueSampleBuffer:(__bridge CMSampleBufferRef)samples.firstObject];
            [samples removeObjectAtIndex:0];
        }
    }

    void start_if_ready()
    {
        if (playing && queued_audio && queued_video && synchronizer.rate == 0) {
            audio.muted = NO;
            [synchronizer setRate:1 time:synchronizer.currentTime atHostTime:CMClockGetTime(CMClockGetHostTimeClock())];
        }
    }

    bool enqueue(CMSampleBufferRef sample, bool is_video)
    {
        auto* samples = is_video ? pending_video : pending_audio;
        if (samples.count >= 160)
            return false;
        [samples addObject:(__bridge id)sample];
        if (is_video)
            drain(video.sampleBufferRenderer, samples);
        else
            drain(audio, samples);
        start_if_ready();
        return !renderer_failure().has_value();
    }

    Core::Handle window;
    id<CdmLayerContext> context { nil };
    RefPtr<Core::Timer> monitor;
    NSMutableArray* pending_audio { [NSMutableArray new] };
    NSMutableArray* pending_video { [NSMutableArray new] };
    i64 start_us { 0 };
    id preroll_image { nil };
    bool playing { false };
    bool queued_video { false };
    bool queued_audio { false };
#endif
};

OutputProtection::OutputProtection() = default;

OutputProtection::~OutputProtection()
{
    if (m_route_notifier)
        m_route_notifier->close();
}

OutputProtection::MacOutput& OutputProtection::mac_output()
{
    if (!m_output)
        m_output = make<MacOutput>(*this);
    return *m_output;
}

void OutputProtection::flush()
{
    @autoreleasepool {
        if (m_output)
            m_output->flush();
    }
}

NativeOutputBlock OutputProtection::check()
{
    @autoreleasepool {
        // Only the provider can establish the binding to the actual destination,
        // the HDCP level and protected audio. Never infer these from renderer health.
        return mac_output().renderer_failure().value_or(NativeOutputBlock::NoAuthorizedRoute);
    }
}

#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
bool OutputProtection::has_fixture_window()
{
    @autoreleasepool {
        return may_use_fixture_sink() && mac_output().context != nil && !m_output->renderer_failure().has_value();
    }
}

void OutputProtection::set_fixture_video_rect(Gfx::IntRect const& image, Gfx::IntRect const& clip, Gfx::IntRect const& controls, u64 root_namespace, u64 root_id, u64 sink, ReadonlyBytes mask)
{
    @autoreleasepool {
        if (!m_output || !m_output->context || !may_use_fixture_sink() || m_output->observer->invalidated.load())
            return;
        auto& output = *m_output;
        auto valid = [](Gfx::IntRect const& rect) {
            return rect.x() >= -65536 && rect.x() <= 65536 && rect.y() >= -65536 && rect.y() <= 65536
                && rect.width() >= 0 && rect.width() <= 16384 && rect.height() >= 0 && rect.height() <= 16384;
        };
        if (!valid(image) || !valid(clip) || !valid(controls) || (!mask.is_empty() && mask.size() != fixture_mask_bytes)) {
            route_changed();
            return;
        }
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        output.video.hidden = sink == 0 && clip.is_empty();
        output.video.frame = CGRectMake(0, 0, image.width(), image.height());
        [CATransaction commit];
        [CATransaction flush];
        auto record = [](Gfx::IntRect const& rect) -> FixtureWindowRect {
            return { rect.x(), rect.y(), rect.width(), rect.height() };
        };
        FixtureWindowUpdate update { output.context.contextId, !mask.is_empty(), root_namespace, root_id, sink, record(image), record(clip), record(controls), {} };
        if (!mask.is_empty())
            memcpy(update.mask, mask.data(), mask.size());
        if (::write(output.window.fd(), &update, sizeof(update)) != sizeof(update))
            route_changed();
    }
}

void OutputProtection::reset_fixture_stream(u8 stream)
{
    // Audio and video observe a seek on separate workers. The second stream
    // must not discard samples already submitted by the first at the new time.
    if (!m_output)
        return;
    if (stream == 0) {
        [m_output->audio flush];
        [m_output->pending_audio removeAllObjects];
        m_output->queued_audio = false;
    } else {
        [m_output->video.sampleBufferRenderer flushWithRemovalOfDisplayedImage:YES completionHandler:nil];
        [m_output->pending_video removeAllObjects];
        m_output->preroll_image = nil;
        m_output->queued_video = false;
    }
}

void OutputProtection::set_fixture_playback_state(bool playing, i64 position_us)
{
    @autoreleasepool {
        auto& output = mac_output();
        if (!output.window.is_valid() || !may_use_fixture_sink() || output.observer->invalidated.load())
            return;
        output.playing = playing;
        if (position_us >= 0) {
            output.flush();
            output.start_us = position_us;
            [output.synchronizer setRate:0 time:CMTimeMake(position_us, 1'000'000)];
        } else if (!playing) {
            output.synchronizer.rate = 0;
            output.audio.muted = YES;
            if (@available(macOS 14.4, *)) {
                [output.video.sampleBufferRenderer loadVideoPerformanceMetricsWithCompletionHandler:^(AVVideoPerformanceMetrics* metrics) {
                    if (metrics)
                        dbgln("CDM window: frames={} dropped={} corrupted={}", metrics.totalNumberOfFrames, metrics.numberOfDroppedFrames, metrics.numberOfCorruptedFrames);
                }];
            }
        } else {
            output.start_if_ready();
        }
        dbgln("CDM window: playback={} seek_us={}", playing, position_us);
    }
}

// Detached tests keep a single sample per stream. The window test uses a
// bounded queue of 2x2 I420 images and silent S16 samples.
bool OutputProtection::enqueue_fixture_video(ReadonlyBytes pixels, i64 timestamp)
{
    @autoreleasepool {
        auto& output = mac_output();
        if (pixels.size() != 6 || !may_use_fixture_sink() || output.renderer_failure().has_value() || output.observer->invalidated.load())
            return false;
        if (!output.window.is_valid() && output.queued_video)
            return true;

        CVPixelBufferRef image = nullptr;
        if (CVPixelBufferCreate(nullptr, 2, 2, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, nullptr, &image) != kCVReturnSuccess)
            return false;
        ScopeGuard release_image = [&] { CFRelease(image); };
        if (CVPixelBufferLockBaseAddress(image, 0) != kCVReturnSuccess)
            return false;
        auto* y = static_cast<u8*>(CVPixelBufferGetBaseAddressOfPlane(image, 0));
        memcpy(y, pixels.data(), 2);
        memcpy(y + CVPixelBufferGetBytesPerRowOfPlane(image, 0), pixels.data() + 2, 2);
        memcpy(CVPixelBufferGetBaseAddressOfPlane(image, 1), pixels.data() + 4, 2);
        CVPixelBufferUnlockBaseAddress(image, 0);

        CMVideoFormatDescriptionRef format = nullptr;
        if (CMVideoFormatDescriptionCreateForImageBuffer(nullptr, image, &format) != noErr)
            return false;
        ScopeGuard release_format = [&] { CFRelease(format); };
        CMSampleTimingInfo timing { kCMTimeInvalid, CMTimeMake(timestamp, 1'000'000), kCMTimeInvalid };
        CMSampleBufferRef sample = nullptr;
        if (CMSampleBufferCreateReadyWithImageBuffer(nullptr, image, format, &timing, &sample) != noErr)
            return false;
        ScopeGuard release_sample = [&] { CFRelease(sample); };
        auto* renderer = output.video.sampleBufferRenderer;
        if ((!output.window.is_valid() && !renderer.readyForMoreMediaData) || !may_use_fixture_sink() || output.observer->invalidated.load())
            return false;
        if (output.window.is_valid()) {
            // Decode from the preceding keyframe, but present only the image
            // covering the seek target and subsequent images.
            if (timestamp < output.start_us) {
                output.preroll_image = (__bridge id)sample;
                return true;
            }
            if (output.preroll_image && timestamp > output.start_us) {
                if (!output.enqueue((__bridge CMSampleBufferRef)output.preroll_image, true))
                    return false;
            }
            output.preroll_image = nil;
            output.queued_video = true;
            return output.enqueue(sample, true);
        }
        output.queued_video = true;
        [renderer enqueueSampleBuffer:sample];
        return !output.renderer_failure().has_value();
    }
}

bool OutputProtection::enqueue_fixture_audio(ReadonlyBytes bytes, u32 channels, u32 rate)
{
    @autoreleasepool {
        auto& output = mac_output();
        constexpr size_t header = 2 * sizeof(i64);
        u32 frame_size = channels * sizeof(i16);
        auto frames = output.window.is_valid() ? 1024u : 1u;
        if (channels == 0 || channels > 8 || rate < 8000 || rate > 192000 || bytes.size() != header + frame_size * frames
            || !may_use_fixture_sink() || output.renderer_failure().has_value() || output.observer->invalidated.load())
            return false;
        if (!output.window.is_valid() && output.queued_audio)
            return true;
        auto payload = bytes.slice(header);
        for (auto byte : payload) {
            if (byte != 0)
                return false;
        }
        i64 timestamp;
        memcpy(&timestamp, bytes.data(), sizeof(timestamp));
        if (output.window.is_valid() && timestamp < output.start_us) {
            auto offset = CMTimeSubtract(CMTimeMake(output.start_us, 1'000'000), CMTimeMake(timestamp, 1'000'000));
            auto skip = CMTimeConvertScale(offset, rate, kCMTimeRoundingMethod_RoundTowardPositiveInfinity);
            if (!CMTIME_IS_NUMERIC(skip) || skip.value < 0)
                return false;
            if (skip.value >= frames)
                return true;
            frames -= static_cast<u32>(skip.value);
            payload = payload.slice(static_cast<size_t>(skip.value) * frame_size);
            timestamp = output.start_us;
        }
        AudioStreamBasicDescription description {
            .mSampleRate = static_cast<double>(rate),
            .mFormatID = kAudioFormatLinearPCM,
            .mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
            .mBytesPerPacket = frame_size,
            .mFramesPerPacket = 1,
            .mBytesPerFrame = frame_size,
            .mChannelsPerFrame = channels,
            .mBitsPerChannel = 16,
            .mReserved = 0,
        };
        CMAudioFormatDescriptionRef format = nullptr;
        if (CMAudioFormatDescriptionCreate(nullptr, &description, 0, nullptr, 0, nullptr, nullptr, &format) != noErr)
            return false;
        ScopeGuard release_format = [&] { CFRelease(format); };
        CMBlockBufferRef block = nullptr;
        if (CMBlockBufferCreateWithMemoryBlock(nullptr, nullptr, payload.size(), nullptr, nullptr, 0, payload.size(), 0, &block) != noErr)
            return false;
        ScopeGuard release_block = [&] { CFRelease(block); };
        if (CMBlockBufferReplaceDataBytes(payload.data(), block, 0, payload.size()) != noErr)
            return false;
        CMSampleBufferRef sample = nullptr;
        if (CMAudioSampleBufferCreateReadyWithPacketDescriptions(nullptr, block, format, frames, CMTimeMake(timestamp, 1'000'000), nullptr, &sample) != noErr)
            return false;
        ScopeGuard release_sample = [&] { CFRelease(sample); };
        if ((!output.window.is_valid() && (!output.audio.muted || !output.audio.readyForMoreMediaData)) || !may_use_fixture_sink() || output.observer->invalidated.load())
            return false;
        output.queued_audio = true;
        if (output.window.is_valid())
            return output.enqueue(sample, false);
        [output.audio enqueueSampleBuffer:sample];
        if (output.audio.status == AVQueuedSampleBufferRenderingStatusFailed)
            dbgln("CDM fixture: audio error {}", static_cast<i64>(output.audio.error.code));
        return !output.renderer_failure().has_value();
    }
}
#endif

}
