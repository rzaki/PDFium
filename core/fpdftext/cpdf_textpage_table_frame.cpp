#include "core/fpdftext/cpdf_textpage_table_frame.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace cpdf_textpage_table_frame {

namespace {

constexpr float kBandTolerance = 0.5f;

CFX_FloatRect Normalized(const CFX_FloatRect& rect) {
  CFX_FloatRect result = rect;
  result.Normalize();
  return result;
}

bool Intersects(const CFX_FloatRect& a, const CFX_FloatRect& b, float tol) {
  return a.left - tol <= b.right && b.left - tol <= a.right &&
         a.bottom - tol <= b.top && b.bottom - tol <= a.top;
}

class DisjointSets {
 public:
  explicit DisjointSets(size_t count) : parent_(count) {
    std::iota(parent_.begin(), parent_.end(), size_t{0});
  }

  size_t Find(size_t index) {
    while (parent_[index] != index) {
      parent_[index] = parent_[parent_[index]];
      index = parent_[index];
    }
    return index;
  }

  void Union(size_t a, size_t b) {
    const size_t root_a = Find(a);
    const size_t root_b = Find(b);
    if (root_a != root_b) {
      parent_[root_b] = root_a;
    }
  }

 private:
  std::vector<size_t> parent_;
};

float AlongStart(const CFX_FloatRect& rect, RuleOrientation orientation) {
  return orientation == RuleOrientation::kHorizontal ? rect.left : rect.bottom;
}

float AlongEnd(const CFX_FloatRect& rect, RuleOrientation orientation) {
  return orientation == RuleOrientation::kHorizontal ? rect.right : rect.top;
}

float BandStart(const CFX_FloatRect& rect, RuleOrientation orientation) {
  return orientation == RuleOrientation::kHorizontal ? rect.bottom : rect.left;
}

float BandEnd(const CFX_FloatRect& rect, RuleOrientation orientation) {
  return orientation == RuleOrientation::kHorizontal ? rect.top : rect.right;
}

void ExtendRect(CFX_FloatRect* rect, const CFX_FloatRect& other) {
  rect->left = std::min(rect->left, other.left);
  rect->right = std::max(rect->right, other.right);
  rect->bottom = std::min(rect->bottom, other.bottom);
  rect->top = std::max(rect->top, other.top);
}

}  // namespace

RuleOrientation ClassifyRule(const CFX_FloatRect& rect) {
  const CFX_FloatRect r = Normalized(rect);
  const float width = r.right - r.left;
  const float height = r.top - r.bottom;
  const float thin = std::min(width, height);
  const float longer = std::max(width, height);
  if (thin > kMaxRuleThickness || longer < kMinRuleLength) {
    return RuleOrientation::kNone;
  }
  return width >= height ? RuleOrientation::kHorizontal
                         : RuleOrientation::kVertical;
}

std::vector<CFX_FloatRect> MergeCollinearRules(
    const std::vector<CFX_FloatRect>& rects,
    RuleOrientation orientation) {
  std::vector<CFX_FloatRect> pieces;
  if (orientation == RuleOrientation::kNone) {
    return pieces;
  }
  for (const CFX_FloatRect& rect : rects) {
    if (ClassifyRule(rect) == orientation) {
      pieces.push_back(Normalized(rect));
    }
  }
  std::sort(pieces.begin(), pieces.end(),
            [orientation](const CFX_FloatRect& a, const CFX_FloatRect& b) {
              return AlongStart(a, orientation) < AlongStart(b, orientation);
            });

  std::vector<CFX_FloatRect> merged;
  for (const CFX_FloatRect& piece : pieces) {
    bool absorbed = false;
    for (CFX_FloatRect& target : merged) {
      const bool band_overlap =
          BandStart(piece, orientation) - kBandTolerance <=
              BandEnd(target, orientation) &&
          BandStart(target, orientation) - kBandTolerance <=
              BandEnd(piece, orientation);
      const bool along_close = AlongStart(piece, orientation) - kMergeGap <
                               AlongEnd(target, orientation);
      if (band_overlap && along_close) {
        ExtendRect(&target, piece);
        absorbed = true;
        break;
      }
    }
    if (!absorbed) {
      merged.push_back(piece);
    }
  }
  return merged;
}

