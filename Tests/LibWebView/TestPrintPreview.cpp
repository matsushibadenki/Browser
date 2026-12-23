/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "HeadlessTest.h"
#include <AK/Array.h>
#include <AK/LexicalPath.h>
#include <LibCore/EventLoop.h>
#include <LibGfx/Color.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibWebCommon/Page/PrintSnapshot.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>

#include <zlib.h>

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
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> page_sizes, Gfx::FloatSize paper_size, Vector<Web::PrintMarginBox>, Function<void(bool)> on_answer) {
        ++previews;
        complete_preview = move(on_answer);
        EXPECT(snapshot.has_value());
        EXPECT_EQ(page_sizes.size(), 2u);
        if (!snapshot.has_value() || page_sizes.size() != 2)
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
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> page_sizes, Gfx::FloatSize paper_size, Vector<Web::PrintMarginBox>, Function<void(bool)> complete) {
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
                return Color(pixels[index + 2], pixels[index + 1], pixels[index]);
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
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> page_sizes, Gfx::FloatSize paper_size, Vector<Web::PrintMarginBox>, Function<void(bool)> complete) {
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
    view->on_request_print_preview = [&](Optional<Core::AnonymousBuffer> snapshot, Vector<u32> page_sizes, Gfx::FloatSize paper_size, Vector<Web::PrintMarginBox> boxes, Function<void(bool)> complete) {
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
                return Color(pixels[index + 2], pixels[index + 1], pixels[index]);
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
