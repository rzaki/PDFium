// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_columns.h"

#include <algorithm>
#include <limits>
#include <string>
#include <utility>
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

Rects Grid(int rows, const std::vector<std::pair<float, float>>& columns) {
  Rects rects;
  for (int row = 0; row < rows; ++row) {
    for (const auto& column : columns) {
      rects.push_back(Line(column.first, column.second, row));
    }
  }
  return rects;
}

TEST(Leg015Tables, TwoColumnProseIsNotATable) {
  EXPECT_TRUE(columns::FindTableRegions(TwoColumnsRowWise(4)).empty());
}

TEST(Leg015Tables, ThreeColumnProseIsNotATable) {
  Rects rects;
  for (int row = 0; row < 3; ++row) {
    rects.push_back(Line(440.0f, 600.0f, row));
    rects.push_back(Line(245.0f, 405.0f, row));
    rects.push_back(Line(50.0f, 210.0f, row));
  }
  EXPECT_TRUE(columns::FindTableRegions(rects).empty());
  const auto plan = columns::PlanReadingOrder(rects, true);
  EXPECT_EQ((std::vector<size_t>{0, 3, 6, 1, 4, 7, 2, 5, 8}), Indices(plan));
}

TEST(Leg015Tables, WideFourColumnGridIsReadByRow) {
  // Each stack is wider than a prose-column minimum, so only the fourth stack
  // makes this a table rather than three columns of prose.
  const Rects rects = Grid(3, {{40.0f, 190.0f}, {210.0f, 360.0f},
                               {380.0f, 530.0f}, {550.0f, 700.0f}});
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(rects);
  ASSERT_EQ(1u, regions.size());
  EXPECT_EQ(12u, regions[0].size());
  const auto plan = columns::OrderTableRegion(rects, regions[0]);
  // Stream is left to right per row. Reading order is right to left, then the
  // next row. Every cell after the first closes the line.
  EXPECT_EQ((std::vector<size_t>{3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8}),
            Indices(plan));
  EXPECT_EQ((std::vector<size_t>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}),
            ColumnStarts(plan));
}

TEST(Leg015Tables, NarrowGridIsATableAndNotProseColumns) {
  const Rects rects = Grid(5, {{50.0f, 130.0f}, {160.0f, 240.0f}});
  EXPECT_TRUE(columns::PlanReadingOrder(rects, true).empty());
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(rects);
  ASSERT_EQ(1u, regions.size());
  const auto plan = columns::OrderTableRegion(rects, regions[0]);
  EXPECT_EQ((std::vector<size_t>{1, 0, 3, 2, 5, 4, 7, 6, 9, 8}), Indices(plan));
}

TEST(Leg015Tables, RightAlignedNarrowColumnsIncludeAOneBoxRow) {
  // Labels share a right edge and vary on the left. The last row has only
  // the label. Reading order is the number, then the label, row by row.
  Rects rects;
  const float label_lefts[] = {40.0f, 70.0f, 20.0f, 90.0f, 50.0f};
  for (int row = 0; row < 5; ++row) {
    rects.push_back(Line(label_lefts[row], 140.0f, row));
    rects.push_back(Line(160.0f, 200.0f, row));
  }
  rects.push_back(Line(60.0f, 140.0f, 5));
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(rects);
  ASSERT_EQ(1u, regions.size());
  EXPECT_EQ(11u, regions[0].size());
  const auto plan = columns::OrderTableRegion(rects, regions[0]);
  EXPECT_EQ((std::vector<size_t>{1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 10}),
            Indices(plan));
}

// A number strip and right-aligned labels on |count| rows starting at |first_row|.
// Appends to |rects|; the number box comes first, as in the stream.
void AddNumberedRows(Rects* rects, int first_row, int count) {
  const float label_lefts[] = {40.0f, 70.0f, 20.0f, 90.0f, 50.0f};
  for (int i = 0; i < count; ++i) {
    rects->push_back(Line(160.0f, 168.0f, first_row + i));
    rects->push_back(Line(label_lefts[i % 5], 140.0f, first_row + i));
  }
}

// The Kuwait tables 9 and 10 have header rows of three, four and six boxes
// above and below a run of two-box rows. Only the run is the grid.
TEST(Leg015Tables, RunOfEqualRowsIsATableAmongRowsOfOtherWidths) {
  Rects rects;
  rects.push_back(Line(20.0f, 60.0f, 0));  // a three-box header row
  rects.push_back(Line(100.0f, 140.0f, 0));
  rects.push_back(Line(180.0f, 220.0f, 0));
  for (int i = 0; i < 4; ++i) {  // a four-box header row
    rects.push_back(Line(20.0f + 60.0f * static_cast<float>(i),
                         50.0f + 60.0f * static_cast<float>(i), 1));
  }
  const size_t header_boxes = rects.size();
  AddNumberedRows(&rects, 2, 8);
  const size_t table_end = rects.size();
  // A six-box row of another shape below the run. Several of its boxes reach
  // the grid columns, so it is a row of its own and not a summary row (a
  // summary row has exactly one box in the grid, see Leg015Tc01504).
  for (int i = 0; i < 6; ++i) {
    rects.push_back(Line(80.0f + 25.0f * static_cast<float>(i),
                         86.0f + 25.0f * static_cast<float>(i), 10));
  }

  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(rects);
  ASSERT_EQ(1u, regions.size());
  std::vector<size_t> expected;
  for (size_t i = header_boxes; i < table_end; ++i) {
    expected.push_back(i);
  }
  std::vector<size_t> region = regions[0];
  std::sort(region.begin(), region.end());
  EXPECT_EQ(expected, region);
}

TEST(Leg015Tables, RowOfAnotherWidthSplitsTwoTables) {
  Rects rects;
  AddNumberedRows(&rects, 0, 4);
  rects.push_back(Line(20.0f, 60.0f, 4));  // three boxes between the runs
  rects.push_back(Line(100.0f, 140.0f, 4));
  rects.push_back(Line(180.0f, 220.0f, 4));
  AddNumberedRows(&rects, 5, 4);
  EXPECT_EQ(2u, columns::FindTableRegions(rects).size());
}

TEST(Leg015Tables, TwoEqualRowsAreNotATable) {
  Rects rects;
  rects.push_back(Line(20.0f, 60.0f, 0));
  rects.push_back(Line(100.0f, 140.0f, 0));
  rects.push_back(Line(180.0f, 220.0f, 0));
  AddNumberedRows(&rects, 1, 2);
  rects.push_back(Line(20.0f, 60.0f, 3));
  rects.push_back(Line(100.0f, 140.0f, 3));
  rects.push_back(Line(180.0f, 220.0f, 3));
  EXPECT_TRUE(columns::FindTableRegions(rects).empty());
}

TEST(Leg015Tables, NumberedRunIsAcceptedByTheGate) {
  Rects rects;
  AddNumberedRows(&rects, 0, 8);
  std::vector<std::wstring> texts;
  for (int i = 0; i < 8; ++i) {
    texts.push_back(std::to_wstring(i + 1));
    texts.push_back(L"alpha beta gamma");
  }
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(rects);
  ASSERT_EQ(1u, regions.size());
  EXPECT_TRUE(columns::IsAcceptedTableRegion(rects, regions[0], {}, 612.0f,
                                             texts));
}

// |cells| runs of |glyphs| glyph boxes, left to right. Glyphs in a run are
// |inner_gap| apart, runs are |gutter| apart.
std::vector<columns::GlyphDisplaySpanX> GlyphRuns(int cells,
                                                  int glyphs,
                                                  float glyph_width,
                                                  float inner_gap,
                                                  float gutter,
                                                  float height) {
  std::vector<columns::GlyphDisplaySpanX> spans;
  float x = 0.0f;
  for (int cell = 0; cell < cells; ++cell) {
    for (int glyph = 0; glyph < glyphs; ++glyph) {
      spans.push_back({x, x + glyph_width, height});
      x += glyph_width + (glyph + 1 < glyphs ? inner_gap : gutter);
    }
  }
  return spans;
}

// Justified prose: letters 1 pt apart and word gaps of 5 pt. The gaps are at
// least twice the letter gap and uniform, which is what a comb looks like, but a
// word space is far narrower than a column gutter.
TEST(Leg015Tables, JustifiedWordGapsAreNotAComb) {
  const auto spans = GlyphRuns(6, 4, 5.0f, 1.0f, 5.0f, 10.0f);
  EXPECT_TRUE(columns::CombCellSpanStarts(spans).empty());
}

TEST(Leg015Tables, WideEvenGuttersBetweenGlyphRunsAreAComb) {
  const auto spans = GlyphRuns(6, 3, 4.0f, 1.0f, 14.0f, 5.4f);
  EXPECT_EQ((std::vector<size_t>{0, 3, 6, 9, 12, 15}),
            columns::CombCellSpanStarts(spans));
}

// The gutter floor scales with the glyph height: 14 pt is a gutter between
// 5 pt digits and a word space between 12 pt letters.
TEST(Leg015Tables, GutterFloorScalesWithGlyphHeight) {
  EXPECT_TRUE(columns::CombCellSpanStarts(
                  GlyphRuns(6, 3, 4.0f, 1.0f, 14.0f, 12.0f))
                  .empty());
  EXPECT_EQ(6u, columns::CombCellSpanStarts(
                    GlyphRuns(6, 3, 4.0f, 1.0f, 20.0f, 12.0f))
                    .size());
}

TEST(Leg015Tables, UnknownGlyphHeightUsesTheAbsoluteFloor) {
  EXPECT_EQ(6u, columns::CombCellSpanStarts(
                    GlyphRuns(6, 3, 4.0f, 1.0f, 14.0f, 0.0f))
                    .size());
  EXPECT_TRUE(columns::CombCellSpanStarts(
                  GlyphRuns(6, 3, 4.0f, 1.0f, 8.0f, 0.0f))
                  .empty());
}

TEST(Leg015Tables, UnevenGuttersAreNotAComb) {
  auto spans = GlyphRuns(6, 3, 4.0f, 1.0f, 14.0f, 5.4f);
  for (size_t i = 6; i < spans.size(); ++i) {  // push the last runs 30 pt right
    spans[i].left += 30.0f;
    spans[i].right += 30.0f;
  }
  EXPECT_TRUE(columns::CombCellSpanStarts(spans).empty());
}

TEST(Leg015Tables, UniformDigitPitchIsAComb) {
  std::vector<float> centers;
  centers.reserve(38);
  for (int i = 0; i < 38; ++i) {
    centers.push_back(static_cast<float>(i) * 15.0f);
  }
  const std::vector<size_t> starts = columns::CombCellStarts(centers);
  ASSERT_EQ(38u, starts.size());
  for (size_t i = 0; i < starts.size(); ++i) {
    EXPECT_EQ(i, starts[i]) << i;
  }
}

TEST(Leg015Tables, OneJustificationGapIsNotAComb) {
  const std::vector<float> centers = {0.0f,  12.0f, 24.0f, 36.0f,
                                      64.0f, 76.0f, 88.0f, 100.0f};
  EXPECT_TRUE(columns::CombCellStarts(centers).empty());
}

TEST(Leg015Tables, TwoObjectsOnOneBaselineBreakTheLine) {
  const Rects rects = {Line(50.0f, 180.0f, 0), Line(220.0f, 400.0f, 0)};
  EXPECT_EQ((std::vector<size_t>{1}),
            columns::BaselinePairBreaks(rects, {0, 1}));
}

TEST(Leg015Tables, PairRepeatedOnThreeBaselinesIsNotAHeaderBreak) {
  const Rects rects = Grid(3, {{50.0f, 180.0f}, {220.0f, 400.0f}});
  std::vector<size_t> eligible(rects.size());
  for (size_t i = 0; i < eligible.size(); ++i) {
    eligible[i] = i;
  }
  EXPECT_TRUE(columns::BaselinePairBreaks(rects, eligible).empty());
  const auto prose = columns::PlanReadingOrder(TwoColumnsRowWise(4), true);
  EXPECT_EQ((std::vector<size_t>{0, 2, 4, 6, 1, 3, 5, 7}), Indices(prose));
}

// ---------------------------------------------------------------------------
// LEG-015E: the negative discriminators of IsAcceptedTableRegion. Every test
// feeds one candidate region and checks only the verdict, so each gate is
// exercised through the public entry point.

constexpr float kGatePageWidth = 612.0f;

std::vector<size_t> AllIndices(size_t count) {
  std::vector<size_t> indices(count);
  for (size_t i = 0; i < count; ++i) {
    indices[i] = i;
  }
  return indices;
}

using Rules = std::vector<columns::HorizontalRuleSegment>;

// Rects and the text of each object, in one stream order.
struct Fixture {
  Rects rects;
  std::vector<std::wstring> texts;

  void Add(const CFX_FloatRect& rect, const std::wstring& text) {
    rects.push_back(rect);
    texts.push_back(text);
  }
  Fixture WithoutText() const {
    Fixture copy = *this;
    copy.texts.clear();
    return copy;
  }
};

bool Accepts(const Fixture& fixture,
             const Rules& rules = {},
             float page_width = kGatePageWidth) {
  return columns::IsAcceptedTableRegion(fixture.rects,
                                        AllIndices(fixture.rects.size()), rules,
                                        page_width, fixture.texts);
}

// Two side-by-side columns of |width| in which every line but the last is flush
// with both column edges, as in justified prose.
Fixture JustifiedColumns(float width, int rows) {
  Fixture fixture;
  for (int row = 0; row < rows; ++row) {
    const float shrink = row == rows - 1 ? width * 0.4f : 0.0f;
    fixture.Add(Line(300.0f + shrink, 300.0f + width, row),
                L"aa bb cc dd ee");
    fixture.Add(Line(50.0f + shrink, 50.0f + width, row), L"aa bb cc dd ee");
  }
  return fixture;
}

// Markers on rows 0, 2 and 4 beside text that wraps over rows 0 to 5.
Fixture NumberedList(const std::wstring& marker) {
  Fixture fixture;
  for (int row = 0; row < 6; ++row) {
    if (row % 2 == 0) {
      fixture.Add(Line(480.0f, 490.0f, row), marker);
    }
    fixture.Add(Line(100.0f, 470.0f - 20.0f * static_cast<float>(row % 3), row),
                L"alpha beta gamma delta");
  }
  return fixture;
}

// A narrow data column beside a ragged text column, one cell per row.
Fixture DataColumn(const std::wstring& token, int rows = 5) {
  Fixture fixture;
  for (int row = 0; row < rows; ++row) {
    fixture.Add(Line(50.0f, 68.0f, row), token);
    fixture.Add(Line(100.0f, 400.0f - 20.0f * static_cast<float>(row % 3), row),
                L"alpha beta gamma");
  }
  return fixture;
}

// A horizontal rule over [100, 490] between row |row| and the next one.
columns::HorizontalRuleSegment RuleBelow(int row,
                                         float left = 100.0f,
                                         float right = 490.0f) {
  const float y = kFirstTop - row * kLinePitch - kLineHeight - 5.0f;
  return {y, left, right};
}

// TC-015-09: justified prose in two wide columns is not a table.
TEST(Leg015eGate, WideJustifiedColumnsAreRejected) {
  const Fixture fixture = JustifiedColumns(200.0f, 6);
  EXPECT_FALSE(Accepts(fixture));
  EXPECT_FALSE(Accepts(fixture.WithoutText()));
}

// TC-015-10: nor are two narrow ones of three to five words per line.
TEST(Leg015eGate, NarrowJustifiedColumnsAreRejected) {
  const Fixture fixture = JustifiedColumns(60.0f, 6);
  EXPECT_FALSE(Accepts(fixture));
  EXPECT_FALSE(Accepts(fixture.WithoutText()));
}

TEST(Leg015eGate, OneJustifiedColumnBesideDataIsATable) {
  Fixture fixture;
  for (int row = 0; row < 6; ++row) {
    fixture.Add(Line(300.0f, 500.0f, row), L"aa bb cc dd ee");
    fixture.Add(Line(50.0f, 110.0f, row), L"SAR");
  }
  EXPECT_TRUE(Accepts(fixture));
}

TEST(Leg015eGate, RuledGridIsNotVetoedAsJustifiedProse) {
  const Fixture fixture = JustifiedColumns(200.0f, 6);
  const Rules rules = {RuleBelow(1, 50.0f, 500.0f), RuleBelow(3, 50.0f, 500.0f)};
  EXPECT_TRUE(Accepts(fixture, rules));
  EXPECT_FALSE(Accepts(fixture, {RuleBelow(1, 50.0f, 500.0f)}));
}

// TC-015-11: a marker beside wrapped text is a list. All of these are marker
// texts, Arabic-Indic digits, Arabic ordinals and Private Use bullets included.
TEST(Leg015eGate, NumberedListIsRejected) {
  const std::vector<std::wstring> markers = {
      L"1.",
      L"12)",
      L"(3)",
      L"1-",
      L"-",
      L"\u2022",
      L"\u2212",
      L"\uF0B7",
      L"\u0661.",         // Arabic-Indic digit one
      L"\u06F2)",         // Extended Arabic-Indic digit two
      L"\u0623-",         // Arabic letter alef with a dash
      L"\u0623\u0648\u0644\u0627\u064B -",  // an ordinal word, "first", with a dash
  };
  for (const std::wstring& marker : markers) {
    SCOPED_TRACE(std::string(marker.begin(), marker.end()));
    EXPECT_FALSE(Accepts(NumberedList(marker)));
  }
}

// Without text only the geometry is left: a marker-sized column with fewer
// baselines than the column beside it is the wrapped list.
TEST(Leg015eGate, NumberedListWithoutTextIsRejectedByGeometry) {
  EXPECT_FALSE(Accepts(NumberedList(L"1.").WithoutText()));
}

TEST(Leg015eGate, RuledNumberedGridIsATable) {
  const Fixture fixture = NumberedList(L"1.");
  const Rules rules = {RuleBelow(1), RuleBelow(3)};
  EXPECT_TRUE(Accepts(fixture, rules));
  EXPECT_TRUE(Accepts(fixture.WithoutText(), {RuleBelow(1)}));
}

