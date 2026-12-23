/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/UnicodeUtils.h>
#include <AK/Utf16StringBuilder.h>
#include <LibGfx/FontCascadeList.h>
#include <LibWeb/CSS/CalculationResolutionContext.h>
#include <LibWeb/CSS/FontFaceSnapshot.h>
#include <LibWeb/CSS/FontResolution.h>
#include <LibWeb/CSS/Parser/RustSyntaxParsing.h>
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

struct MarginContent {
    Utf16StringBuilder text;
    StyleValue const* quotes;
    size_t quote_depth { 0 };
    u32 page_number;
    u32 page_count;
};

static void append_margin_content(MarginContent&, StyleValue const&);

static Utf16String margin_text(PrintPageStyle::MarginBox const& box, u32 page_number, u32 page_count)
{
    MarginContent result { {}, box.quotes.ptr(), 0, page_number, page_count };
    append_margin_content(result, *box.content);
    auto string = result.text.to_string();
    if (box.preserves_newlines)
        return string;
    Utf16StringBuilder collapsed;
    bool pending_space = false;
    for (auto character : string.utf16_view()) {
        if (first_is_one_of(character, U' ', U'\t', U'\r', U'\n', U'\f')) {
            pending_space = !collapsed.is_empty();
            continue;
        }
        if (pending_space)
            collapsed.append_code_point(' ');
        pending_space = false;
        collapsed.append_code_point(character);
    }
    return collapsed.to_string();
}

static float margin_font_size(StyleValue const& value, Length::ResolutionContext const& context)
{
    return clamp(resolve_length(value, context, Length::make_px(context.font_metrics.font_size)).value_or(context.font_metrics.font_size), 1.0, 512.0);
}

static void apply_margin_font_weight(PrintMarginBox& box, StyleValue const& value)
{
    if (value.is_number())
        box.font_weight = clamp(value.rust_style_value_data()->number.value, 1.0, 1000.0);
    else if (first_is_one_of(value.to_keyword(), Keyword::Bold, Keyword::Bolder))
        box.font_weight = 700;
    else if (first_is_one_of(value.to_keyword(), Keyword::Normal, Keyword::Lighter))
        box.font_weight = 400;
}

RefPtr<Gfx::Font const> resolve_print_margin_font(DOM::Document const& document, PrintMarginBox const& box)
{
    if (box.text.is_empty())
        return {};
    auto name = Utf16FlyString { box.font_family };
    ComputedFontFamily family { GenericFontFamily::Serif };
    if (name == "sans-serif"_utf16_fly_string)
        family = GenericFontFamily::SansSerif;
    else if (name == "monospace"_utf16_fly_string)
        family = GenericFontFamily::Monospace;
    else if (!name.is_empty() && name != "serif"_utf16_fly_string)
        family = ComputedFontFamilyName { name, ComputedFontFamilySyntax::CustomIdent };
    auto const& computer = document.font_computer();
    auto snapshot = computer.font_face_snapshot();
    auto key = ComputedFontCacheKey {
        .font_families = { move(family) },
        .font_optical_sizing = FontOpticalSizing::Auto,
        .font_size = CSSPixels::nearest_value_for(box.font_size),
        .font_slope = box.italic ? 1 : 0,
        .font_weight = static_cast<double>(box.font_weight),
        .font_width = Percentage { 100 },
        .feature_values = {},
        .font_feature_values_scope = document.style_scope().style_engine_tree_scope(),
    };
    auto cascade = computer.font_cascade_memo().resolve(*snapshot, key, computer.font_feature_values_provider(key.font_feature_values_scope));
    for (auto code_point : box.text.utf16_view()) {
        if (code_point > 0x20) {
            auto const& font = cascade->font_for_code_point(code_point);
            if (!font.is_invisible())
                return &font;
            break;
        }
    }
    return &cascade->first_available_font();
}

