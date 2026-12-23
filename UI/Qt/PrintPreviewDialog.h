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

#include <QDialog>
#include <QImage>

namespace Ladybird {

class PrintedPageView;

class PrintPreviewDialog final : public QDialog {
public:
    PrintPreviewDialog(Core::AnonymousBuffer, Vector<u32> page_sizes, Gfx::FloatSize paper_size, Vector<Web::PrintMarginBox> margin_boxes, QWidget* parent);

private:
    void choose_pdf_path();
    bool save_pdf(QString const& path) const;
    QImage read_page(int index) const;

    Core::AnonymousBuffer m_snapshot;
    Vector<u32> m_page_sizes;
    Gfx::FloatSize m_paper_size;
    Vector<Web::PrintMarginBox> m_margin_boxes;
    Vector<size_t> m_page_offsets;
    PrintedPageView* m_page_view { nullptr };
};

}
