/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/BookmarkArchive.h>
#include <RustFFI.h>

namespace WebView {

ErrorOr<String> read_safari_bookmark_archive(ReadonlyBytes bytes)
{
    String html;
    if (!FFI::web_view_read_bookmark_archive({ bytes.data(), bytes.size() }, &html, [](void* output, FFI::FfiBytes text) {
            *static_cast<String*>(output) = String::from_utf8_with_replacement_character({ reinterpret_cast<char const*>(text.data), text.length });
        }))
        return Error::from_string_literal("Invalid bookmark archive");
    return html;
}

}
