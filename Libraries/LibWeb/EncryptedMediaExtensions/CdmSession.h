/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <LibIPC/Forward.h>
#include <LibWeb/Export.h>

namespace Web::DOM {

class Document;

}

namespace Web::EncryptedMediaExtensions {

void sync_video_rect(DOM::Document const&);

using CdmTransportFactory = Function<ErrorOr<NonnullOwnPtr<IPC::Transport>>()>;
WEB_API void set_cdm_session_test_transport_factory(CdmTransportFactory);

}