// TC-015-12: only an interior rule counts. A page-wide divider, a border on
// the region perimeter and a short rule beside one cell do not.
TEST(Leg015eGate, OnlyInteriorRulesCount) {
  const Fixture list = NumberedList(L"1.").WithoutText();
  const float page_width = kGatePageWidth;
  const float top = kFirstTop;
  const float bottom = kFirstTop - 5.0f * kLinePitch - kLineHeight;

  EXPECT_FALSE(Accepts(list, {}));
  EXPECT_FALSE(Accepts(list, {RuleBelow(1, 0.0f, page_width)}));
  EXPECT_FALSE(Accepts(list, {{top, 100.0f, 490.0f}, {bottom, 100.0f, 490.0f}}));
  EXPECT_FALSE(Accepts(list, {RuleBelow(1, 100.0f, 200.0f)}));
  EXPECT_TRUE(Accepts(list, {RuleBelow(1)}));
  // The same page-wide rule does count when the page width is unknown.
  EXPECT_TRUE(Accepts(list, {RuleBelow(1, 0.0f, page_width)}, 0.0f));
  // A reversed segment is the same segment.
  EXPECT_TRUE(Accepts(list, {RuleBelow(1, 490.0f, 100.0f)}));
}

// TC-015-13: short lines at an even step in one column are bullets or verse.
TEST(Leg015eGate, ShortLineVerseIsRejected) {
  Fixture fixture;
  for (int row = 0; row < 6; ++row) {
    fixture.Add(Line(300.0f, 460.0f - 15.0f * static_cast<float>(row % 2), row),
                L"alpha beta gamma");
  }
  EXPECT_FALSE(Accepts(fixture));
}

TEST(Leg015eGate, BulletColumnBesideShortLinesIsRejected) {
  Fixture fixture;
  for (int row = 0; row < 5; ++row) {
    fixture.Add(Line(480.0f, 488.0f, row), L"\u2022");
    fixture.Add(Line(300.0f, 470.0f - 12.0f * static_cast<float>(row % 3), row),
                L"alpha beta");
  }
  EXPECT_FALSE(Accepts(fixture));
}

// Narrow data columns are tables whether or not the text is known.
TEST(Leg015eGate, NarrowDataColumnsAreTables) {
  const std::vector<std::wstring> tokens = {
      L"SAR", L"EUR", L"USD", L"PDF", L"XML", L"2.78%", L"1-25",
      L"12,345", L"10/12", L"25",     L"$5",   L"\u0662\u066B\u0667\u0668\u066A"};
  for (const std::wstring& token : tokens) {
    SCOPED_TRACE(std::string(token.begin(), token.end()));
    const Fixture fixture = DataColumn(token);
    EXPECT_TRUE(Accepts(fixture));
    EXPECT_TRUE(Accepts(fixture.WithoutText()));
  }
}

TEST(Leg015eGate, DataColumnWithDashCellsIsATable) {
  Fixture fixture;
  const std::vector<std::wstring> cells = {L"SAR", L"SAR", L"SAR", L"-", L"-"};
  for (int row = 0; row < 5; ++row) {
    fixture.Add(Line(50.0f, 68.0f, row), cells[static_cast<size_t>(row)]);
    fixture.Add(Line(100.0f, 400.0f - 20.0f * static_cast<float>(row % 3), row),
                L"alpha beta gamma");
  }
  EXPECT_TRUE(Accepts(fixture));
}

TEST(Leg015eGate, ThreeNarrowColumnsAreATableWithoutText) {
  Fixture fixture;
  for (int row = 0; row < 4; ++row) {
    fixture.Add(Line(50.0f, 68.0f, row), L"");
    fixture.Add(Line(120.0f, 138.0f, row), L"");
    fixture.Add(Line(190.0f, 208.0f, row), L"");
  }
  EXPECT_TRUE(Accepts(fixture.WithoutText()));
}

// A numbered column is a list only because "1." is a marker. The same column
// of bare numbers is data.
TEST(Leg015eGate, BareNumbersAreDataButNumbersWithADotAreMarkers) {
  EXPECT_TRUE(Accepts(DataColumn(L"1")));
  EXPECT_FALSE(Accepts(DataColumn(L"1.")));
  EXPECT_FALSE(Accepts(DataColumn(L"\u2022")));
}

// Indices are checked, nothing is modified and bad input is not a crash.
TEST(Leg015eGate, OutOfRangeIndicesAreIgnored) {
  const Fixture fixture = DataColumn(L"SAR");
  std::vector<size_t> region = AllIndices(fixture.rects.size());
  region.push_back(fixture.rects.size());
  region.push_back(fixture.rects.size() + 100);
  region.push_back(std::numeric_limits<size_t>::max());
  EXPECT_TRUE(columns::IsAcceptedTableRegion(fixture.rects, region, {},
                                             kGatePageWidth, fixture.texts));
}

TEST(Leg015eGate, DegenerateRegionsAreRejected) {
  const Fixture fixture = DataColumn(L"SAR");
  EXPECT_FALSE(columns::IsAcceptedTableRegion({}, {}, {}, kGatePageWidth, {}));
  EXPECT_FALSE(columns::IsAcceptedTableRegion(fixture.rects, {}, {},
                                              kGatePageWidth, fixture.texts));
  EXPECT_FALSE(columns::IsAcceptedTableRegion(fixture.rects, {0}, {},
                                              kGatePageWidth, fixture.texts));
  EXPECT_FALSE(columns::IsAcceptedTableRegion(
      fixture.rects, {fixture.rects.size(), fixture.rects.size() + 1}, {},
      kGatePageWidth, fixture.texts));
  EXPECT_FALSE(columns::IsAcceptedTableRegion({}, {0, 1, 2}, {}, 0.0f, {}));
}

TEST(Leg015eGate, ShortTextVectorAndBadPageWidthAreSafe) {
  Fixture fixture = DataColumn(L"SAR");
  fixture.texts.resize(3);
  for (float page_width : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(),
                           std::numeric_limits<float>::infinity()}) {
    columns::IsAcceptedTableRegion(fixture.rects,
                                   AllIndices(fixture.rects.size()), {RuleBelow(1)},
                                   page_width, fixture.texts);
  }
  SUCCEED();
}

TEST(Leg015eGate, NonFiniteAndReversedRectsAreHandled) {
  Fixture fixture = DataColumn(L"SAR");
  const float nan = std::numeric_limits<float>::quiet_NaN();
  fixture.Add(CFX_FloatRect(nan, nan, nan, nan), L"x");
  // A reversed rect (right < left, top < bottom) is normalized, not rejected.
  std::swap(fixture.rects[0].left, fixture.rects[0].right);
  std::swap(fixture.rects[0].bottom, fixture.rects[0].top);
  EXPECT_TRUE(Accepts(fixture));
}

TEST(Leg015eGate, InputsAreNotModified) {
  const Fixture original = NumberedList(L"1.");
  Fixture fixture = original;
  const Rules rules = {RuleBelow(1)};
  Rules rules_copy = rules;
  Accepts(fixture, rules_copy);
  ASSERT_EQ(original.rects.size(), fixture.rects.size());
  for (size_t i = 0; i < original.rects.size(); ++i) {
    EXPECT_EQ(original.rects[i].left, fixture.rects[i].left);
    EXPECT_EQ(original.rects[i].right, fixture.rects[i].right);
    EXPECT_EQ(original.rects[i].bottom, fixture.rects[i].bottom);
    EXPECT_EQ(original.rects[i].top, fixture.rects[i].top);
  }
  EXPECT_EQ(original.texts, fixture.texts);
  ASSERT_EQ(rules.size(), rules_copy.size());
  EXPECT_EQ(rules[0].y, rules_copy[0].y);
}

// Standalone fixture for TC-015-09: two wide justified Arabic prose columns
// (< kGridMinInteriorRules vs >= kGridMinInteriorRules), horizontally
// fragmented justified Arabic lines, and non-prose / table control cases.
class Leg015Tc01509Test : public ::testing::Test {
 protected:
  // Right column [300, 500] and left column [50, 250], 200 pt wide each, 50 pt
  // gutter, 6+ Arabic words per line. Last line of each column is ragged.
  static Fixture TwoWideArabicJustifiedColumns(int rows = 6) {
    static constexpr const wchar_t* kRightLines[] = {
        L"\u062A\u0644\u062A\u0632\u0645 \u0643\u0627\u0641\u0629 \u0627\u0644\u0628\u0646\u0648\u0643 \u0627\u0644\u0645\u062D\u0644\u064A\u0629 \u0628\u0645\u0648\u0627\u0641\u0627\u0629 \u0627\u0644\u0628\u0646\u0643 \u0627\u0644\u0645\u0631\u0643\u0632\u064A",
        L"\u0628\u0627\u0644\u0628\u064A\u0627\u0646\u0627\u062A \u0627\u0644\u0634\u0647\u0631\u064A\u0629 \u0627\u0644\u0645\u0637\u0644\u0648\u0628\u0629 \u0641\u064A \u0627\u0644\u0645\u0648\u0627\u0639\u064A\u062F \u0627\u0644\u0645\u062D\u062F\u062F\u0629 \u0642\u0627\u0646\u0648\u0646\u0627",
        L"\u0648\u0641\u0642\u0627 \u0644\u0644\u0636\u0648\u0627\u0628\u0637 \u0627\u0644\u0625\u0634\u0631\u0627\u0641\u064A\u0629 \u0648\u0627\u0644\u0631\u0642\u0627\u0628\u064A\u0629 \u0627\u0644\u0645\u0639\u0645\u0648\u0644 \u0628\u0647\u0627 \u062F\u0627\u062E\u0644",
    };
    static constexpr const wchar_t* kLeftLines[] = {
        L"\u064A\u0635\u062F\u0631 \u0627\u0644\u0645\u062D\u0627\u0641\u0638 \u0627\u0644\u0642\u0631\u0627\u0631\u0627\u062A \u0627\u0644\u0644\u0627\u0632\u0645\u0629 \u0644\u062A\u0646\u0641\u064A\u0630 \u0623\u062D\u0643\u0627\u0645 \u0647\u0630\u0627",
        L"\u0627\u0644\u0642\u0627\u0646\u0648\u0646 \u0648\u064A\u0639\u0645\u0644 \u0628\u0647\u0630\u0627 \u0627\u0644\u0645\u0646\u0634\u0648\u0631 \u0645\u0646 \u062A\u0627\u0631\u064A\u062E \u0646\u0634\u0631\u0647 \u0628\u0627\u0644\u0631\u0627\u0626\u062F",
        L"\u0648\u0639\u0644\u0649 \u062C\u0645\u064A\u0639 \u0627\u0644\u0645\u0624\u0633\u0633\u0627\u062A \u0627\u0644\u0645\u0627\u0644\u064A\u0629 \u0627\u0644\u062A\u0642\u064A\u062F \u0628\u0627\u0644\u062A\u0639\u0644\u064A\u0645\u0627\u062A \u0627\u0644\u0635\u0627\u062F\u0631\u0629 \u0641\u0648\u0631\u0627",
    };
    Fixture fixture;
    for (int row = 0; row < rows; ++row) {
      const float shrink = row == rows - 1 ? 80.0f : 0.0f;
      fixture.Add(Line(300.0f + shrink, 500.0f, row), kRightLines[row % 3]);
      fixture.Add(Line(50.0f + shrink, 250.0f, row), kLeftLines[row % 3]);
    }
    return fixture;
  }

  // Same two wide justified Arabic prose columns, but each body line is split
  // into 3 PDF text-object fragments of 2 words each (< kJustifiedMinWords per
  // fragment, 6 words per visual line) separated by 4 pt word spaces with
  // row-varying split points.
  static Fixture FragmentedTwoWideArabicJustifiedColumns(int rows = 6) {
    Fixture fixture;
    for (int row = 0; row < rows; ++row) {
      const float shift = static_cast<float>((row % 3) * 14 - 14);
      if (row == rows - 1) {
        fixture.Add(Line(380.0f, 500.0f, row),
                    L"\u0641\u064A \u0627\u0644\u0645\u0648\u0627\u0639\u064A\u062F \u0627\u0644\u0645\u062D\u062F\u062F\u0629");
        fixture.Add(Line(130.0f, 250.0f, row),
                    L"\u0645\u0646 \u062A\u0627\u0631\u064A\u062E \u0646\u0634\u0631\u0647");
        continue;
      }
      // Right column [300, 500] split into 3 two-word fragments (4 pt word gaps).
      fixture.Add(Line(436.0f + shift, 500.0f, row),
                  L"\u062A\u0644\u062A\u0632\u0645 \u0643\u0627\u0641\u0629");
      fixture.Add(Line(368.0f + shift, 432.0f + shift, row),
                  L"\u0627\u0644\u0628\u0646\u0648\u0643 \u0627\u0644\u0645\u062D\u0644\u064A\u0629");
      fixture.Add(Line(300.0f, 364.0f + shift, row),
                  L"\u0628\u0645\u0648\u0627\u0641\u0627\u0629 \u0627\u0644\u0628\u0646\u0643");
      // Left column [50, 250] split into 3 two-word fragments (4 pt word gaps).
      fixture.Add(Line(186.0f + shift, 250.0f, row),
                  L"\u064A\u0635\u062F\u0631 \u0627\u0644\u0645\u062D\u0627\u0641\u0638");
      fixture.Add(Line(118.0f + shift, 182.0f + shift, row),
                  L"\u0627\u0644\u0642\u0631\u0627\u0631\u0627\u062A \u0627\u0644\u0644\u0627\u0632\u0645\u0629");
      fixture.Add(Line(50.0f, 114.0f + shift, row),
                  L"\u0644\u062A\u0646\u0641\u064A\u0630 \u0627\u0644\u0642\u0627\u0646\u0648\u0646");
    }
    return fixture;
  }

  // Single-column wide Arabic prose paragraph whose lines are split into two
  // horizontal fragments at row-varying word boundaries (4 pt word gap).
  static Fixture FragmentedSingleColumnArabicProse(int rows = 6) {
    Fixture fixture;
    for (int row = 0; row < rows; ++row) {
      const float split_x = 260.0f + static_cast<float>((row % 3) * 28 - 28);
      fixture.Add(Line(split_x + 4.0f, 500.0f, row),
                  L"\u062A\u0644\u062A\u0632\u0645 \u0643\u0627\u0641\u0629 \u0627\u0644\u0628\u0646\u0648\u0643");
      fixture.Add(Line(80.0f, split_x, row),
                  L"\u0628\u0627\u0644\u0628\u064A\u0627\u0646\u0627\u062A \u0627\u0644\u0634\u0647\u0631\u064A\u0629 \u0627\u0644\u0645\u0637\u0644\u0648\u0628\u0629");
    }
    return fixture;
  }

  // Non-prose control: 2-column unruled Arabic table (ragged labels + numeric
  // / code values).
  static Fixture UnruledArabicTableControl(int rows = 6) {
    static constexpr const wchar_t* kLabels[] = {
        L"\u0636\u0645\u0627\u0646\u0627\u062A \u062D\u0643\u0648\u0645\u064A\u0629",
        L"\u0636\u0645\u0627\u0646\u0627\u062A \u0645\u0646 \u0628\u0646\u0648\u0643 \u0645\u062D\u0644\u064A\u0629",
        L"\u0627\u0644\u0642\u0637\u0627\u0639 \u0627\u0644\u0639\u0642\u0627\u0631\u064A",
    };
    static constexpr const wchar_t* kAmounts[] = {
        L"135,000", L"95,200", L"2.78%",
    };
    Fixture fixture;
    for (int row = 0; row < rows; ++row) {
      const float label_width = 70.0f + static_cast<float>((row % 3) * 45);
      fixture.Add(Line(500.0f - label_width, 500.0f, row), kLabels[row % 3]);
      fixture.Add(Line(100.0f, 165.0f, row), kAmounts[row % 3]);
    }
    return fixture;
  }
};

TEST_F(Leg015Tc01509Test, TwoWideArabicColumnsRejectedBelowMinInteriorRules) {
  const Fixture prose = TwoWideArabicJustifiedColumns();
  // 0 interior rules -> vetoed.
  EXPECT_FALSE(Accepts(prose));
  EXPECT_FALSE(Accepts(prose.WithoutText()));
  // 1 interior rule (< kGridMinInteriorRules = 2) -> still vetoed.
  EXPECT_FALSE(Accepts(prose, {RuleBelow(2, 50.0f, 500.0f)}));
  // Page-wide header/footnote rules do not count as interior rules.
  EXPECT_FALSE(Accepts(prose, {RuleBelow(1, 0.0f, kGatePageWidth),
                               RuleBelow(3, 0.0f, kGatePageWidth)}));
}

TEST_F(Leg015Tc01509Test, TwoWideArabicColumnsAcceptedAtOrAboveMinInteriorRules) {
  const Fixture prose = TwoWideArabicJustifiedColumns();
  const Rules two_rules = {RuleBelow(1, 50.0f, 500.0f),
                           RuleBelow(3, 50.0f, 500.0f)};
  EXPECT_TRUE(Accepts(prose, two_rules));
  EXPECT_TRUE(Accepts(prose.WithoutText(), two_rules));
}

TEST_F(Leg015Tc01509Test, FragmentedTwoWideArabicColumnsRespectRuleThreshold) {
  const Fixture prose = FragmentedTwoWideArabicJustifiedColumns();
  // < kGridMinInteriorRules -> fragments merge per column & visual line, so
  // both columns are detected as justified prose and vetoed.
  EXPECT_FALSE(Accepts(prose));
  EXPECT_FALSE(Accepts(prose, {RuleBelow(2, 50.0f, 500.0f)}));
  // >= kGridMinInteriorRules -> ruled grid overrides the prose veto.
  EXPECT_TRUE(Accepts(prose, {RuleBelow(1, 50.0f, 500.0f),
                              RuleBelow(3, 50.0f, 500.0f)}));
}

TEST_F(Leg015Tc01509Test, FragmentedSingleColumnArabicProseIsRejected) {
  const Fixture prose = FragmentedSingleColumnArabicProse();
  EXPECT_FALSE(Accepts(prose));
  EXPECT_FALSE(Accepts(prose.WithoutText()));
  EXPECT_FALSE(Accepts(prose, {RuleBelow(2, 80.0f, 500.0f)}));
}