static float margin_line_height(StyleValue const& value, Length::ResolutionContext context, float font_size)
{
    context.font_metrics.font_size = font_size;
    auto length = value.is_number()
        ? value.rust_style_value_data()->number.value * font_size
        : resolve_length(value, context, Length::make_px(font_size)).value_or(0);
    return clamp(length, 0.0, 8192.0);
}

static Optional<PrintPageStyle::MarginBox> resolve_margin_box(MarginProperties const& properties, Length::ResolutionContext const& context, PrintMarginBox const& inherited, StyleValue const* inherited_line_height, bool inherited_newlines)
{
    auto content = properties.get(PropertyID::Content);
    if (!content.has_value() || first_is_one_of((*content)->to_keyword(), Keyword::None, Keyword::Normal)
        || (*content)->is_css_wide_keyword())
        return {};
    auto box = inherited;
    if (auto value = properties.get(PropertyID::Color); value.has_value())
        box.color = (*value)->to_color({}).value_or(box.color);
    if (auto value = properties.get(PropertyID::BackgroundColor); value.has_value())
        box.background = (*value)->to_color({}).value_or(Color::Transparent);
    if (auto value = properties.get(PropertyID::FontFamily); value.has_value()) {
        auto family = margin_font_family(**value);
        if (family.length_in_code_units() <= maximum_print_margin_text)
            box.font_family = move(family);
    }
    if (auto value = properties.get(PropertyID::FontSize); value.has_value()) {
        auto font_context = context;
        bool uses_monospace = box.font_family == "monospace"_utf16;
        bool inherited_monospace = inherited.font_family == "monospace"_utf16;
        if (uses_monospace != inherited_monospace)
            font_context.font_metrics.font_size *= uses_monospace ? 13.0 / 16.0 : 16.0 / 13.0;
        box.font_size = margin_font_size(**value, font_context);
    }
    if (auto value = properties.get(PropertyID::FontWeight); value.has_value())
        apply_margin_font_weight(box, **value);
    if (auto value = properties.get(PropertyID::FontStyle); value.has_value())
        box.italic = first_is_one_of((*value)->to_keyword(), Keyword::Italic, Keyword::Oblique);
    if (auto value = properties.get(PropertyID::LineHeight); value.has_value())
        box.line_height = margin_line_height(**value, context, box.font_size);
    else if (inherited_line_height)
        box.line_height = margin_line_height(*inherited_line_height, context, inherited_line_height->is_number() ? box.font_size : inherited.font_size);
    RefPtr<StyleValue const> quotes;
    if (auto value = properties.get(PropertyID::Quotes); value.has_value())
        quotes = *value;
    auto whitespace = properties.get(PropertyID::WhiteSpaceCollapse);
    bool preserves_newlines = whitespace.has_value() ? first_is_one_of((*whitespace)->to_keyword(), Keyword::Preserve, Keyword::PreserveBreaks, Keyword::BreakSpaces) : inherited_newlines;
    return PrintPageStyle::MarginBox { move(box), **content, move(quotes), preserves_newlines };
}

struct MarginDimension {
    Optional<float> length;
    Optional<float> margin_start;
    Optional<float> margin_end;
    float insets { 0 };
    float min_content { 0 };
    float max_content { 0 };
    Optional<float> minimum {};
    Optional<float> maximum {};

    float space_outside_content() const
    {
        return insets + margin_start.value_or(0) + margin_end.value_or(0);
    }
    float outer_min() const { return length.value_or(min_content) + space_outside_content(); }
    float outer_max() const { return length.value_or(max_content) + space_outside_content(); }
};

struct MarginBoxGeometry {
    PrintPageStyle::MarginBox box;
    MarginDimension horizontal;
    MarginDimension vertical;
};

