/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <AK/Span.h>
#include <LibWebCommon/Export.h>

namespace Web {

WEBCOMMON_API bool is_interface_language_setting(StringView);
WEBCOMMON_API StringView resolve_interface_locale(StringView setting, ReadonlySpan<String> platform_languages);
WEBCOMMON_API JsonObject load_interface_catalog(StringView locale);

}
