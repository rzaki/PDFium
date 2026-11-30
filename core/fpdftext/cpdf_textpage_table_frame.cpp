#include "core/fpdftext/cpdf_textpage_table_frame.h"

#include <algorithm>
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

std::vector<CFX_FloatRect> BuildTableFrames(
    const std::vector<CFX_FloatRect>& rects,
    std::vector<size_t>* horizontal_rule_counts) {
  if (horizontal_rule_counts) {
    horizontal_rule_counts->clear();
  }
  std::vector<CFX_FloatRect> rules;
  for (const CFX_FloatRect& rect : rects) {
    if (ClassifyRule(rect) != RuleOrientation::kNone) {
      rules.push_back(Normalized(rect));
    }
    if (rules.size() >= kMaxRuleCandidates) {
      break;
    }
  }
  std::vector<CFX_FloatRect> frames;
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
    const size_t horizontal =
        MergeCollinearRules(members, RuleOrientation::kHorizontal).size();
    const size_t vertical =
        MergeCollinearRules(members, RuleOrientation::kVertical).size();
    if (horizontal >= 2 && vertical >= 2) {
      frames.push_back(bounds);
      if (horizontal_rule_counts) {
        horizontal_rule_counts->push_back(horizontal);
      }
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

}  // namespace cpdf_textpage_table_frame