TEST_F(Leg015Tc01509Test, SingleColumnWideArabicProseRejectedBelowMinInteriorRules) {
  Fixture prose;
  static constexpr const wchar_t* kLines[] = {
      L"\u0625\u0644\u062D\u0627\u0642\u0627\u064B \u0628\u0643\u062A\u0627\u0628\u0646\u0627 \u0627\u0644\u0645\u0624\u0631\u062E \u0628\u0634\u0623\u0646 \u0646\u0638\u0627\u0645 \u0645\u0631\u0643\u0632\u064A\u0629 \u0627\u0644\u0645\u062E\u0627\u0637\u0631",
      L"\u062A\u062A\u0636\u0645\u0646 \u062A\u062D\u062F\u064A\u062F\u0627\u064B \u0648\u0627\u0636\u062D\u0627\u064B \u0644\u0645\u064A\u0639\u0627\u062F \u0623\u0648 \u0645\u0648\u0627\u0639\u064A\u062F \u062A\u0642\u062F\u064A\u0645 \u0627\u0644\u062A\u0633\u0647\u064A\u0644\u0627\u062A",
      L"\u0648\u062A\u062D\u062F\u064A\u062F \u0627\u0644\u063A\u0631\u0636 \u0627\u0644\u0645\u0642\u062F\u0645 \u0645\u0646 \u0623\u062C\u0644\u0647 \u0627\u0644\u062A\u0633\u0647\u064A\u0644\u0627\u062A \u0627\u0644\u0627\u0626\u062A\u0645\u0627\u0646\u064A\u0629",
  };
  // Include a paragraph break between rows 2 and 4 so line spacing is uneven
  // (exercises the non-verse path as well as single-column rejection).
  const int row_slots[] = {0, 1, 2, 4, 5, 6};
  for (size_t i = 0; i < 6; ++i) {
    const float shrink = i == 5 ? 120.0f : 0.0f;
    prose.Add(Line(80.0f + shrink, 500.0f, row_slots[i]), kLines[i % 3]);
  }
  EXPECT_FALSE(Accepts(prose));
  EXPECT_FALSE(Accepts(prose.WithoutText()));
  EXPECT_FALSE(Accepts(prose, {RuleBelow(2, 80.0f, 500.0f)}));
}

TEST_F(Leg015Tc01509Test, JustifiedPenaltyAppliedOnceWhenBothChecksMatch) {
  const Fixture prose = TwoWideArabicJustifiedColumns(6);
  const std::vector<size_t> all = AllIndices(prose.rects.size());

  // 0 interior rules: both multi-column and whole-region checks match, but
  // kJustifiedPenalty is subtracted only once (0.70 -> -0.15, not -1.00).
  const columns::TableRegionDecision no_rules =
      columns::EvaluateTableRegion(prose.rects, all, {}, kGatePageWidth,
                                   prose.texts);
  EXPECT_FALSE(no_rules.accepted);
  EXPECT_EQ(no_rules.column_count, 2u);
  EXPECT_EQ(no_rules.interior_rules, 0u);
  EXPECT_EQ(no_rules.justified_columns, 2u);
  EXPECT_TRUE(no_rules.multi_col_justified_prose);
  EXPECT_TRUE(no_rules.whole_region_prose);
  EXPECT_TRUE(no_rules.prose_penalty_applied);
  EXPECT_NEAR(no_rules.score_before_penalty, columns::kTableBaseScore, 1e-5f);
  EXPECT_NEAR(no_rules.score_before_penalty - no_rules.score,
              columns::kJustifiedPenalty, 1e-5f);
  EXPECT_NEAR(no_rules.score,
              columns::kTableBaseScore - columns::kJustifiedPenalty, 1e-5f);

  // 1 interior rule (< kGridMinInteriorRules): single penalty (0.75 -> -0.10).
  const columns::TableRegionDecision one_rule = columns::EvaluateTableRegion(
      prose.rects, all, {RuleBelow(2, 50.0f, 500.0f)}, kGatePageWidth,
      prose.texts);
  EXPECT_FALSE(one_rule.accepted);
  EXPECT_EQ(one_rule.interior_rules, 1u);
  EXPECT_TRUE(one_rule.multi_col_justified_prose);
  EXPECT_TRUE(one_rule.whole_region_prose);
  EXPECT_TRUE(one_rule.prose_penalty_applied);
  EXPECT_NEAR(one_rule.score_before_penalty - one_rule.score,
              columns::kJustifiedPenalty, 1e-5f);
  EXPECT_NEAR(one_rule.score,
              columns::kTableBaseScore + columns::kInteriorRuleBonus -
                  columns::kJustifiedPenalty,
              1e-5f);

  // 2 interior rules (>= kGridMinInteriorRules): no prose penalty (0.80).
  const columns::TableRegionDecision two_rules = columns::EvaluateTableRegion(
      prose.rects, all,
      {RuleBelow(1, 50.0f, 500.0f), RuleBelow(3, 50.0f, 500.0f)},
      kGatePageWidth, prose.texts);
  EXPECT_TRUE(two_rules.accepted);
  EXPECT_EQ(two_rules.interior_rules, 2u);
  EXPECT_FALSE(two_rules.multi_col_justified_prose);
  EXPECT_FALSE(two_rules.whole_region_prose);
  EXPECT_FALSE(two_rules.prose_penalty_applied);
  EXPECT_NEAR(two_rules.score,
              columns::kTableBaseScore + 2.0f * columns::kInteriorRuleBonus,
              1e-5f);
}

TEST_F(Leg015Tc01509Test, JustifiedArabicColumnsWithOutlierMarginLineAreRejected) {
  // One line overhangs left by 8 pt (> kJustifiedEdgeTolerance = 6 pt).
  // Median body margins stay at [300, 500] and [50, 250] (4/5 = 0.80 flush).
  Fixture single_outlier = TwoWideArabicJustifiedColumns(6);
  single_outlier.rects[2].left -= 8.0f;
  single_outlier.rects[3].left -= 8.0f;
  EXPECT_FALSE(Accepts(single_outlier));

  // First line indented by 16 pt plus one overhanging line on an 8-line column
  // (5/7 = 0.71 >= kJustifiedFlushRatio = 0.70).
  Fixture indented_and_overhang = TwoWideArabicJustifiedColumns(8);
  indented_and_overhang.rects[0].right -= 16.0f;
  indented_and_overhang.rects[1].right -= 16.0f;
  indented_and_overhang.rects[2].left -= 8.0f;
  indented_and_overhang.rects[3].left -= 8.0f;
  EXPECT_FALSE(Accepts(indented_and_overhang));
}

TEST_F(Leg015Tc01509Test, NonProseArabicTableControlIsAccepted) {
  const Fixture table = UnruledArabicTableControl();
  EXPECT_TRUE(Accepts(table));
  EXPECT_TRUE(Accepts(table.WithoutText()));
  // One wide justified Arabic prose column beside a tabular numeric/code column
  // is still a table, not two-column prose.
  Fixture mixed;
  for (int row = 0; row < 6; ++row) {
    const float shrink = row == 5 ? 80.0f : 0.0f;
    mixed.Add(Line(300.0f + shrink, 500.0f, row),
              L"\u062A\u0644\u062A\u0632\u0645 \u0643\u0627\u0641\u0629 \u0627\u0644\u0628\u0646\u0648\u0643 \u0627\u0644\u0645\u062D\u0644\u064A\u0629 \u0628\u0627\u0644\u062A\u0639\u0644\u064A\u0645\u0627\u062A");
    mixed.Add(Line(80.0f, 140.0f, row), row % 2 == 0 ? L"SAR" : L"2.78%");
  }
  EXPECT_TRUE(Accepts(mixed));
}

TEST_F(Leg015Tc01509Test, PipeOrUnderlineWithoutRulesIsNotATable) {
  Fixture piped = UnruledArabicTableControl();
  piped.texts[0] += L" |";
  EXPECT_FALSE(Accepts(piped));
  EXPECT_TRUE(Accepts(piped, {RuleBelow(1, 50.0f, 500.0f),
                              RuleBelow(3, 50.0f, 500.0f)}));

  Fixture underlined = UnruledArabicTableControl();
  underlined.texts[0] = L"____";
  EXPECT_FALSE(Accepts(underlined));

  Fixture leaders = UnruledArabicTableControl();
  leaders.texts[1] = L"..........";
  EXPECT_FALSE(Accepts(leaders));
}

// TC-015-10 / NarrowColumnJustifiedProse_Fixture2: two narrow columns of
// justified Arabic prose with 3-5 tokens per line. Each column is 64 pt wide
// (8 pt lines -> kJustifiedMinWidthHeightRatio * 8 = 56 pt minimum) with a 56 pt
// gutter, so the columns are narrow but still prose-wide.
class Leg015Tc01510Test : public ::testing::Test {
 protected:
  static constexpr float kRightLeft = 320.0f;
  static constexpr float kRightRight = 384.0f;
  static constexpr float kLeftLeft = 200.0f;
  static constexpr float kLeftRight = 264.0f;

  static std::wstring ArabicTokens(size_t count, size_t seed) {
    static constexpr const wchar_t* kWords[] = {
        L"\u0627\u0644\u0628\u0646\u0643",
        L"\u0627\u0644\u0645\u0631\u0643\u0632\u064A",
        L"\u064A\u0642\u0648\u0645",
        L"\u0628\u0625\u062F\u0631\u0627\u062C",
        L"\u0627\u0644\u0628\u064A\u0627\u0646\u0627\u062A",
        L"\u0627\u0644\u0648\u0627\u0631\u062F\u0629",
        L"\u0645\u0646",
        L"\u0627\u0644\u0645\u0624\u0633\u0633\u0627\u062A",
        L"\u0627\u0644\u0645\u0627\u0644\u064A\u0629",
        L"\u0641\u064A",
    };
    constexpr size_t kWordCount = sizeof(kWords) / sizeof(kWords[0]);
    std::wstring text;
    for (size_t i = 0; i < count; ++i) {
      if (i > 0) {
        text.push_back(L' ');
      }
      text += kWords[(seed + i) % kWordCount];
    }
    return text;
  }

  // |tokens_per_line| Arabic tokens in each line of both columns. Every line but
  // the last is flush with both column edges; the last is ragged. |jitter|
  // moves the left edge of every body line whose row is in |jitter_rows|.
  static Fixture NarrowJustifiedColumns(size_t tokens_per_line = 4,
                                        int rows = 6,
                                        float jitter = 0.0f,
                                        const std::vector<int>& jitter_rows = {}) {
    Fixture fixture;
    for (int row = 0; row < rows; ++row) {
      const bool last = row == rows - 1;
      float edge_shift = last ? 24.0f : 0.0f;
      for (int jittered : jitter_rows) {
        if (jittered == row) {
          edge_shift = jitter;
        }
      }
      const size_t seed = static_cast<size_t>(row) * 3;
      fixture.Add(Line(kRightLeft + edge_shift, kRightRight, row),
                  ArabicTokens(tokens_per_line, seed));
      fixture.Add(Line(kLeftLeft + edge_shift, kLeftRight, row),
                  ArabicTokens(tokens_per_line, seed + 1));
    }
    return fixture;
  }

  // The same geometry with every token its own PDF text object (4 pt word
  // gaps), as produced by justified text that PDF writers emit word by word.
  static Fixture TokenFragmentedNarrowColumns(size_t tokens_per_line = 4,
                                              int rows = 6) {
    Fixture fixture;
    const float token_width =
        (kRightRight - kRightLeft - 4.0f * static_cast<float>(tokens_per_line - 1)) /
        static_cast<float>(tokens_per_line);
    for (int row = 0; row < rows; ++row) {
      const bool last = row == rows - 1;
      const size_t used = last ? tokens_per_line - 1 : tokens_per_line;
      for (size_t t = 0; t < used; ++t) {
        const float offset = static_cast<float>(t) * (token_width + 4.0f);
        const std::wstring token = ArabicTokens(1, static_cast<size_t>(row) + t);
        fixture.Add(Line(kRightRight - offset - token_width,
                         kRightRight - offset, row),
                    token);
        fixture.Add(Line(kLeftRight - offset - token_width,
                         kLeftRight - offset, row),
                    token);
      }
    }
    return fixture;
  }

  static Rules OneRule() { return {RuleBelow(2, kLeftLeft, kRightRight)}; }
  static Rules GridRules() {
    return {RuleBelow(1, kLeftLeft, kRightRight),
            RuleBelow(3, kLeftLeft, kRightRight)};
  }

  static columns::TableRegionDecision Evaluate(const Fixture& fixture,
                                               const Rules& rules = {}) {
    return columns::EvaluateTableRegion(fixture.rects,
                                        AllIndices(fixture.rects.size()), rules,
                                        kGatePageWidth, fixture.texts);
  }
};

TEST_F(Leg015Tc01510Test, NarrowJustifiedColumnsRejectedWithOnePenalty) {
  for (size_t tokens : {3u, 4u, 5u}) {
    SCOPED_TRACE(tokens);
    const Fixture prose = NarrowJustifiedColumns(tokens);

    const columns::TableRegionDecision none = Evaluate(prose);
    EXPECT_FALSE(none.accepted);
    EXPECT_EQ(none.column_count, 2u);
    EXPECT_EQ(none.interior_rules, 0u);
    EXPECT_EQ(none.justified_columns, 2u);
    EXPECT_TRUE(none.multi_col_justified_prose);
    EXPECT_TRUE(none.prose_penalty_applied);
    EXPECT_NEAR(none.score_before_penalty - none.score,
                columns::kJustifiedPenalty, 1e-5f);

    const columns::TableRegionDecision one = Evaluate(prose, OneRule());
    EXPECT_FALSE(one.accepted);
    EXPECT_EQ(one.interior_rules, 1u);
    EXPECT_LT(one.interior_rules, columns::kGridMinInteriorRules);
    EXPECT_EQ(one.justified_columns, 2u);
    EXPECT_TRUE(one.prose_penalty_applied);
    EXPECT_NEAR(one.score_before_penalty - one.score,
                columns::kJustifiedPenalty, 1e-5f);
    EXPECT_NEAR(one.score,
                columns::kTableBaseScore + columns::kInteriorRuleBonus -
                    columns::kJustifiedPenalty,
                1e-5f);

    // Without text only geometry is left: the two flush columns are prose.
    EXPECT_FALSE(Accepts(prose.WithoutText()));
    EXPECT_FALSE(Accepts(prose.WithoutText(), OneRule()));
  }
}

TEST_F(Leg015Tc01510Test, NarrowJustifiedColumnsAcceptedAsRuledGrid) {
  for (size_t tokens : {3u, 4u, 5u}) {
    SCOPED_TRACE(tokens);
    const Fixture prose = NarrowJustifiedColumns(tokens);
    const columns::TableRegionDecision grid = Evaluate(prose, GridRules());
    EXPECT_TRUE(grid.accepted);
    EXPECT_EQ(grid.interior_rules, 2u);
    EXPECT_GE(grid.interior_rules, columns::kGridMinInteriorRules);
    EXPECT_FALSE(grid.multi_col_justified_prose);
    EXPECT_FALSE(grid.whole_region_prose);
    EXPECT_FALSE(grid.prose_penalty_applied);
    EXPECT_NEAR(grid.score,
                columns::kTableBaseScore + 2.0f * columns::kInteriorRuleBonus,
                1e-5f);
    EXPECT_TRUE(Accepts(prose.WithoutText(), GridRules()));
  }
}

TEST_F(Leg015Tc01510Test, PageWideAndPerimeterRulesDoNotLiftTheNarrowVeto) {
  const Fixture prose = NarrowJustifiedColumns(4);
  EXPECT_FALSE(Accepts(prose, {RuleBelow(1, 0.0f, kGatePageWidth),
                               RuleBelow(3, 0.0f, kGatePageWidth)}));
  // Two short rules covering only one column do not span half the region.
  EXPECT_FALSE(Accepts(prose, {RuleBelow(1, kLeftLeft, kLeftRight),
                               RuleBelow(3, kLeftLeft, kLeftRight)}));
}

TEST_F(Leg015Tc01510Test, TokenFragmentedNarrowColumnsAreStillProse) {
  for (size_t tokens : {3u, 4u, 5u}) {
    SCOPED_TRACE(tokens);
    const Fixture prose = TokenFragmentedNarrowColumns(tokens);
    const columns::TableRegionDecision none = Evaluate(prose);
    // 4 pt word gaps are below kMinGutterAbsolute, so the one-word objects
    // merge back into two columns and the words are summed per visual line.
    EXPECT_EQ(none.column_count, 2u);
    EXPECT_EQ(none.justified_columns, 2u);
    EXPECT_FALSE(none.accepted);
    EXPECT_TRUE(none.prose_penalty_applied);
    EXPECT_NEAR(none.score_before_penalty - none.score,
                columns::kJustifiedPenalty, 1e-5f);
    EXPECT_FALSE(Accepts(prose, OneRule()));
    EXPECT_TRUE(Accepts(prose, GridRules()));
  }
}

TEST_F(Leg015Tc01510Test, EdgeJitterWithinToleranceStaysProse) {
  // 3 pt < kJustifiedEdgeTolerance on every body line.
  const Fixture prose = NarrowJustifiedColumns(4, 6, 3.0f, {0, 1, 2, 3, 4});
  EXPECT_LT(3.0f, columns::kJustifiedEdgeTolerance);
  EXPECT_FALSE(Accepts(prose));
}

TEST_F(Leg015Tc01510Test, RaggedNarrowColumnsAreNotJustifiedProse) {
  // 3 of 5 body lines are 10 pt off the median left edge (0.40 flush, below
  // kJustifiedFlushRatio): ragged text beside ragged text is not vetoed.
  const Fixture ragged = NarrowJustifiedColumns(4, 6, 10.0f, {0, 2, 4});
  const columns::TableRegionDecision decision = Evaluate(ragged);
  EXPECT_EQ(decision.justified_columns, 0u);
  EXPECT_FALSE(decision.prose_penalty_applied);
  EXPECT_TRUE(decision.accepted);
}

