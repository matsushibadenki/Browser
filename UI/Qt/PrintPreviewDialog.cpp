/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebCommon/Page/PrintSnapshot.h>
#include <UI/Qt/PrintPreviewDialog.h>
#include <UI/Qt/StringUtils.h>

#include <QColorSpace>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPageLayout>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <zlib.h>

namespace Ladybird {

class PrintedPageView final : public QWidget {
public:
    explicit PrintedPageView(Gfx::FloatSize paper_size, QWidget* parent)
        : QWidget(parent)
        , m_paper_size(paper_size.width(), paper_size.height())
    {
        setAccessibleName(translate_browser_message("Printed page"sv));
        setMinimumSize(210, 260);
    }

    void set_page(QImage page)
    {
        m_page = AK::move(page);
        m_preview = {};
        update();
    }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().color(QPalette::Mid));
        if (m_page.isNull())
            return;

        auto bounds = rect().adjusted(16, 16, -16, -16);
        auto size = m_paper_size.scaled(bounds.size(), Qt::KeepAspectRatio);
        QRectF paper(QPointF(), size);
        paper.moveCenter(bounds.center());
        painter.fillRect(paper.translated(2, 3), QColor(0, 0, 0, 50));
        painter.fillRect(paper, Qt::white);

        auto preview_size = (paper.size() * devicePixelRatioF()).toSize();

        // Area downsampling preserves thin rules and fine text at fit-to-page sizes.
        if (preview_size.width() < m_page.width() && preview_size.height() < m_page.height()) {
            if (m_preview.size() != preview_size)
                m_preview = m_page.scaled(preview_size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        } else {
            m_preview = {};
        }
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(paper, m_preview.isNull() ? m_page : m_preview);
    }

    QSizeF m_paper_size;
    QImage m_page;
    QImage m_preview;
};

PrintPreviewDialog::PrintPreviewDialog(Core::AnonymousBuffer snapshot, Vector<u32> page_sizes, Gfx::FloatSize paper_size, Vector<Web::PrintMarginBox> margin_boxes, QWidget* parent)
    : QDialog(parent)
    , m_snapshot(AK::move(snapshot))
    , m_page_sizes(AK::move(page_sizes))
    , m_paper_size(paper_size)
    , m_margin_boxes(AK::move(margin_boxes))
{
    setWindowTitle(translate_browser_message("Print Preview"sv));
    setWindowModality(Qt::WindowModal);
    setAttribute(Qt::WA_DeleteOnClose);

    auto* layout = new QVBoxLayout(this);
    auto* navigation = new QHBoxLayout;
    auto* previous = new QToolButton(this);
    auto* next = new QToolButton(this);
    previous->setArrowType(Qt::LeftArrow);
    next->setArrowType(Qt::RightArrow);
    previous->setAccessibleName(translate_browser_message("Previous page"sv));
    next->setAccessibleName(translate_browser_message("Next page"sv));
    previous->setToolTip(previous->accessibleName());
    next->setToolTip(next->accessibleName());
    auto* page = new QSpinBox(this);
    page->setAccessibleName(translate_browser_message("Page"sv));
    page->setRange(1, static_cast<int>(m_page_sizes.size()));
    page->setSuffix(translate_browser_message(" of %1"sv).arg(m_page_sizes.size()));
    navigation->addStretch();
    navigation->addWidget(previous);
    navigation->addWidget(page);
    navigation->addWidget(next);
    navigation->addStretch();
    auto* zoom = new QComboBox(this);
    zoom->setAccessibleName(translate_browser_message("Zoom"sv));
    zoom->addItem(translate_browser_message("Fit page"sv), 0);
    zoom->addItem(QStringLiteral("100%"), 1);
    zoom->addItem(QStringLiteral("200%"), 2);
    navigation->addWidget(zoom);
    layout->addLayout(navigation);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    m_page_view = new PrintedPageView(m_paper_size, scroll);
    scroll->setWidget(m_page_view);
    layout->addWidget(scroll, 1);

    auto* buttons = new QDialogButtonBox(this);
    auto* save = buttons->addButton(translate_browser_message("Save as PDF…"sv), QDialogButtonBox::AcceptRole);
    auto* cancel = buttons->addButton(translate_browser_message("Cancel"sv), QDialogButtonBox::RejectRole);
    layout->addWidget(buttons);

    size_t offset = 0;
    for (auto size : m_page_sizes) {
        m_page_offsets.append(offset);
        offset += size;
    }

    auto update_page = [this, previous, next, page, save](int number) {
        previous->setEnabled(number > page->minimum());
        next->setEnabled(number < page->maximum());
        auto image = read_page(number - 1);
        save->setEnabled(!image.isNull());
        m_page_view->set_page(AK::move(image));
    };
    connect(zoom, &QComboBox::currentIndexChanged, this, [this, zoom] {
        auto scale = zoom->currentData().toInt();
        if (scale == 0) {
            m_page_view->setMinimumSize(210, 260);
            return;
        }
        // At 100%, one inch of paper occupies 96 logical pixels.
        m_page_view->setMinimumSize(qRound(m_paper_size.width() * scale) + 32, qRound(m_paper_size.height() * scale) + 32);
    });
    connect(page, &QSpinBox::valueChanged, this, update_page);
    connect(previous, &QToolButton::clicked, page, &QSpinBox::stepDown);
    connect(next, &QToolButton::clicked, page, &QSpinBox::stepUp);
    connect(save, &QPushButton::clicked, this, &PrintPreviewDialog::choose_pdf_path);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    save->setDefault(true);
    update_page(1);
    auto available = screen()->availableGeometry().size();
    resize(qMin(720, available.width()), qMin(860, available.height() - 64));
}

