/*
 * Copyright (c) 2026 matsushibadenki and the RIP-Server contributors.
 *
 * SPDX-License-Identifier: MIT
 */

#include <AK/Math.h>
#include <UI/Qt/PrintSheetPlacement.h>

namespace Ladybird {

PrintSheetPlacement::Geometry PrintSheetPlacement::geometry(QSize source) const
{
    auto paper_pixels = Web::print_bitmap_size(paper);
    QSize sheet { paper_pixels.width(), paper_pixels.height() };
    if (source.isEmpty() || sheet.isEmpty())
        return {};
    auto rotated = quarter_turns % 2 == 0 ? source : source.transposed();
    double factor = 1;
    if (scale == Scale::Fit)
        factor = min(static_cast<double>(sheet.width()) / rotated.width(), static_cast<double>(sheet.height()) / rotated.height());
    else if (scale == Scale::Custom)
        factor = percent / 100.0;

    auto round_pixel = [](double value) { return static_cast<int>(floor(value + 0.5)); };
    QSize image_size { max(1, round_pixel(rotated.width() * factor)), max(1, round_pixel(rotated.height() * factor)) };
    constexpr double microns_per_inch = 25'400;
    auto x = round_pixel((sheet.width() - image_size.width()) * alignment.x() / 2.0)
        + round_pixel(offset_microns.x() * Web::print_resolution / microns_per_inch);
    auto y = round_pixel((sheet.height() - image_size.height()) * alignment.y() / 2.0)
        + round_pixel(offset_microns.y() * Web::print_resolution / microns_per_inch);

    QTransform transform;
    transform.translate(x, y);
    transform.scale(static_cast<double>(image_size.width()) / rotated.width(), static_cast<double>(image_size.height()) / rotated.height());
    if (quarter_turns == 1)
        transform.translate(source.height(), 0);
    else if (quarter_turns == 2)
        transform.translate(source.width(), source.height());
    else if (quarter_turns == 3)
        transform.translate(0, source.width());
    transform.rotate(quarter_turns * 90);
    return { sheet, { QPoint(x, y), image_size }, transform };
}

}
