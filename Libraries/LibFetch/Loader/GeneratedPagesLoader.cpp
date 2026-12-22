/*
 * Copyright (c) 2023, Bastiaan van der Plaat <bastiaan.v.d.plaat@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/NumberFormat.h>
#include <AK/QuickSort.h>
#include <AK/SourceGenerator.h>
#include <AK/Time.h>
#include <LibCore/Directory.h>
#include <LibCore/Resource.h>
#include <LibCore/System.h>
#include <LibFetch/Loader/GeneratedPagesLoader.h>
#include <LibURL/URL.h>
#include <LibWebCommon/Loader/InterfaceLocale.h>

namespace Web {

static StringView s_generated_pages_locale = "en"sv;

void set_generated_pages_locale(StringView locale)
{
    s_generated_pages_locale = resolve_interface_locale(locale, {});
}

static String page_text(JsonObject const& catalog, StringView source)
{
    if (auto translated = catalog.get_string(source); translated.has_value())
        return translated.release_value();
    return MUST(String::from_utf8(source));
}

static String page_text(JsonObject const& catalog, StringView source, StringView argument)
{
    return MUST(page_text(catalog, source).replace("{0}"sv, argument, ReplaceMode::All));
}

ErrorOr<String> load_error_page(URL::URL const& url, StringView error_message, MentionCertificateSetting mention_certificate_setting, bool is_certificate_error)
{
    // Generate HTML error page from error template file
    // FIXME: Use an actual templating engine (our own one when it's built, preferably with a way to check these usages at compile time)
    auto template_file = TRY(Core::Resource::load_from_uri("resource://ladybird/templates/error.html"sv));
    StringBuilder builder;
    SourceGenerator generator { builder, '%', '%' };
    auto catalog = load_interface_catalog(s_generated_pages_locale);
    auto set_text = [&](StringView key, StringView value) {
        generator.set(key, escape_html_entities(page_text(catalog, value)));
    };
    generator.set("locale", s_generated_pages_locale);
    generator.set("failed_url", escape_html_entities(url.to_byte_string()));
    // NB: The page names the site it could not reach by its host, with the port when the URL has one, or by the whole URL
    //     when it has no host.
    auto host = url.host().has_value() ? url.serialized_host() : StringView {};
    ByteString failed_host = host.is_empty() ? url.to_byte_string() : ByteString { host };
    if (!host.is_empty() && url.port().has_value())
        failed_host = ByteString::formatted("{}:{}", failed_host, *url.port());
    generator.set("page_class", is_certificate_error ? "certificate-error"sv : "network-error"sv);
    set_text("action_label"sv, is_certificate_error ? "Go back"sv : "Try again"sv);
    // NB: The engine handles a click on the "Go back" button.
    generator.set("action_id", is_certificate_error ? "go-back"sv : "try-again"sv);
    generator.set("action_handler", is_certificate_error ? ""sv : "location.href = this.dataset.url"sv);
    generator.set("heading", escape_html_entities(page_text(catalog, is_certificate_error ? "Can’t connect securely to {0}"sv : "Can’t reach {0}"sv, failed_host)));
    set_text("certificate_warning"sv, "Ladybird blocked this connection because it couldn’t verify the site’s identity."sv);
    set_text("certificate_risk"sv, "Someone could be trying to read your passwords or messages."sv);
    set_text("show_details"sv, "Show details"sv);
    set_text("hide_details"sv, "Hide details"sv);

    // Translate known browser messages at the presentation boundary. Unrecognized technical text stays in Details.
    auto translated_error = catalog.get_string(error_message);
    constexpr auto request_failure_prefix = "Request finished with error: "sv;
    if (error_message.starts_with(request_failure_prefix)) {
        if (auto reason = catalog.get_string(error_message.substring_view(request_failure_prefix.length())); reason.has_value())
            translated_error = page_text(catalog, "Request finished with error: {0}"sv, *reason);
    }
    auto raw_error = String::from_utf8_with_replacement_character(error_message, String::WithBOMHandling::No);
    auto error_summary = translated_error.has_value() ? *translated_error
        : s_generated_pages_locale == "en"sv          ? raw_error
                                                      : page_text(catalog, "The page could not be loaded."sv);
    generator.set("error_message", is_certificate_error ? ByteString {} : escape_html_entities(error_summary));
    auto show_raw_details = is_certificate_error || (!translated_error.has_value() && s_generated_pages_locale != "en"sv);
    auto const& error_details = translated_error.has_value() ? *translated_error : raw_error;
    generator.set("error_details", show_raw_details ? escape_html_entities(error_details) : ByteString {});
    generator.set("error_details_hidden", show_raw_details ? ""sv : "hidden"sv);
    auto certificate_setting_hint = ""sv;
    switch (mention_certificate_setting) {
    case MentionCertificateSetting::No:
        break;
    case MentionCertificateSetting::SelfSigned:
        certificate_setting_hint = "To review certificates like this one, turn on “Offer to trust self-signed certificates” in Settings, under Advanced."sv;
        break;
    case MentionCertificateSetting::Invalid:
        certificate_setting_hint = "To be asked about certificates like this one too, turn on “Offer to trust any certificate that fails verification” in Settings, under Advanced."sv;
        break;
    case MentionCertificateSetting::Both:
        certificate_setting_hint = "To review certificates like this one, turn on “Offer to trust self-signed certificates” and then “Offer to trust any certificate that fails verification” in Settings, under Advanced."sv;
        break;
    }
    set_text("certificate_setting_hint"sv, certificate_setting_hint);
    generator.set("certificate_setting_hidden", certificate_setting_hint.is_empty() ? "hidden"sv : ""sv);
    generator.append(template_file->data());
    return TRY(String::from_utf8(generator.as_string_view()));
}

// NB: Percent-encodes each path segment byte by byte, so names with characters like '#', '?' or '%', or names that are
//     not valid UTF-8, still link to the right file.
static String file_url_for_path(LexicalPath const& path)
{
    StringBuilder builder;
    builder.append("file://"sv);
    for (auto part : path.parts_view()) {
        builder.append('/');
        for (auto byte : part.bytes()) {
            if (byte < 0x80 && !URL::code_point_is_in_percent_encode_set(byte, URL::PercentEncodeSet::Component))
                builder.append(static_cast<char>(byte));
            else
                builder.appendff("%{:02X}", byte);
        }
    }
    if (path.parts_view().is_empty())
        builder.append('/');
    return builder.to_string_without_validation();
}

// NB: File names are not necessarily valid UTF-8, so decode them leniently before showing them.
static String display_name(StringView name)
{
    return String::from_utf8_with_replacement_character(name, String::WithBOMHandling::No);
}

ErrorOr<String> load_file_directory_page(URL::URL const& url)
{
    // Generate HTML contents entries table
    auto lexical_path = LexicalPath(url.file_path());
    Core::DirIterator dt(lexical_path.string(), Core::DirIterator::Flags::SkipParentAndBaseDir);
    Vector<ByteString> names;
    while (dt.has_next())
        names.append(dt.next_path());
    quick_sort(names);

    auto directory = TRY(Core::Directory::create(lexical_path, Core::Directory::CreateDirectories::No));

    StringBuilder contents;
    contents.append("<table>"sv);
    for (auto& name : names) {
        auto path = lexical_path.append(name);
        auto maybe_st = directory.stat(name);
        if (!maybe_st.is_error()) {
            auto st = maybe_st.release_value();
            auto is_directory = S_ISDIR(st.st_mode);

            contents.append("<tr>"sv);
            contents.appendff("<td><span class=\"{}\"></span></td>", is_directory ? "folder" : "file");
            contents.appendff("<td><a href=\"{}\">{}</a></td><td>&nbsp;</td>", escape_html_entities(file_url_for_path(path)), escape_html_entities(display_name(name)));
            contents.appendff("<td>{:10}</td><td>&nbsp;</td>", is_directory ? "-"_string : human_readable_size(st.st_size));
            contents.appendff("<td>{}</td>", AK::UnixDateTime::from_seconds_since_epoch(st.st_mtime).to_byte_string());
            contents.append("</tr>\n"sv);
        }
    }
    contents.append("</table>"sv);

    // Generate HTML directory page from directory template file
    // FIXME: Use an actual templating engine (our own one when it's built, preferably with a way to check these usages at compile time)
    auto template_file = TRY(Core::Resource::load_from_uri("resource://ladybird/templates/directory.html"sv));
    StringBuilder builder;
    SourceGenerator generator { builder, '%', '%' };
    auto catalog = load_interface_catalog(s_generated_pages_locale);
    generator.set("locale", s_generated_pages_locale);
    generator.set("directory_title", escape_html_entities(page_text(catalog, "Index of {0}"sv, display_name(lexical_path.string()))));
    generator.set("parent_label", escape_html_entities(page_text(catalog, "Open Parent Directory"sv)));
    generator.set("parent_url", escape_html_entities(file_url_for_path(lexical_path.parent())));
    generator.set("contents", contents.to_string_without_validation());
    generator.append(template_file->data());
    return TRY(String::from_utf8(generator.as_string_view()));
}

}
