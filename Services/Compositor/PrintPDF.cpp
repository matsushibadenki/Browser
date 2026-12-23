/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <Compositor/FontSkia.h>
#include <Compositor/PrintPDF.h>
#include <Compositor/SkiaUtils.h>
#include <LibWebCommon/Page/PrintSnapshot.h>
#include <core/SkBitmap.h>
#include <core/SkCanvas.h>
#include <core/SkColorSpace.h>
#include <core/SkFont.h>
#include <core/SkImage.h>
#include <core/SkShader.h>
#include <core/SkRRect.h>
#include <hb.h>
#include <zlib.h>

namespace Compositor {

static SkRect sk_rect(Gfx::FloatRect rect)
{
    return SkRect::MakeXYWH(rect.x(), rect.y(), rect.width(), rect.height());
}

static void paint_margin_box(SkCanvas& canvas, Web::PrintMarginBox const& box, Gfx::Font const* gfx_font, bool paint_background)
{
    constexpr float scale = Web::print_pixels_per_css_pixel;
    auto raster_rect = [](Gfx::FloatRect rect, Color color) {
        auto scaled = rect.scaled(scale);
        return sk_rect(color.alpha() == 255 ? Web::snap_print_rect(scaled) : scaled);
    };
    auto bounds = Web::print_margin_paint_rect(box);
    auto color = [](Color color) { return SkColorSetARGB(color.alpha(), color.red(), color.green(), color.blue()); };
    SkAutoCanvasRestore restore(&canvas, true);
    SkPaint paint;
    paint.setAntiAlias(true);
    if (paint_background && box.background.alpha()) {
        paint.setColor(color(box.background));
        canvas.drawRect(raster_rect(bounds, box.background), paint);
    }
    if (paint_background && box.background_image.has_value()) {
        auto const& background = *box.background_image;
        if (auto image = Gfx::sk_image_from_decoded_image_frame(background.frame)) {
            auto tile = background.tile.scaled(scale);
            auto transform = SkMatrix::Scale(tile.width() / image->width(), tile.height() / image->height());
            transform.postTranslate(tile.x(), tile.y());
            SkPaint image_paint;
            image_paint.setShader(image->makeShader(background.repeat_x ? SkTileMode::kRepeat : SkTileMode::kDecal,
                background.repeat_y ? SkTileMode::kRepeat : SkTileMode::kDecal, SkSamplingOptions { SkFilterMode::kLinear }, &transform));
            canvas.drawRect(sk_rect(Web::snap_print_rect(background.area.scaled(scale))), image_paint);
        }
    }
    auto const& widths = box.border_widths;
    auto const& colors = box.border_colors;
    if (widths[0] > 0 && widths[1] > 0 && widths[2] > 0 && widths[3] > 0
        && colors[0] == colors[1] && colors[0] == colors[2] && colors[0] == colors[3]) {
        // Rasterize uniform borders as one ring so the translucent edge at
        // each corner is covered only once, including at fractional sizes.
        Gfx::FloatRect inner { bounds.x() + widths[3], bounds.y() + widths[0],
            bounds.width() - widths[1] - widths[3], bounds.height() - widths[0] - widths[2] };
        auto outer_rect = raster_rect(bounds, colors[0]);
        paint.setColor(color(colors[0]));
        if (inner.is_empty()) {
            canvas.drawRect(outer_rect, paint);
        } else {
            auto inner_rect = raster_rect(inner, colors[0]);
            if (!outer_rect.contains(inner_rect)) {
                // A hairline that keeps its fractional coverage can extend
                // past the snapped outer edge on an extremely narrow box.
                outer_rect = sk_rect(bounds.scaled(scale));
                inner_rect = sk_rect(inner.scaled(scale));
            }
            canvas.drawDRRect(SkRRect::MakeRect(outer_rect), SkRRect::MakeRect(inner_rect), paint);
        }
    } else {
        auto borders = print_margin_border_rects(box);
        for (size_t side = 0; side < borders.size(); ++side) {
            if (borders[side].is_empty())
                continue;
            paint.setColor(color(colors[side]));
            canvas.drawRect(raster_rect(borders[side], colors[side]), paint);
        }
    }

    auto text_rect = print_margin_text_rect(box);
    if (!gfx_font || box.text.is_empty())
        return;
    auto opt_font = skia_font(*gfx_font, 1);
    if (!opt_font.has_value())
        return;
    auto font = opt_font.release_value();
    canvas.scale(scale, scale);
    font.setHinting(SkFontHinting::kNone);
    // Match the document print painter's glyph placement on the 300 dpi grid.
    font.setSubpixel(false);
    font.setBaselineSnap(false);
    if (box.is_vertical()) {
        canvas.translate(text_rect.right(), text_rect.top());
        canvas.rotate(90);
        text_rect = { 0, 0, text_rect.height(), text_rect.width() };
    }
    auto lines = Web::print_margin_text_lines(box, text_rect.width(),
        [&](Utf16View text) { return Web::print_margin_text_advance(box, *gfx_font, text); });

    auto align = [](Web::PrintMarginAlignment alignment) {
        return static_cast<float>(to_underlying(alignment)) / 2;
    };
    auto const& metrics = gfx_font->pixel_metrics();
    auto ascent = nearbyintf(metrics.ascent);
    auto descent = nearbyintf(metrics.descent);
    auto line_height = box.line_height > 0 ? box.line_height : ascent + descent + nearbyintf(metrics.line_gap);
    auto baseline = metrics.ascent + (line_height - metrics.ascent - metrics.descent) / 2;
    Vector<Web::PrintMarginLineMetrics, 4> line_metrics;
    float total_height = 0;
    for (auto line : lines) {
        auto resolved = Web::print_margin_line_metrics(box, line, line_height, baseline);
        total_height += resolved.height;
        line_metrics.append(resolved);
    }
    auto block_offset = (text_rect.height() - total_height) * align(box.vertical_alignment);
    bool reverse_columns = box.writing_mode == Web::PrintWritingMode::VerticalLeftToRight;
    paint.setColor(color(box.color));
    // The font's edging controls glyph coverage, as in display-list replay.
    paint.setAntiAlias(false);
    auto* shaping_buffer = hb_buffer_create();
    ScopeGuard cleanup { [&] { hb_buffer_destroy(shaping_buffer); } };
    Vector<SkGlyphID> glyph_ids;
    Vector<SkPoint> glyph_positions;
    for (size_t line_index = 0; line_index < lines.size(); ++line_index) {
        auto const& line = line_metrics[line_index];
        auto block_start = text_rect.y() + (reverse_columns ? text_rect.height() - block_offset - line.height : block_offset);
        auto runs = Web::print_margin_text_runs(box, lines[line_index]);
        float inline_advance = 0;
        Vector<float, 4> run_advances;
        for (auto const& run : runs) {
            auto advance = run.image ? Web::print_margin_image_inline_size(box, *run.image)
                                     : run.upright ? gfx_font->pixel_size() : gfx_font->width(run.text);
            run_advances.append(advance);
            inline_advance += advance;
        }
        auto x = text_rect.x() + (text_rect.width() - inline_advance) * align(box.horizontal_alignment);
        for (size_t run_index = 0; run_index < runs.size(); ++run_index) {
            auto const& run = runs[run_index];
            if (run.image) {
                if (auto image = Gfx::sk_image_from_decoded_image_frame(run.image->frame)) {
                    auto size = run.image->size;
                    SkAutoCanvasRestore restore_image(&canvas, true);
                    Gfx::FloatRect rect { x, block_start + line.baseline - size.height(), size.width(), size.height() };
                    if (box.is_vertical()) {
                        canvas.translate(x, block_start + line.baseline);
                        canvas.rotate(-90);
                        rect = { 0, 0, size.width(), size.height() };
                    } else {
                        canvas.resetMatrix();
                        rect = Web::snap_print_rect(Web::print_margin_device_rect(rect, box.border_snap_scale).scaled(scale));
                    }
                    canvas.drawImageRect(image, sk_rect(rect), SkSamplingOptions { SkFilterMode::kLinear });
                }
                x += run_advances[run_index];
                continue;
            }
            auto utf8 = run.text.to_utf8();
            if (utf8.is_error())
                continue;
            auto text = utf8.value().bytes_as_string_view();
            hb_buffer_reset(shaping_buffer);
            auto length = static_cast<int>(text.length());
            hb_buffer_add_utf8(shaping_buffer, text.characters_without_null_termination(), length, 0, length);
            if (run.upright)
                hb_buffer_set_direction(shaping_buffer, HB_DIRECTION_TTB);
            hb_buffer_guess_segment_properties(shaping_buffer);
            hb_shape(gfx_font->harfbuzz_font(), shaping_buffer, nullptr, 0);
            unsigned count = 0;
            auto const* glyphs = hb_buffer_get_glyph_infos(shaping_buffer, &count);
            auto const* positions = hb_buffer_get_glyph_positions(shaping_buffer, nullptr);
            glyph_ids.clear_with_capacity();
            glyph_positions.clear_with_capacity();
            float advance = 0;
            for (unsigned index = 0; index < count; ++index) {
                auto const& position = positions[index];
                glyph_ids.append(glyphs[index].codepoint);
                auto offset_x = position.x_offset / Gfx::text_shaping_resolution;
                auto offset_y = -position.y_offset / Gfx::text_shaping_resolution;
                glyph_positions.append(run.upright ? SkPoint { offset_x, advance + offset_y } : SkPoint { advance + offset_x, offset_y });
                advance += (run.upright ? -position.y_advance : position.x_advance) / Gfx::text_shaping_resolution;
            }
            if (count) {
                auto origin = SkPoint { x, block_start + line.baseline };
                SkAutoCanvasRestore restore_run(&canvas, true);
                if (run.upright) {
                    canvas.translate(x, block_start + line.height / 2);
                    canvas.rotate(-90);
                    origin = { 0, 0 };
                } else if (!box.is_vertical() && runs.size() == 1) {
                    // Use the shaped advance for alignment, including the
                    // HarfBuzz script's own kerning and direction.
                    origin.fX = text_rect.x() + (text_rect.width() - advance) * align(box.horizontal_alignment);
                }
                canvas.drawGlyphs({ glyph_ids.data(), glyph_ids.size() }, { glyph_positions.data(), glyph_positions.size() }, origin, font, paint);
            }
            x += run_advances[run_index];
        }
        block_offset += line.height;
    }
}

ErrorOr<Core::AnonymousBuffer> encode_print_pdf(Core::AnonymousBuffer const& snapshot, ReadonlySpan<u32> page_sizes, ReadonlySpan<Gfx::FloatSize> paper_sizes, ReadonlySpan<Web::PrintMarginBox> margin_boxes, ReadonlySpan<Compositing::DisplayListFontDescription> fonts, ReadonlySpan<Compositing::TypefaceRegistration> typefaces, ReadonlySpan<u8> pages, bool print_backgrounds)
{
    if (page_sizes.is_empty() || page_sizes.size() > Web::maximum_print_pages
        || snapshot.size() > Web::maximum_print_snapshot_size
        || paper_sizes.size() != page_sizes.size() || !all_of(paper_sizes, Web::is_valid_print_paper)
        || margin_boxes.size() > page_sizes.size() * Web::maximum_print_margin_boxes
        || fonts.size() != margin_boxes.size() || typefaces.size() > fonts.size()
        || pages.size() != page_sizes.size())
        return Error::from_string_literal("Invalid print PDF input");
    TRY(snapshot.validate_backing_size());
    HashMap<u64, Gfx::Typeface const*> registered_typefaces;
    for (auto const& registration : typefaces)
        registered_typefaces.set(registration.typeface_id, registration.typeface.ptr());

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

    ByteBuffer rgb;
    ByteBuffer compressed_rgb;
    constexpr float point_per_css_pixel = 72.f / Web::css_pixels_per_inch;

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

        auto paper = paper_sizes[index];
        auto bitmap_size = Web::print_bitmap_size(paper);
        auto info = SkImageInfo::Make(bitmap_size.width(), bitmap_size.height(), kBGRA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
        auto rgb_size = static_cast<size_t>(bitmap_size.width()) * bitmap_size.height() * 3;
        TRY(rgb.try_resize(rgb_size));
        TRY(compressed_rgb.try_resize(compressBound(rgb_size)));
        auto width = paper.width() * point_per_css_pixel;
        auto height = paper.height() * point_per_css_pixel;
        auto commands = TRY(String::formatted("q {:.5f} 0 0 {:.5f} 0 0 cm /PageImage Do Q\n", width, height));

        SkBitmap bitmap;
        if (!bitmap.tryAllocPixels(info))
            return Error::from_string_literal("Could not allocate a printed page");
        unsigned long size = info.computeMinByteSize();
        if (uncompress(static_cast<u8*>(bitmap.getPixels()), &size, compressed, page_size) != Z_OK || size != info.computeMinByteSize())
            return Error::from_string_literal("Could not decode a printed page");
        SkCanvas sheet(bitmap);
        auto paint_boxes = [&](bool before_document_content) -> ErrorOr<void> {
            for (size_t margin = 0; margin < margin_boxes.size(); ++margin) {
                auto const& box = margin_boxes[margin];
                if (box.page_index != index || box.paints_before_document_content() != before_document_content)
                    continue;
                if (!Web::is_valid_print_margin_rect(box.rect, paper))
                    return Error::from_string_literal("Invalid print margin box");
                auto const& description = fonts[margin];
                RefPtr<Gfx::Font> font;
                if (auto typeface = registered_typefaces.get(description.typeface_id); typeface.has_value() && !description.is_invisible)
                    font = (*typeface)->font(description.point_size, description.variation_settings, {}, description.synthesis, description.metrics_overrides, description.palette);
                paint_margin_box(sheet, box, font.ptr(), print_backgrounds);
            }
            return {};
        };

        // Composite the paper and the lower boxes together below the document
        // raster. The alpha channel distinguishes blank paper from white content.
        SkPaint behind;
        behind.setBlendMode(SkBlendMode::kDstOver);
        if (any_of(margin_boxes, [index](auto const& box) { return box.page_index == index && box.paints_before_document_content(); })) {
            sheet.saveLayer(nullptr, &behind);
            sheet.clear(SK_ColorWHITE);
            TRY(paint_boxes(true));
            sheet.restore();
        } else {
            behind.setColor(SK_ColorWHITE);
            sheet.drawPaint(behind);
        }
        TRY(paint_boxes(false));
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
