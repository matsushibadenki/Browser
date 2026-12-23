/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Array.h>
#include <AK/Function.h>
#include <AK/Math.h>
#include <AK/Optional.h>
#include <AK/Types.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibGfx/Color.h>
#include <LibGfx/DecodedImageFrame.h>
#include <LibGfx/Forward.h>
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
inline constexpr int desktop_print_width = 1280;
inline constexpr int maximum_continuous_print_dimension = 32767;
inline constexpr size_t maximum_continuous_print_pixels = 24 * MiB;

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

// Quantize both edges in sheet space, so adjacent rects that share an edge
// use the same raster boundary. Preserve subpixel coverage for hairlines.
inline Gfx::FloatRect snap_print_rect(Gfx::FloatRect rect)
{
    auto left = round(rect.left());
    auto top = round(rect.top());
    auto right = round(rect.right());
    auto bottom = round(rect.bottom());
    return { right > left ? left : rect.left(), bottom > top ? top : rect.top(),
        right > left ? right - left : rect.width(), bottom > top ? bottom - top : rect.height() };
}

struct PrintSettings {
    Gfx::FloatSize paper { default_print_paper };
    // Top, right, bottom, left.
    Array<float, 4> margins { default_print_margin, default_print_margin, default_print_margin, default_print_margin };
    float scale { 1 };
    bool shrink_to_fit { true };
    bool print_backgrounds { true };
    float minimum_layout_width { 0 };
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

enum class PrintWritingMode : u8 {
    Horizontal,
    VerticalRightToLeft,
    VerticalLeftToRight,
};

enum class PrintTextOrientation : u8 {
    Mixed,
    Upright,
    Sideways,
};

inline constexpr size_t maximum_print_margin_inline_images = 4;

struct PrintMarginBackgroundImage {
    Gfx::DecodedImageFrame frame;
    Gfx::FloatRect area;
    Gfx::FloatRect tile;
    bool repeat_x { true };
    bool repeat_y { true };
};

struct PrintMarginInlineImage {
    Gfx::DecodedImageFrame frame;
    Gfx::FloatSize size;
    u32 text_offset;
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
    float border_snap_scale { 1 };
    Array<float, 4> text_insets {};
    Array<float, 4> border_widths {};
    Array<Color, 4> border_colors {};
    i32 z_index { 0 };
    u16 font_weight { 400 };
    bool italic { false };
    bool is_page_border { false };
    PrintMarginAlignment horizontal_alignment { PrintMarginAlignment::Center };
    PrintMarginAlignment vertical_alignment { PrintMarginAlignment::Center };
    PrintWritingMode writing_mode { PrintWritingMode::Horizontal };
    PrintTextOrientation text_orientation { PrintTextOrientation::Mixed };
    Optional<PrintMarginBackgroundImage> background_image {};
    Vector<PrintMarginInlineImage, 1> inline_images {};
    bool paints_before_document_content() const { return z_index < 0 || is_page_border; }
    bool is_vertical() const { return writing_mode != PrintWritingMode::Horizontal; }
};

inline bool is_valid_print_margin_rect(Gfx::FloatRect rect, Gfx::FloatSize paper)
{
    return rect.x() >= -paper.width() && rect.x() <= 2 * paper.width()
        && rect.y() >= -paper.height() && rect.y() <= 2 * paper.height()
        && rect.width() > 0 && rect.width() <= 3 * paper.width()
        && rect.height() > 0 && rect.height() <= 3 * paper.height();
}

inline Gfx::FloatRect print_margin_device_rect(Gfx::FloatRect rect, float scale)
{
    // Layout rounds the origin and size independently at the document's device scale.
    return { round(rect.x() * scale) / scale, round(rect.y() * scale) / scale,
        round(rect.width() * scale) / scale, round(rect.height() * scale) / scale };
}

inline Gfx::FloatRect print_margin_paint_rect(PrintMarginBox const& box)
{
    if (box.border_widths[0] == 0 && box.border_widths[1] == 0 && box.border_widths[2] == 0 && box.border_widths[3] == 0)
        return box.rect;
    return print_margin_device_rect(box.rect, box.border_snap_scale);
}

inline Array<Gfx::FloatRect, 4> print_margin_border_rects(PrintMarginBox const& box)
{
    auto rect = print_margin_paint_rect(box);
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

struct PrintMarginTextRun {
    Utf16View text;
    bool upright;
    PrintMarginInlineImage const* image { nullptr };
};

struct PrintMarginLineMetrics {
    float height;
    float baseline;
};

inline float print_margin_image_inline_size(PrintMarginBox const& box, PrintMarginInlineImage const& image)
{
    return box.is_vertical() ? image.size.height() : image.size.width();
}

WEBCOMMON_API PrintMarginLineMetrics print_margin_line_metrics(PrintMarginBox const&, Utf16View, float height, float baseline);

WEBCOMMON_API Utf16View print_margin_text_for_layout(PrintMarginBox const&);
WEBCOMMON_API Vector<PrintMarginTextRun> print_margin_text_runs(PrintMarginBox const&, Utf16View);
WEBCOMMON_API float print_margin_text_advance(PrintMarginBox const&, Gfx::Font const&, Utf16View);
WEBCOMMON_API Vector<Utf16View> print_margin_text_lines(PrintMarginBox const&, float inline_size, Function<float(Utf16View)> measure);

// A rectangular solid decoration in source device pixels. When a forced
// break slices it, the same fill continues to the edge of the fragmentainer.
struct PrintDecoration {
    Gfx::IntRect rect;
    Color color;
};

struct PrintSnapshot {
    // Each compressed page is a tightly packed premultiplied BGRA raster of the document.
    Optional<Core::AnonymousBuffer> data;
    Vector<u32> page_sizes;
    Vector<Gfx::FloatSize> paper_sizes;
    Vector<PrintMarginBox> margin_boxes;
    Vector<u8> page_classes;
};

}

namespace IPC {

template<>
WEBCOMMON_API ErrorOr<void> encode(Encoder&, Web::PrintDecoration const&);

template<>
WEBCOMMON_API ErrorOr<Web::PrintDecoration> decode(Decoder&);

template<>
WEBCOMMON_API ErrorOr<void> encode(Encoder&, Web::PrintMarginBox const&);

template<>
WEBCOMMON_API ErrorOr<Web::PrintMarginBox> decode(Decoder&);

}
