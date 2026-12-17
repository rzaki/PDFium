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
// LEG-030: smallest gap (in em) that can be a word space between two Arabic
// letters; narrower gaps are letter-spacing or justification stretch.
// pdf3.pdf "التجارة" (Bahij reh→alef) measures 0.171 em, which is the same
// band as the 0.170 em word gaps in pdfium_an_and_cand.pdf. The floor stays
// so those real boundaries are not glued.
constexpr float kMinArabicVisualGapEm = 0.16f;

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

// LEG-023: X used to order digits of one cluster. It is taken in display space,
// exactly like SortTempLineByVisualX, so ReorderNumericClustersOnLine agrees
// with the line's visual sort on rotated or mirrored pages instead of
// re-sorting by raw page X.
float GetDisplaySortX(const CPDF_TextPage::CharInfo& char_info,
                      const CFX_Matrix& display_matrix) {
  const CFX_FloatRect& box = char_info.char_box();
  if (!box.IsEmpty()) {
    const CFX_FloatRect display_box = display_matrix.TransformRect(box);
    return (display_box.left + display_box.right) * 0.5f;
  }
  return display_matrix.Transform(char_info.origin()).x;
}

// LEG-023: true when all digits share one display baseline (within half of
// the tallest digit box).
bool AreDigitsOnOneBaseline(
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    const std::vector<size_t>& digit_indices,
    const CFX_Matrix& display_matrix) {
  float min_y = 0.0f;
  float max_y = 0.0f;
  float max_height = 0.0f;
  bool first = true;
  for (size_t idx : digit_indices) {
    const float y = display_matrix.Transform(char_list[idx].origin()).y;
    max_height = std::max(
        max_height,
        display_matrix.TransformRect(char_list[idx].char_box()).Height());
    min_y = first ? y : std::min(min_y, y);
    max_y = first ? y : std::max(max_y, y);
    first = false;
  }
  return max_y - min_y <= max_height * 0.5f;
}

