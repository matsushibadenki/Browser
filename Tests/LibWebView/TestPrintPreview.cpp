/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "HeadlessTest.h"
#include <AK/Array.h>
#include <AK/LexicalPath.h>
#include <LibCore/EventLoop.h>
#include <LibGfx/Bitmap.h>
#include <LibGfx/Color.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibWebCommon/Page/PrintSnapshot.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>

#include <zlib.h>

static Color print_preview_pixel_on_white(ReadonlyBytes pixel)
{
    auto white = 255 - pixel[3];
    return Color(pixel[2] + white, pixel[1] + white, pixel[0] + white);
}

TEST_CASE(print_menu_uses_desktop_layout_and_captures_an_unbroken_image)
{
    Test::HeadlessTestEnvironment environment { "TestDesktopPrintPreview"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 640, 480 });

    auto& loop = Core::EventLoop::current();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    loop.spin_until([&] { return loaded; });
    loaded = false;
    view->load_html(R"HTML(<!doctype html>
      <style>
        @page { size: 400px 300px; margin: 0 }
        body { margin: 0 }
        #first { height: 350px; background: red }
        @media (min-width: 1100px) { #first { background: lime } }
        #last { height: 500px; background: blue; break-before: page }
      </style>
      <div id="first"></div><div id="last"></div>
    )HTML"sv);
    loop.spin_until([&] { return loaded; });

    bool received_preview = false;
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, auto sizes, auto papers, auto boxes, Optional<Gfx::ShareableBitmap> whole_page, auto finish) {
        received_preview = true;
        finish(false);
        EXPECT(snapshot.has_value());
        EXPECT_EQ(sizes.size(), 2u);
        EXPECT_EQ(papers.size(), 2u);
        EXPECT(boxes.is_empty());
        if (snapshot.has_value() && sizes.size() == 2 && papers.size() == 2) {
            size_t offset = 0;
            constexpr Array expected { Color::Green, Color::Blue };
            for (size_t i = 0; i < sizes.size(); ++i) {
                auto size = Web::print_bitmap_size(papers[i]);
                auto pixels = MUST(ByteBuffer::create_uninitialized(static_cast<size_t>(size.width()) * size.height() * 4));
                unsigned long byte_count = pixels.size();
                EXPECT_EQ(uncompress(pixels.data(), &byte_count, snapshot->data<u8>() + offset, sizes[i]), Z_OK);
                EXPECT_EQ(print_preview_pixel_on_white(pixels.bytes().slice((25 * size.width() + 25) * 4, 4)), Color(expected[i]));
                offset += sizes[i];
            }
        }
        EXPECT(whole_page.has_value() && whole_page->is_valid());
        if (whole_page.has_value() && whole_page->is_valid()) {
            auto const& bitmap = *whole_page->bitmap();
            Gfx::IntSize expected_size { 4000, 2656 };
            EXPECT_EQ(bitmap.size(), expected_size);
            if (bitmap.size() == expected_size) {
                EXPECT_EQ(bitmap.get_pixel(100, 1080), Color(Color::Green));
                EXPECT_EQ(bitmap.get_pixel(100, 1105), Color(Color::Blue));
                EXPECT_EQ(bitmap.get_pixel(100, bitmap.height() - 5), Color(Color::Blue));
            }
        }
    };
    view->print_page();
    loop.spin_until([&] { return received_preview; });
}

