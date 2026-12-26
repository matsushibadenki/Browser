/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Types.h>

namespace ContentDecryptionModule {

constexpr size_t maximum_license_bytes = 64 * 1024;
constexpr size_t maximum_session_id_bytes = 512;
constexpr size_t maximum_key_id_bytes = 512;
constexpr size_t maximum_key_count = 64;
constexpr size_t maximum_pending_operations = 16;

enum class SessionOperation : u8 {
    GenerateRequest,
    Update,
    Close,
};

enum class SessionError : u8 {
    None,
    TypeError,
    NotSupported,
    InvalidState,
    QuotaExceeded,
};

enum class SessionEvent : u8 {
    OperationComplete,
    LicenseMessage,
    ExpirationChanged,
    Closed,
    Disconnected,
};

}
