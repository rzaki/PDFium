// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_diacritic_anchor.h"

#include "core/fpdftext/cpdf_textpage_diacritic_trace.h"

#include <math.h>

#include <cstdarg>
#include <cstdio>
#include <string>

#include <algorithm>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "core/fpdfapi/font/cpdf_font.h"
#include "core/fpdfapi/page/cpdf_textobject.h"
#include "core/fpdftext/cpdf_textpage_bidi_order.h"
#include "core/fxcrt/fx_bidi.h"
#include "core/fxcrt/fx_memory_wrappers.h"
#include "core/fxcrt/fx_unicode.h"
#include "core/fxcrt/span.h"
#include "core/fxcrt/widestring.h"

namespace cpdf_textpage_diacritic_anchor {

using cpdf_textpage_arabic_char::ArabicChar;
using cpdf_textpage_arabic_char::At;

bool IsCombiningDiacriticChar(wchar_t cp) {
  return ArabicChar(cp).IsCombiningDiacriticChar();
}

float GetCharCenterX(const CPDF_TextPage::CharInfo& char_info) {
  const CFX_FloatRect& box = char_info.char_box();
  if (!box.IsEmpty()) {
    return (box.left + box.right) * 0.5f;
  }
  return char_info.origin().x;
}

size_t EndAfterTrailingDiacriticsAndSpaces(pdfium::span<const wchar_t> text) {
  size_t end = text.size();
  while (end > 0 && At(text, end - 1).IsCombiningDiacriticChar()) {
    --end;
  }
  while (end > 0 && text[end - 1] == L' ') {
    --end;
  }
  return end;
}

size_t CountTrailingArabicLetters(pdfium::span<const wchar_t> text) {
  const size_t end = EndAfterTrailingDiacriticsAndSpaces(text);
  size_t count = 0;
  while (count < end && At(text, end - 1 - count).IsArabicWordLetter()) {
    ++count;
  }
  return count;
}

namespace {


#if PDFIUM_ARABIC_DIACRITIC_TRACE
std::string FormatCodepoint(wchar_t ch) {
  char buf[16];
  snprintf(buf, sizeof(buf), "U+%04X", static_cast<unsigned>(ch & 0xFFFF));
  return buf;
}

std::string BuildStreamString(pdfium::span<const wchar_t> text) {
  std::string stream;
  for (wchar_t ch : text) {
    if (!stream.empty()) {
      stream.push_back(' ');
    }
    stream += FormatCodepoint(ch);
  }
  return stream;
}

void LogTraceLine(const char* label, const std::string& value) {
  fprintf(stdout, "[DIACRITIC_ANCHOR] %s: %s\n", label, value.c_str());
  fflush(stdout);
}

void LogTracef(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  fprintf(stdout, "[DIACRITIC_ANCHOR] ");
  vfprintf(stdout, fmt, args);
  fprintf(stdout, "\n");
  va_end(args);
  fflush(stdout);
}
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE


CFX_FloatRect TransformCharBox(const CPDF_TextPage::CharInfo& char_info,
                               const CFX_Matrix& display_matrix) {
  return display_matrix.TransformRect(char_info.char_box());
}

CFX_PointF TransformOrigin(const CPDF_TextPage::CharInfo& char_info,
                           const CFX_Matrix& display_matrix) {
  return display_matrix.Transform(char_info.origin());
}

float DisplayCenterX(const CPDF_TextPage::CharInfo& char_info,
                     const CFX_Matrix& display_matrix) {
  const CFX_FloatRect box = TransformCharBox(char_info, display_matrix);
  if (!box.IsEmpty()) {
    return (box.left + box.right) * 0.5f;
  }
  return TransformOrigin(char_info, display_matrix).x;
}

// Two glyphs painted over the same display X extent are one ligature glyph
// (e.g. Lam-Alef). Their stream order is logical, not visual, so the caller
// must reorder them. Empty boxes (spaces) never count as tied.
bool HasTiedDisplayBox(const CPDF_TextPage::CharInfo& a,
                       const CPDF_TextPage::CharInfo& b,
                       const CFX_Matrix& display_matrix) {
  const CFX_FloatRect box_a = TransformCharBox(a, display_matrix);
  const CFX_FloatRect box_b = TransformCharBox(b, display_matrix);
  if (box_a.IsEmpty() || box_b.IsEmpty()) {
    return false;
  }
  return fabsf(box_a.left - box_b.left) <= kXEpsilon &&
         fabsf(box_a.right - box_b.right) <= kXEpsilon;
}

float DisplayHorizontalScale(const CFX_Matrix& display_matrix) {
  const CFX_PointF origin = display_matrix.Transform(CFX_PointF(0, 0));
  const CFX_PointF unit_x = display_matrix.Transform(CFX_PointF(1, 0));
  const float dx = unit_x.x - origin.x;
  const float dy = unit_x.y - origin.y;
  return sqrtf(dx * dx + dy * dy);
}

float ScaledMicroWindowEpsilon(const CFX_Matrix& display_matrix) {
  return kMicroWindowEpsilon * DisplayHorizontalScale(display_matrix);
}

bool IsSameBaseline(const CPDF_TextPage::CharInfo& mark,
                    const CPDF_TextPage::CharInfo& base,
                    const CFX_Matrix& display_matrix) {
  const CFX_FloatRect base_box = TransformCharBox(base, display_matrix);
  const float base_height =
      base_box.IsEmpty() ? kBaselineEpsilon : fabsf(base_box.Height());
  const float max_dy = std::max(kBaselineEpsilon, base_height * 2.0f);
  const float mark_y = TransformOrigin(mark, display_matrix).y;
  const float base_y = TransformOrigin(base, display_matrix).y;
  return fabsf(mark_y - base_y) <= max_dy;
}

float NormalizedLeft(const CFX_FloatRect& box) {
  return std::min(box.left, box.right);
}

float NormalizedRight(const CFX_FloatRect& box) {
  return std::max(box.left, box.right);
}

bool HorizontalSpanContains(float x, const CFX_FloatRect& box) {
  if (box.IsEmpty()) {
    return false;
  }
  return x >= NormalizedLeft(box) - kXEpsilon &&
         x <= NormalizedRight(box) + kXEpsilon;
}

bool HorizontalSpanContainsExpanded(float x,
                                    const CFX_FloatRect& box,
                                    float horizontal_slack) {
  if (box.IsEmpty()) {
    return false;
  }
  return x >= NormalizedLeft(box) - horizontal_slack - kXEpsilon &&
         x <= NormalizedRight(box) + horizontal_slack + kXEpsilon;
}

float MidpointDistance(float x, const CFX_FloatRect& box) {
  const float mid = (box.left + box.right) * 0.5f;
  return fabsf(x - mid);
}

size_t StreamIndexGap(size_t a, size_t b) {
  return a > b ? a - b : b - a;
}

bool HasNeutralOnlyStreamGap(pdfium::span<const wchar_t> text,
                             size_t base_idx,
                             size_t mark_idx) {
  if (base_idx == mark_idx) {
    return true;
  }
  const size_t lo = std::min(base_idx, mark_idx);
  const size_t hi = std::max(base_idx, mark_idx);
  for (size_t i = lo + 1; i < hi; ++i) {
    if (!At(text, i).IsNeutralStreamGapChar()) {
      return false;
    }
  }
  return true;
}

size_t FindPrecedingBaseConsonantIndex(pdfium::span<const wchar_t> text,
                                       size_t mark_idx) {
  for (size_t j = mark_idx; j > 0;) {
    --j;
    if (At(text, j).IsArabicBaseConsonant()) {
      return j;
    }
    if (!At(text, j).IsNeutralStreamGapChar()) {
      break;
    }
  }
  return mark_idx;
}

bool ShouldPreservePostDiacriticSpaceBeforeVowel(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t mark_idx) {
  if (mark_idx + 2 >= text.size() || text[mark_idx + 1] != L' ') {
    return false;
  }
  if (!At(text, mark_idx).IsShadda() ||
      !At(text, mark_idx + 2).IsArabicVowelLetter()) {
    return false;
  }
  const size_t base_idx = FindPrecedingBaseConsonantIndex(text, mark_idx);
  if (base_idx >= mark_idx) {
    return false;
  }
  const float base_left = NormalizedLeft(char_list[base_idx].char_box());
  const float vowel_left = NormalizedLeft(char_list[mark_idx + 2].char_box());
  // Word-initial alef in inn-style clusters sits left of the consonant; keep
  // the space when the vowel is not in that position.
  return vowel_left >= base_left - kXEpsilon;
}

void RemovePostDiacriticSpaces(std::deque<CPDF_TextPage::CharInfo>& char_list,
                               WideTextBuffer& text_buf) {
  pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  if (!ValidateSync(text, char_list)) {
    return;
  }
  for (size_t i = 0; i + 1 < text.size();) {
    if (At(text, i).IsArabicDiacritic()) {
#if PDFIUM_ARABIC_DIACRITIC_TRACE
      LogTracef("Found diacritic at idx %zu", i);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE

      if (text[i + 1] == L' ') {
        if (ShouldPreservePostDiacriticSpaceBeforeVowel(text, char_list, i)) {
          i += 2;
          continue;
        }
        char_list.erase(char_list.begin() + i + 1);
        text_buf.Delete(i + 1, 1);
        text = text_buf.GetWideSpan();
#if PDFIUM_ARABIC_DIACRITIC_TRACE
        LogTracef("Removed post-diacritic space at idx %zu", i + 1);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
        continue;
      }
    }
    ++i;
  }
}

bool IsBackwardStreamAdjacentBase(pdfium::span<const wchar_t> text,
                                  size_t base_idx,
                                  size_t mark_idx) {
  return base_idx < mark_idx &&
         HasNeutralOnlyStreamGap(text, base_idx, mark_idx);
}

bool IsForwardNeutralGapBase(pdfium::span<const wchar_t> text,
                             size_t base_idx,
                             size_t mark_idx) {
  return base_idx > mark_idx &&
         HasNeutralOnlyStreamGap(text, base_idx, mark_idx);
}

bool ShaddaMustNotBindToBase(pdfium::span<const wchar_t> text,
                             size_t mark_idx,
                             size_t base_idx) {
  if (mark_idx >= text.size() || !At(text, mark_idx).IsShadda()) {
    return false;
  }
  if (base_idx >= text.size()) {
    return true;
  }
  return At(text, base_idx).IsArabicVowelLetter();
}

// A shadda painted as its own glyph right over a waw belongs to the waw
// ("لأوّل"). Word-generated PDFs place it a little below the baseline, so
// the nearest base by distance can be the next letter. Only the waw is
// eligible and only when the shadda is tightly centred on its box; every other
// vowel letter keeps rejecting shadda (LEG-001 / LEG-003).
constexpr float kShaddaOnWawMaxCenterOffsetRatio = 0.3f;

bool IsShaddaTightlyCenteredOnWaw(pdfium::span<const wchar_t> text,
                                  size_t base_idx,
                                  float mark_center_x,
                                  const CFX_FloatRect& base_box) {
  if (base_idx >= text.size() || text[base_idx] != L'\u0648' ||
      base_box.Width() <= 0.0f) {
    return false;
  }
  return MidpointDistance(mark_center_x, base_box) <=
         base_box.Width() * kShaddaOnWawMaxCenterOffsetRatio;
}

bool ShaddaBindingBlocked(pdfium::span<const wchar_t> text,
                          size_t mark_idx,
                          size_t base_idx,
                          float mark_center_x,
                          const CFX_FloatRect& base_box) {
  return ShaddaMustNotBindToBase(text, mark_idx, base_idx) &&
         !IsShaddaTightlyCenteredOnWaw(text, base_idx, mark_center_x,
                                       base_box);
}

bool IsCarriedOrphanBaselineMatch(float orphan_display_y,
                                  const CPDF_TextPage::CharInfo& base,
                                  const CFX_Matrix& display_matrix) {
  const float base_y = TransformOrigin(base, display_matrix).y;
  return fabsf(base_y - orphan_display_y) <= kBaselineEpsilon;
}

struct Binding {
  size_t mark_index;
  size_t base_index;
  int anchor_level = 1;
};

enum class AnchorTier {
  kStrict,
  kMicroWindow,
  kMacroSpatial,
};

int AnchorTierLevel(AnchorTier tier) {
  switch (tier) {
    case AnchorTier::kStrict:
      return 1;
    case AnchorTier::kMicroWindow:
      return 2;
    case AnchorTier::kMacroSpatial:
      return 3;
  }
  return 3;
}

bool BaseInTierSpan(float mark_center_x,
                    const CFX_FloatRect& box,
                    AnchorTier tier,
                    float micro_window_epsilon) {
  return tier == AnchorTier::kStrict
             ? HorizontalSpanContains(mark_center_x, box)
             : HorizontalSpanContainsExpanded(mark_center_x, box,
                                              micro_window_epsilon);
}

bool HasForwardInSpanAtTier(
    float mark_center_x,
    size_t mark_idx,
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    pdfium::span<const size_t> base_indices,
    AnchorTier tier,
    const CFX_Matrix& display_matrix,
    float micro_window_epsilon) {
  for (size_t base_idx : base_indices) {
    if (!IsForwardNeutralGapBase(text, base_idx, mark_idx)) {
      continue;
    }
    const CFX_FloatRect box =
        TransformCharBox(char_list[base_idx], display_matrix);
    if (BaseInTierSpan(mark_center_x, box, tier, micro_window_epsilon)) {
      return true;
    }
  }
  return false;
}

bool HasBackwardInSpanAtTier(
    float mark_center_x,
    size_t mark_idx,
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    pdfium::span<const size_t> base_indices,
    AnchorTier tier,
    const CFX_Matrix& display_matrix,
    float micro_window_epsilon) {
  for (size_t base_idx : base_indices) {
    if (!IsBackwardStreamAdjacentBase(text, base_idx, mark_idx)) {
      continue;
    }
    const CFX_FloatRect box =
        TransformCharBox(char_list[base_idx], display_matrix);
    if (BaseInTierSpan(mark_center_x, box, tier, micro_window_epsilon)) {
      return true;
    }
  }
  return false;
}

struct TierCandidate {
  size_t base_index = 0;
  int anchor_level = 1;
  float distance = 0.f;
};

bool PreferTierCandidate(pdfium::span<const wchar_t> text,
                         size_t mark_idx,
                         const TierCandidate& candidate,
                         const TierCandidate& current_best) {
  if (candidate.distance < current_best.distance - kXEpsilon) {
    return true;
  }
  if (candidate.distance > current_best.distance + kXEpsilon) {
    return false;
  }
  if (candidate.anchor_level < current_best.anchor_level) {
    return true;
  }
  if (candidate.anchor_level > current_best.anchor_level) {
    return false;
  }
  const bool candidate_forward =
      IsForwardNeutralGapBase(text, candidate.base_index, mark_idx);
  const bool best_forward =
      IsForwardNeutralGapBase(text, current_best.base_index, mark_idx);
  const bool candidate_backward =
      IsBackwardStreamAdjacentBase(text, candidate.base_index, mark_idx);
  const bool best_backward =
      IsBackwardStreamAdjacentBase(text, current_best.base_index, mark_idx);
  if (candidate_backward && best_forward) {
    return true;
  }
  if (best_backward && candidate_forward) {
    return false;
  }
  const size_t candidate_gap =
      StreamIndexGap(candidate.base_index, mark_idx);
  const size_t best_gap = StreamIndexGap(current_best.base_index, mark_idx);
  return candidate_gap < best_gap;
}

std::optional<size_t> FindBestBaseIndex(
    float mark_center_x,
    size_t mark_idx,
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    pdfium::span<const size_t> base_indices,
    AnchorTier tier,
    const CPDF_TextPage::CharInfo* mark_info,
    const CFX_Matrix& display_matrix,
    float micro_window_epsilon) {
  std::optional<size_t> best_index;
  float best_distance = std::numeric_limits<float>::max();
  size_t best_index_gap = std::numeric_limits<size_t>::max();
  for (size_t base_idx : base_indices) {
    const size_t index_gap = StreamIndexGap(base_idx, mark_idx);
    const bool neutral_gap =
        HasNeutralOnlyStreamGap(text, base_idx, mark_idx);
    if (tier == AnchorTier::kMicroWindow) {
      if (index_gap > kMaxMicroIndexGap && !neutral_gap) {
        continue;
      }
    } else if (tier == AnchorTier::kMacroSpatial && !neutral_gap) {
      continue;
    }

    const CFX_FloatRect box =
        TransformCharBox(char_list[base_idx], display_matrix);
    if (tier == AnchorTier::kStrict &&
        IsForwardNeutralGapBase(text, base_idx, mark_idx) &&
        HasBackwardInSpanAtTier(mark_center_x, mark_idx, text, char_list,
                                base_indices, tier, display_matrix,
                                micro_window_epsilon)) {
      continue;
    }
    const bool in_span = BaseInTierSpan(mark_center_x, box, tier,
                                        micro_window_epsilon);
    if (!in_span) {
      continue;
    }
    if (tier != AnchorTier::kStrict) {
      if (!mark_info ||
          !IsSameBaseline(*mark_info, char_list[base_idx], display_matrix)) {
        continue;
      }
    }
    if (ShaddaBindingBlocked(text, mark_idx, base_idx, mark_center_x, box)) {
      continue;
    }
    const float distance = MidpointDistance(mark_center_x, box);
    if (distance < best_distance - kXEpsilon ||
        (fabsf(distance - best_distance) <= kXEpsilon &&
         (index_gap < best_index_gap ||
          (index_gap == best_index_gap &&
           (!best_index || base_idx < *best_index))))) {
      best_distance = distance;
      best_index_gap = index_gap;
      best_index = base_idx;
    }
  }
  return best_index;
}

std::optional<TierCandidate> FindBestTierCandidate(
    float mark_center_x,
    size_t mark_idx,
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    pdfium::span<const size_t> base_indices,
    AnchorTier tier,
    const CPDF_TextPage::CharInfo* mark_info,
    const CFX_Matrix& display_matrix,
    float micro_window_epsilon) {
  const std::optional<size_t> base_index = FindBestBaseIndex(
      mark_center_x, mark_idx, text, char_list, base_indices, tier, mark_info,
      display_matrix, micro_window_epsilon);
  if (!base_index) {
    return std::nullopt;
  }
  const CFX_FloatRect box =
      TransformCharBox(char_list[*base_index], display_matrix);
  return TierCandidate{*base_index, AnchorTierLevel(tier),
                       MidpointDistance(mark_center_x, box)};
}

std::optional<Binding> ResolveCarriedOrphanBinding(
    size_t mark_idx,
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    pdfium::span<const size_t> base_indices,
    const CFX_Matrix& display_matrix,
    float carried_orphan_display_y) {
  const float mark_center_x =
      DisplayCenterX(char_list[mark_idx], display_matrix);
  const CPDF_TextPage::CharInfo& mark_info = char_list[mark_idx];
  const float micro_window_epsilon = ScaledMicroWindowEpsilon(display_matrix);

  std::optional<TierCandidate> best;
  const AnchorTier tiers[] = {AnchorTier::kStrict, AnchorTier::kMicroWindow,
                              AnchorTier::kMacroSpatial};
  for (AnchorTier tier : tiers) {
    for (size_t base_idx : base_indices) {
      const size_t index_gap = StreamIndexGap(base_idx, mark_idx);
      const bool neutral_gap =
          HasNeutralOnlyStreamGap(text, base_idx, mark_idx);
      if (tier == AnchorTier::kMicroWindow) {
        if (index_gap > kMaxMicroIndexGap && !neutral_gap) {
          continue;
        }
      } else if (tier == AnchorTier::kMacroSpatial && !neutral_gap) {
        continue;
      }

      const CFX_FloatRect box =
          TransformCharBox(char_list[base_idx], display_matrix);
      if (!BaseInTierSpan(mark_center_x, box, tier, micro_window_epsilon)) {
        continue;
      }
      if (tier != AnchorTier::kStrict &&
          !IsSameBaseline(mark_info, char_list[base_idx], display_matrix)) {
        continue;
      }
      if (!IsCarriedOrphanBaselineMatch(carried_orphan_display_y,
                                        char_list[base_idx], display_matrix)) {
        continue;
      }
      if (ShaddaBindingBlocked(text, mark_idx, base_idx, mark_center_x, box)) {
        continue;
      }

      const TierCandidate candidate{base_idx, AnchorTierLevel(tier),
                                    MidpointDistance(mark_center_x, box)};
      if (!best || PreferTierCandidate(text, mark_idx, candidate, *best)) {
        best = candidate;
      }
    }
  }

  if (!best) {
    return std::nullopt;
  }
  return Binding{mark_idx, best->base_index, best->anchor_level};
}

std::optional<Binding> ResolveMarkBinding(
    size_t mark_idx,
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    pdfium::span<const size_t> base_indices,
    const CFX_Matrix& display_matrix,
    const DiacriticAnchorOptions& options) {
  if (options.carried_orphan_index == mark_idx) {
    return ResolveCarriedOrphanBinding(
        mark_idx, text, char_list, base_indices, display_matrix,
        options.carried_orphan_display_y);
  }

  const float mark_center_x =
      DisplayCenterX(char_list[mark_idx], display_matrix);
  const CPDF_TextPage::CharInfo& mark_info = char_list[mark_idx];
  const float micro_window_epsilon = ScaledMicroWindowEpsilon(display_matrix);

  std::optional<TierCandidate> best;
  const struct {
    AnchorTier tier;
  } tier_order[] = {{AnchorTier::kStrict},
                    {AnchorTier::kMicroWindow},
                    {AnchorTier::kMacroSpatial}};
  for (const auto& entry : tier_order) {
    const std::optional<TierCandidate> candidate = FindBestTierCandidate(
        mark_center_x, mark_idx, text, char_list, base_indices, entry.tier,
        entry.tier == AnchorTier::kStrict ? nullptr : &mark_info,
        display_matrix, micro_window_epsilon);
    if (!candidate) {
      continue;
    }
    if (!best || PreferTierCandidate(text, mark_idx, *candidate, *best)) {
      best = candidate;
    }
  }

  if (!best) {
    return std::nullopt;
  }
  return Binding{mark_idx, best->base_index, best->anchor_level};
}

std::vector<size_t> CollectIndices(
    pdfium::span<const wchar_t> text,
    bool (*predicate)(wchar_t)) {
  std::vector<size_t> indices;
  indices.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (predicate(text[i])) {
      indices.push_back(i);
    }
  }
  return indices;
}

struct RtlWrapTailAnchor {
  const CPDF_TextPage::CharInfo* char_info = nullptr;
  wchar_t letter = 0;
  size_t tail_len = 0;
  size_t tail_end = 0;
};

RtlWrapTailAnchor ResolveRtlWrapTailAnchor(const ArabicLayoutContext& context) {
  RtlWrapTailAnchor anchor;

  size_t tail_end = 0;
  size_t tail_len = 0;

  // 1. Leverage the context to safely validate and read tail dimensions
  if (!context.HasValidWrapTailLength(&tail_len, &tail_end)) {
    return anchor; // Returns default initialized empty anchor
  }

  anchor.tail_end = tail_end;
  anchor.tail_len = tail_len;

  // 2. Extract character values
  const size_t letter_index = anchor.tail_end - 1;
  anchor.letter = context.temp_line[letter_index];

  // 3. Delegate complex lookups to the context
  anchor.char_info = context.ResolveTailCharInfo(letter_index);

  // 4. Handle context fallback overrides cleanly
  if (anchor.char_info == context.last_temp_char) {
    anchor.letter = context.lastChar().value();
  }

  return anchor;
}
float DisplayVerticalScale(const CFX_Matrix& display_matrix) {
  const CFX_PointF origin = display_matrix.Transform(CFX_PointF(0, 0));
  const CFX_PointF unit_y = display_matrix.Transform(CFX_PointF(0, 1));
  const float dx = unit_y.x - origin.x;
  const float dy = unit_y.y - origin.y;
  return sqrtf(dx * dx + dy * dy);
}

float EstimateLineHeight(const CPDF_TextObject* object,
                         const CFX_Matrix& display_matrix) {
  if (!object) {
    return 12.0f * DisplayVerticalScale(display_matrix);
  }
  RetainPtr<CPDF_Font> font = object->GetFont();
  if (!font) {
    return fabsf(object->GetFontSize()) * DisplayVerticalScale(display_matrix);
  }
  const FX_RECT font_bbox = font->GetFontBBox();
  const float font_size = fabsf(object->GetFontSize());
  float height = font_size;
  if (font_bbox.Valid()) {
    const float bbox_height =
        (font_bbox.top - font_bbox.bottom) * font_size / 1000.0f;
    // LEG-052: a bbox that sits above the baseline (Sultan bottom = 500)
    // is about half an em. The wrap gate treats half of that as a line
    // break, so a 2-4 pt drift detaches one Arabic letter. Floor at one em:
    // a small drift stays on the line, and a real row pitch (~1.2 em,
    // LEG-006) still breaks.
    height = std::max(fabsf(bbox_height), font_size);
  }
  return fabsf(height) * DisplayVerticalScale(display_matrix);
}

}  // namespace

