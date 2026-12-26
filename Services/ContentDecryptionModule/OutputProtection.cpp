/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "OutputProtection.h"
#include <AK/Array.h>
#include <LibCore/System.h>

namespace ContentDecryptionModule {

#if !defined(AK_OS_MACOS)
OutputProtection::OutputProtection() = default;
OutputProtection::~OutputProtection()
{
    if (m_route_notifier)
        m_route_notifier->close();
}
void OutputProtection::flush() { }
NativeOutputBlock OutputProtection::check()
{
    return NativeOutputBlock::NoAuthorizedRoute;
}
#endif

void OutputProtection::request_native_output()
{
    if (!m_native_required) {
        m_native_required = true;
        flush();
    }
}

void OutputProtection::watch_route(Core::Handle signal, Function<void()> on_change)
{
    m_route_changed = move(on_change);
    if (!signal.is_valid())
        return;
    m_route_signal = move(signal);
    m_route_notifier = Core::Notifier::construct(Core::Notifier::Kind::Pipe, m_route_signal, Core::Notifier::Type::Read);
    m_route_notifier->on_activation = [this] { read_route_signal(); };
}

void OutputProtection::route_changed()
{
    request_native_output();
    if (m_route_changed)
        m_route_changed();
}

bool OutputProtection::may_use_fixture_sink()
{
    // A change may arrive while this thread is inside the CDM. Check again at the
    // decoder/consumer boundary, in addition to watching for changes while idle.
    read_route_signal();
    return !m_native_required;
}

void OutputProtection::read_route_signal()
{
    if (!m_route_signal.is_valid())
        return;
    Array<u8, 64> signals;
    for (;;) {
        auto received = Core::System::read(m_route_signal.fd(), signals.span());
        if (!received.is_error() && received.value() != 0) {
            route_changed();
            return;
        }
        if (received.is_error() && received.error().code() == EINTR)
            continue;
        if (received.is_error() && (received.error().code() == EAGAIN || received.error().code() == EWOULDBLOCK))
            return;
        // The Browser lost its monitoring channel. Invalidate the route on EOF and read failure.
        m_route_notifier->close();
        m_route_signal.close();
        route_changed();
        return;
    }
}

}