std::vector<TableFrame> BuildTableFrameGrids(
    const std::vector<CFX_FloatRect>& rects) {
  std::vector<CFX_FloatRect> rules;
  for (const CFX_FloatRect& rect : rects) {
    if (ClassifyRule(rect) != RuleOrientation::kNone) {
      rules.push_back(Normalized(rect));
    }
    if (rules.size() >= kMaxRuleCandidates) {
      break;
    }
  }
  std::vector<TableFrame> frames;
  if (rules.size() < 4) {
    return frames;
  }

  std::sort(rules.begin(), rules.end(),
            [](const CFX_FloatRect& a, const CFX_FloatRect& b) {
              return a.left < b.left;
            });

  DisjointSets sets(rules.size());
  for (size_t i = 0; i < rules.size(); ++i) {
    for (size_t j = i + 1; j < rules.size(); ++j) {
      if (rules[j].left - kConnectTolerance > rules[i].right) {
        // Sorted by left: no later rule can reach rules[i].
        break;
      }
      if (Intersects(rules[i], rules[j], kConnectTolerance)) {
        sets.Union(i, j);
      }
    }
  }

  std::vector<std::vector<size_t>> components(rules.size());
  for (size_t i = 0; i < rules.size(); ++i) {
    components[sets.Find(i)].push_back(i);
  }

  for (const std::vector<size_t>& component : components) {
    if (component.size() < 4) {
      continue;
    }
    std::vector<CFX_FloatRect> members;
    members.reserve(component.size());
    CFX_FloatRect bounds = rules[component.front()];
    for (size_t index : component) {
      members.push_back(rules[index]);
      ExtendRect(&bounds, rules[index]);
    }
    std::vector<CFX_FloatRect> horizontal =
        MergeCollinearRules(members, RuleOrientation::kHorizontal);
    std::vector<CFX_FloatRect> vertical =
        MergeCollinearRules(members, RuleOrientation::kVertical);
    if (horizontal.size() >= 2 && vertical.size() >= 2) {
      TableFrame frame;
      frame.bounds = bounds;
      frame.horizontal_rules = std::move(horizontal);
      frame.vertical_rules = std::move(vertical);
      frames.push_back(std::move(frame));
    }
  }
  return frames;
}

std::vector<CFX_FloatRect> BuildTableFrames(
    const std::vector<CFX_FloatRect>& rects,
    std::vector<size_t>* horizontal_rule_counts) {
  if (horizontal_rule_counts) {
    horizontal_rule_counts->clear();
  }
  const std::vector<TableFrame> grids = BuildTableFrameGrids(rects);
  std::vector<CFX_FloatRect> frames;
  frames.reserve(grids.size());
  if (horizontal_rule_counts) {
    horizontal_rule_counts->reserve(grids.size());
  }
  for (const TableFrame& grid : grids) {
    frames.push_back(grid.bounds);
    if (horizontal_rule_counts) {
      horizontal_rule_counts->push_back(grid.horizontal_rules.size());
    }
  }
  return frames;
}