TEST_F(Leg015Tc01510Test, NonProseNarrowColumnsAreTables) {
  // Same geometry, numeric / code cells: not wordy, so never prose.
  Fixture numeric;
  static constexpr const wchar_t* kCells[] = {L"SAR 1,200", L"2.78%",
                                              L"EUR 35", L"10/12/2023"};
  for (int row = 0; row < 6; ++row) {
    const float shrink = row == 5 ? 24.0f : 0.0f;
    numeric.Add(Line(kRightLeft + shrink, kRightRight, row), kCells[row % 4]);
    numeric.Add(Line(kLeftLeft + shrink, kLeftRight, row),
                kCells[(row + 1) % 4]);
  }
  const columns::TableRegionDecision decision = Evaluate(numeric);
  EXPECT_EQ(decision.justified_columns, 0u);
  EXPECT_FALSE(decision.prose_penalty_applied);
  EXPECT_TRUE(decision.accepted);
  EXPECT_TRUE(Accepts(numeric, OneRule()));
  EXPECT_TRUE(Accepts(numeric, GridRules()));
}

TEST_F(Leg015Tc01510Test, TooFewTokensOrTooNarrowIsNotProse) {
  // Two tokens per line is below kJustifiedMinWords: a label/value table.
  const Fixture two_tokens = NarrowJustifiedColumns(2);
  EXPECT_LT(2u, columns::kJustifiedMinWords);
  EXPECT_TRUE(Accepts(two_tokens));

  // A column narrower than kJustifiedMinWidthHeightRatio line heights is a
  // data column even when its text is wordy.
  Fixture too_narrow;
  for (int row = 0; row < 6; ++row) {
    const float shrink = row == 5 ? 12.0f : 0.0f;
    too_narrow.Add(Line(340.0f + shrink, 384.0f, row), ArabicTokens(4, row));
    too_narrow.Add(Line(220.0f + shrink, 264.0f, row),
                   ArabicTokens(4, row + 1));
  }
  EXPECT_LT(384.0f - 340.0f, columns::kJustifiedMinWidthHeightRatio * 8.0f);
  EXPECT_TRUE(Accepts(too_narrow));
}

TEST_F(Leg015Tc01510Test, TwoLinesAreBelowMinJustifiedLines) {
  const Fixture short_block = NarrowJustifiedColumns(4, 2);
  EXPECT_LT(2u, columns::kMinJustifiedLines);
  EXPECT_FALSE(Evaluate(short_block).prose_penalty_applied);
}

// TC-015-11 / SingleColumnNumberedList_Fixture5 and TC-015-13 /
// ShortLineBulletsAndVerse_Vetoed: single-column lists must never be a table,
// however their markers are segmented, while real multi-column tables with the
// same line geometry still are.
class Leg015Tc01511Tc01513Test : public ::testing::Test {
 protected:
  static constexpr float kMarkerLeft = 480.0f;
  static constexpr float kMarkerRight = 492.0f;
  static constexpr float kBodyRight = 470.0f;

  static columns::TableRegionDecision Evaluate(const Fixture& fixture,
                                               const Rules& rules = {}) {
    return columns::EvaluateTableRegion(fixture.rects,
                                        AllIndices(fixture.rects.size()), rules,
                                        kGatePageWidth, fixture.texts);
  }

  // Arabic list items. Each body is long enough to wrap, so the item spans
  // rows [row, row + 1] with a ragged second line, as in the CBK circulars.
  static const std::vector<std::wstring>& Bodies() {
    static const std::vector<std::wstring> bodies = {
        L"\u062A\u0642\u062F\u064A\u0645 \u0627\u0644\u0637\u0644\u0628 \u0625\u0644\u0649 \u0627\u0644\u0628\u0646\u0643 \u0627\u0644\u0645\u0631\u0643\u0632\u064A",
        L"\u0646\u0633\u062E\u0629 \u0645\u0646 \u0628\u0637\u0627\u0642\u0629 \u0627\u0644\u062A\u0639\u0631\u064A\u0641 \u0627\u0644\u0648\u0637\u0646\u064A\u0629",
        L"\u0634\u0647\u0627\u062F\u0629 \u0645\u0646 \u0627\u0644\u0645\u0624\u0633\u0633\u0629 \u0627\u0644\u0645\u0627\u0644\u064A\u0629 \u0627\u0644\u0645\u0639\u0646\u064A\u0629",
        L"\u0627\u0644\u0642\u0648\u0627\u0626\u0645 \u0627\u0644\u0645\u0627\u0644\u064A\u0629 \u0627\u0644\u0645\u062F\u0642\u0642\u0629 \u0644\u0644\u0633\u0646\u0629",
    };
    return bodies;
  }

  static const std::vector<std::wstring>& ArabicMarkers() {
    static const std::vector<std::wstring> markers = {
        L"\u0623 -",  // alef, dash
        L"\u0628 -",  // beh, dash
        L"\u062C -",  // jeem, dash
        L"\u062F -",  // dal, dash
    };
    return markers;
  }

  // Fixture 5: marker and body are one text object per line ("1. ..."), so the
  // region is a single column from the start.
  static Fixture SingleObjectList(const std::vector<std::wstring>& markers,
                                  int rows_per_item = 2) {
    Fixture fixture;
    for (size_t i = 0; i < markers.size(); ++i) {
      const int row = static_cast<int>(i) * rows_per_item;
      fixture.Add(Line(100.0f, 492.0f, row),
                  markers[i] + L" " + Bodies()[i % Bodies().size()]);
      fixture.Add(Line(180.0f + 12.0f * static_cast<float>(i), 492.0f,
                       row + 1),
                  L"\u0648\u0641\u0642\u0627 \u0644\u0644\u0636\u0648\u0627\u0628\u0637 "
                  L"\u0627\u0644\u0645\u0639\u0645\u0648\u0644 \u0628\u0647\u0627");
    }
    return fixture;
  }

  // Fixture 5, segmented variant: the marker is its own narrow object at the
  // right margin and the body is a second, wider object on the same baseline.
  static Fixture SplitMarkerList(const std::vector<std::wstring>& markers,
                                 int rows_per_item = 2) {
    Fixture fixture;
    for (size_t i = 0; i < markers.size(); ++i) {
      const int row = static_cast<int>(i) * rows_per_item;
      fixture.Add(Line(kMarkerLeft, kMarkerRight, row), markers[i]);
      fixture.Add(Line(100.0f, kBodyRight, row),
                  Bodies()[i % Bodies().size()]);
      fixture.Add(Line(180.0f + 12.0f * static_cast<float>(i), kBodyRight,
                       row + 1),
                  L"\u0648\u0641\u0642\u0627 \u0644\u0644\u0636\u0648\u0627\u0628\u0637 "
                  L"\u0627\u0644\u0645\u0639\u0645\u0648\u0644 \u0628\u0647\u0627");
    }
    return fixture;
  }

  // TC-015-13: one short bullet per line at an even step.
  static Fixture ShortBullets(bool separate_marker, int count = 5) {
    Fixture fixture;
    for (int row = 0; row < count; ++row) {
      const std::wstring body = Bodies()[static_cast<size_t>(row) % 4];
      const float left = 330.0f + 14.0f * static_cast<float>(row % 3);
      if (separate_marker) {
        fixture.Add(Line(kMarkerLeft, kMarkerLeft + 8.0f, row), L"\u2212");
        fixture.Add(Line(left - 8.0f, kMarkerLeft - 6.0f, row), body);
      } else {
        fixture.Add(Line(left, kMarkerLeft + 8.0f, row), L"\u2212 " + body);
      }
    }
    return fixture;
  }

  // Control: a label column, a note column and a value column, one row per
  // item at the same line step as the lists above.
  static Fixture ThreeColumnTable(int rows = 5) {
    Fixture fixture;
    for (int row = 0; row < rows; ++row) {
      fixture.Add(Line(420.0f - 20.0f * static_cast<float>(row % 3), 492.0f,
                       row),
                  Bodies()[static_cast<size_t>(row) % 4]);
      fixture.Add(Line(250.0f, 330.0f - 15.0f * static_cast<float>(row % 2),
                       row),
                  L"\u0645\u0633\u062A\u0646\u062F\u0627\u062A \u0645\u0637\u0644\u0648\u0628\u0629");
      fixture.Add(Line(100.0f, 160.0f, row), row % 2 == 0 ? L"2.78%" : L"SAR");
    }
    return fixture;
  }
};

TEST_F(Leg015Tc01511Tc01513Test, SingleObjectNumberedListIsOneColumnAndRejected) {
  const std::vector<std::vector<std::wstring>> marker_sets = {
      {L"1.", L"2.", L"3.", L"4."},
      {L"\u0661.", L"\u0662.", L"\u0663.", L"\u0664."},  // Arabic-Indic digits
      {L"(1)", L"(2)", L"(3)", L"(4)"},
      ArabicMarkers(),
  };
  for (const std::vector<std::wstring>& markers : marker_sets) {
    const Fixture list = SingleObjectList(markers);
    const columns::TableRegionDecision decision = Evaluate(list);
    EXPECT_EQ(decision.column_count, 1u);
    EXPECT_FALSE(decision.accepted);
    EXPECT_FALSE(decision.prose_penalty_applied);
    EXPECT_FALSE(Accepts(list.WithoutText()));
    // One column is never a grid, whatever rules are drawn through it.
    EXPECT_FALSE(Accepts(list, {RuleBelow(1, 100.0f, 492.0f),
                                RuleBelow(3, 100.0f, 492.0f)}));
  }
}

TEST_F(Leg015Tc01511Tc01513Test, SplitMarkerNumberedListIsRejected) {
  const std::vector<std::vector<std::wstring>> marker_sets = {
      {L"1.", L"2.", L"3.", L"4."},
      {L"\u0661.", L"\u0662.", L"\u0663.", L"\u0664."},
      {L"(1)", L"(2)", L"(3)", L"(4)"},
      {L"1-", L"2-", L"3-", L"4-"},
      {L"1 -", L"2 -", L"3 -", L"4 -"},
      ArabicMarkers(),  // "alef -": the terminator follows a space
  };
  for (const std::vector<std::wstring>& markers : marker_sets) {
    SCOPED_TRACE(static_cast<int>(&markers - marker_sets.data()));
    const Fixture list = SplitMarkerList(markers);
    const columns::TableRegionDecision decision = Evaluate(list);
    // The marker stays its own narrow column, but it is not a substantive one.
    EXPECT_EQ(decision.column_count, 2u);
    EXPECT_FALSE(decision.accepted);
    EXPECT_FALSE(Accepts(list, {RuleBelow(2, 100.0f, 492.0f)}));
    EXPECT_FALSE(Accepts(list.WithoutText()));
  }
}

TEST_F(Leg015Tc01511Tc01513Test, SplitMarkerListBecomesATableOnlyWithGridRules) {
  const Fixture list = SplitMarkerList({L"1.", L"2.", L"3.", L"4."});
  const columns::TableRegionDecision grid =
      Evaluate(list, {RuleBelow(1, 100.0f, 492.0f), RuleBelow(3, 100.0f, 492.0f),
                      RuleBelow(5, 100.0f, 492.0f)});
  EXPECT_GE(grid.interior_rules, columns::kGridMinInteriorRules);
  EXPECT_TRUE(grid.accepted);
}

TEST_F(Leg015Tc01511Tc01513Test, NumberedListWithIndentedSubItemsIsRejectedWithText) {
  // Level-1 markers at the right margin, level-2 markers 24 pt further in: the
  // markers form two narrow columns beside the body column.
  Fixture list;
  for (int i = 0; i < 4; ++i) {
    const int row = i * 2;
    const bool nested = i % 2 == 1;
    const float marker_left = nested ? 456.0f : 480.0f;
    list.Add(Line(marker_left, marker_left + 12.0f, row),
             nested ? L"\u0623 -" : L"1.");
    list.Add(Line(100.0f, marker_left - 8.0f, row), Bodies()[i % 4]);
    list.Add(Line(180.0f, marker_left - 8.0f, row + 1),
             L"\u0648\u0641\u0642\u0627 \u0644\u0644\u0636\u0648\u0627\u0628\u0637 "
             L"\u0627\u0644\u0645\u0639\u0645\u0648\u0644 \u0628\u0647\u0627");
  }
  EXPECT_FALSE(Accepts(list));
}

TEST_F(Leg015Tc01511Tc01513Test, MultiColumnTableControlsAreAccepted) {
  const Fixture table = ThreeColumnTable();
  EXPECT_TRUE(Accepts(table));
  EXPECT_TRUE(Accepts(table.WithoutText()));
  EXPECT_TRUE(Accepts(table, {RuleBelow(1, 100.0f, 492.0f)}));

  // A marker column of bare numbers (data, not "1.") beside text is a table.
  Fixture numbered_rows;
  for (int row = 0; row < 5; ++row) {
    numbered_rows.Add(Line(kMarkerLeft, kMarkerRight, row),
                      std::to_wstring(row + 1));
    numbered_rows.Add(Line(100.0f, kBodyRight - 20.0f * static_cast<float>(row % 3),
                           row),
                      Bodies()[static_cast<size_t>(row) % 4]);
  }
  EXPECT_TRUE(Accepts(numbered_rows));
}

TEST_F(Leg015Tc01511Tc01513Test, ShortLineBulletsAtEvenStepAreRejected) {
  for (bool separate_marker : {false, true}) {
    SCOPED_TRACE(separate_marker);
    const Fixture bullets = ShortBullets(separate_marker);
    const columns::TableRegionDecision decision = Evaluate(bullets);
    EXPECT_FALSE(decision.accepted);
    EXPECT_FALSE(decision.prose_penalty_applied);
    EXPECT_FALSE(Accepts(bullets.WithoutText()));
    // Bullets stay vetoed when a decorative rule sits between two items.
    EXPECT_FALSE(Accepts(bullets, {RuleBelow(1, 300.0f, 500.0f)}));
  }
  EXPECT_EQ(Evaluate(ShortBullets(false)).column_count, 1u);
}

TEST_F(Leg015Tc01511Tc01513Test, ShortLineBulletsWithParagraphGapsAreStillRejected) {
  // Uneven steps fail the verse test, but one column is still not a table.
  Fixture bullets;
  const int rows[] = {0, 1, 2, 5, 6};
  for (size_t i = 0; i < 5; ++i) {
    bullets.Add(Line(330.0f + 10.0f * static_cast<float>(i % 3), 500.0f,
                     rows[i]),
                L"\u2212 " + Bodies()[i % 4]);
  }
  EXPECT_FALSE(Accepts(bullets));
  EXPECT_FALSE(Accepts(bullets.WithoutText()));
}

TEST_F(Leg015Tc01511Tc01513Test, VerseHemistichsAtEvenStepAreNotATable) {
  // Two hemistichs per line (sadr and ajuz), three words each, equal width.
  Fixture verse;
  for (int row = 0; row < 6; ++row) {
    verse.Add(Line(300.0f, 440.0f, row), Bodies()[static_cast<size_t>(row) % 2]);
    verse.Add(Line(100.0f, 240.0f, row),
              Bodies()[static_cast<size_t>(row + 1) % 2]);
  }
  EXPECT_FALSE(Accepts(verse));
  // The same two columns with a ruled grid are a table.
  EXPECT_TRUE(Accepts(verse, {RuleBelow(1, 100.0f, 440.0f),
                              RuleBelow(3, 100.0f, 440.0f)}));
}

TEST_F(Leg015Tc01511Tc01513Test, ShortListDegenerateSizesAreSafe) {
  // Fewer than three items cannot be an even-step list; one column still fails
  // the two-column test.
  EXPECT_FALSE(Accepts(ShortBullets(false, 2)));
  EXPECT_FALSE(Accepts(ShortBullets(false, 1)));
  EXPECT_FALSE(Accepts(SingleObjectList({L"1."}, 2)));
}

// ---------------------------------------------------------------------------
// LEG-015A / LEG-015B: TC-015-01 (sparse grid), TC-015-02 (top-aligned wrapped
// cell) and TC-015-03 (wide schedule with few rules).

constexpr float kLandscapePageWidth = 842.0f;

// A box 8 pt high centred on |center_y|.
CFX_FloatRect CellBox(float left, float right, float center_y) {
  return CFX_FloatRect(left, center_y - 4.0f, right, center_y + 4.0f);
}

// Width of a text cell: wide enough for |text|, at most |max_width|.
float CellWidth(const std::wstring& text, float max_width) {
  return std::min(max_width, 10.0f + 6.0f * static_cast<float>(text.size()));
}

struct SlotSpec {
  float right;
  float width;  // the slot is [right - width, right]
};

// Rows of |slots.size()| cells, right to left (slot 0 is the rightmost). An
// empty string is an empty cell. Cells are right aligned in their slot unless
// |full_width| is set. Returns the fixture in stream order: row by row, cells
// right to left unless |left_to_right|.
Fixture BuildRows(const std::vector<SlotSpec>& slots,
                  const std::vector<std::vector<std::wstring>>& rows,
                  bool full_width = false,
                  bool left_to_right = false) {
  Fixture fixture;
  for (size_t row = 0; row < rows.size(); ++row) {
    const float center_y =
        kFirstTop - 4.0f - static_cast<float>(row) * kLinePitch;
    std::vector<size_t> order(slots.size());
    for (size_t c = 0; c < order.size(); ++c) {
      order[c] = left_to_right ? slots.size() - 1 - c : c;
    }
    for (size_t c : order) {
      const std::wstring& text = rows[row][c];
      if (text.empty()) {
        continue;
      }
      const float width =
          full_width ? slots[c].width : CellWidth(text, slots[c].width);
      fixture.Add(CellBox(slots[c].right - width, slots[c].right, center_y),
                  text);
    }
  }
  return fixture;
}

std::vector<size_t> Iota(size_t count) {
  return AllIndices(count);
}

// The prose planner reads a column at a time. A table must be masked from it.
bool PlannerDrainsColumnMajor(const Fixture& fixture) {
  const std::vector<columns::ReadGroup> groups =
      columns::PlanReadingGroups(fixture.rects, true);
  if (groups.empty()) {
    return false;
  }
  std::vector<size_t> emitted;
  for (const columns::ReadGroup& group : groups) {
    for (const columns::PlannedItem& item : group.items) {
      emitted.push_back(item.index);
    }
  }
  return emitted != Iota(fixture.rects.size());
}

// TC-015-01 / SparseArabicGrid_FixtureF: five columns of 140 pt, at most two
// rules, and empty cells in the middle column. Column 0 is the rightmost.
const std::vector<SlotSpec>& SparseGridSlots() {
  static const std::vector<SlotSpec> slots = {
      {794.0f, 140.0f}, {638.0f, 140.0f}, {482.0f, 140.0f},
      {326.0f, 140.0f}, {170.0f, 140.0f}};
  return slots;
}

