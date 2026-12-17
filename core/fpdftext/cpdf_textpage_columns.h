// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Column detection for the Arabic text extraction pipeline (LEG-014).
//
// A page whose text objects form side-by-side columns (an empty vertical
// gutter that stays empty over several lines) must be read one column after
// the other: right column first on an RTL page. Without this, objects of
// different columns that share a baseline are merged into one line and
// SortTempLineByVisualX interleaves their glyphs.

#ifndef CORE_FPDFTEXT_CPDF_TEXTPAGE_COLUMNS_H_
#define CORE_FPDFTEXT_CPDF_TEXTPAGE_COLUMNS_H_

#include <stddef.h>

#include <string>
#include <vector>

#include "core/fxcrt/fx_coordinates.h"

namespace cpdf_textpage_columns {

// A gutter is at least this wide (points) ...
inline constexpr float kMinGutterAbsolute = 10.0f;
// ... and at least this many times the median object height.
inline constexpr float kMinGutterHeightRatio = 1.5f;
// A column needs this many distinct baselines, so one wide space in a single
// row (or a two-cell label row) is never a column gutter.
inline constexpr size_t kMinColumnBaselines = 3;
// Adjacent columns must overlap vertically by at least this fraction of the
// shorter column.
inline constexpr float kMinVerticalOverlap = 0.5f;
// A column is at least this many times the median object height wide, so the
// narrow cells of a table or a row of cards are not mistaken for prose columns.
inline constexpr float kMinColumnWidthRatio = 12.0f;
// ... and at least this wide in points, which covers small print.
inline constexpr float kMinColumnWidthAbsolute = 140.0f;
// TC-015-07: a prose stack beside a compact block (a floated summary table)
// has no prose column on one side, so it is not a column layout. The compact
// block needs this many baselines and at most this many X-clusters.
inline constexpr size_t kFloatedMinSideBaselines = 2;
inline constexpr size_t kFloatedMaxClusters = 8;
// Pages with more objects than this are left alone (cost bound).
inline constexpr size_t kMaxItems = 20000;
// This many wide stacks are a table, not prose columns (LEG-015). Two or three
// wide stacks stay prose so a two- or three-column page is unchanged.
inline constexpr size_t kWideTableMinStacks = 4;
// A glyph comb needs this many gutters, each at least this multiple of the
// median step, and within this factor of each other.
inline constexpr size_t kCombMinGutters = 4;
inline constexpr float kCombPitchRatio = 2.0f;
inline constexpr float kCombWidthFactor = 2.0f;

inline constexpr float kMinEmptyGlyphGap = 0.5f;
//LEG-015E

inline constexpr float kTableLikelihoodThreshold = 0.65f;
inline constexpr float kMinSubstantiveColumnWidth = 24.0f;  // Excludes narrow marker columns (1., 2., •)
inline constexpr float kRowClusterYTolerance = 4.0f;
inline constexpr float kColumnClusterXTolerance = 14.0f;
inline constexpr float kJustifiedEdgeTolerance = 6.0f;      // Flush left/right edge spread tolerance (pt)
inline constexpr size_t kMinJustifiedLines = 3;
inline constexpr float kMarkerShareThreshold = 0.75f;
// A table candidate starts above the threshold. A rule-less table is still a
// table, so interior rules only add a bonus. Vetoes subtract from this score.
inline constexpr float kTableBaseScore = 0.70f;
inline constexpr float kInteriorRuleBonus = 0.05f;
inline constexpr size_t kMaxInteriorRuleBonusRules = 3;
// A box no wider than max(kMarkerMaxWidth, kMarkerWidthHeightRatio * height) is
// geometrically marker-sized.
inline constexpr float kMarkerMaxWidth = 22.0f;
inline constexpr float kMarkerWidthHeightRatio = 2.6f;
// A column is data, not a marker column, when this share of its boxes carries a
// code, a percentage or a grouped number.
inline constexpr float kDataColumnShare = 0.35f;
// A line is prose-wide when it is at least this many times its own height wide.
// Narrower flush columns are code or number columns, not justified prose.
inline constexpr float kJustifiedMinWidthHeightRatio = 7.0f;
inline constexpr float kJustifiedFlushRatio = 0.70f;
inline constexpr float kJustifiedPenalty = 0.85f;
// Justified prose has this many words per line object, so a column of dates or
// codes with flush edges is not prose.
inline constexpr size_t kJustifiedMinWords = 3;
// Longest text still read as a data token (a number, code or percentage).
inline constexpr size_t kMaxDataTokenLength = 24;
// This many horizontal rules inside a candidate make it a ruled grid: its
// marker-like columns count as content and justified columns are not vetoed.
inline constexpr size_t kGridMinInteriorRules = 2;
// A rule counts as interior only when it spans this share of the region width.
inline constexpr float kInteriorRuleMinCoverage = 0.5f;
// A rule this close to the top or bottom of the region (the smaller of this and
// 6% of its height) is a border, not a row separator.
inline constexpr float kPerimeterRuleMargin = 6.0f;
inline constexpr float kPerimeterRuleHeightShare = 0.06f;
// A rule at least this share of the page width is a running header or footer
// divider.
inline constexpr float kPageWideRuleShare = 0.88f;
// Spacing of a short-line bullet or verse list: the largest line step is at
// most this multiple of the smallest.
inline constexpr float kVerseMaxStepRatio = 1.45f;
struct ColumnCluster {
  float x_left = 0.0f;
  float x_right = 0.0f;
  std::vector<size_t> rect_indices;