TEST_CASE(window_print_captures_print_media_and_finishes_after_preview)
{
    Test::HeadlessTestEnvironment environment { "TestPrintPreview"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 800, 600 });

    auto& loop = Core::EventLoop::current();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    loop.spin_until([&] { return loaded; });

    loaded = false;
    view->load_html(R"HTML(<!doctype html>
        <title>print test</title>
        <style>
          body { margin: 0 }
          .ballast { height: 1200px }
          #first, #last { display: none }
          @media print {
            .ballast { height: 0 }
            #first, #last { display: block; height: 1032px }
            #last { background: rgb(0, 0, 255) }
          }
        </style>
        <div class="ballast"></div>
        <div id="first"></div><div id="last"></div>
        <iframe srcdoc="<body>" style="display:none"></iframe>
        <script>
          const events = [];
          const record = event => { events.push(event); document.title = events.join(","); };
          onload = () => {
              const child = document.querySelector("iframe").contentWindow;
              child.addEventListener("beforeprint", () => record("child-before"));
              child.addEventListener("afterprint", () => record("child-after"));
          };
          onbeforeprint = () => {
              first.style.background = "rgb(0, 255, 0)";
              record("before");
              print();
          };
          onafterprint = () => {
              if (matchMedia("screen").matches && !matchMedia("print").matches &&
                  getComputedStyle(first).display === "none" && scrollY > 0)
                  record("after");
              else
                  record("screen state changed");
              print();
          };
          function startPrint() {
              events.length = 0;
              scrollTo(0, 450);
              print();
              first.style.background = "rgb(255, 0, 0)";
              record("returned");
              print();
          }
        </script>
    )HTML"sv);
    loop.spin_until([&] { return loaded; });

    Function<void(bool)> complete_preview;
    size_t previews = 0;
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> page_sizes, Vector<Gfx::FloatSize> paper_sizes, Vector<Web::PrintMarginBox>, Optional<Gfx::ShareableBitmap>, Function<void(bool)> on_answer) {
        EXPECT_EQ(paper_sizes.size(), page_sizes.size());
        auto paper_size = paper_sizes.is_empty() ? Gfx::FloatSize {} : paper_sizes.first();
        ++previews;
        complete_preview = move(on_answer);
        EXPECT(snapshot.has_value());
        EXPECT_EQ(page_sizes.size(), 2u);
        if (!snapshot.has_value() || page_sizes.size() != 2 || paper_sizes.size() != 2)
            return;

        EXPECT_EQ(paper_size, Web::default_print_paper);
        auto bitmap_size = Web::print_bitmap_size(paper_size);
        auto expected_size = static_cast<size_t>(bitmap_size.width()) * bitmap_size.height() * 4;
        auto bitmap = MUST(ByteBuffer::create_uninitialized(expected_size));
        size_t offset = 0;
        for (size_t index = 0; index < 2; ++index) {
            unsigned long output_size = expected_size;
            EXPECT_EQ(uncompress(bitmap.data(), &output_size, snapshot->data<u8>() + offset, page_sizes[index]), Z_OK);
            EXPECT_EQ(output_size, expected_size);
            auto pixel = (size_t { 200 } * bitmap_size.width() + 200) * 4;
            EXPECT_EQ(bitmap[pixel], index == 0 ? 0 : 255);
            EXPECT_EQ(bitmap[pixel + 1], index == 0 ? 255 : 0);
            EXPECT_EQ(bitmap[pixel + 2], 0);
            offset += page_sizes[index];
        }
    };

    Utf16String event_log;
    view->on_title_change = [&](auto const& title) { event_log = title; };
    for (bool saved : { false, true }) {
        auto expected_previews = previews + 1;
        event_log = Utf16String {};
        view->run_javascript("startPrint()"_string);
        loop.spin_until([&] { return complete_preview && event_log.utf16_view().ends_with("returned"_utf16); });
        EXPECT_EQ(event_log, "before,child-before,returned"_utf16);

        auto finish = move(complete_preview);
        finish(saved);
        loop.spin_until([&] { return event_log.utf16_view().ends_with("child-after"_utf16); });
        EXPECT_EQ(event_log, "before,child-before,returned,after,child-after"_utf16);
        EXPECT_EQ(previews, expected_previews);
    }
}

