// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_bidi_order.h"

#include "core/fpdftext/cpdf_textpage_digit_trace.h"

#include <math.h>

#include <cstdio>
#include <string>

#include <algorithm>
#include <deque>
#include <numeric>
#include <vector>

#include "core/fpdfapi/page/cpdf_textobject.h"
#include "core/fpdftext/cpdf_textpage_arabic_char.h"
#include "core/fxcrt/check.h"
#include "core/fxcrt/fx_bidi.h"
#include "core/fxcrt/fx_unicode.h"
#include "core/fxcrt/span.h"

namespace cpdf_textpage_bidi_order {
namespace {

constexpr float kXEpsilon = 0.01f;
constexpr float kYEpsilon = 2.0f;
constexpr float kDefaultGapThreshold = 50.0f;
// Digit pairs this far apart (in em) are split digit objects, not a boundary.
constexpr float kMaxDigitStreamSpaceGapEm = 1.0f;

bool IsBidiDigit(wchar_t wch) {
  FX_BIDICLASS bidi_class = pdfium::unicode::GetBidiClass(wch);
  return bidi_class == FX_BIDICLASS::kEN || bidi_class == FX_BIDICLASS::kAN;
}

bool IsArabicLetter(wchar_t wch) {
  FX_BIDICLASS bidi_class = pdfium::unicode::GetBidiClass(wch);
  return bidi_class == FX_BIDICLASS::kAL || bidi_class == FX_BIDICLASS::kR;
}

bool IsNumberSeparator(wchar_t wch) {
  return wch == L'/' || wch == L'-' || wch == L'.' || wch == L':' ||
         wch == 0x202f;
}

float GetCharSortX(const CPDF_TextPage::CharInfo& char_info) {
  const CFX_FloatRect& box = char_info.char_box();
  if (!box.IsEmpty() && fabsf(box.right - box.left) > kXEpsilon) {
    return (box.left + box.right) / 2.0f;
  }
  if (char_info.text_object()) {
    return char_info.text_object()->GetPos().x;
  }
  return char_info.origin().x;
}

float GetCharSortY(const CPDF_TextPage::CharInfo& char_info) {
  const CFX_FloatRect& box = char_info.char_box();
  if (!box.IsEmpty() && fabsf(box.top - box.bottom) > kYEpsilon) {
    return (box.top + box.bottom) / 2.0f;
  }
  return char_info.origin().y;
}

bool IsSameBaseline(const CPDF_TextPage::CharInfo& a,
                    const CPDF_TextPage::CharInfo& b) {
  return fabsf(GetCharSortY(a) - GetCharSortY(b)) <= kYEpsilon;
}

bool IsNonDecreasingSortX(const std::deque<CPDF_TextPage::CharInfo>& char_list,
                          const std::vector<size_t>& indices) {
  for (size_t i = 1; i < indices.size(); ++i) {
    if (GetCharSortX(char_list[indices[i]]) + kXEpsilon <
        GetCharSortX(char_list[indices[i - 1]])) {
      return false;
    }
  }
  return true;
}

float ComputeGapThreshold(
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t cluster_start,
    size_t cluster_end) {
  float total_width = 0.0f;
  size_t count = 0;
  for (size_t i = cluster_start; i < cluster_end; ++i) {
    if (!IsBidiDigit(char_list[i].unicode())) {
      continue;
    }
    const CFX_FloatRect& box = char_list[i].char_box();
    const float width = fabsf(box.right - box.left);
    total_width += width > kXEpsilon ? width : 10.0f;
    ++count;
  }
  if (count == 0) {
    return kDefaultGapThreshold;
  }
  return std::max((total_width / count) * 2.5f, kDefaultGapThreshold);
}

void ReverseTempRange(std::deque<CPDF_TextPage::CharInfo>& char_list,
                      WideTextBuffer& text_buf,
                      size_t start,
                      size_t end) {
  if (end - start <= 1) {
    return;
  }

  for (size_t i = 0; i < (end - start) / 2; ++i) {
    std::swap(char_list[start + i], char_list[end - 1 - i]);
  }

  pdfium::span<wchar_t> text_span = text_buf.GetWideSpan();
  if (start < text_span.size() && end <= text_span.size()) {
    std::reverse(text_span.begin() + start, text_span.begin() + end);
  }
}

void RemoveInterDigitSpacesInCluster(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t cluster_start,
    size_t& cluster_end) {
  while (cluster_start + 2 < cluster_end) {
    pdfium::span<wchar_t> text_span = text_buf.GetWideSpan();
    bool removed = false;
    for (size_t i = cluster_start + 1; i + 1 < cluster_end; ++i) {
      if (text_span[i] != L' ') {
        continue;
      }
      if (!IsBidiDigit(text_span[i - 1]) || !IsBidiDigit(text_span[i + 1])) {
        continue;
      }
      char_list.erase(char_list.begin() + i);
      text_buf.Delete(i, 1);
      --cluster_end;
      removed = true;
      break;
    }
    if (!removed) {
      break;
    }
  }
}

bool ClusterHasInterDigitSpace(pdfium::span<const wchar_t> text_span,
                               size_t cluster_start,
                               size_t cluster_end) {
  for (size_t i = cluster_start + 1; i + 1 < cluster_end; ++i) {
    if (text_span[i] == L' ' && IsBidiDigit(text_span[i - 1]) &&
        IsBidiDigit(text_span[i + 1])) {
      return true;
    }
  }
  return false;
}

bool ClusterHasSplitTextObjects(
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t cluster_start,
    size_t cluster_end) {
  const CPDF_TextObject* first_object = nullptr;
  for (size_t i = cluster_start; i < cluster_end; ++i) {
    if (!IsBidiDigit(char_list[i].unicode())) {
      continue;
    }
    if (!first_object) {
      first_object = char_list[i].text_object();
      continue;
    }
    if (char_list[i].text_object() != first_object) {
      return true;
    }
  }
  return false;
}

bool ShouldReorderClusterAtLineLevel(
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t cluster_start,
    size_t cluster_end) {
  pdfium::span<const wchar_t> text_span = text_buf.GetWideSpan();
  if (ClusterHasInterDigitSpace(text_span, cluster_start, cluster_end)) {
    return true;
  }
  if (ClusterHasSplitTextObjects(char_list, cluster_start, cluster_end)) {
    return true;
  }
  return cluster_start > 0 && text_span[cluster_start - 1] == L' ';
}

bool AllDigitXEqual(const std::deque<CPDF_TextPage::CharInfo>& char_list,
                    const std::vector<size_t>& digit_indices) {
  if (digit_indices.size() <= 1) {
    return true;
  }
  const float first_x = GetCharSortX(char_list[digit_indices.front()]);
  for (size_t idx : digit_indices) {
    if (fabsf(GetCharSortX(char_list[idx]) - first_x) > kXEpsilon) {
      return false;
    }
  }
  return true;
}

#if PDFIUM_RTL_DIGIT_TRACE
std::string BuildDigitStream(
    pdfium::span<const wchar_t> text_span,
    const std::vector<size_t>& digit_indices) {
  std::string stream;
  for (size_t idx : digit_indices) {
    const wchar_t ch = text_span[idx];
    if (ch >= L'0' && ch <= L'9') {
      stream.push_back(static_cast<char>(ch));
    }
  }
  return stream;
}

void LogSpatialClusterGeometrics(
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    const std::vector<size_t>& digit_indices,
    bool is_degenerate) {
  fprintf(stdout,
          "[SPATIAL_CLUSTER] Geometrics: Equal-X Delta Check (Is Degenerate? "
          "%s) | SortX Array: [",
          is_degenerate ? "True" : "False");
  for (size_t i = 0; i < digit_indices.size(); ++i) {
    if (i > 0) {
      fprintf(stdout, ", ");
    }
    fprintf(stdout, "%.2f", GetCharSortX(char_list[digit_indices[i]]));
  }
  fprintf(stdout, "]\n");
  fflush(stdout);
}

void LogSpatialClusterLine(const char* label, const std::string& cluster) {
  fprintf(stdout, "[SPATIAL_CLUSTER] %s: \"%s\"\n", label, cluster.c_str());
  fflush(stdout);
}
#endif  // PDFIUM_RTL_DIGIT_TRACE

void SortDigitsWithinCluster(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t cluster_start,
    size_t& cluster_end,
    const CFX_Matrix& display_matrix,
    bool rtl_context) {
  std::vector<size_t> digit_indices;
  digit_indices.reserve(cluster_end - cluster_start);
  for (size_t i = cluster_start; i < cluster_end; ++i) {
    if (IsBidiDigit(char_list[i].unicode())) {
      digit_indices.push_back(i);
    }
  }
  if (digit_indices.size() <= 1) {
    return;
  }

  pdfium::span<wchar_t> text_span = text_buf.GetWideSpan();

#if PDFIUM_RTL_DIGIT_TRACE
  const std::string raw_stream =
      BuildDigitStream(text_span, digit_indices);
  LogSpatialClusterLine("Raw Cluster Stream", raw_stream);
#endif  // PDFIUM_RTL_DIGIT_TRACE

  bool weak_only_between = true;
  for (size_t i = cluster_start; i < cluster_end; ++i) {
    const wchar_t ch = text_span[i];
    if (IsBidiDigit(ch) || ch == L' ' || IsNumberSeparator(ch)) {
      continue;
    }
    weak_only_between = false;
    break;
  }

  bool has_separator = false;
  if (weak_only_between) {
    for (size_t i = cluster_start; i < cluster_end; ++i) {
      if (IsNumberSeparator(text_span[i])) {
        has_separator = true;
        break;
      }
    }
  }

  if (rtl_context && weak_only_between && has_separator) {
    // Separator clusters (dates like 02/02/2020) are atomic: the stream
    // already carries logical component order, so emit forward untouched.
    // X-sorting sub-runs here mirrors components painted right-to-left.
#if PDFIUM_RTL_DIGIT_TRACE
    LogSpatialClusterLine("Final Emitted Cluster String (atomic separator)",
                          raw_stream);
#endif  // PDFIUM_RTL_DIGIT_TRACE
    return;
  }

  auto compare = [&](size_t a, size_t b) {
    const float xa = GetCharSortX(char_list[a]);
    const float xb = GetCharSortX(char_list[b]);
    if (fabsf(xa - xb) > kXEpsilon) {
      return xa < xb;
    }
    return char_list[a].origin().y < char_list[b].origin().y;
  };

  std::vector<size_t> sorted = digit_indices;
  std::stable_sort(sorted.begin(), sorted.end(), compare);

  std::vector<CPDF_TextPage::CharInfo> sorted_infos;
  std::vector<wchar_t> sorted_chars;
  sorted_infos.reserve(sorted.size());
  sorted_chars.reserve(sorted.size());
  for (size_t idx : sorted) {
    sorted_infos.push_back(char_list[idx]);
    sorted_chars.push_back(text_span[idx]);
  }

  if (rtl_context && weak_only_between && !has_separator) {
    const bool all_x_equal = AllDigitXEqual(char_list, digit_indices);
#if PDFIUM_RTL_DIGIT_TRACE
    LogSpatialClusterGeometrics(char_list, digit_indices, all_x_equal);
#endif  // PDFIUM_RTL_DIGIT_TRACE
    if (all_x_equal) {
      std::reverse(sorted_chars.begin(), sorted_chars.end());
      std::reverse(sorted_infos.begin(), sorted_infos.end());
    }
  } else if (sorted == digit_indices) {
#if PDFIUM_RTL_DIGIT_TRACE
    LogSpatialClusterGeometrics(char_list, digit_indices,
                                AllDigitXEqual(char_list, digit_indices));
    LogSpatialClusterLine("Final Emitted Cluster String", raw_stream);
#endif  // PDFIUM_RTL_DIGIT_TRACE
    return;
  } else {
#if PDFIUM_RTL_DIGIT_TRACE
    LogSpatialClusterGeometrics(
        char_list, digit_indices,
        AllDigitXEqual(char_list, digit_indices));
#endif  // PDFIUM_RTL_DIGIT_TRACE
  }

  for (size_t k = 0; k < digit_indices.size(); ++k) {
    const size_t pos = digit_indices[k];
    char_list[pos] = sorted_infos[k];
    char_list[pos].set_unicode(sorted_chars[k]);
    text_span[pos] = sorted_chars[k];
  }

#if PDFIUM_RTL_DIGIT_TRACE
  LogSpatialClusterLine("Final Emitted Cluster String",
                        BuildDigitStream(text_span, digit_indices));
#endif  // PDFIUM_RTL_DIGIT_TRACE

  if (weak_only_between && !has_separator) {
    RemoveInterDigitSpacesInCluster(char_list, text_buf, cluster_start,
                                    cluster_end);
  }
}

bool HasNonDigitSeparatorBetween(pdfium::span<const wchar_t> text_span,
                                 size_t start,
                                 size_t end) {
  for (size_t i = start + 1; i < end; ++i) {
    const wchar_t ch = text_span[i];
    if (ch == L' ' || IsNumberSeparator(ch)) {
      continue;
    }
    if (!IsBidiDigit(ch)) {
      return true;
    }
  }
  return false;
}

bool ShouldSplitClusterAtDigit(
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t last_digit,
    size_t next_digit,
    size_t cluster_start) {
  pdfium::span<const wchar_t> text_span = text_buf.GetWideSpan();
  if (!HasNonDigitSeparatorBetween(text_span, last_digit, next_digit)) {
    return false;
  }
  const float gap =
      fabsf(GetCharSortX(char_list[next_digit]) -
            GetCharSortX(char_list[last_digit]));
  return gap > ComputeGapThreshold(char_list, cluster_start, last_digit + 1);
}

size_t ExtendNumericClusterEnd(
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t cluster_start,
    size_t range_end,
    const CFX_Matrix& display_matrix) {
  pdfium::span<wchar_t> text_span = text_buf.GetWideSpan();
  size_t end = cluster_start + 1;
  size_t last_digit = cluster_start;
  bool has_digit = IsBidiDigit(text_span[cluster_start]);

  while (end < range_end) {
    const wchar_t ch = text_span[end];
    if (IsBidiDigit(ch)) {
      if (has_digit &&
          ShouldSplitClusterAtDigit(char_list, text_buf, last_digit, end,
                                    cluster_start)) {
        break;
      }
      last_digit = end;
      has_digit = true;
      ++end;
      continue;
    }

    if (IsNumberSeparator(ch)) {
      bool has_following_digit = false;
      for (size_t j = end + 1; j < range_end; ++j) {
        const wchar_t next = text_span[j];
        if (next == L' ') {
          continue;
        }
        has_following_digit = IsBidiDigit(next);
        break;
      }
      if (has_digit && has_following_digit) {
        ++end;
        continue;
      }
      break;
    }

    if (ch == L' ') {
      if (!has_digit || end + 1 >= range_end) {
        break;
      }
      const size_t next_idx = end + 1;
      if (!IsBidiDigit(text_span[next_idx])) {
        break;
      }
      if (ShouldSplitClusterAtDigit(char_list, text_buf, last_digit, next_idx,
                                    cluster_start)) {
        break;
      }
      ++end;
      continue;
    }

    break;
  }

  return end;
}

void SortNumericRunByDisplayPosition(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t start,
    size_t& end,
    const CFX_Matrix& display_matrix,
    bool rtl_context) {
  SortDigitsWithinCluster(char_list, text_buf, start, end, display_matrix,
                          rtl_context);
}

}  // namespace

bool HasArabicInRange(const std::deque<CPDF_TextPage::CharInfo>& char_list,
                      size_t range_start,
                      size_t range_end) {
  for (size_t i = range_start; i < range_end && i < char_list.size(); ++i) {
    if (IsArabicLetter(char_list[i].unicode())) {
      return true;
    }
  }
  return false;
}

void ReorderNumericClustersOnLine(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t range_start,
    size_t& range_end,
    const CFX_Matrix& display_matrix,
    bool rtl_line) {
  if (range_start >= range_end) {
    return;
  }

  const bool arabic_on_line = HasArabicInRange(char_list, range_start, range_end);
  const bool rtl_context = rtl_line || arabic_on_line;

  pdfium::span<wchar_t> text_span = text_buf.GetWideSpan();
  size_t i = range_start;
  while (i < range_end) {
    if (!IsBidiDigit(text_span[i])) {
      ++i;
      continue;
    }

    const size_t cluster_start = i;
    size_t cluster_end =
        ExtendNumericClusterEnd(char_list, text_buf, cluster_start, range_end,
                                display_matrix);
    const size_t cluster_end_before = cluster_end;
    if (rtl_context) {
      SortDigitsWithinCluster(char_list, text_buf, cluster_start, cluster_end,
                              display_matrix, rtl_context);
      range_end -= cluster_end_before - cluster_end;
    }
    i = cluster_end;
  }
}

bool IsAtomicDigitCluster(pdfium::span<const wchar_t> text,
                          size_t cluster_start,
                          size_t cluster_end) {
  if (cluster_start >= cluster_end || cluster_end > text.size()) {
    return false;
  }
  bool has_digit = false;
  for (size_t i = cluster_start; i < cluster_end; ++i) {
    const wchar_t ch = text[i];
    FX_BIDICLASS bidi_class = pdfium::unicode::GetBidiClass(ch);
    if (bidi_class == FX_BIDICLASS::kEN || bidi_class == FX_BIDICLASS::kAN) {
      has_digit = true;
      continue;
    }
    if (ch == L' ' || ch == L'/' || ch == L'-' || ch == L'.' || ch == L':' ||
        ch == 0x202f) {
      continue;
    }
    return false;
  }
  return has_digit;
}

void FixMirroredTextSegmentOrder(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t range_start,
    size_t range_end,
    const CFX_Matrix& display_matrix,
    bool rtl_line) {
  if (range_start >= range_end) {
    return;
  }

  const bool arabic_on_line =
      HasArabicInRange(char_list, range_start, range_end);
  const bool rtl_context = rtl_line || arabic_on_line;

  pdfium::span<const wchar_t> text_span = text_buf.GetWideSpan();
  CFX_BidiChar bidi;
  std::vector<CFX_BidiChar::Segment> segments;
  for (size_t i = range_start; i < range_end; ++i) {
    if (bidi.AppendChar(text_span[i])) {
      segments.push_back(bidi.GetSegmentInfo());
    }
  }
  if (bidi.EndChar()) {
    segments.push_back(bidi.GetSegmentInfo());
  }

  for (const CFX_BidiChar::Segment& segment : segments) {
    if (segment.direction != CFX_BidiChar::Direction::kLeftWeak) {
      continue;
    }
    const size_t seg_start = range_start + segment.start;
    size_t seg_end = seg_start + segment.count;
    if (seg_end > range_end) {
      continue;
    }
    SortNumericRunByDisplayPosition(char_list, text_buf, seg_start, seg_end,
                                    display_matrix, rtl_context);
  }
}

bool IsGapPunctuation(wchar_t ch) {
  switch (ch) {
    case L'.':
    case L',':
    case L';':
    case L':':
    case L'!':
    case L'?':
    case L')':
    case L']':
    case L'(':
    case L'[':
    case 0x00AB:  // «
    case 0x00BB:  // »
    case 0x060C:  // Arabic comma
    case 0x061B:  // Arabic semicolon
    case 0x061F:  // Arabic question mark
    case 0x06D4:  // Arabic full stop
      return true;
    default:
      return false;
  }
}

bool ShouldInsertVisualGapSpace(wchar_t prev,
                                wchar_t curr,
                                float gap,
                                float line_height,
                                float font_size) {
  if (font_size > 0.0f && (IsGapPunctuation(prev) || IsGapPunctuation(curr))) {
    return gap > 0.25f * font_size;
  }
  auto is_digit = [](wchar_t c) {
    return (c >= L'0' && c <= L'9') || (c >= 0x0660 && c <= 0x0669);
  };
  const float factor = (is_digit(prev) != is_digit(curr)) ? 0.12f : 0.22f;
  return line_height > 0.0f && gap > line_height * factor;
}

bool ShouldInsertVisualGapSpaceForPair(wchar_t prev,
                                       wchar_t curr,
                                       float gap,
                                       float line_height,
                                       float font_size,
                                       bool stream_space_between) {
  auto is_digit = [](wchar_t c) {
    return (c >= L'0' && c <= L'9') || (c >= 0x0660 && c <= 0x0669);
  };
  const cpdf_textpage_arabic_char::ArabicChar curr_char(curr);
  const bool is_digit_pair = is_digit(prev) && is_digit(curr);
  const bool is_lam_alef_pair =
      cpdf_textpage_arabic_char::ArabicChar(prev).IsLam() &&
      (curr == 0x0627 || curr_char.IsAlefHamzaFamily());
  // Glyph ink boxes of mid-word Lam->Alef pairs and of digits next to a "1"
  // (large side bearing) can be farther apart than the gap threshold, so
  // those pairs are joined unless the stream carried a space between them.
  if ((is_digit_pair || is_lam_alef_pair) && !stream_space_between) {
    return false;
  }
  // Digits of one number split into separate objects can sit far apart on
  // the page (arabic_digits_split_objects.pdf: 1.26 em between digits), and
  // PDFium puts a generated space between such objects as well. A gap of at
  // least one em is a layout artefact, not a word space (real boundaries in
  // bct2.pdf are 0.33-0.47 em), so those digits stay joined.
  if (is_digit_pair && font_size > 0.0f &&
      gap >= kMaxDigitStreamSpaceGapEm * font_size) {
    return false;
  }
  return ShouldInsertVisualGapSpace(prev, curr, gap, line_height, font_size);
}

bool IsBaselineBreakAfterHyphenJoin(float marker_y,
                                    float next_y,
                                    float font_size,
                                    float fallback_height) {
  const float reference = font_size > 0.0f ? font_size : fallback_height;
  const float dy = fabsf(next_y - marker_y);
  if (reference <= 0.0f) {
    return dy > 1.0f;
  }
  return dy > 0.5f * reference;
}

std::vector<size_t> OrderGlyphsBySegmentThenX(
    const std::vector<SortGlyph>& glyphs,
    std::vector<size_t>* segment_of_position) {
  std::vector<size_t> segment(glyphs.size(), 0);
  size_t next_segment = 0;
  for (size_t i = 1; i < glyphs.size(); ++i) {
    const SortGlyph& prev = glyphs[i - 1];
    const SortGlyph& curr = glyphs[i];
    if (prev.hyphen_join_marker &&
        IsBaselineBreakAfterHyphenJoin(prev.y, curr.y, curr.font_size,
                                       std::max(prev.height, curr.height))) {
      ++next_segment;
    }
    segment[i] = next_segment;
  }

  std::vector<size_t> order(glyphs.size());
  std::iota(order.begin(), order.end(), 0);
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    if (segment[a] != segment[b]) {
      return segment[a] < segment[b];
    }
    return glyphs[a].x < glyphs[b].x;
  });
  if (segment_of_position) {
    *segment_of_position = std::move(segment);
  }
  return order;
}

}  // namespace cpdf_textpage_bidi_order
