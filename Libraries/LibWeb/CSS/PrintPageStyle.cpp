/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/UnicodeUtils.h>
#include <AK/Utf16StringBuilder.h>
#include <LibWeb/CSS/CalculationResolutionContext.h>
#include <LibWeb/CSS/PrintPageStyle.h>
#include <LibWeb/CSS/PropertyID.h>
#include <LibWeb/CSS/RustDescriptorBlock.h>
#include <LibWeb/CSS/StyleScope.h>
#include <LibWeb/CSS/StyleSheetState.h>
#include <LibWeb/CSS/StyleValues/CalculatedStyleValue.h>
#include <LibWeb/CSS/StyleValues/LengthStyleValue.h>
#include <LibWeb/CSS/StyleValues/PercentageStyleValue.h>
#include <LibWeb/CSS/StyleValues/StyleValueList.h>
#include <LibWeb/DOM/Document.h>
#include <LibWebCommon/Page/PrintSnapshot.h>

namespace Web::CSS {

static Optional<double> resolve_length(StyleValue const& value, Length::ResolutionContext const& context, Optional<Length> percentage_basis = {})
{
    if (value.is_length())
        return value.as_length().length().to_px_without_rounding(context);
    if (value.is_percentage() && percentage_basis.has_value())
        return percentage_basis->percentage_of(value.as_percentage().percentage()).raw_value();
    if (value.is_calculated()) {
        if (auto length = value.as_calculated().resolve_length({ .percentage_basis = percentage_basis, .length_resolution_context = context }); length.has_value())
            return length->to_px_without_rounding(context);
    }
    if (value.to_keyword() == Keyword::Auto || value.is_css_wide_keyword())
        return 0;
    return {};
}

static Gfx::FloatSize named_paper_size(Keyword keyword, Gfx::FloatSize fallback)
{
    auto mm = [](float width, float height) { return Gfx::FloatSize { width, height }.scaled(css_pixels_per_millimeter); };
    auto inches = [](float width, float height) { return Gfx::FloatSize { width, height }.scaled(css_pixels_per_inch); };
    switch (keyword) {
    case Keyword::A4:
        return default_print_paper;
    case Keyword::A5:
        return mm(148, 210);
    case Keyword::A3:
        return mm(297, 420);
    case Keyword::B5:
        return mm(176, 250);
    case Keyword::B4:
        return mm(250, 353);
    case Keyword::JisB5:
        return mm(182, 257);
    case Keyword::JisB4:
        return mm(257, 364);
    case Keyword::Letter:
        return inches(8.5f, 11);
    case Keyword::Legal:
        return inches(8.5f, 14);
    case Keyword::Ledger:
        return inches(11, 17);
    default:
        return fallback;
    }
}

static Gfx::FloatSize resolve_paper_size(StyleValue const* value, Length::ResolutionContext const& context, Gfx::FloatSize fallback)
{
    if (!value)
        return fallback;
    auto const* first = value;
    auto const* second = value;
    StyleValueVector values;
    if (value->is_value_list()) {
        values = value->as_value_list().values();
        first = values[0].ptr();
        if (values.size() > 1)
            second = values[1].ptr();
    }

    if (auto width = resolve_length(*first, context); width.has_value() && *width > 0) {
        if (auto height = resolve_length(*second, context); height.has_value() && *height > 0)
            return { static_cast<float>(*width), static_cast<float>(*height) };
    }
    auto paper = named_paper_size(first->to_keyword(), fallback);
    if (((first->to_keyword() == Keyword::Landscape || second->to_keyword() == Keyword::Landscape) && paper.width() < paper.height())
        || ((first->to_keyword() == Keyword::Portrait || second->to_keyword() == Keyword::Portrait) && paper.width() > paper.height()))
        paper = { paper.height(), paper.width() };
    return paper;
}

using MarginProperties = HashMap<PropertyID, NonnullRefPtr<StyleValue const>>;
using MarginRules = HashMap<Utf16String, MarginProperties>;

static Utf16String margin_font_family(StyleValue const& value)
{
    if (value.is_value_list())
        return margin_font_family(*value.as_value_list().value_at(0, false));
    if (value.is_string() || value.is_custom_ident())
        return string_from_style_value(value).to_utf16_string();
    switch (value.to_keyword()) {
    case Keyword::SansSerif:
        return "sans-serif"_utf16;
    case Keyword::Monospace:
        return "monospace"_utf16;
    default:
        return "serif"_utf16;
    }
}

static Optional<PrintPageStyle::MarginBox> resolve_margin_box(MarginProperties const& properties, Length::ResolutionContext const& context)
{
    auto content = properties.get(PropertyID::Content);
    if (!content.has_value() || first_is_one_of((*content)->to_keyword(), Keyword::None, Keyword::Normal)
        || (*content)->is_css_wide_keyword())
        return {};
    PrintMarginBox box;
    if (auto value = properties.get(PropertyID::Color); value.has_value())
        box.color = (*value)->to_color({}).value_or(Color::Black);
    if (auto value = properties.get(PropertyID::BackgroundColor); value.has_value())
        box.background = (*value)->to_color({}).value_or(Color::Transparent);
    if (auto value = properties.get(PropertyID::FontSize); value.has_value())
        box.font_size = clamp(resolve_length(**value, context, Length::make_px(16)).value_or(16), 1.0, 512.0);
    if (auto value = properties.get(PropertyID::FontFamily); value.has_value()) {
        auto family = margin_font_family(**value);
        if (family.length_in_code_units() <= maximum_print_margin_text)
            box.font_family = move(family);
    }
    if (auto value = properties.get(PropertyID::FontWeight); value.has_value()) {
        auto const& data = *(*value)->rust_style_value_data();
        if ((*value)->is_number())
            box.font_weight = clamp(data.number.value, 1.0, 1000.0);
        else if (first_is_one_of((*value)->to_keyword(), Keyword::Bold, Keyword::Bolder))
            box.font_weight = 700;
    }
    if (auto value = properties.get(PropertyID::FontStyle); value.has_value())
        box.italic = first_is_one_of((*value)->to_keyword(), Keyword::Italic, Keyword::Oblique);
    return PrintPageStyle::MarginBox { move(box), **content };
}

static void resolve_margin_boxes(PrintPageStyle& style, MarginRules const& rules, Length::ResolutionContext const& context, Gfx::FloatRect border_area)
{
    using Align = PrintMarginAlignment;
    auto box_for = [&](Utf16String const& name) -> Optional<PrintPageStyle::MarginBox> {
        if (auto found = rules.find(name); found != rules.end())
            return resolve_margin_box(found->value, context);
        return {};
    };
    auto place_box = [&](PrintPageStyle::MarginBox box, Utf16String const& name, Gfx::FloatRect rect, Align horizontal, Align vertical) {
        if (rect.is_empty())
            return;
        box.layout.rect = rect;
        auto const& properties = rules.find(name)->value;
        if (auto value = properties.get(PropertyID::TextAlign); value.has_value()) {
            if (first_is_one_of((*value)->to_keyword(), Keyword::Left, Keyword::Start))
                horizontal = Align::Start;
            else if (first_is_one_of((*value)->to_keyword(), Keyword::Right, Keyword::End))
                horizontal = Align::End;
            else if ((*value)->to_keyword() == Keyword::Center)
                horizontal = Align::Center;
        }
        if (auto value = properties.get(PropertyID::VerticalAlign); value.has_value()) {
            if ((*value)->to_keyword() == Keyword::Top)
                vertical = Align::Start;
            else if ((*value)->to_keyword() == Keyword::Bottom)
                vertical = Align::End;
            else if ((*value)->to_keyword() == Keyword::Middle)
                vertical = Align::Center;
        }
        box.layout.horizontal_alignment = horizontal;
        box.layout.vertical_alignment = vertical;
        style.margin_boxes.append(move(box));
    };
    auto place_band = [&](Array<Utf16String, 3> const& names, Gfx::FloatRect rect, bool horizontal) {
        Array boxes { box_for(names[0]), box_for(names[1]), box_for(names[2]) };
        auto count = boxes[0].has_value() + boxes[1].has_value() + boxes[2].has_value();
        if (!count)
            return;
        // Center boxes stay centered between the two corners. When the center is
        // empty, the two outside boxes can use the corresponding halves.
        auto slots = count == 1 ? 1 : boxes[1].has_value() ? 3
                                                           : 2;
        auto length = (horizontal ? rect.width() : rect.height()) / slots;
        for (size_t position = 0; position < boxes.size(); ++position) {
            if (!boxes[position].has_value())
                continue;
            auto slot = slots == 1 ? 0 : slots == 2 ? position / 2
                                                    : position;
            auto section = horizontal
                ? Gfx::FloatRect { rect.x() + slot * length, rect.y(), length, rect.height() }
                : Gfx::FloatRect { rect.x(), rect.y() + slot * length, rect.width(), length };
            auto alignment = static_cast<Align>(position);
            place_box(boxes[position].release_value(), names[position], section,
                horizontal ? alignment : Align::Center, horizontal ? Align::Center : alignment);
        }
    };
    auto place_corner = [&](Utf16String const& name, Gfx::FloatRect rect, Align horizontal) {
        if (auto box = box_for(name); box.has_value())
            place_box(box.release_value(), name, rect, horizontal, Align::Center);
    };

    auto left = clamp(border_area.left(), 0.f, style.paper.width());
    auto right = clamp(border_area.right(), left, style.paper.width());
    auto top = clamp(border_area.top(), 0.f, style.paper.height());
    auto bottom = clamp(border_area.bottom(), top, style.paper.height());
    place_band({ "top-left"_utf16, "top-center"_utf16, "top-right"_utf16 },
        { left, 0, right - left, top }, true);
    place_band({ "bottom-left"_utf16, "bottom-center"_utf16, "bottom-right"_utf16 },
        { left, bottom, right - left, style.paper.height() - bottom }, true);
    place_band({ "left-top"_utf16, "left-middle"_utf16, "left-bottom"_utf16 },
        { 0, top, left, bottom - top }, false);
    place_band({ "right-top"_utf16, "right-middle"_utf16, "right-bottom"_utf16 },
        { right, top, style.paper.width() - right, bottom - top }, false);
    place_corner("top-left-corner"_utf16, { 0, 0, left, top }, Align::End);
    place_corner("top-right-corner"_utf16, { right, 0, style.paper.width() - right, top }, Align::Start);
    place_corner("bottom-left-corner"_utf16, { 0, bottom, left, style.paper.height() - bottom }, Align::End);
    place_corner("bottom-right-corner"_utf16, { right, bottom, style.paper.width() - right, style.paper.height() - bottom }, Align::Start);
}

static void append_margin_content(Utf16StringBuilder& text, StyleValue const& value, u32 page_number, u32 page_count)
{
    auto remaining = maximum_print_margin_text - text.length_in_code_units();
    if (remaining == 0)
        return;
    if (value.is_content()) {
        auto const& inner = value.rust_style_value_data()->content._0->content;
        auto content = StyleValue::adopt_rust_style_value_data(StyleValueFFI::rust_style_value_retain(static_cast<StyleValueFFI::StyleValueData const*>(inner.pointer)));
        append_margin_content(text, *content, page_number, page_count);
    } else if (value.is_value_list()) {
        for (auto const& item : value.as_value_list().values())
            append_margin_content(text, *item, page_number, page_count);
    } else if (value.is_string()) {
        auto string = css_string_from_rust(&value.rust_style_value_data()->string.string);
        auto length = min(remaining, string.length_in_code_units());
        auto view = string.view();
        if (length < view.length_in_code_units() && AK::UnicodeUtils::is_utf16_high_surrogate(view.code_unit_at(length - 1))
            && AK::UnicodeUtils::is_utf16_low_surrogate(view.code_unit_at(length)))
            --length;
        text.append(view.substring_view(0, length));
    } else if (value.is_counter()) {
        auto name = css_string_from_rust(&value.rust_style_value_data()->counter._0->counter_name);
        if (remaining < 3)
            return;
        if (name == "page"_utf16_fly_string)
            text.appendff("{}", page_number);
        else if (name == "pages"_utf16_fly_string)
            text.appendff("{}", page_count);
    }
}

void PrintPageStyle::append_margin_boxes(Vector<PrintMarginBox>& boxes, u32 page_index, u32 page_count) const
{
    for (auto const& box : margin_boxes) {
        Utf16StringBuilder text;
        append_margin_content(text, *box.content, page_index + 1, page_count);
        auto layout = box.layout;
        layout.page_index = page_index;
        layout.text = text.to_string();
        boxes.append(move(layout));
    }
}

PrintPageStyle resolve_print_page_style(DOM::Document const& document, PrintSettings const& settings, u8 page_class, Optional<Gfx::FloatSize> paper)
{
    Vector<Parser::ValueParserFFI::NativeStyleSheet const*> sheets;
    document.style_scope().for_each_css_and_adopted_style_sheet([&](StyleSheetState& sheet) {
        if (!sheet.disabled())
            sheets.append(sheet.native_sheet().handle());
    });
    MarginRules margin_rules;
    RustDescriptorBlock descriptors { Parser::ValueParserFFI::rust_style_sheets_print_page_descriptors(sheets.data(), sheets.size(), page_class, &margin_rules,
        [](void* context, Parser::ValueParserFFI::FfiUtf16View name, u16 property, void const* value) {
            auto& rules = *static_cast<MarginRules*>(context);
            auto key = Utf16String::from_utf16({ reinterpret_cast<char16_t const*>(name.utf16), name.length });
            rules.ensure(move(key)).set(static_cast<PropertyID>(property),
                StyleValue::adopt_rust_style_value_data(StyleValueFFI::rust_style_value_retain(static_cast<StyleValueFFI::StyleValueData const*>(value))));
        }) };

    auto context = Length::ResolutionContext::for_document(document);
    auto paper_size = paper.has_value() ? *paper : resolve_paper_size(descriptors.descriptor(DescriptorID::Size).ptr(), context, settings.paper);
    if (!is_valid_print_paper(paper_size))
        paper_size = settings.paper;
    context.viewport_rect = { {}, CSSPixelSize { paper_size.width(), paper_size.height() } };

    constexpr Array margins { DescriptorID::MarginTop, DescriptorID::MarginRight, DescriptorID::MarginBottom, DescriptorID::MarginLeft };
    constexpr Array paddings { DescriptorID::PaddingTop, DescriptorID::PaddingRight, DescriptorID::PaddingBottom, DescriptorID::PaddingLeft };
    Array<float, 4> margin_insets;
    Array<float, 4> content_insets;
    for (size_t side = 0; side < content_insets.size(); ++side) {
        auto axis = side % 2 == 0 ? paper_size.height() : paper_size.width();
        auto basis = Length::make_px(axis);
        auto margin = descriptors.descriptor(margins[side]);
        auto padding = descriptors.descriptor(paddings[side]);
        margin_insets[side] = clamp(margin ? resolve_length(*margin, context, basis).value_or(settings.margins[side]) : settings.margins[side],
            -static_cast<double>(axis), static_cast<double>(axis));
        auto padding_size = padding ? resolve_length(*padding, context, basis).value_or(0) : 0;
        content_insets[side] = clamp(margin_insets[side] + padding_size, -static_cast<double>(axis), static_cast<double>(axis));
    }
    auto inset_area = [&](Array<float, 4> const& insets) {
        return Gfx::FloatRect { insets[3], insets[0], max(1.f, paper_size.width() - insets[3] - insets[1]), max(1.f, paper_size.height() - insets[0] - insets[2]) };
    };
    PrintPageStyle style { paper_size, inset_area(content_insets), {} };
    resolve_margin_boxes(style, margin_rules, context, inset_area(margin_insets));
    return style;
}

}