TEST_CASE(print_page_size_margins_and_breaks)
{
    Test::HeadlessTestEnvironment environment { "TestPrintPageStyle"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 800, 600 });

    auto& loop = Core::EventLoop::current();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    loop.spin_until([&] { return loaded; });

    loaded = false;
    view->load_html(R"HTML(<!doctype html>
      <style>
        body { margin: 0 }
        @layer defaults {
          @page { margin: 100px }
        }
        @media screen {
          @page { size: A3 !important }
        }
        @media print {
          @page {
            size: 600px 400px !important;
            margin: 5% 40px 30px 10px;
            padding-left: 6px;
          }
          @page { size: A5 }
          @page invoice { margin: 50px }
        }
        #red { height: 70px; background: red; page-break-after: always }
        #blue { height: 300px; background: blue }
        #green { height: 120px; background: lime; break-inside: avoid }
        #last { height: 50px; background: yellow; break-before: right }
      </style>
      <div id="red"></div>
      <div id="blue"></div>
      <div id="green"></div>
      <div id="last"></div>
    )HTML"sv);
    loop.spin_until([&] { return loaded; });

    bool received_preview = false;
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> page_sizes, Vector<Gfx::FloatSize> paper_sizes, Vector<Web::PrintMarginBox>, Optional<Gfx::ShareableBitmap>, Function<void(bool)> complete) {
        EXPECT_EQ(paper_sizes.size(), page_sizes.size());
        auto paper_size = paper_sizes.is_empty() ? Gfx::FloatSize {} : paper_sizes.first();
        received_preview = true;
        complete(false);
        EXPECT(snapshot.has_value());
        EXPECT_EQ(paper_size, (Gfx::FloatSize { 600, 400 }));
        EXPECT_EQ(page_sizes.size(), 5u);
        if (!snapshot.has_value() || !Web::is_valid_print_paper(paper_size) || page_sizes.size() != 5)
            return;

        auto size = Web::print_bitmap_size(paper_size);
        auto byte_count = static_cast<size_t>(size.width()) * size.height() * 4;
        auto pixels = MUST(ByteBuffer::create_uninitialized(byte_count));
        size_t offset = 0;
        constexpr Array expected { Color::Red, Color::Blue, Color::Green, Color::White, Color::Yellow };
        for (size_t page = 0; page < expected.size(); ++page) {
            unsigned long output_size = byte_count;
            EXPECT_EQ(uncompress(pixels.data(), &output_size, snapshot->data<u8>() + offset, page_sizes[page]), Z_OK);
            EXPECT_EQ(output_size, byte_count);
            auto pixel = [&](int x, int y) {
                auto index = (static_cast<size_t>(y) * size.width() + x) * 4;
                return print_preview_pixel_on_white(pixels.bytes().slice(index, 4));
            };
            EXPECT_EQ(pixel(55, 68), Color(expected[page]));
            EXPECT_EQ(pixel(45, 68), Color(Color::White));
            EXPECT_EQ(pixel(55, 59), Color(Color::White));
            EXPECT_EQ(pixel(1760, 68), Color(Color::White));
            EXPECT_EQ(pixel(55, 1160), Color(Color::White));
            offset += page_sizes[page];
        }
    };
    view->run_javascript("print()"_string);
    loop.spin_until([&] { return received_preview; });

    received_preview = false;
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> page_sizes, Vector<Gfx::FloatSize> paper_sizes, Vector<Web::PrintMarginBox>, Optional<Gfx::ShareableBitmap>, Function<void(bool)> complete) {
        EXPECT_EQ(paper_sizes.size(), page_sizes.size());
        auto paper_size = paper_sizes.is_empty() ? Gfx::FloatSize {} : paper_sizes.first();
        received_preview = true;
        complete(true);
        EXPECT(snapshot.has_value());
        EXPECT_EQ(paper_size, (Gfx::FloatSize { 210, 148 }.scaled(Web::css_pixels_per_millimeter)));
        EXPECT_EQ(page_sizes.size(), 3u);
    };
    view->run_javascript(R"JS(
        document.styleSheets[0].insertRule("@page { size: A5 landscape !important; margin: 0; padding: 0 }",
          document.styleSheets[0].cssRules.length);
        print();
    )JS"_string);
    loop.spin_until([&] { return received_preview; });
}

