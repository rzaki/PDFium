// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_columns.h"

#include <algorithm>
#include <vector>

#include <gtest/gtest.h>

namespace {

namespace columns = cpdf_textpage_columns;

using Rects = std::vector<CFX_FloatRect>;

constexpr float kLineHeight = 8.0f;
constexpr float kLinePitch = 18.0f;
constexpr float kFirstTop = 700.0f;

// One 8pt text line in [left, right] on row |row| (0 is the top row).
CFX_FloatRect Line(float left, float right, int row) {
  const float top = kFirstTop - row * kLinePitch;
  return CFX_FloatRect(left, top - kLineHeight, right, top);
}

std::vector<size_t> Indices(const std::vector<columns::PlannedItem>& plan) {
  std::vector<size_t> result;
  for (const columns::PlannedItem& item : plan) {
    result.push_back(item.index);
  }
  return result;
}

std::vector<size_t> ColumnStarts(
    const std::vector<columns::PlannedItem>& plan) {
  std::vector<size_t> result;
  for (size_t i = 0; i < plan.size(); ++i) {
    if (plan[i].starts_column) {
      result.push_back(i);
    }
  }
  return result;
}

// Right column x in [300, 500], left column x in [50, 250]: a 50pt gutter.
constexpr float kRightLeft = 300.0f;
constexpr float kRightRight = 500.0f;
constexpr float kLeftLeft = 50.0f;
constexpr float kLeftRight = 250.0f;

// Row-wise stream: right line, left line, right line, left line, ...
Rects TwoColumnsRowWise(int rows) {
  Rects rects;
  for (int row = 0; row < rows; ++row) {
    rects.push_back(Line(kRightLeft, kRightRight, row));
    rects.push_back(Line(kLeftLeft, kLeftRight, row));
  }
  return rects;
}

TEST(Leg014Columns, RowWiseStreamIsReadRightColumnThenLeftColumn) {
  // The baselines match across the gutter, which used to merge the lines.
  const auto plan = columns::PlanReadingOrder(TwoColumnsRowWise(4), true);
  EXPECT_EQ((std::vector<size_t>{0, 2, 4, 6, 1, 3, 5, 7}), Indices(plan));
  EXPECT_EQ((std::vector<size_t>{0, 4}), ColumnStarts(plan));
}

TEST(Leg014Columns, ColumnWiseStreamLeftFirstIsReordered) {
  Rects rects;
  for (int row = 0; row < 4; ++row) {
    rects.push_back(Line(kLeftLeft, kLeftRight, row));  // 0..3
  }
  for (int row = 0; row < 4; ++row) {
    rects.push_back(Line(kRightLeft, kRightRight, row));  // 4..7
  }
  const auto plan = columns::PlanReadingOrder(rects, true);
  EXPECT_EQ((std::vector<size_t>{4, 5, 6, 7, 0, 1, 2, 3}), Indices(plan));
}

TEST(Leg014Columns, ColumnsInRightFirstStreamKeepTheirOrder) {
  Rects rects;
  for (int row = 0; row < 3; ++row) {
    rects.push_back(Line(kRightLeft, kRightRight, row));  // 0..2
  }
  for (int row = 0; row < 3; ++row) {
    rects.push_back(Line(kLeftLeft, kLeftRight, row));  // 3..5
  }
  const auto plan = columns::PlanReadingOrder(rects, true);
  EXPECT_EQ((std::vector<size_t>{0, 1, 2, 3, 4, 5}), Indices(plan));
  EXPECT_EQ((std::vector<size_t>{0, 3}), ColumnStarts(plan));
}

TEST(Leg014Columns, FullWidthHeadingStaysBeforeTheColumns) {
  Rects rects;
  rects.push_back(Line(kLeftLeft, kRightRight, 0));  // heading, spans gutter
  for (int row = 0; row < 4; ++row) {
    rects.push_back(Line(kRightLeft, kRightRight, row + 2));
    rects.push_back(Line(kLeftLeft, kLeftRight, row + 2));
  }
  const auto plan = columns::PlanReadingOrder(rects, true);
  EXPECT_EQ((std::vector<size_t>{0, 1, 3, 5, 7, 2, 4, 6, 8}), Indices(plan));
}

TEST(Leg014Columns, ObjectsOutsideTheBlockKeepTheirStreamPosition) {
  Rects rects;
  rects.push_back(Line(kLeftLeft, kRightRight, 0));  // heading
  for (int row = 0; row < 3; ++row) {
    rects.push_back(Line(kRightLeft, kRightRight, row + 2));
    rects.push_back(Line(kLeftLeft, kLeftRight, row + 2));
  }
  rects.push_back(Line(kLeftLeft, kRightRight, 8));  // footer, spans gutter
  const auto plan = columns::PlanReadingOrder(rects, true);
  EXPECT_EQ((std::vector<size_t>{0, 1, 3, 5, 2, 4, 6, 7}), Indices(plan));
}

TEST(Leg014Columns, ThreeColumnsAreReadRightToLeft) {
  Rects rects;
  for (int row = 0; row < 3; ++row) {
    rects.push_back(Line(440.0f, 600.0f, row));  // right
    rects.push_back(Line(245.0f, 405.0f, row));  // middle
    rects.push_back(Line(50.0f, 210.0f, row));   // left
  }
  const auto plan = columns::PlanReadingOrder(rects, true);
  EXPECT_EQ((std::vector<size_t>{0, 3, 6, 1, 4, 7, 2, 5, 8}), Indices(plan));
  EXPECT_EQ((std::vector<size_t>{0, 3, 6}), ColumnStarts(plan));
}

TEST(Leg014Columns, NarrowCellsAreNotColumns) {
  Rects rects;
  for (int row = 0; row < 5; ++row) {
    rects.push_back(Line(50.0f, 130.0f, row));   // label cell
    rects.push_back(Line(160.0f, 240.0f, row));  // value cell
  }
  EXPECT_TRUE(columns::PlanReadingOrder(rects, true).empty());
}

TEST(Leg014Columns, EveryObjectAppearsExactlyOnce) {
  const auto plan = columns::PlanReadingOrder(TwoColumnsRowWise(5), true);
  std::vector<size_t> indices = Indices(plan);
  std::sort(indices.begin(), indices.end());
  std::vector<size_t> expected(10);
  for (size_t i = 0; i < expected.size(); ++i) {
    expected[i] = i;
  }
  EXPECT_EQ(expected, indices);
}

TEST(Leg014Columns, LtrPageIsLeftAlone) {
  EXPECT_TRUE(columns::PlanReadingOrder(TwoColumnsRowWise(4), false).empty());
}

TEST(Leg014Columns, OneWideSpaceInOneRowIsNotAGutter) {
  Rects rects;
  for (int row = 0; row < 5; ++row) {
    if (row == 2) {
      rects.push_back(Line(kRightLeft, kRightRight, row));
      rects.push_back(Line(kLeftLeft, kLeftRight, row));
    } else {
      rects.push_back(Line(kLeftLeft, kRightRight, row));
    }
  }
  EXPECT_TRUE(columns::PlanReadingOrder(rects, true).empty());
}

TEST(Leg014Columns, ShortColumnIsNotAColumn) {
  Rects rects;
  for (int row = 0; row < 4; ++row) {
    rects.push_back(Line(kRightLeft, kRightRight, row));
  }
  for (int row = 0; row < 2; ++row) {
    rects.push_back(Line(kLeftLeft, kLeftRight, row));
  }
  EXPECT_TRUE(columns::PlanReadingOrder(rects, true).empty());
}

TEST(Leg014Columns, NarrowGapIsNotAGutter) {
  Rects rects;
  for (int row = 0; row < 4; ++row) {
    rects.push_back(Line(kRightLeft, kRightRight, row));
    rects.push_back(Line(kLeftLeft, kRightLeft - 4.0f, row));
  }
  EXPECT_TRUE(columns::PlanReadingOrder(rects, true).empty());
}

TEST(Leg014Columns, BlocksOnDifferentRowsAreNotColumns) {
  // Upper-left and lower-right blocks never share a row.
  Rects rects;
  for (int row = 0; row < 3; ++row) {
    rects.push_back(Line(kLeftLeft, kLeftRight, row));
  }
  for (int row = 10; row < 13; ++row) {
    rects.push_back(Line(kRightLeft, kRightRight, row));
  }
  EXPECT_TRUE(columns::PlanReadingOrder(rects, true).empty());
}

TEST(Leg014Columns, TableFrameSizedRectsAreNotSplit) {
  // The caller replaces cells of a multi-row table by the frame rectangle.
  Rects rects(8, CFX_FloatRect(50.0f, 500.0f, 500.0f, 700.0f));
  EXPECT_TRUE(columns::PlanReadingOrder(rects, true).empty());
}

TEST(Leg014Columns, SingleColumnPageIsLeftAlone) {
  Rects rects;
  for (int row = 0; row < 10; ++row) {
    rects.push_back(Line(kLeftLeft, kRightRight, row));
  }
  EXPECT_TRUE(columns::PlanReadingOrder(rects, true).empty());
}

TEST(Leg014Columns, TooFewObjectsAreLeftAlone) {
  EXPECT_TRUE(columns::PlanReadingOrder({}, true).empty());
  EXPECT_TRUE(columns::PlanReadingOrder(TwoColumnsRowWise(2), true).empty());
}

}  // namespace
