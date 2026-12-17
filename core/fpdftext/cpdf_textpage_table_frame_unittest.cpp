// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_table_frame.h"

#include <vector>

#include <gtest/gtest.h>

namespace {

namespace tf = cpdf_textpage_table_frame;

// Thin filled rects exactly as emitted by Word for bct.pdf page index 1
// (left, bottom, right, top in PDF page space). Horizontal rules are split at
// the column divider (x = 304.0 / 304.49); the vertical dividers are split
// between the header row and the body row.
std::vector<CFX_FloatRect> BctPage2Rules() {
  return {
      // Top rule.
      CFX_FloatRect(70.94f, 280.49f, 304.00f, 280.97f),
      CFX_FloatRect(304.49f, 280.49f, 502.90f, 280.97f),
      // Header bottom rule.
      CFX_FloatRect(70.94f, 248.93f, 304.00f, 249.41f),
      CFX_FloatRect(304.49f, 248.93f, 502.90f, 249.41f),
      // Bottom rule.
      CFX_FloatRect(70.94f, 97.22f, 304.00f, 97.70f),
      CFX_FloatRect(304.49f, 97.22f, 502.90f, 97.70f),
      // Header row vertical rules.
      CFX_FloatRect(70.46f, 249.41f, 70.94f, 280.49f),
      CFX_FloatRect(304.01f, 249.41f, 304.49f, 280.49f),
      CFX_FloatRect(502.90f, 249.41f, 503.38f, 280.49f),
      // Body row vertical rules.
      CFX_FloatRect(70.46f, 97.70f, 70.94f, 248.92f),
      CFX_FloatRect(304.01f, 97.70f, 304.49f, 248.92f),
      CFX_FloatRect(502.90f, 97.70f, 503.38f, 248.92f),
      // Corner squares (not rules: too short).
      CFX_FloatRect(70.46f, 280.49f, 70.94f, 280.97f),
      CFX_FloatRect(502.90f, 280.49f, 503.38f, 280.97f),
  };
}

// Prose line above the table, header cell inside it (PDF page space).
CFX_FloatRect ProseRect() {
  return CFX_FloatRect(104.4f, 290.37f, 469.6f, 304.63f);
}
CFX_FloatRect HeaderCellRect() {
  return CFX_FloatRect(175.2f, 258.57f, 199.5f, 272.65f);
}
CFX_FloatRect OtherHeaderCellRect() {
  return CFX_FloatRect(390.3f, 260.58f, 416.2f, 273.11f);
}

}  // namespace

TEST(CPDFTextPageTableFrameTest, ClassifyRule) {
  EXPECT_EQ(tf::RuleOrientation::kHorizontal,
            tf::ClassifyRule(CFX_FloatRect(0, 0, 100, 0.5f)));
  EXPECT_EQ(tf::RuleOrientation::kVertical,
            tf::ClassifyRule(CFX_FloatRect(0, 0, 0.5f, 100)));
  // Zero thickness (hairline) still counts.
  EXPECT_EQ(tf::RuleOrientation::kHorizontal,
            tf::ClassifyRule(CFX_FloatRect(0, 5, 50, 5)));
  // Too short, too thick, and text-sized boxes are not rules.
  EXPECT_EQ(tf::RuleOrientation::kNone,
            tf::ClassifyRule(CFX_FloatRect(0, 0, 9.0f, 0.5f)));
  EXPECT_EQ(tf::RuleOrientation::kNone,
            tf::ClassifyRule(CFX_FloatRect(0, 0, 100, 3.0f)));
  EXPECT_EQ(tf::RuleOrientation::kNone,
            tf::ClassifyRule(CFX_FloatRect(0, 0, 50, 12)));
  // Unnormalized rects are handled.
  EXPECT_EQ(tf::RuleOrientation::kHorizontal,
            tf::ClassifyRule(CFX_FloatRect(100, 0.5f, 0, 0)));
}