bool IsArabicDiacritic(wchar_t ch) {
  return ArabicChar(ch).IsArabicDiacritic();
}

bool IsCombiningDiacritic(wchar_t cp) {
  return ArabicChar(cp).IsCombiningDiacriticChar();
}

bool IsArabicBaseConsonant(wchar_t ch) {
  return ArabicChar(ch).IsArabicBaseConsonant();
}

bool IsArabicWordLetter(wchar_t ch) {
  return ArabicChar(ch).IsArabicWordLetter();
}

ArabicLayoutContext::ArabicLayoutContext(
    wchar_t incoming,
    const CPDF_TextObject* incoming_object,
    const CPDF_TextObject* prev_object,
    const CFX_PointF& incoming_pos_in_prev_space,
    const CFX_PointF& incoming_display_origin,
    const CPDF_TextPage::CharInfo* last_temp_char,
    wchar_t last_temp_char_code,
    pdfium::span<const wchar_t> temp_line,
    const std::deque<CPDF_TextPage::CharInfo>& temp_chars,
    const CFX_Matrix& display_matrix,
    bool table_boundary,
    const CFX_Matrix& prev_form_matrix,
    const CFX_Matrix& incoming_form_matrix)
    : incoming_object(incoming_object),
      prev_object(prev_object),
      incoming_pos_in_prev_space(incoming_pos_in_prev_space),
      incoming_display_origin(incoming_display_origin),
      last_temp_char(last_temp_char),
      temp_line(temp_line),
      temp_chars(temp_chars),
      display_matrix(display_matrix),
      table_boundary(table_boundary),
      prev_form_matrix(prev_form_matrix),
      incoming_form_matrix(incoming_form_matrix),
      incoming_char_(incoming),
      last_char_(last_temp_char_code) {}

