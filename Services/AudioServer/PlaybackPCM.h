/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Math.h>
#include <AK/Types.h>

namespace Audio {

inline u32 pack_high_aligned_24_bit_pcm_sample(float sample)
{
    constexpr i32 full_scale = 1 << 23;
    auto quantized = clamp(AK::round_to<i32>(sample * full_scale), -full_scale, full_scale - 1);
    return static_cast<u32>(quantized) << 8;
}

}
