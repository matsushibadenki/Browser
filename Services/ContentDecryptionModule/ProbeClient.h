/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "ProbeProtocol.h"
#include <AK/Error.h>

namespace ContentDecryptionModule {

// Developer diagnostic. It does not change the EME capabilities of the browser.
ErrorOr<ProbeStatus> probe_widevine();

}
