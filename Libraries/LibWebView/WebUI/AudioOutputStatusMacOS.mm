/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/Vector.h>
#include <LibWebView/StringConversionsMacOS.h>
#include <LibWebView/WebUI/SettingsUI.h>

#include <CoreAudio/CoreAudio.h>

namespace WebView {

template<typename T>
static Optional<T> audio_property(AudioObjectID object, AudioObjectPropertySelector selector)
{
    AudioObjectPropertyAddress address { selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    T value {};
    UInt32 size = sizeof(value);
    if (AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, &value) != noErr || size != sizeof(value))
        return {};
    return value;
}

static Vector<AudioStreamID> output_streams(AudioDeviceID device)
{
    AudioObjectPropertyAddress address { kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput, kAudioObjectPropertyElementMain };
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(device, &address, 0, nullptr, &size) != noErr || size == 0)
        return {};
    Vector<AudioStreamID> streams;
    streams.resize(size / sizeof(AudioStreamID));
    if (AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, streams.data()) != noErr)
        return {};
    streams.resize(size / sizeof(AudioStreamID));
    return streams;
}

static JsonObject current_audio_output_status()
{
    auto device = audio_property<AudioDeviceID>(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice);
    if (!device.has_value() || *device == kAudioObjectUnknown)
        return {};

    JsonObject status;
    if (auto name = audio_property<CFStringRef>(*device, kAudioObjectPropertyName); name.has_value() && *name)
        status.set("deviceName"sv, ns_string_to_string((__bridge_transfer NSString*)*name));

    Vector<AudioStreamBasicDescription> configured_formats;
    Vector<AudioStreamBasicDescription> active_formats;
    for (auto stream : output_streams(*device)) {
        // The physical format is the device format, which can differ from both the system mix and the browser stream.
        auto format = audio_property<AudioStreamBasicDescription>(stream, kAudioStreamPropertyPhysicalFormat);
        if (!format.has_value())
            continue;
        configured_formats.append(*format);
        if (audio_property<UInt32>(stream, kAudioStreamPropertyIsActive).value_or(0) != 0)
            active_formats.append(*format);
    }

    Vector<double> rates;
    Vector<u32> depths;
    auto const& formats = active_formats.is_empty() ? configured_formats : active_formats;
    for (auto const& format : formats) {
        if (format.mSampleRate > 0 && __builtin_isfinite(format.mSampleRate) && !rates.contains_slow(format.mSampleRate))
            rates.append(format.mSampleRate);
        if (format.mFormatID == kAudioFormatLinearPCM && format.mBitsPerChannel > 0 && !depths.contains_slow(format.mBitsPerChannel))
            depths.append(format.mBitsPerChannel);
    }
    if (rates.is_empty()) {
        auto rate = audio_property<Float64>(*device, kAudioDevicePropertyNominalSampleRate);
        if (rate.has_value() && *rate > 0 && __builtin_isfinite(*rate))
            rates.append(*rate);
    }

    // A default-device switch can invalidate the snapshot while the properties are being read.
    if (audio_property<AudioDeviceID>(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice) != device)
        return {};

    JsonArray sample_rates;
    for (auto rate : rates)
        sample_rates.must_append(rate);
    status.set("sampleRates"sv, move(sample_rates));

    JsonArray bit_depths;
    for (auto depth : depths)
        bit_depths.must_append(depth);
    status.set("bitDepths"sv, move(bit_depths));
    return status;
}

void SettingsUI::load_audio_output_status()
{
    async_send_message("audioOutputStatus"sv, current_audio_output_status());
}

}
