/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/HashTable.h>
#include <AK/InsertionSort.h>
#include <AK/NumericLimits.h>
#include <AK/UnicodeUtils.h>
#include <AK/Utf16StringBuilder.h>
#include <LibGfx/FontCascadeList.h>
#include <LibUnicode/TextMapping.h>
#include <LibWeb/CSS/CalculationResolutionContext.h>
#include <LibWeb/CSS/Fetch.h>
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
#include <LibWeb/CSS/StyleValues/URLStyleValue.h>
#include <LibWeb/DOMURL/DOMURL.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/HTML/DecodedImageData.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWeb/HTML/SharedResourceRequest.h>
#include <LibWeb/Layout/NodeArena.h>
#include <LibWeb/Layout/RenderDocument.h>
#include <LibWeb/Namespace.h>
#include <LibWeb/Page/Page.h>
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
struct MarginDeclaration {
    PropertyID property;
    NonnullRefPtr<StyleValue const> value;
};
using MarginRules = HashMap<Utf16String, Vector<MarginDeclaration>>;

struct CounterDirective {
    Utf16FlyString name;
    i32 value;
};

enum CounterOperation : size_t {
    Reset,
    Increment,
    Set,
    CounterOperationCount,
};

using CounterDirectives = Array<Vector<CounterDirective>, CounterOperationCount>;
using CounterValues = HashMap<Utf16FlyString, i32>;
using DocumentCounters = HashMap<Utf16FlyString, Vector<i32>>;

struct PrintPageMarginStyleData {
    MarginRules rules;
    Length::ResolutionContext context;
    Gfx::FloatRect border_area;
    Optional<PrintMarginBox> page_border;
    PrintMarginBox inherited;
    LogicalAliasMappingContext axes;
    RefPtr<StyleValue const> line_height;
    CounterDirectives counter_directives;
    bool preserves_newlines { false };
};

struct PrintPageMarginStyle : RefCounted<PrintPageMarginStyle> {
    explicit PrintPageMarginStyle(PrintPageMarginStyleData data)
        : data(move(data))
    {
    }

    PrintPageMarginStyleData data;
};

PrintPageStyle::PrintPageStyle() = default;
PrintPageStyle::PrintPageStyle(PrintPageStyle const&) = default;
PrintPageStyle::PrintPageStyle(PrintPageStyle&&) = default;
PrintPageStyle& PrintPageStyle::operator=(PrintPageStyle const&) = default;
PrintPageStyle& PrintPageStyle::operator=(PrintPageStyle&&) = default;
PrintPageStyle::~PrintPageStyle() = default;

static Vector<CounterDirective> counter_directives(StyleValue const* style, Length::ResolutionContext const& context)
{
    Vector<CounterDirective> result;
    if (!style || !style->is_counter_definitions())
        return result;
    auto const& definitions = style->rust_style_value_data()->counter_definitions._0->counter_definitions;
    for (auto const& definition : ReadonlySpan<StyleValueFFI::RetainedCounterDefinition> { definitions.pointer, definitions.length }) {
        auto name = css_string_from_rust(&definition.name).to_utf16_string();
        if (name == "pages"_utf16)
            continue;
        if (!definition.value.pointer)
            continue;
        auto value = StyleValue::adopt_rust_style_value_data(StyleValueFFI::rust_style_value_retain(static_cast<StyleValueFFI::StyleValueData const*>(definition.value.pointer)));
        if (value->is_integer()) {
            result.append({ Utf16FlyString { name }, value->rust_style_value_data()->integer.value });
        } else if (value->is_calculated()) {
            if (auto number = value->as_calculated().resolve_number({ .length_resolution_context = context }); number.has_value() && isfinite(*number))
                result.append({ Utf16FlyString { name }, static_cast<i32>(clamp(round(*number), static_cast<double>(NumericLimits<i32>::min()), static_cast<double>(NumericLimits<i32>::max()))) });
        }
    }
    return result;
}

static i32 add_counter(i32 value, i32 increment)
{
    return static_cast<i32>(clamp(static_cast<i64>(value) + increment,
        static_cast<i64>(NumericLimits<i32>::min()), static_cast<i64>(NumericLimits<i32>::max())));
}

static i32 document_counter_value(DocumentCounters const& counters, Utf16FlyString const& name)
{
    auto counter = counters.find(name);
    return counter == counters.end() ? 0 : counter->value.last();
}

