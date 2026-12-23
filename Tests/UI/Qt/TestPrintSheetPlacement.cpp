/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <UI/Qt/PrintSheetPlacement.h>

TEST_CASE(print_sheet_turns_clockwise_then_fits)
{
    Ladybird::PrintSheetPlacement placement {
        .paper = { 32, 48 },
        .scale = Ladybird::PrintSheetPlacement::Scale::Fit,
        .quarter_turns = 1,
    };
    auto geometry = placement.geometry({ 60, 40 });
    EXPECT_EQ(geometry.sheet, (QSize { 100, 150 }));
    EXPECT_EQ(geometry.image, (QRect { 0, 0, 100, 150 }));
    EXPECT_EQ(geometry.from_source.map(QPoint { 0, 0 }), (QPoint { 100, 0 }));
    EXPECT_EQ(geometry.from_source.map(QPoint { 60, 40 }), (QPoint { 0, 150 }));
    EXPECT(!geometry.clipped());
}

TEST_CASE(print_sheet_offsets_after_alignment_and_clips_to_paper)
{
    Ladybird::PrintSheetPlacement placement {
        .paper = { 32, 48 },
        .quarter_turns = 1,
        .alignment = { 2, 2 },
        .offset_microns = { 2540, -2540 },
    };
    auto geometry = placement.geometry({ 60, 40 });
    EXPECT_EQ(geometry.image, (QRect { 90, 60, 40, 60 }));
    EXPECT(geometry.clipped());

    placement.scale = Ladybird::PrintSheetPlacement::Scale::Custom;
    placement.percent = 50;
    placement.quarter_turns = 3;
    placement.alignment = { 1, 1 };
    placement.offset_microns = {};
    geometry = placement.geometry({ 60, 40 });
    EXPECT_EQ(geometry.image, (QRect { 40, 60, 20, 30 }));
    EXPECT_EQ(geometry.from_source.map(QPoint { 60, 0 }), (QPoint { 40, 60 }));
    EXPECT(!geometry.clipped());
}
