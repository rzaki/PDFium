// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_columns.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <numeric>
#include <string>
#include <string_view>
#include <utility>

#include "core/fxcrt/fx_unicode.h"

namespace cpdf_textpage_columns {

namespace {

bool IsLeg015DebugEnabled() {
  static const bool enabled = []() {
    const char* env = std::getenv("LEG015_DEBUG");
    return env != nullptr && env[0] != '\0' && env[0] != '0';
  }();
  return enabled;
}

using Region = std::vector<size_t>;
using Rects = std::vector<CFX_FloatRect>;

CFX_FloatRect Normalized(const CFX_FloatRect& rect) {
  CFX_FloatRect result = rect;
  result.Normalize();
  return result;
}

float MedianHeight(const Rects& rects, const Region& region) {
  std::vector<float> heights;
  heights.reserve(region.size());
  for (size_t index : region) {
    const float height = rects[index].top - rects[index].bottom;
    if (height > 0) {
      heights.push_back(height);
    }
  }
  if (heights.empty()) {
    return 0;
  }
  const size_t middle = heights.size() / 2;
  std::nth_element(heights.begin(), heights.begin() + middle, heights.end());
  return heights[middle];
}

// Number of distinct baselines among |group|: centres closer than half the
// median height belong to one row.
size_t CountRows(const Rects& rects, const Region& group, float median) {
  std::vector<float> centres;
  centres.reserve(group.size());
  for (size_t index : group) {
    centres.push_back((rects[index].top + rects[index].bottom) * 0.5f);
  }
  std::sort(centres.begin(), centres.end());
  const float tolerance = median * 0.5f;
  size_t rows = centres.empty() ? 0 : 1;
  for (size_t i = 1; i < centres.size(); ++i) {
    if (centres[i] - centres[i - 1] > tolerance) {
      ++rows;
    }
  }
  return rows;
}

struct Extent {
  float bottom = 0;
  float top = 0;
};

Extent VerticalExtent(const Rects& rects, const Region& group) {
  Extent extent{rects[group.front()].bottom, rects[group.front()].top};
  for (size_t index : group) {
    extent.bottom = std::min(extent.bottom, rects[index].bottom);
    extent.top = std::max(extent.top, rects[index].top);
  }
  return extent;
}

bool OverlapsVertically(const Extent& a, const Extent& b) {
  const float overlap = std::min(a.top, b.top) - std::max(a.bottom, b.bottom);
  const float shorter = std::min(a.top - a.bottom, b.top - b.bottom);
  return shorter > 0 && overlap >= shorter * kMinVerticalOverlap;
}

// Splits |region| at every vertical gutter. Returns the groups ordered from
// left to right, or an empty vector when |region| is not a column layout.
std::vector<Region> FindColumns(const Rects& rects, const Region& region) {
  std::vector<Region> columns;
  if (region.size() < 2 * kMinColumnBaselines) {
    return columns;
  }
  const float median = MedianHeight(rects, region);
  if (median <= 0) {
    return columns;
  }
  const float min_gutter =
      std::max(kMinGutterAbsolute, kMinGutterHeightRatio * median);

  Region by_left = region;
  std::sort(by_left.begin(), by_left.end(), [&rects](size_t a, size_t b) {
    return rects[a].left < rects[b].left;
  });

  Region current;
  float max_right = rects[by_left.front()].right;
  for (size_t index : by_left) {
    if (!current.empty() && rects[index].left - max_right >= min_gutter) {
      columns.push_back(std::move(current));
      current.clear();
      max_right = rects[index].right;
    }
    current.push_back(index);
    max_right = std::max(max_right, rects[index].right);
  }
  columns.push_back(std::move(current));
  if (columns.size() < 2) {
    return {};
  }

  std::vector<Extent> extents;
  for (Region& column : columns) {
    if (CountRows(rects, column, median) < kMinColumnBaselines) {
      return {};
    }
    float left = rects[column.front()].left;
    float right = rects[column.front()].right;
    for (size_t index : column) {
      left = std::min(left, rects[index].left);
      right = std::max(right, rects[index].right);
    }
    if (right - left <
        std::max(kMinColumnWidthAbsolute, kMinColumnWidthRatio * median)) {
      return {};
    }
    std::sort(column.begin(), column.end());
    extents.push_back(VerticalExtent(rects, column));
  }
  for (size_t i = 1; i < extents.size(); ++i) {
    if (!OverlapsVertically(extents[i - 1], extents[i])) {
      return {};
    }
  }
  return columns;
}

// Splits |region| at its widest blank horizontal band, so a column block is
// separated from the boxes above and below it before the single text rows
// inside it are. |upper| and |lower| are empty when there is no such band.
void SplitAtLargestGap(const Rects& rects,
                       const Region& region,
                       Region* upper,
                       Region* lower) {
  Region by_top = region;
  std::sort(by_top.begin(), by_top.end(), [&rects](size_t a, size_t b) {
    return rects[a].top > rects[b].top;
  });
  float lowest = rects[by_top.front()].bottom;
  float best_gap = 0;
  size_t best_cut = 0;
  for (size_t i = 1; i < by_top.size(); ++i) {
    const float gap = lowest - rects[by_top[i]].top;
    if (gap > best_gap) {
      best_gap = gap;
      best_cut = i;
    }
    lowest = std::min(lowest, rects[by_top[i]].bottom);
  }
  if (best_cut == 0) {
    return;
  }
  upper->assign(by_top.begin(), by_top.begin() + best_cut);
  lower->assign(by_top.begin() + best_cut, by_top.end());
}

// TC-015-07 (LEG-015B). One prose stack beside a compact block: a regulatory
// paragraph with a summary table floated next to it. |FindColumns| rejects it
// because the compact block is narrower than a prose column, so the page would
// stay in stream order, and a generator that writes the objects by top edge
// then alternates prose lines with table cells. This is the same split, with
// the narrow side read as one block: |columns| is left to right, and
// |row_ordered| marks the compact block (read in row bands, a cell per line).
// Returns false unless exactly one cluster is prose-wide, it has at least
// |kMinColumnBaselines| baselines, the rest lie on one side of it and have at
// least |kFloatedMinSideBaselines|, and the two overlap vertically.
bool FindFloatedColumns(const Rects& rects,
                        const Region& region,
                        std::vector<Region>* columns,
                        std::vector<bool>* row_ordered) {
  if (region.size() < 2 * kMinColumnBaselines) {
    return false;
  }
  const float median = MedianHeight(rects, region);
  if (median <= 0) {
    return false;
  }
  const float min_gutter =
      std::max(kMinGutterAbsolute, kMinGutterHeightRatio * median);
  const float prose_width =
      std::max(kMinColumnWidthAbsolute, kMinColumnWidthRatio * median);

  Region by_left = region;
  std::sort(by_left.begin(), by_left.end(), [&rects](size_t a, size_t b) {
    return rects[a].left < rects[b].left;
  });
  std::vector<Region> clusters;
  Region current;
  float max_right = rects[by_left.front()].right;
  for (size_t index : by_left) {
    if (!current.empty() && rects[index].left - max_right >= min_gutter) {
      clusters.push_back(std::move(current));
      current.clear();
      max_right = rects[index].right;
    }
    current.push_back(index);
    max_right = std::max(max_right, rects[index].right);
  }
  clusters.push_back(std::move(current));
  if (clusters.size() < 2 || clusters.size() > kFloatedMaxClusters) {
    return false;
  }

  size_t prose = clusters.size();
  for (size_t c = 0; c < clusters.size(); ++c) {
    float left = rects[clusters[c].front()].left;
    float right = rects[clusters[c].front()].right;
    for (size_t index : clusters[c]) {
      left = std::min(left, rects[index].left);
      right = std::max(right, rects[index].right);
    }
    if (right - left < prose_width) {
      continue;
    }
    if (prose != clusters.size()) {
      return false;  // two wide stacks: |FindColumns| decides
    }
    prose = c;
  }
  if (prose == clusters.size() ||
      CountRows(rects, clusters[prose], median) < kMinColumnBaselines) {
    return false;
  }
  if (prose != 0 && prose + 1 != clusters.size()) {
    return false;  // compact blocks on both sides
  }
  Region side;
  for (size_t c = 0; c < clusters.size(); ++c) {
    if (c != prose) {
      side.insert(side.end(), clusters[c].begin(), clusters[c].end());
    }
  }
  if (CountRows(rects, side, median) < kFloatedMinSideBaselines) {
    return false;
  }
  // A column of bullets or numbers beside prose is a list marker column. That
  // is one list, read line by line in stream order, not a block of its own.
  size_t wide = 0;
  for (size_t index : side) {
    const float width = rects[index].right - rects[index].left;
    const float height = rects[index].top - rects[index].bottom;
    if (width > std::max(kMarkerMaxWidth, kMarkerWidthHeightRatio * height)) {
      ++wide;
    }
  }
  if (wide * 4 < side.size() * 3) {
    return false;
  }
  if (!OverlapsVertically(VerticalExtent(rects, clusters[prose]),
                          VerticalExtent(rects, side))) {
    return false;
  }
  std::sort(side.begin(), side.end());
  std::sort(clusters[prose].begin(), clusters[prose].end());
  columns->clear();
  row_ordered->clear();
  if (prose == 0) {
    columns->push_back(std::move(clusters[prose]));
    columns->push_back(std::move(side));
    *row_ordered = {false, true};
  } else {
    columns->push_back(std::move(side));
    columns->push_back(std::move(clusters[prose]));
    *row_ordered = {true, false};
  }
  return true;
}

}  // namespace

std::vector<ReadGroup> PlanReadingGroups(const Rects& raw_rects,
                                         bool rtl_page) {
  std::vector<ReadGroup> groups;
  const size_t count = raw_rects.size();
  if (!rtl_page || count < 2 * kMinColumnBaselines || count > kMaxItems) {
    return groups;
  }

  Rects rects;
  rects.reserve(count);
  for (const CFX_FloatRect& rect : raw_rects) {
    rects.push_back(Normalized(rect));
  }

  // Blocks of column groups, each ordered left to right. |row_ordered| has the
  // same shape: true for a compact block read in row bands (TC-015-07).
  std::vector<std::vector<Region>> blocks;
  std::vector<std::vector<bool>> row_ordered;
  std::vector<Region> pending;
  Region all(count);
  for (size_t i = 0; i < count; ++i) {
    all[i] = i;
  }
  pending.push_back(std::move(all));
  while (!pending.empty()) {
    Region region = std::move(pending.back());
    pending.pop_back();
    if (region.size() < 2 * kMinColumnBaselines) {
      continue;
    }
    std::vector<Region> columns = FindColumns(rects, region);
    if (!columns.empty()) {
      row_ordered.emplace_back(columns.size(), false);
      blocks.push_back(std::move(columns));
      continue;
    }
    std::vector<bool> ordered;
    if (FindFloatedColumns(rects, region, &columns, &ordered)) {
      row_ordered.push_back(std::move(ordered));
      blocks.push_back(std::move(columns));
      continue;
    }
    Region upper;
    Region lower;
    SplitAtLargestGap(rects, region, &upper, &lower);
    if (!upper.empty()) {
      pending.push_back(std::move(upper));
      pending.push_back(std::move(lower));
    }
  }
  if (blocks.empty()) {
    return groups;
  }

  constexpr size_t kNoBlock = static_cast<size_t>(-1);
  std::vector<size_t> block_of(count, kNoBlock);
  std::vector<size_t> block_first(blocks.size(), kNoBlock);
  for (size_t b = 0; b < blocks.size(); ++b) {
    for (const Region& column : blocks[b]) {
      for (size_t index : column) {
        block_of[index] = b;
        block_first[b] = std::min(block_first[b], index);
      }
    }
  }

  for (size_t i = 0; i < count; ++i) {
    const size_t b = block_of[i];
    if (b == kNoBlock) {
      ReadGroup group;
      group.anchor = i;
      group.items.push_back({i, false});
      groups.push_back(std::move(group));
      continue;
    }
    if (block_first[b] != i) {
      continue;
    }
    ReadGroup group;
    group.anchor = i;
    // RTL page: rightmost column first.
    for (size_t c = blocks[b].size(); c > 0; --c) {
      const Region& column = blocks[b][c - 1];
      if (row_ordered[b][c - 1]) {
        const size_t first = group.items.size();
        for (const PlannedItem& item : OrderTableRegion(rects, column)) {
          group.items.push_back(item);
        }
        if (first < group.items.size()) {
          group.items[first].starts_column = true;
        }
        continue;
      }
      for (size_t k = 0; k < column.size(); ++k) {
        group.items.push_back({column[k], k == 0});
      }
    }
    groups.push_back(std::move(group));
  }
  return groups;
}

std::vector<PlannedItem> PlanReadingOrder(const Rects& raw_rects,
                                          bool rtl_page) {
  std::vector<PlannedItem> plan;
  for (const ReadGroup& group : PlanReadingGroups(raw_rects, rtl_page)) {
    plan.insert(plan.end(), group.items.begin(), group.items.end());
  }
  return plan;
}

namespace {

struct RowBand {
  std::vector<size_t> indexes;
  float center_y = 0;
};

float CenterY(const CFX_FloatRect& rect) {
  return (rect.top + rect.bottom) * 0.5f;
}

float CenterX(const CFX_FloatRect& rect) {
  return (rect.left + rect.right) * 0.5f;
}

// Rows of |indexes|, top band first. Boxes whose centres are within half the
// median height share a band.
std::vector<RowBand> ClusterRows(const Rects& rects,
                                 const std::vector<size_t>& indexes,
                                 float median) {
  std::vector<size_t> order = indexes;
  std::sort(order.begin(), order.end(), [&rects](size_t a, size_t b) {
    return CenterY(rects[a]) > CenterY(rects[b]);
  });
  const float tolerance = median * 0.5f;
  std::vector<RowBand> bands;
  for (size_t index : order) {
    const float y = CenterY(rects[index]);
    if (bands.empty() || std::fabs(y - bands.back().center_y) > tolerance) {
      RowBand band;
      band.center_y = y;
      bands.push_back(std::move(band));
    }
    RowBand& band = bands.back();
    band.indexes.push_back(index);
    float sum = 0;
    for (size_t member : band.indexes) {
      sum += CenterY(rects[member]);
    }
    band.center_y = sum / static_cast<float>(band.indexes.size());
  }
  for (RowBand& band : bands) {
    std::sort(
        band.indexes.begin(), band.indexes.end(),
        [&rects](size_t a, size_t b) { return rects[a].left < rects[b].left; });
  }
  return bands;
}

// Splits |rows| where a gap is more than twice the median gap, so two tables
// on one page stay two regions.
std::vector<std::vector<RowBand>> SplitAtRowPitch(
    const std::vector<RowBand>& rows) {
  std::vector<std::vector<RowBand>> groups;
  if (rows.size() < 2) {
    return groups;
  }
  std::vector<float> gaps;
  gaps.reserve(rows.size() - 1);
  for (size_t i = 1; i < rows.size(); ++i) {
    gaps.push_back(rows[i - 1].center_y - rows[i].center_y);
  }
  std::vector<float> ordered = gaps;
  const size_t middle = ordered.size() / 2;
  std::nth_element(ordered.begin(), ordered.begin() + middle, ordered.end());
  const float median = ordered[middle];
  std::vector<RowBand> current;
  current.push_back(rows.front());
  for (size_t i = 1; i < rows.size(); ++i) {
    if (median > 0 && gaps[i - 1] > median * 2.0f) {
      groups.push_back(std::move(current));
      current.clear();
    }
    current.push_back(rows[i]);
  }
  if (!current.empty()) {
    groups.push_back(std::move(current));
  }
  return groups;
}

// Splits |rows| into maximal runs of consecutive rows that have the same number
// of boxes. A page mixes header rows, prose lines and table rows; only a run of
// equal rows can be a grid, and one odd row must not hide the rest.
std::vector<std::vector<RowBand>> SplitAtBoxCount(
    const std::vector<RowBand>& rows) {
  std::vector<std::vector<RowBand>> runs;
  for (const RowBand& row : rows) {
    if (runs.empty() ||
        runs.back().front().indexes.size() != row.indexes.size()) {
      runs.emplace_back();
    }
    runs.back().push_back(row);
  }
  return runs;
}

float OverlapX(const CFX_FloatRect& a, const CFX_FloatRect& b) {
  return std::min(a.right, b.right) - std::max(a.left, b.left);
}

size_t MaxBoxCount(const std::vector<RowBand>& rows) {
  size_t columns = 0;
  for (const RowBand& row : rows) {
    columns = std::max(columns, row.indexes.size());
  }
  return columns;
}

// TC-015-01: the horizontal extent of every column slot of a grid, taken from
// the rows that have a box in every slot. Empty when no row is that wide.
std::vector<CFX_FloatRect> SlotExtents(const Rects& rects,
                                       const std::vector<RowBand>& rows,
                                       size_t columns) {
  std::vector<CFX_FloatRect> extents;
  for (const RowBand& row : rows) {
    if (row.indexes.size() != columns) {
      continue;
    }
    for (size_t c = 0; c < columns; ++c) {
      if (extents.size() < columns) {
        extents.push_back(rects[row.indexes[c]]);
      } else {
        extents[c].Union(rects[row.indexes[c]]);
      }
    }
  }
  return extents;
}

// TC-015-01: a row with empty cells. Each of its boxes, left to right, must
// lie over exactly one slot and no two boxes may share one. Fills |slot_of|
// with the slot of every box.
bool MapSparseRow(const Rects& rects,
                  const RowBand& row,
                  const std::vector<CFX_FloatRect>& extents,
                  std::vector<size_t>* slot_of) {
  slot_of->clear();
  for (size_t index : row.indexes) {
    size_t hits = 0;
    size_t slot = 0;
    for (size_t s = 0; s < extents.size(); ++s) {
      if (OverlapX(rects[index], extents[s]) > 0) {
        ++hits;
        slot = s;
      }
    }
    if (hits != 1 || (!slot_of->empty() && slot <= slot_of->back())) {
      return false;
    }
    slot_of->push_back(slot);
  }
  return true;
}

// TC-015-01: true when |rows| are the rows of one grid whose cells may be
// empty. The widest rows define the slots. Every narrower row must fill at
// least half of them and have each box over its own slot.
bool IsSparseGridCompatible(const Rects& rects,
                            const std::vector<RowBand>& rows) {
  const size_t columns = MaxBoxCount(rows);
  if (columns < 3) {
    return false;
  }
  const std::vector<CFX_FloatRect> extents = SlotExtents(rects, rows, columns);
  if (extents.size() != columns) {
    return false;
  }
  std::vector<size_t> slot_of;
  for (const RowBand& row : rows) {
    if (row.indexes.size() == columns) {
      continue;
    }
    if (row.indexes.size() * 2 < columns ||
        !MapSparseRow(rects, row, extents, &slot_of)) {
      return false;
    }
  }
  return true;
}

struct GridShape {
  // Intersection of the boxes of every slot.
  std::vector<CFX_FloatRect> slots;
};

// True when |rows| are a table grid. A row narrower than the widest one has
// empty cells (TC-015-01): it is placed by overlap, not by position, and a
// grid with such rows needs at least two full rows and two cells per slot.
bool AnalyzeGrid(const Rects& rects,
                 const std::vector<RowBand>& rows,
                 float median,
                 GridShape* shape) {
  if (rows.size() < kMinColumnBaselines) {
    return false;
  }
  const size_t columns = MaxBoxCount(rows);
  if (columns < 2) {
    return false;
  }
  const float min_gutter =
      std::max(kMinGutterAbsolute, kMinGutterHeightRatio * median);
  const std::vector<CFX_FloatRect> extents = SlotExtents(rects, rows, columns);
  if (extents.size() != columns) {
    return false;
  }

  std::vector<CFX_FloatRect> slots(columns);
  std::vector<float> widths(columns, 0.0f);
  std::vector<size_t> populated(columns, 0);
  size_t full_rows = 0;
  bool has_sparse_rows = false;
  std::vector<size_t> slot_of;
  for (const RowBand& row : rows) {
    for (size_t c = 1; c < row.indexes.size(); ++c) {
      const float gap =
          rects[row.indexes[c]].left - rects[row.indexes[c - 1]].right;
      if (gap < min_gutter) {
        return false;
      }
    }
    if (row.indexes.size() == columns) {
      ++full_rows;
      slot_of.resize(columns);
      for (size_t c = 0; c < columns; ++c) {
        slot_of[c] = c;
      }
    } else {
      has_sparse_rows = true;
      if (row.indexes.size() * 2 < columns ||
          !MapSparseRow(rects, row, extents, &slot_of)) {
        return false;
      }
    }
    for (size_t k = 0; k < row.indexes.size(); ++k) {
      // A column is the boxes that share a horizontal slot. Right-aligned
      // labels meet on the right, so the test is a non-empty intersection
      // rather than a shared left edge.
      const size_t s = slot_of[k];
      const CFX_FloatRect& box = rects[row.indexes[k]];
      if (populated[s] == 0) {
        slots[s] = box;
      } else {
        slots[s].left = std::max(slots[s].left, box.left);
        slots[s].right = std::min(slots[s].right, box.right);
      }
      if (slots[s].right <= slots[s].left) {
        return false;
      }
      widths[s] = std::max(widths[s], box.right - box.left);
      ++populated[s];
    }
  }
  if (has_sparse_rows) {
    if (full_rows < 2) {
      return false;
    }
    for (size_t populated_cells : populated) {
      if (populated_cells < 2) {
        return false;
      }
    }
  }
  bool all_narrow = true;
  for (float width : widths) {
    if (width >= kMinColumnWidthAbsolute) {
      all_narrow = false;
    }
  }
  if (!all_narrow && columns < kWideTableMinStacks) {
    return false;
  }
  if (shape) {
    shape->slots = std::move(slots);
  }
  return true;
}

bool IsTableGrid(const Rects& rects,
                 const std::vector<RowBand>& rows,
                 float median) {
  return AnalyzeGrid(rects, rows, median, nullptr);
}

float RowPitch(const std::vector<RowBand>& rows) {
  if (rows.size() < 2) {
    return 0;
  }
  std::vector<float> gaps;
  gaps.reserve(rows.size() - 1);
  for (size_t i = 1; i < rows.size(); ++i) {
    gaps.push_back(rows[i - 1].center_y - rows[i].center_y);
  }
  const size_t middle = gaps.size() / 2;
  std::nth_element(gaps.begin(), gaps.begin() + middle, gaps.end());
  return gaps[middle];
}

// TC-015-02, Stage B: row bands of one table region. A box joins the band when
// its centre is within half the median height of the band's mean centre (as in
// |ClusterRows|), or when it overlaps a band member vertically and their centres
// are within 0.6 median heights. The second rule keeps a top-aligned wrapped
// cell, whose two lines sit about half a line above and below a centred
// single-line cell, in the row of that cell. Only the boxes of |indexes| are
// compared, so no other text on the page can bridge two rows.
constexpr float kRowLinkCenterShare = 0.6f;

// A summary row (a total) may sit this many row pitches from the last row of
// its grid; the rule above the total makes that step a little taller.
constexpr float kSummaryRowPitchFactor = 1.5f;

std::vector<RowBand> ClusterRegionRows(const Rects& rects,
                                       const std::vector<size_t>& indexes,
                                       float median) {
  std::vector<size_t> order = indexes;
  std::sort(order.begin(), order.end(), [&rects](size_t a, size_t b) {
    return CenterY(rects[a]) > CenterY(rects[b]);
  });
  const float tolerance = median * 0.5f;
  std::vector<RowBand> bands;
  for (size_t index : order) {
    const CFX_FloatRect& box = rects[index];
    const float y = CenterY(box);
    bool joins = false;
    if (!bands.empty()) {
      const RowBand& band = bands.back();
      joins = std::fabs(y - band.center_y) <= tolerance;
      for (size_t member : band.indexes) {
        if (joins) {
          break;
        }
        const CFX_FloatRect& other = rects[member];
        const float overlap = std::min(box.top, other.top) -
                              std::max(box.bottom, other.bottom);
        joins = overlap > 0 &&
                std::fabs(y - CenterY(other)) <= kRowLinkCenterShare * median;
      }
    }
    if (!joins) {
      bands.emplace_back();
    }
    RowBand& band = bands.back();
    band.indexes.push_back(index);
    float sum = 0;
    for (size_t member : band.indexes) {
      sum += CenterY(rects[member]);
    }
    band.center_y = sum / static_cast<float>(band.indexes.size());
  }
  return bands;
}

// Reading order inside one row band of a table region: cells right to left, and
// inside a cell its lines top to bottom, each line right to left. Boxes that
// overlap horizontally are one cell, so the lines of a wrapped cell stay
// together even when a neighbouring cell's centre lies between them.
std::vector<size_t> OrderRowBand(const Rects& rects,
                                 const std::vector<size_t>& indexes,
                                 float median) {
  std::vector<size_t> by_center = indexes;
  std::sort(by_center.begin(), by_center.end(), [&rects](size_t a, size_t b) {
    return CenterX(rects[a]) > CenterX(rects[b]);
  });
  struct Cell {
    std::vector<size_t> indexes;
    CFX_FloatRect extent;
  };
  std::vector<Cell> cells;
  for (size_t index : by_center) {
    const CFX_FloatRect& box = rects[index];
    Cell* target = nullptr;
    for (Cell& cell : cells) {
      const float overlap = OverlapX(box, cell.extent);
      const float narrower =
          std::min(box.right - box.left, cell.extent.right - cell.extent.left);
      if (overlap > 0 && overlap >= 0.35f * std::max(narrower, 1.0f)) {
        target = &cell;
        break;
      }
    }
    if (!target) {
      cells.emplace_back();
      target = &cells.back();
      target->extent = box;
    } else {
      target->extent.Union(box);
    }
    target->indexes.push_back(index);
  }
  std::sort(cells.begin(), cells.end(), [](const Cell& a, const Cell& b) {
    return (a.extent.left + a.extent.right) > (b.extent.left + b.extent.right);
  });

  const float tolerance = median * 0.5f;
  std::vector<size_t> ordered;
  ordered.reserve(indexes.size());
  for (Cell& cell : cells) {
    std::sort(cell.indexes.begin(), cell.indexes.end(),
              [&rects](size_t a, size_t b) {
                return CenterY(rects[a]) > CenterY(rects[b]);
              });
    size_t line_begin = 0;
    for (size_t i = 1; i <= cell.indexes.size(); ++i) {
      if (i < cell.indexes.size() &&
          std::fabs(CenterY(rects[cell.indexes[i]]) -
                    CenterY(rects[cell.indexes[line_begin]])) <= tolerance) {
        continue;
      }
      std::sort(cell.indexes.begin() + static_cast<std::ptrdiff_t>(line_begin),
                cell.indexes.begin() + static_cast<std::ptrdiff_t>(i),
                [&rects](size_t a, size_t b) {
                  return CenterX(rects[a]) > CenterX(rects[b]);
                });
      line_begin = i;
    }
    ordered.insert(ordered.end(), cell.indexes.begin(), cell.indexes.end());
  }
  return ordered;
}

}  // namespace

std::vector<std::vector<size_t>> FindTableRegions(const Rects& raw_rects) {
  std::vector<std::vector<size_t>> regions;
  const size_t count = raw_rects.size();
  if (count < 2 * kMinColumnBaselines || count > kMaxItems) {
    return regions;
  }
  Rects rects;
  rects.reserve(count);
  std::vector<size_t> all(count);
  for (size_t i = 0; i < count; ++i) {
    rects.push_back(Normalized(raw_rects[i]));
    all[i] = i;
  }
  const float median = MedianHeight(rects, all);
  if (median <= 0) {
    return regions;
  }
  std::vector<RowBand> multi_box;
  std::vector<RowBand> single_box;
  for (RowBand& band : ClusterRows(rects, all, median)) {
    if (band.indexes.size() >= 2) {
      multi_box.push_back(std::move(band));
    } else if (band.indexes.size() == 1) {
      single_box.push_back(std::move(band));
    }
  }
  std::vector<bool> claimed(count, false);
  // TC-015-01: runs of equal rows are joined with the narrower rows between
  // and after them (a row with empty cells) when those rows fit the same slots.
  // If a joined run is not a grid, its equal-row parts are tried on their own,
  // as before.
  struct GridRun {
    std::vector<RowBand> rows;
    std::vector<std::vector<RowBand>> parts;
  };
  std::vector<GridRun> grid_runs;
  for (std::vector<RowBand>& part : SplitAtBoxCount(multi_box)) {
    if (!grid_runs.empty()) {
      std::vector<RowBand> combined = grid_runs.back().rows;
      combined.insert(combined.end(), part.begin(), part.end());
      if (IsSparseGridCompatible(rects, combined)) {
        grid_runs.back().rows = std::move(combined);
        grid_runs.back().parts.push_back(std::move(part));
        continue;
      }
    }
    GridRun run;
    run.rows = part;
    run.parts.push_back(std::move(part));
    grid_runs.push_back(std::move(run));
  }
  std::vector<std::vector<RowBand>> groups;
  for (const GridRun& run : grid_runs) {
    std::vector<std::vector<RowBand>> run_groups = SplitAtRowPitch(run.rows);
    bool any_grid = false;
    for (const std::vector<RowBand>& group : run_groups) {
      any_grid = any_grid || IsTableGrid(rects, group, median);
    }
    if (!any_grid && run.parts.size() > 1) {
      run_groups.clear();
      for (const std::vector<RowBand>& part : run.parts) {
        for (std::vector<RowBand>& group : SplitAtRowPitch(part)) {
          run_groups.push_back(std::move(group));
        }
      }
    }
    for (std::vector<RowBand>& group : run_groups) {
      groups.push_back(std::move(group));
    }
  }
  for (const std::vector<RowBand>& group : groups) {
    GridShape shape;
    if (!AnalyzeGrid(rects, group, median, &shape)) {
      continue;
    }
    const std::vector<CFX_FloatRect>& slots = shape.slots;
    const float pitch = RowPitch(group);
    const float y_min = group.back().center_y - pitch;
    const float y_max = group.front().center_y + pitch;
    std::vector<size_t> region;
    for (const RowBand& row : group) {
      region.insert(region.end(), row.indexes.begin(), row.indexes.end());
      for (size_t index : row.indexes) {
        claimed[index] = true;
      }
    }
    for (const RowBand& single : single_box) {
      const size_t index = single.indexes.front();
      if (claimed[index] || pitch <= 0 || single.center_y < y_min ||
          single.center_y > y_max) {
        continue;
      }
      const CFX_FloatRect& box = rects[index];
      int hits = 0;
      for (const CFX_FloatRect& slot : slots) {
        if (box.left < slot.right && box.right > slot.left) {
          ++hits;
        }
      }
      if (hits != 1) {
        continue;
      }
      claimed[index] = true;
      region.push_back(index);
    }
    // TC-015-04: a summary row ("total") whose label sits in a grid column and
    // whose amounts are in columns the grid has no cells for (an empty data
    // block) belongs to the grid. Without it the label and the amounts are
    // glued into one line. The row must be within |kSummaryRowPitchFactor| row
    // pitches of the grid, and every box that reaches the grid columns must
    // reach exactly one.
    // A slot is where every row has a box. A summary label is usually shorter
    // or indented, so it is tested against the whole extent of its column.
    std::vector<CFX_FloatRect> column_extents = slots;
    for (size_t i = 0; i < slots.size(); ++i) {
      for (size_t index : region) {
        if (rects[index].left < slots[i].right &&
            rects[index].right > slots[i].left) {
          column_extents[i].Union(rects[index]);
        }
      }
    }
    for (const RowBand& band : multi_box) {
      if (pitch <= 0 || band.indexes.size() < 2 ||
          band.center_y < group.back().center_y - kSummaryRowPitchFactor * pitch ||
          band.center_y > group.front().center_y + kSummaryRowPitchFactor * pitch) {
        continue;
      }
      bool usable = true;
      size_t on_grid = 0;
      for (size_t index : band.indexes) {
        if (claimed[index]) {
          usable = false;
          break;
        }
        int hits = 0;
        for (const CFX_FloatRect& column : column_extents) {
          if (rects[index].left < column.right &&
              rects[index].right > column.left) {
            ++hits;
          }
        }
        if (hits > 1) {
          usable = false;
          break;
        }
        on_grid += static_cast<size_t>(hits);
      }
      // Exactly one label in the grid, and at least one amount outside it. Two
      // boxes in the grid columns are a header or a data row, not a total.
      if (!usable || on_grid != 1 || band.indexes.size() < 2) {
        continue;
      }
      for (size_t index : band.indexes) {
        claimed[index] = true;
        region.push_back(index);
      }
    }
    regions.push_back(std::move(region));
  }
  return regions;
}

std::vector<PlannedItem> OrderTableRegion(const Rects& raw_rects,
                                          const std::vector<size_t>& region) {
  std::vector<PlannedItem> plan;
  if (region.empty() || region.size() > raw_rects.size()) {
    return plan;
  }
  Rects rects;
  rects.reserve(raw_rects.size());
  for (const CFX_FloatRect& rect : raw_rects) {
    rects.push_back(Normalized(rect));
  }
  const float median = MedianHeight(rects, region);
  if (median <= 0) {
    return plan;
  }
  bool first = true;
  for (const RowBand& band : ClusterRegionRows(rects, region, median)) {
    for (size_t index : OrderRowBand(rects, band.indexes, median)) {
      plan.push_back({index, !first});
      first = false;
    }
  }
  return plan;
}
std::vector<size_t> CombCellSpanStarts(
    const std::vector<GlyphDisplaySpanX>& spans) {
  const size_t count = spans.size();
  if (count < kCombMinGutters + 1) {
    return {};
  }

  // Sort glyph indices left-to-right by visual left edge (with center
  // tie-break).
  std::vector<size_t> order(count);
  std::iota(order.begin(), order.end(), 0);
  std::stable_sort(order.begin(), order.end(), [&spans](size_t a, size_t b) {
    if (spans[a].left != spans[b].left) {
      return spans[a].left < spans[b].left;
    }
    return spans[a].center() < spans[b].center();
  });

  // Measure empty horizontal whitespace gaps between adjacent glyph boxes:
  // gap > 0 means there is open space between prev.right and curr.left.
  // gap <= 0 means glyphs touch or overlap (keep within the same word/run).
  std::vector<float> gaps;
  gaps.reserve(count - 1);
  for (size_t i = 1; i < count; ++i) {
    const float gap = spans[order[i]].left - spans[order[i - 1]].right;
    if (gap > kMinEmptyGlyphGap) {
      gaps.push_back(gap);
    }
  }

  if (gaps.size() < kCombMinGutters) {
    return {};
  }

  // Use median positive gap as reference pitch/scale.
  std::vector<float> ordered = gaps;
  const size_t middle = ordered.size() / 2;
  std::nth_element(ordered.begin(), ordered.begin() + middle, ordered.end());
  const float pitch = ordered[middle];
  if (pitch <= 0.0f) {
    return {};
  }

  // A cell gutter is as wide as a column gutter: at least kMinGutterAbsolute
  // and kMinGutterHeightRatio glyph heights. Justified prose has uniform word
  // gaps that look like a comb at any smaller width: a word space is a fraction
  // of an em, a table column gap is wider than the glyph is high.
  std::vector<float> heights;
  heights.reserve(count);
  for (const GlyphDisplaySpanX& span : spans) {
    if (span.height > 0.0f) {
      heights.push_back(span.height);
    }
  }
  float median_height = 0.0f;
  if (!heights.empty()) {
    const size_t mid = heights.size() / 2;
    std::nth_element(heights.begin(), heights.begin() + mid, heights.end());
    median_height = heights[mid];
  }
  const float min_gutter =
      std::max(kMinGutterAbsolute, kMinGutterHeightRatio * median_height);

  // Detect periodic gutters using actual inter-glyph gaps only.
  std::vector<size_t> gutter_at;
  float gutter_min = 0.0f;
  float gutter_max = 0.0f;
  for (size_t i = 1; i < count; ++i) {
    const float gap = spans[order[i]].left - spans[order[i - 1]].right;
    if (gap <= kMinEmptyGlyphGap || gap < kCombPitchRatio * pitch ||
        gap < min_gutter) {
      continue;
    }
    if (gutter_at.empty()) {
      gutter_min = gap;
      gutter_max = gap;
    } else {
      gutter_min = std::min(gutter_min, gap);
      gutter_max = std::max(gutter_max, gap);
    }
    gutter_at.push_back(i);
  }

  if (gutter_at.size() < kCombMinGutters || gutter_min <= 0.0f ||
      gutter_max > gutter_min * kCombWidthFactor) {
    return {};
  }

  std::vector<size_t> starts;
  starts.reserve(1 + gutter_at.size());
  starts.push_back(order.front());
  for (size_t visual : gutter_at) {
    starts.push_back(order[visual]);
  }
  return starts;
}
std::vector<size_t> CombCellStarts(const std::vector<float>& centers) {
  const size_t count = centers.size();
  if (count < kCombMinGutters + 1) {
    return {};
  }
  std::vector<size_t> order(count);
  std::iota(order.begin(), order.end(), 0);
  std::sort(order.begin(), order.end(),
            [&centers](size_t a, size_t b) { return centers[a] < centers[b]; });
  std::vector<float> steps;
  steps.reserve(count - 1);
  for (size_t i = 1; i < count; ++i) {
    const float step = centers[order[i]] - centers[order[i - 1]];
    if (step > 0) {
      steps.push_back(step);
    }
  }
  if (steps.size() < kCombMinGutters) {
    return {};
  }
  std::vector<float> ordered = steps;
  const size_t middle = ordered.size() / 2;
  std::nth_element(ordered.begin(), ordered.begin() + middle, ordered.end());
  const float pitch = ordered[middle];
  if (pitch <= 0) {
    return {};
  }

  float step_min = steps.front();
  float step_max = steps.front();
  for (float step : steps) {
    step_min = std::min(step_min, step);
    step_max = std::max(step_max, step);
  }
  const bool uniform = step_min > 0 &&
                       step_max <= step_min * kCombWidthFactor &&
                       pitch >= kMinGutterAbsolute;

  std::vector<size_t> gutter_at;
  if (uniform) {
    for (size_t i = 1; i < count; ++i) {
      if (centers[order[i]] - centers[order[i - 1]] > 0) {
        gutter_at.push_back(i);
      }
    }
  } else {
    float gutter_min = 0;
    float gutter_max = 0;
    for (size_t i = 1; i < count; ++i) {
      const float step = centers[order[i]] - centers[order[i - 1]];
      if (step < kCombPitchRatio * pitch) {
        continue;
      }
      if (gutter_at.empty()) {
        gutter_min = step;
        gutter_max = step;
      } else {
        gutter_min = std::min(gutter_min, step);
        gutter_max = std::max(gutter_max, step);
      }
      gutter_at.push_back(i);
    }
    if (gutter_at.size() < kCombMinGutters || gutter_min <= 0 ||
        gutter_max > gutter_min * kCombWidthFactor) {
      return {};
    }
  }
  if (gutter_at.size() < kCombMinGutters) {
    return {};
  }
  std::vector<size_t> starts;
  starts.push_back(order.front());
  for (size_t visual : gutter_at) {
    starts.push_back(order[visual]);
  }
  return starts;
}

std::vector<size_t> BaselinePairBreaks(const Rects& raw_rects,
                                       const std::vector<size_t>& eligible) {
  std::vector<size_t> breaks;
  if (eligible.size() < 2 || raw_rects.empty()) {
    return breaks;
  }
  Rects rects;
  rects.reserve(raw_rects.size());
  for (const CFX_FloatRect& rect : raw_rects) {
    rects.push_back(Normalized(rect));
  }
  std::vector<size_t> indexes;
  indexes.reserve(eligible.size());
  for (size_t index : eligible) {
    if (index < rects.size()) {
      indexes.push_back(index);
    }
  }
  if (indexes.size() < 2) {
    return breaks;
  }
  const float median = MedianHeight(rects, indexes);
  if (median <= 0) {
    return breaks;
  }
  const float min_gutter =
      std::max(kMinGutterAbsolute, kMinGutterHeightRatio * median);
  const float tolerance = median * 0.5f;
  std::sort(indexes.begin(), indexes.end(), [&rects](size_t a, size_t b) {
    return CenterY(rects[a]) > CenterY(rects[b]);
  });

  struct Band {
    std::vector<size_t> indexes;
    float center_y = 0;
  };
  std::vector<Band> bands;
  for (size_t index : indexes) {
    const float y = CenterY(rects[index]);
    if (bands.empty() || std::fabs(y - bands.back().center_y) > tolerance) {
      Band band;
      band.center_y = y;
      bands.push_back(std::move(band));
    }
    Band& band = bands.back();
    band.indexes.push_back(index);
    float sum = 0;
    for (size_t member : band.indexes) {
      sum += CenterY(rects[member]);
    }
    band.center_y = sum / static_cast<float>(band.indexes.size());
  }

  struct Pair {
    std::vector<size_t> first;
    std::vector<size_t> second;
  };
  std::vector<Pair> pairs;
  for (Band& band : bands) {
    if (band.indexes.size() < 2) {
      continue;
    }
    std::sort(
        band.indexes.begin(), band.indexes.end(),
        [&rects](size_t a, size_t b) { return rects[a].left < rects[b].left; });
    std::vector<std::vector<size_t>> clusters;
    std::vector<size_t> current;
    float max_right = rects[band.indexes.front()].right;
    for (size_t index : band.indexes) {
      if (!current.empty() && rects[index].left - max_right >= min_gutter) {
        clusters.push_back(std::move(current));
        current.clear();
        max_right = rects[index].right;
      }
      current.push_back(index);
      max_right = std::max(max_right, rects[index].right);
    }
    clusters.push_back(std::move(current));
    if (clusters.size() == 2) {
      pairs.push_back({std::move(clusters[0]), std::move(clusters[1])});
    }
  }
  if (pairs.size() >= kMinColumnBaselines) {
    return breaks;
  }
  for (const Pair& pair : pairs) {
    const size_t left_min =
        *std::min_element(pair.first.begin(), pair.first.end());
    const size_t right_min =
        *std::min_element(pair.second.begin(), pair.second.end());
    const size_t earliest = std::min(left_min, right_min);
    const std::vector<size_t>& other =
        earliest == left_min ? pair.second : pair.first;
    breaks.push_back(*std::min_element(other.begin(), other.end()));
  }
  return breaks;
}
namespace {

CFX_FloatRect ComputeRegionBounds(const std::vector<CFX_FloatRect>& rects,
                                  const std::vector<size_t>& region) {
  CFX_FloatRect bounds;
  bool first = true;
  for (size_t idx : region) {
    if (idx >= rects.size()) {
      continue;
    }
    if (first) {
      bounds = rects[idx];
      first = false;
    } else {
      bounds.Union(rects[idx]);
    }
  }
  return bounds;
}

// TC-015-12: Exclude page-wide running header/footer rules and outer frame
// borders. Only count horizontal rule segments strictly interior to the
// candidate region.
size_t CountInteriorHorizontalRules(
    const std::vector<HorizontalRuleSegment>& rule_segments,
    const CFX_FloatRect& region_bounds,
    float page_width) {
  const float region_width = region_bounds.Width();
  const float region_height = region_bounds.Height();
  if (region_width <= 0.0f || region_height <= 0.0f) {
    return 0;
  }

  const float margin_y = std::min(kPerimeterRuleMargin,
                                  region_height * kPerimeterRuleHeightShare);
  size_t interior_count = 0;

  for (const HorizontalRuleSegment& seg : rule_segments) {
    const float left = std::min(seg.x_left, seg.x_right);
    const float right = std::max(seg.x_left, seg.x_right);
    const float length = right - left;
    if (length <= 0.0f) {
      continue;
    }

    // Must span at least half of the candidate region's width.
    const float overlap = std::min(right, region_bounds.right) -
                          std::max(left, region_bounds.left);
    if (overlap < kInteriorRuleMinCoverage * region_width) {
      continue;
    }

    // Exclude page-wide running header / footnote divider lines.
    if (page_width > 0.0f && length >= kPageWideRuleShare * page_width) {
      continue;
    }

    // Exclude top/bottom outer border rules sitting on the region perimeter.
    if (seg.y >= region_bounds.top - margin_y ||
        seg.y <= region_bounds.bottom + margin_y) {
      continue;
    }

    ++interior_count;
  }
  return interior_count;
}

// Cluster region rects into vertical X columns using right-edge / center
// alignment.
std::vector<ColumnCluster> ClusterRegionColumns(
    const std::vector<CFX_FloatRect>& rects,
    const std::vector<size_t>& region) {
  std::vector<size_t> sorted = region;
  std::sort(sorted.begin(), sorted.end(), [&](size_t a, size_t b) {
    return rects[a].right > rects[b].right;  // RTL visual order: right to left
  });

  std::vector<ColumnCluster> cols;
  for (size_t idx : sorted) {
    const CFX_FloatRect& r = rects[idx];
    bool placed = false;
    for (ColumnCluster& col : cols) {
      const float overlap =
          std::min(col.x_right, r.right) - std::max(col.x_left, r.left);
      const float min_w = std::max(1.0f, std::min(col.width(), r.Width()));
      if (overlap > 0.35f * min_w ||
          std::fabs(col.x_right - r.right) <= kColumnClusterXTolerance) {
        col.x_left = std::min(col.x_left, r.left);
        col.x_right = std::max(col.x_right, r.right);
        col.rect_indices.push_back(idx);
        placed = true;
        break;
      }
    }
    if (!placed) {
      ColumnCluster col;
      col.x_left = r.left;
      col.x_right = r.right;
      col.rect_indices.push_back(idx);
      cols.push_back(std::move(col));
    }
  }

  // Merge clusters whose horizontal intervals overlap or are separated by less
  // than a real column gutter (e.g., fragments of a single justified line
  // separated by a word space, or clusters that overlap after greedy
  // expansion).
  if (cols.size() > 1) {
    std::sort(cols.begin(), cols.end(),
              [](const ColumnCluster& a, const ColumnCluster& b) {
                if (a.x_left != b.x_left) {
                  return a.x_left < b.x_left;
                }
                return a.x_right < b.x_right;
              });
    std::vector<ColumnCluster> merged;
    merged.reserve(cols.size());
    for (ColumnCluster& col : cols) {
      if (!merged.empty() &&
          col.x_left - merged.back().x_right < kMinGutterAbsolute) {
        merged.back().x_right = std::max(merged.back().x_right, col.x_right);
        merged.back().rect_indices.insert(merged.back().rect_indices.end(),
                                          col.rect_indices.begin(),
                                          col.rect_indices.end());
      } else {
        merged.push_back(std::move(col));
      }
    }
    std::sort(merged.begin(), merged.end(),
              [](const ColumnCluster& a, const ColumnCluster& b) {
                return a.x_right > b.x_right;  // Restore RTL visual order.
              });
    cols = std::move(merged);
  }

  if (IsLeg015DebugEnabled()) {
    std::fprintf(stderr,
                 "[LEG015_DEBUG] ClusterRegionColumns: region=%zu -> cols=%zu\n",
                 region.size(), cols.size());
    for (size_t c = 0; c < cols.size(); ++c) {
      std::fprintf(stderr,
                   "  col[%zu]: x=[%.1f..%.1f] w=%.1f items=%zu\n",
                   c, cols[c].x_left, cols[c].x_right, cols[c].width(),
                   cols[c].rect_indices.size());
      const size_t sample = std::min<size_t>(cols[c].rect_indices.size(), 6);
      for (size_t s = 0; s < sample; ++s) {
        const size_t ridx = cols[c].rect_indices[s];
        const CFX_FloatRect& rr = rects[ridx];
        std::fprintf(stderr,
                     "    rect[%zu]: x=[%.1f..%.1f] w=%.1f y=[%.1f..%.1f] h=%.1f\n",
                     ridx, rr.left, rr.right, rr.Width(), rr.bottom, rr.top,
                     rr.Height());
      }
    }
  }
  return cols;
}

// TC-015-11. The helpers below classify the text of one object. They work on
// UTF-16 code units so Arabic-Indic digits, Arabic ordinals and the Private Use
// bullets that Word writes with the Symbol font are all seen.

bool IsSpaceLike(wchar_t ch) {
  return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n' ||
         ch == 0x00A0 || ch == 0x061C || ch == 0x200E || ch == 0x200F ||
         (ch >= 0x202A && ch <= 0x202E) || (ch >= 0x2066 && ch <= 0x2069) ||
         ch == 0xFEFF;
}

std::wstring_view TrimSpaceLike(std::wstring_view sv) {
  while (!sv.empty() && IsSpaceLike(sv.front())) {
    sv.remove_prefix(1);
  }
  while (!sv.empty() && IsSpaceLike(sv.back())) {
    sv.remove_suffix(1);
  }
  return sv;
}

bool IsAnyDigit(wchar_t ch) {
  return (ch >= L'0' && ch <= L'9') || (ch >= 0x0660 && ch <= 0x0669) ||
         (ch >= 0x06F0 && ch <= 0x06F9);
}

bool IsDash(wchar_t ch) {
  return ch == L'-' || ch == 0x2010 || ch == 0x2011 || ch == 0x2013 ||
         ch == 0x2014 || ch == 0x2212;
}

bool IsBulletGlyph(wchar_t ch) {
  switch (ch) {
    case 0x2022:  // bullet
    case 0x00B7:  // middle dot
    case 0x2023:
    case 0x2043:
    case 0x2219:
    case 0x25A0:
    case 0x25A1:
    case 0x25AA:
    case 0x25AB:
    case 0x25C6:
    case 0x25C7:
    case 0x25CB:
    case 0x25CF:
    case 0x25E6:
    case 0xF0A7:  // Wingdings / Symbol bullets in the Private Use Area
    case 0xF0B7:
    case 0xF0D8:
    case 0xF076:
    case L'*':
      return true;
    default:
      return IsDash(ch);  // U+2212 is the bullet of bct2.pdf
  }
}

bool IsListTerminator(wchar_t ch) {
  return ch == L'.' || ch == L')' || ch == L'(' || ch == L':' || IsDash(ch);
}

bool IsEnumeratorLetter(wchar_t ch) {
  return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') ||
         (ch >= 0x0621 && ch <= 0x064A);
}

// "1.", "12)", "(3)", "1-", "a)" and "\u0623-": one to three digits or one letter,
// then one terminator and nothing else. A bare token ("12", "SAR") or text
// after the terminator ("2.78%", "1-25") is data, not a marker. An opening
// parenthesis may be written either way round because pre-mirrored RTL text
// stores "(" and ")" swapped.
bool IsEnumeratorMarker(std::wstring_view s) {
  size_t i = 0;
  const bool has_lead = i < s.size() && (s[i] == L'(' || s[i] == L')');
  if (has_lead) {
    ++i;
  }
  const size_t token_begin = i;
  while (i < s.size() && IsAnyDigit(s[i])) {
    ++i;
  }
  const size_t digits = i - token_begin;
  if (digits == 0 && i < s.size() && IsEnumeratorLetter(s[i])) {
    ++i;
  } else if (digits == 0 || digits > 3) {
    return false;
  }
  // Arabic lists often put a space before the terminator: "alef -", "1 -".
  while (i < s.size() && IsSpaceLike(s[i])) {
    ++i;
  }
  if (i >= s.size() || !IsListTerminator(s[i])) {
    return false;
  }
  const wchar_t terminator = s[i];
  ++i;
  if (i != s.size()) {
    return false;
  }
  return !has_lead || terminator == L')' || terminator == L'(';
}

// Arabic ordinal words ("\u0623\u0648\u0644\u0627\u064B", "\u062B\u0627\u0646\u064A\u0627\u064B", ...) with optional
// dash or colon. Diacritics are dropped and hamza forms of alef are folded.
bool IsArabicOrdinalMarker(std::wstring_view s) {
  std::wstring word;
  for (wchar_t ch : s) {
    if ((ch >= 0x064B && ch <= 0x065F) || ch == 0x0640 || IsSpaceLike(ch)) {
      continue;
    }
    if (ch == 0x0622 || ch == 0x0623 || ch == 0x0625) {
      ch = 0x0627;
    }
    word.push_back(ch);
  }
  while (!word.empty() &&
         (IsDash(word.back()) || word.back() == L':' || word.back() == L'.')) {
    word.pop_back();
  }
  static constexpr std::wstring_view kOrdinals[] = {
      L"\u0627\u0648\u0644\u0627",              // first
      L"\u062B\u0627\u0646\u064A\u0627",        // second
      L"\u062B\u0627\u0644\u062B\u0627",        // third
      L"\u0631\u0627\u0628\u0639\u0627",        // fourth
      L"\u062E\u0627\u0645\u0633\u0627",        // fifth
      L"\u0633\u0627\u062F\u0633\u0627",        // sixth
      L"\u0633\u0627\u0628\u0639\u0627",        // seventh
      L"\u062B\u0627\u0645\u0646\u0627",        // eighth
      L"\u062A\u0627\u0633\u0639\u0627",        // ninth
      L"\u0639\u0627\u0634\u0631\u0627",        // tenth
  };
  for (std::wstring_view ordinal : kOrdinals) {
    if (word == ordinal) {
      return true;
    }
  }
  return false;
}

// True when |raw_text| is nothing but a list marker. A lone dash counts; the
// column-level share test keeps a table column with an occasional "-" cell.
bool IsExplicitListMarkerText(std::wstring_view raw_text) {
  const std::wstring_view s = TrimSpaceLike(raw_text);
  if (s.empty()) {
    return false;
  }
  if (s.size() == 1 && IsBulletGlyph(s.front())) {
    return true;
  }
  return IsEnumeratorMarker(s) || IsArabicOrdinalMarker(s);
}

bool IsCurrencyOrPercent(wchar_t ch) {
  return ch == L'%' || ch == 0x066A || ch == L'$' || ch == 0x20AC ||
         ch == 0x00A3 || ch == 0x00A5 || ch == 0xFDFC;
}

// A short cell that is data: a percentage or currency amount, a number (also a
// grouped, decimal, dated or ranged one), a number with a letter, or a 2-5
// letter uppercase code such as SAR, EUR, USD, PDF or XML. Such a narrow column
// is a data column, never a marker column.
bool LooksLikeTabularDataToken(std::wstring_view trimmed) {
  if (trimmed.empty() || trimmed.size() > kMaxDataTokenLength) {
    return false;
  }
  size_t digits = 0;
  size_t upper = 0;
  size_t other = 0;
  for (wchar_t ch : trimmed) {
    if (IsCurrencyOrPercent(ch)) {
      return true;
    }
    if (IsAnyDigit(ch)) {
      ++digits;
    } else if (ch >= L'A' && ch <= L'Z') {
      ++upper;
    } else if (!(ch == L',' || ch == L'.' || ch == L'/' || ch == L':' ||
                 ch == L'+' || ch == 0x066B || ch == 0x066C ||
                 IsSpaceLike(ch) || IsDash(ch))) {
      ++other;
    }
  }
  if (digits > 0) {
    return other == 0 && (upper == 0 || trimmed.size() <= 12);
  }
  return other == 0 && upper == trimmed.size() && upper >= 2 && upper <= 5;
}

// A character that can belong to a number: a digit, a separator, a sign or a
// currency or percent symbol.
bool IsNumericTokenChar(wchar_t ch) {
  return IsAnyDigit(ch) || IsCurrencyOrPercent(ch) || IsDash(ch) ||
         ch == L',' || ch == L'.' || ch == L'/' || ch == L':' || ch == L'+' ||
         ch == L'(' || ch == L')' || ch == 0x066B || ch == 0x066C;
}

// Words of a text for the prose tests. A number is not a word, however its
// digit groups are written: "250 000" and "1 250 000" are amounts, so a column
// of equally wide amounts is not three-word justified prose (TC-015-01).
size_t CountWords(std::wstring_view trimmed) {
  size_t words = 0;
  bool token_counted = false;
  for (wchar_t ch : trimmed) {
    if (IsSpaceLike(ch)) {
      token_counted = false;
    } else if (!token_counted && !IsNumericTokenChar(ch)) {
      token_counted = true;
      ++words;
    }
  }
  return words;
}

// Number of distinct baselines among the boxes in |indices|.
size_t CountBaselines(const std::vector<CFX_FloatRect>& rects,
                      const std::vector<size_t>& indices) {
  std::vector<float> tops;
  tops.reserve(indices.size());
  for (size_t idx : indices) {
    if (idx < rects.size()) {
      tops.push_back(rects[idx].top);
    }
  }
  std::sort(tops.begin(), tops.end(), std::greater<float>());
  size_t count = 0;
  float previous = 0.0f;
  for (float top : tops) {
    if (count == 0 || previous - top > kRowClusterYTolerance) {
      ++count;
    }
    previous = top;
  }
  return count;
}

}  // namespace

namespace {

enum class ColumnKind {
  kContent,         // words, data, or anything not marker-like
  kTextMarker,      // the text of the boxes is a list marker
  kGeometryMarker,  // no text; the boxes are only marker-sized
};

// TC-015-11. |item_texts| is indexed like |rects|; a missing or blank text
// leaves the geometry as the only evidence. A column with enough data tokens
// (SAR, 2.78%, 1-25) is content however narrow it is.
ColumnKind ClassifyColumn(const std::vector<CFX_FloatRect>& rects,
                          const ColumnCluster& col,
                          const std::vector<std::wstring>& item_texts) {
  size_t valid_items = 0;
  size_t marker_text_items = 0;
  size_t data_text_items = 0;
  size_t narrow_geometry_items = 0;

  for (size_t idx : col.rect_indices) {
    if (idx >= rects.size()) {
      continue;
    }
    ++valid_items;
    if (idx < item_texts.size()) {
      const std::wstring_view trimmed = TrimSpaceLike(item_texts[idx]);
      if (!trimmed.empty()) {
        if (IsExplicitListMarkerText(trimmed)) {
          ++marker_text_items;
        } else if (LooksLikeTabularDataToken(trimmed)) {
          ++data_text_items;
        }
        continue;
      }
    }
    const CFX_FloatRect& r = rects[idx];
    const float height = std::max(1.0f, r.Height());
    if (r.Width() <= std::max(kMarkerMaxWidth, kMarkerWidthHeightRatio * height) ||
        col.width() < kMinSubstantiveColumnWidth) {
      ++narrow_geometry_items;
    }
  }

  if (valid_items == 0) {
    return ColumnKind::kTextMarker;
  }
  const float total = static_cast<float>(valid_items);
  if (static_cast<float>(data_text_items) / total >= kDataColumnShare) {
    return ColumnKind::kContent;
  }
  if (static_cast<float>(marker_text_items + narrow_geometry_items) / total >=
      kMarkerShareThreshold) {
    return marker_text_items > 0 ? ColumnKind::kTextMarker
                                 : ColumnKind::kGeometryMarker;
  }
  return ColumnKind::kContent;
}

// TC-015-11: a table has at least two substantive columns. A column of list
// markers is not one. A column that is only marker-sized by geometry (no text)
// is a marker column only when it looks like the number beside wrapped text:
// the other column has more baselines, there are fewer than three columns and
// no interior rules. Two or more interior rules are a table grid and make every
// column substantive.
bool HasTwoSubstantiveColumns(const std::vector<CFX_FloatRect>& rects,
                              const std::vector<ColumnCluster>& cols,
                              const std::vector<std::wstring>& item_texts,
                              size_t interior_rules) {
  std::vector<size_t> baselines;
  baselines.reserve(cols.size());
  size_t max_baselines = 0;
  for (const ColumnCluster& col : cols) {
    baselines.push_back(CountBaselines(rects, col.rect_indices));
    max_baselines = std::max(max_baselines, baselines.back());
  }

  size_t substantive = 0;
  for (size_t i = 0; i < cols.size(); ++i) {
    switch (ClassifyColumn(rects, cols[i], item_texts)) {
      case ColumnKind::kContent:
        ++substantive;
        break;
      case ColumnKind::kTextMarker:
        if (interior_rules >= kGridMinInteriorRules) {
          ++substantive;
        }
        break;
      case ColumnKind::kGeometryMarker:
        if (cols.size() >= 3 || interior_rules > 0 ||
            baselines[i] >= max_baselines) {
          ++substantive;
        }
        break;
    }
  }
  return substantive >= 2;
}

// TC-015-09 & TC-015-10: true for a column of justified prose: at least
// kMinJustifiedLines lines, each as wide as kJustifiedMinWidthHeightRatio line
// heights, and kJustifiedFlushRatio of the lines but the last flush with both
// column edges. When text is available it must also be wordy (three or more
// words per object), so a column of dates or codes is not prose. A narrow
// uniform column (SAR, 2.78%) fails the width test.
bool IsJustifiedProseColumn(const std::vector<CFX_FloatRect>& rects,
                            const ColumnCluster& col,
                            const std::vector<std::wstring>& item_texts) {
  if (col.rect_indices.size() < kMinJustifiedLines || col.width() <= 0.0f) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsJustifiedProseColumn: x=[%.1f..%.1f] "
                   "EARLY_RETURN(items=%zu < %zu or w=%.1f <= 0)\n",
                   col.x_left, col.x_right, col.rect_indices.size(),
                   kMinJustifiedLines, col.width());
    }
    return false;
  }

  std::vector<size_t> ordered;
  std::vector<float> heights;
  ordered.reserve(col.rect_indices.size());
  heights.reserve(col.rect_indices.size());
  for (size_t idx : col.rect_indices) {
    if (idx >= rects.size()) {
      continue;
    }
    ordered.push_back(idx);
    heights.push_back(std::max(1.0f, rects[idx].Height()));
  }
  if (ordered.size() < kMinJustifiedLines) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsJustifiedProseColumn: x=[%.1f..%.1f] "
                   "EARLY_RETURN(ordered=%zu < %zu)\n",
                   col.x_left, col.x_right, ordered.size(), kMinJustifiedLines);
    }
    return false;
  }

  std::nth_element(heights.begin(), heights.begin() + heights.size() / 2,
                   heights.end());
  const float median_height = heights[heights.size() / 2];
  const float line_y_tol =
      std::max(kRowClusterYTolerance, 0.5f * median_height);

  // Group fragments of this column into visual lines first, accumulating words
  // across fragments on the same baseline so split PDF text objects are not
  // misclassified as non-wordy cells.
  std::sort(ordered.begin(), ordered.end(),
            [&](size_t a, size_t b) { return CenterY(rects[a]) > CenterY(rects[b]); });
  struct VisualLine {
    CFX_FloatRect box;
    size_t words = 0;
    bool has_text = false;
  };
  std::vector<VisualLine> lines;
  for (size_t idx : ordered) {
    const CFX_FloatRect& r = rects[idx];
    size_t item_words = 0;
    bool item_has_text = false;
    if (idx < item_texts.size()) {
      const std::wstring_view trimmed = TrimSpaceLike(item_texts[idx]);
      if (!trimmed.empty()) {
        item_has_text = true;
        item_words = CountWords(trimmed);
      }
    }
    if (!lines.empty() &&
        std::fabs(CenterY(lines.back().box) - CenterY(r)) <= line_y_tol) {
      lines.back().box.Union(r);
      lines.back().words += item_words;
      lines.back().has_text = lines.back().has_text || item_has_text;
    } else {
      lines.push_back({r, item_words, item_has_text});
    }
  }
  if (lines.size() < kMinJustifiedLines) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsJustifiedProseColumn: x=[%.1f..%.1f] "
                   "EARLY_RETURN(lines=%zu < %zu)\n",
                   col.x_left, col.x_right, lines.size(), kMinJustifiedLines);
    }
    return false;
  }

  size_t texted_lines = 0;
  size_t wordy_lines = 0;
  for (const VisualLine& line : lines) {
    if (line.has_text) {
      ++texted_lines;
      if (line.words >= kJustifiedMinWords) {
        ++wordy_lines;
      }
    }
  }
  if (texted_lines > 0 && wordy_lines * 2 < texted_lines) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsJustifiedProseColumn: x=[%.1f..%.1f] "
                   "EARLY_RETURN(wordy_lines=%zu texted_lines=%zu)\n",
                   col.x_left, col.x_right, wordy_lines, texted_lines);
    }
    return false;
  }

  // The last line of a paragraph is naturally ragged. Compare body lines
  // against their median left and right margins so a single indented or
  // overhanging line does not break justified-column detection.
  const size_t body_lines = lines.size() - 1;
  std::vector<float> body_lefts;
  std::vector<float> body_rights;
  body_lefts.reserve(body_lines);
  body_rights.reserve(body_lines);
  for (size_t i = 0; i < body_lines; ++i) {
    body_lefts.push_back(lines[i].box.left);
    body_rights.push_back(lines[i].box.right);
  }
  std::nth_element(body_lefts.begin(), body_lefts.begin() + body_lines / 2,
                   body_lefts.end());
  std::nth_element(body_rights.begin(), body_rights.begin() + body_lines / 2,
                   body_rights.end());
  const float ref_left = body_lefts[body_lines / 2];
  const float ref_right = body_rights[body_lines / 2];
  const float ref_width = ref_right - ref_left;
  if (ref_width < kJustifiedMinWidthHeightRatio * median_height) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsJustifiedProseColumn: x=[%.1f..%.1f] "
                   "EARLY_RETURN(ref_w=%.1f < %.1f, med_h=%.1f)\n",
                   col.x_left, col.x_right, ref_width,
                   kJustifiedMinWidthHeightRatio * median_height,
                   median_height);
    }
    return false;
  }

  size_t flush_both_edges = 0;
  for (size_t i = 0; i < body_lines; ++i) {
    const bool flush_left =
        std::fabs(lines[i].box.left - ref_left) <= kJustifiedEdgeTolerance;
    const bool flush_right =
        std::fabs(lines[i].box.right - ref_right) <= kJustifiedEdgeTolerance;
    if (flush_left && flush_right) {
      ++flush_both_edges;
    }
  }
  const float flush_ratio =
      static_cast<float>(flush_both_edges) / static_cast<float>(body_lines);
  const bool result = flush_ratio >= kJustifiedFlushRatio;
  if (IsLeg015DebugEnabled()) {
    std::fprintf(stderr,
                 "[LEG015_DEBUG] IsJustifiedProseColumn: x=[%.1f..%.1f] "
                 "ref=[%.1f..%.1f] w=%.1f med_h=%.1f lines=%zu body=%zu "
                 "flush=%zu ratio=%.2f texted_lines=%zu wordy_lines=%zu -> %s\n",
                 col.x_left, col.x_right, ref_left, ref_right, ref_width,
                 median_height, lines.size(), body_lines, flush_both_edges,
                 flush_ratio, texted_lines, wordy_lines,
                 result ? "JUSTIFIED" : "NO");
  }
  return result;
}