static MarginBoxGeometry measure_margin_box(DOM::Document const& document, PrintPageStyle::MarginBox box, MarginProperties const& properties, Length::ResolutionContext context, Gfx::FloatSize available)
{
    context.font_metrics.font_size = box.layout.font_size;
    auto value_for = [&](PropertyID id, float basis) -> Optional<float> {
        auto value = properties.get(id);
        if (!value.has_value() || (*value)->to_keyword() == Keyword::Auto)
            return {};
        if (auto length = resolve_length(**value, context, Length::make_px(basis)); length.has_value())
            return clamp(*length, -8192.0, 8192.0);
        return {};
    };
    constexpr Array paddings { PropertyID::PaddingTop, PropertyID::PaddingRight, PropertyID::PaddingBottom, PropertyID::PaddingLeft };
    constexpr Array border_widths { PropertyID::BorderTopWidth, PropertyID::BorderRightWidth, PropertyID::BorderBottomWidth, PropertyID::BorderLeftWidth };
    constexpr Array border_styles { PropertyID::BorderTopStyle, PropertyID::BorderRightStyle, PropertyID::BorderBottomStyle, PropertyID::BorderLeftStyle };
    constexpr Array border_colors { PropertyID::BorderTopColor, PropertyID::BorderRightColor, PropertyID::BorderBottomColor, PropertyID::BorderLeftColor };
    for (size_t side = 0; side < 4; ++side) {
        auto style = properties.get(border_styles[side]);
        if (style.has_value() && (*style)->to_keyword() == Keyword::Solid) {
            auto border = properties.get(border_widths[side]);
            float default_width = 3;
            if (border.has_value() && (*border)->to_keyword() == Keyword::Thin)
                default_width = 1;
            if (border.has_value() && (*border)->to_keyword() == Keyword::Thick)
                default_width = 5;
            box.layout.border_widths[side] = max(0.f, value_for(border_widths[side], available.width()).value_or(default_width));
            auto color = properties.get(border_colors[side]);
            box.layout.border_colors[side] = color.has_value() ? (*color)->to_color({}).value_or(box.layout.color) : box.layout.color;
        }
        auto padding = max(0.f, value_for(paddings[side], available.width()).value_or(0));
        box.layout.text_insets[side] = min(8192.f, padding + box.layout.border_widths[side]);
    }

    auto margin_for = [&](PropertyID id, float basis) -> Optional<float> {
        if (!properties.contains(id))
            return 0;
        return value_for(id, basis);
    };
    MarginDimension horizontal {
        value_for(PropertyID::Width, available.width()),
        margin_for(PropertyID::MarginLeft, available.width()),
        margin_for(PropertyID::MarginRight, available.width()),
        box.layout.text_insets[1] + box.layout.text_insets[3],
    };
    MarginDimension vertical {
        value_for(PropertyID::Height, available.height()),
        margin_for(PropertyID::MarginTop, available.height()),
        margin_for(PropertyID::MarginBottom, available.height()),
        box.layout.text_insets[0] + box.layout.text_insets[2],
    };

    auto text = margin_text(box, 1, 1);
    auto text_style = box.layout;
    text_style.text = text;
    if (auto font = resolve_print_margin_font(document, text_style)) {
        size_t lines = 0;
        auto view = text.utf16_view();
        for (auto line : view.split_view('\n', SplitBehavior::KeepEmpty)) {
            ++lines;
            horizontal.max_content = max(horizontal.max_content, font->width(line));
            for (auto word : line.split_view(' ', SplitBehavior::Nothing))
                horizontal.min_content = max(horizontal.min_content, font->width(word));
        }
        auto const& metrics = font->pixel_metrics();
        auto line_height = box.layout.line_height > 0
            ? box.layout.line_height
            : round(metrics.ascent) + round(metrics.descent) + round(metrics.line_gap);
        vertical.max_content = vertical.min_content = lines * line_height;
    }
    auto set_dimensions = [&](MarginDimension& dimension, PropertyID size, PropertyID minimum, PropertyID maximum, float available_size) {
        auto sizing = properties.get(PropertyID::BoxSizing);
        auto resolve_dimension = [&](PropertyID property) -> Optional<float> {
            auto value = properties.get(property);
            if (!value.has_value())
                return {};
            switch ((*value)->to_keyword()) {
            case Keyword::MinContent:
                return dimension.min_content;
            case Keyword::MaxContent:
                return dimension.max_content;
            case Keyword::FitContent:
                return clamp(available_size - dimension.space_outside_content(), dimension.min_content, dimension.max_content);
            default:
                break;
            }
            auto length = value_for(property, available_size);
            if (length.has_value() && sizing.has_value() && (*sizing)->to_keyword() == Keyword::BorderBox)
                return max(0.f, *length - dimension.insets);
            return length;
        };
        dimension.length = resolve_dimension(size);
        dimension.minimum = resolve_dimension(minimum);
        dimension.maximum = resolve_dimension(maximum);
    };
    set_dimensions(horizontal, PropertyID::Width, PropertyID::MinWidth, PropertyID::MaxWidth, available.width());
    set_dimensions(vertical, PropertyID::Height, PropertyID::MinHeight, PropertyID::MaxHeight, available.height());
    return { move(box), horizontal, vertical };
}