bool ArabicLayoutContext::HasValidWrapTailLength(size_t* out_tail_len,
                                                 size_t* out_tail_end) const {
  if (!out_tail_len || !out_tail_end || temp_line.empty()) {
    return false;
  }
  *out_tail_end = EndAfterTrailingDiacriticsAndSpaces(temp_line);
  *out_tail_len = CountTrailingArabicLetters(temp_line);
  return *out_tail_len > 0 && *out_tail_len <= 3;
}

const CPDF_TextPage::CharInfo* ArabicLayoutContext::ResolveTailCharInfo(
    size_t letter_index) const {
  if (temp_chars.size() == temp_line.size()) {
    return &temp_chars[letter_index];
  }
  if (last_temp_char && lastChar().IsArabicWordLetter()) {
    return last_temp_char;
  }
  return nullptr;
}

bool ShouldKeepDiacriticOnLine(const ArabicLayoutContext& context) {
  if (!context.incoming_object || !context.prev_object) {
    return false;
  }
  RetainPtr<CPDF_Font> font = context.prev_object->GetFont();
  if (!font) {
    return false;
  }
  const FX_RECT font_bbox = font->GetFontBBox();
  if (!font_bbox.Valid()) {
    return false;
  }
  const float font_size = context.prev_object->GetFontSize();
  const float descender = font_bbox.bottom * font_size / 1000.0f;
  const float ascender = font_bbox.top * font_size / 1000.0f;
  const float mark_y = context.incoming_pos_in_prev_space.y;
  const bool within =
      mark_y >= descender - kVerticalEpsilon &&
      mark_y <= ascender + kVerticalEpsilon;

#if PDFIUM_ARABIC_DIACRITIC_TRACE
  LogTracef(
      "LineGate: MarkY=%.2f | FontEnvelope=[%.2f, %.2f] | SuppressBreak=%s",
      mark_y, descender, ascender, within ? "True" : "False");
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE

  return within;
}

// When a PDF emits a standalone combining Arabic diacritic (e.g., fathatan
// U+064B) as its own text object slightly above/below the baseline immediately
// before its base word, ProcessInsertObject sees a vertical jump from the
// raised mark back down to the base and emits a spurious kLineBreak. Keep the
// base word on the same line when the mark sits right over/under the incoming
// glyph within the line's vertical envelope.
bool ShouldKeepBaseAfterDiacriticOnLine(const ArabicLayoutContext& context) {
  if (context.table_boundary || !context.last_temp_char ||
      !context.lastChar().IsArabicDiacritic() ||
      !context.incoming().IsArabicWordLetter()) {
    return false;
  }

  float display_height =
      EstimateLineHeight(context.incoming_object, context.display_matrix);
  CFX_FloatRect incoming_box;
  bool has_incoming_box = false;
  if (context.incoming_object) {
    // LEG-020: Transform incoming rect into page space via its form matrix.
    incoming_box = context.display_matrix.TransformRect(
        context.incoming_form_matrix.TransformRect(
            context.incoming_object->GetRect()));
    incoming_box.Normalize();
    if (!incoming_box.IsEmpty()) {
      has_incoming_box = true;
      display_height = std::max(display_height, incoming_box.Height());
    }
  }
  if (display_height <= kXEpsilon) {
    return false;
  }

  const float mark_x =
      DisplayCenterX(*context.last_temp_char, context.display_matrix);
  const float incoming_x = context.incoming_display_origin.x;
  const float max_dx =
      std::max(ScaledMicroWindowEpsilon(context.display_matrix) * 2.0f,
               display_height * 0.6f);
  if (fabsf(mark_x - incoming_x) > max_dx) {
    return false;
  }

  const CFX_PointF mark_origin =
      TransformOrigin(*context.last_temp_char, context.display_matrix);
  const float dy = fabsf(context.incoming_display_origin.y - mark_origin.y);
  if (dy > display_height * 0.60f) {
    return false;
  }

  if (has_incoming_box) {
    CFX_FloatRect mark_box =
        TransformCharBox(*context.last_temp_char, context.display_matrix);
    mark_box.Normalize();
    if (!mark_box.IsEmpty()) {
      const float vertical_gap =
          std::max({0.0f, mark_box.bottom - incoming_box.top,
                    incoming_box.bottom - mark_box.top});
      if (vertical_gap > display_height * 0.35f) {
        return false;
      }
    }
  }
  return true;
}

bool ShouldSuppressLineBreakForArabicContinuation(
    const ArabicLayoutContext& context) {
  // Standalone diacritic emitted right before its base word on the same line.
  if (ShouldKeepBaseAfterDiacriticOnLine(context)) {
    return true;
  }

  // 1. Structural and history criteria validation
  if (!context.IsValid() || !context.HasLastTempArabicWordLetter()) {
    return false;
  }

  // 2. High priority routing for vowel diacritics
  if (context.incoming().IsArabicDiacritic()) {
    return ShouldKeepDiacriticOnLine(context);
  }

  // 3. Script validation step
  if (!context.incoming().IsArabicIncomingWordLetter()) {
    return false;
  }

  // 4. Vertical baseline drift evaluation
  if (context.IsVerticalDriftExceeded(kBaselineEpsilon)) {
    return false;
  }

  // 5. Horizontal proximity verification (Bounding micro-window)
  return context.IsHorizontalDistanceWithinThreshold(kMicroWindowEpsilon);
}

// A one-glyph Arabic text object painted a few points off the baseline
// (pdf29: noon +3.36, reh +5.76) is still the letter beside it. A real row
// is about an em away, and a multi-character object is a real line, so those
// stay on the half-line gate below.
bool HasAdjacentArabicBaselineDrift(const ArabicLayoutContext& context) {
  // The pdf29 noon is followed by a space glyph 4.44pt below it. That space
  // is not a line break; it is the bridge back onto the word.
  const bool incoming_space = context.incoming().value() == L' ';
  if (context.table_boundary || !context.incoming_object ||
      context.incoming_object->CountChars() != 1 ||
      (!context.incoming().IsArabicWordLetter() && !incoming_space)) {
    return false;
  }
  const float vscale = DisplayVerticalScale(context.display_matrix);
  const float hscale = DisplayHorizontalScale(context.display_matrix);
  const float min_dy = 2.0f * vscale;
  const float max_dy = 6.6f * vscale;
  const float font_size =
      fabsf(context.incoming_object->GetFontSize()) * hscale;
  const float max_dx = std::max(font_size * 1.5f, 12.0f * hscale);
  const float incoming_x = context.incoming_display_origin.x;
  const float incoming_y = context.incoming_display_origin.y;
  for (const CPDF_TextPage::CharInfo& info : context.temp_chars) {
    if (!ArabicChar(info.unicode()).IsArabicWordLetter()) {
      continue;
    }
    const CFX_PointF origin = TransformOrigin(info, context.display_matrix);
    const float dx = fabsf(incoming_x - origin.x);
    const float dy = fabsf(incoming_y - origin.y);
    if (dx <= max_dx && dy >= min_dy && dy <= max_dy) {
      return true;
    }
  }
  return false;
}