static CounterValues make_page_counters(PrintPageCounters& state, CounterDirectives const& directives, DocumentCounters const& document_counters)
{
    CounterValues local;
    auto& running = state.running_values;
    // A reset starts a counter on this page. Its value shadows the
    // accumulated counter while leaving it available on later pages.
    for (auto const& [name, value] : directives[Reset])
        local.set(name, value);
    auto value_for = [&](Utf16FlyString const& name) -> i32& {
        if (auto current = local.find(name); current != local.end())
            return current->value;
        return running.ensure(name, [&] {
            return name == "page"_utf16_fly_string ? 0 : document_counter_value(document_counters, name);
        });
    };
    if (!any_of(directives[Increment], [](auto const& directive) { return directive.name == "page"_utf16_fly_string; })) {
        auto& page = value_for("page"_utf16_fly_string);
        page = add_counter(page, 1);
    }
    for (auto const& [name, value] : directives[Increment]) {
        auto& current = value_for(name);
        current = add_counter(current, value);
    }
    for (auto const& [name, value] : directives[Set])
        value_for(name) = value;

    CounterValues result = running;
    for (auto const& [name, value] : local)
        result.set(name, value);
    return result;
}

static CounterValues make_margin_counters(CounterValues const& page, CounterDirectives const& directives, DocumentCounters const& document_counters)
{
    CounterValues result;
    for (auto const& [name, value] : directives[Reset])
        result.set(name, value);
    for (auto const& [name, value] : directives[Increment]) {
        auto& current = result.ensure(name, [&] { return page.get(name).value_or(document_counter_value(document_counters, name)); });
        current = add_counter(current, value);
    }
    for (auto const& [name, value] : directives[Set])
        result.set(name, value);
    return result;
}

static PrintWritingMode print_writing_mode(WritingMode mode)
{
    if (mode == WritingMode::VerticalRl)
        return PrintWritingMode::VerticalRightToLeft;
    if (mode == WritingMode::VerticalLr)
        return PrintWritingMode::VerticalLeftToRight;
    return PrintWritingMode::Horizontal;
}

static PrintTextOrientation print_text_orientation(Keyword keyword)
{
    if (keyword == Keyword::Upright)
        return PrintTextOrientation::Upright;
    if (keyword == Keyword::Sideways)
        return PrintTextOrientation::Sideways;
    return PrintTextOrientation::Mixed;
}

static WritingMode margin_writing_mode(Keyword keyword, WritingMode fallback)
{
    switch (keyword) {
    case Keyword::HorizontalTb:
        return WritingMode::HorizontalTb;
    case Keyword::VerticalRl:
        return WritingMode::VerticalRl;
    case Keyword::VerticalLr:
        return WritingMode::VerticalLr;
    default:
        return fallback;
    }
}

static Direction margin_direction(Keyword keyword, Direction fallback)
{
    if (keyword == Keyword::Ltr)
        return Direction::Ltr;
    if (keyword == Keyword::Rtl)
        return Direction::Rtl;
    return fallback;
}

static LogicalAliasMappingContext margin_axes(MarginRules::ValueType const& declarations, LogicalAliasMappingContext inherited)
{
    for (auto const& [property, value] : declarations) {
        if (property == PropertyID::WritingMode)
            inherited.writing_mode = margin_writing_mode(value->to_keyword(), inherited.writing_mode);
        else if (property == PropertyID::Direction)
            inherited.direction = margin_direction(value->to_keyword(), inherited.direction);
    }
    return inherited;
}

static float snap_margin_border_width(float width, float scale)
{
    return width > 0 ? min(8192.f, max(1.f, round(width * scale)) / scale) : 0;
}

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

Optional<PrintPageImage> PrintPageImages::image_for(StyleValue const& value, DOM::Document& document)
{
    if (!value.is_image())
        return {};
    auto const* payload = value.rust_style_value_data();
    auto load = [&]() -> Optional<PrintPageImage> {
        auto const& data = *payload->image._0;
        auto url = url_from_rust_data(data.url, data.url_type, data.url_modifiers);
        RuleOrDeclaration rule {
            .environment_settings_object = document.relevant_settings_object(),
            .value = RuleOrDeclaration::Rule {},
            .style_resource_base_url = data.resource_context.has_base_url ? DOMURL::parse(url_text_from_rust_data(data.resource_context.base_url)) : OptionalNone {},
            .parent_style_sheet_origin_clean = data.resource_context.has_parent_style_sheet_origin_clean ? Optional<bool> { data.resource_context.parent_style_sheet_origin_clean } : OptionalNone {},
        };
        auto request = fetch_an_external_image_for_a_stylesheet(url, rule, document);
        if (!request)
            return {};
        if (request->is_fetching()) {
            pending.append(GC::Root { *request });
            return {};
        }
        auto image = request->image_data();
        if (!image)
            return {};
        auto natural = image->natural_size();
        auto width = natural.width.value_or(300).to_float();
        auto height = natural.height.value_or(150).to_float();
        if (natural.aspect_ratio.has_value()) {
            auto ratio = natural.aspect_ratio->numerator().to_double() / natural.aspect_ratio->denominator().to_double();
            if (natural.width.has_value() && !natural.height.has_value())
                height = width / ratio;
            if (!natural.width.has_value() && natural.height.has_value())
                width = height * ratio;
        }
        if (!(width > 0 && width <= 8192 && height > 0 && height <= 8192))
            return {};
        auto resolution = min(print_pixels_per_css_pixel, 8192.f / max(width, height));
        auto frame = image->default_frame({ max(1, static_cast<int>(round(width * resolution))), max(1, static_cast<int>(round(height * resolution))) });
        if (!frame.has_value() || frame->size_in_bytes() > maximum_print_snapshot_size)
            return {};
        return PrintPageImage { frame.release_value(), { width, height } };
    };
    return loaded.ensure(payload, load);
}