TEST_CASE(print_page_selectors_margins_and_running_page_numbers)
{
    Test::HeadlessTestEnvironment environment { "TestPrintPageSelectors"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 800, 600 });

    auto& loop = Core::EventLoop::current();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    loop.spin_until([&] { return loaded; });

    loaded = false;
    view->load_html(R"HTML(<!doctype html>
      <style>
        body { margin: 0 }
        section { height: 80px; background: green; break-after: page }
        section:last-of-type { break-before: right; break-after: auto }
        @page {
          size: 400px 300px;
          margin: 24px;
          @top-center { content: "General"; color: maroon; font-size: 14px }
          @bottom-right { content: "Page " counter(page) " / " counter(pages) }
        }
        @page :right:first {
          margin-top: 54px;
          @top-center { content: "First" }
        }
        @page :left:blank, :right:blank {
          margin-top: 46px;
          @top-center { content: "Blank" }
        }
        @page :first {
          margin-top: 56px;
          @top-center { content: "Lower specificity" }
        }
        @page :left {
          margin: 40px 12px 30px 36px;
          @top-center { content: "Left" }
        }
        @page :right {
          margin: 32px 36px 26px 12px;
          @top-center { content: "Right" }
        }
      </style>
      <section></section><section></section><section></section><section></section>
    )HTML"sv);
    loop.spin_until([&] { return loaded; });

    bool received_preview = false;
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> page_sizes, Vector<Gfx::FloatSize> paper_sizes, Vector<Web::PrintMarginBox> boxes, Optional<Gfx::ShareableBitmap>, Function<void(bool)> complete) {
        EXPECT_EQ(paper_sizes.size(), page_sizes.size());
        auto paper_size = paper_sizes.is_empty() ? Gfx::FloatSize {} : paper_sizes.first();
        received_preview = true;
        complete(true);
        EXPECT_EQ(paper_size, (Gfx::FloatSize { 400, 300 }));
        EXPECT_EQ(page_sizes.size(), 5u);
        EXPECT_EQ(boxes.size(), 10u);
        if (!snapshot.has_value() || paper_size != Gfx::FloatSize { 400, 300 } || page_sizes.size() != 5 || boxes.size() != 10)
            return;

        auto size = Web::print_bitmap_size(paper_size);
        auto byte_count = static_cast<size_t>(size.width()) * size.height() * 4;
        auto pixels = MUST(ByteBuffer::create_uninitialized(byte_count));
        constexpr Array top { 54.f, 40.f, 32.f, 46.f, 32.f };
        constexpr Array left { 12.f, 36.f, 12.f, 36.f, 12.f };
        constexpr Array bottom { 26.f, 30.f, 26.f, 30.f, 26.f };
        Array headings { "First"_utf16, "Left"_utf16, "Right"_utf16, "Blank"_utf16, "Right"_utf16 };
        Array footers { "Page 1 / 5"_utf16, "Page 2 / 5"_utf16, "Page 3 / 5"_utf16, "Page 4 / 5"_utf16, "Page 5 / 5"_utf16 };
        size_t offset = 0;
        for (size_t page = 0; page < page_sizes.size(); ++page) {
            auto const& header = boxes[2 * page];
            auto const& footer = boxes[2 * page + 1];
            EXPECT_EQ(header.page_index, page);
            EXPECT_EQ(header.rect, (Gfx::FloatRect { left[page], 0, 352, top[page] }));
            EXPECT_EQ(header.text, headings[page]);
            EXPECT_EQ(header.font_size, 14.f);
            EXPECT_EQ(header.color, Color(128, 0, 0));
            EXPECT_EQ(footer.page_index, page);
            EXPECT_EQ(footer.rect, (Gfx::FloatRect { left[page], 300 - bottom[page], 352, bottom[page] }));
            EXPECT_EQ(footer.text, footers[page]);
            EXPECT_EQ(footer.horizontal_alignment, Web::PrintMarginAlignment::End);

            unsigned long output_size = byte_count;
            EXPECT_EQ(uncompress(pixels.data(), &output_size, snapshot->data<u8>() + offset, page_sizes[page]), Z_OK);
            EXPECT_EQ(output_size, byte_count);
            auto pixel = [&](float x, float y) {
                auto pixel_x = static_cast<size_t>(x * Web::print_pixels_per_css_pixel);
                auto pixel_y = static_cast<size_t>(y * Web::print_pixels_per_css_pixel);
                auto index = (pixel_y * size.width() + pixel_x) * 4;
                return print_preview_pixel_on_white(pixels.bytes().slice(index, 4));
            };
            EXPECT_EQ(pixel(left[page] - 2, top[page] + 2), Color(Color::White));
            EXPECT_EQ(pixel(left[page] + 2, top[page] - 2), Color(Color::White));
            EXPECT_EQ(pixel(left[page] + 2, top[page] + 2), page == 3 ? Color(Color::White) : Color(0, 128, 0));
            offset += page_sizes[page];
        }
    };
    view->run_javascript("print()"_string);
    loop.spin_until([&] { return received_preview; });
}

