/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/StringView.h>
#include <LibSandbox/Policy.h>

namespace ContentDecryptionModule {

constexpr auto output_route_handle_name = "cdm-output-route"sv;

#if defined(AK_OS_MACOS)
#    if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
// The Hub writes the owning view ID first. Only the helper writes subsequent
// records. Coordinates are logical window points relative to the web view.
struct FixtureWindowRect {
    i32 x;
    i32 y;
    i32 width;
    i32 height;
};
constexpr size_t fixture_mask_side = 48;
constexpr size_t fixture_mask_bytes = fixture_mask_side * fixture_mask_side / 8;
struct FixtureWindowUpdate {
    u32 context;
    u32 uses_mask;
    u64 root_namespace;
    u64 root_id;
    u64 sink;
    FixtureWindowRect image;
    FixtureWindowRect clip;
    FixtureWindowRect controls;
    u8 mask[fixture_mask_bytes];
};
static_assert(sizeof(FixtureWindowUpdate) <= 512);
constexpr auto fixture_window_handle_name = "cdm-fixture-window"sv;
constexpr auto session_output_services = Sandbox::SystemService::MediaRouting | Sandbox::SystemService::AudioRendering | Sandbox::SystemService::IOSurface;
#    else
constexpr auto session_output_services = Sandbox::SystemService::MediaRouting;
#    endif
#endif

}
