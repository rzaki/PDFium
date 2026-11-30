// Table-frame detection for the Arabic text extraction pipeline (LEG-004).
//
// Thin vector rules (table borders) are grouped into connected sets; a set with
// at least two horizontal and two vertical rules is a "table frame". Text lines
// on opposite sides of a frame boundary must never be merged by the Arabic
// wrap heuristics.

#ifndef CORE_FPDFTEXT_CPDF_TEXTPAGE_TABLE_FRAME_H_
#define CORE_FPDFTEXT_CPDF_TEXTPAGE_TABLE_FRAME_H_

#include <stddef.h>

#include <vector>

#include "core/fxcrt/fx_coordinates.h"

namespace cpdf_textpage_table_frame {

// A rule is a rect whose thinner side is at most kMaxRuleThickness and whose
// longer side is at least kMinRuleLength.
inline constexpr float kMaxRuleThickness = 1.5f;
inline constexpr float kMinRuleLength = 10.0f;
// Collinear rule pieces closer than this along their axis are one rule.
inline constexpr float kMergeGap = 1.0f;
// Rules whose rects (each inflated by this) intersect belong to one frame.
inline constexpr float kConnectTolerance = 1.0f;
// Rule candidates beyond this count on one page are ignored (cost bound).
inline constexpr size_t kMaxRuleCandidates = 20000;

enum class RuleOrientation { kNone, kHorizontal, kVertical };

// |rect| need not be normalized.
RuleOrientation ClassifyRule(const CFX_FloatRect& rect);

// Merges collinear pieces of |orientation| (pieces overlapping in their
// perpendicular band, with an along-axis gap below kMergeGap) into single
// rules. Rects of another orientation are dropped.
std::vector<CFX_FloatRect> MergeCollinearRules(
    const std::vector<CFX_FloatRect>& rects,
    RuleOrientation orientation);

// Returns the bounding boxes of connected rule sets that contain at least two
// merged horizontal and two merged vertical rules. Non-rule rects in |rects|
// are ignored. When |horizontal_rule_counts| is given it receives, per frame,
// the number of merged horizontal rules (a one-row table has two).
std::vector<CFX_FloatRect> BuildTableFrames(
    const std::vector<CFX_FloatRect>& rects,
    std::vector<size_t>* horizontal_rule_counts = nullptr);

// Index of the frame containing the center of |rect|, or -1.
int FindFrameAtCenter(const std::vector<CFX_FloatRect>& frames,
                      const CFX_FloatRect& rect);

// True when the centers of |prev| and |incoming| are in different frames, or
// exactly one of them is inside a frame.
bool TableBoundaryBetween(const std::vector<CFX_FloatRect>& frames,
                          const CFX_FloatRect& prev,
                          const CFX_FloatRect& incoming);

}  // namespace cpdf_textpage_table_frame

#endif  // CORE_FPDFTEXT_CPDF_TEXTPAGE_TABLE_FRAME_H_
