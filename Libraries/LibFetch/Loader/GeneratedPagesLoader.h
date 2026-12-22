/*
 * Copyright (c) 2023, Bastiaan van der Plaat <bastiaan.v.d.plaat@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/String.h>
#include <LibFetch/Export.h>
#include <LibURL/Forward.h>

namespace Web {

enum class MentionCertificateSetting : u8 {
    No,
    SelfSigned,
    Invalid,
    Both,
};

// The browser and each WebContent process set this once at startup, before loading documents.
FETCH_API void set_generated_pages_locale(StringView);
FETCH_API ErrorOr<String> load_error_page(URL::URL const&, StringView error_message, MentionCertificateSetting, bool is_certificate_error);
FETCH_API ErrorOr<String> load_file_directory_page(URL::URL const&);

}
