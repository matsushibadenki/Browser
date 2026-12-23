/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Array.h>
#include <AK/Math.h>
#include <AK/Optional.h>
#include <AK/Types.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibGfx/Color.h>
#include <LibGfx/Rect.h>
#include <LibIPC/Forward.h>
#include <LibWebCommon/Export.h>

namespace Web {

// The physical sheet dimensions are expressed in CSS pixels (96 CSS pixels per inch).
inline constexpr int print_resolution = 300;
inline constexpr float css_pixels_per_inch = 96;
inline constexpr float print_pixels_per_css_pixel = print_resolution / css_pixels_per_inch;
inline constexpr float css_pixels_per_millimeter = css_pixels_per_inch / 25.4f;
inline constexpr Gfx::FloatSize default_print_paper { 210 * css_pixels_per_millimeter, 297 * css_pixels_per_millimeter };
inline constexpr float default_print_margin = 12 * css_pixels_per_millimeter;
inline constexpr u32 maximum_print_pages = 100;
inline constexpr size_t maximum_print_snapshot_size = 128 * MiB;
inline constexpr size_t maximum_print_breaks = 65536;

inline bool is_valid_print_paper(Gfx::FloatSize paper)
{
    constexpr auto max_dimension = 8192 / print_pixels_per_css_pixel;
    return paper.width() >= 1 && paper.width() <= max_dimension
        && paper.height() >= 1 && paper.height() <= max_dimension
        && paper.width() * paper.height() <= 32 * MiB / (print_pixels_per_css_pixel * print_pixels_per_css_pixel);
}

inline Gfx::IntSize print_bitmap_size(Gfx::FloatSize paper)
{
    return {
        static_cast<int>(round(paper.width() * print_pixels_per_css_pixel)),
        static_cast<int>(round(paper.height() * print_pixels_per_css_pixel)),
    };
}

struct PrintSettings {
    Gfx::FloatSize paper { default_print_paper };
    // Top, right, bottom, left.
    Array<float, 4> margins { default_print_margin, default_print_margin, default_print_margin, default_print_margin };
    float scale { 1 };
    bool shrink_to_fit { true };
    bool print_backgrounds { true };
};

enum class PrintBreak : u8 {
    Page,
    OddPage,
    EvenPage,
};

// Bits also used by the CSS page selector matcher.
inline constexpr u8 print_page_first = 1;
inline constexpr u8 print_page_left = 2;
inline constexpr u8 print_page_blank = 4;
inline constexpr u8 print_page_class_count = 8;
inline constexpr size_t maximum_print_margin_boxes = 17; // 16 margin boxes and the page border.
inline constexpr size_t maximum_print_margin_text = 4096;

enum class PrintMarginAlignment : u8 {
    Start,
    Center,
    End,
};

struct PrintMarginBox {
    u32 page_index { 0 };
    Gfx::FloatRect rect;
    Utf16String text;
    Utf16String font_family;
    Color color { Color::Black };
    Color background { Color::Transparent };
    float font_size { 16 };
    float line_height { 0 };
    Array<float, 4> text_insets {};
    Array<float, 4> border_widths {};
    Array<Color, 4> border_colors {};
    u16 font_weight { 400 };
    bool italic { false };
    PrintMarginAlignment horizontal_alignment { PrintMarginAlignment::Center };
    PrintMarginAlignment vertical_alignment { PrintMarginAlignment::Center };
};

inline bool is_valid_print_margin_rect(Gfx::FloatRect rect, Gfx::FloatSize paper)
{
    return rect.x() >= -paper.width() && rect.x() <= 2 * paper.width()
        && rect.y() >= -paper.height() && rect.y() <= 2 * paper.height()
        && rect.width() > 0 && rect.width() <= 3 * paper.width()
        && rect.height() > 0 && rect.height() <= 3 * paper.height();
}

inline Array<Gfx::FloatRect, 4> print_margin_border_rects(PrintMarginBox const& box)
{
    auto rect = box.rect;
    auto const& border = box.border_widths;
    return { Gfx::FloatRect { rect.x(), rect.y(), rect.width(), min(border[0], rect.height()) },
        Gfx::FloatRect { max(rect.x(), rect.right() - border[1]), rect.y(), min(border[1], rect.width()), rect.height() },
        Gfx::FloatRect { rect.x(), max(rect.y(), rect.bottom() - border[2]), rect.width(), min(border[2], rect.height()) },
        Gfx::FloatRect { rect.x(), rect.y(), min(border[3], rect.width()), rect.height() } };
}

inline Gfx::FloatRect print_margin_text_rect(PrintMarginBox const& box)
{
    auto rect = box.rect;
    auto const& inset = box.text_insets;
    return { rect.x() + inset[3], rect.y() + inset[0], max(0.f, rect.width() - inset[1] - inset[3]), max(0.f, rect.height() - inset[0] - inset[2]) };
}

struct PrintSnapshot {
    Optional<Core::AnonymousBuffer> data;
    Vector<u32> page_sizes;
    Gfx::FloatSize paper_size;
    Vector<PrintMarginBox> margin_boxes;
    Vector<u8> page_classes;
};

}

namespace IPC {

template<>
WEBCOMMON_API ErrorOr<void> encode(Encoder&, Web::PrintMarginBox const&);

template<>
WEBCOMMON_API ErrorOr<Web::PrintMarginBox> decode(Decoder&);

}
