/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/Vector.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibGfx/ShareableBitmap.h>
#include <LibGfx/Size.h>
#include <LibWebCommon/Page/PrintSnapshot.h>
#include <UI/Qt/PrintSheetPlacement.h>

#include <QDialog>
#include <QImage>
#include <QPageLayout>

class QIODevice;
#if !defined(AK_OS_MACOS)
class QPrinter;
#endif

namespace Ladybird {

class PrintPreviewDialog final : public QDialog {
public:
    PrintPreviewDialog(Core::AnonymousBuffer, Vector<u32> page_sizes, Vector<Gfx::FloatSize> paper_sizes, Vector<Web::PrintMarginBox> margin_boxes, Optional<Gfx::ShareableBitmap> continuous_image, QWidget* parent);

private:
    enum class ExportFormat {
        PDF,
        SVG,
        JPEG,
        PNG,
    };

    void choose_export_path(ExportFormat, Optional<int> first_page, int last_page = 0);
    void open_print_dialog(int first_page, int last_page);
#if !defined(AK_OS_MACOS)
    bool print_pages(QPrinter&) const;
#endif
    bool save_pdf(QString const& path, int first_page, int last_page) const;
    bool write_pdf(QIODevice&, int first_page, int last_page) const;
    bool save_svg(QString const& path, Optional<int> page_index) const;
    bool save_image(QString const& path, Optional<int> page_index, ExportFormat) const;
    QImage place_page(QImage, int index) const;
    PrintSheetPlacement placement_for(int index) const;
    QImage read_page(int index) const;

    Core::AnonymousBuffer m_snapshot;
    Vector<u32> m_page_sizes;
    Vector<Gfx::FloatSize> m_paper_sizes;
    Optional<Gfx::FloatSize> m_paper_override;
    QPageLayout::Orientation m_orientation { QPageLayout::Portrait };
    bool m_automatic_orientation { true };
    PrintSheetPlacement m_placement;
    Vector<Web::PrintMarginBox> m_margin_boxes;
    Vector<size_t> m_page_offsets;
    Optional<Gfx::ShareableBitmap> m_continuous_image;
};

}