static Optional<PrintMarginBackgroundImage> resolve_margin_background_image(DOM::Document& document, PrintPageImages& images, PrintMarginBox const& box, MarginProperties const& properties, Length::ResolutionContext context)
{
    if (!images.print_backgrounds)
        return {};
    auto first_layer = [&](PropertyID property) -> RefPtr<StyleValue const> {
        auto value = properties.get(property);
        if (!value.has_value())
            return {};
        if ((*value)->is_value_list()) {
            auto layers = (*value)->as_value_list().values();
            return layers.is_empty() ? nullptr : RefPtr<StyleValue const> { layers.first() };
        }
        return *value;
    };
    auto image_value = first_layer(PropertyID::BackgroundImage);
    if (!image_value)
        return {};
    auto image = images.image_for(*image_value, document);
    if (!image.has_value())
        return {};

    auto box_rect = [&](PropertyID property, Keyword fallback) {
        auto value = first_layer(property);
        auto keyword = value ? value->to_keyword() : fallback;
        auto bounds = print_margin_paint_rect(box);
        if (keyword == Keyword::ContentBox)
            return print_margin_text_rect(box);
        if (keyword == Keyword::PaddingBox) {
            auto const& inset = box.border_widths;
            return Gfx::FloatRect { bounds.x() + inset[3], bounds.y() + inset[0], bounds.width() - inset[3] - inset[1], bounds.height() - inset[0] - inset[2] };
        }
        return bounds;
    };
    auto positioning_area = box_rect(PropertyID::BackgroundOrigin, Keyword::PaddingBox);
    auto clip = box_rect(PropertyID::BackgroundClip, Keyword::BorderBox);
    if (positioning_area.is_empty() || clip.is_empty())
        return {};
    context.font_metrics.font_size = box.font_size;
    auto size = image->size;
    if (auto value = first_layer(PropertyID::BackgroundSize)) {
        if (auto keyword = value->to_keyword(); keyword == Keyword::Cover || keyword == Keyword::Contain) {
            auto x = positioning_area.width() / size.width();
            auto y = positioning_area.height() / size.height();
            size.scale_by(keyword == Keyword::Cover ? max(x, y) : min(x, y));
        } else if (value->is_background_size()) {
            auto const& dimensions = *value->rust_style_value_data()->background_size._0;
            auto length = [&](auto const& data, float basis) -> Optional<double> {
                auto item = StyleValue::adopt_rust_style_value_data(StyleValueFFI::rust_style_value_retain(static_cast<StyleValueFFI::StyleValueData const*>(data.pointer)));
                if (item->to_keyword() == Keyword::Auto)
                    return {};
                return resolve_length(*item, context, Length::make_px(basis));
            };
            auto width = length(dimensions.size_x, positioning_area.width());
            auto height = length(dimensions.size_y, positioning_area.height());
            auto ratio = size.width() / size.height();
            size = {
                static_cast<float>(width.value_or(height.has_value() ? *height * ratio : size.width())),
                static_cast<float>(height.value_or(width.has_value() ? *width / ratio : size.height())),
            };
        }
    }
    if (size.is_empty() || size.width() > 8192 || size.height() > 8192)
        return {};
    auto position = [&](PropertyID property, float available) -> float {
        auto value = first_layer(property);
        if (!value)
            return 0;
        auto basis = Length::make_px(available);
        if (value->is_edge()) {
            auto const& edge = value->rust_style_value_data()->edge;
            float offset = 0;
            if (edge.offset.pointer) {
                auto length = StyleValue::adopt_rust_style_value_data(StyleValueFFI::rust_style_value_retain(static_cast<StyleValueFFI::StyleValueData const*>(edge.offset.pointer)));
                offset = resolve_length(*length, context, basis).value_or(0);
            }
            if (edge.has_edge) {
                switch (static_cast<PositionEdge>(edge.edge)) {
                case PositionEdge::Right:
                case PositionEdge::Bottom:
                    return available - offset;
                case PositionEdge::Center:
                    return available / 2;
                default:
                    break;
                }
            }
            return offset;
        }
        if (value->to_keyword() == Keyword::Center)
            return available / 2;
        if (first_is_one_of(value->to_keyword(), Keyword::Right, Keyword::Bottom))
            return available;
        return resolve_length(*value, context, basis).value_or(0);
    };
    bool repeat_x = true;
    bool repeat_y = true;
    if (auto repeat = first_layer(PropertyID::BackgroundRepeat); repeat && repeat->is_repeat_style()) {
        auto const& style = repeat->rust_style_value_data()->repeat_style;
        repeat_x = style.repeat_x != to_underlying(Repetition::NoRepeat);
        repeat_y = style.repeat_y != to_underlying(Repetition::NoRepeat);
    }
    auto x = positioning_area.x() + position(PropertyID::BackgroundPositionX, positioning_area.width() - size.width());
    auto y = positioning_area.y() + position(PropertyID::BackgroundPositionY, positioning_area.height() - size.height());
    return PrintMarginBackgroundImage { move(image->frame), clip, { x, y, size.width(), size.height() }, repeat_x, repeat_y };
}