TEST_CASE(print_reflows_explicitly_separated_pages_and_applies_margin_box_properties)
{
    Test::HeadlessTestEnvironment environment { "TestPrintPageReflow"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 800, 600 });

    auto& loop = Core::EventLoop::current();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    loop.spin_until([&] { return loaded; });

    loaded = false;
    view->load_html(R"HTML(<!doctype html>
        <style>
        body { margin: 0 }
        section { height: 120px; width: 100vw; background: lime }
        section + section { break-before: page; background: blue }
        @page {
            size: 400px 240px;
            margin: 24px;
            color: red;
            font-size: 20px;
            @top-left {
                content: open-quote "A" close-quote;
                writing-mode: vertical-rl;
                text-orientation: upright;
                block-size: 100px;
                max-block-size: 50px;
                inline-size: 13px;
                margin: auto;
                padding: 2px;
                border: solid 1.3px;
                background: yellow;
            }
        }
        @page :left { size: 440px 250px; margin-left: 100px }
        </style>
        <section></section><section></section>
        <script>window.print = () => {};</script>
    )HTML"sv);
    loop.spin_until([&] { return loaded; });

    bool received = false;
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> sizes, Vector<Gfx::FloatSize> paper_sizes, Vector<Web::PrintMarginBox> boxes, Optional<Gfx::ShareableBitmap>, Function<void(bool)> complete) {
        EXPECT_EQ(paper_sizes.size(), sizes.size());
        received = true;
        complete(false);
        EXPECT_EQ(sizes.size(), 2u);
        EXPECT_EQ(boxes.size(), 2u);
        if (!snapshot.has_value() || sizes.size() != 2 || paper_sizes.size() != 2 || boxes.size() != 2)
            return;

        EXPECT_EQ(boxes[0].font_size, 20.f);
        EXPECT_EQ(boxes[0].color, Color::Red);
        EXPECT_EQ(boxes[0].text, "“A”"_utf16);
        EXPECT_EQ(boxes[0].rect, (Gfx::FloatRect { 24, 2.5, 56, 19 }));
        EXPECT_EQ(Web::print_margin_paint_rect(boxes[0]), (Gfx::FloatRect { 24, 3, 56, 19 }));
        // Two shapes meeting on a half pixel must agree on ownership of that pixel.
        constexpr auto scale = Web::print_pixels_per_css_pixel;
        auto edge = Web::snap_print_rect(Gfx::FloatRect { 0, 0, 100, 100 }.scaled(scale));
        auto next = Web::snap_print_rect(Gfx::FloatRect { 0, 100, 100, 30 }.scaled(scale));
        EXPECT_EQ(edge.bottom(), 313.f);
        EXPECT_EQ(next.top(), edge.bottom());
        EXPECT_EQ(boxes[0].border_widths[0], 1.f);
        EXPECT_EQ(boxes[0].text_insets[0], 3.f);
        EXPECT_EQ(boxes[0].writing_mode, Web::PrintWritingMode::VerticalRightToLeft);
        EXPECT_EQ(boxes[0].text_orientation, Web::PrintTextOrientation::Upright);
        EXPECT_EQ(boxes[1].rect.x(), 100.f);

        EXPECT_EQ(paper_sizes[0], (Gfx::FloatSize { 400, 240 }));
        EXPECT_EQ(paper_sizes[1], (Gfx::FloatSize { 440, 250 }));
        if (paper_sizes[0] != Gfx::FloatSize { 400, 240 } || paper_sizes[1] != Gfx::FloatSize { 440, 250 })
            return;
        size_t page_offset = 0;
        for (size_t page = 0; page < sizes.size(); ++page) {
            auto size = Web::print_bitmap_size(paper_sizes[page]);
            auto byte_count = static_cast<size_t>(size.width()) * size.height() * 4;
            auto bitmap = MUST(ByteBuffer::create_uninitialized(byte_count));
            unsigned long output_size = byte_count;
            EXPECT_EQ(uncompress(bitmap.data(), &output_size, snapshot->data<u8>() + page_offset, sizes[page]), Z_OK);
            EXPECT_EQ(output_size, byte_count);
            auto pixel_at = [&](int css_x, int css_y) {
                auto x = static_cast<size_t>(css_x * Web::print_pixels_per_css_pixel);
                auto y = static_cast<size_t>(css_y * Web::print_pixels_per_css_pixel);
                auto offset = (y * size.width() + x) * 4;
                return print_preview_pixel_on_white(bitmap.bytes().slice(offset, 4));
            };
            EXPECT_EQ(pixel_at(page == 0 ? 330 : 410, 40), page == 0 ? Color::Green : Color::Blue);
            EXPECT_EQ(pixel_at(page == 0 ? 20 : 95, 40), Color::White);
            page_offset += sizes[page];
        }
    };
    view->print_page();
    loop.spin_until([&] { return received; });
}

