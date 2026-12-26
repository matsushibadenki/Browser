/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <UI/Qt/WebUIPage.h>

class QWidget;
class QString;

namespace Ladybird {

void set_local_send_settings_directory(QString const&);
void show_local_send_peers(QWidget*);
void show_local_send_settings(QWidget*);

class LocalSendSettingsPage final : public WebUIPage {
public:
    LocalSendSettingsPage(u64 id, bool private_page)
        : WebUIPage(id)
        , m_private(private_page)
    {
    }

    void received_message(String const& name, JsonValue const&) override;

private:
    bool m_private;
};

}
