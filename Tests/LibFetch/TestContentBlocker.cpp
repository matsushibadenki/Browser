/*
 * Copyright (c) 2025, Tim Ledbetter <tim.ledbetter@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibFetch/Loader/ContentBlocker.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>

namespace Web {

static ContentBlocker& make_blocker(Vector<String> rules)
{
    auto& blocker = ContentBlocker::the();
    MUST(blocker.set_patterns(rules));
    return blocker;
}

static URL::URL url(StringView string)
{
    auto result = URL::Parser::basic_parse(string);
    EXPECT(result.has_value());
    return result.release_value();
}

TEST_CASE(empty_pattern_list)
{
    auto& blocker = make_blocker({});

    EXPECT(!blocker.is_filtered(url("https://anything.com"sv)));
    EXPECT(!blocker.is_filtered(url("data:text/plain,hi"sv)));
}

TEST_CASE(basic_blocking)
{
    Vector<String> rules = {
        "||ads.example.com^"_string,
        "/banner.js"_string,
    };

    auto& blocker = make_blocker(move(rules));
    auto source_url = url("https://example.com/"sv);

    EXPECT(blocker.is_filtered(url("https://ads.example.com/script.js"sv), source_url, ContentBlocker::ResourceType::Script));
    EXPECT(blocker.is_filtered(url("https://static.example.com/banner.js"sv), source_url, ContentBlocker::ResourceType::Script));
    EXPECT(!blocker.is_filtered(url("https://example.com/page.html"sv), source_url, ContentBlocker::ResourceType::Document));
}

TEST_CASE(bundled_webshield_filters)
{
    constexpr StringView path { WEB_SHIELD_FILTER_LIST, sizeof(WEB_SHIELD_FILTER_LIST) - 1 };
    auto file = MUST(Core::File::open(path, Core::File::OpenMode::Read));
    auto rules = MUST(file->read_until_eof());
    auto& blocker = ContentBlocker::the();
    MUST(blocker.set_rules_from_bytes(rules));
    EXPECT(blocker.has_cosmetic_rules());

    auto publisher = url("https://example.org/"sv);
    auto tracker_script = url("https://cdn.doubleclick.net/ad.js"sv);
    EXPECT(blocker.is_filtered(tracker_script, publisher, ContentBlocker::ResourceType::Script));
    EXPECT(!blocker.is_filtered(tracker_script, publisher, ContentBlocker::ResourceType::Document));
    EXPECT(!blocker.is_filtered(tracker_script, url("https://doubleclick.net/"sv), ContentBlocker::ResourceType::Script));
    EXPECT(blocker.is_filtered(url("https://www.facebook.com/tr?id=1"sv), publisher, ContentBlocker::ResourceType::Image));
    EXPECT(blocker.is_filtered(url("https://plausible.io/api/event"sv), publisher, ContentBlocker::ResourceType::XMLHttpRequest));
    EXPECT(!blocker.is_filtered(url("https://plausible.io/api/event"sv), publisher, ContentBlocker::ResourceType::Script));
    EXPECT(!blocker.is_filtered(url("https://plausible.io/share/example"sv), publisher, ContentBlocker::ResourceType::Subdocument));
    EXPECT(!blocker.is_filtered(url("https://www.facebook.com/dialog/oauth"sv), publisher, ContentBlocker::ResourceType::Subdocument));
    EXPECT(!blocker.is_filtered(url("https://cdn.cookielaw.org/consent.js"sv), publisher, ContentBlocker::ResourceType::Script));
    using Type = ContentBlocker::ResourceType;
    EXPECT(blocker.is_filtered(tracker_script, publisher, Type::Object));
    EXPECT(blocker.is_filtered(url("wss://cdn.doubleclick.net/event"sv), publisher, Type::WebSocket));
    EXPECT(blocker.is_filtered(url("https://cdn.doubleclick.net./ad.js"sv), publisher, Type::Script));
    auto youtube = url("https://www.youtube.com/watch?v=test"sv);
    EXPECT(blocker.is_filtered(url("https://www.youtube.com/youtubei/v1/player/ad_break?key=test"sv), youtube, Type::XMLHttpRequest));
    EXPECT(blocker.is_filtered(url("https://rr1.googlevideo.com/videoplayback?source=yt_ads&id=abc"sv), youtube, Type::Media));
    auto ad = url("https://rr1.googlevideo.com/videoplayback?id=abc&source=yt_ads"sv);
    EXPECT(blocker.is_filtered(ad, youtube, Type::XMLHttpRequest));
    EXPECT(!blocker.is_filtered(ad, publisher, Type::Media));
    EXPECT(!blocker.is_filtered(ad, youtube, Type::Document));
    EXPECT(!blocker.is_filtered(url("https://rr1.googlevideo.com/videoplayback?source=youtube&id=abc"sv), youtube, Type::Media));
    EXPECT(!blocker.is_filtered(url("https://rr1.googlevideo.com/videoplayback?id=abc&source=yt_ads_test"sv), youtube, Type::Media));
    EXPECT(!blocker.is_filtered(url("https://rr1.googlevideo.com/videoplayback?other_source=yt_ads"sv), youtube, Type::Media));
    EXPECT(!blocker.is_filtered(url("https://www.youtube.com/youtubei/v1/player/ad_breakdown"sv), youtube, Type::XMLHttpRequest));
    EXPECT(blocker.is_filtered(url("https://www.youtube.com/api/stats/ads?event=play"sv), youtube, Type::Ping));
    EXPECT(blocker.is_filtered(url("https://www.youtube.com/pagead/adview?id=1"sv), youtube, Type::Image));
    EXPECT(!blocker.is_filtered(url("https://www.youtube.com/youtubei/v1/player"sv), youtube, Type::XMLHttpRequest));
    EXPECT(!blocker.is_filtered(url("https://r1.googlevideo.com/videoplayback?id=1"sv), youtube, Type::Media));
    EXPECT(!blocker.is_filtered(url("https://www.youtube.com/embed/test"sv), publisher, Type::Subdocument));
    EXPECT(blocker.is_filtered(url("https://ad.i-mobile.co.jp/banner.js"sv), publisher, Type::Script));
    EXPECT(blocker.is_filtered(url("https://hm.baidu.com/hm.js"sv), publisher, Type::Script));
    EXPECT(!blocker.is_filtered(url("https://hm.baidu.com/"sv), publisher, Type::Document));
    EXPECT(!blocker.is_filtered(url("https://hm.baidu.com/hm.js"sv), url("https://www.baidu.com/"sv), Type::Script));
    EXPECT(!blocker.is_filtered(url("https://hm.baidu.com.example.org/hm.js"sv), youtube, Type::Script));
    auto listing = url("https://7movies.la/discover?lang=ja"sv);
    auto fallback = url("https://om.unburntbourses.com/alternate/154553?slot=1"sv);
    EXPECT(blocker.is_filtered(fallback, listing, Type::Script));
    EXPECT(blocker.is_filtered(url("https://cdn.example.net/rotation/159025"sv), listing, Type::Script));
    EXPECT(!blocker.is_filtered(fallback, publisher, Type::Script));
    EXPECT(!blocker.is_filtered(fallback, listing, Type::Media));
    EXPECT(!blocker.is_filtered(url("https://image.tmdb.org/t/p/154553.jpg"sv), listing, Type::Image));
    EXPECT(!blocker.is_filtered(url("https://7movies.la/_next/static/154553.js"sv), listing, Type::Script));
    EXPECT(!blocker.is_filtered(url("https://cdn.example.net/rotation/1545539"sv), listing, Type::Script));
    EXPECT(blocker.cosmetic_style_sheet_for_url(youtube).contains("ytd-ad-slot-renderer"sv));
    EXPECT(!blocker.cosmetic_style_sheet_for_url(publisher).contains("ytd-ad-slot-renderer"sv));
    MUST(blocker.set_rules_from_bytes({}));
}

TEST_CASE(combined_offline_filters)
{
    constexpr StringView webshield { WEB_SHIELD_FILTER_LIST, sizeof(WEB_SHIELD_FILTER_LIST) - 1 };
    auto directory = LexicalPath::dirname(webshield);
    ByteBuffer rules;
    for (auto name : { "webShield.txt"sv, "easyList.txt"sv, "easyPrivacy.txt"sv }) {
        auto file = MUST(Core::File::open(LexicalPath::join(directory, name).string(), Core::File::OpenMode::Read));
        auto contents = MUST(file->read_until_eof());
        MUST(rules.try_append(contents.bytes()));
        MUST(rules.try_append('\n'));
    }
    auto& blocker = ContentBlocker::the();
    MUST(blocker.set_rules_from_bytes(rules));
    using Type = ContentBlocker::ResourceType;
    auto publisher = url("https://example.org/"sv);
    auto youtube = url("https://www.youtube.com/watch?v=test"sv);
    Vector<Utf16FlyString> classes = { "ad-slot"_utf16_fly_string };
    EXPECT(blocker.cosmetic_style_sheet_for_url(publisher, classes, {}).contains(".ad-slot {"sv));
    EXPECT(blocker.is_filtered(url("https://www.youtube.com/pagead/adview?id=1"sv), youtube, Type::Image));
    EXPECT(blocker.is_filtered(url("https://securepubads.g.doubleclick.net/gampad/ads?slot=1"sv), publisher, Type::Subdocument));
    EXPECT(blocker.is_filtered(url("https://yads.yjtag.jp/tag.js"sv), publisher, Type::Script));
    EXPECT(blocker.is_filtered(url("https://hm.baidu.com/hm.js"sv), publisher, Type::Script));
    EXPECT(!blocker.is_filtered(url("https://www.youtube.com/youtubei/v1/player"sv), youtube, Type::XMLHttpRequest));
    EXPECT(!blocker.is_filtered(url("https://r1.googlevideo.com/videoplayback?id=1"sv), youtube, Type::Media));
    EXPECT(!blocker.is_filtered(url("https://www.youtube.com/embed/test"sv), publisher, Type::Subdocument));
    EXPECT(!blocker.is_filtered(url("https://accounts.google.com/gsi/client"sv), publisher, Type::Script));
    EXPECT(!blocker.is_filtered(url("https://www.facebook.com/dialog/oauth"sv), publisher, Type::Subdocument));
    auto yahoo = url("https://www.yahoo.co.jp/"sv);
    auto banner = url("https://s.yimg.jp/images/listing/tool/yads/richad/ytop/bannerad-responsivead.js"sv);
    EXPECT(blocker.is_filtered(banner, yahoo, Type::Script));
    EXPECT(blocker.is_filtered(banner, yahoo, Type::Other));
    EXPECT(!blocker.is_filtered(banner, yahoo, Type::Document));
    EXPECT(!blocker.is_filtered(banner, publisher, Type::Script));
    EXPECT(blocker.is_filtered(url("https://s.yimg.jp/images/advertising/common/js/in_banner_fb.min.js"sv), yahoo, Type::Script));
    EXPECT(blocker.is_filtered(url("https://da.flvcdn.net/spaces/da-media/objects/banner"sv), yahoo, Type::Image));
    EXPECT(!blocker.is_filtered(url("https://s.yimg.jp/images/weather/general/next/100_day.png"sv), yahoo, Type::Image));
    EXPECT(!blocker.is_filtered(url("https://news-pctr.c.yimg.jp/t/news-topics/images/headline.jpg"sv), yahoo, Type::Image));
    EXPECT(blocker.cosmetic_style_sheet_for_url(yahoo).contains("ssp_ydn_"sv));
    EXPECT(!blocker.cosmetic_style_sheet_for_url(publisher).contains("ssp_ydn_"sv));
    auto auction = url("https://flux-cdn.com/client/impress/impress-watch.min.js"sv);
    EXPECT(blocker.is_filtered(auction, url("https://www.watch.impress.co.jp/"sv), Type::Script));
    EXPECT(!blocker.is_filtered(auction, publisher, Type::Script));
    EXPECT(blocker.is_filtered(url("https://www.youtube.com/measurement/follow_on/123/"sv), youtube, Type::Image));
    EXPECT(blocker.is_filtered(url("https://www.youtube.com/youtubei/v1/log_event?alt=json"sv), youtube, Type::XMLHttpRequest));
    EXPECT(!blocker.is_filtered(url("https://www.youtube.com/api/timedtext?v=test"sv), youtube, Type::XMLHttpRequest));
    EXPECT(!blocker.is_filtered(url("https://www.youtube.com/youtubei/v1/next"sv), youtube, Type::XMLHttpRequest));
    MUST(blocker.set_rules_from_bytes({}));
}

TEST_CASE(data_urls_exempt)
{
    Vector<String> rules = {
        { "data:"_string },
        { "||evil.com^"_string }
    };

    auto& blocker = make_blocker(move(rules));
    auto source_url = url("https://example.com/"sv);

    EXPECT(!blocker.is_filtered(url("data:text/plain,hello"sv)));
    EXPECT(!blocker.is_filtered(url("data:image/png;base64,abc123"sv)));
    EXPECT(blocker.is_filtered(url("https://evil.com/script.js"sv), source_url, ContentBlocker::ResourceType::Script));
}

TEST_CASE(invalid_filter_bytes_keep_previous_rules)
{
    Vector<String> rules = {
        { "||ads.example.com^"_string },
    };

    auto& blocker = make_blocker(move(rules));
    auto source_url = url("https://example.com/"sv);

    EXPECT(blocker.is_filtered(url("https://ads.example.com/script.js"sv), source_url, ContentBlocker::ResourceType::Script));

    Array<u8, 1> invalid_utf8 { 0xff };
    auto result = blocker.set_rules_from_bytes(invalid_utf8.span());
    EXPECT(result.is_error());

    EXPECT(blocker.is_filtered(url("https://ads.example.com/script.js"sv), source_url, ContentBlocker::ResourceType::Script));
}

TEST_CASE(empty_rules_clear_previous_rules)
{
    Vector<String> rules = {
        { "||ads.example.com^"_string },
    };

    auto& blocker = make_blocker(move(rules));
    auto source_url = url("https://example.com/"sv);

    EXPECT(blocker.has_rules());
    EXPECT(blocker.is_filtered(url("https://ads.example.com/script.js"sv), source_url, ContentBlocker::ResourceType::Script));

    MUST(blocker.set_rules_from_bytes({}));

    EXPECT(!blocker.has_rules());
    EXPECT(!blocker.is_filtered(url("https://ads.example.com/script.js"sv), source_url, ContentBlocker::ResourceType::Script));
}

TEST_CASE(fetch_metadata_maps_to_resource_type)
{
    using Request = Fetch::Infrastructure::Request;
    using ResourceType = ContentBlocker::ResourceType;

    auto resource_type = [](Optional<Request::Destination> destination, Optional<Request::InitiatorType> initiator_type, Request::Mode mode = Request::Mode::NoCORS) {
        return ContentBlocker::resource_type_from_fetch_metadata(destination, initiator_type, mode);
    };

    EXPECT(resource_type(Request::Destination::Document, {}) == ResourceType::Document);
    EXPECT(resource_type(Request::Destination::Font, Request::InitiatorType::CSS) == ResourceType::Font);
    EXPECT(resource_type(Request::Destination::Image, Request::InitiatorType::CSS) == ResourceType::Image);
    EXPECT(resource_type(Request::Destination::Style, {}) == ResourceType::Stylesheet);
    EXPECT(resource_type(Request::Destination::IFrame, {}) == ResourceType::Subdocument);
    EXPECT(resource_type({}, Request::InitiatorType::Fetch) == ResourceType::XMLHttpRequest);
    EXPECT(resource_type({}, Request::InitiatorType::Ping) == ResourceType::Ping);
    EXPECT(resource_type({}, {}, Request::Mode::WebSocket) == ResourceType::WebSocket);
}

TEST_CASE(resource_type_options)
{
    using Request = Fetch::Infrastructure::Request;

    Vector<String> rules = {
        { "||example.com/ad^$image"_string },
        { "||example.com/font^$font"_string },
        { "||example.com/document^$document"_string },
        { "||example.com/fetch^$xmlhttprequest"_string },
    };

    auto& blocker = make_blocker(move(rules));
    auto source_url = url("https://example.com/"sv);

    EXPECT(blocker.is_filtered(url("https://example.com/ad"sv), source_url, ContentBlocker::ResourceType::Image));
    EXPECT(!blocker.is_filtered(url("https://example.com/ad"sv), source_url, ContentBlocker::ResourceType::Script));
    EXPECT(blocker.is_filtered(
        url("https://example.com/ad"sv),
        source_url,
        Request::Destination::Image,
        Request::InitiatorType::CSS,
        Request::Mode::NoCORS));
    EXPECT(blocker.is_filtered(
        url("https://example.com/font"sv),
        source_url,
        Request::Destination::Font,
        Request::InitiatorType::CSS,
        Request::Mode::NoCORS));
    EXPECT(blocker.is_filtered(
        url("https://example.com/document"sv),
        source_url,
        Request::Destination::Document,
        Optional<Request::InitiatorType> {},
        Request::Mode::Navigate));
    EXPECT(blocker.is_filtered(
        url("https://example.com/fetch"sv),
        source_url,
        Optional<Request::Destination> {},
        Request::InitiatorType::Fetch,
        Request::Mode::CORS));
}

TEST_CASE(file_scheme_fallback)
{
    Vector<String> rules = {
        { "secret"_string },
    };

    auto& blocker = make_blocker(move(rules));

    EXPECT(blocker.is_filtered(url("file:///home/user/secret.txt"sv)));
    EXPECT(!blocker.is_filtered(url("file:///home/user/public.txt"sv)));
}

TEST_CASE(third_party_option)
{
    Vector<String> rules = {
        { "||tracker.example^$third-party"_string },
    };

    auto& blocker = make_blocker(move(rules));

    EXPECT(blocker.is_filtered(url("https://tracker.example/pixel.gif"sv), url("https://site.example/"sv), ContentBlocker::ResourceType::Image));
    EXPECT(!blocker.is_filtered(url("https://tracker.example/pixel.gif"sv), url("https://www.tracker.example/"sv), ContentBlocker::ResourceType::Image));
}

TEST_CASE(blob_source_url_uses_embedded_url)
{
    Vector<String> rules = {
        { "||tracker.example/third-party.gif$third-party"_string },
        { "||tracker.example/first-party.gif$first-party"_string },
        { "||ads.example/domain.js$domain=www.tracker.example"_string },
    };

    auto& blocker = make_blocker(move(rules));
    auto same_site_blob_source = url("blob:https://www.tracker.example/4dd3d7ea-8bd7-4fe0-a121-79c18e2be4b2"sv);
    auto cross_site_blob_source = url("blob:https://site.example/4dd3d7ea-8bd7-4fe0-a121-79c18e2be4b2"sv);

    EXPECT(!blocker.is_filtered(url("https://tracker.example/third-party.gif"sv), same_site_blob_source, ContentBlocker::ResourceType::Image));
    EXPECT(blocker.is_filtered(url("https://tracker.example/first-party.gif"sv), same_site_blob_source, ContentBlocker::ResourceType::Image));
    EXPECT(blocker.is_filtered(url("https://tracker.example/third-party.gif"sv), cross_site_blob_source, ContentBlocker::ResourceType::Image));
    EXPECT(!blocker.is_filtered(url("https://tracker.example/first-party.gif"sv), cross_site_blob_source, ContentBlocker::ResourceType::Image));
    EXPECT(blocker.is_filtered(url("https://ads.example/domain.js"sv), same_site_blob_source, ContentBlocker::ResourceType::Script));
    EXPECT(!blocker.is_filtered(url("https://ads.example/domain.js"sv), cross_site_blob_source, ContentBlocker::ResourceType::Script));
}

TEST_CASE(document_navigation_is_first_party_to_itself)
{
    Vector<String> rules = {
        { "||localhost^$third-party,document"_string },
    };

    auto& blocker = make_blocker(move(rules));
    auto target_url = url("http://localhost:1234/content-blocker-target"sv);

    EXPECT(blocker.is_filtered(target_url, url("https://source.example/"sv), ContentBlocker::ResourceType::Document));
    EXPECT(!blocker.is_filtered(target_url, target_url, ContentBlocker::ResourceType::Document));
}

TEST_CASE(exception_rules)
{
    Vector<String> rules = {
        { "||ads.example.com^"_string },
        { "@@||ads.example.com/allowed.js"_string },
    };

    auto& blocker = make_blocker(move(rules));
    auto source_url = url("https://example.com/"sv);

    EXPECT(blocker.is_filtered(url("https://ads.example.com/blocked.js"sv), source_url, ContentBlocker::ResourceType::Script));
    EXPECT(!blocker.is_filtered(url("https://ads.example.com/allowed.js"sv), source_url, ContentBlocker::ResourceType::Script));
}

TEST_CASE(document_content_security_policies)
{
    using Type = ContentBlocker::ResourceType;
    auto& blocker = make_blocker({
        "||community.ipinfo.io^$csp=worker-src 'none'"_string,
        "||community.ipinfo.io^$csp=script-src 'none'"_string,
        "@@||community.ipinfo.io/allow-script$csp=script-src 'none'"_string,
        "@@*$csp,domain=activistpost.com"_string,
    });
    auto target = url("https://community.ipinfo.io/"sv);
    auto policies = blocker.csp_directives(target, target, Type::Document, "GET"sv);
    EXPECT(policies.contains("worker-src 'none'"sv));
    EXPECT(policies.contains("script-src 'none'"sv));
    EXPECT_EQ(blocker.csp_directives(url("https://community.ipinfo.io/allow-script"sv), target, Type::Subdocument, "GET"sv), "worker-src 'none'"sv);
    EXPECT(blocker.csp_directives(target, url("https://activistpost.com/"sv), Type::Subdocument, "GET"sv).is_empty());
    EXPECT(blocker.csp_directives(target, target, Type::Script, "GET"sv).is_empty());
}

TEST_CASE(cosmetic_style_sheet)
{
    Vector<String> rules = {
        { "example.com##.ad-banner"_string },
        { "example.com###sponsor"_string },
        { "example.com##.styled-sponsor:style(visibility: hidden)"_string },
        { "##.generic-ad"_string },
        { "###generic-sponsor"_string },
    };

    auto& blocker = make_blocker(move(rules));
    Vector<Utf16FlyString> classes = { "generic-ad"_utf16_fly_string };
    Vector<Utf16FlyString> ids = { "generic-sponsor"_utf16_fly_string };

    auto style_sheet = blocker.cosmetic_style_sheet_for_url(url("https://example.com/"sv), classes, ids);

    EXPECT(style_sheet.contains(".ad-banner { display: none !important; }"sv));
    EXPECT(style_sheet.contains("#sponsor { display: none !important; }"sv));
    EXPECT(style_sheet.contains(".styled-sponsor { visibility: hidden; }"sv));
    EXPECT(style_sheet.contains(".generic-ad { display: none !important; }"sv));
    EXPECT(style_sheet.contains("#generic-sponsor { display: none !important; }"sv));
}

TEST_CASE(dynamic_cosmetic_rules_respect_exceptions)
{
    auto& blocker = make_blocker({
        "##.ad-slot"_string,
        "##.first-ad, #second-ad"_string,
        "example.com#@#.ad-slot"_string,
        "@@||no-ads.example.org^$generichide"_string,
    });
    Vector<Utf16FlyString> classes = { "ad-slot"_utf16_fly_string };
    Vector<Utf16FlyString> ids = { "second-ad"_utf16_fly_string };
    Vector<Utf16FlyString> unrelated = { "article"_utf16_fly_string };
    EXPECT(!blocker.has_generic_cosmetic_selectors_for_url(url("https://example.org/"sv), unrelated, {}));
    EXPECT(blocker.has_generic_cosmetic_selectors_for_url(url("https://example.org/"sv), classes, {}));
    EXPECT(!blocker.has_generic_cosmetic_selectors_for_url(url("https://example.com/"sv), classes, {}));
    EXPECT(blocker.has_generic_cosmetic_selectors_for_url(url("https://example.com/"sv), classes, ids));
    EXPECT(!blocker.has_generic_cosmetic_selectors_for_url(url("https://no-ads.example.org/"sv), classes, ids));
}

TEST_CASE(generic_cosmetic_selector_lists_match_later_selectors)
{
    Vector<String> rules = {
        { "##.first-ad-class, .second-ad-class"_string },
        { "##.first-ad-id, #second-ad-id"_string },
        { "##.class-keyed-arm, [data-ad]"_string },
        { "##.class-keyed-arm, div.sponsor"_string },
    };

    auto& blocker = make_blocker(move(rules));
    Vector<Utf16FlyString> classes = { "second-ad-class"_utf16_fly_string };
    Vector<Utf16FlyString> ids = { "second-ad-id"_utf16_fly_string };
    Vector<Utf16FlyString> no_classes;
    Vector<Utf16FlyString> no_ids;

    auto style_sheet = blocker.cosmetic_style_sheet_for_url(url("https://example.com/"sv), classes, ids);
    auto style_sheet_without_class_or_id_hints = blocker.cosmetic_style_sheet_for_url(url("https://example.com/"sv), no_classes, no_ids);

    EXPECT(style_sheet.contains(".first-ad-class, .second-ad-class { display: none !important; }"sv));
    EXPECT(style_sheet.contains(".first-ad-id, #second-ad-id { display: none !important; }"sv));
    EXPECT(style_sheet_without_class_or_id_hints.contains(".class-keyed-arm, [data-ad] { display: none !important; }"sv));
    EXPECT(style_sheet_without_class_or_id_hints.contains(".class-keyed-arm, div.sponsor { display: none !important; }"sv));
}

TEST_CASE(cosmetic_rule_detection)
{
    auto& blocker_without_cosmetics = make_blocker({ "||example.com/ad^"_string });
    EXPECT(!blocker_without_cosmetics.has_cosmetic_rules());
    EXPECT(blocker_without_cosmetics.cosmetic_style_sheet_for_url(url("https://example.com/"sv), {}, {}).is_empty());

    auto& blocker_with_cosmetics = make_blocker({ "example.com##.ad-banner"_string });
    EXPECT(blocker_with_cosmetics.has_cosmetic_rules());
}

}
