/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/CSS/StyleValues/StyleValue.h>
#include <LibWeb/Forward.h>
#include <LibWebCommon/Page/PrintSnapshot.h>

namespace Web::CSS {

struct PrintPageStyle {
    struct MarginBox {
        PrintMarginBox layout;
        NonnullRefPtr<StyleValue const> content;
    };

    Gfx::FloatSize paper;
    Gfx::FloatRect content_area;
    Vector<MarginBox> margin_boxes;

    void append_margin_boxes(Vector<PrintMarginBox>&, u32 page_index, u32 page_count) const;
};

PrintPageStyle resolve_print_page_style(DOM::Document const&, PrintSettings const&, u8 page_class = print_page_class_count, Optional<Gfx::FloatSize> paper = {});

}