// TC-015-13: a single column of short lines at an even line step is a bullet
// list or verse, not a table.
bool IsShortLineBulletsOrVerse(const std::vector<CFX_FloatRect>& rects,
                               const std::vector<size_t>& region,
                               const std::vector<ColumnCluster>& cols) {
  if (cols.size() != 1 || region.size() < 3) {
    return false;
  }
  std::vector<size_t> ordered;
  for (size_t idx : region) {
    if (idx < rects.size()) {
      ordered.push_back(idx);
    }
  }
  std::sort(ordered.begin(), ordered.end(),
            [&](size_t a, size_t b) { return rects[a].top > rects[b].top; });

  float min_dy = std::numeric_limits<float>::max();
  float max_dy = 0.0f;
  size_t gaps = 0;
  for (size_t i = 1; i < ordered.size(); ++i) {
    const float dy = rects[ordered[i - 1]].top - rects[ordered[i]].top;
    if (dy > 2.0f) {
      min_dy = std::min(min_dy, dy);
      max_dy = std::max(max_dy, dy);
      ++gaps;
    }
  }
  return gaps >= 2 && min_dy > 0.0f && max_dy <= min_dy * kVerseMaxStepRatio;
}

bool IsWholeRegionProse(const std::vector<CFX_FloatRect>& rects,
                        const std::vector<size_t>& region,
                        const std::vector<ColumnCluster>& cols,
                        size_t interior_rules,
                        const std::vector<std::wstring>& item_texts,
                        size_t justified_columns) {
  // Ruled grids and empty/trivial regions are not whole-region prose.
  if (region.size() < kMinJustifiedLines ||
      interior_rules >= kGridMinInteriorRules) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsWholeRegionProse: EARLY_RETURN(region=%zu "
                   "interior_rules=%zu)\n",
                   region.size(), interior_rules);
    }
    return false;
  }

  std::vector<size_t> ordered;
  std::vector<float> heights;
  ordered.reserve(region.size());
  heights.reserve(region.size());
  for (size_t idx : region) {
    if (idx >= rects.size()) {
      continue;
    }
    ordered.push_back(idx);
    heights.push_back(std::max(1.0f, rects[idx].Height()));
  }
  if (ordered.size() < kMinJustifiedLines) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsWholeRegionProse: EARLY_RETURN(ordered=%zu)\n",
                   ordered.size());
    }
    return false;
  }

  // Median height for visual-line tolerance and width-to-height ratio check.
  std::nth_element(heights.begin(), heights.begin() + heights.size() / 2,
                   heights.end());
  const float median_height = heights[heights.size() / 2];
  const float line_y_tol =
      std::max(kRowClusterYTolerance, 0.5f * median_height);

  // Assemble visual lines across the region (top-to-bottom), accumulating
  // words per visual line so fragmented PDF text objects are counted together.
  std::sort(ordered.begin(), ordered.end(), [&](size_t a, size_t b) {
    return CenterY(rects[a]) > CenterY(rects[b]);
  });
  struct RegionLine {
    CFX_FloatRect box;
    size_t words = 0;
    bool has_text = false;
  };
  std::vector<RegionLine> lines;
  for (size_t idx : ordered) {
    const CFX_FloatRect& r = rects[idx];
    size_t item_words = 0;
    bool item_has_text = false;
    if (idx < item_texts.size()) {
      const std::wstring_view trimmed = TrimSpaceLike(item_texts[idx]);
      if (!trimmed.empty()) {
        item_has_text = true;
        item_words = CountWords(trimmed);
      }
    }
    if (!lines.empty() &&
        std::fabs(CenterY(lines.back().box) - CenterY(r)) <= line_y_tol) {
      lines.back().box.Union(r);
      lines.back().words += item_words;
      lines.back().has_text = lines.back().has_text || item_has_text;
    } else {
      lines.push_back({r, item_words, item_has_text});
    }
  }
  if (lines.size() < kMinJustifiedLines) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsWholeRegionProse: EARLY_RETURN(lines=%zu < %zu)\n",
                   lines.size(), kMinJustifiedLines);
    }
    return false;
  }

  size_t texted_lines = 0;
  size_t wordy_lines = 0;
  size_t prose_wide_lines = 0;
  const float min_prose_width = kJustifiedMinWidthHeightRatio * median_height;
  for (const RegionLine& line : lines) {
    if (line.has_text) {
      ++texted_lines;
      if (line.words >= kJustifiedMinWords) {
        ++wordy_lines;
      }
    }
    if (line.box.Width() >= min_prose_width) {
      ++prose_wide_lines;
    }
  }

  // Require wordy text when strings are available (prevents dates/codes/numbers).
  if (texted_lines > 0 && wordy_lines * 2 < texted_lines) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsWholeRegionProse: EARLY_RETURN(wordy_lines=%zu "
                   "texted_lines=%zu)\n",
                   wordy_lines, texted_lines);
    }
    return false;
  }

  // At least kJustifiedFlushRatio of lines should reach prose width.
  const float wide_ratio =
      static_cast<float>(prose_wide_lines) / static_cast<float>(lines.size());
  if (wide_ratio < kJustifiedFlushRatio) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsWholeRegionProse: EARLY_RETURN(lines=%zu "
                   "prose_wide=%zu wide_ratio=%.2f min_prose_w=%.1f "
                   "texted_lines=%zu wordy_lines=%zu)\n",
                   lines.size(), prose_wide_lines, wide_ratio, min_prose_width,
                   texted_lines, wordy_lines);
    }
    return false;
  }

  // Guard against multi-column side-by-side layouts that are not justified
  // prose columns: if there are >= 2 columns, require them to be justified
  // prose columns rather than parallel table/data columns.
  const bool result = cols.size() < 2 || justified_columns >= 2;
  if (IsLeg015DebugEnabled()) {
    std::fprintf(stderr,
                 "[LEG015_DEBUG] IsWholeRegionProse: lines=%zu wide_ratio=%.2f "
                 "texted_lines=%zu wordy_lines=%zu cols=%zu justified_cols=%zu -> %s\n",
                 lines.size(), wide_ratio, texted_lines, wordy_lines,
                 cols.size(), justified_columns, result ? "PROSE" : "NO");
  }
  return result;
}

}  // namespace

