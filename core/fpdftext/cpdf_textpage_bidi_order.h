// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_CPDF_TEXTPAGE_BIDI_ORDER_H_
#define CORE_FPDFTEXT_CPDF_TEXTPAGE_BIDI_ORDER_H_

#include <stddef.h>

#include <deque>
#include <vector>

#include "core/fpdftext/cpdf_textpage.h"
#include "core/fxcrt/fx_coordinates.h"
#include "core/fxcrt/span.h"
#include "core/fxcrt/widetext_buffer.h"

namespace cpdf_textpage_bidi_order {

void ReorderNumericClustersOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t range_start,
    size_t& range_end,
    const CFX_Matrix& display_matrix,
    bool rtl_line);

void FixMirroredTextSegmentOrder(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t range_start,
    size_t range_end,
    const CFX_Matrix& display_matrix,
    bool rtl_line);

bool IsAtomicDigitCluster(pdfium::span<const wchar_t> text,
                          size_t cluster_start,
                          size_t cluster_end);

// True for sentence/closing/opening punctuation and brackets, Latin and
// Arabic (. , ; : ! ? ) ] » ( [ « and U+060C, U+061B, U+061F, U+06D4).
bool IsGapPunctuation(wchar_t ch);

// Decides whether the visual gap between two adjacent glyphs (visual left =
// `prev`, visual right = `curr`) is wide enough to synthesize a U+0020.
// Boxes are glyph ink boxes, so `gap` includes side bearings. For pairs that
// involve punctuation the gap must exceed 0.25 em (`font_size`); otherwise
// short glyphs make the glyph-height rule fire on bearings alone (LEG-002).
// Other pairs, or `font_size <= 0`, use `gap > line_height * factor`
// (0.12 for digit/non-digit pairs, 0.22 otherwise).
bool ShouldInsertVisualGapSpace(wchar_t prev,
                                wchar_t curr,
                                float gap,
                                float line_height,
                                float font_size);

// Like `ShouldInsertVisualGapSpace`, for the re-injection pass in
// `SortTempLineByVisualX`. Digit->digit and Lam->Alef pairs are normally
// treated as one word or number (their ink boxes can be far apart because of
// side bearings, e.g. around a "1"), so they get no space. When
// `stream_space_between` is true, a space (real, or generated between text
// objects) sat between the two glyphs in the content stream, so the pair is a
// real boundary and the normal gap rule applies (LEG-007). Digit pairs at
// least 1 em apart (`font_size > 0`) stay joined: they are digits of one
// number split into far-apart objects, not a word gap.
bool ShouldInsertVisualGapSpaceForPair(wchar_t prev,
                                       wchar_t curr,
                                       float gap,
                                       float line_height,
                                       float font_size,
                                       bool stream_space_between);

// LEG-012: a hyphenated word break keeps the two source lines in one temp
// line (the hyphen becomes U+FFFE and the next object continues the word).
// `SortTempLineByVisualX` sorts by X, so glyphs of the two baselines would
// interleave. Returns true when the glyph after a hyphen join sits on another
// baseline than the join marker: display Y differs by more than half an em
// (`font_size`, or `fallback_height` when the font size is unknown). Such a
// glyph starts a new sort segment that stays after the previous one.
bool IsBaselineBreakAfterHyphenJoin(float marker_y,
                                    float next_y,
                                    float font_size,
                                    float fallback_height);

// One real glyph of a temp line, in content-stream order, as seen by
// `OrderGlyphsBySegmentThenX` (display space).
struct SortGlyph {
  float x = 0.0f;       // Sort key: ink-box centre X.
  float y = 0.0f;       // Baseline (origin) Y.
  float font_size = 0.0f;
  float height = 0.0f;  // Ink-box height, the fallback for `font_size`.
  bool hyphen_join_marker = false;  // The U+FFFE left by a hyphenated join.
};

// LEG-012: orders the glyphs of one temp line by visual X, but only within
// baseline segments. A new segment starts at the glyph after a hyphen join
// marker when `IsBaselineBreakAfterHyphenJoin` says it is on another
// baseline; segments keep their stream order. Returns the permutation of
// positions in `glyphs`; `segment_of_position` (optional) receives the segment
// id of each position (not of each output slot).
std::vector<size_t> OrderGlyphsBySegmentThenX(
    const std::vector<SortGlyph>& glyphs,
    std::vector<size_t>* segment_of_position);

bool HasArabicInRange(const std::deque<CPDF_TextPage::CharInfo>& char_list,
                      size_t range_start,
                      size_t range_end);

}  // namespace cpdf_textpage_bidi_order

#endif  // CORE_FPDFTEXT_CPDF_TEXTPAGE_BIDI_ORDER_H_
