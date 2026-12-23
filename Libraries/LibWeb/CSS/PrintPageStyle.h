/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/HashMap.h>
#include <AK/Utf16FlyString.h>
#include <LibGC/Root.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>
#include <LibWebCommon/Page/PrintSnapshot.h>

namespace Web::CSS {

struct PrintPageMarginStyle;

struct PrintPageCounters {
    HashMap<Utf16FlyString, i32> running_values;
};

struct PrintPageImage {
    Gfx::DecodedImageFrame frame;
    Gfx::FloatSize size;
};

struct PrintPageImages {
    bool print_backgrounds;
    HashMap<void const*, Optional<PrintPageImage>> loaded;
    Vector<GC::Root<HTML::SharedResourceRequest>> pending;

    Optional<PrintPageImage> image_for(StyleValue const&, DOM::Document&);
};

struct PrintPageStyle {
    PrintPageStyle();
    PrintPageStyle(PrintPageStyle const&);
    PrintPageStyle(PrintPageStyle&&);
    PrintPageStyle& operator=(PrintPageStyle const&);
    PrintPageStyle& operator=(PrintPageStyle&&);
    ~PrintPageStyle();

    Gfx::FloatSize paper;
    Gfx::FloatRect content_area;
    RefPtr<PrintPageMarginStyle const> margins;

    void append_margin_boxes(DOM::Document&, Vector<PrintMarginBox>&, PrintPageCounters&, PrintPageImages&, u32 page_index, u32 page_count, u32 first_element = 0) const;
};

WEB_API RefPtr<Gfx::Font const> resolve_print_margin_font(DOM::Document const&, PrintMarginBox const&);

PrintPageStyle resolve_print_page_style(DOM::Document const&, PrintSettings const&, u8 page_class = print_page_class_count, Optional<Gfx::FloatSize> paper = {}, Utf16View page_name = {});

}