TableRegionDecision EvaluateTableRegion(
    const std::vector<CFX_FloatRect>& rects,
    const std::vector<size_t>& region,
    const std::vector<HorizontalRuleSegment>& rule_segments,
    float page_width,
    const std::vector<std::wstring>& item_texts) {
  TableRegionDecision decision;
  // Work on a compact, sanitized copy of the region so every index below is in
  // range by construction. |rects| and |item_texts| are never modified.
  std::vector<CFX_FloatRect> local_rects;
  std::vector<std::wstring> local_texts;
  std::vector<size_t> local_region;
  local_rects.reserve(region.size());
  local_region.reserve(region.size());
  for (size_t idx : region) {
    if (idx >= rects.size()) {
      continue;
    }
    CFX_FloatRect rect = rects[idx];
    rect.Normalize();
    if (!std::isfinite(rect.left) || !std::isfinite(rect.right) ||
        !std::isfinite(rect.top) || !std::isfinite(rect.bottom)) {
      continue;
    }
    local_region.push_back(local_rects.size());
    local_rects.push_back(rect);
    if (!item_texts.empty()) {
      local_texts.push_back(idx < item_texts.size() ? item_texts[idx]
                                                    : std::wstring());
    }
  }
  if (local_region.size() < 2) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsAcceptedTableRegion: EARLY_RETURN(local_region=%zu < 2)\n",
                   local_region.size());
    }
    return decision;
  }

  const CFX_FloatRect region_bounds =
      ComputeRegionBounds(local_rects, local_region);
  const std::vector<ColumnCluster> cols =
      ClusterRegionColumns(local_rects, local_region);
  decision.column_count = cols.size();

  // TC-015-13: single-column short-line bullets and verse.
  if (IsShortLineBulletsOrVerse(local_rects, local_region, cols)) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsAcceptedTableRegion: local_region=%zu cols=%zu "
                   "EARLY_RETURN(IsShortLineBulletsOrVerse)\n",
                   local_region.size(), cols.size());
    }
    return decision;
  }

  // TC-015-12: only rules inside the region count; page-wide and perimeter
  // rules are ignored.
  const size_t interior_rules =
      CountInteriorHorizontalRules(rule_segments, region_bounds, page_width);
  decision.interior_rules = interior_rules;

  // LEG-041: a pipe or an underline is not a rule. With fewer than two real
  // interior rules, body text that only looks ruled stays prose. A ruled grid
  // (kGridMinInteriorRules or more) may still contain those characters.
  if (interior_rules < kGridMinInteriorRules) {
    bool separator_glyph = false;
    for (const std::wstring& text : local_texts) {
      size_t leaders = 0;
      size_t other = 0;
      for (wchar_t ch : text) {
        if (ch == L' ' || ch == L'\t') {
          continue;
        }
        const bool leader = ch == L'|' || ch == L'_' || ch == L'.' ||
                            ch == L'-' || ch == 0x2026 || ch == 0x00B7 ||
                            ch == 0x2014 || ch == 0x2500;
        if (ch == L'|') {
          separator_glyph = true;
          break;
        }
        if (leader) {
          ++leaders;
        } else {
          ++other;
        }
      }
      // A stray pipe, or a line that is only a leader/footer rule.
      if (separator_glyph || (leaders >= 4 && other == 0)) {
        separator_glyph = true;
        break;
      }
    }
    if (separator_glyph) {
      return decision;
    }
  }

  // TC-015-11: markers beside text are a list, not a table.
  if (!HasTwoSubstantiveColumns(local_rects, cols, local_texts,
                                interior_rules)) {
    if (IsLeg015DebugEnabled()) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] IsAcceptedTableRegion: local_region=%zu cols=%zu "
                   "interior_rules=%zu EARLY_RETURN(!HasTwoSubstantiveColumns)\n",
                   local_region.size(), cols.size(), interior_rules);
    }
    return decision;
  }

  // A candidate starts above the threshold, so a rule-less table is accepted.
  // Interior rules raise the score; the vetoes lower it.
  float score = kTableBaseScore +
                kInteriorRuleBonus *
                    static_cast<float>(std::min(interior_rules,
                                                kMaxInteriorRuleBonusRules));

  // TC-015-09 & TC-015-10: two or more justified prose columns, wide or
  // narrow, are paragraphs side by side. One justified column beside data
  // columns is an ordinary table.
  size_t justified_columns = 0;
  for (const ColumnCluster& col : cols) {
    if (ClassifyColumn(local_rects, col, local_texts) ==
            ColumnKind::kContent &&
        IsJustifiedProseColumn(local_rects, col, local_texts)) {
      ++justified_columns;
    }
  }
  const float score_before_penalty = score;
  const bool multi_col_justified_prose =
      justified_columns >= 2 && interior_rules < kGridMinInteriorRules;
  const bool whole_region_prose =
      IsWholeRegionProse(local_rects, local_region, cols, interior_rules,
                         local_texts, justified_columns);
  const bool prose_penalty_applied =
      multi_col_justified_prose || whole_region_prose;
  if (prose_penalty_applied) {
    score -= kJustifiedPenalty;
  }
  const bool accepted = score >= kTableLikelihoodThreshold;
  decision.accepted = accepted;
  decision.justified_columns = justified_columns;
  decision.multi_col_justified_prose = multi_col_justified_prose;
  decision.whole_region_prose = whole_region_prose;
  decision.prose_penalty_applied = prose_penalty_applied;
  decision.score_before_penalty = score_before_penalty;
  decision.score = score;
  if (IsLeg015DebugEnabled()) {
    std::fprintf(stderr,
                 "[LEG015_DEBUG] IsAcceptedTableRegion: local_region=%zu "
                 "bounds=[%.1f..%.1f, %.1f..%.1f] interior_rules=%zu cols=%zu "
                 "justified_columns=%zu multi=%d whole=%d score=%.2f->%.2f "
                 "-> %s\n",
                 local_region.size(), region_bounds.left, region_bounds.right,
                 region_bounds.bottom, region_bounds.top, interior_rules,
                 cols.size(), justified_columns,
                 multi_col_justified_prose ? 1 : 0, whole_region_prose ? 1 : 0,
                 score_before_penalty, score, accepted ? "ACCEPT" : "REJECT");
  }
  return decision;
}

