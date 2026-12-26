/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibCore/Process.h>

namespace Ladybird {

class Application;
ErrorOr<Core::Handle> prepare_cdm_fixture_window(Application&);

}