std::vector<std::vector<std::wstring>> SparseGridRows(
    const std::vector<int>& sparse_rows,
    int row_count = 7) {
  const std::wstring header_label = L"\u0627\u0644\u0641\u0631\u0639";
  const std::wstring tunis =
      L"\u062A\u0648\u0646\u0633 \u0627\u0644\u0645\u0642\u0631 "
      L"\u0627\u0644\u0631\u0626\u064A\u0633\u064A";
  const std::wstring sfax = L"\u0641\u0631\u0639 \u0635\u0641\u0627\u0642\u0633";
  std::vector<std::vector<std::wstring>> rows;
  rows.push_back({header_label, L"\u0627\u0644\u0639\u0645\u0644\u0629",
                  L"\u0627\u0644\u0639\u062F\u062F",
                  L"\u0627\u0644\u0645\u0628\u0644\u063A",
                  L"\u0627\u0644\u0633\u0639\u0631"});
  for (int row = 1; row < row_count; ++row) {
    const bool sparse = std::find(sparse_rows.begin(), sparse_rows.end(), row) !=
                        sparse_rows.end();
    if (sparse) {
      rows.push_back({sfax, L"EUR", L"", L"140 500", L"3,3910"});
    } else {
      rows.push_back({tunis, L"SAR", L"125", L"250 000", L"0,8350"});
    }
  }
  return rows;
}

std::vector<size_t> AllRegionIndices(
    const std::vector<std::vector<size_t>>& regions) {
  std::vector<size_t> all;
  for (const std::vector<size_t>& region : regions) {
    all.insert(all.end(), region.begin(), region.end());
  }
  std::sort(all.begin(), all.end());
  return all;
}

TEST(Leg015Tc01501SparseGrid, EmptyMiddleCellsDoNotBreakTheRegion) {
  const std::vector<std::vector<int>> patterns = {
      {2, 4, 6}, {2, 3}, {1, 5}, {0}, {6}, {1, 2, 3, 4}};
  for (const std::vector<int>& sparse_rows : patterns) {
    SCOPED_TRACE(sparse_rows.size());
    // Row 0 is the header and has every cell unless listed (pattern {0}).
    std::vector<std::vector<std::wstring>> rows = SparseGridRows(sparse_rows);
    if (std::find(sparse_rows.begin(), sparse_rows.end(), 0) !=
        sparse_rows.end()) {
      rows[0][2] = L"";
    }
    const Fixture fixture = BuildRows(SparseGridSlots(), rows);
    const std::vector<std::vector<size_t>> regions =
        columns::FindTableRegions(fixture.rects);
    ASSERT_EQ(1u, regions.size());
    EXPECT_EQ(Iota(fixture.rects.size()), AllRegionIndices(regions));
  }
}

TEST(Leg015Tc01501SparseGrid, AcceptedWithZeroOneAndTwoRules) {
  const Fixture fixture = BuildRows(SparseGridSlots(), SparseGridRows({2, 4, 6}));
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(fixture.rects);
  ASSERT_EQ(1u, regions.size());

  const std::vector<Rules> rule_sets = {
      {},
      {RuleBelow(1, 100.0f, 794.0f)},
      {RuleBelow(1, 100.0f, 794.0f), RuleBelow(3, 100.0f, 794.0f)},
  };
  for (size_t n = 0; n < rule_sets.size(); ++n) {
    SCOPED_TRACE(n);
    const columns::TableRegionDecision decision = columns::EvaluateTableRegion(
        fixture.rects, regions[0], rule_sets[n], kLandscapePageWidth,
        fixture.texts);
    EXPECT_TRUE(decision.accepted);
    EXPECT_EQ(n, decision.interior_rules);
    EXPECT_GE(decision.score, columns::kTableLikelihoodThreshold);
    EXPECT_FALSE(decision.prose_penalty_applied);
    EXPECT_NEAR(decision.score,
                columns::kTableBaseScore +
                    columns::kInteriorRuleBonus * static_cast<float>(n),
                1e-5f);
    EXPECT_TRUE(Accepts(fixture.WithoutText(), rule_sets[n],
                        kLandscapePageWidth));
  }
}

TEST(Leg015Tc01501SparseGrid, NumericTokensWithSpacesAndCommasAreData) {
  // "250 000", "140 500", "0,8350" and "3,3910" are data tokens, not list
  // markers, so the numeric columns stay substantive without any rule.
  const Fixture fixture = BuildRows(SparseGridSlots(), SparseGridRows({2, 4, 6}));
  const columns::TableRegionDecision decision = columns::EvaluateTableRegion(
      fixture.rects, Iota(fixture.rects.size()), {}, kLandscapePageWidth,
      fixture.texts);
  EXPECT_TRUE(decision.accepted);
  EXPECT_EQ(5u, decision.column_count);
  EXPECT_EQ(0u, decision.justified_columns);
  // The sparse middle column of bare numbers is still a column.
  const Fixture middle_only = BuildRows(
      SparseGridSlots(), {{L"\u0627\u0644\u0641\u0631\u0639", L"SAR", L"125",
                           L"250 000", L"0,8350"},
                          {L"\u0627\u0644\u0641\u0631\u0639", L"EUR", L"",
                           L"140 500", L"3,3910"},
                          {L"\u0627\u0644\u0641\u0631\u0639", L"SAR", L"125",
                           L"250 000", L"0,8350"},
                          {L"\u0627\u0644\u0641\u0631\u0639", L"EUR", L"126",
                           L"140 500", L"3,3910"}});
  EXPECT_TRUE(Accepts(middle_only, {}, kLandscapePageWidth));
}

TEST(Leg015Tc01501SparseGrid, ReadingOrderIsRowByRowRightToLeft) {
  const Fixture fixture = BuildRows(SparseGridSlots(), SparseGridRows({2, 4, 6}));
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(fixture.rects);
  ASSERT_EQ(1u, regions.size());
  const std::vector<columns::PlannedItem> plan =
      columns::OrderTableRegion(fixture.rects, regions[0]);
  // The stream is already row by row, right to left: the plan is the stream,
  // with the empty cells simply absent.
  EXPECT_EQ(Iota(fixture.rects.size()), Indices(plan));
  std::vector<size_t> starts;
  for (size_t i = 1; i < plan.size(); ++i) {
    starts.push_back(i);
  }
  EXPECT_EQ(starts, ColumnStarts(plan));
}

TEST(Leg015Tc01501SparseGrid, ScrambledStreamIsReadRowByRow) {
  // Same page, stream left to right: every cell must still be read right to
  // left inside its row.
  const Fixture ltr = BuildRows(SparseGridSlots(), SparseGridRows({2, 4, 6}),
                                false, true);
  const Fixture rtl = BuildRows(SparseGridSlots(), SparseGridRows({2, 4, 6}));
  ASSERT_EQ(rtl.rects.size(), ltr.rects.size());
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(ltr.rects);
  ASSERT_EQ(1u, regions.size());
  const std::vector<columns::PlannedItem> plan =
      columns::OrderTableRegion(ltr.rects, regions[0]);
  ASSERT_EQ(ltr.rects.size(), plan.size());
  for (size_t i = 0; i < plan.size(); ++i) {
    EXPECT_EQ(rtl.texts[i], ltr.texts[plan[i].index]) << i;
    EXPECT_EQ(rtl.rects[i].left, ltr.rects[plan[i].index].left) << i;
  }
}

TEST(Leg015Tc01501SparseGrid, MaskedRegionIsNotDrainedColumnMajor) {
  // Cell-wide boxes make every column 140 pt wide with a 16 pt gutter, the
  // layout the prose planner slices column by column.
  Fixture fixture = BuildRows(SparseGridSlots(), SparseGridRows({2, 4, 6}),
                              /*full_width=*/true);
  EXPECT_TRUE(PlannerDrainsColumnMajor(fixture));

  // A title above and a footer below the table.
  fixture.Add(CellBox(300.0f, 600.0f, 740.0f), L"title");
  fixture.Add(CellBox(300.0f, 600.0f, 100.0f), L"footer");
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(fixture.rects);
  ASSERT_EQ(1u, regions.size());
  EXPECT_EQ(fixture.rects.size() - 2, regions[0].size());
  EXPECT_TRUE(columns::IsAcceptedTableRegion(
      fixture.rects, regions[0], {}, kLandscapePageWidth, fixture.texts));

  // ProcessObjectsInColumnOrder hands the prose planner only the objects
  // outside the accepted regions: here the title and the footer.
  Fixture masked;
  std::vector<bool> in_table(fixture.rects.size(), false);
  for (size_t index : regions[0]) {
    in_table[index] = true;
  }
  for (size_t i = 0; i < fixture.rects.size(); ++i) {
    if (!in_table[i]) {
      masked.Add(fixture.rects[i], fixture.texts[i]);
    }
  }
  EXPECT_EQ(2u, masked.rects.size());
  EXPECT_TRUE(columns::PlanReadingGroups(masked.rects, true).empty());
}

TEST(Leg015Tc01501SparseGrid, RowsThatDoNotFitTheSlotsStayOutOfTheGrid) {
  // A row with two of five cells is too sparse to join the grid.
  std::vector<std::vector<std::wstring>> rows = SparseGridRows({});
  rows.insert(rows.begin() + 4, {L"\u0627\u0644\u0641\u0631\u0639", L"", L"",
                                 L"", L"3,3910"});
  const Fixture fixture = BuildRows(SparseGridSlots(), rows);
  // Four full rows (indices 0..19), the thin row (20, 21), three full rows.
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(fixture.rects);
  EXPECT_EQ(2u, regions.size());
  for (size_t index : AllRegionIndices(regions)) {
    EXPECT_NE(20u, index);
    EXPECT_NE(21u, index);
  }

  // A sparse row with a box that straddles two slots does not fit either.
  // Row 2 is sparse: its boxes are indices 10..13, and index 12 is the fourth
  // slot, widened to the left over the fifth.
  Fixture with_straddle = BuildRows(SparseGridSlots(), SparseGridRows({2}));
  with_straddle.rects[12].left -= 100.0f;
  for (size_t index :
       AllRegionIndices(columns::FindTableRegions(with_straddle.rects))) {
    EXPECT_NE(12u, index);
  }
}

TEST(Leg015Tc01501SparseGrid, AGridNeedsTwoFullRows) {
  // Header (full), two sparse rows, a full row, a sparse row: two full rows.
  const Fixture two_full =
      BuildRows(SparseGridSlots(), SparseGridRows({1, 2, 4}, 5));
  const std::vector<std::vector<size_t>> grid =
      columns::FindTableRegions(two_full.rects);
  ASSERT_EQ(1u, grid.size());
  EXPECT_EQ(Iota(two_full.rects.size()), AllRegionIndices(grid));

  // Header (full) and three sparse rows: one full row defines no slots. The
  // three sparse rows are a four-column grid of their own; the header stays
  // out of it.
  const Fixture one_full =
      BuildRows(SparseGridSlots(), SparseGridRows({1, 2, 3}, 4));
  for (size_t index :
       AllRegionIndices(columns::FindTableRegions(one_full.rects))) {
    EXPECT_GE(index, 5u);
  }
}

// TC-015-02 / TopAlignedMultiLine_CAND025: a description cell of two lines,
// each about 4.5 pt off the centre of the single-line cells of its row.
struct WrappedTable {
  Fixture fixture;
  // Indices of every logical row, in the reading order the table must have.
  std::vector<std::vector<size_t>> expected_rows;
  std::vector<size_t> expected_order;
};

WrappedTable BuildWrappedTable(const std::vector<int>& wrapped_rows,
                               float row_pitch = 30.0f,
                               int row_count = 6) {
  static const std::vector<SlotSpec> slots = {
      {780.0f, 180.0f}, {580.0f, 140.0f}, {420.0f, 120.0f}, {280.0f, 120.0f}};
  const std::wstring description_1 =
      L"\u062B\u0644\u0627\u062B\u064A \u0627\u0644\u062A\u0627\u0631\u064A\u062E "
      L"\u0627\u0644\u0645\u0631\u062C\u0639\u064A";
  const std::wstring description_2 = L"\u0646 + 30";
  const std::wstring code = L"330RLABFTT";
  const std::wstring reference = L"30 \u064A\u0648\u0645";
  const std::wstring format = L"XML";

  WrappedTable table;
  for (int row = 0; row < row_count; ++row) {
    const float c = 650.0f - row_pitch * static_cast<float>(row);
    const bool wrapped =
        std::find(wrapped_rows.begin(), wrapped_rows.end(), row) !=
        wrapped_rows.end();
    std::vector<size_t> expected;
    if (wrapped) {
      // Stream order of a PDF writer: the single-line cells first, then the
      // second line, then the first.
      const size_t code_index = table.fixture.rects.size();
      table.fixture.Add(
          CellBox(slots[1].right - CellWidth(code, slots[1].width),
                  slots[1].right, c),
          code);
      table.fixture.Add(
          CellBox(slots[2].right - CellWidth(reference, slots[2].width),
                  slots[2].right, c),
          reference);
      table.fixture.Add(
          CellBox(slots[3].right - CellWidth(format, slots[3].width),
                  slots[3].right, c),
          format);
      const size_t line2 = table.fixture.rects.size();
      table.fixture.Add(
          CellBox(slots[0].right - CellWidth(description_2, slots[0].width),
                  slots[0].right, c - 4.5f),
          description_2);
      const size_t line1 = table.fixture.rects.size();
      table.fixture.Add(
          CellBox(slots[0].right - CellWidth(description_1, slots[0].width),
                  slots[0].right, c + 4.5f),
          description_1);
      expected = {line1, line2, code_index, code_index + 1, code_index + 2};
    } else {
      const size_t first = table.fixture.rects.size();
      const std::wstring* texts[] = {&description_1, &code, &reference, &format};
      for (size_t s = 0; s < 4; ++s) {
        table.fixture.Add(
            CellBox(slots[s].right - CellWidth(*texts[s], slots[s].width),
                    slots[s].right, c),
            *texts[s]);
        expected.push_back(first + s);
      }
    }
    table.expected_order.insert(table.expected_order.end(), expected.begin(),
                                expected.end());
    table.expected_rows.push_back(std::move(expected));
  }
  return table;
}

TEST(Leg015Tc01502TopAligned, WrappedRowsStayInTheRegion) {
  const WrappedTable table = BuildWrappedTable({2, 4});
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(table.fixture.rects);
  ASSERT_EQ(1u, regions.size());
  EXPECT_EQ(Iota(table.fixture.rects.size()), AllRegionIndices(regions));
  EXPECT_TRUE(columns::IsAcceptedTableRegion(
      table.fixture.rects, regions[0], {}, kLandscapePageWidth,
      table.fixture.texts));
}

TEST(Leg015Tc01502TopAligned, WrappedLinesStayBoundToTheirLogicalRow) {
  for (const std::vector<int>& wrapped_rows :
       std::vector<std::vector<int>>{{2}, {2, 4}, {1, 2, 3}, {5}, {}}) {
    SCOPED_TRACE(wrapped_rows.size());
    const WrappedTable table = BuildWrappedTable(wrapped_rows);
    const std::vector<std::vector<size_t>> regions =
        columns::FindTableRegions(table.fixture.rects);
    ASSERT_EQ(1u, regions.size());
    const std::vector<columns::PlannedItem> plan =
        columns::OrderTableRegion(table.fixture.rects, regions[0]);
    EXPECT_EQ(table.expected_order, Indices(plan));
    // Every cell closes its line, so line 2 of the description never joins
    // the line of the code cell.
    ASSERT_EQ(table.expected_order.size(), plan.size());
    EXPECT_FALSE(plan.front().starts_column);
    for (size_t i = 1; i < plan.size(); ++i) {
      EXPECT_TRUE(plan[i].starts_column) << i;
    }
  }
}

TEST(Leg015Tc01502TopAligned, OnlyTheRegionBoxesAreBanded) {
  // A note on the page shares the Y of the second description line. It is
  // not in the region, so it can neither join nor split a row band.
  WrappedTable table = BuildWrappedTable({2});
  const size_t table_size = table.fixture.rects.size();
  table.fixture.Add(CellBox(20.0f, 120.0f, 650.0f - 60.0f - 4.5f), L"note");
  std::vector<size_t> region = Iota(table_size);
  const std::vector<columns::PlannedItem> plan =
      columns::OrderTableRegion(table.fixture.rects, region);
  EXPECT_EQ(table.expected_order, Indices(plan));
}

TEST(Leg015Tc01502TopAligned, TallBoxesAtTightPitchStayInSeparateRows) {
  // 20 pt boxes at an 18 pt row pitch overlap vertically. Their centres are
  // 18 pt apart, farther than 0.6 of the median height, so the rows do not
  // merge into one band.
  Fixture fixture;
  for (int row = 0; row < 5; ++row) {
    const float c = 650.0f - 18.0f * static_cast<float>(row);
    fixture.Add(CFX_FloatRect(320.0f, c - 10.0f, 400.0f, c + 10.0f), L"aa");
    fixture.Add(CFX_FloatRect(100.0f, c - 10.0f, 200.0f, c + 10.0f), L"bb");
  }
  const std::vector<columns::PlannedItem> plan =
      columns::OrderTableRegion(fixture.rects, Iota(fixture.rects.size()));
  EXPECT_EQ(Iota(fixture.rects.size()), Indices(plan));
}

TEST(Leg015Tc01502TopAligned, ControlWithoutWrappedRowsIsUnchanged) {
  const WrappedTable table = BuildWrappedTable({});
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(table.fixture.rects);
  ASSERT_EQ(1u, regions.size());
  const std::vector<columns::PlannedItem> plan =
      columns::OrderTableRegion(table.fixture.rects, regions[0]);
  EXPECT_EQ(Iota(table.fixture.rects.size()), Indices(plan));
  EXPECT_EQ(Iota(table.fixture.rects.size()), table.expected_order);
}

// TC-015-03 / WideTableLowRules_CAND010: four columns of 145 pt, 0 to 2 rules.
const std::vector<SlotSpec>& ScheduleSlots() {
  static const std::vector<SlotSpec> slots = {
      {728.0f, 145.0f}, {567.0f, 145.0f}, {406.0f, 145.0f}, {245.0f, 145.0f}};
  return slots;
}

