/*
 * Copyright (c) 2026 matsushibadenki and the RIP-Server contributors.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <LibGfx/Size.h>
#include <LibWebCommon/Page/PrintSnapshot.h>

#include <QPoint>
#include <QRect>
#include <QSize>
#include <QTransform>

namespace Ladybird {

// Ported from RIP-Server's crates/rip-core/src/placement.rs. Rotate first,
// then scale, align and offset on the output sheet at the print resolution.
struct PrintSheetPlacement {
    enum class Scale {
        Actual,
        Fit,
        Custom,
    };

    struct Geometry {
        QSize sheet;
        QRect image;
        QTransform from_source;
        bool clipped() const { return !QRect(QPoint(), sheet).contains(image); }
    };

    Geometry geometry(QSize source) const;

    Gfx::FloatSize paper;
    Scale scale { Scale::Actual };
    int percent { 100 };
    int quarter_turns { 0 };
    QPoint alignment { 1, 1 };
    QPoint offset_microns {};
};

}
