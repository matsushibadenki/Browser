/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/JsonValue.h>
#include <LibCore/Resource.h>
#include <LibWebCommon/Loader/InterfaceLocale.h>

namespace Web {

static constexpr Array supported_locales { "en"sv, "ja"sv, "zh-CN"sv };

bool is_interface_language_setting(StringView setting)
{
    return setting == "system"sv || supported_locales.contains_slow(setting);
}

StringView resolve_interface_locale(StringView setting, ReadonlySpan<String> platform_languages)
{
    for (auto supported : supported_locales) {
        if (supported == setting)
            return supported;
    }

    for (auto const& locale : platform_languages) {
        auto normalized = locale.to_ascii_lowercase();
        auto parts = normalized.bytes_as_string_view().split_view_if([](char separator) { return separator == '-' || separator == '_'; });
        if (parts.is_empty())
            continue;
        for (auto supported : supported_locales) {
            if (supported.equals_ignoring_ascii_case(normalized))
                return supported;
        }
        if (parts.first() == "zh"sv) {
            auto traditional_region = parts.contains_slow("tw"sv) || parts.contains_slow("hk"sv) || parts.contains_slow("mo"sv);
            if (parts.contains_slow("hant"sv) || (traditional_region && !parts.contains_slow("hans"sv)))
                continue;
        }
        for (auto supported : supported_locales) {
            if (supported.find_first_split_view('-') == parts.first())
                return supported;
        }
    }
    return "en"sv;
}

JsonObject load_interface_catalog(StringView locale)
{
    if (locale == "en"sv || !supported_locales.contains_slow(locale))
        return {};
    auto resource = Core::Resource::load_from_uri(ByteString::formatted("resource://ladybird/locale/{}.json", locale));
    if (resource.is_error())
        return {};
    auto catalog = JsonValue::from_string(StringView { resource.value()->data() });
    if (catalog.is_error() || !catalog.value().is_object())
        return {};
    return move(catalog.value().as_object());
}

}