TEST_CASE(print_reflows_natural_and_named_pages)
{
    Test::HeadlessTestEnvironment environment { "TestPrintNamedPages"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 800, 600 });
    auto& loop = Core::EventLoop::current();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    loop.spin_until([&] { return loaded; });

    loaded = false;
    view->load_html(R"HTML(<!doctype html>
        <style>
        @page {
            size: 400px 240px;
            margin: 20px;
            @top-left { content: "body " counter(page) "/" counter(pages) }
        }
        @page chapter {
            margin-left: 80px;
            @top-left { content: "chapter " counter(page) "/" counter(pages) }
        }
        @page chapter:left { margin-left: 120px; margin-bottom: 60px }
        @page :first { margin-left: 40px }
        @page appendix {
            margin-left: 60px;
            @top-left { content: "appendix " counter(page) "/" counter(pages) }
        }
        body { margin: 0 }
        section { page: chapter; width: 100vw; height: 100vh; background: red }
        section + section { background: blue; height: 50vh }
        footer { background: lime; height: 20px }
        aside { page: appendix; height: 300px; background: yellow }
        </style>
        <section></section><section></section><footer></footer><aside></aside>
    )HTML"sv);
    loop.spin_until([&] { return loaded; });

    bool received = false;
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> sizes, Vector<Gfx::FloatSize> paper_sizes, Vector<Web::PrintMarginBox> boxes, Optional<Gfx::ShareableBitmap>, Function<void(bool)> complete) {
        EXPECT_EQ(paper_sizes.size(), sizes.size());
        received = true;
        complete(false);
        EXPECT_EQ(sizes.size(), 5u);
        EXPECT_EQ(boxes.size(), 5u);
        if (!snapshot.has_value() || sizes.size() != 5 || paper_sizes.size() != 5 || boxes.size() != 5)
            return;
        EXPECT_EQ(boxes[0].text, "chapter 1/5"_utf16);
        EXPECT_EQ(boxes[1].text, "chapter 2/5"_utf16);
        EXPECT_EQ(boxes[2].text, "body 3/5"_utf16);
        EXPECT_EQ(boxes[3].text, "appendix 4/5"_utf16);
        EXPECT_EQ(boxes[4].text, "appendix 5/5"_utf16);
        auto size = Web::print_bitmap_size(paper_sizes.first());
        auto pixels = MUST(ByteBuffer::create_uninitialized(static_cast<size_t>(size.width()) * size.height() * 4));
        size_t offset = 0;
        constexpr Array left { 80, 120, 20, 60, 60 };
        constexpr Array bottom { 220, 100, 40, 220, 120 };
        constexpr Array colors { Color::Red, Color::Blue, Color::Green, Color::Yellow, Color::Yellow };
        for (size_t i = 0; i < sizes.size(); ++i) {
            EXPECT_EQ(boxes[i].rect.left(), left[i]);
            unsigned long length = pixels.size();
            EXPECT_EQ(uncompress(pixels.data(), &length, snapshot->data<u8>() + offset, sizes[i]), Z_OK);
            offset += sizes[i];
            auto pixel = [&](int x, int y) {
                auto index = (static_cast<size_t>(y * Web::print_pixels_per_css_pixel) * size.width() + static_cast<size_t>(x * Web::print_pixels_per_css_pixel)) * 4;
                return print_preview_pixel_on_white(pixels.bytes().slice(index, 4));
            };
            EXPECT_EQ(pixel(left[i] - 2, 25), Color::White);
            EXPECT_EQ(pixel(left[i] + 2, 25), colors[i]);
            EXPECT_EQ(pixel(375, bottom[i] - 2), colors[i]);
            EXPECT_EQ(pixel(375, bottom[i] + 2), Color::White);
        }
    };
    view->run_javascript("print()"_string);
    loop.spin_until([&] { return received; });
}

