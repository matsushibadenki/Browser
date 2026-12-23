/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibCompositing/DisplayList/DisplayListResources.h>
#include <LibWebCommon/Page/PrintSnapshot.h>

namespace Compositor {

ErrorOr<Core::AnonymousBuffer> encode_print_pdf(Core::AnonymousBuffer const&, ReadonlySpan<u32> page_sizes, ReadonlySpan<Gfx::FloatSize> paper_sizes, ReadonlySpan<Web::PrintMarginBox>, ReadonlySpan<Compositing::DisplayListFontDescription>, ReadonlySpan<Compositing::TypefaceRegistration>, ReadonlySpan<u8> pages, bool print_backgrounds);

}