  float width() const { return x_right - x_left; }
  float center_x() const { return (x_left + x_right) * 0.5f; }
};

struct HorizontalRuleSegment {
  float y;
  float x_left;
  float x_right;
};
//LEG-015D
struct GlyphDisplaySpanX {
  float left;
  float right;
  // Display height of the glyph box. 0 when unknown.
  float height = 0.0f;

  float center() const { return (left + right) * 0.5f; }
};

struct PlannedItem {
  size_t index = 0;
  // True for the first object of a column, and for each table cell after the
  // first. The caller closes the current line before it so those objects never
  // share a line.
  bool starts_column = false;
};

// One block of |PlanReadingOrder|: either a single object that stays in stream
// order, or a whole column block emitted together. |anchor| is the stream
// index where the block is emitted.
struct ReadGroup {
  size_t anchor = 0;
  bool from_table = false;
  std::vector<PlannedItem> items;
};
//LEG-015E
// Detailed result of the table-likelihood gate used by |IsAcceptedTableRegion|.
struct TableRegionDecision {
  bool accepted = false;
  size_t column_count = 0;
  size_t interior_rules = 0;
  size_t justified_columns = 0;
  bool multi_col_justified_prose = false;
  bool whole_region_prose = false;
  bool prose_penalty_applied = false;
  float score_before_penalty = 0.0f;
  float score = 0.0f;
};

// Negative discriminator for a table candidate from |FindTableRegions|. Returns
// false for layouts that are not tables: list markers beside text, short-line
// bullets and verse, and justified prose columns. |item_texts|, when given, is
// indexed like |rects|; an empty vector means geometry only. Indexes in
// |region| that are outside |rects| are ignored.
TableRegionDecision EvaluateTableRegion(
    const std::vector<CFX_FloatRect>& rects,
    const std::vector<size_t>& region,
    const std::vector<HorizontalRuleSegment>& rule_segments,
    float page_width,
    const std::vector<std::wstring>& item_texts = {});

bool IsAcceptedTableRegion(
    const std::vector<CFX_FloatRect>& rects,
    const std::vector<size_t>& region,
    const std::vector<HorizontalRuleSegment>& rule_segments,
    float page_width,
    const std::vector<std::wstring>& item_texts = {});
// |rects| holds the page-space rectangle of every text object in stream
// order. Returns every index exactly once in reading order, or an empty
// vector when the page has no column layout (or is not |rtl_page|), meaning
// "keep stream order".
//
// Objects outside a column block keep their stream position. The objects of
// each column block are emitted together at the position of the block's first
// object, column by column (right to left), each column in stream order.
std::vector<PlannedItem> PlanReadingOrder(const std::vector<CFX_FloatRect>& rects,
                                          bool rtl_page);

// The groups |PlanReadingOrder| flattens, in emission order. Empty when the
// page has no column layout.
std::vector<ReadGroup> PlanReadingGroups(const std::vector<CFX_FloatRect>& rects,
                                         bool rtl_page);

// Index groups that are tables rather than prose columns (LEG-015). A narrow
// grid (every stack under |kMinColumnWidthAbsolute|) qualifies, and so does a
// grid of at least |kWideTableMinStacks| stacks. Two or three wide stacks do
// not: those are the LEG-014 prose fixtures. Indexes not in any group stay in
// stream order.
std::vector<std::vector<size_t>> FindTableRegions(
    const std::vector<CFX_FloatRect>& rects);

// |region| in row bands (vertical overlap), each band right to left.
// |starts_column| is set on every item after the first so the caller closes
// the line at each cell edge.
std::vector<PlannedItem> OrderTableRegion(
    const std::vector<CFX_FloatRect>& rects,
    const std::vector<size_t>& region);

// LEG-015: Partitions |indices| (non-rotated text objects whose centers lie
// inside a multi-row, multi-column ruled frame) into cells bounded by the
// frame's local horizontal and vertical rules. Emits ink cells top-to-bottom
// and right-to-left (when |rtl| is true) or left-to-right (when |rtl| is
// false), setting |starts_column = true| on the first object of each ink cell
// after the first so adjacent cells never fuse onto one line (e.g. column
// index rows 1..11). Within each cell, distinct baselines are ordered
// top-to-bottom while objects on the same baseline keep stream order
// (preserving LEG-007 stream-space tracking).
//
// Returns empty when |horizontal_rules| or |vertical_rules| do not define at
// least a 2x2 ruled grid (fewer than 3 distinct rule levels on either axis) or
// fewer than 2 distinct ink cells are occupied.
std::vector<PlannedItem> OrderRuledFrameCells(
    const std::vector<CFX_FloatRect>& rects,
    const std::vector<size_t>& indices,
    const CFX_FloatRect& frame_bounds,
    const std::vector<CFX_FloatRect>& horizontal_rules,
    const std::vector<CFX_FloatRect>& vertical_rules,
    bool rtl,
    const std::vector<std::wstring>& item_texts = {});

// A repeated gutter inside one text object. |centers| are display-space
// glyph centers in item order. Returns the indexes into |centers| where each
// cell starts, left to right. Empty when the centers are not a comb: fewer
// than four similar gutters. A gutter is a step at least twice the median
// step. A run of steps that are all at least |kMinGutterAbsolute| and within
// a factor of two of each other is a comb too, so a column-number row whose
// pitch is the cell pitch still splits. One wider gap is not a comb.
std::vector<size_t> CombCellStarts(const std::vector<float>& centers);
std::vector<size_t> CombCellSpanStarts(const std::vector<GlyphDisplaySpanX>& spans);
// |eligible| objects that are not already in a table region or a prose column
// block. A baseline with exactly two X-clusters separated by the table gutter
// marks the first object of the second cluster (the one that does not contain
// the earliest stream index) so the caller closes the line between them.
// The same pair on |kMinColumnBaselines| or more baselines is a column layout
// and returns nothing.
std::vector<size_t> BaselinePairBreaks(
    const std::vector<CFX_FloatRect>& rects,
    const std::vector<size_t>& eligible);

// TC-015-05 (LEG-015C). A form header is a row of two cells that share a
// baseline and are separated by a wide, empty horizontal gutter: an issuer
// block on the right and a reference line ("Ref : ........") on the left.
// The gutter is at least |kFormGutterAbsolute| points and
// |kFormGutterHeightRatio| times the median ink height. Unlike
// |BaselinePairBreaks|, repeating the pair on many baselines does not cancel
// it: the gutter is far wider than any prose or table gutter.
inline constexpr float kFormGutterAbsolute = 40.0f;
inline constexpr float kFormGutterHeightRatio = 4.0f;

struct SideBySideRow {
  // Stream indexes in stream order. |right| is read first on an RTL page.
  // Objects that carry no ink (spaces) are placed by their position: between
  // the cells they end the right cell, so no line starts with a space.
  std::vector<size_t> right;
  std::vector<size_t> left;
};

// |texts| is indexed like |rects| and tells ink from white space; with no
// texts nothing is returned. Only |eligible| objects are considered. A row is
// returned only when its ink forms exactly two clusters.
std::vector<SideBySideRow> FindSideBySideRows(
    const std::vector<CFX_FloatRect>& rects,
    const std::vector<std::wstring>& texts,
    const std::vector<size_t>& eligible);

}  // namespace cpdf_textpage_columns

#endif  // CORE_FPDFTEXT_CPDF_TEXTPAGE_COLUMNS_H_
