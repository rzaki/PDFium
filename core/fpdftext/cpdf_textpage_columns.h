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
// Pages with more objects than this are left alone (cost bound).
inline constexpr size_t kMaxItems = 20000;

struct PlannedItem {
  size_t index = 0;
  // True for the first object of a column. The caller closes the current line
  // before it so columns never share a line.
  bool starts_column = false;
};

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

}  // namespace cpdf_textpage_columns

#endif  // CORE_FPDFTEXT_CPDF_TEXTPAGE_COLUMNS_H_