bool IsAcceptedTableRegion(
    const std::vector<CFX_FloatRect>& rects,
    const std::vector<size_t>& region,
    const std::vector<HorizontalRuleSegment>& rule_segments,
    float page_width,
    const std::vector<std::wstring>& item_texts) {
  return EvaluateTableRegion(rects, region, rule_segments, page_width,
                             item_texts)
      .accepted;
}

namespace {

// A dot leader or rule drawn with characters. It is the tail of a label, never
// a cell of its own.
bool IsLeaderChar(wchar_t ch) {
  return ch == L'.' || ch == L'_' || ch == L'-' || ch == 0x2026 ||
         ch == 0x00B7 || ch == 0x2013 || ch == 0x2014 || ch == 0x2500;
}

bool HasInk(std::wstring_view text) {
  for (wchar_t ch : text) {
    if (!IsSpaceLike(ch)) {
      return true;
    }
  }
  return false;
}

// A cell of a form header is a word, not a glyph: at least this many letters
// in one text object, set horizontally. A rotated column header, a single
// digit, or one glyph of a page whose text is split per glyph is not a label.
constexpr size_t kFormLabelMinLetters = 3;
constexpr size_t kFormCellMaxLabels = 2;

bool IsFormLabel(std::wstring_view text, const CFX_FloatRect& rect) {
  const float width = rect.right - rect.left;
  const float height = rect.top - rect.bottom;
  if (height <= 0 || width < 1.5f * height) {
    return false;
  }
  size_t letters = 0;
  for (wchar_t ch : text) {
    const FX_BIDICLASS klass = pdfium::unicode::GetBidiClass(ch);
    if (klass == FX_BIDICLASS::kL || klass == FX_BIDICLASS::kR ||
        klass == FX_BIDICLASS::kAL) {
      ++letters;
    }
  }
  return letters >= kFormLabelMinLetters && !IsExplicitListMarkerText(text);
}

bool IsFiniteRect(const CFX_FloatRect& rect) {
  return std::isfinite(rect.left) && std::isfinite(rect.right) &&
         std::isfinite(rect.top) && std::isfinite(rect.bottom);
}

}  // namespace

