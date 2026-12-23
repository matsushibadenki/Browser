/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGfx/Font/Font.h>
#include <LibIPC/Decoder.h>
#include <LibIPC/Encoder.h>
#include <LibUnicode/CharacterTypes.h>
#include <LibUnicode/Segmenter.h>
#include <LibWebCommon/Page/PrintSnapshot.h>

namespace Web {

Utf16View print_margin_text_for_layout(PrintMarginBox const& box)
{
    auto text = box.text.utf16_view();
    if (text.ends_with('\n'))
        return text.substring_view(0, text.length_in_code_units() - 1);
    return text;
}

Vector<PrintMarginTextRun> print_margin_text_runs(PrintMarginBox const& box, Utf16View text)
{
    if (text.is_empty())
        return {};
    if (!box.is_vertical() || box.text_orientation == PrintTextOrientation::Sideways
        || (box.text_orientation == PrintTextOrientation::Mixed && text.has_ascii_storage()))
        return { { text, false } };

    Vector<PrintMarginTextRun> runs;
    auto segmenter = Unicode::Segmenter::create(Unicode::SegmenterGranularity::Grapheme);
    size_t start = 0;
    size_t end = 0;
    bool upright = false;
    segmenter->for_each_boundary(text, [&](size_t boundary) {
        if (boundary == end)
            return IterationDecision::Continue;
        auto orientation = Unicode::vertical_orientation(text.code_point_at(end));
        bool next_upright = box.text_orientation == PrintTextOrientation::Upright
            || orientation == Unicode::VerticalOrientation::Upright || orientation == Unicode::VerticalOrientation::TransformedUpright;
        if (end > start && (upright || next_upright))
            runs.append({ text.substring_view(start, end - start), upright });
        if (upright || next_upright)
            start = end;
        upright = next_upright;
        end = boundary;
        return IterationDecision::Continue;
    });
    if (end > start)
        runs.append({ text.substring_view(start, end - start), upright });
    return runs;
}

float print_margin_text_advance(PrintMarginBox const& box, Gfx::Font const& font, Utf16View text)
{
    if (!box.is_vertical())
        return font.width(text);
    float advance = 0;
    for (auto const& run : print_margin_text_runs(box, text))
        advance += run.upright ? font.pixel_size() : font.width(run.text);
    return advance;
}

Vector<Utf16View> print_margin_text_lines(PrintMarginBox const& box, float inline_size, Function<float(Utf16View)> measure)
{
    Vector<Utf16View> lines;
    auto segmenter = Unicode::Segmenter::create(Unicode::SegmenterGranularity::Line);
    for (auto paragraph : print_margin_text_for_layout(box).split_view('\n', SplitBehavior::KeepEmpty)) {
        if (measure(paragraph) <= inline_size) {
            lines.append(paragraph);
            continue;
        }
        size_t start = 0;
        size_t last_break = 0;
        size_t last_end = 0;
        segmenter->for_each_boundary(paragraph, [&](size_t boundary) {
            if (boundary <= start)
                return IterationDecision::Continue;
            auto end = boundary;
            while (end > start && paragraph.code_unit_at(end - 1) == ' ')
                --end;
            if (last_break > start && measure(paragraph.substring_view(start, end - start)) > inline_size) {
                lines.append(paragraph.substring_view(start, last_end - start));
                start = last_break;
            }
            last_break = boundary;
            last_end = max(end, start);
            return IterationDecision::Continue;
        });
        lines.append(paragraph.substring_view(start));
    }
    return lines;
}

}

template<>
ErrorOr<void> IPC::encode(Encoder& encoder, Web::PrintMarginBox const& box)
{
    TRY(encoder.encode(box.page_index));
    TRY(encoder.encode(box.rect));
    TRY(encoder.encode(box.text));
    TRY(encoder.encode(box.font_family));
    TRY(encoder.encode(box.color));
    TRY(encoder.encode(box.background));
    TRY(encoder.encode(box.font_size));
    TRY(encoder.encode(box.line_height));
    TRY(encoder.encode(box.border_snap_scale));
    for (size_t side = 0; side < 4; ++side) {
        TRY(encoder.encode(box.text_insets[side]));
        TRY(encoder.encode(box.border_widths[side]));
        TRY(encoder.encode(box.border_colors[side]));
    }
    TRY(encoder.encode(box.font_weight));
    TRY(encoder.encode(box.italic));
    TRY(encoder.encode(box.horizontal_alignment));
    TRY(encoder.encode(box.vertical_alignment));
    TRY(encoder.encode(box.writing_mode));
    TRY(encoder.encode(box.text_orientation));
    return {};
}

template<>
ErrorOr<Web::PrintMarginBox> IPC::decode(Decoder& decoder)
{
    auto box = Web::PrintMarginBox {
        .page_index = TRY(decoder.decode<u32>()),
        .rect = TRY(decoder.decode<Gfx::FloatRect>()),
        .text = TRY(decoder.decode<Utf16String>()),
        .font_family = TRY(decoder.decode<Utf16String>()),
        .color = TRY(decoder.decode<Color>()),
        .background = TRY(decoder.decode<Color>()),
        .font_size = TRY(decoder.decode<float>()),
        .line_height = TRY(decoder.decode<float>()),
        .border_snap_scale = TRY(decoder.decode<float>()),
    };
    for (size_t side = 0; side < 4; ++side) {
        box.text_insets[side] = TRY(decoder.decode<float>());
        box.border_widths[side] = TRY(decoder.decode<float>());
        box.border_colors[side] = TRY(decoder.decode<Color>());
        if (!(box.border_widths[side] >= 0 && box.border_widths[side] <= box.text_insets[side]
                && box.text_insets[side] <= 8192))
            return Error::from_string_literal("Invalid print margin box insets");
    }
    box.font_weight = TRY(decoder.decode<u16>());
    box.italic = TRY(decoder.decode<bool>());
    box.horizontal_alignment = TRY(decoder.decode<Web::PrintMarginAlignment>());
    box.vertical_alignment = TRY(decoder.decode<Web::PrintMarginAlignment>());
    box.writing_mode = TRY(decoder.decode<Web::PrintWritingMode>());
    box.text_orientation = TRY(decoder.decode<Web::PrintTextOrientation>());
    if (box.page_index >= Web::maximum_print_pages
        || box.text.length_in_code_units() > Web::maximum_print_margin_text
        || box.font_family.length_in_code_units() > Web::maximum_print_margin_text
        || !(box.font_size >= 1 && box.font_size <= 512)
        || !(box.line_height >= 0 && box.line_height <= 8192)
        || !(box.border_snap_scale >= 0.01f && box.border_snap_scale <= 100.f)
        || box.writing_mode > Web::PrintWritingMode::VerticalLeftToRight
        || box.text_orientation > Web::PrintTextOrientation::Sideways
        || box.font_weight > 1000
        || box.horizontal_alignment > Web::PrintMarginAlignment::End
        || box.vertical_alignment > Web::PrintMarginAlignment::End)
        return Error::from_string_literal("Invalid print margin box");
    return box;
}

template<>
ErrorOr<void> IPC::encode(Encoder& encoder, Web::PrintDecoration const& decoration)
{
    TRY(encoder.encode(decoration.rect));
    return encoder.encode(decoration.color);
}

template<>
ErrorOr<Web::PrintDecoration> IPC::decode(Decoder& decoder)
{
    return Web::PrintDecoration { TRY(decoder.decode<Gfx::IntRect>()), TRY(decoder.decode<Color>()) };
}