bool ShouldSuppressLineBreakForArabicRtlWrap(
    const ArabicLayoutContext& context) {
  if (context.table_boundary) {
    return false;
  }
  // LEG-052. Checked before the 1-3 letter tail test: the shifted glyph sits
  // beside a word that is already longer than that tail.
  if (HasAdjacentArabicBaselineDrift(context)) {
    return true;
  }

  if (!context.HasRtlWrapEligibleTail()) {
    return false;
  }

  if (!context.incoming().IsArabicIncomingWordLetter()) {
    return false;
  }

  const RtlWrapTailAnchor tail = ResolveRtlWrapTailAnchor(
      context);
  if (!tail.char_info || tail.tail_len == 0 ||
      !ArabicChar(tail.letter).IsArabicWordLetter()) {
#if PDFIUM_ARABIC_DIACRITIC_TRACE
    LogTracef("RtlWrapGate: reject tail char_info=%s tail_len=%zu last_code=%s",
              tail.char_info ? "ok" : "null", tail.tail_len,
              FormatCodepoint(context.lastChar().value()).c_str());
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
    return false;
  }

  if (tail.tail_end > tail.tail_len) {
    const wchar_t before_tail =
        context.temp_line[tail.tail_end - tail.tail_len - 1];
    if (ArabicChar(before_tail).IsArabicParagraphBreakChar()) {
#if PDFIUM_ARABIC_DIACRITIC_TRACE
      LogTracef("RtlWrapGate: reject punctuation before tail=%s",
                FormatCodepoint(before_tail).c_str());
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
      return false;
    }
  }

  const float line_height = EstimateLineHeight(context.prev_object, context.display_matrix);
  if (line_height <= kXEpsilon) {
    return false;
  }

  const float last_x = DisplayCenterX(*tail.char_info, context.display_matrix);
  const float incoming_x = context.incoming_display_origin.x;
  const float same_row_max_dx =
      std::max(20.0f, ScaledMicroWindowEpsilon(context.display_matrix) * 6.0f);
  const float dx = incoming_x - last_x;
  const bool rtl_wrap_signature =
      fabsf(dx) > same_row_max_dx ||
      (context.display_matrix.d < -0.5f ? dx > kXEpsilon : dx < -kXEpsilon);
  // LEG-052: the wrap signature only accepts a glyph to the left of the tail.
  // A letter that continues the word a short step the other way, with the
  // same sub-half-line drift, is still this line (the detached noon / reh
  // on pdf29). A full row pitch was already rejected above.
  const bool inline_baseline_drift =
      fabsf(dx) <= std::max(kMicroWindowEpsilon, line_height * 1.25f);

  const CFX_PointF last_display =
      TransformOrigin(*tail.char_info, context.display_matrix);
  float dy = fabsf(context.incoming_display_origin.y - last_display.y);
  if (dy < line_height * 0.5f && context.prev_object && context.incoming_object) {
    // LEG-020: Compare rects in page space via their respective form matrices.
    const CFX_FloatRect prev_rect = context.display_matrix.TransformRect(
        context.prev_form_matrix.TransformRect(context.prev_object->GetRect()));
    const CFX_FloatRect incoming_rect = context.display_matrix.TransformRect(
        context.incoming_form_matrix.TransformRect(
            context.incoming_object->GetRect()));
    dy = fabsf((prev_rect.top + prev_rect.bottom) * 0.5f -
               (incoming_rect.top + incoming_rect.bottom) * 0.5f);
  }
  if (dy < line_height * 0.5f) {
    dy = fabsf(context.incoming_pos_in_prev_space.y);
  }

  // LEG-006: only a tight (sub half-line) offset is a word wrap. A normal line
  // pitch (about 1.2-1.3x line height) is an ordinary line break and must
  // never be suppressed: the previous row's last-processed object is its
  // rightmost word (a short word such as U+0641 U+064A or U+0625 U+0644 U+0649
  // passes the 1-3 letter tail test) and the next row's first object is its
  // leftmost, so |dx| alone satisfies the signature. Merging the two rows made
  // SortTempLineByVisualX interleave their glyphs by X (bct2.pdf page 2).
  const float min_dy = line_height * 0.5f;
  if (dy >= min_dy) {
#if PDFIUM_ARABIC_DIACRITIC_TRACE
    LogTracef("RtlWrapGate: reject dy=%.2f lineH=%.2f incoming=%s", dy,
              line_height,
              FormatCodepoint(context.incoming().value()).c_str());
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
    return false;
  }

  if (!rtl_wrap_signature && !inline_baseline_drift) {
#if PDFIUM_ARABIC_DIACRITIC_TRACE
    LogTracef(
        "RtlWrapGate: reject signature last_x=%.2f incoming_x=%.2f d=%.2f "
        "incoming=%s",
        last_x, incoming_x, context.display_matrix.d,
        FormatCodepoint(context.incoming().value()).c_str());
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
    return false;
  }

#if PDFIUM_ARABIC_DIACRITIC_TRACE
  LogTracef(
      "RtlWrapGate: suppress=True tail=%zu dy=%.2f lineH=%.2f last=%s "
      "incoming=%s",
      tail.tail_len, dy, line_height, FormatCodepoint(tail.letter).c_str(),
      FormatCodepoint(context.incoming().value()).c_str());
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE

  return true;
}

bool ShouldSuppressLineBreakForArabicLineBreak(
    const ArabicLayoutContext& context) {
  if (context.table_boundary) {
    return false;
  }
  if (ShouldSuppressLineBreakForArabicContinuation(context)) {
    return true;
  }
  return ShouldSuppressLineBreakForArabicRtlWrap(
      context);
}
bool ValidateSync(const pdfium::span<const wchar_t>& text, const std::deque<CPDF_TextPage::CharInfo>& chars) {
  return text.size() == chars.size();
}
bool VisualRtl(const std::deque<CPDF_TextPage::CharInfo>& char_list, const CFX_Matrix& display_matrix) {
  if (char_list.size() <= 1) {
    return false;
  }
  float first_x = DisplayCenterX(char_list.front(), display_matrix);
  float last_x = DisplayCenterX(char_list.back(), display_matrix);
  return first_x > last_x;
}
void AnchorDiacriticsOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    const CFX_Matrix& display_matrix,
    const DiacriticAnchorOptions& options) {
  if (char_list.empty()) {
    return;
  }

  
  
  RemovePostDiacriticSpaces(char_list, text_buf);
  pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  if (!ValidateSync(text, char_list)) {
    return;
  }

#if PDFIUM_ARABIC_DIACRITIC_TRACE
  LogTraceLine("Raw Line Stream", BuildStreamString(text));
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
  
  const bool is_visual_rtl = VisualRtl(char_list, display_matrix);

  const std::vector<size_t> base_indices =
      CollectIndices(text, IsArabicBaseConsonant);
  const std::vector<size_t> mark_indices =
      CollectIndices(text, IsArabicDiacritic);
  if (mark_indices.empty() || base_indices.empty()) {
#if PDFIUM_ARABIC_DIACRITIC_TRACE
    LogTraceLine("Result", "No marks or no bases — skipped");
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
    return;
  }
  const float micro_window_epsilon = ScaledMicroWindowEpsilon(display_matrix);
  std::vector<Binding> bindings;
  bindings.reserve(mark_indices.size());
  for (size_t mark_idx : mark_indices) {
    const float mark_center_x =
        DisplayCenterX(char_list[mark_idx], display_matrix);
    const std::optional<Binding> binding =
        ResolveMarkBinding(mark_idx, text, char_list, base_indices,
                           display_matrix, options);
#if PDFIUM_ARABIC_DIACRITIC_TRACE
    const CFX_FloatRect mark_box =
        TransformCharBox(char_list[mark_idx], display_matrix);
    if (binding) {
      const CFX_FloatRect base_box =
          TransformCharBox(char_list[binding->base_index], display_matrix);
      LogTracef(
          "BindCandidate L%d: Mark=%s X_Center=%.2f [%.2f,%.2f] -> Base=%s "
          "[%.2f,%.2f] Expanded=[%.2f,%.2f] MidDist=%.2f",
          binding->anchor_level,
          FormatCodepoint(text[mark_idx]).c_str(), mark_center_x, mark_box.left,
          mark_box.right, FormatCodepoint(text[binding->base_index]).c_str(),
          base_box.left, base_box.right,
          NormalizedLeft(base_box) - micro_window_epsilon,
          NormalizedRight(base_box) + micro_window_epsilon,
          MidpointDistance(mark_center_x, base_box));
    } else {
      LogTracef("BindOrphan: Mark=%s X_Center=%.2f [%.2f,%.2f] — no base span",
                FormatCodepoint(text[mark_idx]).c_str(), mark_center_x,
                mark_box.left, mark_box.right);
    }
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
    if (!binding) {
      continue;
    }
    bindings.push_back(*binding);
  }

  if (bindings.empty()) {
#if PDFIUM_ARABIC_DIACRITIC_TRACE
    LogTraceLine("Result", "No bindings resolved");
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
    return;
  }

  std::vector<std::vector<size_t>> marks_by_base(text.size());
  std::vector<bool> bound_mark(text.size(), false);
  for (const Binding& binding : bindings) {
    marks_by_base[binding.base_index].push_back(binding.mark_index);
    bound_mark[binding.mark_index] = true;
  }
  for (std::vector<size_t>& marks : marks_by_base) {
    std::sort(marks.begin(), marks.end());
    if (is_visual_rtl && marks.size() > 1) {
      std::reverse(marks.begin(), marks.end());
    }
  }

  std::deque<CPDF_TextPage::CharInfo> new_char_list;
  WideTextBuffer new_text_buf;
  new_char_list.clear();
  for (size_t i = 0; i < text.size(); ++i) {
    if (bound_mark[i]) {
      continue;
    }
    new_char_list.push_back(char_list[i]);
    new_text_buf.AppendChar(text[i]);

    if (marks_by_base[i].empty()) {
      continue;
    }
    for (size_t mark_idx : marks_by_base[i]) {
      CPDF_TextPage::CharInfo mark_info = char_list[mark_idx];
      const wchar_t mark_char = text[mark_idx];
      mark_info.set_char_type(CPDF_TextPage::CharType::kPiece);
#if PDFIUM_ARABIC_DIACRITIC_TRACE
      LogTracef("Relocate: Mark=%s from idx %zu -> after Base=%s at idx %zu",
                FormatCodepoint(mark_char).c_str(), mark_idx,
                FormatCodepoint(text[i]).c_str(), i);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
      new_char_list.push_back(mark_info);
      new_text_buf.AppendChar(mark_char);
    }
  }
  char_list = std::move(new_char_list);
  text_buf.Delete(0, text_buf.GetLength());
  const WideString rebuilt = new_text_buf.MakeString();
  for (size_t i = 0; i < rebuilt.GetLength(); ++i) {
    text_buf.AppendChar(rebuilt[i]);
  }

#if PDFIUM_ARABIC_DIACRITIC_TRACE
  text = text_buf.GetWideSpan();
  LogTraceLine("Final Line Stream", BuildStreamString(text));
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
}

