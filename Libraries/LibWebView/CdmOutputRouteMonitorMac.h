/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Array.h>
#include <LibCore/Handle.h>

namespace WebView {

// The writer is held by the Browser. The CDM receives only the read end.
ErrorOr<Array<Core::Handle, 2>> create_cdm_output_route_pipe();
void watch_cdm_output_route(u64 child, u64 renderer, Core::Handle);
void forget_cdm_output_route(u64 child);
void cdm_window_display_changed(u64 renderer);

}
