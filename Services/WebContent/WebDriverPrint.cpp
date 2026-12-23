/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/Math.h>
#include <LibCore/Timer.h>
#include <LibGfx/Font/Font.h>
#include <LibWeb/CSS/FontComputer.h>
#include <LibWeb/CSS/PrintPageStyle.h>
#include <LibWeb/Compositor/CompositorHost.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/BrowsingContext.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/SharedResourceRequest.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/WebDriver/Properties.h>
#include <WebContent/WebDriverConnection.h>
namespace WebContent {

using Web::WebDriver::get_optional_property;
using Web::WebDriver::get_optional_property_with_limits;

struct PrintPageRange {
    u64 start;
    Optional<u64> end;
};

struct WebDriverPrintOptions {
    Web::PrintSettings settings;
    Vector<PrintPageRange> ranges;
};

static Web::WebDriver::Error invalid_range()
{
    return Web::WebDriver::Error::from_code(Web::WebDriver::ErrorCode::InvalidArgument, "Invalid print page range"sv);
}

static ErrorOr<PrintPageRange, Web::WebDriver::Error> parse_print_page_range(JsonValue const& value)
{
    if (auto number = value.get_double_with_precision_loss(); number.has_value()) {
        if (*number >= 0 && *number == floor(*number) && *number <= 9007199254740991.0) {
            auto page = static_cast<u64>(*number);
            return PrintPageRange { page, page };
        }
        return invalid_range();
    }
    if (!value.is_string())
        return invalid_range();

    auto parse_integer = [](StringView text) -> ErrorOr<u64, Web::WebDriver::Error> {
        auto number = text.trim_whitespace().to_number<u64>(TrimWhitespace::No);
        if (!number.has_value() || !all_of(text.trim_whitespace(), is_ascii_digit))
            return invalid_range();
        return *number;
    };
    auto text = value.as_string().bytes_as_string_view();
    auto separator = text.find('-');
    if (!separator.has_value()) {
        auto page = TRY(parse_integer(text));
        return PrintPageRange { page, page };
    }
    auto start = text.substring_view(0, *separator).trim_whitespace();
    auto end = text.substring_view(*separator + 1).trim_whitespace();
    auto first = start.is_empty() ? 1 : TRY(parse_integer(start));
    Optional<u64> last;
    if (!end.is_empty())
        last = TRY(parse_integer(end));
    if (last.has_value() && first > *last)
        return invalid_range();
    return PrintPageRange { first, last };
}

static ErrorOr<WebDriverPrintOptions, Web::WebDriver::Error> parse_print_options(JsonValue const& payload)
{
    using Web::WebDriver::Error;
    using Web::WebDriver::ErrorCode;
    if (!payload.is_object())
        return Error::from_code(ErrorCode::InvalidArgument, "Print options must be an object"sv);

    auto const& options = payload.as_object();
    auto orientation = TRY(get_optional_property(options, "orientation"sv));
    bool landscape = orientation.has_value() && *orientation == "landscape"sv;
    if (orientation.has_value() && !landscape && *orientation != "portrait"sv)
        return Error::from_code(ErrorCode::InvalidArgument, "Invalid print orientation"sv);

    WebDriverPrintOptions job;
    job.settings.scale = TRY(get_optional_property_with_limits<double>(options, "scale"sv, 0.1, 2)).value_or(1);
    job.settings.print_backgrounds = TRY(get_optional_property<bool>(options, "background"sv)).value_or(false);
    job.settings.shrink_to_fit = TRY(get_optional_property<bool>(options, "shrinkToFit"sv)).value_or(true);

    JsonObject empty;
    auto const* paper = TRY(get_optional_property<JsonObject const*>(options, "page"sv)).value_or(&empty);
    auto const* margins = TRY(get_optional_property<JsonObject const*>(options, "margin"sv)).value_or(&empty);
    constexpr double css_pixels_per_centimeter = Web::css_pixels_per_inch / 2.54;
    auto width = TRY(get_optional_property_with_limits<double>(*paper, "width"sv, 2.54 / 72, {})).value_or(21.59);
    auto height = TRY(get_optional_property_with_limits<double>(*paper, "height"sv, 2.54 / 72, {})).value_or(27.94);
    if (landscape)
        swap(width, height);
    job.settings.paper = Gfx::FloatSize { static_cast<float>(width * css_pixels_per_centimeter), static_cast<float>(height * css_pixels_per_centimeter) };
    if (!Web::is_valid_print_paper(job.settings.paper))
        return Error::from_code(ErrorCode::InvalidArgument, "Print paper exceeds the supported dimensions"sv);

    constexpr Array sides { "top"sv, "right"sv, "bottom"sv, "left"sv };
    for (size_t side = 0; side < sides.size(); ++side) {
        auto centimeters = TRY(get_optional_property_with_limits<double>(*margins, sides[side], 0, {})).value_or(1);
        auto limit = side % 2 == 0 ? job.settings.paper.height() : job.settings.paper.width();
        job.settings.margins[side] = min<double>(centimeters * css_pixels_per_centimeter, limit);
    }

    if (auto ranges = TRY(get_optional_property<JsonArray const*>(options, "pageRanges"sv)); ranges.has_value()) {
        for (auto const& value : (*ranges)->values())
            job.ranges.append(TRY(parse_print_page_range(value)));
    }
    return job;
}

static Web::WebDriver::Response encode_print_document(Web::HTML::LocalNavigable& navigable, WebDriverPrintOptions const& job, Web::PrintSnapshot snapshot)
{
    using Web::WebDriver::Error;
    using Web::WebDriver::ErrorCode;
    if (!snapshot.data.has_value() || snapshot.page_sizes.is_empty())
        return Error::from_code(ErrorCode::UnknownError, "Could not capture the document for printing"sv);

    Vector<u8> pages;
    for (size_t index = 0; index < snapshot.page_sizes.size(); ++index) {
        pages.append(job.ranges.is_empty() || any_of(job.ranges, [&](auto const& range) {
            return index + 1 >= range.start && index + 1 <= range.end.value_or(snapshot.page_sizes.size());
        }));
    }
    if (!any_of(pages, [](u8 selected) { return selected; }))
        return invalid_range();

    Vector<Compositing::DisplayListFontDescription> fonts;
    Vector<Compositing::TypefaceRegistration> typefaces;
    HashTable<u64> registered_typefaces;
    for (auto const& box : snapshot.margin_boxes) {
        if (auto font = Web::CSS::resolve_print_margin_font(*navigable.active_document(), box); font) {
            auto description = Compositing::DisplayListFontDescription::of(*font);
            if (registered_typefaces.set(description.typeface_id) == AK::HashSetResult::InsertedNewEntry)
                typefaces.append({ description.typeface_id, font->typeface() });
            fonts.append(move(description));
        } else {
            fonts.append({});
        }
    }

    auto pdf = navigable.compositor_context().encode_print_pdf(move(snapshot), move(fonts), move(typefaces), move(pages), job.settings.print_backgrounds);
    if (!pdf.has_value() || !pdf->size() || pdf->size() > Web::maximum_print_snapshot_size || pdf->validate_backing_size().is_error())
        return Error::from_code(ErrorCode::UnknownError, "Could not encode the printed pages"sv);
    auto encoded = encode_base64({ pdf->data<u8>(), pdf->size() });
    if (encoded.is_error())
        return Error::from_code(ErrorCode::UnknownError, "Could not encode the PDF response"sv);
    return JsonValue(encoded.release_value());
}

Web::WebDriver::Response WebDriverConnection::print_page(JsonValue payload)
{
    TRY(ensure_current_top_level_browsing_context_is_open());
    handle_any_user_prompts(GC::create_function(GC::Heap::the(), GC::captures(make_weak_ptr(), move(payload)), [](auto& connection, auto& payload) {
        if (!connection)
            return;
        auto result = parse_print_options(payload);
        if (result.is_error()) {
            connection->driver_execution_complete(result.release_error());
            return;
        }

        auto* document = connection->current_top_level_browsing_context()->active_document();
        auto window = document->window();
        window->add_animation_frame_steps(GC::create_function(GC::Heap::the(), GC::captures(connection, move(payload)), [](auto& connection, auto& payload, double) {
            if (!connection)
                return;
            auto open = connection->ensure_current_top_level_browsing_context_is_open();
            if (open.is_error()) {
                connection->driver_execution_complete(open.release_error());
                return;
            }
            auto job = parse_print_options(payload).release_value();
            auto* active_document = connection->current_top_level_browsing_context()->active_document();
            auto& navigable = *active_document->navigable();
            Vector<GC::Root<Web::HTML::SharedResourceRequest>> pending_images;
            auto snapshot = navigable.capture_print_snapshot(job.settings, &pending_images);
            if (pending_images.is_empty() && !active_document->font_computer().has_pending_rendering_fonts()) {
                connection->driver_execution_complete(encode_print_document(navigable, job, move(snapshot)));
                return;
            }

            // Margin-box measuring can start loading fonts and images that
            // are only used in print. Remeasure when they are ready.
            auto deadline = MonotonicTime::now() + AK::Duration::from_seconds(2);
            connection->m_print_resources_timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(20),
                [connection, document = GC::Weak { *active_document }, job = move(job), pending_images = move(pending_images), deadline]() mutable {
                    if (!connection)
                        return;
                    auto open = connection->ensure_current_top_level_browsing_context_is_open();
                    auto* current = open.is_error() ? nullptr : connection->current_top_level_browsing_context()->active_document();
                    if (current && current == document.ptr().ptr() && MonotonicTime::now() < deadline
                        && (current->font_computer().has_pending_rendering_fonts()
                            || any_of(pending_images, [](auto const& image) { return image->is_fetching(); })))
                        return;
                    connection->m_print_resources_timer->stop();
                    pending_images.clear();
                    if (open.is_error()) {
                        connection->driver_execution_complete(open.release_error());
                        return;
                    }
                    if (!current || current != document.ptr().ptr()) {
                        connection->driver_execution_complete(Web::WebDriver::Error::from_code(Web::WebDriver::ErrorCode::UnknownError, "The document changed while preparing to print"sv));
                        return;
                    }
                    auto& navigable = *current->navigable();
                    connection->driver_execution_complete(encode_print_document(navigable, job, navigable.capture_print_snapshot(job.settings)));
                });
            connection->m_print_resources_timer->start();
        }));
        document->page().client().request_frame();
    }));
    return {};
}

}
