/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Vector.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibGfx/Size.h>
#include <LibWebCommon/Page/PrintSnapshot.h>
#include <UI/Qt/PrintSheetPlacement.h>

#include <QDialog>
#include <QImage>

namespace Ladybird {

class PrintPreviewDialog final : public QDialog {
public:
    PrintPreviewDialog(Core::AnonymousBuffer, Vector<u32> page_sizes, Gfx::FloatSize paper_size, Vector<Web::PrintMarginBox> margin_boxes, QWidget* parent);

private:
    enum class ExportFormat { PDF,
        SVG };

    void choose_export_path(ExportFormat, int first_page, int last_page);
    bool save_pdf(QString const& path, int first_page, int last_page) const;
    bool save_svg(QString const& path, int page_index) const;
    QImage place_page(QImage) const;
    QImage read_page(int index) const;

    Core::AnonymousBuffer m_snapshot;
    Vector<u32> m_page_sizes;
    Gfx::FloatSize m_paper_size;
    PrintSheetPlacement m_placement;
    Vector<Web::PrintMarginBox> m_margin_boxes;
    Vector<size_t> m_page_offsets;
};

}