int FindFrameAtCenter(const std::vector<CFX_FloatRect>& frames,
                      const CFX_FloatRect& rect) {
  const CFX_FloatRect r = Normalized(rect);
  const float cx = (r.left + r.right) * 0.5f;
  const float cy = (r.bottom + r.top) * 0.5f;
  for (size_t i = 0; i < frames.size(); ++i) {
    const CFX_FloatRect& frame = frames[i];
    if (cx >= frame.left && cx <= frame.right && cy >= frame.bottom &&
        cy <= frame.top) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool TableBoundaryBetween(const std::vector<CFX_FloatRect>& frames,
                          const CFX_FloatRect& prev,
                          const CFX_FloatRect& incoming) {
  if (frames.empty()) {
    return false;
  }
  return FindFrameAtCenter(frames, prev) !=
         FindFrameAtCenter(frames, incoming);
}

namespace {

constexpr float kRuleLevelTol = 2.0f;
// A stroke cap can extend about a point past the divider the rule stops on.
// Page 28's short row rules enter the label column by 1.04 pt, and the label
// divider's cap enters the open row by 1.20 pt. Page 57's cash-row rule
// covers its band by a little more than 1.3 pt, so the tolerance stays
// between those two measurements.
constexpr float kWallCoverTol = 1.3f;

std::vector<float> DistinctRuleLevels(const std::vector<CFX_FloatRect>& rules,
                                      bool horizontal) {
  std::vector<float> coords;
  coords.reserve(rules.size());
  for (const CFX_FloatRect& rule : rules) {
    const CFX_FloatRect r = Normalized(rule);
    coords.push_back(horizontal ? (r.bottom + r.top) * 0.5f
                                : (r.left + r.right) * 0.5f);
  }
  std::sort(coords.begin(), coords.end());
  std::vector<float> distinct;
  for (float v : coords) {
    if (distinct.empty() || v - distinct.back() > kRuleLevelTol) {
      distinct.push_back(v);
    } else {
      distinct.back() = (distinct.back() + v) * 0.5f;
    }
  }
  return distinct;
}

// |min_overlap| is how far a stroke must enter the band before it is a wall.
// Touching the shared edge, or stopping within a stroke cap of it, is the
// junction where a rule ends on the divider. Counting that as cover closes
// bands that are actually open, so rowspan and colspan are missed.
bool RangesOverlap(float a0, float a1, float b0, float b1, float min_overlap) {
  const float lo_a = std::min(a0, a1);
  const float hi_a = std::max(a0, a1);
  const float lo_b = std::min(b0, b1);
  const float hi_b = std::max(b0, b1);
  return std::min(hi_a, hi_b) - std::max(lo_a, lo_b) > min_overlap;
}

bool HasVerticalWall(const TableFrame& frame,
                     const std::vector<float>& h_levels,
                     const std::vector<float>& v_levels,
                     size_t row,
                     size_t col_after) {
  if (col_after == 0 || col_after + 1 > v_levels.size() ||
      row + 1 >= h_levels.size()) {
    return false;
  }
  const float x = v_levels[col_after];
  const float band_top = h_levels[row];
  const float band_bottom = h_levels[row + 1];
  for (const CFX_FloatRect& raw : frame.vertical_rules) {
    const CFX_FloatRect r = Normalized(raw);
    const float vx = (r.left + r.right) * 0.5f;
    if (std::fabs(vx - x) > kRuleLevelTol) {
      continue;
    }
    if (RangesOverlap(r.bottom, r.top, band_bottom, band_top, kWallCoverTol)) {
      return true;
    }
  }
  return false;
}

bool HasHorizontalWall(const TableFrame& frame,
                       const std::vector<float>& h_levels,
                       const std::vector<float>& v_levels,
                       size_t row_after,
                       size_t col) {
  if (row_after == 0 || row_after + 1 > h_levels.size() ||
      col + 1 >= v_levels.size()) {
    return false;
  }
  const float y = h_levels[row_after];
  const float band_left = v_levels[col];
  const float band_right = v_levels[col + 1];
  for (const CFX_FloatRect& raw : frame.horizontal_rules) {
    const CFX_FloatRect r = Normalized(raw);
    const float hy = (r.bottom + r.top) * 0.5f;
    if (std::fabs(hy - y) > kRuleLevelTol) {
      continue;
    }
    if (RangesOverlap(r.left, r.right, band_left, band_right, kWallCoverTol)) {
      return true;
    }
  }
  return false;
}

}  // namespace

RuledCellGrid BuildRuledCellGrid(const TableFrame& frame) {
  RuledCellGrid grid;
  grid.h_levels = DistinctRuleLevels(frame.horizontal_rules, /*horizontal=*/true);
  grid.v_levels = DistinctRuleLevels(frame.vertical_rules, /*horizontal=*/false);
  std::sort(grid.h_levels.begin(), grid.h_levels.end(),
            [](float a, float b) { return a > b; });
  std::sort(grid.v_levels.begin(), grid.v_levels.end());
  if (grid.h_levels.size() < 2 || grid.v_levels.size() < 2) {
    return grid;
  }

  const size_t rows = grid.h_levels.size() - 1;
  const size_t cols = grid.v_levels.size() - 1;
  DisjointSets sets(rows * cols);
  auto slot = [cols](size_t r, size_t c) { return r * cols + c; };

  for (size_t r = 0; r < rows; ++r) {
    for (size_t c = 0; c + 1 < cols; ++c) {
      if (!HasVerticalWall(frame, grid.h_levels, grid.v_levels, r, c + 1)) {
        sets.Union(slot(r, c), slot(r, c + 1));
      }
    }
  }
  for (size_t r = 0; r + 1 < rows; ++r) {
    for (size_t c = 0; c < cols; ++c) {
      if (!HasHorizontalWall(frame, grid.h_levels, grid.v_levels, r + 1, c)) {
        sets.Union(slot(r, c), slot(r + 1, c));
      }
    }
  }

  struct Bounds {
    size_t r0 = 0;
    size_t r1 = 0;
    size_t c0 = 0;
    size_t c1 = 0;
    size_t count = 0;
    bool init = false;
  };
  std::vector<Bounds> groups(rows * cols);
  for (size_t r = 0; r < rows; ++r) {
    for (size_t c = 0; c < cols; ++c) {
      Bounds& b = groups[sets.Find(slot(r, c))];
      if (!b.init) {
        b.r0 = b.r1 = r;
        b.c0 = b.c1 = c;
        b.count = 1;
        b.init = true;
      } else {
        b.r0 = std::min(b.r0, r);
        b.r1 = std::max(b.r1, r);
        b.c0 = std::min(b.c0, c);
        b.c1 = std::max(b.c1, c);
        ++b.count;
      }
    }
  }

  std::vector<char> atomic(rows * cols, 0);
  for (size_t i = 0; i < groups.size(); ++i) {
    const Bounds& b = groups[i];
    if (!b.init) {
      continue;
    }
    const size_t area = (b.r1 - b.r0 + 1) * (b.c1 - b.c0 + 1);
    if (b.count != area) {
      for (size_t r = b.r0; r <= b.r1; ++r) {
        for (size_t c = b.c0; c <= b.c1; ++c) {
          if (sets.Find(slot(r, c)) == i) {
            atomic[slot(r, c)] = 1;
          }
        }
      }
    }
  }

  std::vector<char> emitted_root(rows * cols, 0);
  for (size_t r = 0; r < rows; ++r) {
    for (size_t c = 0; c < cols; ++c) {
      if (atomic[slot(r, c)]) {
        grid.cells.push_back(RuledCell{r, c, 1, 1});
        continue;
      }
      const size_t root = sets.Find(slot(r, c));
      if (emitted_root[root]) {
        continue;
      }
      emitted_root[root] = 1;
      const Bounds& b = groups[root];
      grid.cells.push_back(
          RuledCell{b.r0, b.c0, b.r1 - b.r0 + 1, b.c1 - b.c0 + 1});
    }
  }
  return grid;
}

}  // namespace cpdf_textpage_table_frame