// Distribute a variable-width band's free space between two outer sizes.
static Gfx::FloatSize distribute_margin_extent(MarginDimension const& a, MarginDimension const& b, float available)
{
    if (a.length.has_value())
        return { a.outer_max(), b.length.has_value() ? b.outer_max() : max(b.space_outside_content(), available - a.outer_max()) };
    if (b.length.has_value())
        return { max(a.space_outside_content(), available - b.outer_max()), b.outer_max() };

    auto a_base = a.outer_min();
    auto b_base = b.outer_min();
    auto a_flex = a_base;
    auto b_flex = b_base;
    if (a.outer_max() + b.outer_max() < available) {
        a_base = a_flex = a.outer_max();
        b_base = b_flex = b.outer_max();
    } else if (a_base + b_base < available) {
        a_flex = a.outer_max() - a_base;
        b_flex = b.outer_max() - b_base;
    }
    auto remaining = available - a_base - b_base;
    auto share = a_flex + b_flex > 0 ? a_flex / (a_flex + b_flex) : 0.5f;
    return { max(a.space_outside_content(), a_base + remaining * share), max(b.space_outside_content(), b_base + remaining * (1 - share)) };
}

static Gfx::FloatSize resolve_fixed_extent(MarginDimension const& dimension, float available, bool outer_edge_at_start)
{
    auto start = dimension.margin_start.value_or(0);
    auto end = dimension.margin_end.value_or(0);
    auto content = dimension.length.value_or(max(0.f, available - start - end - dimension.insets));
    auto used = max(dimension.minimum.value_or(0), min(dimension.maximum.value_or(content), content));
    auto extent = used + dimension.insets;
    if (!dimension.length.has_value() && used == content)
        return { start, extent };
    auto remaining = available - extent - start - end;
    bool start_auto = remaining >= 0 && !dimension.margin_start.has_value();
    bool end_auto = remaining >= 0 && !dimension.margin_end.has_value();
    if (start_auto)
        start = end_auto ? remaining / 2 : remaining;
    else if (!end_auto && outer_edge_at_start)
        start += remaining;
    return { start, extent };
}

