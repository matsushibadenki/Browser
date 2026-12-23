/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibIPC/Decoder.h>
#include <LibIPC/Encoder.h>
#include <LibWebCommon/Page/PrintSnapshot.h>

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
    TRY(encoder.encode(box.font_weight));
    TRY(encoder.encode(box.italic));
    TRY(encoder.encode(box.horizontal_alignment));
    TRY(encoder.encode(box.vertical_alignment));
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
        .font_weight = TRY(decoder.decode<u16>()),
        .italic = TRY(decoder.decode<bool>()),
        .horizontal_alignment = TRY(decoder.decode<Web::PrintMarginAlignment>()),
        .vertical_alignment = TRY(decoder.decode<Web::PrintMarginAlignment>()),
    };
    if (box.page_index >= Web::maximum_print_pages
        || box.text.length_in_code_units() > Web::maximum_print_margin_text
        || box.font_family.length_in_code_units() > Web::maximum_print_margin_text
        || !(box.font_size >= 1 && box.font_size <= 512)
        || box.font_weight > 1000
        || box.horizontal_alignment > Web::PrintMarginAlignment::End
        || box.vertical_alignment > Web::PrintMarginAlignment::End)
        return Error::from_string_literal("Invalid print margin box");
    return box;
}