TEST_CASE(print_preview_keeps_the_document_transparent_for_margin_box_stacking)
{
    Test::HeadlessTestEnvironment environment { "TestPrintMarginStacking"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 800, 600 });

    auto& loop = Core::EventLoop::current();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    loop.spin_until([&] { return loaded; });

    loaded = false;
    view->load_html(R"HTML(<!doctype html>
        <style>
        @page {
            size: 200px;
            margin: 40px;
            @top-right-corner { content: ""; z-index: -1; background: cyan }
            @bottom-right-corner { content: ""; z-index: 1; background: yellow }
            @top-left-corner { content: ""; z-index: -1; background: red }
        }
        body { margin: 0 }
        div { width: 40px; height: 40px; background: white }
        </style>
        <div></div>
    )HTML"sv);
    loop.spin_until([&] { return loaded; });

    bool received = false;
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> sizes, Vector<Gfx::FloatSize> paper_sizes, Vector<Web::PrintMarginBox> boxes, Optional<Gfx::ShareableBitmap>, Function<void(bool)> complete) {
        received = true;
        complete(false);
        EXPECT(snapshot.has_value());
        EXPECT_EQ(sizes.size(), 1u);
        EXPECT_EQ(paper_sizes.size(), 1u);
        EXPECT_EQ(boxes.size(), 3u);
        if (!snapshot.has_value() || sizes.size() != 1 || paper_sizes.size() != 1 || boxes.size() != 3)
            return;

        EXPECT_EQ(boxes[0].background, Color::Red);
        EXPECT_EQ(boxes[1].background, Color(0, 255, 255));
        EXPECT_EQ(boxes[2].background, Color::Yellow);
        EXPECT_EQ(boxes[0].z_index, -1);
        EXPECT_EQ(boxes[1].z_index, -1);
        EXPECT_EQ(boxes[2].z_index, 1);

        auto bitmap_size = Web::print_bitmap_size(paper_sizes.first());
        auto byte_count = static_cast<size_t>(bitmap_size.width()) * bitmap_size.height() * 4;
        auto bitmap = MUST(ByteBuffer::create_uninitialized(byte_count));
        unsigned long output_size = byte_count;
        EXPECT_EQ(uncompress(bitmap.data(), &output_size, snapshot->data<u8>(), sizes.first()), Z_OK);
        EXPECT_EQ(output_size, byte_count);
        auto alpha_at = [&](int css_x, int css_y) {
            auto x = static_cast<size_t>(css_x * Web::print_pixels_per_css_pixel);
            auto y = static_cast<size_t>(css_y * Web::print_pixels_per_css_pixel);
            return bitmap[(y * bitmap_size.width() + x) * 4 + 3];
        };
        EXPECT_EQ(alpha_at(50, 50), 255);
        EXPECT_EQ(alpha_at(90, 50), 0);
    };
    view->run_javascript("print()"_string);
    loop.spin_until([&] { return received; });
}

