// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_CPDF_TEXTPAGE_DIACRITIC_ANCHOR_H_
#define CORE_FPDFTEXT_CPDF_TEXTPAGE_DIACRITIC_ANCHOR_H_

#include <stddef.h>

#include <algorithm>
#include <deque>
#include <math.h>
#include <vector>

#include "core/fpdftext/cpdf_textpage.h"
#include "core/fpdftext/cpdf_textpage_arabic_char.h"
#include "core/fxcrt/fx_coordinates.h"
#include "core/fxcrt/span.h"
#include "core/fxcrt/widetext_buffer.h"

class CPDF_TextObject;

namespace cpdf_textpage_diacritic_anchor {

constexpr float kXEpsilon = 0.01f;
constexpr float kVerticalEpsilon = 0.5f;
constexpr float kMicroWindowEpsilon = 3.5f;
constexpr float kBaselineEpsilon = 2.0f;
// Level 2 (micro window) only considers bases within this many stream indices.
constexpr size_t kMaxMicroIndexGap = 4;

bool IsArabicDiacritic(wchar_t ch);
bool IsCombiningDiacritic(wchar_t cp);
bool IsArabicBaseConsonant(wchar_t ch);
bool IsArabicWordLetter(wchar_t ch);
bool IsCombiningDiacriticChar(wchar_t cp);

float GetCharCenterX(const CPDF_TextPage::CharInfo& char_info);
size_t EndAfterTrailingDiacriticsAndSpaces(pdfium::span<const wchar_t> text);
size_t CountTrailingArabicLetters(pdfium::span<const wchar_t> text);

struct ArabicLayoutContext {
  ArabicLayoutContext(wchar_t incoming,
                      const CPDF_TextObject* incoming_object,
                      const CPDF_TextObject* prev_object,
                      const CFX_PointF& incoming_pos_in_prev_space,
                      const CFX_PointF& incoming_display_origin,
                      const CPDF_TextPage::CharInfo* last_temp_char,
                      wchar_t last_temp_char_code,
                      pdfium::span<const wchar_t> temp_line,
                      const std::deque<CPDF_TextPage::CharInfo>& temp_chars,
                      const CFX_Matrix& display_matrix,
                      bool table_boundary = false,
                      const CFX_Matrix& prev_form_matrix = CFX_Matrix(),
                      const CFX_Matrix& incoming_form_matrix = CFX_Matrix());

  const cpdf_textpage_arabic_char::ArabicChar& incoming() const {
    return incoming_char_;
  }
  const cpdf_textpage_arabic_char::ArabicChar& lastChar() const {
    return last_char_;
  }

  const CPDF_TextObject* incoming_object;
  const CPDF_TextObject* prev_object;
  const CFX_PointF& incoming_pos_in_prev_space;
  const CFX_PointF& incoming_display_origin;
  const CPDF_TextPage::CharInfo* last_temp_char;
  pdfium::span<const wchar_t> temp_line;
  const std::deque<CPDF_TextPage::CharInfo>& temp_chars;
  const CFX_Matrix& display_matrix;
  // LEG-004: true when the previous and incoming text objects are separated by
  // a table-frame boundary (one inside a bordered table, the other outside, or
  // in different tables). Line breaks must never be suppressed across it.
  bool table_boundary;
  // LEG-020: Form XObject matrices mapping `prev_object` and `incoming_object`
  // rects into page space (identity for direct page-level text objects).
  CFX_Matrix prev_form_matrix;
  CFX_Matrix incoming_form_matrix;

  bool HasLastTempArabicWordLetter() const {
    return last_temp_char && last_char_.IsArabicWordLetter();
  }

  bool HasRtlWrapEligibleTail() const {
    if (!last_temp_char) {
      return false;
    }
    if (last_char_.IsArabicWordLetter()) {
      return true;
    }
    size_t tail_len = 0;
    size_t tail_end = 0;
    if (!HasValidWrapTailLength(&tail_len, &tail_end)) {
      return false;
    }
    return tail_len > 0 &&
           cpdf_textpage_arabic_char::ArabicChar(temp_line[tail_end - 1])
               .IsArabicWordLetter();
  }

  bool IsValid() const {
    return last_temp_char && incoming_object && prev_object;
  }

  float GetLastTempCharOriginY() const {
    return last_temp_char ? last_temp_char->origin().y : 0.0f;
  }

  float GetIncomingPosInPrevSpaceY() const {
    return incoming_pos_in_prev_space.y;
  }

  bool IsVerticalDriftExceeded(float baseline_epsilon) const {
    if (!last_temp_char) {
      return true;
    }
    const float dy =
        fabsf(GetIncomingPosInPrevSpaceY() - GetLastTempCharOriginY());
    return dy > std::max(baseline_epsilon, 16.0f);
  }

  bool IsHorizontalDistanceWithinThreshold(float micro_window_epsilon) const {
    if (!last_temp_char) {
      return false;
    }
    const float last_x = GetCharCenterX(*last_temp_char);
    const float dx = fabsf(incoming_pos_in_prev_space.x - last_x);
    const float max_dx = std::max(20.0f, micro_window_epsilon * 6.0f);
    return dx <= max_dx;
  }

