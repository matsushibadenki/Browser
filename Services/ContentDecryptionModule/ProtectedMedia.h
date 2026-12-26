/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "ModuleConfig.h"
#include "OutputProtection.h"
#include <AK/NonnullOwnPtr.h>
#include <AK/RefPtr.h>
#include <LibIPC/Connection.h>
#include <content_decryption_module.h>

namespace ContentDecryptionModule {

using Cdm = cdm::BUILD_ENTRYPOINT(ContentDecryptionModule, LADYBIRD_WIDEVINE_INTERFACE_VERSION);

// Only an explicit synthetic sink can be supplied today. A production sink must implement the
// provider-approved output contract before CDM decode can be enabled.
using FixtureOutputReceived = void (*)(Cdm*, u8 stream);

NonnullRefPtr<IPC::ConnectionBase> attach_media_decoder(Cdm&, NonnullOwnPtr<IPC::Transport>, OutputProtection&, FixtureOutputReceived);
void detach_media_decoder(RefPtr<IPC::ConnectionBase>&);
void revoke_media_output(IPC::ConnectionBase&);
cdm::Buffer* allocate_fixture_decode_buffer(IPC::ConnectionBase&, u32 capacity);

}