std::vector<std::vector<std::wstring>> ScheduleRows(int row_count = 8) {
  std::vector<std::vector<std::wstring>> rows;
  rows.push_back({L"\u0627\u0644\u0642\u0637\u0627\u0639 "
                  L"\u0627\u0644\u0627\u0642\u062A\u0635\u0627\u062F\u064A",
                  L"\u0627\u0644\u0631\u0635\u064A\u062F \u0627\u0644\u0642\u0627\u0626\u0645",
                  L"\u0627\u0644\u0645\u062E\u0635\u0635\u0627\u062A "
                  L"\u0627\u0644\u0645\u0643\u0648\u0646\u0629",
                  L"\u0646\u0633\u0628\u0629 \u0627\u0644\u062A\u063A\u0637\u064A\u0629 %"});
  const std::vector<std::wstring> sectors = {
      L"\u0627\u0644\u062A\u062C\u0627\u0631\u0629", L"\u0627\u0644\u0639\u0642\u0627\u0631\u0627\u062A",
      L"\u0627\u0644\u0635\u0646\u0627\u0639\u0629", L"\u0627\u0644\u062E\u062F\u0645\u0627\u062A"};
  for (int row = 1; row < row_count; ++row) {
    rows.push_back({sectors[static_cast<size_t>(row) % 4],
                    std::to_wstring(1000 + 37 * row) + L" 250 000",
                    std::to_wstring(100 + 11 * row) + L" 500",
                    L"85,2"});
  }
  return rows;
}

TEST(Leg015Tc01503WideSchedule, AcceptedWithZeroOneAndTwoRules) {
  const Fixture fixture = BuildRows(ScheduleSlots(), ScheduleRows());
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(fixture.rects);
  ASSERT_EQ(1u, regions.size());
  EXPECT_EQ(Iota(fixture.rects.size()), AllRegionIndices(regions));

  const std::vector<Rules> rule_sets = {
      {},
      {RuleBelow(2, 100.0f, 728.0f)},
      {RuleBelow(2, 100.0f, 728.0f), RuleBelow(4, 100.0f, 728.0f)},
  };
  for (size_t n = 0; n < rule_sets.size(); ++n) {
    SCOPED_TRACE(n);
    const columns::TableRegionDecision decision = columns::EvaluateTableRegion(
        fixture.rects, regions[0], rule_sets[n], kLandscapePageWidth,
        fixture.texts);
    EXPECT_TRUE(decision.accepted);
    EXPECT_EQ(4u, decision.column_count);
    EXPECT_EQ(n, decision.interior_rules);
    EXPECT_EQ(0u, decision.justified_columns);
    EXPECT_FALSE(decision.multi_col_justified_prose);
    EXPECT_FALSE(decision.whole_region_prose);
    EXPECT_FALSE(decision.prose_penalty_applied);
    EXPECT_NEAR(decision.score,
                columns::kTableBaseScore +
                    columns::kInteriorRuleBonus * static_cast<float>(n),
                1e-5f);
  }
}

TEST(Leg015Tc01503WideSchedule, RowsAreEmittedRightToLeft) {
  // Stream order left to right, as a PDF producer may write it.
  const Fixture ltr =
      BuildRows(ScheduleSlots(), ScheduleRows(), false, /*left_to_right=*/true);
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(ltr.rects);
  ASSERT_EQ(1u, regions.size());
  const std::vector<columns::PlannedItem> plan =
      columns::OrderTableRegion(ltr.rects, regions[0]);
  std::vector<size_t> expected;
  for (size_t row = 0; row < 8; ++row) {
    for (size_t c = 0; c < 4; ++c) {
      expected.push_back(row * 4 + (3 - c));  // rightmost cell was written last
    }
  }
  EXPECT_EQ(expected, Indices(plan));
  std::vector<size_t> starts;
  for (size_t i = 1; i < plan.size(); ++i) {
    starts.push_back(i);
  }
  EXPECT_EQ(starts, ColumnStarts(plan));
}

TEST(Leg015Tc01503WideSchedule, WideColumnsAreMaskedFromTheProsePlanner) {
  const Fixture fixture =
      BuildRows(ScheduleSlots(), ScheduleRows(), /*full_width=*/true,
                /*left_to_right=*/false);
  EXPECT_TRUE(PlannerDrainsColumnMajor(fixture));
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(fixture.rects);
  ASSERT_EQ(1u, regions.size());
  EXPECT_EQ(fixture.rects.size(), regions[0].size());
}

TEST(Leg015Tc01503WideSchedule, OneFlushLabelColumnBesideNumbersIsStillATable) {
  // Three-word labels fill the whole 145 pt column, like justified prose. One
  // such column beside numeric columns is a table at every rule count.
  std::vector<std::vector<std::wstring>> rows = ScheduleRows();
  for (size_t row = 1; row < rows.size(); ++row) {
    rows[row][0] =
        L"\u0627\u0644\u0642\u0637\u0627\u0639 \u0627\u0644\u0639\u0642\u0627\u0631\u064A "
        L"\u0627\u0644\u062E\u0627\u0635 \u0627\u0644\u0645\u062D\u0644\u064A "
        L"\u0648\u0627\u0644\u0645\u0634\u0627\u0631\u064A\u0639";
  }
  Fixture fixture = BuildRows(ScheduleSlots(), rows);
  for (size_t i = 0; i < fixture.rects.size(); i += 4) {
    fixture.rects[i].left = ScheduleSlots()[0].right - 145.0f;
  }
  const columns::TableRegionDecision none = columns::EvaluateTableRegion(
      fixture.rects, Iota(fixture.rects.size()), {}, kLandscapePageWidth,
      fixture.texts);
  EXPECT_LE(none.justified_columns, 1u);
  EXPECT_TRUE(none.accepted);
  EXPECT_FALSE(none.prose_penalty_applied);
  EXPECT_TRUE(Accepts(fixture, {RuleBelow(2, 100.0f, 728.0f)},
                      kLandscapePageWidth));
}


// ---------------------------------------------------------------------------
// TC-015-04 / CBK_CollateralTables9And10_RowIndexPairing (LEG-015B).
//
// Kuwait tables 9 and 10: a row number and a label on each of 25 rows, a total
// row whose label has no number, and six amount columns that have no cells on
// the 25 rows (an empty form). Stream order is the one of the PDF: all row
// numbers, then the six amounts of the total row, then the 25 labels, then the
// label of the total row. The page position, not the stream, pairs a number
// with its label.
// ---------------------------------------------------------------------------

constexpr float kScheduleFirstCenter = 565.0f;
constexpr float kSchedulePitch = 15.7f;
constexpr float kScheduleTotalCenter = 175.0f;
constexpr size_t kScheduleRows = 25;
constexpr size_t kScheduleAmounts = 6;

CFX_FloatRect Cell(float left, float right, float center, float height) {
  return CFX_FloatRect(left, center - height * 0.5f, right, center + height * 0.5f);
}

float ScheduleCenter(size_t row) {
  return kScheduleFirstCenter - kSchedulePitch * static_cast<float>(row);
}

struct Schedule {
  Rects rects;
  std::vector<std::wstring> texts;
  // Stream indexes.
  std::vector<size_t> number;  // per row
  std::vector<size_t> label;   // per row
  std::vector<size_t> amount;  // per amount, left to right on the page: right first
  size_t total_label = 0;
};

// |label_drift| moves every label down by that many row pitches.
Schedule BuildSchedule(float label_drift = 0.0f) {
  Schedule schedule;
  for (size_t row = 0; row < kScheduleRows; ++row) {
    schedule.number.push_back(schedule.rects.size());
    schedule.rects.push_back(Cell(492.0f, 498.5f, ScheduleCenter(row), 5.4f));
    schedule.texts.push_back(std::to_wstring(row + 1));
  }
  const float amount_lefts[kScheduleAmounts] = {341.9f, 293.1f, 243.0f,
                                                193.8f, 143.8f, 92.4f};
  for (float left : amount_lefts) {
    schedule.amount.push_back(schedule.rects.size());
    schedule.rects.push_back(Cell(left, left + 3.6f, kScheduleTotalCenter, 5.4f));
    schedule.texts.push_back(L"0");
  }
  const float label_widths[] = {41.0f, 33.0f, 39.0f, 47.0f, 31.0f};
  for (size_t row = 0; row < kScheduleRows; ++row) {
    schedule.label.push_back(schedule.rects.size());
    schedule.rects.push_back(
        Cell(477.0f - label_widths[row % 5], 477.0f,
             ScheduleCenter(row) - label_drift * kSchedulePitch, 8.5f));
    schedule.texts.push_back(L"\u0636\u0645\u0627\u0646\u0627\u062A \u062D\u0643\u0648\u0645\u064A\u0629");
  }
  schedule.total_label = schedule.rects.size();
  // The total label is not right aligned with the labels above it.
  schedule.rects.push_back(Cell(421.2f, 456.2f, kScheduleTotalCenter, 8.7f));
  schedule.texts.push_back(L"\u0627\u0644\u0625\u062C\u0645\u0627\u0644\u0640\u0640\u064A");
  return schedule;
}

Rules ScheduleRules() {
  Rules rules;
  for (size_t row = 0; row <= kScheduleRows; ++row) {
    rules.push_back({ScheduleCenter(row) + kSchedulePitch * 0.5f, 90.0f, 499.0f});
  }
  return rules;
}

constexpr float kPortraitPageWidth = 595.3f;

std::vector<size_t> ExpectedScheduleOrder(const Schedule& schedule) {
  std::vector<size_t> order;
  for (size_t row = 0; row < kScheduleRows; ++row) {
    order.push_back(schedule.number[row]);
    order.push_back(schedule.label[row]);
  }
  order.push_back(schedule.total_label);
  order.insert(order.end(), schedule.amount.begin(), schedule.amount.end());
  return order;
}

TEST(Leg015Tc01504Collateral, TwentySixRowsAreOneTableWithTheTotalRow) {
  const Schedule schedule = BuildSchedule();
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(schedule.rects);
  ASSERT_EQ(1u, regions.size());
  // 25 numbers, 25 labels, the total label and its six amounts.
  EXPECT_EQ(2 * kScheduleRows + 1 + kScheduleAmounts, regions[0].size());
  EXPECT_EQ(Iota(schedule.rects.size()), AllRegionIndices(regions));
}

TEST(Leg015Tc01504Collateral, EveryNumberIsEmittedWithItsOwnLabel) {
  const Schedule schedule = BuildSchedule();
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(schedule.rects);
  ASSERT_EQ(1u, regions.size());
  const std::vector<columns::PlannedItem> plan =
      columns::OrderTableRegion(schedule.rects, regions[0]);
  EXPECT_EQ(ExpectedScheduleOrder(schedule), Indices(plan));
  // Every cell after the first closes the line, so a number and its label are
  // two lines of one row band and the next row cannot start inside them.
  ASSERT_FALSE(plan.empty());
  EXPECT_FALSE(plan.front().starts_column);
  for (size_t i = 1; i < plan.size(); ++i) {
    EXPECT_TRUE(plan[i].starts_column) << i;
  }
}

TEST(Leg015Tc01504Collateral, PairingDoesNotDependOnStreamOrder) {
  const Schedule schedule = BuildSchedule();
  // Reverse the stream: labels and numbers swap places in the stream, rows
  // must still pair by position.
  Rects reversed(schedule.rects.rbegin(), schedule.rects.rend());
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(reversed);
  ASSERT_EQ(1u, regions.size());
  const std::vector<columns::PlannedItem> plan =
      columns::OrderTableRegion(reversed, regions[0]);
  const size_t last = schedule.rects.size() - 1;
  std::vector<size_t> expected;
  for (size_t original : ExpectedScheduleOrder(schedule)) {
    expected.push_back(last - original);
  }
  EXPECT_EQ(expected, Indices(plan));
}

TEST(Leg015Tc01504Collateral, TotalRowAmountsAreCellsOfTheirOwn) {
  const Schedule schedule = BuildSchedule();
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(schedule.rects);
  ASSERT_EQ(1u, regions.size());
  const std::vector<columns::PlannedItem> plan =
      columns::OrderTableRegion(schedule.rects, regions[0]);
  // The last seven items are the label and the amounts, right to left, and
  // none of them shares a line with another: "label000000" is the defect.
  ASSERT_GE(plan.size(), 7u);
  const size_t first_of_total = plan.size() - (1 + kScheduleAmounts);
  EXPECT_EQ(schedule.total_label, plan[first_of_total].index);
  for (size_t i = 0; i < kScheduleAmounts; ++i) {
    EXPECT_EQ(schedule.amount[i], plan[first_of_total + 1 + i].index);
    EXPECT_TRUE(plan[first_of_total + 1 + i].starts_column);
  }
}

TEST(Leg015Tc01504Collateral, RuledScheduleIsAcceptedByTheGate) {
  const Schedule schedule = BuildSchedule();
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(schedule.rects);
  ASSERT_EQ(1u, regions.size());
  EXPECT_TRUE(columns::IsAcceptedTableRegion(schedule.rects, regions[0],
                                             ScheduleRules(),
                                             kPortraitPageWidth,
                                             schedule.texts));
  // Geometry alone reaches the same decision.
  EXPECT_TRUE(columns::IsAcceptedTableRegion(schedule.rects, regions[0],
                                             ScheduleRules(),
                                             kPortraitPageWidth));
}

// Control: two labels that trade places on the page trade rows in the output.
// The pairing follows the page, never the order of the stream.
TEST(Leg015Tc01504Collateral, LabelsThatTradePlacesTradeRows) {
  Schedule schedule = BuildSchedule();
  std::swap(schedule.rects[schedule.label[2]].top,
            schedule.rects[schedule.label[3]].top);
  std::swap(schedule.rects[schedule.label[2]].bottom,
            schedule.rects[schedule.label[3]].bottom);
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(schedule.rects);
  ASSERT_EQ(1u, regions.size());
  const std::vector<size_t> order =
      Indices(columns::OrderTableRegion(schedule.rects, regions[0]));
  std::vector<size_t> expected = ExpectedScheduleOrder(schedule);
  // Rows three and four (0-based 2 and 3) hold the other row's label.
  std::swap(expected[2 * 2 + 1], expected[2 * 3 + 1]);
  EXPECT_EQ(expected, order);
  // The control is not the stream pairing.
  EXPECT_NE(ExpectedScheduleOrder(schedule), order);
}
TEST(Leg015Tc01504Collateral, ASummaryRowNeedsExactlyOneBoxInTheGridColumns) {
  // Two boxes in the label column: a data row, not a total.
  Schedule two_in_grid = BuildSchedule();
  two_in_grid.rects[two_in_grid.amount[0]] =
      Cell(430.0f, 440.0f, kScheduleTotalCenter, 5.4f);
  for (size_t index : AllRegionIndices(
           columns::FindTableRegions(two_in_grid.rects))) {
    EXPECT_NE(two_in_grid.total_label, index);
  }

  // No label in the grid: amounts only.
  Schedule amounts_only = BuildSchedule();
  amounts_only.rects[amounts_only.total_label] =
      Cell(300.0f, 330.0f, kScheduleTotalCenter, 8.7f);
  for (size_t index : AllRegionIndices(
           columns::FindTableRegions(amounts_only.rects))) {
    EXPECT_NE(amounts_only.total_label, index);
    EXPECT_FALSE(index >= amounts_only.amount.front() &&
                 index <= amounts_only.amount.back())
        << index;
  }
}

TEST(Leg015Tc01504Collateral, ARowFarBelowTheGridIsNotASummaryRow) {
  Schedule far_below = BuildSchedule();
  const float far_center = ScheduleCenter(kScheduleRows - 1) - 4.0f * kSchedulePitch;
  far_below.rects[far_below.total_label] =
      Cell(421.2f, 456.2f, far_center, 8.7f);
  for (size_t index : far_below.amount) {
    far_below.rects[index].top = far_center + 2.7f;
    far_below.rects[index].bottom = far_center - 2.7f;
  }
  const std::vector<std::vector<size_t>> regions =
      columns::FindTableRegions(far_below.rects);
  ASSERT_EQ(1u, regions.size());
  EXPECT_EQ(2 * kScheduleRows, regions[0].size());
}

// ---------------------------------------------------------------------------
// TC-015-05 / CBK_SideBySideFormHeaders_AM4_AM5 (LEG-015C).
//
// Forms أ.م (4) and (5): the issuer block is on the right, a reference line
// with a dot leader on the left, and a wide empty gutter between them. The
// stream lists the left cell first (dots, a space, the label, the spaces up to
// the gutter), then the spaces that cross the gutter, then the right label,
// then a lone full stop at the right edge.
// ---------------------------------------------------------------------------

struct HeaderPage {
  Rects rects;
  std::vector<std::wstring> texts;
  std::vector<size_t> all;

  size_t Add(const CFX_FloatRect& rect, const std::wstring& text) {
    const size_t index = rects.size();
    rects.push_back(rect);
    texts.push_back(text);
    all.push_back(index);
    return index;
  }
};

struct HeaderRowIndexes {
  size_t dots = 0;
  size_t dots_space = 0;
  size_t left_label = 0;
  size_t left_spaces = 0;
  size_t gutter_spaces = 0;
  size_t right_label = 0;
  size_t full_stop = 0;  // 0 when absent
};

constexpr float kHeaderHeight = 13.0f;
constexpr wchar_t kDots[] = L"..................................................";
constexpr wchar_t kIssuer[] =
    L"\u0643\u0646\u0628 \u0644\u0627\u062A\u0643\u0648\u0644\u0627 \u064A\u0632\u0643\u0631\u0645\u0644\u0627";
constexpr wchar_t kReference[] = L": \u0629\u0631\u0627\u0634\u0644\u0625\u0627";