void AppendTokenCharsToEmitOrder(
    const std::vector<CompositeToken>& tokens,
    size_t token_index,
    pdfium::span<const wchar_t> text,
    std::vector<size_t>& emit_order) {
  const CompositeToken& token = tokens[token_index];
  for (size_t k = 0; k < token.count; ++k) {
    emit_order.push_back(token.start + k);
  }
}

void AppendTokenSegmentToEmitOrder(
    const std::vector<CompositeToken>& tokens,
    size_t token_seg_start,
    size_t token_seg_count,
    pdfium::span<const wchar_t> text,
    bool reverse_token_order,
    std::vector<size_t>& emit_order) {
  if (reverse_token_order) {
    for (size_t t = token_seg_start + token_seg_count; t > token_seg_start;
         --t) {
      AppendTokenCharsToEmitOrder(tokens, t - 1, text, emit_order);
    }
    return;
  }
  for (size_t t = token_seg_start; t < token_seg_start + token_seg_count; ++t) {
    AppendTokenCharsToEmitOrder(tokens, t, text, emit_order);
  }
}

size_t TokenSegmentCharEnd(const std::vector<CompositeToken>& tokens,
                           size_t token_seg_start,
                           size_t token_seg_count) {
  const CompositeToken& last =
      tokens[token_seg_start + token_seg_count - 1];
  return last.start + last.count;
}

void ApplyCharPermutationInRange(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t range_start,
    const std::vector<size_t>& emit_order) {
  const size_t n = emit_order.size();
  if (n == 0) {
    return;
  }

  std::vector<CPDF_TextPage::CharInfo> saved_chars;
  std::vector<wchar_t> saved_text;
  saved_chars.reserve(n);
  saved_text.reserve(n);
  pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  for (size_t idx : emit_order) {
    saved_chars.push_back(char_list[idx]);
    saved_text.push_back(text[idx]);
  }

  for (size_t i = 0; i < n; ++i) {
    char_list[range_start + i] = saved_chars[i];
  }

  pdfium::span<wchar_t> mutable_text = text_buf.GetWideSpan();
  for (size_t i = 0; i < n; ++i) {
    mutable_text[range_start + i] = saved_text[i];
  }
}

std::vector<CompositeToken> BuildCompositeTokens(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t range_start,
    size_t range_end) {
  std::vector<CompositeToken> tokens;
  if (range_start >= range_end || range_end > text.size() ||
      char_list.size() != text.size()) {
    return tokens;
  }

  for (size_t i = range_start; i < range_end;) {
    CompositeToken token;
    token.start = i;
    size_t j = i + 1;
    // LEG-018: Keep UTF-16 surrogate pairs (0xD800..0xDBFF + 0xDC00..0xDFFF)
    // atomic inside one composite token so BiDi segmentation never splits them.
    if (text[i] >= 0xD800 && text[i] <= 0xDBFF && j < range_end &&
        text[j] >= 0xDC00 && text[j] <= 0xDFFF) {
      ++j;
    }
    while (j < range_end &&
           ((char_list[j].char_type() == CPDF_TextPage::CharType::kPiece &&
             At(text, j).IsArabicDiacritic()) ||
            text[j] == 0xFE0E || text[j] == 0xFE0F)) {
      ++j;
    }
    token.count = j - i;
    tokens.push_back(token);
    i = j;
  }
  return tokens;
}

std::vector<size_t> BuildTokenAwareEmitOrderForRange(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t range_start,
    size_t range_end,
    bool rtl_page) {
  std::vector<size_t> emit_order;
  if (range_start >= range_end) {
    return emit_order;
  }

  const std::vector<CompositeToken> tokens =
      BuildCompositeTokens(text, char_list, range_start, range_end);
  if (tokens.empty()) {
    return emit_order;
  }

  WideString leaders;
  for (const CompositeToken& token : tokens) {
    leaders += text[token.start];
  }

  CFX_BidiString bidi(leaders);
  if (rtl_page) {
    bidi.SetOverallDirectionRight();
  }

  CFX_BidiChar::Direction current_direction = bidi.OverallDirection();
  for (const CFX_BidiChar::Segment& segment : bidi) {
    if (segment.count <= 0) {
      continue;
    }
    const size_t token_seg_start = segment.start;
    const size_t token_seg_count = segment.count;
    if (token_seg_start + token_seg_count > tokens.size()) {
      continue;
    }
    const size_t char_seg_start = tokens[token_seg_start].start;
    const size_t char_seg_end =
        TokenSegmentCharEnd(tokens, token_seg_start, token_seg_count);

    if (segment.direction == CFX_BidiChar::Direction::kRight ||
        (segment.direction == CFX_BidiChar::Direction::kNeutral &&
         current_direction == CFX_BidiChar::Direction::kRight)) {
      current_direction = CFX_BidiChar::Direction::kRight;
      const bool reverse_tokens =
          !cpdf_textpage_bidi_order::IsAtomicDigitCluster(text, char_seg_start,
                                                          char_seg_end);
      AppendTokenSegmentToEmitOrder(tokens, token_seg_start, token_seg_count,
                                    text, reverse_tokens, emit_order);
    } else {
      if (segment.direction != CFX_BidiChar::Direction::kLeftWeak) {
        current_direction = CFX_BidiChar::Direction::kLeft;
      }
      AppendTokenSegmentToEmitOrder(tokens, token_seg_start, token_seg_count,
                                    text, false, emit_order);
    }
  }

  return emit_order;
}

std::vector<size_t> BuildTokenAwareEmitOrder(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t range_start,
    size_t range_end,
    bool rtl_page) {
  return BuildTokenAwareEmitOrderForRange(text, char_list, range_start,
                                          range_end, rtl_page);
}

void ReorderRangeByTokenAwareBidi(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t range_start,
    size_t range_end,
    bool rtl_page) {
  if (range_start >= range_end) {
    return;
  }

  pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  if (!ValidateSync(text, char_list)) {
    return;
  }

  const std::vector<size_t> emit_order =
      BuildTokenAwareEmitOrder(text, char_list, range_start, range_end,
                               rtl_page);
  if (emit_order.size() != range_end - range_start) {
    return;
  }

  ApplyCharPermutationInRange(char_list, text_buf, range_start, emit_order);
}

bool IsAtomicDiacriticComposite(pdfium::span<const wchar_t> text,
                                size_t cluster_start,
                                size_t cluster_end) {
  if (cluster_start >= cluster_end || cluster_end > text.size()) {
    return false;
  }
  if (!At(text, cluster_start).IsArabicBaseConsonant()) {
    return false;
  }
  for (size_t i = cluster_start + 1; i < cluster_end; ++i) {
    if (!At(text, i).IsArabicDiacritic()) {
      return false;
    }
  }
  return cluster_end > cluster_start + 1;
}

void AppendIndexAwareRtlEmitOrder(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t seg_start,
    size_t seg_count,
    std::vector<size_t>& emit_order) {
  if (seg_count == 0 || seg_start + seg_count > text.size() ||
      char_list.size() != text.size()) {
    return;
  }

  const size_t seg_end = seg_start + seg_count;
  const int seg_start_i = static_cast<int>(seg_start);
  const int seg_end_i = static_cast<int>(seg_end);

  auto is_high_surrogate = [](wchar_t ch) {
    return ch >= 0xD800 && ch <= 0xDBFF;
  };
  auto is_low_surrogate = [](wchar_t ch) {
    return ch >= 0xDC00 && ch <= 0xDFFF;
  };
  auto is_emoji_vs = [](wchar_t ch) { return ch == 0xFE0E || ch == 0xFE0F; };

  for (int m = seg_end_i - 1; m >= seg_start_i; --m) {
    const size_t idx = static_cast<size_t>(m);

    // LEG-044: /ActualText characters are already logical Unicode and carry
    // no font char code. A mixed line still reorders real glyphs, but a
    // contiguous ActualText run is emitted forward so "لنب" is not flipped
    // to "بنل" (LEG-018) and a bilingual replacement is not segment-swapped.
    if (char_list[idx].char_code() == CPDF_Font::kInvalidCharCode) {
      size_t run_start = idx;
      while (run_start > static_cast<size_t>(seg_start_i) &&
             char_list[run_start - 1].char_code() ==
                 CPDF_Font::kInvalidCharCode) {
        --run_start;
      }
      for (size_t k = run_start; k <= idx; ++k) {
        emit_order.push_back(k);
      }
      m = static_cast<int>(run_start);
      continue;
    }

    // LEG-018: Emoji variation selectors (U+FE0E / U+FE0F) attach to their
    // preceding base or surrogate pair; skip them when scanning backwards and
    // emit them immediately after their base.
    if (is_emoji_vs(text[idx]) && idx > seg_start) {
      continue;
    }

    // LEG-018: Keep UTF-16 surrogate pairs [high, low] atomic in logical order
    // (high before low) during RTL emission instead of reversing them into an
    // invalid [low, high] sequence.
    if (is_low_surrogate(text[idx]) && idx > seg_start &&
        is_high_surrogate(text[idx - 1])) {
      emit_order.push_back(idx - 1);
      emit_order.push_back(idx);
      for (size_t k = idx + 1; k < seg_end; ++k) {
        if (is_emoji_vs(text[k]) ||
            (At(text, k).IsArabicDiacritic() &&
             char_list[k].char_type() == CPDF_TextPage::CharType::kPiece)) {
          emit_order.push_back(k);
        } else {
          break;
        }
      }
      --m;
      continue;
    }

    if (At(text, idx).IsArabicDiacritic()) {
      if (idx > seg_start &&
          char_list[idx].char_type() == CPDF_TextPage::CharType::kPiece) {
        continue;
      }

      int base = m - 1;
      while (base >= seg_start_i) {
        const size_t probe_idx = static_cast<size_t>(base);
        if (text[probe_idx] != L' ' && !At(text, probe_idx).IsArabicDiacritic()) {
          break;
        }
        --base;
      }

      if (base >= seg_start_i &&
          At(text, static_cast<size_t>(base)).IsArabicBaseConsonant()) {
        const size_t base_idx = static_cast<size_t>(base);
        emit_order.push_back(base_idx);
        for (size_t k = base_idx + 1; k <= idx; ++k) {
          if (At(text, k).IsArabicDiacritic()) {
            emit_order.push_back(k);
          }
        }
        m = base;
        continue;
      }

      emit_order.push_back(idx);
      continue;
    }

    emit_order.push_back(idx);
    for (size_t k = idx + 1; k < seg_end; ++k) {
      if (is_emoji_vs(text[k]) ||
          (At(text, k).IsArabicDiacritic() &&
           char_list[k].char_type() == CPDF_TextPage::CharType::kPiece)) {
        emit_order.push_back(k);
      } else {
        break;
      }
    }
  }
}

