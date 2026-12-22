/*
 * Copyright (c) 2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/JsonObject.h>
#include <LibCore/File.h>
#include <LibCore/Promise.h>
#include <LibWebView/BookmarkArchive.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BookmarkStore.h>
#include <UI/Qt/Bookmarks.h>
#include <UI/Qt/BookmarksPage.h>
#include <UI/Qt/StringUtils.h>

#include <QFile>
#include <QFileDialog>
#include <QLocale>
#include <QPointer>
#include <QStandardPaths>

namespace Ladybird {

static Vector<String> item_ids(JsonObject const& object)
{
    Vector<String> ids;
    if (auto array = object.get_array("ids"sv); array.has_value()) {
        array->for_each([&](JsonValue const& id) {
            if (id.is_string())
                ids.append(id.as_string());
        });
    }
    return ids;
}

BookmarksPage::BookmarksPage(u64 web_ui_id)
    : WebUIPage(web_ui_id)
    , BookmarkStoreObserver(Application::bookmark_store())
{
}

void BookmarksPage::received_message(String const& name, JsonValue const& data)
{
    if (name == "loadBookmarks"sv)
        load_bookmarks();
    else if (name == "moveItems"sv)
        move_items(data);
    else if (name == "deleteItems"sv)
        delete_items(data);
    else if (name == "newFolder"sv)
        new_folder(data);
    else if (name == "chooseBookmarkFile"sv)
        choose_bookmark_file();
    else if (name == "showContextMenu"sv)
        show_context_menu(data);
    else if (name == "importBookmarks"sv)
        import_bookmarks(data);
    else if (name == "exportBookmarks"sv)
        export_bookmarks(data);
    else
        warnln("Received message from about:bookmarks for unrecognized interface: {}", name);
}

void BookmarksPage::bookmarks_changed()
{
    load_bookmarks();
}

void BookmarksPage::load_bookmarks()
{
    auto items = Application::bookmark_store().serialize_items([](String const& favicon_hash) {
        return Application::bookmark_store().favicon_png(favicon_hash);
    });
    send_message("loadBookmarks"_string, move(items));
}

void BookmarksPage::move_items(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto const& object = data.as_object();

    auto index = object.get_integer<size_t>("index"sv);
    if (!index.has_value())
        return;

    auto target_folder_id = object.get_string("targetFolderId"sv);
    Application::bookmark_store().move_items(item_ids(object), target_folder_id, *index);
}

void BookmarksPage::delete_items(JsonValue const& data)
{
    if (data.is_object())
        Application::bookmark_store().remove_items(item_ids(data.as_object()));
}

void BookmarksPage::new_folder(JsonValue const& data)
{
    Optional<String> target_folder_id;
    if (data.is_object()) {
        if (auto folder_id = data.as_object().get_string("targetFolderId"sv); folder_id.has_value())
            target_folder_id = *folder_id;
    }

    Application::the().display_add_bookmark_folder_dialog({}, target_folder_id)->when_resolved([](Application::BookmarkDialogResult result) {
        auto& folder = result.data.get<BookmarkItem::Folder>();
        Application::bookmark_store().add_folder(move(folder.title), result.target_folder_id);
    });
}

void BookmarksPage::choose_bookmark_file()
{
    auto language = QLocale::system().language();
    auto title = language == QLocale::Japanese ? QStringLiteral("ブックマークを読み込む")
        : language == QLocale::Chinese        ? QStringLiteral("导入书签")
                                              : QStringLiteral("Import Bookmarks");
    auto* dialog = new QFileDialog(Application::the().active_window_if_any(), title, QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(QFileDialog::ExistingFile);
    dialog->setNameFilter("Bookmark Files (*.html *.htm *.zip)");

    QObject::connect(dialog, &QDialog::finished, [page = make_weak_ptr(), dialog = QPointer { dialog }](auto result) {
        if (result != QDialog::Accepted || !page || !dialog || dialog->selectedFiles().isEmpty())
            return;

        auto const path = dialog->selectedFiles().constFirst();
        bool const is_zip = path.endsWith(".zip", Qt::CaseInsensitive);
        bool const is_html = path.endsWith(".html", Qt::CaseInsensitive) || path.endsWith(".htm", Qt::CaseInsensitive);
        constexpr qint64 max_html_bytes = 16 * 1024 * 1024;
        constexpr qint64 max_zip_bytes = 32 * 1024 * 1024;
        auto const limit = is_zip ? max_zip_bytes : max_html_bytes;
        QFile file(path);
        if ((!is_zip && !is_html) || !file.open(QIODevice::ReadOnly)) {
            page->send_message("bookmarkImportError"_string, {});
            return;
        }
        auto bytes = file.read(limit + 1);
        if (bytes.isEmpty() || bytes.size() > limit || file.error() != QFileDevice::NoError) {
            page->send_message("bookmarkImportError"_string, {});
            return;
        }
        if (is_zip) {
            auto html = WebView::read_safari_bookmark_archive({ reinterpret_cast<u8 const*>(bytes.constData()), static_cast<size_t>(bytes.size()) });
            if (html.is_error()) {
                page->send_message("bookmarkImportError"_string, {});
                return;
            }
            page->send_message("previewBookmarkImport"_string, html.release_value());
        } else {
            page->send_message("previewBookmarkImport"_string, String::from_utf8_with_replacement_character({ bytes.constData(), static_cast<size_t>(bytes.size()) }));
        }
    });
    dialog->open();
}

void BookmarksPage::import_bookmarks(JsonValue const& data)
{
    if (!data.is_array())
        return;

    auto count = Application::bookmark_store().import_items(data.as_array());
    send_message("bookmarkImportComplete"_string, static_cast<u64>(count));
}

void BookmarksPage::export_bookmarks(JsonValue const& data)
{
    if (!data.is_string())
        return;

    auto* dialog = new QFileDialog(nullptr, "Select save location", QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setAcceptMode(QFileDialog::AcceptSave);
    dialog->selectFile("bookmarks.html");

    QObject::connect(dialog, &QDialog::finished, [bookmarks = data.as_string(), dialog = QPointer { dialog }](auto result) {
        if (result != QDialog::Accepted || !dialog || dialog->selectedFiles().isEmpty())
            return;

        auto destination = ak_byte_string_from_qstring(dialog->selectedFiles().first());
        auto file = Core::File::open(destination, Core::File::OpenMode::Write);
        if (file.is_error()) {
            Application::the().display_error_dialog(MUST(String::formatted("Unable to export bookmarks: {}", file.error())));
            return;
        }

        if (auto result = file.value()->write_until_depleted(bookmarks.bytes()); result.is_error())
            Application::the().display_error_dialog(MUST(String::formatted("Unable to export bookmarks: {}", result.error())));
    });
    dialog->open();
}

void BookmarksPage::show_context_menu(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto const& object = data.as_object();

    auto client_x = object.get_integer<i32>("clientX"sv);
    auto client_y = object.get_integer<i32>("clientY"sv);
    if (!client_x.has_value() || !client_y.has_value())
        return;

    if (auto ids = item_ids(object); !ids.is_empty()) {
        // The page has these items selected, and asks the user about them with dialogs of its own.
        auto ask_page = [weak_this = make_weak_ptr()](String message) {
            return [weak_this, message = move(message)] {
                if (weak_this)
                    weak_this->send_message(message, {});
            };
        };
        Application::the().show_bookmark_context_menu_for_items({ *client_x, *client_y }, ids, ask_page("moveSelectedItems"_string), ask_page("deleteSelectedItems"_string));
    } else if (auto id = object.get_string("id"sv); id.has_value()) {
        auto item = Application::bookmark_store().find_item_by_id(*id);
        auto target_folder_id = object.get_string("targetFolderId"sv);
        auto parent_folder_id = object.get_string("parentFolderId"sv);

        Application::the().show_bookmark_context_menu({ *client_x, *client_y }, item, target_folder_id, parent_folder_id);
    } else {
        // NB: Empty space shows the menu for the folder being shown.
        auto target_folder_id = object.get_string("targetFolderId"sv);
        Application::the().show_bookmark_context_menu({ *client_x, *client_y }, {}, target_folder_id, {});
    }
}

}
