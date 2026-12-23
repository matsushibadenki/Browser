/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebCommon/Page/PrintSnapshot.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/PrintPreviewDialog.h>
#include <UI/Qt/StringUtils.h>

#include <QAbstractListModel>
#include <QBuffer>
#include <QCache>
#include <QCheckBox>
#include <QColorSpace>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImageWriter>
#include <QLabel>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QPageLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QVBoxLayout>
#include <QXmlStreamWriter>

#if !defined(AK_OS_MACOS)
#    include <QPageRanges>
#    include <QPrintDialog>
#    include <QPrinter>
#    include <QSharedPointer>
#endif

#include <zlib.h>

namespace Ladybird {

class PrintPageList final : public QAbstractListModel {
public:
    PrintPageList(int page_count, QObject* parent)
        : QAbstractListModel(parent)
        , m_page_count(page_count)
    {
    }

    virtual int rowCount(QModelIndex const& parent) const override { return parent.isValid() ? 0 : m_page_count; }

    virtual QVariant data(QModelIndex const& index, int role) const override
    {
        if (!index.isValid() || index.row() >= m_page_count || (role != Qt::DisplayRole && role != Qt::AccessibleTextRole))
            return {};
        return translate_browser_message("Page %1 of %2"sv).arg(index.row() + 1).arg(m_page_count);
    }

private:
    int m_page_count { 0 };
};

class PrintPageThumbnail final : public QStyledItemDelegate {
public:
    PrintPageThumbnail(QListView& view, Function<Gfx::FloatSize(int)> paper, Function<QImage(int)> load_page)
        : QStyledItemDelegate(&view)
        , m_view(view)
        , m_paper(move(paper))
        , m_load_page(move(load_page))
    {
    }

    void invalidate_pages()
    {
        m_cache.clear();
        m_view.doItemsLayout();
        m_view.viewport()->update();
    }

    virtual QSize sizeHint(QStyleOptionViewItem const&, QModelIndex const& index) const override
    {
        auto width = max(96, m_view.viewport()->width() - 28);
        auto paper = m_paper(index.row());
        auto height = clamp(qRound(width * paper.height() / paper.width()), 64, 520);
        return { width + 28, height + 46 };
    }

    virtual void paint(QPainter* painter, QStyleOptionViewItem const& option, QModelIndex const& index) const override
    {
        painter->save();
        auto card = option.rect.adjusted(10, 6, -10, -4);
        bool selected = option.state.testFlag(QStyle::State_Selected);
        auto highlight = option.palette.color(QPalette::Highlight);
        if (selected) {
            auto tint = highlight;
            tint.setAlpha(30);
            painter->fillRect(card, tint);
        }

        auto available = card.adjusted(5, 4, -5, -29);
        auto size = m_paper(index.row());
        auto paper_size = QSizeF(size.width(), size.height()).scaled(available.size(), Qt::KeepAspectRatio);
        QRectF paper { QPointF(), paper_size };
        paper.moveCenter(available.center());
        painter->fillRect(paper.translated(1, 2), QColor(0, 0, 0, 45));
        painter->fillRect(paper, Qt::white);
        auto* thumbnail = m_cache.object(index.row());
        if (!thumbnail) {
            auto page = m_load_page(index.row());
            auto image = page.scaled(900, 1100, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            if (!image.isNull()) {
                m_cache.insert(index.row(), new QImage(move(image)));
                thumbnail = m_cache.object(index.row());
            }
        }
        if (thumbnail) {
            painter->setRenderHint(QPainter::SmoothPixmapTransform);
            painter->drawImage(paper, *thumbnail);
        }
        painter->setPen(selected ? highlight : option.palette.color(QPalette::Text));
        if (selected)
            painter->drawRect(paper);
        painter->drawText(QRect(card.left(), card.bottom() - 25, card.width(), 25), Qt::AlignCenter, index.data().toString());
        painter->restore();
    }

private:
    QListView& m_view;
    Function<Gfx::FloatSize(int)> m_paper;
    Function<QImage(int)> m_load_page;
    mutable QCache<int, QImage> m_cache { 12 };
};

class ContinuousPrintPreview final : public QScrollArea {
public:
    ContinuousPrintPreview(Gfx::ShareableBitmap bitmap, QWidget* parent)
        : QScrollArea(parent)
        , m_bitmap(AK::move(bitmap))
        , m_image(new QLabel)
    {
        setAccessibleName(translate_browser_message("Full-page image"sv));
        setMinimumWidth(180);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        setWidget(m_image);
    }

