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
// (0.12 for digit/non-digit pairs, 0.22 otherwise). When both glyphs are
// Arabic letters (and `font_size > 0`) the threshold is at least 0.18 em, so
// stretched/justified lines of short glyphs are not split mid-word (LEG-030).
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

// LEG-015 / LEG-023: True when a text matrix combined with `display_matrix`
// places the glyph baseline closer to vertical than horizontal (|b| > |a| in
// display space, e.g. 90-CW Tm=[0 -s s 0] or 90-CCW Tm=[0 s -s 0] on a
// /Rotate 0 page).
bool IsRotatedInDisplaySpace(const CFX_Matrix& text_matrix,
                             const CFX_Matrix& display_matrix);

// LEG-015 / LEG-023: Returns the display matrix to use when sorting and
// measuring visual gaps along `char_list[range_start, range_end)`. Standard
// horizontal lines (|a| >= |b|) return `display_matrix` unchanged so
// horizontal LEG-007..LEG-030 behavior cannot regress. When non-generated
// glyphs on the line are predominantly rotated +/-90 degrees in display space,
// post-multiplies `display_matrix` by a proper +/-90-degree rotation so the
// line's baseline axis maps onto +X and glyph ascent maps onto -Y (matching
// horizontal display coordinates). Sets `*is_rotated` when provided.
CFX_Matrix ResolveLineDisplayMatrix(
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t range_start,
    size_t range_end,
    const CFX_Matrix& display_matrix,
    bool* is_rotated = nullptr);

// LEG-002: Removes spurious spaces (both explicit stream U+0020 and synthetic
// visual-gap spaces) immediately preceding trailing punctuation (`.`, `،`,
// `:`, `؛`, `؟`, `۔`) on the logical line just emitted into
// `char_list[char_line_start, ...)` and `text_buf[text_line_start, ...)`.
// Preserves opening brackets (`(`, `[`, `{`, `«`, `‹`), intentional
// label/leader patterns (`الولاية : ....`, `الإشـارة : . . . .`, `الاسم : ____`),
// ellipses (`...`), scope operators (`::`), paths/extensions (`./foo`, `.cpp`),
// and split decimals (`2 . 78`). Keeps `char_list` and `text_buf` strictly 1:1
// synchronized (LEG-022).
void StripSpuriousSpaceBeforeTrailingPunctuation(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t char_line_start,
    size_t text_line_start);

// LEG-054 / LEG-049 / LEG-062: drop form-fill leaders and page-banner pipes,
// keep hyphenated clause numbers in logical order, pair parentheses around a
// Latin token, and separate English words and punctuation that the PDF drew
// without a space. Idempotent. An empty result means the line is decorative.
WideString NormalizeExtractedLineText(const WideString& line);

// Mirrored reference parentheses, including a rotated form title such as
// ")١/أ(". Same rewrite NormalizeExtractedLineText applies to a prose line.
WideString RepairExtractedParentheses(const WideString& line);

// Same transform, rewriting the just-emitted line so `char_list` and
// `text_buf` stay 1:1. No-op when the containers disagree.
void ApplyExtractedLineNormalization(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t char_line_start,
    size_t text_line_start);

}  // namespace cpdf_textpage_bidi_order

#endif  // CORE_FPDFTEXT_CPDF_TEXTPAGE_BIDI_ORDER_H_