struct MarginContent {
    Utf16StringBuilder text;
    StyleValue const* quotes;
    ReadonlySpan<u16> quote_language;
    DOM::Document& document;
    Layout::BegunRead const& read;
    PrintPageImages& images;
    Vector<PrintMarginInlineImage, 1>& inline_images;
    CounterValues const& page_counters;
    CounterValues const& margin_counters;
    DocumentCounters const& document_counters;
    u32 page_count;
    size_t quote_depth { 0 };
};

static void append_margin_content(MarginContent&, StyleValue const&);

static Utf16String margin_text(StyleValue const& content, StyleValue const* quotes, bool preserves_newlines, DOM::Document& document, Layout::BegunRead const& read, PrintPageImages& images, PrintMarginBox& box, CounterValues const& page_counters, CounterValues const& margin_counters, DocumentCounters const& document_counters, u32 page_count)
{
    Vector<u16, 16> language;
    if (auto* root = document.document_element()) {
        auto tag = root->get_attribute_ns(Namespace::XML, "lang"_utf16_fly_string).value_or(root->get_attribute_value("lang"_utf16_fly_string));
        for (size_t i = 0; i < tag.length_in_code_units(); ++i)
            language.append(tag.code_unit_at(i));
    }
    MarginContent result { {}, quotes, language.span(), document, read, images, box.inline_images, page_counters, margin_counters, document_counters, page_count };
    append_margin_content(result, content);
    auto string = result.text.to_string();
    if (preserves_newlines)
        return string;
    Utf16StringBuilder collapsed;
    bool pending_space = false;
    size_t image_index = 0;
    size_t offset = 0;
    for (auto character : string.utf16_view()) {
        auto start = offset;
        offset += character > 0xffff ? 2 : 1;
        if (first_is_one_of(character, U' ', U'\t', U'\r', U'\n', U'\f')) {
            pending_space = !collapsed.is_empty();
            continue;
        }
        if (pending_space)
            collapsed.append_code_point(' ');
        pending_space = false;
        if (image_index < box.inline_images.size() && box.inline_images[image_index].text_offset == start)
            box.inline_images[image_index++].text_offset = collapsed.length_in_code_units();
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
    auto text = box.text.utf16_view();
    Gfx::Font const* first_visible = nullptr;
    HashTable<Gfx::Font const*> checked;
    auto needs_glyph = [&](u32 code_point) { return code_point > 0x20 && (code_point != 0xfffc || box.inline_images.is_empty()); };
    for (auto code_point : text) {
        if (!needs_glyph(code_point) || (first_visible && first_visible->horizontal_advance_of_code_point(code_point).has_value()))
            continue;
        auto const& candidate = cascade->font_for_code_point(code_point);
        if (candidate.is_invisible() || checked.set(&candidate) != AK::HashSetResult::InsertedNewEntry)
            continue;
        if (!first_visible)
            first_visible = &candidate;
        if (all_of(text, [&](u32 character) {
                return !needs_glyph(character) || candidate.horizontal_advance_of_code_point(character).has_value();
            }))
            return &candidate;
    }
    return first_visible ? first_visible : &cascade->first_available_font();
}

static float margin_line_height(StyleValue const& value, Length::ResolutionContext context, float font_size)
{
    context.font_metrics.font_size = font_size;
    auto length = value.is_number()
        ? value.rust_style_value_data()->number.value * font_size
        : resolve_length(value, context, Length::make_px(font_size)).value_or(0);
    return clamp(length, 0.0, 8192.0);
}

static PrintMarginBox resolve_margin_box(MarginProperties const& properties, Length::ResolutionContext const& context, PrintMarginBox const& inherited, StyleValue const* inherited_line_height)
{
    auto box = inherited;
    if (auto orientation = properties.get(PropertyID::TextOrientation); orientation.has_value())
        box.text_orientation = print_text_orientation((*orientation)->to_keyword());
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
    return box;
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
    PrintMarginBox box;
    MarginDimension horizontal;
    MarginDimension vertical;
};

static MarginBoxGeometry measure_margin_box(DOM::Document const& document, PrintMarginBox box, MarginProperties const& properties, Length::ResolutionContext context, Gfx::FloatSize available)
{
    context.font_metrics.font_size = box.font_size;
    context.subject_inline_axis_is_horizontal = !box.is_vertical();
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
            box.border_widths[side] = snap_margin_border_width(value_for(border_widths[side], available.width()).value_or(default_width), box.border_snap_scale);
            auto color = properties.get(border_colors[side]);
            box.border_colors[side] = color.has_value() ? (*color)->to_color({}).value_or(box.color) : box.color;
        }
        auto padding = max(0.f, value_for(paddings[side], available.width()).value_or(0));
        box.text_insets[side] = min(8192.f, padding + box.border_widths[side]);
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
        box.text_insets[1] + box.text_insets[3],
    };
    MarginDimension vertical {
        value_for(PropertyID::Height, available.height()),
        margin_for(PropertyID::MarginTop, available.height()),
        margin_for(PropertyID::MarginBottom, available.height()),
        box.text_insets[0] + box.text_insets[2],
    };

    auto const& text_style = box;
    if (auto font = resolve_print_margin_font(document, text_style)) {
        auto& inline_dimension = box.is_vertical() ? vertical : horizontal;
        auto& block_dimension = box.is_vertical() ? horizontal : vertical;
        auto const& metrics = font->pixel_metrics();
        auto line_height = box.line_height > 0
            ? box.line_height
            : nearbyintf(metrics.ascent) + nearbyintf(metrics.descent) + nearbyintf(metrics.line_gap);
        auto baseline = metrics.ascent + (line_height - metrics.ascent - metrics.descent) / 2;
        float block_extent = 0;
        for (auto line : print_margin_text_for_layout(text_style).split_view('\n', SplitBehavior::KeepEmpty)) {
            block_extent += print_margin_line_metrics(text_style, line, line_height, baseline).height;
            inline_dimension.max_content = max(inline_dimension.max_content, print_margin_text_advance(text_style, *font, line));
            if (!box.is_vertical()) {
                for (auto word : line.split_view(' ', SplitBehavior::Nothing))
                    inline_dimension.min_content = max(inline_dimension.min_content, print_margin_text_advance(text_style, *font, word));
            }
        }
        if (box.is_vertical()) {
            auto advance = [&](Utf16View text) { return print_margin_text_advance(text_style, *font, text); };
            for (auto segment : print_margin_text_lines(text_style, 0, [&](Utf16View text) { return advance(text); }))
                inline_dimension.min_content = max(inline_dimension.min_content, advance(segment));
        }
        block_dimension.max_content = block_dimension.min_content = block_extent;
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

static void append_resolved_margin_boxes(DOM::Document& document, Layout::BegunRead const& read, PrintPageStyle const& style, Vector<PrintMarginBox>& output, PrintPageImages& images, CounterValues const& page_counters, DocumentCounters const& document_counters, u32 page_index, u32 page_count)
{
    auto const& [rules, context, border_area, page_border, inherited, inherited_axes, line_height, page_directives, inherited_newlines] = style.margins->data;
    auto first_box = output.size();
    if (page_border.has_value()) {
        auto border = *page_border;
        border.page_index = page_index;
        border.is_page_border = true;
        output.append(move(border));
    }
    using Align = PrintMarginAlignment;
    HashMap<Utf16String, MarginProperties> mapped_rules;
    for (auto const& [name, declarations] : rules) {
        auto axes = margin_axes(declarations, inherited_axes);
        auto& mapped = mapped_rules.ensure(name);
        for (auto const& [property, value] : declarations) {
            auto physical = property_is_logical_alias(property) ? map_logical_alias_to_physical_property(property, axes) : property;
            mapped.set(physical, value);
        }
    }
    auto box_for = [&](Utf16String const& name, Gfx::FloatSize available) -> Optional<MarginBoxGeometry> {
        auto found = mapped_rules.find(name);
        if (found == mapped_rules.end())
            return {};
        auto const& properties = found->value;
        auto content = properties.get(PropertyID::Content);
        if (!content.has_value() || first_is_one_of((*content)->to_keyword(), Keyword::None, Keyword::Normal)
            || (*content)->is_css_wide_keyword())
            return {};
        auto box = resolve_margin_box(properties, context, inherited, line_height.ptr());
        box.writing_mode = print_writing_mode(margin_axes(rules.find(name)->value, inherited_axes).writing_mode);
        if (auto z_index = properties.get(PropertyID::ZIndex); z_index.has_value()) {
            if ((*z_index)->is_integer())
                box.z_index = (*z_index)->rust_style_value_data()->integer.value;
            else if ((*z_index)->is_calculated()) {
                if (auto number = (*z_index)->as_calculated().resolve_number({ .length_resolution_context = context }); number.has_value() && isfinite(*number))
                    box.z_index = static_cast<i32>(clamp(floor(*number + 0.5), static_cast<double>(NumericLimits<i32>::min()), static_cast<double>(NumericLimits<i32>::max())));
            }
        }
        CounterDirectives directives;
        constexpr Array counter_properties { PropertyID::CounterReset, PropertyID::CounterIncrement, PropertyID::CounterSet };
        for (size_t operation = 0; operation < counter_properties.size(); ++operation) {
            auto value = properties.get(counter_properties[operation]);
            if (value.has_value() && (*value)->to_keyword() == Keyword::Inherit)
                directives[operation] = page_directives[operation];
            else if (value.has_value())
                directives[operation] = counter_directives(*value, context);
        }
        auto local = make_margin_counters(page_counters, directives, document_counters);
        auto whitespace = properties.get(PropertyID::WhiteSpaceCollapse);
        bool preserves_newlines = whitespace.has_value() ? first_is_one_of((*whitespace)->to_keyword(), Keyword::Preserve, Keyword::PreserveBreaks, Keyword::BreakSpaces) : inherited_newlines;
        auto quotes = properties.get(PropertyID::Quotes);
        box.text = margin_text(**content, quotes.value_or(nullptr), preserves_newlines, document, read, images, box, page_counters, local, document_counters, page_count);
        return measure_margin_box(document, move(box), properties, context, available);
    };
    auto place_box = [&](PrintMarginBox box, Utf16String const& name, Gfx::FloatRect rect, Align horizontal, Align vertical) {
        if (rect.is_empty())
            return;
        box.rect = rect;
        auto const& properties = mapped_rules.find(name)->value;
        box.background_image = resolve_margin_background_image(document, images, box, properties, context);
        // Defaults describe physical page edges. The renderer takes alignment
        // in the box's inline and block directions.
        if (box.is_vertical()) {
            swap(horizontal, vertical);
            if (box.writing_mode == PrintWritingMode::VerticalRightToLeft)
                vertical = static_cast<Align>(to_underlying(Align::End) - to_underlying(vertical));
        }
        if (auto value = properties.get(PropertyID::TextAlign); value.has_value()) {
            auto keyword = (*value)->to_keyword();
            auto axes = margin_axes(rules.find(name)->value, inherited_axes);
            bool reversed = axes.direction == Direction::Rtl && box.text_orientation != PrintTextOrientation::Upright;
            if (keyword == Keyword::Left || keyword == (reversed ? Keyword::End : Keyword::Start))
                horizontal = Align::Start;
            else if (keyword == Keyword::Right || keyword == (reversed ? Keyword::Start : Keyword::End))
                horizontal = Align::End;
            else if (keyword == Keyword::Center)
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
        box.horizontal_alignment = horizontal;
        box.vertical_alignment = vertical;
        box.page_index = page_index;
        output.append(move(box));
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
                if (!b.length.has_value() && !boxes[0].has_value() && !boxes[2].has_value()) {
                    extents[1] = length;
                } else if (!b.length.has_value() && !a.length.has_value() && !c.length.has_value()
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
        for (size_t slot = 0; slot < boxes.size(); ++slot) {
            // The bottom and left bands run in the opposite direction to their physical axes.
            auto i = outer_edge_at_start == horizontal ? slot : boxes.size() - 1 - slot;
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
    // CSS Paged Media § 3.1 orders equal z-index margin boxes clockwise.
    place_corner("top-left-corner"_utf16, { 0, 0, left, top }, true, true);
    place_band({ "top-left"_utf16, "top-center"_utf16, "top-right"_utf16 },
        { left, 0, right - left, top }, true, true);
    place_corner("top-right-corner"_utf16, { right, 0, style.paper.width() - right, top }, false, true);
    place_band({ "right-top"_utf16, "right-middle"_utf16, "right-bottom"_utf16 },
        { right, top, style.paper.width() - right, bottom - top }, false, false);
    place_corner("bottom-right-corner"_utf16, { right, bottom, style.paper.width() - right, style.paper.height() - bottom }, false, false);
    place_band({ "bottom-left"_utf16, "bottom-center"_utf16, "bottom-right"_utf16 },
        { left, bottom, right - left, style.paper.height() - bottom }, true, false);
    place_corner("bottom-left-corner"_utf16, { 0, bottom, left, style.paper.height() - bottom }, true, false);
    place_band({ "left-top"_utf16, "left-middle"_utf16, "left-bottom"_utf16 },
        { 0, top, left, bottom - top }, false, true);

    auto page_boxes = output.span().slice(first_box);
    insertion_sort(page_boxes, [](auto const& a, auto const& b) { return a.z_index < b.z_index; });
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
    } else if (value.is_image()) {
        if (result.inline_images.size() >= maximum_print_margin_inline_images)
            return;
        if (auto image = result.images.image_for(value, result.document); image.has_value()) {
            result.inline_images.append({ move(image->frame), image->size, static_cast<u32>(text.length_in_code_units()) });
            text.append_code_point(0xfffc);
        }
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
            if (!result.quote_language.is_empty()) {
                u16 const* units = nullptr;
                auto length = unicode_quotation_mark(result.quote_language.data(), result.quote_language.size(), opening, depth != 0, &units);
                if (length) {
                    if (length <= remaining)
                        text.append(Utf16View { reinterpret_cast<char16_t const*>(units), length });
                    return;
                }
            }
            text.append_code_point(depth == 0 ? (opening ? 0x201c : 0x201d) : (opening ? 0x2018 : 0x2019));
        }
    } else if (value.is_counter()) {
        auto const& counter = *value.rust_style_value_data()->counter._0;
        auto name = Utf16FlyString { css_string_from_rust(&counter.counter_name).to_utf16_string() };
        i32 scalar = 0;
        ReadonlySpan<i32> values { &scalar, 1 };
        if (name == "pages"_utf16_fly_string) {
            scalar = result.page_count;
        } else if (auto local = result.margin_counters.get(name); local.has_value()) {
            scalar = *local;
        } else if (auto page = result.page_counters.get(name); page.has_value()) {
            scalar = *page;
        } else if (auto document = result.document_counters.find(name); document != result.document_counters.end()) {
            values = document->value.span();
        }
        Layout::RustFFI::render_state_format_print_counter(result.document.layout_node_arena_if_created()->host(), &result.read,
            result.document.style_scope().style_engine_tree_scope().value(), &counter, values.data(), values.size(),
            &result.text, [](void* context, Layout::RustFFI::FfiUtf16View units) {
                auto& text = *static_cast<Utf16StringBuilder*>(context);
                auto size = min(maximum_print_margin_text - text.length_in_code_units(), units.length);
                auto* data = reinterpret_cast<char16_t const*>(units.utf16);
                if (size > 0 && size < units.length && AK::UnicodeUtils::is_utf16_high_surrogate(data[size - 1]))
                    --size;
                if (size)
                    text.append(Utf16View { data, size });
            });
    }
}

void PrintPageStyle::append_margin_boxes(DOM::Document& document, Vector<PrintMarginBox>& output, PrintPageCounters& counters, PrintPageImages& images, u32 page_index, u32 page_count, u32 first_element) const
{
    auto const* arena = document.layout_node_arena_if_created();
    if (!arena)
        return;
    Layout::ForcedReadScope read { document };
    auto root = document.document_element();
    if (auto body = document.body())
        root = body;
    auto anchor = first_element ? first_element : root ? root->style_node_id().value() : 0;
    DocumentCounters document_counters;
    Layout::RustFFI::render_state_visit_print_counters(arena->host(), read, anchor, first_element != 0,
        &document_counters, [](void* context, Layout::RustFFI::FfiUtf16View name, i32 value) {
            auto& counters = *static_cast<DocumentCounters*>(context);
            auto string = Utf16String::from_utf16({ reinterpret_cast<char16_t const*>(name.utf16), name.length });
            counters.ensure(Utf16FlyString { string }).append(value);
        });
    auto page_counters = make_page_counters(counters, margins->data.counter_directives, document_counters);
    append_resolved_margin_boxes(document, read, *this, output, images, page_counters, document_counters, page_index, page_count);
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
            rules.ensure(move(key)).append({ static_cast<PropertyID>(property),
                StyleValue::adopt_rust_style_value_data(StyleValueFFI::rust_style_value_retain(static_cast<StyleValueFFI::StyleValueData const*>(value))) });
        }) };

    auto context = Length::ResolutionContext::for_document(document);
    auto paper_size = paper.has_value() ? *paper : resolve_paper_size(descriptors.descriptor(DescriptorID::Size).ptr(), context, settings.paper);
    if (!is_valid_print_paper(paper_size))
        paper_size = settings.paper;
    context.viewport_rect = { {}, CSSPixelSize { settings.paper.width(), settings.paper.height() } };
    PrintMarginBox inherited;
    inherited.border_snap_scale = clamp(document.page().client().device_pixels_per_css_pixel(), 0.01, 100.0);
    LogicalAliasMappingContext axes { WritingMode::HorizontalTb, Direction::Ltr };
    auto const* root = document.document_element();
    auto root_style = root ? root->computed_style() : ComputedStyleRecordView {};
    if (root_style) {
        axes.writing_mode = root_style->writing_mode();
        axes.direction = root_style->direction();
        if (auto orientation = root_style->computed_style_value(PropertyID::TextOrientation))
            inherited.text_orientation = print_text_orientation(orientation->to_keyword());
    }
    if (auto mode = descriptors.descriptor(DescriptorID::WritingMode))
        axes.writing_mode = margin_writing_mode(mode->to_keyword(), axes.writing_mode);
    if (auto direction = descriptors.descriptor(DescriptorID::Direction))
        axes.direction = margin_direction(direction->to_keyword(), axes.direction);
    if (auto orientation = descriptors.descriptor(DescriptorID::TextOrientation))
        inherited.text_orientation = print_text_orientation(orientation->to_keyword());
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
    constexpr Array root_margins { PropertyID::MarginTop, PropertyID::MarginRight, PropertyID::MarginBottom, PropertyID::MarginLeft };
    constexpr Array paddings { DescriptorID::PaddingTop, DescriptorID::PaddingRight, DescriptorID::PaddingBottom, DescriptorID::PaddingLeft };
    constexpr Array border_styles { DescriptorID::BorderTopStyle, DescriptorID::BorderRightStyle, DescriptorID::BorderBottomStyle, DescriptorID::BorderLeftStyle };
    constexpr Array border_widths { DescriptorID::BorderTopWidth, DescriptorID::BorderRightWidth, DescriptorID::BorderBottomWidth, DescriptorID::BorderLeftWidth };
    constexpr Array border_colors { DescriptorID::BorderTopColor, DescriptorID::BorderRightColor, DescriptorID::BorderBottomColor, DescriptorID::BorderLeftColor };
    PrintMarginBox page_border;
    page_border.border_snap_scale = inherited.border_snap_scale;
    Array<float, 4> margin_insets;
    Array<float, 4> content_insets;
    for (size_t side = 0; side < content_insets.size(); ++side) {
        auto axis = side % 2 == 0 ? paper_size.height() : paper_size.width();
        auto basis = Length::make_px(axis);
        auto margin = descriptors.descriptor(margins[side]);
        auto padding = descriptors.descriptor(paddings[side]);
        auto margin_length = [&](StyleValue const* value, double fallback) {
            if (!value || value->to_keyword() == Keyword::Revert || value->to_keyword() == Keyword::RevertLayer)
                return fallback;
            return resolve_length(*value, context, basis).value_or(fallback);
        };
        auto used_margin = margin_length(margin.ptr(), settings.margins[side]);
        if (margin && margin->to_keyword() == Keyword::Inherit) {
            auto root_margin = root_style ? root_style->computed_style_value(root_margins[side]) : nullptr;
            used_margin = margin_length(root_margin.ptr(), 0);
        }
        margin_insets[side] = clamp(used_margin, -static_cast<double>(axis), static_cast<double>(axis));
        auto padding_size = padding ? resolve_length(*padding, context, basis).value_or(0) : 0;
        if (auto border_style = descriptors.descriptor(border_styles[side]); border_style && border_style->to_keyword() == Keyword::Solid) {
            auto width = descriptors.descriptor(border_widths[side]);
            auto keyword = width ? width->to_keyword() : Keyword::Medium;
            auto default_width = keyword == Keyword::Thin ? 1 : keyword == Keyword::Thick ? 5
                                                                                          : 3;
            page_border.border_widths[side] = snap_margin_border_width(width ? resolve_length(*width, context).value_or(default_width) : default_width, inherited.border_snap_scale);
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
    PrintPageStyle style;
    style.paper = paper_size;
    style.content_area = { content_insets[3], content_insets[0], content_size.width(), content_size.height() };
    auto border_area = inset_area(margin_insets);
    page_border.rect = border_area;
    Optional<PrintMarginBox> border;
    if (any_of(page_border.border_widths, [](float width) { return width > 0; }) && is_valid_print_margin_rect(page_border.rect, style.paper))
        border = move(page_border);
    auto whitespace = descriptors.descriptor(DescriptorID::WhiteSpaceCollapse);
    bool preserves_newlines = whitespace && first_is_one_of(whitespace->to_keyword(), Keyword::Preserve, Keyword::PreserveBreaks, Keyword::BreakSpaces);
    CounterDirectives page_directives;
    constexpr Array counter_descriptors { DescriptorID::CounterReset, DescriptorID::CounterIncrement, DescriptorID::CounterSet };
    for (size_t operation = 0; operation < counter_descriptors.size(); ++operation)
        page_directives[operation] = counter_directives(descriptors.descriptor(counter_descriptors[operation]).ptr(), context);
    style.margins = adopt_ref(*new PrintPageMarginStyle({
        move(margin_rules),
        context,
        border_area,
        move(border),
        move(inherited),
        axes,
        descriptors.descriptor(DescriptorID::LineHeight),
        move(page_directives),
        preserves_newlines,
    }));
    return style;
}

}