std::vector<SideBySideRow> FindSideBySideRows(
    const std::vector<CFX_FloatRect>& raw_rects,
    const std::vector<std::wstring>& texts,
    const std::vector<size_t>& eligible) {
  std::vector<SideBySideRow> rows;
  if (eligible.size() < 2 || texts.size() != raw_rects.size() ||
      raw_rects.size() > kMaxItems) {
    return rows;
  }
  Rects rects;
  rects.reserve(raw_rects.size());
  for (const CFX_FloatRect& rect : raw_rects) {
    rects.push_back(Normalized(rect));
  }

  std::vector<size_t> ink;
  std::vector<size_t> blank;
  std::vector<size_t> tall;
  for (size_t index : eligible) {
    if (index >= rects.size() || !IsFiniteRect(rects[index])) {
      continue;
    }
    if (!HasInk(texts[index])) {
      blank.push_back(index);
      continue;
    }
    ink.push_back(index);
    if (rects[index].top - rects[index].bottom > 2.0f) {
      tall.push_back(index);
    }
  }
  if (ink.size() < 2 || tall.empty()) {
    return rows;
  }
  // Dot leaders are flat, so only text-high objects set the scale.
  const float median = MedianHeight(rects, tall);
  if (median <= 0) {
    return rows;
  }
  const float min_gutter =
      std::max(kFormGutterAbsolute, kFormGutterHeightRatio * median);
  const float tolerance = median * 0.5f;

  std::sort(ink.begin(), ink.end(), [&rects](size_t a, size_t b) {
    return CenterY(rects[a]) > CenterY(rects[b]);
  });
  struct Band {
    std::vector<size_t> indexes;
    float center_y = 0;
  };
  std::vector<Band> bands;
  for (size_t index : ink) {
    const float y = CenterY(rects[index]);
    if (bands.empty() || std::fabs(y - bands.back().center_y) > tolerance) {
      bands.emplace_back();
    }
    Band& band = bands.back();
    band.indexes.push_back(index);
    float sum = 0;
    for (size_t member : band.indexes) {
      sum += CenterY(rects[member]);
    }
    band.center_y = sum / static_cast<float>(band.indexes.size());
  }

  struct RowGeometry {
    SideBySideRow row;
    float center_y = 0;
    float left_ink_right = 0;
    float right_ink_left = 0;
  };
  std::vector<RowGeometry> found;
  for (Band& band : bands) {
    if (band.indexes.size() < 2) {
      continue;
    }
    std::sort(band.indexes.begin(), band.indexes.end(),
              [&rects](size_t a, size_t b) {
                return rects[a].left < rects[b].left;
              });
    std::vector<std::vector<size_t>> clusters;
    std::vector<size_t> current;
    float max_right = rects[band.indexes.front()].right;
    for (size_t index : band.indexes) {
      if (!current.empty() && rects[index].left - max_right >= min_gutter) {
        clusters.push_back(std::move(current));
        current.clear();
        max_right = rects[index].right;
      }
      current.push_back(index);
      max_right = std::max(max_right, rects[index].right);
    }
    clusters.push_back(std::move(current));
    if (clusters.size() != 2) {
      continue;
    }
    // Each cell needs a label of its own: a lone dot leader is the tail of the
    // label it follows, not a second cell. A cell has one label, or two when a
    // title and its caption share the cell; more is the header of a table
    // whose columns merely differ in width, which the stream path reads whole.
    bool cells_ok = true;
    for (const std::vector<size_t>& cluster : clusters) {
      size_t labels = 0;
      for (size_t index : cluster) {
        if (IsFormLabel(texts[index], rects[index])) {
          ++labels;
        }
      }
      cells_ok = cells_ok && labels >= 1 && labels <= kFormCellMaxLabels;
    }
    if (!cells_ok) {
      continue;
    }
    RowGeometry geometry;
    geometry.center_y = band.center_y;
    for (size_t index : clusters[0]) {
      geometry.left_ink_right =
          std::max(geometry.left_ink_right, rects[index].right);
      geometry.row.left.push_back(index);
    }
    geometry.right_ink_left = rects[clusters[1].front()].left;
    for (size_t index : clusters[1]) {
      geometry.right_ink_left =
          std::min(geometry.right_ink_left, rects[index].left);
      geometry.row.right.push_back(index);
    }
    found.push_back(std::move(geometry));
  }
  // A row is moved as a unit, so no other ink may share its baseline range:
  // the lines of a wrapped, multi-line cell (a header whose second line sits a
  // few points lower) would be glued to the row's cells and interleaved.
  std::vector<bool> in_row(rects.size(), false);
  for (const RowGeometry& geometry : found) {
    for (size_t index : geometry.row.right) {
      in_row[index] = true;
    }
    for (size_t index : geometry.row.left) {
      in_row[index] = true;
    }
  }
  const float max_shared = 0.25f * median;
  found.erase(
      std::remove_if(
          found.begin(), found.end(),
          [&](const RowGeometry& geometry) {
            float bottom = std::numeric_limits<float>::max();
            float top = std::numeric_limits<float>::lowest();
            for (const std::vector<size_t>* cell :
                 {&geometry.row.left, &geometry.row.right}) {
              for (size_t index : *cell) {
                bottom = std::min(bottom, rects[index].bottom);
                top = std::max(top, rects[index].top);
              }
            }
            for (size_t index : ink) {
              if (in_row[index]) {
                continue;
              }
              const float shared = std::min(top, rects[index].top) -
                                   std::max(bottom, rects[index].bottom);
              if (shared > max_shared) {
                return true;
              }
            }
            return false;
          }),
      found.end());
  if (found.empty()) {
    return rows;
  }

  // White space follows the nearest row. Inside the gutter it ends the right
  // cell, so the left cell never starts with a space.
  for (size_t index : blank) {
    RowGeometry* nearest = nullptr;
    float best = 0.75f * median;
    for (RowGeometry& geometry : found) {
      const float distance = std::fabs(CenterY(rects[index]) - geometry.center_y);
      if (distance <= best) {
        best = distance;
        nearest = &geometry;
      }
    }
    if (!nearest) {
      continue;
    }
    const float x = CenterX(rects[index]);
    (x < nearest->left_ink_right ? nearest->row.left : nearest->row.right)
        .push_back(index);
  }
  for (RowGeometry& geometry : found) {
    std::sort(geometry.row.left.begin(), geometry.row.left.end());
    std::sort(geometry.row.right.begin(), geometry.row.right.end());
    rows.push_back(std::move(geometry.row));
  }
  return rows;
}