namespace {

bool IsNumberBidiClass(wchar_t ch) {
  const FX_BIDICLASS cls = pdfium::unicode::GetBidiClass(ch);
  return cls == FX_BIDICLASS::kEN || cls == FX_BIDICLASS::kAN;
}

bool IsLatinLetterBidi(wchar_t ch) {
  return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
}

bool IsLatinLtrJoiner(wchar_t ch) {
  return ch == L' ' || ch == L'-' || ch == L'.' || ch == L'@';
}

// LEG-060: fuse Latin-flanked joiners into a strong L so SetOverallDirectionRight
// cannot reverse multi-word English / emails as separate L segments.
void CoalesceLatinJoinersInProbe(std::vector<wchar_t>* probe,
                                 pdfium::span<const wchar_t> original) {
  if (!probe || probe->size() != original.size()) {
    return;
  }
  for (size_t i = 0; i < original.size(); ++i) {
    if (!IsLatinLtrJoiner(original[i]) || i == 0 || i + 1 >= original.size()) {
      continue;
    }
    if (IsLatinLetterBidi(original[i - 1]) &&
        IsLatinLetterBidi(original[i + 1])) {
      (*probe)[i] = L'A';
    }
  }
}

// Builds the string handed to CFX_BidiString. CS punctuation (. , : / U+060C)
// is "left weak" there, so next to a digit cluster it would fuse with the
// digits into one forward-emitted segment (".1991" instead of "1991."). Treat
// it as neutral unless it sits between two numbers (35/2016, 1.5), where it is
// part of the number.
//
// LEG-023: when a slash-separated numeric chain of 3+ components mixes glued
// and spaced slashes (e.g. visual "2003/6 /22", "1996 /3/24", "2009/7/ 15"),
// keeping only the glued slash as CS fuses two components forward while the
// spaced slash reverses the third, producing "22/ 2003/6" or "3/24/ 1996".
// Treat every slash inside such a mixed chain as neutral so the RTL pass
// reverses all three components consistently ("22/ 6/2003", "24/3/ 1996").
// Fully glued tokens ("35/2016", "2008/7/3", "1.5") stay untouched. Text
// characters are never changed, only this probe.
WideString BuildBidiProbe(pdfium::span<const wchar_t> chars) {
  std::vector<wchar_t> probe(chars.begin(), chars.end());
  for (size_t i = 0; i < chars.size(); ++i) {
    if (pdfium::unicode::GetBidiClass(chars[i]) == FX_BIDICLASS::kCS) {
      const bool prev_num = i > 0 && IsNumberBidiClass(chars[i - 1]);
      const bool next_num =
          i + 1 < chars.size() && IsNumberBidiClass(chars[i + 1]);
      if (prev_num != next_num) {
        probe[i] = L' ';
      }
    }
  }

  // Scan slash-separated numeric chains: N (spaces? '/' spaces? N)+.
  auto skip_spaces = [&](size_t pos) {
    while (pos < chars.size() && chars[pos] == L' ') {
      ++pos;
    }
    return pos;
  };
  for (size_t i = 0; i < chars.size();) {
    if (!IsNumberBidiClass(chars[i])) {
      ++i;
      continue;
    }
    size_t cursor = i;
    while (cursor < chars.size() && IsNumberBidiClass(chars[cursor])) {
      ++cursor;
    }
    std::vector<size_t> slashes;
    bool has_glued_slash = false;
    bool has_spaced_slash = false;
    while (cursor < chars.size()) {
      const size_t before_slash = skip_spaces(cursor);
      if (before_slash >= chars.size() || chars[before_slash] != L'/') {
        break;
      }
      const size_t after_slash = skip_spaces(before_slash + 1);
      if (after_slash >= chars.size() || !IsNumberBidiClass(chars[after_slash])) {
        break;
      }
      const bool glued =
          before_slash == cursor && after_slash == before_slash + 1;
      has_glued_slash |= glued;
      has_spaced_slash |= !glued;
      slashes.push_back(before_slash);
      cursor = after_slash;
      while (cursor < chars.size() && IsNumberBidiClass(chars[cursor])) {
        ++cursor;
      }
    }
    if (slashes.size() >= 2 && has_glued_slash && has_spaced_slash) {
      for (size_t slash_pos : slashes) {
        probe[slash_pos] = L' ';
      }
    }
    i = cursor;
  }

  CoalesceLatinJoinersInProbe(&probe, chars);

  WideString result;
  for (wchar_t ch : probe) {
    result += ch;
  }
  return result;
}

}  // namespace

namespace {

bool IsDigitGlyph(wchar_t ch) {
  return (ch >= L'0' && ch <= L'9') || (ch >= 0x0660 && ch <= 0x0669);
}

// A column-number row is one run. A wide gutter between two digits (ASCII or
// Eastern Arabic-Indic), or across a space that sits between digits, must not
// start an isolate: splitting it resolves each piece on its own and scrambles
// the row.
bool GapIsInsideDigitRun(pdfium::span<const wchar_t> text,
                         size_t left_index,
                         size_t right_index) {
  return IsDigitGlyph(text[left_index]) && IsDigitGlyph(text[right_index]);
}

// Starts of BiDi isolates inside [0, limit). A new isolate begins where the
// center-x gap between consecutive non-space glyphs exceeds
// kGapIsolateMedianRatio times the median of those gaps and
// kGapIsolateMinAbsolute. Gaps inside an ASCII digit run are ignored, so they
// neither split the run nor raise the median that other cells are measured
// against.
std::vector<size_t> IsolateStarts(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t limit) {
  std::vector<size_t> starts;
  starts.push_back(0);
  if (text.size() != char_list.size()) {
    return starts;
  }
  std::vector<size_t> glyphs;
  glyphs.reserve(limit);
  for (size_t i = 0; i < limit; ++i) {
    if (text[i] != L' ') {
      glyphs.push_back(i);
    }
  }
  if (glyphs.size() < 3) {
    return starts;
  }
  std::vector<float> gaps;
  std::vector<size_t> gap_at;
  gaps.reserve(glyphs.size());
  for (size_t i = 1; i < glyphs.size(); ++i) {
    if (GapIsInsideDigitRun(text, glyphs[i - 1], glyphs[i])) {
      continue;
    }
    const float gap = GetCharCenterX(char_list[glyphs[i]]) -
                      GetCharCenterX(char_list[glyphs[i - 1]]);
    if (gap > 0) {
      gaps.push_back(gap);
      gap_at.push_back(glyphs[i]);
    }
  }
  if (gaps.size() < 2) {
    return starts;
  }
  std::vector<float> ordered = gaps;
  const size_t middle = ordered.size() / 2;
  std::nth_element(ordered.begin(), ordered.begin() + middle, ordered.end());
  const float median = ordered[middle];
  if (median <= 0) {
    return starts;
  }
  for (size_t i = 0; i < gaps.size(); ++i) {
    if (gaps[i] > kGapIsolateMedianRatio * median &&
        gaps[i] > kGapIsolateMinAbsolute) {
      starts.push_back(gap_at[i]);
    }
  }
  return starts;
}

void AppendEmitPlanForRange(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t range_start,
    size_t range_end,
    bool rtl_context,
    std::vector<EmitStep>* plan) {
  if (range_start >= range_end) {
    return;
  }

  struct LineSegment {
    size_t start;
    size_t count;
    CFX_BidiChar::Direction direction;
  };
  std::vector<LineSegment> segments;
  CFX_BidiChar::Direction overall_direction = CFX_BidiChar::Direction::kLeft;

  // Arabic marks are NSM (kLeftWeak). Segmenting the raw line would give each
  // mark its own segment and detach it from its base, so segment on base
  // letters only and let each base carry its anchored (kPiece) marks.
  std::vector<CompositeToken> tokens;
  if (text.size() == char_list.size()) {
    tokens = BuildCompositeTokens(text, char_list, range_start, range_end);
  }
  if (!tokens.empty()) {
    std::vector<wchar_t> leaders;
    leaders.reserve(tokens.size());
    for (const CompositeToken& token : tokens) {
      leaders.push_back(text[token.start]);
    }
    CFX_BidiString bidi(BuildBidiProbe(leaders));
    if (rtl_context) {
      bidi.SetOverallDirectionRight();
    }
    overall_direction = bidi.OverallDirection();
    for (const CFX_BidiChar::Segment& segment : bidi) {
      if (segment.start < 0 || segment.count <= 0) {
        continue;
      }
      const size_t token_start = static_cast<size_t>(segment.start);
      const size_t token_count = static_cast<size_t>(segment.count);
      if (token_start + token_count > tokens.size()) {
        continue;
      }
      const size_t char_start = tokens[token_start].start;
      const size_t char_end =
          TokenSegmentCharEnd(tokens, token_start, token_count);
      segments.push_back(
          {char_start, char_end - char_start, segment.direction});
    }
  } else {
    const size_t count = range_end - range_start;
    CFX_BidiString bidi(BuildBidiProbe(text.subspan(range_start, count)));
    if (rtl_context) {
      bidi.SetOverallDirectionRight();
    }
    overall_direction = bidi.OverallDirection();
    for (const CFX_BidiChar::Segment& segment : bidi) {
      if (segment.start < 0 || segment.count <= 0) {
        continue;
      }
      segments.push_back({range_start + static_cast<size_t>(segment.start),
                          static_cast<size_t>(segment.count),
                          segment.direction});
    }
  }

  CFX_BidiChar::Direction current_direction = overall_direction;
  std::vector<size_t> emit_order;
  for (size_t segment_index = 0; segment_index < segments.size();
       ++segment_index) {
    const LineSegment& segment = segments[segment_index];
    const size_t seg_start = segment.start;
    const size_t seg_end = segment.start + segment.count;
    if (seg_end > range_end) {
      continue;
    }

    if (cpdf_textpage_bidi_order::IsAtomicDigitCluster(text, seg_start,
                                                       seg_end)) {
      for (size_t i = seg_start; i < seg_end; ++i) {
        plan->push_back({i, false});
      }
      continue;
    }

    // LEG-008 / LEG-019: a neutral run (brackets, spaces) between an LTR
    // segment and an RTL segment takes the line's direction (UBA rule N2).
    // Inheriting the preceding LTR direction left the bracket after "SED"
    // unreversed and unmirrored: "(SED (" instead of "(SED) ".
    // Likewise, a single trailing bracket at the end of an RTL line that pairs
    // with an opening bracket in the neutral run before the preceding LTR
    // segment (e.g. visual "(CBK) 2024 <arabic>") must mirror to close "(CBK)".
    const bool next_is_rtl =
        segment_index + 1 < segments.size() &&
        segments[segment_index + 1].direction ==
            CFX_BidiChar::Direction::kRight;
    auto is_matched_eol_closing_bracket = [&]() -> bool {
      if (segment_index + 1 != segments.size() || segment_index < 2 ||
          segment.count != 1) {
        return false;
      }
      const wchar_t visual_ch = text[seg_start];
      if (visual_ch != L'(' && visual_ch != L'[' && visual_ch != L'{') {
        return false;
      }
      const wchar_t matching_visual_open =
          visual_ch == L'(' ? L')' : (visual_ch == L'[' ? L']' : L'}');
      const LineSegment& prev_neutral = segments[segment_index - 2];
      if (prev_neutral.direction != CFX_BidiChar::Direction::kNeutral) {
        return false;
      }
      const size_t prev_end =
          std::min(prev_neutral.start + prev_neutral.count, range_end);
      for (size_t k = prev_neutral.start; k < prev_end; ++k) {
        if (text[k] == matching_visual_open) {
          return true;
        }
      }
      return false;
    };
    const bool neutral_between_ltr_and_rtl =
        segment.direction == CFX_BidiChar::Direction::kNeutral &&
        current_direction == CFX_BidiChar::Direction::kLeft &&
        overall_direction == CFX_BidiChar::Direction::kRight &&
        (next_is_rtl || is_matched_eol_closing_bracket());
    const bool is_rtl_segment =
        segment.direction == CFX_BidiChar::Direction::kRight ||
        (segment.direction == CFX_BidiChar::Direction::kNeutral &&
         current_direction == CFX_BidiChar::Direction::kRight) ||
        neutral_between_ltr_and_rtl;
    if (is_rtl_segment) {
      current_direction = CFX_BidiChar::Direction::kRight;
      emit_order.clear();
      AppendIndexAwareRtlEmitOrder(text, char_list, seg_start, segment.count,
                                   emit_order);
      for (size_t idx : emit_order) {
        plan->push_back({idx, true});
      }
      continue;
    }

    if (segment.direction != CFX_BidiChar::Direction::kLeftWeak) {
      current_direction = CFX_BidiChar::Direction::kLeft;
    }
    for (size_t i = seg_start; i < seg_end; ++i) {
      plan->push_back({i, false});
    }
  }
}

}  // namespace