    virtual void resizeEvent(QResizeEvent* event) override
    {
        QScrollArea::resizeEvent(event);
        auto source = image_borrowing_bitmap(*m_bitmap.bitmap());
        auto width = min(source.width(), max(1, maximumViewportSize().width() - style()->pixelMetric(QStyle::PM_ScrollBarExtent) - 12));
        m_image->setPixmap(QPixmap::fromImage(source.scaledToWidth(width, Qt::SmoothTransformation)));
        m_image->adjustSize();
    }

private:
    Gfx::ShareableBitmap m_bitmap;
    QLabel* m_image;
};

PrintPreviewDialog::PrintPreviewDialog(Core::AnonymousBuffer snapshot, Vector<u32> page_sizes, Vector<Gfx::FloatSize> paper_sizes, Vector<Web::PrintMarginBox> margin_boxes, Optional<Gfx::ShareableBitmap> continuous_image, QWidget* parent)
    : QDialog(parent)
    , m_snapshot(AK::move(snapshot))
    , m_page_sizes(AK::move(page_sizes))
    , m_paper_sizes(AK::move(paper_sizes))
    , m_margin_boxes(AK::move(margin_boxes))
    , m_continuous_image(AK::move(continuous_image))
{
    setWindowTitle(translate_browser_message("Print Preview"sv));
    setWindowModality(Qt::WindowModal);
    setAttribute(Qt::WA_DeleteOnClose);

    size_t offset = 0;
    for (auto size : m_page_sizes) {
        m_page_offsets.append(offset);
        offset += size;
    }

    auto* layout = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    auto* pages = new QListView(this);
    pages->setAccessibleName(translate_browser_message("Printed pages"sv));
    pages->setResizeMode(QListView::Adjust);
    pages->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    pages->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pages->setMinimumWidth(180);
    auto page_count = static_cast<int>(m_page_sizes.size());
    auto* model = new PrintPageList(page_count, pages);
    pages->setModel(model);
    auto* thumbnails = new PrintPageThumbnail(*pages, [this](int index) { return placement_for(index).paper; }, [this](int index) { return place_page(read_page(index), index); });
    pages->setItemDelegate(thumbnails);
    pages->setCurrentIndex(model->index(0, 0));
    body->addWidget(pages, 5);
    ContinuousPrintPreview* continuous_preview = nullptr;
    if (m_continuous_image.has_value()) {
        continuous_preview = new ContinuousPrintPreview(*m_continuous_image, this);
        continuous_preview->hide();
        body->addWidget(continuous_preview, 5);
    }

    auto* settings_scroll = new QScrollArea(this);
    settings_scroll->setFrameShape(QFrame::NoFrame);
    settings_scroll->setWidgetResizable(true);
    settings_scroll->setMinimumWidth(310);
    auto* settings = new QWidget(settings_scroll);
    auto* settings_layout = new QVBoxLayout(settings);
    settings_layout->setContentsMargins(6, 0, 6, 0);
    auto* output_group = new QGroupBox(translate_browser_message("Output"sv), settings);
    auto* output = new QFormLayout(output_group);
    auto* ignore_page_breaks = new QCheckBox(translate_browser_message("Ignore page breaks"sv), output_group);
    ignore_page_breaks->setVisible(continuous_preview != nullptr);
    ignore_page_breaks->setEnabled(page_count != 0);
    output->addRow(ignore_page_breaks);
    auto* scope = new QComboBox(output_group);
    scope->addItem(translate_browser_message("All pages"sv));
    scope->addItem(translate_browser_message("Current page"sv));
    scope->addItem(translate_browser_message("Page range"sv));
    output->addRow(translate_browser_message("Pages"sv), scope);

    auto* range = new QWidget(output_group);
    auto* range_layout = new QHBoxLayout(range);
    range_layout->setContentsMargins(0, 0, 0, 0);
    auto* first = new QSpinBox(range);
    auto* last = new QSpinBox(range);
    first->setAccessibleName(translate_browser_message("First page"sv));
    last->setAccessibleName(translate_browser_message("Last page"sv));
    first->setRange(1, max(1, page_count));
    last->setRange(1, max(1, page_count));
    last->setValue(max(1, page_count));
    range_layout->addWidget(first);
    range_layout->addWidget(new QLabel(QStringLiteral("–"), range));
    range_layout->addWidget(last);
    output->setWidget(output->rowCount(), QFormLayout::FieldRole, range);
    range->setVisible(false);
    connect(scope, &QComboBox::currentIndexChanged, range, [range](int mode) { range->setVisible(mode == 2); });
    connect(first, &QSpinBox::valueChanged, last, &QSpinBox::setMinimum);
    connect(last, &QSpinBox::valueChanged, first, &QSpinBox::setMaximum);

    auto* paper = new QComboBox(output_group);
    paper->addItem(translate_browser_message("Document size"sv));
    paper->addItem(QStringLiteral("A4"));
    paper->addItem(translate_browser_message("US Letter"sv));
    output->addRow(translate_browser_message("Paper size"sv), paper);
    auto* orientation = new QComboBox(output_group);
    orientation->addItem(translate_browser_message("Automatic"sv));
    orientation->addItem(translate_browser_message("Portrait"sv));
    orientation->addItem(translate_browser_message("Landscape"sv));
    output->addRow(translate_browser_message("Orientation"sv), orientation);
    settings_layout->addWidget(output_group);

    auto* placement_group = new QGroupBox(translate_browser_message("Page placement"sv), settings);
    auto* placement = new QFormLayout(placement_group);
    auto* scale_controls = new QWidget(placement_group);
    auto* scale_layout = new QHBoxLayout(scale_controls);
    scale_layout->setContentsMargins(0, 0, 0, 0);
    auto* scale_mode = new QComboBox(scale_controls);
    scale_mode->setAccessibleName(translate_browser_message("Page scale"sv));
    scale_mode->addItem(translate_browser_message("Actual size"sv), to_underlying(PrintSheetPlacement::Scale::Actual));
    scale_mode->addItem(translate_browser_message("Fit to paper"sv), to_underlying(PrintSheetPlacement::Scale::Fit));
    scale_mode->addItem(translate_browser_message("Custom scale"sv), to_underlying(PrintSheetPlacement::Scale::Custom));
    auto* scale = new QSpinBox(scale_controls);
    scale->setAccessibleName(translate_browser_message("Custom scale"sv));
    scale->setRange(1, 400);
    scale->setValue(100);
    scale->setSuffix(QStringLiteral("%"));
    scale->setEnabled(false);
    scale_layout->addWidget(scale_mode, 1);
    scale_layout->addWidget(scale);
    placement->addRow(translate_browser_message("Page scale"sv), scale_controls);

    auto* rotation = new QComboBox(placement_group);
    for (auto degrees : { 0, 90, 180, 270 })
        rotation->addItem(QStringLiteral("%1°").arg(degrees));
    placement->addRow(translate_browser_message("Page rotation"sv), rotation);
    auto* alignment = new QComboBox(placement_group);
    for (auto label : { "Top left"sv, "Top center"sv, "Top right"sv, "Center left"sv, "Center"sv, "Center right"sv, "Bottom left"sv, "Bottom center"sv, "Bottom right"sv })
        alignment->addItem(translate_browser_message(label));
    alignment->setCurrentIndex(4);
    placement->addRow(translate_browser_message("Page alignment"sv), alignment);

    auto create_offset = [&](StringView label) {
        auto* control = new QDoubleSpinBox(placement_group);
        control->setDecimals(1);
        control->setRange(-1000, 1000);
        control->setSuffix(QStringLiteral(" mm"));
        placement->addRow(translate_browser_message(label), control);
        return control;
    };
    auto* offset_x = create_offset("Horizontal offset"sv);
    auto* offset_y = create_offset("Vertical offset"sv);
    auto* clipped = new QLabel(translate_browser_message("Page content is clipped"sv), placement_group);
    clipped->setWordWrap(true);
    placement->addRow(clipped);

    // Share a label column across both sections using the translated text widths.
    Vector<QLabel*, 8> labels;
    int label_width = 0;
    for (auto* form : { output, placement }) {
        form->setFormAlignment(Qt::AlignLeading | Qt::AlignTop);
        form->setHorizontalSpacing(8);
        for (int row = 0; row < form->rowCount(); ++row) {
            auto* item = form->itemAt(row, QFormLayout::LabelRole);
            if (auto* label = item ? qobject_cast<QLabel*>(item->widget()) : nullptr) {
                label_width = max(label_width, label->sizeHint().width());
                labels.append(label);
            }
        }
    }
    for (auto* label : labels) {
        label->setMinimumWidth(label_width);
        label->setAlignment(Qt::AlignTrailing | Qt::AlignVCenter);
    }

    auto update_placement = [this, paper, orientation, scale_mode, scale, rotation, alignment, offset_x, offset_y, clipped, thumbnails] {
        m_paper_override.clear();
        if (paper->currentIndex() == 1)
            m_paper_override = Web::default_print_paper;
        else if (paper->currentIndex() == 2)
            m_paper_override = Gfx::FloatSize { 8.5f * Web::css_pixels_per_inch, 11.f * Web::css_pixels_per_inch };
        m_automatic_orientation = orientation->currentIndex() == 0;
        m_orientation = orientation->currentIndex() == 2 ? QPageLayout::Landscape : QPageLayout::Portrait;

        m_placement.scale = static_cast<PrintSheetPlacement::Scale>(scale_mode->currentData().toInt());
        scale->setEnabled(m_placement.scale == PrintSheetPlacement::Scale::Custom);
        m_placement.percent = scale->value();
        m_placement.quarter_turns = rotation->currentIndex();
        m_placement.alignment = { alignment->currentIndex() % 3, alignment->currentIndex() / 3 };
        m_placement.offset_microns = { qRound(offset_x->value() * 1000), qRound(offset_y->value() * 1000) };
        bool content_is_clipped = false;
        for (size_t index = 0; index < m_paper_sizes.size() && !content_is_clipped; ++index) {
            auto source = Web::print_bitmap_size(m_paper_sizes[index]);
            content_is_clipped = placement_for(index).geometry(QSize(source.width(), source.height())).clipped();
        }
        clipped->setVisible(content_is_clipped);
        thumbnails->invalidate_pages();
    };
    for (auto* selection : { paper, orientation, scale_mode, rotation, alignment })
        connect(selection, &QComboBox::currentIndexChanged, this, update_placement);
    connect(scale, &QSpinBox::valueChanged, this, update_placement);
    connect(offset_x, &QDoubleSpinBox::valueChanged, this, update_placement);
    connect(offset_y, &QDoubleSpinBox::valueChanged, this, update_placement);
    settings_layout->addWidget(placement_group);
    settings_layout->addStretch();
    settings_scroll->setWidget(settings);
    body->addWidget(settings_scroll, 6);
    layout->addLayout(body, 1);

    auto* footer = new QHBoxLayout;
    auto* export_image = new QPushButton(translate_browser_message("Save current page as image"sv), this);
    auto* image_formats = new QMenu(export_image);
    auto add_image_format = [&](QString const& label, ExportFormat format) {
        auto* action = image_formats->addAction(label);
        connect(action, &QAction::triggered, this, [this, pages, ignore_page_breaks, format] {
            auto index = pages->currentIndex().row();
            choose_export_path(format, ignore_page_breaks->isChecked() ? Optional<int> {} : Optional<int> { index }, index);
        });
    };
    add_image_format(QStringLiteral("SVG…"), ExportFormat::SVG);
    add_image_format(QStringLiteral("JPEG…"), ExportFormat::JPEG);
    add_image_format(QStringLiteral("PNG…"), ExportFormat::PNG);
    export_image->setMenu(image_formats);
    footer->addWidget(export_image);
    auto* buttons = new QDialogButtonBox(this);
    auto* save_pdf = buttons->addButton(translate_browser_message("Save as PDF…"sv), QDialogButtonBox::AcceptRole);
    auto* print = buttons->addButton(translate_browser_message("Print…"sv), QDialogButtonBox::AcceptRole);
    auto* cancel = buttons->addButton(translate_browser_message("Cancel"sv), QDialogButtonBox::RejectRole);
    footer->addWidget(buttons, 1);
    layout->addLayout(footer);
    auto selected_pages = [pages, scope, first, last, page_count] {
        if (scope->currentIndex() == 1) {
            auto index = pages->currentIndex().row();
            return QPair { index, index };
        }
        if (scope->currentIndex() == 2)
            return QPair { first->value() - 1, last->value() - 1 };
        return QPair { 0, page_count - 1 };
    };
    connect(save_pdf, &QPushButton::clicked, this, [this, selected_pages] {
        auto [first_page, last_page] = selected_pages();
        choose_export_path(ExportFormat::PDF, first_page, last_page);
    });
    connect(print, &QPushButton::clicked, this, [this, selected_pages] {
        auto [first_page, last_page] = selected_pages();
        open_print_dialog(first_page, last_page);
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    auto update_output_mode = [pages, continuous_preview, scope, range, paper, orientation, placement_group, export_image, save_pdf, print](bool image_only) {
        pages->setVisible(!image_only);
        if (continuous_preview)
            continuous_preview->setVisible(image_only);
        scope->setEnabled(!image_only);
        range->setEnabled(!image_only);
        paper->setEnabled(!image_only);
        orientation->setEnabled(!image_only);
        placement_group->setEnabled(!image_only);
        export_image->setText(translate_browser_message(image_only ? "Save full page as image"sv : "Save current page as image"sv));
        save_pdf->setEnabled(!image_only);
        print->setEnabled(!image_only);
    };
    connect(ignore_page_breaks, &QCheckBox::toggled, this, update_output_mode);
    if (page_count == 0)
        ignore_page_breaks->setChecked(true);
    print->setDefault(true);
    update_placement();
    auto available = screen()->availableGeometry().size();
    resize(qMin(840, available.width() - 24), qMin(780, available.height() - 40));
}

QImage PrintPreviewDialog::read_page(int index) const
{
    auto size = m_page_sizes[index];
    if (size == 0)
        return {};

    // Keep the document raster transparent until the margin boxes and paper are composed.
    auto bitmap_size = Web::print_bitmap_size(m_paper_sizes[index]);
    QImage document(bitmap_size.width(), bitmap_size.height(), QImage::Format_ARGB32_Premultiplied);
    if (document.isNull())
        return {};
    unsigned long result_size = document.sizeInBytes();
    auto* source = m_snapshot.data<u8>() + m_page_offsets[index];
    if (uncompress(document.bits(), &result_size, source, size) != Z_OK || result_size != static_cast<unsigned long>(document.sizeInBytes()))
        return {};

    // Paint the same sheet at the same resolution for preview and export.
    auto is_on_page = [index](auto const& box) { return box.page_index == static_cast<u32>(index); };
    auto has_lower_boxes = any_of(m_margin_boxes, [&](auto const& box) {
        return is_on_page(box) && box.paints_before_document_content();
    });
    QImage image = has_lower_boxes ? QImage(document.size(), QImage::Format_RGB32) : AK::move(document);
    if (image.isNull())
        return {};
    image.setColorSpace(QColorSpace::SRgb);
    if (has_lower_boxes)
        image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    auto to_qcolor = [](Color color) { return QColor(color.red(), color.green(), color.blue(), color.alpha()); };
    auto paint_box = [&](Web::PrintMarginBox const& box) {
        constexpr auto scale = Web::print_pixels_per_css_pixel;
        auto raster_rect = [](Gfx::FloatRect rect, Color color) {
            auto scaled = rect.scaled(scale);
            return color.alpha() == 255 ? Web::snap_print_rect(scaled) : scaled;
        };
        auto qt_rect = [](Gfx::FloatRect rect) { return QRectF(rect.x(), rect.y(), rect.width(), rect.height()); };
        auto bounds = Web::print_margin_paint_rect(box);
        if (box.background.alpha())
            painter.fillRect(qt_rect(raster_rect(bounds, box.background)), to_qcolor(box.background));
        if (auto const& background = box.background_image; background.has_value()) {
            auto bitmap = background->frame.bitmap_sharing_pixels();
            auto texture = image_borrowing_bitmap(*bitmap);
            QBrush brush;
            brush.setTextureImage(texture);
            auto tile = background->tile.scaled(scale);
            QTransform transform;
            transform.translate(tile.x(), tile.y());
            transform.scale(tile.width() / texture.width(), tile.height() / texture.height());
            brush.setTransform(transform);
            auto clip = Web::snap_print_rect(background->area.scaled(scale));
            if (!background->repeat_x)
                clip.intersect({ tile.x(), clip.y(), tile.width(), clip.height() });
            if (!background->repeat_y)
                clip.intersect({ clip.x(), tile.y(), clip.width(), tile.height() });
            painter.fillRect(qt_rect(clip), brush);
        }
        auto const& widths = box.border_widths;
        auto const& colors = box.border_colors;
        if (widths[0] > 0 && widths[1] > 0 && widths[2] > 0 && widths[3] > 0
            && colors[0] == colors[1] && colors[0] == colors[2] && colors[0] == colors[3]) {
            Gfx::FloatRect inner { bounds.x() + widths[3], bounds.y() + widths[0],
                bounds.width() - widths[1] - widths[3], bounds.height() - widths[0] - widths[2] };
            auto outer_rect = raster_rect(bounds, colors[0]);
            auto inner_rect = raster_rect(inner, colors[0]);
            if (!inner.is_empty() && !outer_rect.contains(inner_rect)) {
                outer_rect = bounds.scaled(scale);
                inner_rect = inner.scaled(scale);
            }
            QPainterPath ring;
            ring.setFillRule(Qt::OddEvenFill);
            ring.addRect(qt_rect(outer_rect));
            if (!inner.is_empty())
                ring.addRect(qt_rect(inner_rect));
            painter.fillPath(ring, to_qcolor(colors[0]));
        } else {
            auto borders = Web::print_margin_border_rects(box);
            for (size_t side = 0; side < borders.size(); ++side) {
                if (!borders[side].is_empty())
                    painter.fillRect(qt_rect(raster_rect(borders[side], colors[side])), to_qcolor(colors[side]));
            }
        }
        if (box.text.is_empty())
            return;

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
        auto text_rect = Web::print_margin_text_rect(box).scaled(Web::print_pixels_per_css_pixel);
        if (box.is_vertical() || !box.inline_images.is_empty()) {
            QFontMetricsF metrics(font);
            auto advance = [&](Utf16View text) {
                return metrics.horizontalAdvance(qstring_from_utf16_string(Utf16String::from_utf16(text)));
            };
            auto measure = [&](Utf16View text) -> float {
                qreal length = 0;
                for (auto const& run : Web::print_margin_text_runs(box, text)) {
                    if (run.image)
                        length += Web::print_margin_image_inline_size(box, *run.image) * scale;
                    else
                        length += run.upright ? font.pixelSize() : advance(run.text);
                }
                return length;
            };
            auto inline_extent = box.is_vertical() ? text_rect.height() : text_rect.width();
            auto block_extent = box.is_vertical() ? text_rect.width() : text_rect.height();
            auto lines = Web::print_margin_text_lines(box, inline_extent, [&](Utf16View text) { return measure(text); });
            auto line_height = box.line_height > 0 ? box.line_height * scale : metrics.height();
            auto baseline = (line_height - metrics.height()) / 2 + metrics.ascent();
            auto align = [](Web::PrintMarginAlignment alignment) { return static_cast<qreal>(to_underlying(alignment)) / 2; };
            Vector<Web::PrintMarginLineMetrics, 4> line_metrics;
            float total_height = 0;
            for (auto line : lines) {
                auto resolved = Web::print_margin_line_metrics(box, line, line_height / scale, baseline / scale);
                resolved.height *= scale;
                resolved.baseline *= scale;
                total_height += resolved.height;
                line_metrics.append(resolved);
            }
            auto block_offset = (block_extent - total_height) * align(box.vertical_alignment);
            painter.save();
            if (box.is_vertical()) {
                painter.translate(text_rect.right(), text_rect.top());
                painter.rotate(90);
            } else {
                painter.translate(text_rect.left(), text_rect.top());
            }
            for (size_t index = 0; index < lines.size(); ++index) {
                auto const& line = line_metrics[index];
                auto x = (inline_extent - measure(lines[index])) * align(box.horizontal_alignment);
                auto y = box.writing_mode == Web::PrintWritingMode::VerticalLeftToRight ? block_extent - block_offset - line.height : block_offset;
                for (auto const& run : Web::print_margin_text_runs(box, lines[index])) {
                    if (run.image) {
                        auto bitmap = run.image->frame.bitmap_sharing_pixels();
                        auto size = run.image->size.scaled(scale);
                        painter.save();
                        painter.setRenderHint(QPainter::SmoothPixmapTransform);
                        Gfx::FloatRect rect { static_cast<float>(x), static_cast<float>(y + line.baseline - size.height()), size.width(), size.height() };
                        if (box.is_vertical()) {
                            painter.translate(x, y + line.baseline);
                            painter.rotate(-90);
                            rect = { 0, 0, size.width(), size.height() };
                        } else {
                            rect.translate_by(text_rect.location());
                            rect = Web::snap_print_rect(Web::print_margin_device_rect(rect.scaled(1.f / scale), box.border_snap_scale).scaled(scale));
                            rect.translate_by(-text_rect.location());
                        }
                        painter.drawImage(qt_rect(rect), image_borrowing_bitmap(*bitmap));
                        painter.restore();
                        x += Web::print_margin_image_inline_size(box, *run.image) * scale;
                        continue;
                    }
                    auto text = qstring_from_utf16_string(Utf16String::from_utf16(run.text));
                    if (run.upright) {
                        painter.save();
                        painter.translate(x, y + line.height / 2);
                        painter.rotate(-90);
                        painter.drawText(QPointF(-advance(run.text) / 2, line.baseline), text);
                        painter.restore();
                        x += font.pixelSize();
                    } else {
                        painter.drawText(QPointF(x, y + line.baseline), text);
                        x += advance(run.text);
                    }
                }
                block_offset += line.height;
            }
            painter.restore();
            return;
        }
        auto text = qstring_from_utf16_string(box.text);
        auto layout_text = text.replace(QChar(u'\n'), QChar::LineSeparator);
        QTextLayout layout(layout_text, font);
        QTextOption options;
        options.setWrapMode(QTextOption::WordWrap);
        options.setAlignment(horizontal_alignment);
        layout.setTextOption(options);
        qreal text_height = 0;
        layout.beginLayout();
        for (auto line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            line.setLineWidth(text_rect.width());
            auto height = box.line_height > 0 ? box.line_height * Web::print_pixels_per_css_pixel : line.height();
            line.setPosition(QPointF(0, text_height + (height - line.height()) / 2));
            text_height += height;
        }
        layout.endLayout();
        auto y = text_rect.y();
        auto spare_height = text_rect.height() - text_height;
        if (vertical_alignment == Qt::AlignVCenter)
            y += spare_height / 2;
        else if (vertical_alignment == Qt::AlignBottom)
            y += spare_height;
        layout.draw(&painter, QPointF(text_rect.x(), y));
    };
    if (has_lower_boxes) {
        for (auto const& box : m_margin_boxes) {
            if (is_on_page(box) && box.paints_before_document_content())
                paint_box(box);
        }
        painter.drawImage(0, 0, document);
    } else {
        painter.setCompositionMode(QPainter::CompositionMode_DestinationOver);
        painter.fillRect(image.rect(), Qt::white);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    }
    for (auto const& box : m_margin_boxes) {
        if (is_on_page(box) && !box.paints_before_document_content())
            paint_box(box);
    }
    painter.end();
    image.reinterpretAsFormat(QImage::Format_RGB32);
    return image;
}

PrintSheetPlacement PrintPreviewDialog::placement_for(int index) const
{
    auto placement = m_placement;
    placement.paper = m_paper_override.value_or(m_paper_sizes[index]);
    if (!m_automatic_orientation) {
        bool landscape = placement.paper.width() > placement.paper.height();
        if (landscape != (m_orientation == QPageLayout::Landscape))
            placement.paper = { placement.paper.height(), placement.paper.width() };
    }
    return placement;
}

QImage PrintPreviewDialog::place_page(QImage source, int index) const
{
    if (source.isNull())
        return {};
    auto geometry = placement_for(index).geometry(source.size());
    if (geometry.sheet == source.size() && geometry.from_source.isIdentity())
        return source;
    QImage sheet(geometry.sheet, QImage::Format_RGB32);
    if (sheet.isNull())
        return {};
    sheet.fill(Qt::white);
    sheet.setColorSpace(QColorSpace::SRgb);
    QPainter painter(&sheet);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setWorldTransform(geometry.from_source);
    painter.drawImage(QPoint(), source);
    painter.end();
    return sheet;
}

void PrintPreviewDialog::choose_export_path(ExportFormat format, Optional<int> first_page, int last_page)
{
    struct FormatDetails {
        StringView caption;
        StringView suffix;
        StringView filter;
        StringView error;
    };
    auto details = [format, first_page]() -> FormatDetails {
        switch (format) {
        case ExportFormat::PDF:
            return { "Save as PDF…"sv, "pdf"sv, "PDF files"sv, "The PDF could not be saved."sv };
        case ExportFormat::SVG:
            return { first_page.has_value() ? "Save current page as SVG…"sv : "Save as SVG…"sv, "svg"sv, "SVG files"sv, "The SVG could not be saved."sv };
        case ExportFormat::JPEG:
            return { first_page.has_value() ? "Save current page as JPEG…"sv : "Save as JPEG…"sv, "jpeg"sv, "JPEG files"sv, "The image could not be saved."sv };
        case ExportFormat::PNG:
            return { first_page.has_value() ? "Save current page as PNG…"sv : "Save as PNG…"sv, "png"sv, "PNG files"sv, "The image could not be saved."sv };
        }
        VERIFY_NOT_REACHED();
    }();
    auto* file_dialog = new QFileDialog(this, translate_browser_message(details.caption));
    file_dialog->setAttribute(Qt::WA_DeleteOnClose);
    file_dialog->setAcceptMode(QFileDialog::AcceptSave);
    auto suffix = qstring_from_ak_string(details.suffix);
    auto extensions = format == ExportFormat::JPEG ? QStringLiteral("*.jpeg *.jpg") : QStringLiteral("*.%1").arg(suffix);
    file_dialog->setNameFilter(QStringLiteral("%1 (%2)").arg(translate_browser_message(details.filter), extensions));
    file_dialog->setDefaultSuffix(suffix);
    auto filename = translate_browser_message("Printed document"sv);
    if (first_page.has_value() && *first_page == last_page && (format != ExportFormat::PDF || m_page_sizes.size() > 1))
        filename += QStringLiteral("-%1").arg(*first_page + 1);
    file_dialog->selectFile(filename + QStringLiteral(".") + suffix);
    connect(file_dialog, &QFileDialog::fileSelected, this, [this, format, first_page, last_page, error = details.error](QString const& path) {
        bool saved = false;
        switch (format) {
        case ExportFormat::PDF:
            saved = save_pdf(path, first_page.value(), last_page);
            break;
        case ExportFormat::SVG:
            saved = save_svg(path, first_page);
            break;
        case ExportFormat::JPEG:
        case ExportFormat::PNG:
            saved = save_image(path, first_page, format);
            break;
        }
        if (saved)
            accept();
        else
            QMessageBox::warning(this, windowTitle(), translate_browser_message(error));
    });
    file_dialog->open();
}

static QPageSize print_page_size(Gfx::FloatSize paper)
{
    constexpr auto css_pixel_to_point = 72.f / Web::css_pixels_per_inch;
    auto points = QSizeF(paper.width() * css_pixel_to_point, paper.height() * css_pixel_to_point);
    return QPageSize { points, QPageSize::Point, {}, QPageSize::ExactMatch };
}

#if !defined(AK_OS_MACOS)
void PrintPreviewDialog::open_print_dialog(int first_page, int last_page)
{
    auto printer = QSharedPointer<QPrinter>::create(QPrinter::HighResolution);
    printer->setDocName(translate_browser_message("Printed document"sv));
    auto paper = placement_for(first_page).paper;
    bool landscape = paper.width() > paper.height();
    printer->setPageSize(print_page_size(landscape ? Gfx::FloatSize { paper.height(), paper.width() } : paper));
    printer->setPageOrientation(landscape ? QPageLayout::Landscape : QPageLayout::Portrait);

    auto* dialog = new QPrintDialog(printer.data(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto page_count = static_cast<int>(m_page_sizes.size());
    dialog->setMinMax(1, page_count);
    dialog->setOption(QAbstractPrintDialog::PrintShowPageSize);
    if (first_page != 0 || last_page != page_count - 1) {
        dialog->setFromTo(first_page + 1, last_page + 1);
        dialog->setPrintRange(QAbstractPrintDialog::PageRange);
    }
    connect(dialog, &QDialog::accepted, this, [this, printer] {
        if (print_pages(*printer))
            accept();
        else
            QMessageBox::warning(this, windowTitle(), translate_browser_message("The document could not be printed."sv));
    });
    dialog->open();
}

bool PrintPreviewDialog::print_pages(QPrinter& printer) const
{
    auto page_ranges = printer.pageRanges();
    auto page_count = static_cast<int>(m_page_sizes.size());
    Vector<int> pages;
    auto last_first = printer.pageOrder() == QPrinter::LastPageFirst;
    for (int page = 0; page < page_count; ++page) {
        auto index = last_first ? page_count - 1 - page : page;
        if (page_ranges.isEmpty() || page_ranges.contains(index + 1))
            pages.append(index);
    }
    if (pages.is_empty())
        return false;

    // Paint in full-paper coordinates to retain the margins already composed into the preview.
    printer.setFullPage(true);
    int copies = printer.supportsMultipleCopies() ? 1 : qMax(1, printer.copyCount());
    bool collated = printer.collateCopies();
    if (copies > 1)
        printer.setCopyCount(1);

    QPainter painter;
    if (!painter.begin(&printer))
        return false;
    painter.setRenderHint(QPainter::LosslessImageRendering);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    auto sheet = printer.pageLayout().fullRectPixels(printer.resolution());
    bool first_sheet = true;
    for (int set = 0; set < (collated ? copies : 1); ++set) {
        for (auto index : pages) {
            auto page = place_page(read_page(index), index);
            if (page.isNull()) {
                printer.abort();
                return false;
            }
            // A printer job uses the chosen paper. Fit the composed sheet uniformly if its size differs.
            QRectF target(QPointF {}, QSizeF(page.size()).scaled(sheet.size(), Qt::KeepAspectRatio));
            target.moveCenter(QRectF(sheet).center());
            for (int copy = 0; copy < (collated ? 1 : copies); ++copy) {
                if (!first_sheet && !printer.newPage()) {
                    printer.abort();
                    return false;
                }
                first_sheet = false;
                painter.drawImage(target, page);
            }
        }
    }
    return painter.end() && printer.printerState() != QPrinter::Error;
}
#endif

bool PrintPreviewDialog::save_pdf(QString const& path, int first_page, int last_page) const
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && write_pdf(file, first_page, last_page) && file.commit();
}

bool PrintPreviewDialog::write_pdf(QIODevice& device, int first_page, int last_page) const
{
    QPdfWriter writer(&device);
    writer.setResolution(Web::print_resolution);
    auto set_paper = [&](int index) {
        QPageLayout layout { print_page_size(placement_for(index).paper), QPageLayout::Portrait, {}, QPageLayout::Point };
        layout.setMode(QPageLayout::FullPageMode);
        return writer.setPageLayout(layout);
    };
    if (!set_paper(first_page))
        return false;

    QPainter painter;
    if (!painter.begin(&writer))
        return false;
    painter.setRenderHint(QPainter::LosslessImageRendering);

    for (int index = first_page; index <= last_page; ++index) {
        auto page = place_page(read_page(index), index);
        if (page.isNull() || (index > first_page && (!set_paper(index) || !writer.newPage())))
            return false;
        auto printable_size = writer.pageLayout().paintRectPixels(Web::print_resolution).size();
        painter.drawImage(QRect(QPoint(), printable_size), page);
    }
    return painter.end();
}

bool PrintPreviewDialog::save_svg(QString const& path, Optional<int> page_index) const
{
    auto source = page_index.has_value() ? read_page(*page_index) : image_borrowing_bitmap(*m_continuous_image->bitmap());
    if (source.isNull())
        return false;
    auto sheet = source.size();
    auto width = QString::number(sheet.width());
    auto height = QString::number(sheet.height());
    QTransform matrix;
    if (page_index.has_value()) {
        auto placement = placement_for(*page_index);
        auto geometry = placement.geometry(source.size());
        sheet = geometry.sheet;
        matrix = geometry.from_source;
        width = QStringLiteral("%1mm").arg(placement.paper.width() / Web::css_pixels_per_millimeter, 0, 'f', 5);
        height = QStringLiteral("%1mm").arg(placement.paper.height() / Web::css_pixels_per_millimeter, 0, 'f', 5);
    }

    QByteArray png;
    QBuffer encoded(&png);
    if (!encoded.open(QIODevice::WriteOnly) || !source.save(&encoded, "PNG"))
        return false;

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;

    QXmlStreamWriter svg(&file);
    svg.writeStartDocument();
    svg.writeStartElement(QStringLiteral("svg"));
    svg.writeDefaultNamespace(QStringLiteral("http://www.w3.org/2000/svg"));
    svg.writeAttribute(QStringLiteral("width"), width);
    svg.writeAttribute(QStringLiteral("height"), height);
    svg.writeAttribute(QStringLiteral("viewBox"), QStringLiteral("0 0 %1 %2").arg(sheet.width()).arg(sheet.height()));
    svg.writeAttribute(QStringLiteral("overflow"), QStringLiteral("hidden"));
    svg.writeEmptyElement(QStringLiteral("rect"));
    svg.writeAttribute(QStringLiteral("width"), QStringLiteral("100%"));
    svg.writeAttribute(QStringLiteral("height"), QStringLiteral("100%"));
    svg.writeAttribute(QStringLiteral("fill"), QStringLiteral("white"));
    svg.writeEmptyElement(QStringLiteral("image"));
    svg.writeAttribute(QStringLiteral("width"), QString::number(source.width()));
    svg.writeAttribute(QStringLiteral("height"), QString::number(source.height()));
    svg.writeAttribute(QStringLiteral("transform"), QStringLiteral("matrix(%1 %2 %3 %4 %5 %6)").arg(matrix.m11(), 0, 'g', 15).arg(matrix.m12(), 0, 'g', 15).arg(matrix.m21(), 0, 'g', 15).arg(matrix.m22(), 0, 'g', 15).arg(matrix.dx(), 0, 'g', 15).arg(matrix.dy(), 0, 'g', 15));
    svg.writeAttribute(QStringLiteral("href"), QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64()));
    svg.writeEndDocument();
    return !svg.hasError() && file.commit();
}

bool PrintPreviewDialog::save_image(QString const& path, Optional<int> page_index, ExportFormat format) const
{
    auto image = page_index.has_value() ? place_page(read_page(*page_index), *page_index) : image_borrowing_bitmap(*m_continuous_image->bitmap());
    if (image.isNull())
        return false;

    constexpr auto meters_per_inch = 0.0254;
    auto dots_per_meter = qRound(Web::print_resolution / meters_per_inch);
    if (page_index.has_value()) {
        image.setDotsPerMeterX(dots_per_meter);
        image.setDotsPerMeterY(dots_per_meter);
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    {
        bool is_jpeg = format == ExportFormat::JPEG;
        QImageWriter writer(&file, is_jpeg ? "JPEG" : "PNG");
        if (is_jpeg) {
            writer.setQuality(95);
            writer.setOptimizedWrite(true);
        }
        if (!writer.write(image))
            return false;
    }
    return file.commit();
}

}