HeaderRowIndexes AddFormHeaderRow(HeaderPage* page,
                                  float baseline,
                                  float gutter_left = 195.0f,
                                  float right_left = 419.9f,
                                  bool with_full_stop = false) {
  HeaderRowIndexes row;
  const float top = baseline + kHeaderHeight;
  const float flat = baseline + 3.0f;
  row.dots = page->Add(CFX_FloatRect(71.2f, flat, 153.5f, flat + 0.6f), kDots);
  row.dots_space = page->Add(
      CFX_FloatRect(154.0f, baseline + 1.0f, 157.9f, baseline + 1.0f), L"  ");
  row.left_label =
      page->Add(CFX_FloatRect(162.8f, baseline, gutter_left - 0.5f, top), kReference);
  row.left_spaces = page->Add(
      CFX_FloatRect(gutter_left, baseline + 1.0f, 253.6f, baseline + 1.0f),
      L"                ");
  row.gutter_spaces = page->Add(
      CFX_FloatRect(293.5f, baseline + 1.0f, 437.5f, baseline + 1.0f), L"      ");
  row.right_label = page->Add(CFX_FloatRect(right_left, baseline, 509.5f, top), kIssuer);
  if (with_full_stop) {
    row.full_stop = page->Add(
        CFX_FloatRect(508.4f, baseline + 3.0f, 509.0f, baseline + 3.6f), L".");
  }
  return row;
}

std::vector<size_t> Sorted(std::vector<size_t> values) {
  std::sort(values.begin(), values.end());
  return values;
}

TEST(Leg015Tc01505FormHeader, TwoCellsSplitAcrossTheGutter) {
  HeaderPage page;
  const HeaderRowIndexes first = AddFormHeaderRow(&page, 711.0f);
  const HeaderRowIndexes second = AddFormHeaderRow(&page, 691.0f);
  const std::vector<columns::SideBySideRow> rows =
      columns::FindSideBySideRows(page.rects, page.texts, page.all);
  ASSERT_EQ(2u, rows.size());
  for (const columns::SideBySideRow& row : rows) {
    ASSERT_FALSE(row.right.empty());
    ASSERT_FALSE(row.left.empty());
  }
  // The issuer is the right cell and carries the spaces that cross the gutter,
  // so the line of the left cell never starts with a space.
  const columns::SideBySideRow& top =
      rows[0].right.front() < second.dots ? rows[0] : rows[1];
  EXPECT_EQ(Sorted({first.gutter_spaces, first.right_label, first.left_spaces}),
            top.right);
  EXPECT_EQ(Sorted({first.dots, first.dots_space, first.left_label}), top.left);
}

TEST(Leg015Tc01505FormHeader, LeadingPunctuationStaysWithItsLabel) {
  HeaderPage page;
  const HeaderRowIndexes row =
      AddFormHeaderRow(&page, 691.0f, 195.0f, 421.3f, /*with_full_stop=*/true);
  AddFormHeaderRow(&page, 711.0f);
  const std::vector<columns::SideBySideRow> rows =
      columns::FindSideBySideRows(page.rects, page.texts, page.all);
  ASSERT_EQ(2u, rows.size());
  const columns::SideBySideRow* found = nullptr;
  for (const columns::SideBySideRow& candidate : rows) {
    if (std::find(candidate.right.begin(), candidate.right.end(),
                  row.right_label) != candidate.right.end()) {
      found = &candidate;
    }
  }
  ASSERT_NE(nullptr, found);
  // The full stop at the right edge belongs to the issuer label, not to the
  // reference cell on the other side of the gutter, and the dot leader stays
  // with the reference label.
  EXPECT_NE(found->right.end(),
            std::find(found->right.begin(), found->right.end(), row.full_stop));
  EXPECT_EQ(found->left.end(),
            std::find(found->left.begin(), found->left.end(), row.full_stop));
  EXPECT_NE(found->left.end(),
            std::find(found->left.begin(), found->left.end(), row.dots));
  EXPECT_NE(found->left.end(),
            std::find(found->left.begin(), found->left.end(), row.left_label));
}

TEST(Leg015Tc01505FormHeader, RowsDoNotDependOnTheStreamOrder) {
  HeaderPage page;
  AddFormHeaderRow(&page, 711.0f);
  AddFormHeaderRow(&page, 691.0f);
  const std::vector<columns::SideBySideRow> forward =
      columns::FindSideBySideRows(page.rects, page.texts, page.all);

  HeaderPage reversed;
  reversed.rects.assign(page.rects.rbegin(), page.rects.rend());
  reversed.texts.assign(page.texts.rbegin(), page.texts.rend());
  reversed.all.assign(page.all.begin(), page.all.end());
  const std::vector<columns::SideBySideRow> backward =
      columns::FindSideBySideRows(reversed.rects, reversed.texts, reversed.all);
  ASSERT_EQ(forward.size(), backward.size());
  const size_t last = page.rects.size() - 1;
  size_t forward_cells = 0;
  size_t backward_cells = 0;
  for (const columns::SideBySideRow& row : forward) {
    forward_cells += row.right.size() + row.left.size();
  }
  for (const columns::SideBySideRow& row : backward) {
    backward_cells += row.right.size() + row.left.size();
    for (size_t index : row.right) {
      EXPECT_LE(index, last);
    }
  }
  EXPECT_EQ(forward_cells, backward_cells);
}

TEST(Leg015Tc01505FormHeader, TitleBesideALabelIsARow) {
  // Rows three and four of form (4): a label on the right, a centred title.
  HeaderPage page;
  const size_t label = page.Add(CFX_FloatRect(420.2f, 674.5f, 508.9f, 686.4f), kIssuer);
  const size_t spaces = page.Add(CFX_FloatRect(331.9f, 675.8f, 416.4f, 675.8f), L"      ");
  const size_t title = page.Add(
      CFX_FloatRect(242.2f, 674.8f, 331.9f, 687.8f),
      L"\u0621\u0644\u0627\u0645\u0639\u0644\u0627 \u0628\u0637\u0634 \u0629\u0631\u0643\u0630\u0645");
  const std::vector<columns::SideBySideRow> rows =
      columns::FindSideBySideRows(page.rects, page.texts, page.all);
  ASSERT_EQ(1u, rows.size());
  EXPECT_EQ(Sorted({label, spaces}), rows[0].right);
  EXPECT_EQ(std::vector<size_t>{title}, rows[0].left);
}

// Controls.

TEST(Leg015Tc01505FormHeader, ANarrowGutterIsNotARow) {
  HeaderPage page;
  // 30 pt between the left label and the issuer: under both floors.
  const size_t left = page.Add(CFX_FloatRect(300.0f, 700.0f, 390.0f, 713.0f), kReference);
  page.Add(CFX_FloatRect(420.0f, 700.0f, 509.5f, 713.0f), kIssuer);
  (void)left;
  EXPECT_TRUE(columns::FindSideBySideRows(page.rects, page.texts, page.all).empty());
}

TEST(Leg015Tc01505FormHeader, TheGutterFloorIsMaxOfAbsoluteAndHeightRatio) {
  // Height 13: 4 * 13 = 52 beats the 40 pt floor.
  for (const auto& [gap, expect_row] :
       {std::pair<float, bool>{51.0f, false}, std::pair<float, bool>{53.0f, true}}) {
    HeaderPage page;
    page.Add(CFX_FloatRect(100.0f, 700.0f, 200.0f, 713.0f), kReference);
    page.Add(CFX_FloatRect(200.0f + gap, 700.0f, 300.0f + gap, 713.0f), kIssuer);
    EXPECT_EQ(expect_row,
              !columns::FindSideBySideRows(page.rects, page.texts, page.all).empty())
        << gap;
  }
  // Height 8: the 40 pt absolute floor decides.
  for (const auto& [gap, expect_row] :
       {std::pair<float, bool>{39.0f, false}, std::pair<float, bool>{41.0f, true}}) {
    HeaderPage page;
    page.Add(CFX_FloatRect(100.0f, 700.0f, 200.0f, 708.0f), kReference);
    page.Add(CFX_FloatRect(200.0f + gap, 700.0f, 300.0f + gap, 708.0f), kIssuer);
    EXPECT_EQ(expect_row,
              !columns::FindSideBySideRows(page.rects, page.texts, page.all).empty())
        << gap;
  }
}

TEST(Leg015Tc01505FormHeader, ADotLeaderAloneIsNotACell) {
  // "label ........": the leader far from its label is the label's tail.
  HeaderPage page;
  page.Add(CFX_FloatRect(100.0f, 700.0f, 300.0f, 700.6f), kDots);
  page.Add(CFX_FloatRect(420.0f, 700.0f, 509.5f, 713.0f), kIssuer);
  EXPECT_TRUE(columns::FindSideBySideRows(page.rects, page.texts, page.all).empty());
}

TEST(Leg015Tc01505FormHeader, AListMarkerBesideTextIsNotARow) {
  HeaderPage page;
  page.Add(CFX_FloatRect(100.0f, 700.0f, 300.0f, 713.0f), kIssuer);
  page.Add(CFX_FloatRect(440.0f, 700.0f, 456.0f, 713.0f), L"1.");
  EXPECT_TRUE(columns::FindSideBySideRows(page.rects, page.texts, page.all).empty());
}

TEST(Leg015Tc01505FormHeader, RotatedAndSingleGlyphCellsAreNotLabels) {
  // A rotated column header is taller than wide.
  HeaderPage rotated;
  rotated.Add(CFX_FloatRect(100.0f, 600.0f, 112.0f, 700.0f), kReference);
  rotated.Add(CFX_FloatRect(420.0f, 600.0f, 432.0f, 700.0f), kIssuer);
  EXPECT_TRUE(
      columns::FindSideBySideRows(rotated.rects, rotated.texts, rotated.all).empty());
  // A page that is split per glyph has one letter per object.
  HeaderPage glyphs;
  glyphs.Add(CFX_FloatRect(100.0f, 700.0f, 108.0f, 713.0f), L"\u0628");
  glyphs.Add(CFX_FloatRect(420.0f, 700.0f, 428.0f, 713.0f), L"\u0646");
  EXPECT_TRUE(
      columns::FindSideBySideRows(glyphs.rects, glyphs.texts, glyphs.all).empty());
}

TEST(Leg015Tc01505FormHeader, TheLinesOfAWrappedCellAreNotSplit) {
  // Line one of a two-line header is one cluster (no gutter); line two has a
  // gutter. Taking line two alone would cut the header in the middle.
  HeaderPage page;
  page.Add(CFX_FloatRect(176.0f, 609.0f, 264.0f, 620.0f), kReference);
  page.Add(CFX_FloatRect(275.0f, 609.0f, 363.0f, 620.0f), kIssuer);
  page.Add(CFX_FloatRect(191.0f, 597.0f, 250.0f, 606.0f), kReference);
  page.Add(CFX_FloatRect(292.0f, 597.0f, 346.0f, 606.0f), kIssuer);
  page.Add(CFX_FloatRect(90.0f, 603.0f, 152.0f, 613.0f), kIssuer);
  EXPECT_TRUE(columns::FindSideBySideRows(page.rects, page.texts, page.all).empty());
}

TEST(Leg015Tc01505FormHeader, ThreeCellsAreNotARow) {
  HeaderPage page;
  page.Add(CFX_FloatRect(50.0f, 700.0f, 150.0f, 713.0f), kReference);
  page.Add(CFX_FloatRect(250.0f, 700.0f, 350.0f, 713.0f), kReference);
  page.Add(CFX_FloatRect(450.0f, 700.0f, 550.0f, 713.0f), kIssuer);
  EXPECT_TRUE(columns::FindSideBySideRows(page.rects, page.texts, page.all).empty());
}

TEST(Leg015Tc01505FormHeader, ATableHeaderWithManyLabelsIsNotARow) {
  // bct3 page 3: the first column header sits 60 pt from four others whose own
  // gaps are narrower. That is a ruled table header, not a two-cell form row.
  HeaderPage page;
  page.Add(CFX_FloatRect(531.0f, 700.0f, 558.0f, 713.0f), kIssuer);
  page.Add(CFX_FloatRect(417.0f, 700.0f, 452.0f, 713.0f), kReference);
  page.Add(CFX_FloatRect(300.0f, 700.0f, 390.0f, 713.0f), kReference);
  page.Add(CFX_FloatRect(210.0f, 700.0f, 262.0f, 713.0f), kReference);
  page.Add(CFX_FloatRect(150.0f, 700.0f, 190.0f, 713.0f), kReference);
  EXPECT_TRUE(columns::FindSideBySideRows(page.rects, page.texts, page.all).empty());
}

TEST(Leg015Tc01505FormHeader, ACellOfTwoLabelsIsStillARow) {
  HeaderPage page;
  const size_t right = page.Add(CFX_FloatRect(420.0f, 700.0f, 509.5f, 713.0f), kIssuer);
  const size_t left_a = page.Add(CFX_FloatRect(150.0f, 700.0f, 200.0f, 713.0f), kReference);
  const size_t left_b = page.Add(CFX_FloatRect(210.0f, 700.0f, 260.0f, 713.0f), kReference);
  const std::vector<columns::SideBySideRow> rows =
      columns::FindSideBySideRows(page.rects, page.texts, page.all);
  ASSERT_EQ(1u, rows.size());
  EXPECT_EQ(std::vector<size_t>{right}, rows[0].right);
  EXPECT_EQ(Sorted({left_a, left_b}), Sorted(rows[0].left));
}
TEST(Leg015Tc01505FormHeader, OnlyEligibleObjectsAreRows) {
  HeaderPage page;
  const size_t left = page.Add(CFX_FloatRect(100.0f, 700.0f, 200.0f, 713.0f), kReference);
  const size_t right = page.Add(CFX_FloatRect(420.0f, 700.0f, 509.5f, 713.0f), kIssuer);
  EXPECT_EQ(1u, columns::FindSideBySideRows(page.rects, page.texts, {left, right}).size());
  // A table cell (not eligible) is never moved.
  EXPECT_TRUE(columns::FindSideBySideRows(page.rects, page.texts, {left}).empty());
  // Out-of-range indexes are ignored.
  EXPECT_EQ(1u, columns::FindSideBySideRows(page.rects, page.texts,
                                            {left, right, 99, 100})
                    .size());
}

TEST(Leg015Tc01505FormHeader, BadInputIsHandled) {
  HeaderPage page;
  const size_t left = page.Add(CFX_FloatRect(100.0f, 700.0f, 200.0f, 713.0f), kReference);
  const size_t right = page.Add(CFX_FloatRect(420.0f, 700.0f, 509.5f, 713.0f), kIssuer);
  // The texts must be indexed like the rectangles.
  std::vector<std::wstring> short_texts = {page.texts[0]};
  EXPECT_TRUE(columns::FindSideBySideRows(page.rects, short_texts, {left, right}).empty());
  EXPECT_TRUE(columns::FindSideBySideRows({}, {}, {}).empty());
  EXPECT_TRUE(columns::FindSideBySideRows(page.rects, page.texts, {}).empty());
  // A non-finite rectangle is skipped, not used.
  page.rects[right].left = std::numeric_limits<float>::quiet_NaN();
  EXPECT_TRUE(columns::FindSideBySideRows(page.rects, page.texts, {left, right}).empty());
  // A reversed rectangle is normalised.
  page.rects[right] = CFX_FloatRect(509.5f, 713.0f, 420.0f, 700.0f);
  EXPECT_EQ(1u, columns::FindSideBySideRows(page.rects, page.texts, {left, right}).size());
}

// ---------------------------------------------------------------------------
// TC-015-07 (LEG-015B). A prose paragraph with a compact summary table floated
// beside it, in overlapping vertical bounds. FindColumns rejects the page (the
// table is narrower than a prose column), so the planner used to leave it in
// stream order, where a table cell lands between two lines of the paragraph.
// Layout: paragraph x in [280, 500]; table x in [50, 180] (labels in
// [100, 180], values in [50, 90]); rows are 18 pt apart, row 0 on top.
// ---------------------------------------------------------------------------

constexpr float kProseLeft = 280.0f;
constexpr float kProseRight = 500.0f;

std::vector<size_t> ItemIndices(const columns::ReadGroup& group) {
  return Indices(group.items);
}

struct FloatedPageRects {
  Rects rects;
  std::vector<size_t> prose;
  std::vector<size_t> table;

  size_t AddProse(int row, float left = kProseLeft) {
    rects.push_back(Line(left, kProseRight, row));
    prose.push_back(rects.size() - 1);
    return rects.size() - 1;
  }
  size_t AddTable(float left, float right, int row) {
    rects.push_back(Line(left, right, row));
    table.push_back(rects.size() - 1);
    return rects.size() - 1;
  }
};

// Titles on row 0; two table rows (label + value) on rows 1 and 2 beside
// paragraph lines on rows 1 to 4. The stream alternates paragraph and table.
FloatedPageRects AlternatingFloatedPage() {
  FloatedPageRects page;
  page.AddProse(0, 420.0f);        // 0 paragraph title
  page.AddTable(60.0f, 140.0f, 0);  // 1 table title
  page.AddProse(1);                // 2
  page.AddTable(100.0f, 180.0f, 1);  // 3 label
  page.AddTable(50.0f, 90.0f, 1);    // 4 value
  page.AddProse(2, 300.0f);        // 5
  page.AddTable(100.0f, 180.0f, 2);  // 6 label
  page.AddTable(50.0f, 90.0f, 2);    // 7 value
  page.AddProse(3);                // 8
  page.AddProse(4, 330.0f);        // 9
  return page;
}

size_t Position(const std::vector<size_t>& order, size_t index) {
  return static_cast<size_t>(std::find(order.begin(), order.end(), index) -
                             order.begin());
}

TEST(Leg015Tc01507Floated, ProseAndSummaryTableAreTwoBlocks) {
  const FloatedPageRects page = AlternatingFloatedPage();
  const std::vector<columns::ReadGroup> groups =
      columns::PlanReadingGroups(page.rects, /*rtl_page=*/true);
  ASSERT_EQ(1u, groups.size());
  // The paragraph (stream order), then the table in row bands, right to left.
  EXPECT_EQ((std::vector<size_t>{0, 2, 5, 8, 9, 1, 3, 4, 6, 7}),
            ItemIndices(groups[0]));
  // No table object between two paragraph lines.
  const std::vector<size_t> order = ItemIndices(groups[0]);
  size_t last_prose = 0;
  for (size_t index : page.prose) {
    last_prose = std::max(last_prose, Position(order, index));
  }
  for (size_t index : page.table) {
    EXPECT_GT(Position(order, index), last_prose) << index;
  }
}