namespace {

constexpr float kRuledCellCoverTol = 1.5f;
constexpr float kRuledCellEdgeTol = 2.0f;

size_t CountDistinctRuleLevels(const std::vector<CFX_FloatRect>& rules,
                               bool horizontal) {
  std::vector<float> coords;
  coords.reserve(rules.size());
  for (const CFX_FloatRect& rule : rules) {
    const CFX_FloatRect r = Normalized(rule);
    coords.push_back(horizontal ? (r.bottom + r.top) * 0.5f
                                : (r.left + r.right) * 0.5f);
  }
  std::sort(coords.begin(), coords.end());
  size_t distinct = 0;
  float last = 0.0f;
  for (float v : coords) {
    if (distinct == 0 || v - last > kRuledCellEdgeTol) {
      ++distinct;
      last = v;
    }
  }
  return distinct;
}

}  // namespace

std::vector<PlannedItem> OrderRuledFrameCells(
    const std::vector<CFX_FloatRect>& rects,
    const std::vector<size_t>& indices,
    const CFX_FloatRect& frame_bounds,
    const std::vector<CFX_FloatRect>& horizontal_rules,
    const std::vector<CFX_FloatRect>& vertical_rules,
    bool rtl,
    const std::vector<std::wstring>& item_texts) {
  if (indices.size() < 2 || horizontal_rules.size() < 3 ||
      vertical_rules.size() < 3) {
    return {};
  }
  if (CountDistinctRuleLevels(horizontal_rules, /*horizontal=*/true) < 3 ||
      CountDistinctRuleLevels(vertical_rules, /*horizontal=*/false) < 3) {
    return {};
  }

  const CFX_FloatRect bounds = Normalized(frame_bounds);
  std::vector<CFX_FloatRect> h_rules;
  h_rules.reserve(horizontal_rules.size());
  for (const CFX_FloatRect& h : horizontal_rules) {
    h_rules.push_back(Normalized(h));
  }
  std::vector<CFX_FloatRect> v_rules;
  v_rules.reserve(vertical_rules.size());
  for (const CFX_FloatRect& v : vertical_rules) {
    v_rules.push_back(Normalized(v));
  }

  struct RuledCell {
    float top = 0.0f;
    float bottom = 0.0f;
    float left = 0.0f;
    float right = 0.0f;
    size_t row_rank = 0;
    bool has_ink = false;
    std::vector<size_t> items;
  };
  std::vector<RuledCell> cells;

  for (size_t idx : indices) {
    if (idx >= rects.size()) {
      continue;
    }
    const CFX_FloatRect r = Normalized(rects[idx]);
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.bottom + r.top) * 0.5f;
    // A top-aligned wrap can sit a few points above the row rule while its
    // baseline is still in the row. Anchor near the bottom of the box so that
    // line stays with the vertically centered code cell (CAND-025).
    const float box_height = std::max(1.0f, r.top - r.bottom);
    const float row_anchor =
        r.bottom + std::min(2.0f, box_height * 0.25f);

    // The row is the band between horizontal rules that contains that anchor,
    // not the top of the ink. Rules that do not span this column still bound
    // the row.
    std::vector<float> row_edges;
    row_edges.reserve(h_rules.size() + 2);
    row_edges.push_back(bounds.top);
    row_edges.push_back(bounds.bottom);
    for (const CFX_FloatRect& h : h_rules) {
      const float hy = (h.bottom + h.top) * 0.5f;
      if (hy <= bounds.top + kRuledCellEdgeTol &&
          hy >= bounds.bottom - kRuledCellEdgeTol) {
        row_edges.push_back(hy);
      }
    }
    std::sort(row_edges.begin(), row_edges.end(), std::greater<float>());
    std::vector<float> band_edges;
    for (float y : row_edges) {
      if (band_edges.empty() || band_edges.back() - y > kRuledCellEdgeTol) {
        band_edges.push_back(y);
      }
    }
    float cell_top = bounds.top;
    float cell_bottom = bounds.bottom;
    bool found_band = false;
    for (size_t i = 0; i + 1 < band_edges.size(); ++i) {
      const float hi = band_edges[i];
      const float lo = band_edges[i + 1];
      const bool last = i + 2 == band_edges.size();
      if (row_anchor <= hi && (row_anchor > lo || (last && row_anchor >= lo))) {
        cell_top = hi;
        cell_bottom = lo;
        found_band = true;
        break;
      }
    }
    if (!found_band) {
      float best_overlap = -1.f;
      for (size_t i = 0; i + 1 < band_edges.size(); ++i) {
        const float hi = band_edges[i];
        const float lo = band_edges[i + 1];
        const float overlap = std::min(r.top, hi) - std::max(r.bottom, lo);
        if (overlap > best_overlap) {
          best_overlap = overlap;
          cell_top = hi;
          cell_bottom = lo;
        }
      }
    }

    float cell_left = bounds.left;
    float cell_right = bounds.right;
    for (const CFX_FloatRect& v : v_rules) {
      if (cy < v.bottom - kRuledCellCoverTol ||
          cy > v.top + kRuledCellCoverTol) {
        continue;
      }
      const float vx = (v.left + v.right) * 0.5f;
      if (vx <= cx && vx > cell_left) {
        cell_left = vx;
      }
      if (vx >= cx && vx < cell_right) {
        cell_right = vx;
      }
    }

    const bool item_has_ink =
        item_texts.empty() ||
        (idx < item_texts.size() && !TrimSpaceLike(item_texts[idx]).empty());

    RuledCell* target = nullptr;
    for (RuledCell& cell : cells) {
      if (std::fabs(cell.top - cell_top) <= kRuledCellEdgeTol &&
          std::fabs(cell.bottom - cell_bottom) <= kRuledCellEdgeTol &&
          std::fabs(cell.left - cell_left) <= kRuledCellEdgeTol &&
          std::fabs(cell.right - cell_right) <= kRuledCellEdgeTol) {
        target = &cell;
        break;
      }
    }
    if (!target) {
      cells.push_back(RuledCell{cell_top, cell_bottom, cell_left, cell_right, 0,
                                item_has_ink, {idx}});
    } else {
      target->has_ink = target->has_ink || item_has_ink;
      target->items.push_back(idx);
    }
  }

  size_t ink_cells = 0;
  for (const RuledCell& cell : cells) {
    if (cell.has_ink) {
      ++ink_cells;
    }
  }
  if (ink_cells < 2) {
    return {};
  }

  // Assign transitive row ranks from top to bottom so cell sorting satisfies a
  // strict weak ordering despite sub-point rule coordinate jitter.
  std::vector<float> sorted_tops;
  sorted_tops.reserve(cells.size());
  for (const RuledCell& cell : cells) {
    sorted_tops.push_back(cell.top);
  }
  std::sort(sorted_tops.begin(), sorted_tops.end(), std::greater<float>());
  std::vector<float> row_levels;
  for (float top : sorted_tops) {
    if (row_levels.empty() || row_levels.back() - top > kRuledCellEdgeTol) {
      row_levels.push_back(top);
    }
  }
  for (RuledCell& cell : cells) {
    size_t best_rank = 0;
    float best_dist = std::numeric_limits<float>::max();
    for (size_t r = 0; r < row_levels.size(); ++r) {
      const float d = std::fabs(cell.top - row_levels[r]);
      if (d < best_dist) {
        best_dist = d;
        best_rank = r;
      }
    }
    cell.row_rank = best_rank;
  }

  std::stable_sort(cells.begin(), cells.end(),
                   [rtl](const RuledCell& a, const RuledCell& b) {
                     if (a.has_ink != b.has_ink) {
                       return a.has_ink && !b.has_ink;
                     }
                     if (a.row_rank != b.row_rank) {
                       return a.row_rank < b.row_rank;
                     }
                     if (rtl) {
                       if (a.right != b.right) {
                         return a.right > b.right;
                       }
                       return a.left > b.left;
                     }
                     if (a.left != b.left) {
                       return a.left < b.left;
                     }
                     return a.right < b.right;
                   });

  // Require at least one row band with two occupied ink cells so stacked
  // single-column boxed paragraphs are never treated as a multi-column grid.
  bool has_multi_col_row = false;
  for (size_t i = 1; i < cells.size(); ++i) {
    if (cells[i].has_ink && cells[i - 1].has_ink &&
        cells[i].row_rank == cells[i - 1].row_rank) {
      has_multi_col_row = true;
      break;
    }
  }
  if (!has_multi_col_row) {
    return {};
  }

  // Order each cell's objects into baseline bands top-to-bottom while keeping
  // stream order within a single baseline band (preserving LEG-007 stream-space
  // pairs and LEG-030 omitted-glyph merging).
  std::vector<PlannedItem> result;
  result.reserve(indices.size());
  bool emitted_ink_cell = false;
  for (RuledCell& cell : cells) {
    if (cell.items.size() > 1) {
      std::vector<float> heights;
      heights.reserve(cell.items.size());
      for (size_t idx : cell.items) {
        heights.push_back(std::max(1.0f, Normalized(rects[idx]).Height()));
      }
      std::nth_element(heights.begin(), heights.begin() + heights.size() / 2,
                       heights.end());
      const float band_tol =
          std::max(kRowClusterYTolerance, 0.5f * heights[heights.size() / 2]);

      std::vector<size_t> by_y = cell.items;
      std::stable_sort(by_y.begin(), by_y.end(), [&](size_t a, size_t b) {
        return CenterY(Normalized(rects[a])) > CenterY(Normalized(rects[b]));
      });
      std::vector<size_t> ordered;
      ordered.reserve(cell.items.size());
      size_t band_start = 0;
      while (band_start < by_y.size()) {
        const float ref_y = CenterY(Normalized(rects[by_y[band_start]]));
        size_t band_end = band_start + 1;
        while (band_end < by_y.size() &&
               ref_y - CenterY(Normalized(rects[by_y[band_end]])) <= band_tol) {
          ++band_end;
        }
        std::vector<size_t> band(by_y.begin() + band_start,
                                 by_y.begin() + band_end);
        std::sort(band.begin(), band.end());
        ordered.insert(ordered.end(), band.begin(), band.end());
        band_start = band_end;
      }
      cell.items = std::move(ordered);
    }

    const bool starts_new_cell = cell.has_ink && emitted_ink_cell;
    for (size_t i = 0; i < cell.items.size(); ++i) {
      result.push_back({cell.items[i], i == 0 && starts_new_cell});
    }
    if (cell.has_ink) {
      emitted_ink_cell = true;
    }
  }
  return result;
}
}  // namespace cpdf_textpage_columns
