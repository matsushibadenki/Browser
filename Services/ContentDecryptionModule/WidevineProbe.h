/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "ProbeProtocol.h"
#include <LibCore/Forward.h>
#include <LibCore/Handle.h>
#include <LibIPC/Forward.h>

namespace ContentDecryptionModule {

ProbeStatus probe_configured_module(Core::EventLoop&);
int run_configured_session(Core::EventLoop&, NonnullOwnPtr<IPC::Transport>, Core::Handle output_route_signal);

}
