/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/Span.h>
#include <AK/String.h>
#include <LibWebView/Export.h>

namespace WebView {

WEBVIEW_API ErrorOr<String> read_safari_bookmark_archive(ReadonlyBytes);

}