std::vector<EmitStep> BuildLineEmitPlan(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    bool rtl_context) {
  std::vector<EmitStep> plan;
  const size_t limit = std::min(text.size(), char_list.size());
  if (limit == 0) {
    return plan;
  }
  // LEG-044: /ActualText is already logical Unicode. CFX_BidiString reverses
  // segment order when RTL segments outnumber LTR segments, which swaps a
  // bilingual replacement ("البنك المركزي Bank" → "Bank البنك المركزي").
  // Those characters carry no font char code; emit them in place.
  bool logical_actual_text = true;
  for (size_t index = 0; index < limit; ++index) {
    // /ActualText is kPiece with no font code. Other invalid codes (LEG-022
    // fixtures) still need the RTL emit, or a visual-sorted line is frozen
    // in visual order.
    if (char_list[index].char_type() != CPDF_TextPage::CharType::kPiece ||
        char_list[index].char_code() != CPDF_Font::kInvalidCharCode) {
      logical_actual_text = false;
      break;
    }
  }
  if (logical_actual_text) {
    plan.reserve(limit);
    for (size_t index = 0; index < limit; ++index) {
      plan.push_back({index, false});
    }
    return plan;
  }
  const std::vector<size_t> starts = IsolateStarts(text, char_list, limit);
  // An RTL line is read right to left, so the rightmost isolate is emitted
  // first. A single isolate keeps today's order.
  const bool right_to_left = rtl_context && starts.size() > 1;
  for (size_t n = 0; n < starts.size(); ++n) {
    const size_t i = right_to_left ? starts.size() - 1 - n : n;
    const size_t end = i + 1 < starts.size() ? starts[i + 1] : limit;
    // A cell with no Arabic does not inherit the page direction, but only once
    // the line actually split. One isolate keeps the page direction, so a
    // trailing comma after digits is unchanged.
    bool isolate_rtl = rtl_context;
    bool has_strong_rtl = false;
    bool has_strong_ltr = false;
    for (size_t index = starts[i]; index < end; ++index) {
      const FX_BIDICLASS klass = pdfium::unicode::GetBidiClass(text[index]);
      has_strong_rtl = has_strong_rtl || klass == FX_BIDICLASS::kR ||
                       klass == FX_BIDICLASS::kAL;
      has_strong_ltr = has_strong_ltr || klass == FX_BIDICLASS::kL;
    }
    if (starts.size() > 1) {
      isolate_rtl = has_strong_rtl;
    } else if (isolate_rtl && !has_strong_rtl && has_strong_ltr) {
      // TC-015-06: a cell with Latin letters and no Arabic or Hebrew letter,
      // "(S.N.)" or "(Bank Name)", is a left-to-right run of its own. Reversing
      // it as part of an RTL page swaps its words, and its brackets, which are
      // then mirrored only at one end: "(.N.S(" and ")Name Bank(".
      isolate_rtl = false;
    }
    AppendEmitPlanForRange(text, char_list, starts[i], end, isolate_rtl, &plan);
  }
  return plan;
}

namespace {

int DigitValueOrNeg1(wchar_t ch) {
  if (ch >= L'0' && ch <= L'9') {
    return static_cast<int>(ch - L'0');
  }
  if (ch >= 0x0660 && ch <= 0x0669) {
    return static_cast<int>(ch - 0x0660);
  }
  return -1;
}

bool IsFourDigitYearAt(pdfium::span<const wchar_t> text, size_t index) {
  if (index + 4 > text.size()) {
    return false;
  }
  const int d0 = DigitValueOrNeg1(text[index]);
  const int d1 = DigitValueOrNeg1(text[index + 1]);
  const int d2 = DigitValueOrNeg1(text[index + 2]);
  const int d3 = DigitValueOrNeg1(text[index + 3]);
  if (d0 < 0 || d1 < 0 || d2 < 0 || d3 < 0) {
    return false;
  }
  // ASCII 19xx/20xx and Eastern Arabic-Indic ١٩xx / ٢٠xx.
  return (d0 == 1 && d1 == 9) || (d0 == 2 && d1 == 0);
}

bool FindLastFourDigitYearEnd(pdfium::span<const wchar_t> text,
                              size_t* out_end) {
  if (!out_end) {
    return false;
  }
  bool found = false;
  size_t last_end = 0;
  for (size_t i = 0; i + 4 <= text.size(); ++i) {
    if (!IsFourDigitYearAt(text, i)) {
      continue;
    }
    last_end = i + 4;
    found = true;
  }
  if (!found) {
    return false;
  }
  *out_end = last_end;
  return true;
}

struct RtlWrapFragmentSpan {
  size_t start = 0;
  size_t end = 0;
  size_t letter_count = 0;
};

struct RtlWrapOrphanSpan {
  size_t orphan_index = 0;
  size_t remove_start = 0;
  size_t remove_end = 0;
};

constexpr float kWrapRowVerticalGap = 4.0f;

std::optional<RtlWrapFragmentSpan> DetectRtlWrapSuffixFragment(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list) {
  if (text.empty() || char_list.size() != text.size()) {
    return std::nullopt;
  }

  const size_t letters_end = EndAfterTrailingDiacriticsAndSpaces(text);
  if (letters_end == 0) {
    return std::nullopt;
  }

  size_t frag_end = letters_end;
  while (frag_end < text.size() &&
         char_list[frag_end].char_type() ==
             CPDF_TextPage::CharType::kPiece &&
         At(text, frag_end).IsCombiningDiacriticChar()) {
    ++frag_end;
  }

  size_t letter_count = 0;
  size_t frag_start = letters_end;
  float row_y = char_list[letters_end - 1].origin().y;

  for (size_t i = letters_end; i > 0;) {
    --i;
    if (At(text, i).IsCombiningDiacriticChar()) {
      if (char_list[i].char_type() == CPDF_TextPage::CharType::kPiece) {
        continue;
      }
      break;
    }
    if (text[i] == L' ') {
      break;
    }
    if (!At(text, i).IsArabicWordLetter()) {
      break;
    }
    if (letter_count > 0 &&
        fabsf(char_list[i].origin().y - row_y) > kWrapRowVerticalGap) {
      break;
    }
    row_y = char_list[i].origin().y;
    frag_start = i;
    ++letter_count;
    if (letter_count >= 8) {
      break;
    }
  }

  if (letter_count < 2 || letter_count > 8) {
    return std::nullopt;
  }

  while (frag_start > 0 &&
         At(text, frag_start - 1).IsCombiningDiacriticChar() &&
         char_list[frag_start - 1].char_type() ==
             CPDF_TextPage::CharType::kPiece) {
    --frag_start;
  }

  return RtlWrapFragmentSpan{frag_start, frag_end, letter_count};
}

std::optional<RtlWrapOrphanSpan> FindRtlWrapOrphanConsonant(
    pdfium::span<const wchar_t> text,
    const RtlWrapFragmentSpan& frag) {
  size_t lead = 0;
  while (lead < text.size() && At(text, lead).IsCombiningDiacriticChar()) {
    ++lead;
  }
  // A leading consonant is an orphan only when isolated (followed by a
  // space); otherwise it is the first letter of a real word (e.g. بعد).
  if (lead < frag.start && At(text, lead).IsArabicBaseConsonant() &&
      lead + 1 < text.size() && text[lead + 1] == L' ') {
    const size_t remove_end = lead + 2;
    if (remove_end < frag.start) {
      return RtlWrapOrphanSpan{lead, lead, remove_end};
    }
  }

  if (frag.start == 0) {
    return std::nullopt;
  }

  size_t orphan_idx = frag.start - 1;
  if (text[orphan_idx] == L' ') {
    if (orphan_idx == 0) {
      return std::nullopt;
    }
    orphan_idx -= 1;
  }
  if (!At(text, orphan_idx).IsArabicBaseConsonant()) {
    return std::nullopt;
  }

  size_t probe = orphan_idx;
  while (probe > 0 && text[probe - 1] == L' ') {
    --probe;
  }
  if (probe > 0 && At(text, probe - 1).IsArabicWordLetter()) {
    return std::nullopt;
  }

  // Orphan directly adjacent to the fragment, or separated by one space:
  // remove the orphan plus the intervening space, if any.
  if (orphan_idx + 1 == frag.start || orphan_idx + 2 == frag.start) {
    return RtlWrapOrphanSpan{orphan_idx, orphan_idx, frag.start};
  }

  return std::nullopt;
}

}  // namespace

