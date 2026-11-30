// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_columns.h"

#include <algorithm>
#include <utility>

namespace cpdf_textpage_columns {

namespace {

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

}  // namespace

std::vector<PlannedItem> PlanReadingOrder(const Rects& raw_rects,
                                          bool rtl_page) {
  std::vector<PlannedItem> plan;
  const size_t count = raw_rects.size();
  if (!rtl_page || count < 2 * kMinColumnBaselines || count > kMaxItems) {
    return plan;
  }

  Rects rects;
  rects.reserve(count);
  for (const CFX_FloatRect& rect : raw_rects) {
    rects.push_back(Normalized(rect));
  }

  // Blocks of column groups, each ordered left to right.
  std::vector<std::vector<Region>> blocks;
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
    return plan;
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

  plan.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    const size_t b = block_of[i];
    if (b == kNoBlock) {
      plan.push_back({i, false});
      continue;
    }
    if (block_first[b] != i) {
      continue;
    }
    // RTL page: rightmost column first.
    for (size_t c = blocks[b].size(); c > 0; --c) {
      const Region& column = blocks[b][c - 1];
      for (size_t k = 0; k < column.size(); ++k) {
        plan.push_back({column[k], k == 0});
      }
    }
  }
  return plan;
}

}  // namespace cpdf_textpage_columns
