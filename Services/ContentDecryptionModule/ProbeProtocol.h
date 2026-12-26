/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Array.h>
#include <AK/StringView.h>
#include <AK/Types.h>

namespace ContentDecryptionModule {

constexpr auto report_handle_name = "cdm-probe-report"sv;
constexpr u8 protocol_version = 1;
constexpr int deadline_ms = 6000;

enum class ProbeStatus : u8 {
    NotConfigured,
    SandboxFailed,
    ModuleUntrusted,
    ModuleLoadFailed,
    IncompatibleModule,
    HostVerificationRequired,
    HostVerificationFailed,
    InitializationFailed,
    HostCapabilityUnavailable,
    Initialized,
};

using ProbeReply = Array<u8, 2>;

constexpr StringView probe_status_name(ProbeStatus status)
{
    switch (status) {
    case ProbeStatus::NotConfigured:
        return "not_configured"sv;
    case ProbeStatus::SandboxFailed:
        return "sandbox_failed"sv;
    case ProbeStatus::ModuleUntrusted:
        return "module_untrusted"sv;
    case ProbeStatus::ModuleLoadFailed:
        return "module_load_failed"sv;
    case ProbeStatus::IncompatibleModule:
        return "incompatible_module"sv;
    case ProbeStatus::HostVerificationRequired:
        return "host_verification_required"sv;
    case ProbeStatus::HostVerificationFailed:
        return "host_verification_failed"sv;
    case ProbeStatus::InitializationFailed:
        return "initialization_failed"sv;
    case ProbeStatus::HostCapabilityUnavailable:
        return "host_capability_unavailable"sv;
    case ProbeStatus::Initialized:
        return "initialized"sv;
    }
    VERIFY_NOT_REACHED();
}

}