TEST(Leg015Tc01507Floated, EachBlockStartsItsOwnLine) {
  const FloatedPageRects page = AlternatingFloatedPage();
  const std::vector<columns::ReadGroup> groups =
      columns::PlanReadingGroups(page.rects, true);
  ASSERT_EQ(1u, groups.size());
  const std::vector<size_t> starts = ColumnStarts(groups[0].items);
  ASSERT_FALSE(starts.empty());
  EXPECT_EQ(0u, starts.front());  // the paragraph
  EXPECT_NE(starts.end(), std::find(starts.begin(), starts.end(), 5u));  // the table
  // Each table cell is a line of its own.
  for (size_t position = 6; position < 10; ++position) {
    EXPECT_NE(starts.end(), std::find(starts.begin(), starts.end(), position));
  }
}

TEST(Leg015Tc01507Floated, EveryObjectAppearsExactlyOnce) {
  const FloatedPageRects page = AlternatingFloatedPage();
  std::vector<size_t> all = Indices(columns::PlanReadingOrder(page.rects, true));
  std::sort(all.begin(), all.end());
  std::vector<size_t> expected(page.rects.size());
  for (size_t i = 0; i < expected.size(); ++i) {
    expected[i] = i;
  }
  EXPECT_EQ(expected, all);
}

TEST(Leg015Tc01507Floated, TableOnTheRightIsReadFirst) {
  // Mirror image: the table is on the right, the paragraph on the left.
  Rects rects;
  rects.push_back(Line(50.0f, 130.0f, 0));    // 0 paragraph title
  rects.push_back(Line(420.0f, 500.0f, 0));   // 1 table title
  rects.push_back(Line(50.0f, 270.0f, 1));    // 2 paragraph
  rects.push_back(Line(440.0f, 500.0f, 1));   // 3 label
  rects.push_back(Line(380.0f, 420.0f, 1));   // 4 value
  rects.push_back(Line(50.0f, 270.0f, 2));    // 5 paragraph
  rects.push_back(Line(440.0f, 500.0f, 2));   // 6 label
  rects.push_back(Line(380.0f, 420.0f, 2));   // 7 value
  rects.push_back(Line(50.0f, 270.0f, 3));    // 8 paragraph
  const std::vector<columns::ReadGroup> groups =
      columns::PlanReadingGroups(rects, true);
  ASSERT_EQ(1u, groups.size());
  EXPECT_EQ((std::vector<size_t>{1, 3, 4, 6, 7, 0, 2, 5, 8}),
            ItemIndices(groups[0]));
}

TEST(Leg015Tc01507Floated, OneObjectPerTableRowIsABlock) {
  FloatedPageRects page;
  page.AddProse(0, 420.0f);
  page.AddProse(1);
  page.AddTable(50.0f, 180.0f, 1);
  page.AddProse(2, 300.0f);
  page.AddTable(50.0f, 180.0f, 2);
  page.AddProse(3);
  const std::vector<columns::ReadGroup> groups =
      columns::PlanReadingGroups(page.rects, true);
  ASSERT_EQ(1u, groups.size());
  EXPECT_EQ((std::vector<size_t>{0, 1, 3, 5, 2, 4}), ItemIndices(groups[0]));
}

TEST(Leg015Tc01507Floated, TableRowsOffTheParagraphBaselinesAreStillABlock) {
  FloatedPageRects page;
  page.AddProse(0, 420.0f);
  page.AddProse(1);
  // Rows between the paragraph's baselines.
  CFX_FloatRect a = Line(100.0f, 180.0f, 1);
  CFX_FloatRect b = Line(100.0f, 180.0f, 2);
  a.Translate(0.0f, -9.0f);
  b.Translate(0.0f, -9.0f);
  page.rects.push_back(a);
  page.table.push_back(page.rects.size() - 1);
  page.AddProse(2, 300.0f);
  page.rects.push_back(b);
  page.table.push_back(page.rects.size() - 1);
  page.AddProse(3);
  const std::vector<columns::ReadGroup> groups =
      columns::PlanReadingGroups(page.rects, true);
  ASSERT_EQ(1u, groups.size());
  EXPECT_EQ((std::vector<size_t>{0, 1, 3, 5, 2, 4}), ItemIndices(groups[0]));
}

TEST(Leg015Tc01507Floated, HeadingAndFooterKeepTheirStreamPosition) {
  Rects rects;
  rects.push_back(Line(50.0f, 500.0f, 0));  // 0 full-width heading
  FloatedPageRects page = AlternatingFloatedPage();
  for (const CFX_FloatRect& rect : page.rects) {
    CFX_FloatRect moved = rect;
    moved.Translate(0.0f, -2.0f * kLinePitch);
    rects.push_back(moved);
  }
  rects.push_back(Line(50.0f, 500.0f, 9));  // 11 full-width footer
  const std::vector<columns::ReadGroup> groups =
      columns::PlanReadingGroups(rects, true);
  ASSERT_EQ(3u, groups.size());
  EXPECT_EQ((std::vector<size_t>{0}), ItemIndices(groups[0]));
  EXPECT_EQ((std::vector<size_t>{1, 3, 6, 9, 10, 2, 4, 5, 7, 8}),
            ItemIndices(groups[1]));
  EXPECT_EQ((std::vector<size_t>{11}), ItemIndices(groups[2]));
}

// Controls.

TEST(Leg015Tc01507Floated, ProseAloneIsNotABlock) {
  FloatedPageRects page;
  page.AddProse(0, 420.0f);
  for (int row = 1; row <= 4; ++row) {
    page.AddProse(row);
  }
  EXPECT_TRUE(columns::PlanReadingGroups(page.rects, true).empty());
}

TEST(Leg015Tc01507Floated, TableAloneIsNotABlock) {
  FloatedPageRects page;
  page.AddTable(60.0f, 140.0f, 0);
  for (int row = 1; row <= 3; ++row) {
    page.AddTable(100.0f, 180.0f, row);
    page.AddTable(50.0f, 90.0f, row);
  }
  EXPECT_TRUE(columns::PlanReadingGroups(page.rects, true).empty());
}

TEST(Leg015Tc01507Floated, AColumnOfMarkersIsNotATable) {
  // Bullets 30 pt to the right of the text: a list, read line by line.
  Rects rects;
  for (int row = 0; row < 5; ++row) {
    rects.push_back(Line(500.0f, 506.0f, row));
    rects.push_back(Line(280.0f, 470.0f, row));
  }
  EXPECT_TRUE(columns::PlanReadingGroups(rects, true).empty());
}

TEST(Leg015Tc01507Floated, ASingleSideLineIsNotATable) {
  FloatedPageRects page;
  page.AddProse(0, 420.0f);
  page.AddProse(1);
  page.AddTable(100.0f, 180.0f, 1);
  page.AddTable(50.0f, 90.0f, 1);
  page.AddProse(2);
  page.AddProse(3);
  EXPECT_TRUE(columns::PlanReadingGroups(page.rects, true).empty());
}

TEST(Leg015Tc01507Floated, ABlockOnEachSideOfTheParagraphIsNotHandled) {
  FloatedPageRects page;
  for (int row = 0; row < 4; ++row) {
    page.AddProse(row, 280.0f);
    page.AddTable(100.0f, 180.0f, row);
    page.AddTable(550.0f, 640.0f, row);
  }
  EXPECT_TRUE(columns::PlanReadingGroups(page.rects, true).empty());
}

TEST(Leg015Tc01507Floated, ANarrowGapIsNotAGutter) {
  FloatedPageRects page;
  page.AddProse(0, 420.0f);
  for (int row = 1; row <= 4; ++row) {
    page.AddProse(row, 280.0f);
  }
  page.AddTable(200.0f, 275.0f, 1);  // 5 pt from the paragraph
  page.AddTable(200.0f, 275.0f, 2);
  EXPECT_TRUE(columns::PlanReadingGroups(page.rects, true).empty());
}

TEST(Leg015Tc01507Floated, AnLtrPageIsLeftAlone) {
  const FloatedPageRects page = AlternatingFloatedPage();
  EXPECT_TRUE(columns::PlanReadingGroups(page.rects, /*rtl_page=*/false).empty());
}

TEST(Leg015Tc01507Floated, TwoProseColumnsStayTwoColumns) {
  // Two wide stacks are the LEG-014 layout, not a floated table.
  Rects rects = TwoColumnsRowWise(4);
  const std::vector<columns::ReadGroup> groups =
      columns::PlanReadingGroups(rects, true);
  ASSERT_EQ(1u, groups.size());
  EXPECT_EQ(rects.size(), ItemIndices(groups[0]).size());
}

TEST(Leg015Tc01507Floated, BadInputIsHandled) {
  FloatedPageRects page = AlternatingFloatedPage();
  page.rects[3].left = std::numeric_limits<float>::quiet_NaN();
  // Not asserted beyond "no crash, every object at most once".
  const std::vector<size_t> order =
      Indices(columns::PlanReadingOrder(page.rects, true));
  std::vector<size_t> sorted = order;
  std::sort(sorted.begin(), sorted.end());
  EXPECT_EQ(sorted.end(), std::adjacent_find(sorted.begin(), sorted.end()));
  EXPECT_TRUE(columns::PlanReadingGroups({}, true).empty());
}

// LEG-015: Step 2 ruled-frame cell partitioning tests.
TEST(Leg015RuledFrameCells, EmitsColumnIndexRowAndSpanningHeadersRtl) {
  // 3-column, 3-row ruled frame:
  //   Row 0 (y=260..300): 3 column-index cells ("1", "2", "3" right-to-left)
  //   Row 1 (y=220..260): spanning super-header across cols 1..2 + right cell
  //   Row 2 (y=160..220): multi-line cell in col 3 (2 baselines) + col 1..2
  const CFX_FloatRect bounds(100.0f, 160.0f, 400.0f, 300.0f);
  const std::vector<CFX_FloatRect> h_rules = {
      CFX_FloatRect(100.0f, 299.5f, 400.0f, 300.0f),
      CFX_FloatRect(100.0f, 259.5f, 400.0f, 260.0f),
      CFX_FloatRect(100.0f, 219.5f, 400.0f, 220.0f),
      CFX_FloatRect(100.0f, 160.0f, 400.0f, 160.5f),
  };
  const std::vector<CFX_FloatRect> v_rules = {
      CFX_FloatRect(100.0f, 160.0f, 100.5f, 300.0f),
      // Interior rule between cols 2 and 3 pauses in Row 1 (colspan super-header).
      CFX_FloatRect(200.0f, 260.0f, 200.5f, 300.0f),
      CFX_FloatRect(200.0f, 160.0f, 200.5f, 220.0f),
      CFX_FloatRect(300.0f, 160.0f, 300.5f, 300.0f),
      CFX_FloatRect(399.5f, 160.0f, 400.0f, 300.0f),
  };
  // Deliberately unsorted stream order:
  //   0: col 3 index "3" (x=140, y=275)
  //   1: col 1 index "1" (x=340, y=275)
  //   2: col 2 index "2" (x=240, y=275)
  //   3: spanning header across x=100..300 (y=235)
  //   4: right header cell x=300..400 (y=235)
  //   5: multi-line cell bottom line in col 3 (x=140, y=175)
  //   6: multi-line cell top line in col 3 (x=140, y=200)
  //   7: blank space object in empty cell col 1 row 2 (x=340, y=185)
  const Rects rects = {
      CFX_FloatRect(140.0f, 272.0f, 150.0f, 282.0f),
      CFX_FloatRect(340.0f, 272.0f, 350.0f, 282.0f),
      CFX_FloatRect(240.0f, 272.0f, 250.0f, 282.0f),
      CFX_FloatRect(160.0f, 232.0f, 240.0f, 242.0f),
      CFX_FloatRect(320.0f, 232.0f, 380.0f, 242.0f),
      CFX_FloatRect(120.0f, 170.0f, 180.0f, 180.0f),
      CFX_FloatRect(120.0f, 195.0f, 180.0f, 205.0f),
      CFX_FloatRect(345.0f, 180.0f, 350.0f, 190.0f),
  };
  const std::vector<std::wstring> texts = {L"3",     L"1",     L"2",  L"Span",
                                           L"Right", L"Line2", L"Line1", L" "};
  const std::vector<size_t> indices = {0, 1, 2, 3, 4, 5, 6, 7};
  const std::vector<columns::PlannedItem> ordered =
      columns::OrderRuledFrameCells(rects, indices, bounds, h_rules, v_rules,
                                    /*rtl=*/true, texts);
  ASSERT_EQ(indices.size(), ordered.size());
  // Row 0 RTL: 1 (idx 1), 2 (idx 2, starts_column), 3 (idx 0, starts_column)
  // Row 1 RTL: Right (idx 4, starts_column), Span (idx 3, starts_column)
  // Row 2 RTL: col 3 multi-line top (idx 6, starts_column) then bottom (idx 5,
  //            same cell -> starts_column = false)
  // Blank-only cell (idx 7) trails without starting a blank line.
  EXPECT_EQ((std::vector<size_t>{1, 2, 0, 4, 3, 6, 5, 7}), Indices(ordered));
  EXPECT_FALSE(ordered[0].starts_column);
  EXPECT_TRUE(ordered[1].starts_column);
  EXPECT_TRUE(ordered[2].starts_column);
  EXPECT_TRUE(ordered[3].starts_column);
  EXPECT_TRUE(ordered[4].starts_column);
  EXPECT_TRUE(ordered[5].starts_column);
  EXPECT_FALSE(ordered[6].starts_column);
  EXPECT_FALSE(ordered[7].starts_column);
}

TEST(Leg015RuledFrameCells, RejectsSingleColumnBoxedProse) {
  const CFX_FloatRect bounds(100.0f, 100.0f, 400.0f, 300.0f);
  const std::vector<CFX_FloatRect> h_rules = {
      CFX_FloatRect(100.0f, 299.5f, 400.0f, 300.0f),
      CFX_FloatRect(100.0f, 200.0f, 400.0f, 200.5f),
      CFX_FloatRect(100.0f, 100.0f, 400.0f, 100.5f),
  };
  // Even with 3 vertical rules, only one column has ink per row -> rejected.
  const std::vector<CFX_FloatRect> v_rules = {
      CFX_FloatRect(100.0f, 100.0f, 100.5f, 300.0f),
      CFX_FloatRect(250.0f, 100.0f, 250.5f, 300.0f),
      CFX_FloatRect(399.5f, 100.0f, 400.0f, 300.0f),
  };
  const Rects rects = {
      CFX_FloatRect(260.0f, 240.0f, 380.0f, 252.0f),
      CFX_FloatRect(260.0f, 140.0f, 380.0f, 152.0f),
  };
  EXPECT_TRUE(columns::OrderRuledFrameCells(rects, {0, 1}, bounds, h_rules,
                                            v_rules, /*rtl=*/true)
                  .empty());
}

TEST(Leg015RuledFrameCells, WrapCenterStaysInItsRowWhenTheRuleDoesNotSpan) {
  // The row rule at y=220 covers the title column only. The wrap's box sticks
  // up across that rule, but its center is in the lower band, so it is emitted
  // with the title and not in the row above.
  const CFX_FloatRect bounds(100.0f, 160.0f, 400.0f, 300.0f);
  const std::vector<CFX_FloatRect> h_rules = {
      CFX_FloatRect(100.0f, 299.5f, 400.0f, 300.0f),
      CFX_FloatRect(100.0f, 259.5f, 400.0f, 260.0f),
      CFX_FloatRect(250.0f, 219.5f, 400.0f, 220.0f),
      CFX_FloatRect(100.0f, 160.0f, 400.0f, 160.5f),
  };
  const std::vector<CFX_FloatRect> v_rules = {
      CFX_FloatRect(100.0f, 160.0f, 100.5f, 300.0f),
      CFX_FloatRect(250.0f, 160.0f, 250.5f, 300.0f),
      CFX_FloatRect(399.5f, 160.0f, 400.0f, 300.0f),
  };
  const Rects rects = {
      CFX_FloatRect(300.0f, 270.0f, 370.0f, 285.0f),
      CFX_FloatRect(140.0f, 270.0f, 210.0f, 285.0f),
      CFX_FloatRect(300.0f, 175.0f, 370.0f, 190.0f),
      CFX_FloatRect(120.0f, 165.0f, 200.0f, 225.0f),
  };
  const std::vector<columns::PlannedItem> ordered =
      columns::OrderRuledFrameCells(rects, {0, 1, 2, 3}, bounds, h_rules,
                                    v_rules, /*rtl=*/true);
  EXPECT_EQ((std::vector<size_t>{0, 1, 2, 3}), Indices(ordered));
}

TEST(Leg015RuledFrameCells, TopAlignedWrapBaselineStaysWithTheCode) {
  // The wrap's center is above the row rule; its baseline is still in the
  // row, so it is emitted with the code and not on the row above.
  const CFX_FloatRect bounds(100.0f, 160.0f, 400.0f, 300.0f);
  const std::vector<CFX_FloatRect> h_rules = {
      CFX_FloatRect(100.0f, 299.5f, 400.0f, 300.0f),
      CFX_FloatRect(100.0f, 259.5f, 400.0f, 260.0f),
      CFX_FloatRect(100.0f, 219.5f, 400.0f, 220.0f),
      CFX_FloatRect(100.0f, 160.0f, 400.0f, 160.5f),
  };
  const std::vector<CFX_FloatRect> v_rules = {
      CFX_FloatRect(100.0f, 160.0f, 100.5f, 300.0f),
      CFX_FloatRect(250.0f, 160.0f, 250.5f, 300.0f),
      CFX_FloatRect(399.5f, 160.0f, 400.0f, 300.0f),
  };
  const Rects rects = {
      CFX_FloatRect(300.0f, 270.0f, 370.0f, 285.0f),
      CFX_FloatRect(140.0f, 270.0f, 210.0f, 285.0f),
      CFX_FloatRect(300.0f, 175.0f, 370.0f, 190.0f),
      CFX_FloatRect(120.0f, 210.0f, 200.0f, 232.0f),
  };
  const std::vector<columns::PlannedItem> ordered =
      columns::OrderRuledFrameCells(rects, {0, 1, 2, 3}, bounds, h_rules,
                                    v_rules, /*rtl=*/true);
  EXPECT_EQ((std::vector<size_t>{0, 1, 2, 3}), Indices(ordered));
}
}  // namespace
