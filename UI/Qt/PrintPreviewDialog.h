/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/Vector.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibGfx/Size.h>
#include <LibWebCommon/Page/PrintSnapshot.h>
#include <UI/Qt/PrintSheetPlacement.h>

#include <QDialog>
#include <QImage>
#include <QPageLayout>

namespace Ladybird {

class PrintPreviewDialog final : public QDialog {
public:
    PrintPreviewDialog(Core::AnonymousBuffer, Vector<u32> page_sizes, Vector<Gfx::FloatSize> paper_sizes, Vector<Web::PrintMarginBox> margin_boxes, QWidget* parent);

private:
    enum class ExportFormat {
        PDF,
        SVG,
        JPEG,
        PNG,
    };

    void choose_export_path(ExportFormat, int first_page, int last_page);
    bool save_pdf(QString const& path, int first_page, int last_page) const;
    bool save_svg(QString const& path, int page_index) const;
    bool save_image(QString const& path, int page_index, ExportFormat) const;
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
};

}