QImage PrintPreviewDialog::read_page(int index) const
{
    auto size = m_page_sizes[index];
    if (size == 0)
        return {};

    // Print snapshots are tightly packed 32-bit BGRx pages. Decode into a fixed-size destination.
    auto bitmap_size = Web::print_bitmap_size(m_paper_size);
    QImage image(bitmap_size.width(), bitmap_size.height(), QImage::Format_RGB32);
    if (image.isNull())
        return {};
    unsigned long result_size = image.sizeInBytes();
    auto* source = m_snapshot.data<u8>() + m_page_offsets[index];
    if (uncompress(image.bits(), &result_size, source, size) != Z_OK || result_size != static_cast<unsigned long>(image.sizeInBytes()))
        return {};
    image.setColorSpace(QColorSpace::SRgb);

    // Paint the same sheet at the same resolution for the preview and the exported PDF.
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    auto to_qcolor = [](Color color) { return QColor(color.red(), color.green(), color.blue(), color.alpha()); };
    for (auto const& box : m_margin_boxes) {
        if (box.page_index != static_cast<u32>(index))
            continue;
        auto rect = box.rect.scaled(Web::print_pixels_per_css_pixel);
        QRectF bounds(rect.x(), rect.y(), rect.width(), rect.height());
        painter.setClipRect(bounds);
        if (box.background.alpha())
            painter.fillRect(bounds, to_qcolor(box.background));
        if (box.text.is_empty())
            continue;

        QFont font(box.font_family.is_empty() ? QStringLiteral("serif") : qstring_from_utf16_string(box.font_family));
        font.setPixelSize(max(1, qRound(box.font_size * Web::print_pixels_per_css_pixel)));
        font.setWeight(static_cast<QFont::Weight>(box.font_weight));
        font.setItalic(box.italic);
        painter.setFont(font);
        painter.setPen(to_qcolor(box.color));
        auto horizontal_alignment = box.horizontal_alignment == Web::PrintMarginAlignment::Start ? Qt::AlignLeft
            : box.horizontal_alignment == Web::PrintMarginAlignment::End                         ? Qt::AlignRight
                                                                                                 : Qt::AlignHCenter;
        auto vertical_alignment = box.vertical_alignment == Web::PrintMarginAlignment::Start ? Qt::AlignTop
            : box.vertical_alignment == Web::PrintMarginAlignment::End                       ? Qt::AlignBottom
                                                                                             : Qt::AlignVCenter;
        painter.drawText(bounds, horizontal_alignment | vertical_alignment | Qt::TextWordWrap, qstring_from_utf16_string(box.text));
    }
    painter.end();
    return image;
}

void PrintPreviewDialog::choose_pdf_path()
{
    auto* file_dialog = new QFileDialog(this, translate_browser_message("Save as PDF…"sv));
    file_dialog->setAttribute(Qt::WA_DeleteOnClose);
    file_dialog->setAcceptMode(QFileDialog::AcceptSave);
    file_dialog->setNameFilter(translate_browser_message("PDF files"sv) + QStringLiteral(" (*.pdf)"));
    file_dialog->setDefaultSuffix(QStringLiteral("pdf"));
    file_dialog->selectFile(translate_browser_message("Printed document"sv) + QStringLiteral(".pdf"));
    connect(file_dialog, &QFileDialog::fileSelected, this, [this](QString const& path) {
        if (save_pdf(path)) {
            accept();
            return;
        }
        QMessageBox::warning(this, windowTitle(), translate_browser_message("The PDF could not be saved."sv));
    });
    file_dialog->open();
}

bool PrintPreviewDialog::save_pdf(QString const& path) const
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;

    {
        QPdfWriter writer(&file);
        writer.setResolution(Web::print_resolution);
        constexpr auto css_pixel_to_point = 72.f / Web::css_pixels_per_inch;
        auto points = QSizeF(m_paper_size.width() * css_pixel_to_point, m_paper_size.height() * css_pixel_to_point);
        QPageSize page_size { points, QPageSize::Point, {}, QPageSize::ExactMatch };
        QPageLayout layout { page_size, QPageLayout::Portrait, {}, QPageLayout::Point };
        layout.setMode(QPageLayout::FullPageMode);
        if (!writer.setPageLayout(layout))
            return false;

        QPainter painter;
        if (!painter.begin(&writer))
            return false;
        painter.setRenderHint(QPainter::LosslessImageRendering);

        auto printable_size = writer.pageLayout().paintRectPixels(Web::print_resolution).size();
        for (size_t index = 0; index < m_page_sizes.size(); ++index) {
            auto page = read_page(static_cast<int>(index));
            if (page.isNull() || (index > 0 && !writer.newPage()))
                return false;
            painter.drawImage(QRect(QPoint(), printable_size), page);
        }
        if (!painter.end())
            return false;
    }

    return file.commit();
}

}