float ComputeGapThreshold(
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t cluster_start,
    size_t cluster_end,
    const CFX_Matrix& display_matrix) {
  float total_width = 0.0f;
  size_t count = 0;
  for (size_t i = cluster_start; i < cluster_end; ++i) {
    if (!IsBidiDigit(char_list[i].unicode())) {
      continue;
    }
    const CFX_FloatRect box =
        display_matrix.TransformRect(char_list[i].char_box());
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
                    const std::vector<size_t>& digit_indices,
                    const CFX_Matrix& display_matrix) {
  if (digit_indices.size() <= 1) {
    return true;
  }
  const float first_x =
      GetDisplaySortX(char_list[digit_indices.front()], display_matrix);
  for (size_t idx : digit_indices) {
    if (fabsf(GetDisplaySortX(char_list[idx], display_matrix) - first_x) >
        kXEpsilon) {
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
  // LEG-023: only a horizontal run is a numeric cluster. Digits stacked in a
  // column (rotated table headers such as 4/3/2/1 with near-equal X) have no
  // meaningful X order; the line's visual sort already placed them.
  if (!AreDigitsOnOneBaseline(char_list, digit_indices, display_matrix)) {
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
    const float xa = GetDisplaySortX(char_list[a], display_matrix);
    const float xb = GetDisplaySortX(char_list[b], display_matrix);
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
    const bool all_x_equal =
        AllDigitXEqual(char_list, digit_indices, display_matrix);
#if PDFIUM_RTL_DIGIT_TRACE
    LogSpatialClusterGeometrics(char_list, digit_indices, all_x_equal);
#endif  // PDFIUM_RTL_DIGIT_TRACE
    if (all_x_equal) {
      std::reverse(sorted_chars.begin(), sorted_chars.end());
      std::reverse(sorted_infos.begin(), sorted_infos.end());
    }
  } else if (sorted == digit_indices) {
#if PDFIUM_RTL_DIGIT_TRACE
    LogSpatialClusterGeometrics(
        char_list, digit_indices,
        AllDigitXEqual(char_list, digit_indices, display_matrix));
    LogSpatialClusterLine("Final Emitted Cluster String", raw_stream);
#endif  // PDFIUM_RTL_DIGIT_TRACE
    return;
  } else {
#if PDFIUM_RTL_DIGIT_TRACE
    LogSpatialClusterGeometrics(
        char_list, digit_indices,
        AllDigitXEqual(char_list, digit_indices, display_matrix));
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
    size_t cluster_start,
    const CFX_Matrix& display_matrix) {
  pdfium::span<const wchar_t> text_span = text_buf.GetWideSpan();
  if (!HasNonDigitSeparatorBetween(text_span, last_digit, next_digit)) {
    return false;
  }
  const float gap =
      fabsf(GetDisplaySortX(char_list[next_digit], display_matrix) -
            GetDisplaySortX(char_list[last_digit], display_matrix));
  return gap > ComputeGapThreshold(char_list, cluster_start, last_digit + 1,
                                   display_matrix);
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
                                    cluster_start, display_matrix)) {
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
                                    cluster_start, display_matrix)) {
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
  float threshold = line_height * factor;
  // LEG-030: between two short Arabic glyphs (dal, alef, kashida) the
  // glyph-height rule yields ~1 pt thresholds, which stretched or justified
  // lines exceed inside a single word. Genuine Arabic word gaps are >= 0.22 em
  // while those false splits are <= 0.15 em, so require a minimum gap.
  if (font_size > 0.0f && IsArabicLetter(prev) && IsArabicLetter(curr)) {
    threshold = std::max(threshold, kMinArabicVisualGapEm * font_size);
  }
  // LEG-068: condensed Latin headers have short ink (about half an em) and
  // kerning gaps of ~0.25 of that ink. A real word gap is still wider than
  // 0.4 of the ink height. Only apply this when the ink is short relative to
  // the em, so a normal 0.22-em Latin boundary is unchanged.
  auto is_latin_letter = [](wchar_t ch) {
    return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
  };
  auto is_latin_word_char = [&](wchar_t ch) {
    return is_latin_letter(ch) || ch == L'-' || ch == L'\'' || ch == 0x2019;
  };
  // A hyphen pair such as the blank marker "- -" is not kerning inside a word.
  if (font_size > line_height * 1.4f && is_latin_word_char(prev) &&
      is_latin_word_char(curr) &&
      (is_latin_letter(prev) || is_latin_letter(curr))) {
    threshold = std::max(threshold, line_height * 0.40f);
  }
  return line_height > 0.0f && gap > threshold;
}

bool ShouldInsertVisualGapSpaceForPair(wchar_t prev,
                                       wchar_t curr,
                                       float gap,
                                       float line_height,
                                       float font_size,
                                       bool stream_space_between) {
  // LEG-018: Never split a UTF-16 surrogate pair (`high` + `low`) or detach
  // an emoji variation selector (U+FE0E / U+FE0F) with a synthetic gap space.
  const bool is_surrogate_pair = (prev >= 0xD800 && prev <= 0xDBFF) &&
                                 (curr >= 0xDC00 && curr <= 0xDFFF);
  if (is_surrogate_pair || curr == 0xFE0E || curr == 0xFE0F) {
    return false;
  }
  auto is_digit = [](wchar_t c) {
    return (c >= L'0' && c <= L'9') || (c >= 0x0660 && c <= 0x0669);
  };
  const cpdf_textpage_arabic_char::ArabicChar curr_char(curr);
  const bool is_digit_pair = is_digit(prev) && is_digit(curr);
  // LEG-056: digit↔slash date clusters must not get a synthetic space from
  // bearing gaps (e.g. "24/3/ 1996"). Real stream spaces still insert.
  // Slash only — hyphen/dot/colon keep normal gap rules so circular refs
  // like "2/رب" stay correctly spaced on the letter side while digit/slash
  // stays glued.
  const bool is_digit_slash_pair =
      (is_digit(prev) && curr == L'/') || (prev == L'/' && is_digit(curr));
  const bool is_lam_alef_pair =
      cpdf_textpage_arabic_char::ArabicChar(prev).IsLam() &&
      (curr == 0x0627 || curr_char.IsAlefHamzaFamily());
  // Glyph ink boxes of mid-word Lam->Alef pairs and of digits next to a "1"
  // (large side bearing) can be farther apart than the gap threshold, so
  // those pairs are joined unless the stream carried a space between them.
  if ((is_digit_pair || is_digit_slash_pair || is_lam_alef_pair) &&
      !stream_space_between) {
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

bool IsRotatedInDisplaySpace(const CFX_Matrix& text_matrix,
                             const CFX_Matrix& display_matrix) {
  const CFX_Matrix disp = text_matrix * display_matrix;
  return fabsf(disp.b) > fabsf(disp.a);
}

CFX_Matrix ResolveLineDisplayMatrix(
    const std::deque<CPDF_TextPage::CharInfo>& char_list,
    size_t range_start,
    size_t range_end,
    const CFX_Matrix& display_matrix,
    bool* is_rotated) {
  if (is_rotated) {
    *is_rotated = false;
  }
  const size_t end = std::min(range_end, char_list.size());
  if (range_start >= end) {
    return display_matrix;
  }

  size_t horizontal_count = 0;
  size_t cw_count = 0;
  size_t ccw_count = 0;
  for (size_t i = range_start; i < end; ++i) {
    const CPDF_TextPage::CharInfo& info = char_list[i];
    if (info.char_type() == CPDF_TextPage::CharType::kGenerated) {
      continue;
    }
    const CFX_Matrix disp = info.matrix() * display_matrix;
    const float abs_a = fabsf(disp.a);
    const float abs_b = fabsf(disp.b);
    if (abs_a <= 1e-6f && abs_b <= 1e-6f) {
      continue;
    }
    if (abs_b > abs_a) {
      // On /Rotate 0 (display_matrix = [1 0 0 -1 0 H]):
      //   90-CW  Tm=[0 -s  s 0] -> disp=[0 +s +s 0] (b > 0)
      //   90-CCW Tm=[0 +s -s 0] -> disp=[0 -s -s 0] (b < 0)
      if (disp.b > 0.0f) {
        ++cw_count;
      } else {
        ++ccw_count;
      }
    } else {
      ++horizontal_count;
    }
  }

  const size_t rotated_count = cw_count + ccw_count;
  if (rotated_count == 0 || horizontal_count >= rotated_count) {
    return display_matrix;
  }
  if (is_rotated) {
    *is_rotated = true;
  }
  // Proper +90/-90 rotation (det = +1) mapping baseline advance onto +X and
  // glyph ascent onto -Y, matching standard horizontal display coordinates.
  if (cw_count >= ccw_count) {
    return display_matrix * CFX_Matrix(0.0f, -1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
  }
  return display_matrix * CFX_Matrix(0.0f, 1.0f, -1.0f, 0.0f, 0.0f, 0.0f);
}

namespace {

bool IsControlCharForTextBuf(const CPDF_TextPage::CharInfo& char_info) {
  switch (char_info.unicode()) {
    case 0x2:
    case 0x3:
    case 0x93:
    case 0x94:
    case 0x96:
    case 0x97:
    case 0x98:
    case 0xfffe:
      return char_info.char_type() != CPDF_TextPage::CharType::kHyphen;
    default:
      return false;
  }
}

bool IsInTextBuf(const CPDF_TextPage::CharInfo& char_info) {
  if (char_info.char_type() == CPDF_TextPage::CharType::kGenerated) {
    return true;
  }
  return char_info.unicode() != 0 ? !IsControlCharForTextBuf(char_info)
                                  : char_info.char_code() != 0;
}

bool IsLineSpaceChar(wchar_t ch) {
  return ch == L' ' || ch == 0x00A0 || ch == L'\t';
}

bool IsClosingBracketOrQuote(wchar_t ch) {
  switch (ch) {
    case L')':
    case L']':
    case L'}':
    case 0x00BB:  // »
    case L'"':
    case 0x201C:  // “ (also used as closing quote in RTL Word docs)
    case 0x201D:  // ”
    case 0x2019:  // ’
      return true;
    default:
      return false;
  }
}

bool IsTrailingPunctTarget(wchar_t ch) {
  switch (ch) {
    case L'.':
    case 0x060C:  // Arabic comma ،
    case L':':
    case 0x061B:  // Arabic semicolon ؛
    case 0x061F:  // Arabic question mark ؟
    case 0x06D4:  // Arabic full stop ۔
      return true;
    default:
      return false;
  }
}

// True for characters that can legitimately end a word/token before trailing
// punctuation: letters, combining marks, digits, `%`/`٪`, and closing
// brackets/quotes. Explicitly excludes whitespace, opening brackets
// (`(`, `[`, `{`, `«`, `‹`), and punctuation/operators (`.`, `:`, `,`, `/`, `-`).
bool IsWordOrTokenEndChar(wchar_t ch) {
  if (IsLineSpaceChar(ch)) {
    return false;
  }
  if (ch == L'%' || ch == 0x066A || IsClosingBracketOrQuote(ch)) {
    return true;
  }
  const FX_BIDICLASS bidi_class = pdfium::unicode::GetBidiClass(ch);
  return bidi_class == FX_BIDICLASS::kAL || bidi_class == FX_BIDICLASS::kR ||
         bidi_class == FX_BIDICLASS::kL || bidi_class == FX_BIDICLASS::kEN ||
         bidi_class == FX_BIDICLASS::kAN || bidi_class == FX_BIDICLASS::kNSM;
}

// True when `text[start..)` begins (after optional spaces) with a fill-in
// leader such as `....`, `. . . .`, `____`, `----`, `…`, or `ــــ`.
bool IsLeaderAfter(pdfium::span<const wchar_t> text, size_t start) {
  size_t j = start;
  while (j < text.size() && IsLineSpaceChar(text[j])) {
    ++j;
  }
  if (j >= text.size()) {
    return false;
  }
  const wchar_t first = text[j];
  if (first == 0x2026) {  // …
    return true;
  }
  const bool is_leader_unit =
      first == L'.' || first == L'_' || first == L'-' || first == 0x0640;
  if (!is_leader_unit) {
    return false;
  }
  if (j + 1 < text.size() && text[j + 1] == first) {
    return true;
  }
  // Spaced dotted leader: `: . . . .`
  if (first == L'.') {
    size_t k = j + 1;
    while (k < text.size() && IsLineSpaceChar(text[k])) {
      ++k;
    }
    if (k < text.size() && text[k] == L'.') {
      return true;
    }
  }
  return false;
}

// True when the token ending at `end_idx` is a Latin CamelCase/underscore
// identifier (e.g. `CPDFTextPageTest` or `cpdf_textpage`), used to avoid
// mangling split code identifiers like `CPDFTextPageTest . ArabicShadda`.
bool IsLatinIdentifierEndingAt(pdfium::span<const wchar_t> text,
                               size_t end_idx) {
  size_t start = end_idx;
  bool has_upper_after_start = false;
  bool has_underscore = false;
  while (start > 0 && !IsLineSpaceChar(text[start - 1])) {
    --start;
  }
  for (size_t idx = start; idx <= end_idx; ++idx) {
    const wchar_t c = text[idx];
    if (c == L'_') {
      has_underscore = true;
    } else if (idx > start && c >= L'A' && c <= L'Z') {
      has_upper_after_start = true;
    }
  }
  return has_underscore || has_upper_after_start;
}

bool ShouldStripSpaceBeforePunct(pdfium::span<const wchar_t> line, size_t k) {
  const size_t len = line.size();
  if (k == 0 || k + 1 >= len || line[k] != L' ') {
    return false;
  }
  const wchar_t prev = line[k - 1];
  const wchar_t punct = line[k + 1];
  if (!IsTrailingPunctTarget(punct) || !IsWordOrTokenEndChar(prev)) {
    return false;
  }

  const bool at_eol = (k + 2 == len);
  const wchar_t next = at_eol ? 0 : line[k + 2];
  size_t next_non_space = k + 2;
  while (next_non_space < len && IsLineSpaceChar(line[next_non_space])) {
    ++next_non_space;
  }

  if (punct == L'.') {
    // Never touch ellipses/leaders (`....`, `...`).
    if (!at_eol && next == L'.') {
      return false;
    }
    // Trailing `.` at end of line (or followed only by trailing spaces).
    if (next_non_space == len) {
      return true;
    }
    // Trailing `.` immediately before a closing bracket/quote at clause end.
    if (IsClosingBracketOrQuote(next) &&
        (k + 3 == len || IsLineSpaceChar(line[k + 3]))) {
      return true;
    }
    // Mid-line `.`: must be followed by whitespace (rejects `.cpp`, `./path`,
    // `.25`).
    if (!IsLineSpaceChar(next)) {
      return false;
    }
    const wchar_t after_space = line[next_non_space];
    // Reject spaced ellipses (` . . .`), split decimals (`2 . 78`, `78500 . %2`),
    // and split relative paths (`running . / extract`).
    if (after_space == L'.' || after_space == L'/' || after_space == L'%' ||
        after_space == 0x066A || IsBidiDigit(after_space)) {
      return false;
    }
    // Reject split Latin extensions/filenames (`cpdf_textpage . cpp`),
    // abbreviations (`S . N`), and CamelCase identifiers (`Test . Name`).
    if (after_space >= L'a' && after_space <= L'z') {
      return false;
    }
    if (pdfium::unicode::GetBidiClass(prev) == FX_BIDICLASS::kL &&
        pdfium::unicode::GetBidiClass(after_space) == FX_BIDICLASS::kL &&
        (k == 1 || IsLineSpaceChar(line[k - 2]) ||
         IsLatinIdentifierEndingAt(line, k - 1))) {
      return false;
    }
    // Reject mid-line quote/bracket attached to a Latin token before a
    // reversed-script fragment (e.g. `and" . <arabic>` or `) . S`).
    if (IsClosingBracketOrQuote(prev) &&
        pdfium::unicode::GetBidiClass(after_space) == FX_BIDICLASS::kL) {
      return false;
    }
    if (prev == L'"' && k >= 2 &&
        pdfium::unicode::GetBidiClass(line[k - 2]) == FX_BIDICLASS::kL &&
        IsArabicLetter(after_space)) {
      return false;
    }
    return true;
  }

  if (punct == L':') {
    // `:` must be at EOL or followed by whitespace (rejects `:Stage`,
    // `:Observed`, `a :b`).
    if (!at_eol && !IsLineSpaceChar(next)) {
      return false;
    }
    // Reject C++ scope operator (`CPDF_TextPage : : Init()`).
    if (next_non_space < len && line[next_non_space] == L':') {
      return false;
    }
    // Preserve intentional label/leader patterns (`الولاية : ....`,
    // `الإشـارة : . . . .`, `الاسم : ____`).
    if (IsLeaderAfter(line, k + 2)) {
      return false;
    }
    return true;
  }

  // Arabic-only trailing punctuation: `،` (U+060C), `؛` (U+061B),
  // `؟` (U+061F), `۔` (U+06D4). Allow repeated marks (`،،،،`).
  return at_eol || IsLineSpaceChar(next) || IsClosingBracketOrQuote(next) ||
         next == punct;
}

}  // namespace

void StripSpuriousSpaceBeforeTrailingPunctuation(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t char_line_start,
    size_t text_line_start) {
  if (char_line_start >= char_list.size() ||
      text_line_start >= text_buf.GetLength()) {
    return;
  }
  const size_t line_text_len = text_buf.GetLength() - text_line_start;
  if (line_text_len < 3) {
    return;
  }

  // Map each text position in `text_buf[text_line_start..)` to its exact
  // `char_list` slot using the same `IsInTextBuf` rule as `BuildCharIndices()`.
  std::vector<size_t> text_to_char;
  text_to_char.reserve(line_text_len);
  for (size_t ci = char_line_start; ci < char_list.size(); ++ci) {
    if (IsInTextBuf(char_list[ci])) {
      text_to_char.push_back(ci);
    }
  }
  if (text_to_char.size() != line_text_len) {
    // Containers disagree; never risk breaking LEG-022 index invariants.
    return;
  }

  const pdfium::span<const wchar_t> line =
      text_buf.GetWideSpan().subspan(text_line_start);
  std::vector<size_t> slots_to_remove;
  for (size_t k = 1; k + 1 < line_text_len; ++k) {
    if (line[k] != L' ') {
      continue;
    }
    if (char_list[text_to_char[k]].unicode() != L' ') {
      continue;
    }
    if (ShouldStripSpaceBeforePunct(line, k)) {
      slots_to_remove.push_back(k);
    }
  }

  // Erase from highest index down so both `text_buf` and `char_list` indices
  // remain valid for earlier matches and stay strictly 1:1 (LEG-022).
  for (auto it = slots_to_remove.rbegin(); it != slots_to_remove.rend(); ++it) {
    const size_t k = *it;
    const size_t text_idx = text_line_start + k;
    const size_t char_idx = text_to_char[k];
    DCHECK_LT(text_idx, text_buf.GetLength());
    DCHECK_LT(char_idx, char_list.size());
    text_buf.Delete(text_idx, 1);
    char_list.erase(char_list.begin() + char_idx);
  }
}

namespace {

bool IsAsciiLower(wchar_t ch) {
  return ch >= L'a' && ch <= L'z';
}

bool IsAsciiUpper(wchar_t ch) {
  return ch >= L'A' && ch <= L'Z';
}

bool IsAsciiLetter(wchar_t ch) {
  return IsAsciiLower(ch) || IsAsciiUpper(ch);
}

bool IsLineDigit(wchar_t ch) {
  return (ch >= L'0' && ch <= L'9') || (ch >= 0x0660 && ch <= 0x0669) ||
         (ch >= 0x06f0 && ch <= 0x06f9);
}

bool IsDotLeaderUnit(wchar_t ch) {
  return ch == L'.' || ch == 0x2026 || ch == 0x00b7 || ch == 0x2024;
}

bool IsDashRuleUnit(wchar_t ch) {
  return ch == L'-' || ch == L'_' || ch == 0x2013 || ch == 0x2014 ||
         ch == 0x0640;
}

bool IsPageBannerChar(wchar_t ch) {
  return ch == L' ' || ch == L'\t' || ch == L'|' || ch == L'/' || ch == L'.' ||
         ch == L'-' || ch == 0x2013;
}

int DotWeight(wchar_t ch) {
  if (ch == L'.' || ch == 0x00b7 || ch == 0x2024) {
    return 1;
  }
  if (ch == 0x2026) {
    return 3;
  }
  return 0;
}

bool IsPageBannerLine(const WideString& line) {
  std::wstring core;
  core.reserve(line.GetLength());
  for (size_t i = 0; i < line.GetLength(); ++i) {
    const wchar_t ch = line[i];
    if (IsAsciiLetter(ch) || IsLineDigit(ch)) {
      wchar_t folded = ch;
      if (IsAsciiUpper(folded)) {
        folded = static_cast<wchar_t>(folded - L'A' + L'a');
      }
      core.push_back(folded);
      continue;
    }
    if (!IsPageBannerChar(ch)) {
      return false;
    }
  }
  if (core.size() < 5 || core.compare(0, 4, L"page") != 0) {
    return false;
  }
  for (size_t i = 4; i < core.size(); ++i) {
    if (core[i] < L'0' || core[i] > L'9') {
      return false;
    }
  }
  return true;
}

bool IsDashRuleLine(const WideString& line) {
  int dashes = 0;
  for (size_t i = 0; i < line.GetLength(); ++i) {
    const wchar_t ch = line[i];
    if (ch == L' ' || ch == L'\t') {
      continue;
    }
    if (!IsDashRuleUnit(ch)) {
      return false;
    }
    ++dashes;
  }
  return dashes >= 4;
}

WideString StripLeaderSpans(const WideString& line, int* dot_total) {
  const size_t n = line.GetLength();
  std::vector<bool> drop(n, false);
  int dots = 0;
  size_t i = 0;
  while (i < n) {
    if (!IsDotLeaderUnit(line[i]) && line[i] != L' ' && line[i] != L'\t') {
      ++i;
      continue;
    }
    size_t j = i;
    int span_dots = 0;
    while (j < n &&
           (IsDotLeaderUnit(line[j]) || line[j] == L' ' || line[j] == L'\t')) {
      span_dots += DotWeight(line[j]);
      ++j;
    }
    if (span_dots >= 4) {
      for (size_t k = i; k < j; ++k) {
        drop[k] = true;
      }
      dots += span_dots;
    }
    i = j > i ? j : i + 1;
  }
  if (dot_total) {
    *dot_total = dots;
  }
  WideString kept;
  bool boundary = false;
  for (size_t k = 0; k < n; ++k) {
    if (drop[k]) {
      if (!kept.IsEmpty() && kept.Back() != L' ') {
        boundary = true;
      }
      continue;
    }
    if (boundary && line[k] != L' ' && line[k] != L'\t' &&
        kept.Back() != L' ') {
      kept += L' ';
    }
    boundary = false;
    kept += line[k];
  }
  return kept;
}

bool IsLatinTokenChar(wchar_t ch) {
  return IsAsciiLetter(ch) || IsLineDigit(ch) || ch == L' ' || ch == L'\t';
}

WideString RepairMirroredPhrases(WideString references);

WideString RepairParentheses(WideString line) {
  // "(CD(" at the end of a Latin token is a mirrored close.
  WideString out;
  for (size_t i = 0; i < line.GetLength(); ++i) {
    if (line[i] != L'(') {
      out += line[i];
      continue;
    }
    size_t j = i + 1;
    bool any_letter = false;
    while (j < line.GetLength() && line[j] != L'(' && line[j] != L')' &&
           IsLatinTokenChar(line[j])) {
      if (IsAsciiLetter(line[j])) {
        any_letter = true;
      }
      ++j;
    }
    const bool mirrored_close =
        any_letter && j < line.GetLength() && line[j] == L'(' &&
        (j + 1 == line.GetLength() || !IsAsciiLetter(line[j + 1]));
    out += line[i];
    if (!mirrored_close) {
      continue;
    }
    for (size_t k = i + 1; k < j; ++k) {
      out += line[k];
    }
    out += L')';
    i = j;
  }
  // Repair mirrored phrases before the space drop. That drop treats a ")"
  // after a Latin letter as a close, and an earlier "(" can make it remove
  // the space in front of a mirrored opener such as "x )نموذجي(".
  out = RepairMirroredPhrases(out);
  // Drop the space in "(Mainframe )".
  WideString tight;
  for (size_t i = 0; i < out.GetLength(); ++i) {
    // "(Mainframe )" loses the space. A space before ")" with no open "("
    // is the gap in front of a formula, as in "131211 )11 + 12 + 13(".
    if (out[i] == L' ' && i + 1 < out.GetLength() && out[i + 1] == L')' &&
        i > 0 && (IsAsciiLetter(out[i - 1]) || IsLineDigit(out[i - 1]))) {
      int open = 0;
      for (size_t k = 0; k < i; ++k) {
        if (out[k] == L'(') {
          ++open;
        } else if (out[k] == L')' && open > 0) {
          --open;
        }
      }
      if (open > 0) {
        continue;
      }
    }
    tight += out[i];
  }
  // ") 1 ()" is a mirrored "(1)".
  WideString repaired;
  for (size_t i = 0; i < tight.GetLength(); ++i) {
    if (tight[i] != L')') {
      repaired += tight[i];
      continue;
    }
    size_t j = i + 1;
    while (j < tight.GetLength() && tight[j] == L' ') {
      ++j;
    }
    size_t digits = j;
    while (digits < tight.GetLength() && IsLineDigit(tight[digits])) {
      ++digits;
    }
    size_t k = digits;
    while (k < tight.GetLength() && tight[k] == L' ') {
      ++k;
    }
    if (digits > j && k + 1 < tight.GetLength() && tight[k] == L'(' &&
        tight[k + 1] == L')') {
      repaired += L'(';
      for (size_t d = j; d < digits; ++d) {
        repaired += tight[d];
      }
      repaired += L')';
      i = k + 1;
      continue;
    }
    repaired += tight[i];
  }
  // ")١/أ(" and ")6(" are mirrored references. A space before an ASCII digit
  // stays, so a formula fragment such as ") 2(" is not rewritten. Eastern
  // digits may keep the space the rotated form title drew: ") ١/أ(".
  WideString references;
  for (size_t i = 0; i < repaired.GetLength(); ++i) {
    if (repaired[i] != L')') {
      references += repaired[i];
      continue;
    }
    size_t j = i + 1;
    bool saw_space = false;
    while (j < repaired.GetLength() && repaired[j] == L' ') {
      saw_space = true;
      ++j;
    }
    const size_t digits = j;
    bool eastern = false;
    bool ascii = false;
    while (j < repaired.GetLength() && IsLineDigit(repaired[j])) {
      if (repaired[j] >= L'0' && repaired[j] <= L'9') {
        ascii = true;
      } else {
        eastern = true;
      }
      ++j;
    }
    if (j == digits || (ascii && eastern)) {
      references += repaired[i];
      continue;
    }
    if (j < repaired.GetLength() && repaired[j] == L'/') {
      size_t letter = j + 1;
      while (letter < repaired.GetLength() && repaired[letter] == L' ') {
        ++letter;
      }
      if (letter >= repaired.GetLength() || !IsArabicLetter(repaired[letter])) {
        references += repaired[i];
        continue;
      }
      j = letter + 1;
    }
    while (j < repaired.GetLength() && repaired[j] == L' ') {
      saw_space = true;
      ++j;
    }
    if (j >= repaired.GetLength() || repaired[j] != L'(' ||
        (ascii && saw_space)) {
      references += repaired[i];
      continue;
    }
    references += L'(';
    for (size_t k = i + 1; k < j; ++k) {
      references += repaired[k];
    }
    references += L')';
    i = j;
  }
  return references;
}

// A mirrored opener is ")" at the start, or after a space, newline, or
// punctuation. A ")" right after a letter is a real close, and a ")" right
// after a digit is a list marker such as "٤) تاريخ". A ")" that already
// closes an open "(" is a real close even when a star or a space sits in
// front of it, so a second pass leaves "(***)" and "(نموذجي)" unchanged.
WideString RepairMirroredPhrases(WideString references) {
  auto mirrored_opener = [](const WideString& text, const WideString& repaired,
                            size_t i) {
    if (i > 0) {
      const wchar_t prev = text[i - 1];
      if (IsArabicLetter(prev) || IsAsciiLetter(prev) || IsLineDigit(prev)) {
        return false;
      }
    }
    int open = 0;
    for (size_t k = 0; k < repaired.GetLength(); ++k) {
      if (repaired[k] == L'(') {
        ++open;
      } else if (repaired[k] == L')' && open > 0) {
        --open;
      }
    }
    return open == 0;
  };
  WideString phrases;
  for (size_t i = 0; i < references.GetLength(); ++i) {
    if (references[i] != L')' ||
        !mirrored_opener(references, phrases, i)) {
      phrases += references[i];
      continue;
    }
    const size_t inner = i + 1;
    // ")*(", ")**(", ")*** (" and ")****(" are mirrored footnote marks.
    size_t stars = inner;
    while (stars < references.GetLength() && references[stars] == L'*') {
      ++stars;
    }
    if (stars > inner) {
      size_t close = stars;
      while (close < references.GetLength() &&
             (references[close] == L' ' || references[close] == L'\n')) {
        ++close;
      }
      if (close < references.GetLength() && references[close] == L'(') {
        phrases += L'(';
        for (size_t k = inner; k < stars; ++k) {
          phrases += references[k];
        }
        phrases += L')';
        i = close;
        continue;
      }
    }
    // ")11 + 12 + 13(" is a mirrored formula. ") 2(" has no plus and stays.
    size_t formula = inner;
    bool saw_digit = false;
    bool saw_plus = false;
    while (formula < references.GetLength()) {
      const wchar_t ch = references[formula];
      if (IsLineDigit(ch)) {
        saw_digit = true;
        ++formula;
        continue;
      }
      if (ch == L'+') {
        saw_plus = true;
        ++formula;
        continue;
      }
      if (ch == L' ' || ch == L'\t' || ch == L'\n') {
        ++formula;
        continue;
      }
      break;
    }
    if (saw_digit && saw_plus && formula < references.GetLength() &&
        references[formula] == L'(') {
      phrases += L'(';
      for (size_t k = inner; k < formula; ++k) {
        phrases += references[k];
      }
      phrases += L')';
      i = formula;
      continue;
    }
    // ")CD )" is a mirrored Latin token.
    size_t latin = inner;
    while (latin < references.GetLength() && IsAsciiLetter(references[latin])) {
      ++latin;
    }
    if (latin > inner) {
      size_t close = latin;
      while (close < references.GetLength() && references[close] == L' ') {
        ++close;
      }
      if (close < references.GetLength() && references[close] == L')') {
        phrases += L'(';
        for (size_t k = inner; k < latin; ++k) {
          phrases += references[k];
        }
        phrases += L')';
        i = close;
        continue;
      }
    }
    // ")النقدية وغير النقدية(" and ")٪(". A trailing mark after the close,
    // as in ")كما هو فعلا(ً", stays outside the restored pair.
    // A list marker such as "هـ ) رأس المال (مقومة" is followed by a real
    // opening "(", and that parenthetical closes with ")". Leave it.
    auto opens_real_parenthetical = [](const WideString& text, size_t open) {
      if (open + 1 < text.GetLength()) {
        const wchar_t next = text[open + 1];
        if (IsArabicLetter(next) || IsAsciiLetter(next) || IsLineDigit(next)) {
          return true;
        }
      }
      // "( البنوك" opens a parenthetical that may close on the next line.
      // A mirrored closer such as "دينار (" is preceded by a space and ends
      // the phrase, so a following letter means this "(" is a real open.
      if (open > 0 && (text[open - 1] == L' ' || text[open - 1] == L'\t')) {
        size_t after = open + 1;
        while (after < text.GetLength() &&
               (text[after] == L' ' || text[after] == L'\t')) {
          ++after;
        }
        if (after < text.GetLength() &&
            (IsArabicLetter(text[after]) || IsAsciiLetter(text[after]) ||
             IsLineDigit(text[after]))) {
          return true;
        }
      }
      for (size_t k = open + 1; k < text.GetLength(); ++k) {
        if (text[k] == L'(') {
          return false;
        }
        if (text[k] != L')' || k == 0) {
          continue;
        }
        const wchar_t prev = text[k - 1];
        if (IsArabicLetter(prev) || IsAsciiLetter(prev) || IsLineDigit(prev) ||
            (prev >= 0x064B && prev <= 0x0652) || prev == 0x0670) {
          return true;
        }
      }
      return false;
    };
    size_t end = inner;
    bool arabic = false;
    bool plus = false;
    while (end < references.GetLength() && references[end] != L'(' &&
           references[end] != L')') {
      if (IsArabicLetter(references[end])) {
        arabic = true;
      }
      if (references[end] == L'+') {
        plus = true;
      }
      ++end;
    }
    WideString trimmed;
    for (size_t k = inner; k < end; ++k) {
      trimmed += references[k];
    }
    trimmed.TrimWhitespace();
    const bool percent =
        trimmed == L"%" || trimmed == WideString(wchar_t{0x066A});
    if (!plus && (arabic || percent) && end < references.GetLength() &&
        references[end] == L'(' &&
        !opens_real_parenthetical(references, end)) {
      phrases += L'(';
      for (size_t k = inner; k < end; ++k) {
        phrases += references[k];
      }
      phrases += L')';
      i = end;
      continue;
    }
    phrases += references[i];
  }
  return phrases;
}

WideString RepairHyphenatedReference(WideString line) {
  // "(-3 1)" keeps the two numbers in the order they appear, with the hyphen
  // between them: "(3-1)".
  WideString out;
  for (size_t i = 0; i < line.GetLength(); ++i) {
    if (line[i] != L'(') {
      out += line[i];
      continue;
    }
    size_t j = i + 1;
    while (j < line.GetLength() && line[j] == L' ') {
      ++j;
    }
    if (j >= line.GetLength() || line[j] != L'-') {
      out += line[i];
      continue;
    }
    ++j;
    while (j < line.GetLength() && line[j] == L' ') {
      ++j;
    }
    size_t d1 = j;
    while (d1 < line.GetLength() && IsLineDigit(line[d1])) {
      ++d1;
    }
    size_t gap = d1;
    while (gap < line.GetLength() && line[gap] == L' ') {
      ++gap;
    }
    size_t d2 = gap;
    while (d2 < line.GetLength() && IsLineDigit(line[d2])) {
      ++d2;
    }
    size_t end = d2;
    while (end < line.GetLength() && line[end] == L' ') {
      ++end;
    }
    if (d1 > j && gap > d1 && d2 > gap && end < line.GetLength() &&
        line[end] == L')') {
      out += L'(';
      for (size_t d = j; d < d1; ++d) {
        out += line[d];
      }
      out += L'-';
      for (size_t d = gap; d < d2; ++d) {
        out += line[d];
      }
      out += L')';
      i = end;
      continue;
    }
    out += line[i];
  }
  return out;
}

WideString InsertMissingWordSpaces(WideString line) {
  WideString out;
  for (size_t i = 0; i < line.GetLength(); ++i) {
    const wchar_t ch = line[i];
    if (!out.IsEmpty()) {
      const wchar_t prev = out.Back();
      bool insert = false;
      // "(14)of" and "Bank:Any". A ")" that is not after a digit is the
      // mirrored opener of a Latin token (" )CD "), which must stay tight.
      if (prev == L':' || prev == L']') {
        if (IsAsciiLetter(ch)) {
          insert = true;
        }
      } else if (prev == L')' && IsAsciiLetter(ch)) {
        bool digit_before = false;
        for (size_t k = out.GetLength(); k > 0; --k) {
          const wchar_t earlier = out[k - 1];
          if (earlier == L')') {
            continue;
          }
          digit_before = IsLineDigit(earlier);
          break;
        }
        if (digit_before) {
          insert = true;
        }
      }
      if (prev == L'.' && IsAsciiUpper(ch)) {
        size_t word = 1;
        while (i + word < line.GetLength() && IsAsciiLetter(line[i + word])) {
          ++word;
        }
        if (word >= 2) {
          insert = true;
        }
      }
      // "2018regarding". A single trailing letter is a unit ("45j"), not a word.
      if (IsLineDigit(prev) && IsAsciiLetter(ch)) {
        size_t word = 1;
        while (i + word < line.GetLength() && IsAsciiLetter(line[i + word])) {
          ++word;
        }
        if (word >= 2) {
          insert = true;
        }
      }
      if (IsAsciiLower(prev) && IsAsciiUpper(ch)) {
        size_t run = 0;
        for (size_t k = out.GetLength(); k > 0; --k) {
          if (!IsAsciiLower(out[k - 1])) {
            break;
          }
          ++run;
        }
        if (run >= 3) {
          insert = true;
        }
      }
      if (insert && prev != L' ') {
        out += L' ';
      }
    }
    out += ch;
  }
  return out;
}

}  // namespace

// LEG-047: a Farsi/Urdu yeh standing in for Arabic yeh becomes U+064A.
// U+0649 and U+06CC do that in initial and medial position. Word-final U+0649
// is alef maksura (على، إلى، حتى) and stays. U+06BE in this text is Arabic heh.
WideString NormalizeMedialAlefMaksura(WideString line) {
  using cpdf_textpage_arabic_char::ArabicChar;
  auto continues_word = [](wchar_t ch) {
    return ArabicChar(ch).IsArabicWordLetter() || ch == 0x06CC || ch == 0x06BE;
  };
  for (size_t i = 0; i < line.GetLength(); ++i) {
    const wchar_t ch = line[i];
    if (ch != 0x0649 && ch != 0x06CC && ch != 0x06BE) {
      continue;
    }
    size_t next = i + 1;
    while (next < line.GetLength() &&
           (ArabicChar(line[next]).IsCombiningDiacriticChar() ||
            line[next] == 0x0640)) {
      ++next;
    }
    const bool medial =
        next < line.GetLength() && continues_word(line[next]);
    if (ch == 0x06BE) {
      line.SetAt(i, 0x0647);
      continue;
    }
    if (medial) {
      line.SetAt(i, 0x064A);
    }
  }
  return line;
}

WideString NormalizeExtractedLineText(const WideString& source_line) {
  if (source_line.IsEmpty() || IsPageBannerLine(source_line) ||
      IsDashRuleLine(source_line)) {
    return WideString();
  }
  const WideString line = NormalizeMedialAlefMaksura(source_line);
  int dots = 0;
  WideString kept = StripLeaderSpans(line, &dots);
  // A trailing space on an ordinary line is the separator before the next
  // vertical word ("رقم " + "المديونية"). Trim only after a leader was removed.
  if (dots > 0) {
    kept.TrimWhitespace();
  }
  if (dots >= 4) {
    bool only_number = !kept.IsEmpty();
    for (size_t i = 0; i < kept.GetLength(); ++i) {
      if (!IsLineDigit(kept[i])) {
        only_number = false;
        break;
      }
    }
    if (only_number) {
      return WideString();
    }
  }
  kept = RepairParentheses(std::move(kept));
  kept = RepairHyphenatedReference(std::move(kept));
  kept = InsertMissingWordSpaces(std::move(kept));
  return kept;
}

void ApplyExtractedLineNormalization(
    std::deque<CPDF_TextPage::CharInfo>& char_list,
    WideTextBuffer& text_buf,
    size_t char_line_start,
    size_t text_line_start) {
  if (char_line_start > char_list.size() ||
      text_line_start > text_buf.GetLength()) {
    return;
  }
  const size_t line_text_len = text_buf.GetLength() - text_line_start;
  std::vector<size_t> text_to_char;
  text_to_char.reserve(line_text_len);
  for (size_t ci = char_line_start; ci < char_list.size(); ++ci) {
    if (IsInTextBuf(char_list[ci])) {
      text_to_char.push_back(ci);
    }
  }
  if (text_to_char.size() != line_text_len) {
    return;
  }
  WideString original;
  original.Reserve(line_text_len);
  const pdfium::span<const wchar_t> line =
      text_buf.GetWideSpan().subspan(text_line_start);
  for (wchar_t ch : line) {
    original += ch;
  }
  const WideString normalized = NormalizeExtractedLineText(original);
  if (normalized == original) {
    return;
  }

  // Replay the same deletions and insertions against the source indices so
  // each kept character still owns its glyph. Generated spaces copy the next
  // glyph and are marked kGenerated.
  std::vector<CPDF_TextPage::CharInfo> source;
  source.reserve(text_to_char.size());
  for (size_t idx : text_to_char) {
    source.push_back(char_list[idx]);
  }
  std::vector<bool> drop(original.GetLength(), false);
  {
    const size_t n = original.GetLength();
    size_t i = 0;
    while (i < n) {
      if (!IsDotLeaderUnit(original[i]) && original[i] != L' ' &&
          original[i] != L'\t') {
        ++i;
        continue;
      }
      size_t j = i;
      int span_dots = 0;
      while (j < n && (IsDotLeaderUnit(original[j]) || original[j] == L' ' ||
                       original[j] == L'\t')) {
        span_dots += DotWeight(original[j]);
        ++j;
      }
      if (span_dots >= 4) {
        for (size_t k = i; k < j; ++k) {
          drop[k] = true;
        }
      }
      i = j > i ? j : i + 1;
    }
  }
  if (normalized.IsEmpty()) {
    for (size_t k = 0; k < original.GetLength(); ++k) {
      drop[k] = true;
    }
  }

  // Pair each output character with the glyph that drew it. A hyphen moved
  // by "(-3 1)" -> "(3-1)" may sit earlier in the source. An inserted word
  // space has no glyph. Anything left over must be a leader, a space, or a
  // parenthesis the rewrite removed. Otherwise keep the line: marking a real
  // letter kGenerated makes Markdown drop it (LEG-045) and cloning the last
  // box pulls formula digits out of their cells.
  std::vector<int> src_of;
  std::vector<bool> used(original.GetLength(), false);
  bool aligned = true;
  if (!normalized.IsEmpty()) {
    src_of.assign(normalized.GetLength(), -1);
    size_t cursor = 0;
    auto same = [](wchar_t have, wchar_t want) {
      return have == want || (have == L'(' && want == L')') ||
             (have == L')' && want == L'(') ||
             ((have == 0x0649 || have == 0x06CC) && want == 0x064A) ||
             (have == 0x06BE && want == 0x0647);
    };
    for (size_t o = 0; o < normalized.GetLength(); ++o) {
      const wchar_t want = normalized[o];
      size_t found = original.GetLength();
      for (size_t s = cursor; s < original.GetLength(); ++s) {
        if (!used[s] && !drop[s] && same(original[s], want)) {
          found = s;
          break;
        }
      }
      if (found == original.GetLength()) {
        for (size_t s = 0; s < cursor; ++s) {
          if (!used[s] && !drop[s] && same(original[s], want)) {
            found = s;
            break;
          }
        }
      }
      if (found != original.GetLength()) {
        used[found] = true;
        src_of[o] = static_cast<int>(found);
        if (found >= cursor) {
          cursor = found + 1;
        }
        continue;
      }
      if (want == L' ' || want == L'\t') {
        continue;
      }
      aligned = false;
      break;
    }
  }
  if (aligned) {
    for (size_t s = 0; s < original.GetLength(); ++s) {
      if (used[s] || drop[s]) {
        continue;
      }
      const wchar_t ch = original[s];
      const bool removable = ch == L' ' || ch == L'\t' || ch == L'(' ||
                             ch == L')';
      if (!removable) {
        aligned = false;
        break;
      }
    }
  }
  if (!aligned) {
    return;
  }

  text_buf.Delete(text_line_start, line_text_len);
  char_list.erase(char_list.begin() + static_cast<std::ptrdiff_t>(char_line_start),
                  char_list.end());
  for (size_t o = 0; o < normalized.GetLength(); ++o) {
    const int src = src_of[o];
    CPDF_TextPage::CharInfo info;
    if (src >= 0) {
      info = source[static_cast<size_t>(src)];
    } else if (!source.empty()) {
      // An inserted word space stays on the previous glyph so a table cell
      // does not lose the letter, and it stays kNormal so Markdown prose,
      // which drops kGenerated characters, still shows the space.
      const size_t donor =
          o > 0 && src_of[o - 1] >= 0 ? static_cast<size_t>(src_of[o - 1]) : 0;
      info = source[donor];
    }
    info.set_unicode(normalized[o]);
    text_buf.AppendChar(normalized[o]);
    char_list.push_back(std::move(info));
  }
}

WideString RepairExtractedParentheses(const WideString& line) {
  return RepairParentheses(line);
}

}  // namespace cpdf_textpage_bidi_order
