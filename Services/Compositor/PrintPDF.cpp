/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <Compositor/FontSkia.h>
#include <Compositor/PrintPDF.h>
#include <LibWebCommon/Page/PrintSnapshot.h>
#include <core/SkBitmap.h>
#include <core/SkCanvas.h>
#include <core/SkColorSpace.h>
#include <core/SkFont.h>
#include <hb.h>
#include <zlib.h>

namespace Compositor {

static void paint_margin_box(SkCanvas& canvas, Web::PrintMarginBox const& box, Gfx::Font const& gfx_font, bool paint_background)
{
    auto bounds = SkRect::MakeXYWH(box.rect.x(), box.rect.y(), box.rect.width(), box.rect.height());
    auto color = [](Color color) { return SkColorSetARGB(color.alpha(), color.red(), color.green(), color.blue()); };
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.clipRect(bounds);
    SkPaint paint;
    if (paint_background && box.background.alpha()) {
        paint.setColor(color(box.background));
        canvas.drawRect(bounds, paint);
    }

    if (box.text.is_empty())
        return;
    auto opt_font = skia_font(gfx_font, 1);
    if (!opt_font.has_value())
        return;
    auto font = opt_font.release_value();
    font.setHinting(SkFontHinting::kNone);
    font.setSubpixel(true);
    font.setBaselineSnap(false);
    auto utf8 = box.text.utf16_view().to_utf8();
    if (utf8.is_error())
        return;
    auto text = utf8.release_value();
    auto text_length = static_cast<int>(text.bytes().size());
    auto* shaping_buffer = hb_buffer_create();
    ScopeGuard cleanup { [&] { hb_buffer_destroy(shaping_buffer); } };
    hb_buffer_add_utf8(shaping_buffer, reinterpret_cast<char const*>(text.bytes().data()), text_length, 0, text_length);
    hb_buffer_guess_segment_properties(shaping_buffer);
    hb_shape(gfx_font.harfbuzz_font(), shaping_buffer, nullptr, 0);

    unsigned count = 0;
    auto const* glyphs = hb_buffer_get_glyph_infos(shaping_buffer, &count);
    auto const* positions = hb_buffer_get_glyph_positions(shaping_buffer, nullptr);
    Vector<SkGlyphID> glyph_ids;
    Vector<SkPoint> glyph_positions;
    float advance = 0;
    for (unsigned index = 0; index < count; ++index) {
        auto const& position = positions[index];
        glyph_ids.append(glyphs[index].codepoint);
        glyph_positions.append({ advance + position.x_offset / Gfx::text_shaping_resolution,
            -position.y_offset / Gfx::text_shaping_resolution });
        advance += position.x_advance / Gfx::text_shaping_resolution;
    }

    auto align = [](Web::PrintMarginAlignment alignment) {
        return static_cast<float>(to_underlying(alignment)) / 2;
    };
    auto const& metrics = gfx_font.pixel_metrics();
    auto line_height = round(metrics.ascent) + round(metrics.descent) + round(metrics.line_gap);
    auto baseline = metrics.ascent + (line_height - metrics.ascent - metrics.descent) / 2;
    auto x = bounds.x() + (bounds.width() - advance) * align(box.horizontal_alignment);
    auto y = bounds.y() + (bounds.height() - line_height) * align(box.vertical_alignment) + baseline;
    paint.setColor(color(box.color));
    paint.setAntiAlias(true);
    canvas.drawGlyphs({ glyph_ids.data(), glyph_ids.size() }, { glyph_positions.data(), glyph_positions.size() }, { x, y }, font, paint);
}

ErrorOr<Core::AnonymousBuffer> encode_print_pdf(Core::AnonymousBuffer const& snapshot, ReadonlySpan<u32> page_sizes, Gfx::FloatSize paper, ReadonlySpan<Web::PrintMarginBox> margin_boxes, ReadonlySpan<Compositing::DisplayListFontDescription> fonts, ReadonlySpan<Compositing::TypefaceRegistration> typefaces, ReadonlySpan<u8> pages, bool print_backgrounds)
{
    if (page_sizes.is_empty() || page_sizes.size() > Web::maximum_print_pages
        || snapshot.size() > Web::maximum_print_snapshot_size || !Web::is_valid_print_paper(paper)
        || margin_boxes.size() > page_sizes.size() * Web::maximum_print_margin_boxes
        || fonts.size() != margin_boxes.size() || typefaces.size() > fonts.size()
        || pages.size() != page_sizes.size())
        return Error::from_string_literal("Invalid print PDF input");
    TRY(snapshot.validate_backing_size());
    HashMap<u64, Gfx::Typeface const*> registered_typefaces;
    for (auto const& registration : typefaces)
        registered_typefaces.set(registration.typeface_id, registration.typeface.ptr());

    auto bitmap_size = Web::print_bitmap_size(paper);
    auto info = SkImageInfo::Make(bitmap_size.width(), bitmap_size.height(), kBGRA_8888_SkColorType, kOpaque_SkAlphaType, SkColorSpace::MakeSRGB());
    size_t selected_pages = 0;
    for (auto selected : pages)
        selected_pages += selected != 0;
    if (!selected_pages)
        return Error::from_string_literal("The print page ranges select no pages");

    ByteBuffer pdf;
    auto append_pdf = [&](ReadonlyBytes bytes) -> ErrorOr<void> {
        if (bytes.size() > Web::maximum_print_snapshot_size - pdf.size())
            return Error::from_string_literal("PDF exceeds the maximum output size");
        return pdf.try_append(bytes);
    };
    auto append_text = [&](StringView text) { return append_pdf(text.bytes()); };
    Vector<size_t> object_offsets;
    auto begin_object = [&]() -> ErrorOr<void> {
        TRY(object_offsets.try_append(pdf.size()));
        return append_text(TRY(String::formatted("{} 0 obj\n", object_offsets.size())));
    };

    // Each page has one opaque lossless image and its placement stream. The
    // page tree and cross-reference table use PDF's indirect object offsets.
    TRY(append_text("%PDF-1.4\n%\xe2\xe3\xcf\xd3\n"sv));
    TRY(begin_object());
    TRY(append_text("<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"sv));
    TRY(begin_object());
    TRY(append_text(TRY(String::formatted("<< /Type /Pages /Count {} /Kids [", selected_pages))));
    for (size_t page = 0; page < selected_pages; ++page)
        TRY(append_text(TRY(String::formatted(" {} 0 R", 3 + page * 3))));
    TRY(append_text(" ] >>\nendobj\n"sv));

    auto rgb_size = static_cast<size_t>(bitmap_size.width()) * bitmap_size.height() * 3;
    auto rgb = TRY(ByteBuffer::create_uninitialized(rgb_size));
    auto compressed_rgb = TRY(ByteBuffer::create_uninitialized(compressBound(rgb_size)));
    constexpr float point_per_css_pixel = 72.f / Web::css_pixels_per_inch;
    auto width = paper.width() * point_per_css_pixel;
    auto height = paper.height() * point_per_css_pixel;
    auto commands = TRY(String::formatted("q {:.5f} 0 0 {:.5f} 0 0 cm /PageImage Do Q\n", width, height));

    // Retain the original page indices so CSS counters agree with the complete document.
    size_t offset = 0;
    size_t written = 0;
    for (size_t index = 0; index < page_sizes.size(); ++index) {
        auto page_size = page_sizes[index];
        if (page_size > snapshot.size() - offset)
            return Error::from_string_literal("Invalid print snapshot");
        auto* compressed = snapshot.data<u8>() + offset;
        offset += page_size;
        if (!pages[index])
            continue;

        SkBitmap bitmap;
        if (!bitmap.tryAllocPixels(info))
            return Error::from_string_literal("Could not allocate a printed page");
        unsigned long size = info.computeMinByteSize();
        if (uncompress(static_cast<u8*>(bitmap.getPixels()), &size, compressed, page_size) != Z_OK || size != info.computeMinByteSize())
            return Error::from_string_literal("Could not decode a printed page");
        SkCanvas sheet(bitmap);
        sheet.scale(Web::print_pixels_per_css_pixel, Web::print_pixels_per_css_pixel);
        for (size_t margin = 0; margin < margin_boxes.size(); ++margin) {
            auto const& box = margin_boxes[margin];
            if (box.page_index != index)
                continue;
            if (!(box.rect.x() >= 0 && box.rect.y() >= 0 && box.rect.width() > 0 && box.rect.height() > 0
                    && box.rect.right() <= paper.width() + 0.01f && box.rect.bottom() <= paper.height() + 0.01f))
                return Error::from_string_literal("Invalid print margin box");
            auto const& description = fonts[margin];
            auto typeface = registered_typefaces.get(description.typeface_id);
            if (!typeface.has_value())
                continue;
            auto font = (*typeface)->font(box.font_size * 0.75f, description.variation_settings, {}, description.synthesis, description.metrics_overrides, description.palette);
            paint_margin_box(sheet, box, *font, print_backgrounds);
        }
        auto* destination = rgb.data();
        for (int y = 0; y < bitmap.height(); ++y) {
            auto const* source = reinterpret_cast<u8 const*>(bitmap.getAddr32(0, y));
            for (int x = 0; x < bitmap.width(); ++x) {
                *destination++ = source[2];
                *destination++ = source[1];
                *destination++ = source[0];
                source += 4;
            }
        }
        unsigned long image_size = compressed_rgb.size();
        if (compress2(compressed_rgb.data(), &image_size, rgb.data(), rgb.size(), Z_BEST_SPEED) != Z_OK)
            return Error::from_string_literal("Could not compress the printed page image");

        auto object = 3 + written * 3;
        TRY(begin_object());
        TRY(append_text(TRY(String::formatted("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 {:.5f} {:.5f}] "
                                              "/Resources << /XObject << /PageImage {} 0 R >> >> /Contents {} 0 R >>\nendobj\n",
            width, height, object + 1, object + 2))));
        TRY(begin_object());
        TRY(append_text(TRY(String::formatted("<< /Type /XObject /Subtype /Image /Width {} /Height {} "
                                              "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode /Length {} >>\nstream\n",
            bitmap.width(), bitmap.height(), image_size))));
        TRY(append_pdf(compressed_rgb.bytes().trim(image_size)));
        TRY(append_text("\nendstream\nendobj\n"sv));
        TRY(begin_object());
        TRY(append_text(TRY(String::formatted("<< /Length {} >>\nstream\n", commands.bytes().size()))));
        TRY(append_text(commands));
        TRY(append_text("endstream\nendobj\n"sv));
        ++written;
    }
    auto xref_offset = pdf.size();
    auto number_of_objects = object_offsets.size() + 1;
    TRY(append_text(TRY(String::formatted("xref\n0 {}\n0000000000 65535 f \n", number_of_objects))));
    for (auto object_offset : object_offsets)
        TRY(append_text(TRY(String::formatted("{:010} 00000 n \n", object_offset))));
    TRY(append_text(TRY(String::formatted("trailer\n<< /Size {} /Root 1 0 R >>\nstartxref\n{}\n%%EOF\n", number_of_objects, xref_offset))));

    auto result = TRY(Core::AnonymousBuffer::create_with_size(pdf.size()));
    memcpy(result.data<void>(), pdf.data(), pdf.size());
    return result;
}

}