  bool HasValidWrapTailLength(size_t* out_tail_len, size_t* out_tail_end) const;

  const CPDF_TextPage::CharInfo* ResolveTailCharInfo(size_t letter_index) const;

 private:
  cpdf_textpage_arabic_char::ArabicChar incoming_char_;
  cpdf_textpage_arabic_char::ArabicChar last_char_;
};

bool ShouldKeepDiacriticOnLine(const ArabicLayoutContext& context);

bool ShouldSuppressLineBreakForArabicContinuation(
    const ArabicLayoutContext& context);

bool ShouldSuppressLineBreakForArabicRtlWrap(
    const ArabicLayoutContext& context);

bool ShouldSuppressLineBreakForArabicLineBreak(
    const ArabicLayoutContext& context);

struct DiacriticAnchorOptions {
  static constexpr size_t kNoCarriedOrphan = static_cast<size_t>(-1);
  size_t carried_orphan_index = kNoCarriedOrphan;
  float carried_orphan_display_y = 0.f;
};

void AnchorDiacriticsOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    const CFX_Matrix& display_matrix,
    const DiacriticAnchorOptions& options = DiacriticAnchorOptions());

void NormalizeRtlWrapWordFragmentOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf);

// Swap adjacent Lam + Alef-with-Hamza/Madda/Hamza-below (U+0644 then
// U+0622/U+0623/U+0625) when Alef-Hamza is geometrically left of Lam, or
// when the pair is followed by plain Alef (visual …ل أ ا… from ال+أ).
// Leaves إلى (…ل إ… without trailing ا) and Lam + plain Alef alone.
void NormalizeLamAlefHamzaVisualOrderOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    const CFX_Matrix& display_matrix);

// Swap adjacent Lam + plain Alef (U+0644 then U+0627) when both glyphs have
// the same display X extent, i.e. they are one Lam-Alef ligature glyph whose
// stream order is logical (ل ا) while the visual order is ا ل. Harakat
// attached to the Alef move with it. Pairs with distinct X boxes (e.g. the
// article ال, whose Alef precedes its Lam in logical order) are left alone.
void NormalizeLamPlainAlefLigatureOrderOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    const CFX_Matrix& display_matrix);

// LEG-051: a ToUnicode ligature expands to two or more logical Arabic bases
// that share one display box. Visual X-sort keeps that logical order (equal
// centers), and the RTL emit then transposes the pair (`المادة` → `املادة`).
// Reverse every such tied run into visual order so the emit restores logical
// order, and keep every scalar (a trailing letter is reordered, not dropped).
// A tied alef + lam is already the lam-alef visual order and is left alone.
void NormalizeTiedArabicDigraphOrderOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    const CFX_Matrix& display_matrix);

void AppendIndexAwareRtlEmitOrder(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t seg_start,
    size_t seg_count,
    std::vector<size_t>& emit_order);

struct CompositeToken {
  size_t start = 0;
  size_t count = 0;
};

// One character of a line in logical emission order. `rtl` selects
// AddCharInfoByRLDirection (true) or AddCharInfoByLRDirection (false).
struct EmitStep {
  size_t index = 0;
  bool rtl = false;
};

// A visual gap starts a new BiDi isolate (LEG-015) only when it is wider than
// both this multiple of the line's median glyph-center gap and
// kGapIsolateMinAbsolute. The absolute floor keeps a justified word space,
// which can be several times the median letter gap, in the same isolate.
inline constexpr float kGapIsolateMedianRatio = 3.0f;
inline constexpr float kGapIsolateMinAbsolute = 40.0f;

// Plans the logical emission order of a visual-LTR line. BiDi segmentation
// runs on base letters only (anchored kPiece marks travel with their base),
// because Arabic marks are NSM and would otherwise form their own segments
// and be emitted before their base. If `text` and `char_list` are out of
// sync, the raw line is segmented instead. A gap wider than
// `kGapIsolateMedianRatio` times the median glyph-center gap and
// `kGapIsolateMinAbsolute` is segmented on its own, so a cell does not lend
// its direction to the next cell. A gap between ASCII digits does not.
std::vector<EmitStep> BuildLineEmitPlan(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    bool rtl_context);

std::vector<CompositeToken> BuildCompositeTokens(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t range_start,
    size_t range_end);

std::vector<size_t> BuildTokenAwareEmitOrder(
    pdfium::span<const wchar_t> text,
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t range_start,
    size_t range_end,
    bool rtl_page);

void ReorderRangeByTokenAwareBidi(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t range_start,
    size_t range_end,
    bool rtl_page);

bool IsAtomicDiacriticComposite(pdfium::span<const wchar_t> text,
                                size_t cluster_start,
                                size_t cluster_end);
bool ValidateSync(const pdfium::span<const wchar_t>& text, const std::deque<CPDF_TextPage::CharInfo>& chars);
}  // namespace cpdf_textpage_diacritic_anchor

#endif  // CORE_FPDFTEXT_CPDF_TEXTPAGE_DIACRITIC_ANCHOR_H_