TEST(CPDFTextPageTableFrameTest, MergeCollinearRulesJoinsSmallGaps) {
  const std::vector<CFX_FloatRect> pieces = {
      CFX_FloatRect(70.94f, 280.49f, 304.00f, 280.97f),
      CFX_FloatRect(304.49f, 280.49f, 502.90f, 280.97f),
  };
  const std::vector<CFX_FloatRect> merged =
      tf::MergeCollinearRules(pieces, tf::RuleOrientation::kHorizontal);
  ASSERT_EQ(1u, merged.size());
  EXPECT_FLOAT_EQ(70.94f, merged[0].left);
  EXPECT_FLOAT_EQ(502.90f, merged[0].right);
}

TEST(CPDFTextPageTableFrameTest, MergeCollinearRulesKeepsLargeGaps) {
  const std::vector<CFX_FloatRect> pieces = {
      CFX_FloatRect(0, 10, 50, 10.5f),
      CFX_FloatRect(52.0f, 10, 100, 10.5f),  // gap 2.0 >= kMergeGap
  };
  EXPECT_EQ(2u, tf::MergeCollinearRules(pieces, tf::RuleOrientation::kHorizontal)
                    .size());
}

TEST(CPDFTextPageTableFrameTest, MergeCollinearRulesKeepsParallelRulesApart) {
  const std::vector<CFX_FloatRect> pieces = {
      CFX_FloatRect(0, 10, 100, 10.5f),
      CFX_FloatRect(0, 40, 100, 40.5f),
      CFX_FloatRect(0, 0, 0.5f, 100),  // vertical: dropped
  };
  EXPECT_EQ(2u, tf::MergeCollinearRules(pieces, tf::RuleOrientation::kHorizontal)
                    .size());
  EXPECT_EQ(1u, tf::MergeCollinearRules(pieces, tf::RuleOrientation::kVertical)
                    .size());
}

TEST(CPDFTextPageTableFrameTest, BctTableFormsSingleFrame) {
  const std::vector<CFX_FloatRect> frames = tf::BuildTableFrames(BctPage2Rules());
  ASSERT_EQ(1u, frames.size());
  EXPECT_NEAR(70.46f, frames[0].left, 0.01f);
  EXPECT_NEAR(503.38f, frames[0].right, 0.01f);
  EXPECT_NEAR(97.22f, frames[0].bottom, 0.01f);
  EXPECT_NEAR(280.97f, frames[0].top, 0.01f);
}

TEST(CPDFTextPageTableFrameTest, LoneUnderlinesDoNotFormFrame) {
  const std::vector<CFX_FloatRect> underlines = {
      CFX_FloatRect(100, 500, 300, 500.5f),
      CFX_FloatRect(100, 480, 280, 480.5f),
      CFX_FloatRect(100, 460, 320, 460.5f),
      CFX_FloatRect(100, 440, 260, 440.5f),
  };
  EXPECT_TRUE(tf::BuildTableFrames(underlines).empty());
}

TEST(CPDFTextPageTableFrameTest, UnderlinesPlusOneVerticalDoNotFormFrame) {
  const std::vector<CFX_FloatRect> rects = {
      CFX_FloatRect(100, 500, 300, 500.5f),
      CFX_FloatRect(100, 480, 300, 480.5f),
      CFX_FloatRect(100, 480, 100.5f, 500),  // only one vertical rule
  };
  EXPECT_TRUE(tf::BuildTableFrames(rects).empty());
}

TEST(CPDFTextPageTableFrameTest, DisconnectedRulesDoNotFormFrame) {
  // Two horizontal rules and two vertical rules that never touch each other.
  const std::vector<CFX_FloatRect> rects = {
      CFX_FloatRect(0, 0, 100, 0.5f),     CFX_FloatRect(0, 50, 100, 50.5f),
      CFX_FloatRect(300, 0, 300.5f, 100), CFX_FloatRect(400, 0, 400.5f, 100),
  };
  EXPECT_TRUE(tf::BuildTableFrames(rects).empty());
}

TEST(CPDFTextPageTableFrameTest, IgnoresNonRuleRects) {
  std::vector<CFX_FloatRect> rects = BctPage2Rules();
  rects.push_back(CFX_FloatRect(100, 100, 200, 200));  // filled box, not a rule
  const std::vector<CFX_FloatRect> frames = tf::BuildTableFrames(rects);
  ASSERT_EQ(1u, frames.size());
  EXPECT_NEAR(280.97f, frames[0].top, 0.01f);
}