TEST_CASE(print_preview_loads_images_referenced_only_in_margin_boxes)
{
    Test::HeadlessTestEnvironment environment { "TestPrintMarginImages"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 800, 600 });

    auto& loop = Core::EventLoop::current();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    loop.spin_until([&] { return loaded; });

    loaded = false;
    view->load_html(R"HTML(<!doctype html>
        <style>
        @page {
            size: 200px;
            margin: 40px;
            @top-center {
                content: "";
                background-image: url(data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAADCAYAAAC56t6BAAAAFklEQVR4nGNk+M/wn4GBgYGJAQrgDAAwPAIEhlbRNwAAAABJRU5ErkJggg==);
            }
            @bottom-left {
                content: "A " url(data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAADCAYAAAC56t6BAAAAFklEQVR4nGNk+M/wn4GBgYGJAQrgDAAwPAIEhlbRNwAAAABJRU5ErkJggg==) " B";
            }
        }
        </style>
        <p>Print images</p>
    )HTML"sv);
    loop.spin_until([&] { return loaded; });

    bool received = false;
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32>, Vector<Gfx::FloatSize>, Vector<Web::PrintMarginBox> boxes, Optional<Gfx::ShareableBitmap>, Function<void(bool)> complete) {
        received = true;
        complete(false);
        EXPECT(snapshot.has_value());
        EXPECT_EQ(boxes.size(), 2u);
        if (boxes.size() != 2)
            return;

        EXPECT(boxes[0].background_image.has_value());
        if (auto const& background = boxes[0].background_image; background.has_value()) {
            EXPECT_EQ(background->area, (Gfx::FloatRect { 40, 0, 120, 40 }));
            EXPECT_EQ(background->tile.size(), (Gfx::FloatSize { 2, 3 }));
            EXPECT(background->repeat_x && background->repeat_y);
        }
        EXPECT_EQ(boxes[1].text, "A \ufffc B"_utf16);
        EXPECT_EQ(boxes[1].inline_images.size(), 1u);
        if (!boxes[1].inline_images.is_empty()) {
            EXPECT_EQ(boxes[1].inline_images.first().text_offset, 2u);
            EXPECT_EQ(boxes[1].inline_images.first().size, (Gfx::FloatSize { 2, 3 }));
        }
    };
    view->run_javascript("print()"_string);
    loop.spin_until([&] { return received; });
}