static void resolve_margin_boxes(DOM::Document const& document, PrintPageStyle& style, MarginRules const& rules, Length::ResolutionContext const& context, Gfx::FloatRect border_area, PrintMarginBox const& inherited, StyleValue const* inherited_line_height, bool inherited_newlines)
{
    using Align = PrintMarginAlignment;
    auto box_for = [&](Utf16String const& name, Gfx::FloatSize available) -> Optional<MarginBoxGeometry> {
        auto found = rules.find(name);
        if (found == rules.end())
            return {};
        auto box = resolve_margin_box(found->value, context, inherited, inherited_line_height, inherited_newlines);
        if (!box.has_value())
            return {};
        return measure_margin_box(document, box.release_value(), found->value, context, available);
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
    auto place_band = [&](Array<Utf16String, 3> const& names, Gfx::FloatRect rect, bool horizontal, bool outer_edge_at_start) {
        Array boxes { box_for(names[0], rect.size()), box_for(names[1], rect.size()), box_for(names[2], rect.size()) };
        auto dimension = [&](size_t i) -> MarginDimension {
            if (!boxes[i].has_value())
                return { 0.f, 0.f, 0.f };
            return horizontal ? boxes[i]->horizontal : boxes[i]->vertical;
        };
        Array dimensions { dimension(0), dimension(1), dimension(2) };
        auto length = horizontal ? rect.width() : rect.height();
        auto allocate = [&]() {
            auto const& a = dimensions[0];
            auto const& b = dimensions[1];
            auto const& c = dimensions[2];
            Array extents { a.outer_max(), b.outer_max(), c.outer_max() };
            if (boxes[1].has_value()) {
                if (!b.length.has_value() && !a.length.has_value() && !c.length.has_value()
                    && a.outer_max() == 0 && b.outer_max() == 0 && c.outer_max() == 0) {
                    extents[1] = length / 3;
                } else if (!b.length.has_value()) {
                // Compare the space required on both sides after distributing
                // free space. A larger intrinsic maximum alone does not decide
                // which side will need more room when the band is constrained.
                auto center_width_with = [&](MarginDimension const& side) {
                    MarginDimension doubled { {}, 0.f, 0.f, 0.f, 2 * side.outer_min(), 2 * side.outer_max() };
                    if (side.length.has_value())
                        doubled.length = doubled.max_content;
                    return distribute_margin_extent(b, doubled, length).width();
                };
                extents[1] = min(center_width_with(a), center_width_with(c));
                }
                auto side_extent = max(0.f, (length - extents[1]) / 2);
                if (!a.length.has_value())
                    extents[0] = side_extent;
                if (!c.length.has_value())
                    extents[2] = side_extent;
            } else {
                auto distributed = distribute_margin_extent(a, c, length);
                extents[0] = distributed.width();
                extents[2] = distributed.height();
            }
            return extents;
        };
        auto extents = allocate();
        for (bool minimum : { false, true }) {
            bool changed = false;
            for (size_t i = 0; i < dimensions.size(); ++i) {
                auto& along = dimensions[i];
                auto limit = minimum ? along.minimum : along.maximum;
                auto used = extents[i] - along.space_outside_content();
                if (limit.has_value() && (minimum ? used < *limit : used > *limit)) {
                    along.length = *limit;
                    changed = true;
                }
            }
            if (changed)
                extents = allocate();
        }
        for (size_t i = 0; i < boxes.size(); ++i) {
            if (!boxes[i].has_value())
                continue;
            auto along = dimension(i);
            auto inner_start = along.margin_start.value_or(0);
            auto outer_start = (length - extents[i]) * i / 2;
            auto extent = max(0.f, extents[i] - inner_start - along.margin_end.value_or(0));
            auto& cross = horizontal ? boxes[i]->vertical : boxes[i]->horizontal;
            auto fixed = resolve_fixed_extent(cross, horizontal ? rect.height() : rect.width(), outer_edge_at_start);
            auto section = horizontal
                ? Gfx::FloatRect { rect.x() + outer_start + inner_start, rect.y() + fixed.width(), extent, fixed.height() }
                : Gfx::FloatRect { rect.x() + fixed.width(), rect.y() + outer_start + inner_start, fixed.height(), extent };
            auto alignment = static_cast<Align>(i);
            place_box(move(boxes[i]->box), names[i], section, horizontal ? alignment : Align::Center, horizontal ? Align::Center : alignment);
        }
    };
    auto place_corner = [&](Utf16String const& name, Gfx::FloatRect rect, bool left_edge, bool top_edge) {
        if (auto box = box_for(name, rect.size()); box.has_value()) {
            auto x = resolve_fixed_extent(box->horizontal, rect.width(), left_edge);
            auto y = resolve_fixed_extent(box->vertical, rect.height(), top_edge);
            place_box(move(box->box), name, { rect.x() + x.width(), rect.y() + y.width(), x.height(), y.height() }, left_edge ? Align::End : Align::Start, Align::Center);
        }
    };

    auto left = clamp(border_area.left(), 0.f, style.paper.width());
    auto right = clamp(border_area.right(), left, style.paper.width());
    auto top = clamp(border_area.top(), 0.f, style.paper.height());
    auto bottom = clamp(border_area.bottom(), top, style.paper.height());
    place_band({ "top-left"_utf16, "top-center"_utf16, "top-right"_utf16 },
        { left, 0, right - left, top }, true, true);
    place_band({ "bottom-left"_utf16, "bottom-center"_utf16, "bottom-right"_utf16 },
        { left, bottom, right - left, style.paper.height() - bottom }, true, false);
    place_band({ "left-top"_utf16, "left-middle"_utf16, "left-bottom"_utf16 },
        { 0, top, left, bottom - top }, false, true);
    place_band({ "right-top"_utf16, "right-middle"_utf16, "right-bottom"_utf16 },
        { right, top, style.paper.width() - right, bottom - top }, false, false);
    place_corner("top-left-corner"_utf16, { 0, 0, left, top }, true, true);
    place_corner("top-right-corner"_utf16, { right, 0, style.paper.width() - right, top }, false, true);
    place_corner("bottom-left-corner"_utf16, { 0, bottom, left, style.paper.height() - bottom }, true, false);
    place_corner("bottom-right-corner"_utf16, { right, bottom, style.paper.width() - right, style.paper.height() - bottom }, false, false);
}

static void append_margin_content(MarginContent& result, StyleValue const& value)
{
    auto& text = result.text;
    auto remaining = maximum_print_margin_text - text.length_in_code_units();
    if (remaining == 0)
        return;
    if (value.is_content()) {
        auto const& inner = value.rust_style_value_data()->content._0->content;
        auto content = StyleValue::adopt_rust_style_value_data(StyleValueFFI::rust_style_value_retain(static_cast<StyleValueFFI::StyleValueData const*>(inner.pointer)));
        append_margin_content(result, *content);
    } else if (value.is_value_list()) {
        for (auto const& item : value.as_value_list().values())
            append_margin_content(result, *item);
    } else if (value.is_string()) {
        auto string = css_string_from_rust(&value.rust_style_value_data()->string.string);
        auto length = min(remaining, string.length_in_code_units());
        auto view = string.view();
        if (length < view.length_in_code_units() && AK::UnicodeUtils::is_utf16_high_surrogate(view.code_unit_at(length - 1))
            && AK::UnicodeUtils::is_utf16_low_surrogate(view.code_unit_at(length)))
            --length;
        text.append(view.substring_view(0, length));
    } else if (first_is_one_of(value.to_keyword(), Keyword::OpenQuote, Keyword::CloseQuote, Keyword::NoOpenQuote, Keyword::NoCloseQuote)) {
        auto keyword = value.to_keyword();
        bool opening = first_is_one_of(keyword, Keyword::OpenQuote, Keyword::NoOpenQuote);
        if (!opening && result.quote_depth == 0)
            return;
        auto depth = opening ? result.quote_depth++ : --result.quote_depth;
        if (first_is_one_of(keyword, Keyword::NoOpenQuote, Keyword::NoCloseQuote)
            || (result.quotes && result.quotes->to_keyword() == Keyword::None))
            return;
        if (result.quotes && result.quotes->is_value_list()) {
            auto const& quotes = result.quotes->as_value_list().values();
            if (quotes.is_empty())
                return;
            auto quote = string_from_style_value(quotes[min(depth, quotes.size() / 2 - 1) * 2 + !opening]);
            if (quote.length_in_code_units() <= remaining)
                text.append(quote.view());
        } else {
            text.append_code_point(depth == 0 ? (opening ? 0x201c : 0x201d) : (opening ? 0x2018 : 0x2019));
        }
    } else if (value.is_counter()) {
        auto name = css_string_from_rust(&value.rust_style_value_data()->counter._0->counter_name);
        if (remaining < 3)
            return;
        if (name == "page"_utf16_fly_string)
            text.appendff("{}", result.page_number);
        else if (name == "pages"_utf16_fly_string)
            text.appendff("{}", result.page_count);
    }
}

void PrintPageStyle::append_margin_boxes(Vector<PrintMarginBox>& boxes, u32 page_index, u32 page_count) const
{
    if (page_border.has_value()) {
        auto border = *page_border;
        border.page_index = page_index;
        boxes.append(move(border));
    }
    for (auto const& box : margin_boxes) {
        auto layout = box.layout;
        layout.page_index = page_index;
        layout.text = margin_text(box, page_index + 1, page_count);
        boxes.append(move(layout));
    }
}

PrintPageStyle resolve_print_page_style(DOM::Document const& document, PrintSettings const& settings, u8 page_class, Optional<Gfx::FloatSize> paper, Utf16View page_name)
{
    Vector<Parser::ValueParserFFI::NativeStyleSheet const*> sheets;
    document.style_scope().for_each_css_and_adopted_style_sheet([&](StyleSheetState& sheet) {
        if (!sheet.disabled())
            sheets.append(sheet.native_sheet().handle());
    });
    MarginRules margin_rules;
    RustDescriptorBlock descriptors { Parser::ValueParserFFI::rust_style_sheets_print_page_descriptors(sheets.data(), sheets.size(), page_class, Parser::ffi_utf16_view(page_name), &margin_rules,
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
    context.viewport_rect = { {}, CSSPixelSize { settings.paper.width(), settings.paper.height() } };
    PrintMarginBox inherited;
    if (auto family = descriptors.descriptor(DescriptorID::FontFamily))
        inherited.font_family = margin_font_family(*family);
    // Match the initial fixed font size used by the document style engine.
    if (inherited.font_family == "monospace"_utf16)
        context.font_metrics.font_size = 13;
    inherited.font_size = context.font_metrics.font_size;
    if (auto font_size = descriptors.descriptor(DescriptorID::FontSize))
        inherited.font_size = margin_font_size(*font_size, context);
    context.font_metrics.font_size = inherited.font_size;
    if (auto color = descriptors.descriptor(DescriptorID::Color))
        inherited.color = color->to_color({}).value_or(Color::Black);
    if (auto style = descriptors.descriptor(DescriptorID::FontStyle))
        inherited.italic = first_is_one_of(style->to_keyword(), Keyword::Italic, Keyword::Oblique);
    if (auto weight = descriptors.descriptor(DescriptorID::FontWeight))
        apply_margin_font_weight(inherited, *weight);

    constexpr Array margins { DescriptorID::MarginTop, DescriptorID::MarginRight, DescriptorID::MarginBottom, DescriptorID::MarginLeft };
    constexpr Array paddings { DescriptorID::PaddingTop, DescriptorID::PaddingRight, DescriptorID::PaddingBottom, DescriptorID::PaddingLeft };
    constexpr Array border_styles { DescriptorID::BorderTopStyle, DescriptorID::BorderRightStyle, DescriptorID::BorderBottomStyle, DescriptorID::BorderLeftStyle };
    constexpr Array border_widths { DescriptorID::BorderTopWidth, DescriptorID::BorderRightWidth, DescriptorID::BorderBottomWidth, DescriptorID::BorderLeftWidth };
    constexpr Array border_colors { DescriptorID::BorderTopColor, DescriptorID::BorderRightColor, DescriptorID::BorderBottomColor, DescriptorID::BorderLeftColor };
    PrintMarginBox page_border;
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
        if (auto border_style = descriptors.descriptor(border_styles[side]); border_style && border_style->to_keyword() == Keyword::Solid) {
            auto width = descriptors.descriptor(border_widths[side]);
            auto keyword = width ? width->to_keyword() : Keyword::Medium;
            auto default_width = keyword == Keyword::Thin ? 1 : keyword == Keyword::Thick ? 5
                                                                                          : 3;
            page_border.border_widths[side] = clamp(width ? resolve_length(*width, context).value_or(default_width) : default_width, 0.0, 8192.0);
            page_border.text_insets[side] = page_border.border_widths[side];
            auto color = descriptors.descriptor(border_colors[side]);
            page_border.border_colors[side] = color ? color->to_color({}).value_or(inherited.color) : inherited.color;
        }
        content_insets[side] = clamp(margin_insets[side] + padding_size + page_border.border_widths[side], -static_cast<double>(axis), static_cast<double>(axis));
    }
    // An explicitly sized page area participates in the page-box constraint
    // equation with its padding and margins. Auto margins center it if it fits.
    constexpr Array dimensions { DescriptorID::Height, DescriptorID::Width };
    Gfx::FloatSize content_size {
        max(1.f, paper_size.width() - content_insets[1] - content_insets[3]),
        max(1.f, paper_size.height() - content_insets[0] - content_insets[2]),
    };
    for (size_t axis = 0; axis < 2; ++axis) {
        auto size = descriptors.descriptor(dimensions[axis]);
        auto available = axis == 0 ? paper_size.height() : paper_size.width();
        if (!size || size->to_keyword() == Keyword::Auto)
            continue;
        auto specified = resolve_length(*size, context, Length::make_px(available));
        if (!specified.has_value())
            continue;
        auto used_size = clamp(*specified, 1.0, 3.0 * available);
        if (axis == 0)
            content_size.set_height(used_size);
        else
            content_size.set_width(used_size);
        auto next_side = axis + 2;
        auto start = descriptors.descriptor(margins[axis]);
        auto end = descriptors.descriptor(margins[next_side]);
        bool auto_start = start && start->to_keyword() == Keyword::Auto;
        bool auto_end = end && end->to_keyword() == Keyword::Auto;
        auto free = available - used_size - content_insets[axis] - content_insets[next_side];
        auto sheet_size = descriptors.descriptor(DescriptorID::Size);
        if (!paper.has_value() && !auto_start && !auto_end && (!sheet_size || sheet_size->to_keyword() == Keyword::Auto)) {
            auto adjusted = paper_size;
            if (axis == 0)
                adjusted.set_height(available - free);
            else
                adjusted.set_width(available - free);
            if (is_valid_print_paper(adjusted)) {
                paper_size = adjusted;
                continue;
            }
        }
        if (auto_start) {
            auto share = free / (auto_end ? 2 : 1);
            content_insets[axis] += share;
            margin_insets[axis] += share;
        }
        if (auto_end || !auto_start) {
            auto share = free / (auto_start ? 2 : 1);
            content_insets[next_side] += share;
            margin_insets[next_side] += share;
        }
    }
    auto inset_area = [&](Array<float, 4> const& insets) {
        return Gfx::FloatRect { insets[3], insets[0], max(1.f, paper_size.width() - insets[3] - insets[1]), max(1.f, paper_size.height() - insets[0] - insets[2]) };
    };
    PrintPageStyle style { paper_size, { content_insets[3], content_insets[0], content_size.width(), content_size.height() }, {} };
    page_border.rect = inset_area(margin_insets);
    if (any_of(page_border.border_widths, [](float width) { return width > 0; }) && is_valid_print_margin_rect(page_border.rect, style.paper))
        style.page_border = move(page_border);
    auto line_height = descriptors.descriptor(DescriptorID::LineHeight);
    auto whitespace = descriptors.descriptor(DescriptorID::WhiteSpaceCollapse);
    bool preserves_newlines = whitespace && first_is_one_of(whitespace->to_keyword(), Keyword::Preserve, Keyword::PreserveBreaks, Keyword::BreakSpaces);
    resolve_margin_boxes(document, style, margin_rules, context, inset_area(margin_insets), inherited, line_height.ptr(), preserves_newlines);
    return style;
}

}