TEST(CPDFTextPageTableFrameTest, StrokedBoxFormsFrame) {
  // Four hairline segments of a stroked rectangle.
  const std::vector<CFX_FloatRect> rects = {
      CFX_FloatRect(50, 99.75f, 150, 100.25f),
      CFX_FloatRect(50, 199.75f, 150, 200.25f),
      CFX_FloatRect(49.75f, 100, 50.25f, 200),
      CFX_FloatRect(149.75f, 100, 150.25f, 200),
  };
  const std::vector<CFX_FloatRect> frames = tf::BuildTableFrames(rects);
  ASSERT_EQ(1u, frames.size());
  EXPECT_NEAR(49.75f, frames[0].left, 0.01f);
  EXPECT_NEAR(200.25f, frames[0].top, 0.01f);
}

TEST(CPDFTextPageTableFrameTest, TwoSeparateTablesFormTwoFrames) {
  std::vector<CFX_FloatRect> rects = BctPage2Rules();
  // A second grid far below the first.
  const float dy = -300.0f;
  for (const CFX_FloatRect& rule : BctPage2Rules()) {
    rects.push_back(
        CFX_FloatRect(rule.left, rule.bottom + dy, rule.right, rule.top + dy));
  }
  EXPECT_EQ(2u, tf::BuildTableFrames(rects).size());
}

TEST(CPDFTextPageTableFrameTest, FindFrameAtCenter) {
  const std::vector<CFX_FloatRect> frames = tf::BuildTableFrames(BctPage2Rules());
  EXPECT_EQ(-1, tf::FindFrameAtCenter(frames, ProseRect()));
  EXPECT_EQ(0, tf::FindFrameAtCenter(frames, HeaderCellRect()));
  EXPECT_EQ(-1, tf::FindFrameAtCenter({}, HeaderCellRect()));
}

TEST(CPDFTextPageTableFrameTest, BoundaryBetweenProseAndHeaderCell) {
  const std::vector<CFX_FloatRect> frames = tf::BuildTableFrames(BctPage2Rules());
  EXPECT_TRUE(tf::TableBoundaryBetween(frames, ProseRect(), HeaderCellRect()));
  EXPECT_TRUE(tf::TableBoundaryBetween(frames, HeaderCellRect(), ProseRect()));
}

TEST(CPDFTextPageTableFrameTest, NoBoundaryOutsideOrWithinSameFrame) {
  const std::vector<CFX_FloatRect> frames = tf::BuildTableFrames(BctPage2Rules());
  const CFX_FloatRect prose_above = CFX_FloatRect(104.4f, 320.0f, 469.6f, 334.0f);
  EXPECT_FALSE(tf::TableBoundaryBetween(frames, ProseRect(), prose_above));
  EXPECT_FALSE(
      tf::TableBoundaryBetween(frames, HeaderCellRect(), OtherHeaderCellRect()));
}

TEST(CPDFTextPageTableFrameTest, NoBoundaryWithoutFrames) {
  EXPECT_FALSE(tf::TableBoundaryBetween({}, ProseRect(), HeaderCellRect()));
}

TEST(CPDFTextPageTableFrameTest, BoundaryBetweenDifferentFrames) {
  std::vector<CFX_FloatRect> rects = BctPage2Rules();
  const float dy = -300.0f;
  for (const CFX_FloatRect& rule : BctPage2Rules()) {
    rects.push_back(
        CFX_FloatRect(rule.left, rule.bottom + dy, rule.right, rule.top + dy));
  }
  const std::vector<CFX_FloatRect> frames = tf::BuildTableFrames(rects);
  ASSERT_EQ(2u, frames.size());
  const CFX_FloatRect cell_in_second(175.2f, 258.57f + dy, 199.5f, 272.65f + dy);
  EXPECT_TRUE(tf::TableBoundaryBetween(frames, HeaderCellRect(), cell_in_second));
}

