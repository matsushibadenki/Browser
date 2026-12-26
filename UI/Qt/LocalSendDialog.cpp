/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/LocalSendDialog.h>
#include <UI/Qt/LocalSendService.h>

#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <algorithm>

namespace Ladybird {

static QString s_settings_file;

void set_local_send_settings_directory(QString const& directory)
{
    s_settings_file = QDir(directory).filePath(QStringLiteral("LocalSend.ini"));
}

static QString default_directory()
{
    return QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
}

static void message(QWidget* parent, QString text)
{
    auto* notice = new QMessageBox(QMessageBox::Information, QObject::tr("LocalSend"), std::move(text), QMessageBox::Ok, parent);
    notice->setTextFormat(Qt::PlainText);
    notice->setAttribute(Qt::WA_DeleteOnClose);
    notice->open();
}

static LocalSendService& service()
{
    static auto* sharing = [] {
        auto* instance = new LocalSendService(qApp);
        instance->set_review([](auto offer, auto complete) {
            auto* box = new QMessageBox(QMessageBox::Question, QObject::tr("LocalSend"),
                QObject::tr("Accept a transfer from %1?").arg(offer.sender.simplified())
                    + QStringLiteral("\n\n")
                    + (offer.text.isEmpty() ? offer.files.join(u'\n') : offer.text.left(300)),
                QMessageBox::Yes | QMessageBox::No, QApplication::activeWindow());
            box->setTextFormat(Qt::PlainText);
            box->setDefaultButton(QMessageBox::No);
            box->setAttribute(Qt::WA_DeleteOnClose);
            QObject::connect(box, &QDialog::finished, box, [complete = std::move(complete)](int result) { complete(result == QMessageBox::Yes); });
            QTimer::singleShot(55'000, box, [box] { box->done(QMessageBox::No); });
            box->open();
        });
        QObject::connect(instance, &LocalSendService::received, instance, [](auto offer) {
            message(QApplication::activeWindow(),
                offer.text.isEmpty() ? QObject::tr("Received %1").arg(offer.files.join(QStringLiteral(", "))) : offer.text);
        });
        return instance;
    }();
    return *sharing;
}

static bool start_with_preferences(bool receive)
{
    QSettings settings(s_settings_file, QSettings::IniFormat);
    return service().start(settings.value(QStringLiteral("LocalSend/name"), QStringLiteral("Browser")).toString(),
        settings.value(QStringLiteral("LocalSend/directory"), default_directory()).toString(), receive);
}

void show_local_send_settings(QWidget* parent)
{
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QObject::tr("LocalSend Settings"));
    auto* layout = new QFormLayout(dialog);
    QSettings settings(s_settings_file, QSettings::IniFormat);
    auto* name = new QLineEdit(settings.value(QStringLiteral("LocalSend/name"), QStringLiteral("Browser")).toString(), dialog);
    name->setMaxLength(64);
    auto* directory = new QLineEdit(settings.value(QStringLiteral("LocalSend/directory"), default_directory()).toString(), dialog);
    directory->setReadOnly(true);
    auto* choose = new QPushButton(QObject::tr("Choose Folder…"), dialog);
    auto* save_to = new QHBoxLayout;
    save_to->addWidget(directory);
    save_to->addWidget(choose);
    auto* receiving = new QCheckBox(QObject::tr("Receive in This Session"), dialog);
    receiving->setChecked(service().receiving());
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
    layout->addRow(QObject::tr("Visible Name"), name);
    layout->addRow(QObject::tr("Save Files To"), save_to);
    layout->addRow(receiving);
    layout->addRow(buttons);
    QObject::connect(choose, &QPushButton::clicked, dialog, [dialog, directory] {
        auto folder = QFileDialog::getExistingDirectory(dialog, QObject::tr("Save Files To"), directory->text());
        if (!folder.isEmpty())
            directory->setText(folder);
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [=] {
        if (name->text().trimmed().isEmpty()) {
            name->setFocus();
            return;
        }
        if (receiving->isChecked() && !service().start(name->text(), directory->text(), true)) {
            message(dialog, QObject::tr("LocalSend could not start."));
            return;
        }
        if (!receiving->isChecked())
            service().stop();
        QSettings preferences(s_settings_file, QSettings::IniFormat);
        preferences.setValue(QStringLiteral("LocalSend/name"), name->text().trimmed());
        preferences.setValue(QStringLiteral("LocalSend/directory"), directory->text());
        dialog->accept();
    });
    dialog->open();
}

void show_local_send_peers(QWidget* parent)
{
    if (!service().active() && !start_with_preferences(false))
        return message(parent, QObject::tr("LocalSend could not start."));
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QObject::tr("LocalSend"));
    dialog->resize(420, 280);
    auto* layout = new QVBoxLayout(dialog);
    auto* users = new QListWidget(dialog);
    users->setViewMode(QListView::IconMode);
    users->setMovement(QListView::Static);
    users->setResizeMode(QListView::Adjust);
    users->setGridSize(QSize(126, 52));
    users->setWordWrap(true);
    users->setAccessibleName(QObject::tr("Nearby Users"));
    layout->addWidget(users);
    auto refresh = [users] {
        users->clear();
        auto peers = service().peers();
        std::sort(peers.begin(), peers.end(), [](auto const& a, auto const& b) { return a.name.localeAwareCompare(b.name) < 0; });
        for (auto const& peer : peers) {
            auto* row = new QListWidgetItem(peer.name, users);
            row->setTextAlignment(Qt::AlignCenter);
            row->setData(Qt::UserRole, peer.fingerprint);
        }
    };
    QObject::connect(&service(), &LocalSendService::peers_changed, dialog, refresh);
    refresh();
    auto* discovery = new QTimer(dialog);
    discovery->setInterval(12'000);
    QObject::connect(discovery, &QTimer::timeout, dialog, [] { service().discover(); });
    discovery->start();
    service().discover();
    auto choose_recipient = [dialog](QListWidgetItem* item) {
        if (!item)
            return;
        auto id = item->data(Qt::UserRole).toByteArray();
        for (auto const& peer : service().peers()) {
            if (peer.fingerprint != id)
                continue;
            QMessageBox choice(QMessageBox::Question, peer.name, QObject::tr("What would you like to send?"),
                QMessageBox::Cancel, dialog);
            choice.setTextFormat(Qt::PlainText);
            auto* file = choice.addButton(QObject::tr("File…"), QMessageBox::ActionRole);
            auto* text = choice.addButton(QObject::tr("Text…"), QMessageBox::ActionRole);
            choice.exec();
            auto finished = [parent = QPointer<QWidget>(dialog)](bool ok) {
                if (parent)
                    message(parent, ok ? QObject::tr("Transfer completed.") : QObject::tr("Transfer failed or was declined."));
            };
            if (choice.clickedButton() == file) {
                auto path = QFileDialog::getOpenFileName(dialog, QObject::tr("File…"));
                if (!path.isEmpty())
                    service().send_file(peer, path, finished);
            } else if (choice.clickedButton() == text) {
                bool accepted;
                auto value = QInputDialog::getMultiLineText(dialog, peer.name, QObject::tr("Text…"), {}, &accepted);
                if (accepted && !value.isEmpty())
                    service().send_text(peer, value, finished);
            }
            return;
        }
    };
    QObject::connect(users, &QListWidget::itemClicked, dialog, choose_recipient);
    auto* keyboard_choose = new QShortcut(QKeySequence(Qt::Key_Return), users);
    keyboard_choose->setContext(Qt::WidgetShortcut);
    QObject::connect(keyboard_choose, &QShortcut::activated, dialog, [users, choose_recipient] {
        choose_recipient(users->currentItem());
    });
    QObject::connect(dialog, &QDialog::finished, dialog, [] {
        if (!service().receiving())
            service().stop();
    });
    dialog->open();
}

void LocalSendSettingsPage::received_message(String const& name, JsonValue const&)
{
    if (name == "openLocalSendSettings"sv && !m_private && consume_user_activation())
        show_local_send_settings(QApplication::activeWindow());
}

}