void NormalizeLamAlefHamzaVisualOrderOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    const CFX_Matrix& display_matrix) {
  if (char_list.size() < 2 || char_list.size() != text_buf.GetLength()) {
    return;
  }
  pdfium::span<wchar_t> text_span = text_buf.GetWideSpan();

  for (size_t i = 0; i + 1 < char_list.size(); ++i) {
    if (!ArabicChar(text_span[i]).IsLam()) {
      continue;
    }
    // Marks anchored to the Lam follow it in the stream; the Alef-Hamza may
    // come after them (e.g. a shadda between the two glyphs).
    size_t alef_idx = i + 1;
    while (alef_idx < text_span.size() &&
           ArabicChar(text_span[alef_idx]).IsCombiningDiacriticChar()) {
      ++alef_idx;
    }
    if (alef_idx >= text_span.size() ||
        !ArabicChar(text_span[alef_idx]).IsAlefHamzaFamily()) {
      continue;
    }
    // Harakat attached to the Alef-Hamza follow it in the stream (relocated by
    // the diacritic anchor pass), so find the end of that block.
    size_t block_end = alef_idx + 1;
    while (block_end < text_span.size() &&
           ArabicChar(text_span[block_end]).IsCombiningDiacriticChar()) {
      ++block_end;
    }
    // Swap when:
    // 1. Alef-Hamza is visually left of Lam (standard ligature paint),
    // 2. Both glyphs share the same decomposed ligature box (|dx| <= kXEpsilon),
    // 3. The ال+أ pattern appears as visual …ل أ ا….
    const float lam_x = DisplayCenterX(char_list[i], display_matrix);
    const float alef_x = DisplayCenterX(char_list[alef_idx], display_matrix);
    const bool alef_left_of_lam = alef_x + kXEpsilon < lam_x;
    const bool same_ligature_box = std::abs(lam_x - alef_x) <= kXEpsilon;
    const bool al_plus_hamza_alef =
        block_end < text_span.size() && text_span[block_end] == L'\u0627';
    if (!alef_left_of_lam && !same_ligature_box && !al_plus_hamza_alef) {
      continue;
    }


    // Rotate [Lam, lam-marks..., Alef-Hamza, alef-marks...] into
    // [Alef-Hamza, alef-marks..., Lam, lam-marks...] so each mark stays
    // attached to the base it was anchored to.
    std::rotate(char_list.begin() + i, char_list.begin() + alef_idx,
                char_list.begin() + block_end);
    std::rotate(text_span.begin() + i, text_span.begin() + alef_idx,
                text_span.begin() + block_end);
    i = block_end - 1;  // Loop increment moves past the normalized block.
  }
}

void NormalizeLamPlainAlefLigatureOrderOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    const CFX_Matrix& display_matrix) {
  if (char_list.size() < 2 || char_list.size() != text_buf.GetLength()) {
    return;
  }

  pdfium::span<wchar_t> text_span = text_buf.GetWideSpan();
  for (size_t i = 0; i + 1 < char_list.size();) {
    if (text_span[i] != L'\u0644' || text_span[i + 1] != L'\u0627' ||
        !HasTiedDisplayBox(char_list[i], char_list[i + 1], display_matrix)) {
      ++i;
      continue;
    }
    // Harakat attached to the plain Alef follow it in the stream.
    size_t block_end = i + 2;
    while (block_end < text_span.size() &&
           ArabicChar(text_span[block_end]).IsCombiningDiacriticChar()) {
      ++block_end;
    }
    // Rotate [Lam, Alef, marks...] into [Alef, marks..., Lam].
    std::rotate(char_list.begin() + i, char_list.begin() + i + 1,
                char_list.begin() + block_end);
    std::rotate(text_span.begin() + i, text_span.begin() + i + 1,
                text_span.begin() + block_end);
    i = block_end;
  }
}

namespace {

bool IsAlefLigaturePartner(wchar_t ch) {
  return ch == L'\u0627' || ch == L'\u0671' ||
         ArabicChar(ch).IsAlefHamzaFamily();
}

size_t EndAfterBaseMarks(pdfium::span<const wchar_t> text, size_t base) {
  size_t end = base + 1;
  while (end < text.size() && ArabicChar(text[end]).IsCombiningDiacriticChar()) {
    ++end;
  }
  return end;
}

}  // namespace

void NormalizeTiedArabicDigraphOrderOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    const CFX_Matrix& display_matrix) {
  if (char_list.size() < 2 || char_list.size() != text_buf.GetLength()) {
    return;
  }
  pdfium::span<wchar_t> text_span = text_buf.GetWideSpan();
  const size_t count = text_span.size();
  for (size_t i = 0; i < count;) {
    if (!ArabicChar(text_span[i]).IsArabicBaseConsonant()) {
      ++i;
      continue;
    }
    struct Group {
      size_t begin;
      size_t end;
    };
    std::vector<Group> groups;
    groups.push_back({i, EndAfterBaseMarks(text_span, i)});
    // A ToUnicode expansion of one glyph repeats that glyph's char code and
    // origin. Distinct letters can share a box after a bad bbox and must
    // stay in the order the RTL emit already expects (LEG-022, مجلة).
    const uint32_t ligature_code = char_list[i].char_code();
    const CFX_PointF ligature_origin = char_list[i].origin();
    while (groups.back().end < count &&
           ArabicChar(text_span[groups.back().end]).IsArabicBaseConsonant() &&
           char_list[groups.back().end].char_code() == ligature_code &&
           fabsf(char_list[groups.back().end].origin().x - ligature_origin.x) <=
               kXEpsilon &&
           fabsf(char_list[groups.back().end].origin().y - ligature_origin.y) <=
               kXEpsilon &&
           HasTiedDisplayBox(char_list[groups.front().begin],
                             char_list[groups.back().end], display_matrix)) {
      const size_t next = groups.back().end;
      groups.push_back({next, EndAfterBaseMarks(text_span, next)});
    }
    const size_t run_end = groups.back().end;
    if (groups.size() < 2) {
      i = run_end;
      continue;
    }
    // Lam-alef normalizers already store a tied alef then lam as visual order.
    const wchar_t first = text_span[groups[0].begin];
    const wchar_t second = text_span[groups[1].begin];
    if (groups.size() == 2 && IsAlefLigaturePartner(first) &&
        ArabicChar(second).IsLam()) {
      i = run_end;
      continue;
    }
    // Sultan encodes a few ligatures in visual order as well as logical order
    // (CID 0x86 is logical meem-jeem, CID 0x97 is visual jeem-meem). The RTL
    // emit is the only reversal those visual entries need; swapping them
    // turns مجلة into جملة. Yeh-meem is the sibling visual entry.
    if (groups.size() == 2 && second == L'\u0645' &&
        (first == L'\u062C' || first == L'\u064A')) {
      i = run_end;
      continue;
    }
    std::vector<CPDF_TextPage::CharInfo> reordered_chars;
    std::vector<wchar_t> reordered_text;
    reordered_chars.reserve(run_end - i);
    reordered_text.reserve(run_end - i);
    for (size_t g = groups.size(); g > 0; --g) {
      for (size_t k = groups[g - 1].begin; k < groups[g - 1].end; ++k) {
        reordered_chars.push_back(char_list[k]);
        reordered_text.push_back(text_span[k]);
      }
    }
    for (size_t k = 0; k < reordered_text.size(); ++k) {
      char_list[i + k] = std::move(reordered_chars[k]);
      text_span[i + k] = reordered_text[k];
    }
    i = run_end;
  }
}

void NormalizeRtlWrapWordFragmentOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf) {
  if (char_list.empty() || char_list.size() != text_buf.GetLength()) {
    return;
  }

  pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  const std::optional<RtlWrapFragmentSpan> frag =
      DetectRtlWrapSuffixFragment(text, char_list);
  if (!frag) {
    return;
  }

  const std::optional<RtlWrapOrphanSpan> orphan =
      FindRtlWrapOrphanConsonant(text, *frag);
  if (!orphan) {
    return;
  }

  if (frag->start < orphan->remove_end) {
    return;
  }

  // LEG-023: a wrapped word's tail and its head sit on different rows. A
  // consonant on the fragment's own row is an ordinary word (for example
  // "... 1996 م" after a date), not an orphan, so leave the line alone.
  if (fabsf(char_list[orphan->orphan_index].origin().y -
            char_list[frag->start].origin().y) <= kWrapRowVerticalGap) {
    return;
  }

  // Line text once the orphan and the fragment are taken out. Its indices
  // match char_list after the same two removals.
  std::vector<wchar_t> rest;
  rest.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    const bool in_orphan = i >= orphan->remove_start && i < orphan->remove_end;
    const bool in_frag = i >= frag->start && i < frag->end;
    if (!in_orphan && !in_frag) {
      rest.push_back(text[i]);
    }
  }
  const pdfium::span<const wchar_t> rest_span(rest);

  // Splice before the year nearest the orphan. The orphan's removal point is
  // its position in the rest of the line. On a tie, the later year wins.
  const size_t orphan_pos = orphan->remove_start;
  bool found_year = false;
  size_t insert_at = 0;
  size_t best_distance = 0;
  for (size_t s = 0; s + 4 <= rest_span.size(); ++s) {
    if (!IsFourDigitYearAt(rest_span, s)) {
      continue;
    }
    const size_t e = s + 4;
    size_t distance = 0;
    if (s >= orphan_pos) {
      distance = s - orphan_pos;
    } else if (e <= orphan_pos) {
      distance = orphan_pos - e;
    }
    if (!found_year || distance <= best_distance) {
      found_year = true;
      best_distance = distance;
      insert_at = s;
    }
  }
  if (!found_year) {
    return;
  }

  // Build the moved word: the orphan goes at the front of the fragment's stream
  // order (stream order is visual, so the word reads correctly once emitted).
  std::vector<CPDF_TextPage::CharInfo> block;
  std::vector<wchar_t> block_text;
  block.reserve(frag->end - frag->start + 1);
  block.push_back(char_list[orphan->orphan_index]);
  block_text.push_back(text[orphan->orphan_index]);
  block.insert(block.end(), char_list.begin() + frag->start,
               char_list.begin() + frag->end);
  block_text.insert(block_text.end(), text.begin() + frag->start,
                    text.begin() + frag->end);

  // Reuse an existing space as the separator between the moved word and year.
  std::optional<CPDF_TextPage::CharInfo> separator;
  for (size_t i = orphan->remove_start; i < orphan->remove_end; ++i) {
    if (text[i] == L' ') {
      separator = char_list[i];
    }
  }

  char_list.erase(char_list.begin() + frag->start,
                  char_list.begin() + frag->end);
  char_list.erase(char_list.begin() + orphan->remove_start,
                  char_list.begin() + orphan->remove_end);

  if (!separator) {
    for (const CPDF_TextPage::CharInfo& info : char_list) {
      if (info.unicode() == L' ') {
        separator = info;
        break;
      }
    }
  }

  // `insertion` and `insertion_text` are built together so char_list and
  // text_buf stay strictly 1:1 (LEG-022). Text is copied from the line itself,
  // not re-derived from CharInfo::unicode(), so U+FFFE markers survive.
  std::vector<CPDF_TextPage::CharInfo> insertion;
  std::vector<wchar_t> insertion_text;
  if (separator && insert_at > 0 && rest_span[insert_at - 1] != L' ') {
    insertion.push_back(*separator);
    insertion_text.push_back(L' ');
  }
  insertion.insert(insertion.end(), block.begin(), block.end());
  insertion_text.insert(insertion_text.end(), block_text.begin(),
                        block_text.end());
  if (separator) {
    insertion.push_back(*separator);
    insertion_text.push_back(L' ');
  }

  char_list.insert(char_list.begin() + insert_at, insertion.begin(),
                   insertion.end());
  rest.insert(rest.begin() + insert_at, insertion_text.begin(),
              insertion_text.end());
  text_buf.Delete(0, text_buf.GetLength());
  for (wchar_t ch : rest) {
    text_buf.AppendChar(ch);
  }

#if PDFIUM_ARABIC_DIACRITIC_TRACE
  LogTracef("RtlWrapNormalize: moved fragment len=%zu before year at idx %zu",
            block.size(), insert_at);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
}

}  // namespace cpdf_textpage_diacritic_anchor