TEST(CPDFTextPageTableFrameTest, RuledCellGridFullWallsAreAtomic) {
  tf::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 300, 200);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 199.5f, 300, 200),
      CFX_FloatRect(0, 99.5f, 300, 100),
      CFX_FloatRect(0, 0, 300, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 200),
      CFX_FloatRect(99.5f, 0, 100.5f, 200),
      CFX_FloatRect(199.5f, 0, 200.5f, 200),
      CFX_FloatRect(299.5f, 0, 300, 200),
  };

  const tf::RuledCellGrid grid = tf::BuildRuledCellGrid(frame);
  ASSERT_EQ(6u, grid.cells.size());
  for (const tf::RuledCell& cell : grid.cells) {
    EXPECT_EQ(1u, cell.rowspan);
    EXPECT_EQ(1u, cell.colspan);
  }
}

TEST(CPDFTextPageTableFrameTest, RuledCellGridHeaderSpanWhenInteriorVMissing) {
  tf::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 300, 200);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 199.5f, 300, 200),
      CFX_FloatRect(0, 99.5f, 300, 100),
      CFX_FloatRect(0, 0, 300, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 200),
      CFX_FloatRect(299.5f, 0, 300, 200),
      CFX_FloatRect(99.5f, 0, 100.5f, 100),
      CFX_FloatRect(199.5f, 0, 200.5f, 100),
  };

  const tf::RuledCellGrid grid = tf::BuildRuledCellGrid(frame);
  ASSERT_EQ(4u, grid.cells.size());
  bool found_header = false;
  size_t body = 0;
  for (const tf::RuledCell& cell : grid.cells) {
    if (cell.row == 0 && cell.col == 0 && cell.colspan == 3 &&
        cell.rowspan == 1) {
      found_header = true;
    }
    if (cell.row == 1 && cell.rowspan == 1 && cell.colspan == 1) {
      ++body;
    }
  }
  EXPECT_TRUE(found_header);
  EXPECT_EQ(3u, body);
}

TEST(CPDFTextPageTableFrameTest, RuledCellGridDividerJunctionDoesNotCloseHeader) {
  // Page 68 shape: interior verticals stop on the divider under an open header
  // band, and a separate stub exists only in the number row above. The header
  // band must colspan; the number row and body stay 1x1.
  tf::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 300, 300);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 299.5f, 300, 300),
      CFX_FloatRect(0, 199.5f, 300, 200),
      CFX_FloatRect(0, 99.5f, 300, 100),
      CFX_FloatRect(0, 0, 300, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 300),
      CFX_FloatRect(299.5f, 0, 300, 300),
      // Body only — top meets the divider, does not enter the header band.
      CFX_FloatRect(99.5f, 0, 100.5f, 100),
      CFX_FloatRect(199.5f, 0, 200.5f, 100),
      // Number row only — bottom meets the divider, does not enter the header.
      CFX_FloatRect(99.5f, 200, 100.5f, 300),
      CFX_FloatRect(199.5f, 200, 200.5f, 300),
  };

  const tf::RuledCellGrid grid = tf::BuildRuledCellGrid(frame);
  ASSERT_EQ(7u, grid.cells.size());
  bool found_header = false;
  size_t number_row = 0;
  size_t body = 0;
  for (const tf::RuledCell& cell : grid.cells) {
    if (cell.row == 1 && cell.col == 0 && cell.colspan == 3 &&
        cell.rowspan == 1) {
      found_header = true;
    }
    if (cell.row == 0 && cell.rowspan == 1 && cell.colspan == 1) {
      ++number_row;
    }
    if (cell.row == 2 && cell.rowspan == 1 && cell.colspan == 1) {
      ++body;
    }
  }
  EXPECT_TRUE(found_header);
  EXPECT_EQ(3u, number_row);
  EXPECT_EQ(3u, body);
}

TEST(CPDFTextPageTableFrameTest, BuildTableFrameGridsPreservesMergedRules) {
  const std::vector<tf::TableFrame> grids =
      tf::BuildTableFrameGrids(BctPage2Rules());
  ASSERT_EQ(1u, grids.size());
  EXPECT_NEAR(70.46f, grids[0].bounds.left, 0.01f);
  EXPECT_NEAR(503.38f, grids[0].bounds.right, 0.01f);
  EXPECT_NEAR(97.22f, grids[0].bounds.bottom, 0.01f);
  EXPECT_NEAR(280.97f, grids[0].bounds.top, 0.01f);
  EXPECT_EQ(3u, grids[0].horizontal_rules.size());
  EXPECT_EQ(3u, grids[0].vertical_rules.size());
}
