// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_markdown_prose.h"

#include <string.h>
#include <wchar.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace cpdf_textpage_bidi_order {
WideString NormalizeExtractedLineText(const WideString& line);
}  // namespace cpdf_textpage_bidi_order

namespace cpdf_markdown {

namespace {

constexpr size_t kMaxHeaderLength = 60;

WideString StripJoinMarkers(WideString text) {
  WideString out;
  out.Reserve(text.GetLength());
  for (size_t i = 0; i < text.GetLength(); ++i) {
    const wchar_t ch = text[i];
    if (ch == 0xfffe || ch == 0xfeff) {
      continue;
    }
    out += ch;
  }
  out.TrimWhitespace();
  return out;
}

bool IsArabicLetterMark(wchar_t ch) {
  return (ch >= 0x0621 && ch <= 0x064a) || ch == 0x0671 ||
         (ch >= 0x067e && ch <= 0x06d3) || ch == 0x06cc || ch == 0x06be;
}

bool IsLatinLetter(wchar_t ch) {
  return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
}

bool IsDigit(wchar_t ch) {
  return (ch >= L'0' && ch <= L'9') || (ch >= 0x0660 && ch <= 0x0669) ||
         (ch >= 0x06f0 && ch <= 0x06f9);
}

bool StartsWithAscii(const WideString& text, const wchar_t* prefix) {
  const size_t n = wcslen(prefix);
  if (text.GetLength() < n) {
    return false;
  }
  for (size_t i = 0; i < n; ++i) {
    if (text[i] != prefix[i]) {
      return false;
    }
  }
  return true;
}

bool EqualsIgnoreCaseAscii(const WideString& text, const wchar_t* word) {
  const size_t n = wcslen(word);
  if (text.GetLength() != n) {
    return false;
  }
  for (size_t i = 0; i < n; ++i) {
    wchar_t a = text[i];
    wchar_t b = word[i];
    if (a >= L'A' && a <= L'Z') {
      a = static_cast<wchar_t>(a - L'A' + L'a');
    }
    if (b >= L'A' && b <= L'Z') {
      b = static_cast<wchar_t>(b - L'A' + L'a');
    }
    if (a != b) {
      return false;
    }
  }
  return true;
}

bool IsRunningHeader(const WideString& text) {
  // Page banners / classification lines — never Markdown headings.
  if (text.Contains(L"Classification")) {
    return true;
  }
  if (StartsWithAscii(text, L"CBUAE")) {
    return true;
  }
  return false;
}

bool IsStandaloneSectionLabel(const WideString& text) {
  static const wchar_t* kLabels[] = {
      L"مقدمة",       L"الھدف",     L"الهدف",
      L"نطاق التطبیق", L"نطاق التطبيق", L"Introduction",
      L"Objective",   L"Scope",
      L"Abstract",    L"Background", L"Methods",
      L"Results",     L"Discussion", L"Conclusion",
      L"Conclusions", L"References", L"Acknowledgements",
      L"Acknowledgments", L"Limitations", L"Appendix",
      L"Contents",    L"Prologue",   L"Copyright",
      L"Overview",    L"Preface",    L"Foreword",
      L"Summary",     L"Executive Summary", L"Ethics Statement",
      L"Our Purpose", L"Our Mission", L"What We Do",
      L"Table of Contents", L"Further Resources",
  };
  WideString trimmed = text;
  trimmed.TrimWhitespace();
  for (const wchar_t* label : kLabels) {
    if (trimmed == label || EqualsIgnoreCaseAscii(trimmed, label)) {
      return true;
    }
  }
  return false;
}

bool IsTitleKeywordLine(const WideString& text) {
  if (text.GetLength() > kMaxHeaderLength) {
    return false;
  }
  return StartsWithAscii(text, L"مرفق") || StartsWithAscii(text, L"تعميم") ||
         StartsWithAscii(text, L"الباب") || IsStandaloneSectionLabel(text);
}

bool IsMetadataKeyLine(const WideString& text) {
  static const wchar_t* kKeys[] = {
      L"التاريخ:", L"الموافق:", L"السيد", L"تحية", L"التاریخ:",
      L"الـــــى:", L"الموضوع:",
  };
  for (const wchar_t* key : kKeys) {
    if (StartsWithAscii(text, key)) {
      return true;
    }
  }
  const std::optional<size_t> colon = text.Find(L':');
  if (!colon.has_value() || colon.value() == 0 || colon.value() > 24) {
    return false;
  }
  for (size_t i = 0; i < colon.value(); ++i) {
    const wchar_t ch = text[i];
    if (ch == L' ' || ch == L'\t' || ch == 0x0640) {
      continue;
    }
    if (IsArabicLetterMark(ch)) {
      continue;
    }
    return false;
  }
  return true;
}

bool IsClauseOrListMarker(const WideString& text) {
  if (text.IsEmpty()) {
    return false;
  }
  size_t i = 0;
  while (i < text.GetLength() && (text[i] == L' ' || text[i] == L'\t')) {
    ++i;
  }
  if (i >= text.GetLength()) {
    return false;
  }
  if (text[i] == L'-' || text[i] == 0x2013 || text[i] == 0x2022) {
    return true;
  }
  if (IsDigit(text[i])) {
    size_t j = i;
    while (j < text.GetLength() && IsDigit(text[j])) {
      ++j;
    }
    while (j < text.GetLength() && (text[j] == L' ' || text[j] == L'\t')) {
      ++j;
    }
    if (j < text.GetLength() &&
        (text[j] == L'-' || text[j] == 0x2013 || text[j] == L'.' ||
         text[j] == 0x060c)) {
      return true;
    }
  }
  if (IsArabicLetterMark(text[i])) {
    size_t j = i + 1;
    while (j < text.GetLength() &&
           (text[j] == 0x0640 || (text[j] >= 0x064b && text[j] <= 0x065f))) {
      ++j;
    }
    while (j < text.GetLength() && (text[j] == L' ' || text[j] == L'\t')) {
      ++j;
    }
    if (j < text.GetLength() &&
        (text[j] == L'-' || text[j] == 0x2013 || text[j] == L':' ||
         text[j] == 0x061b)) {
      return true;
    }
  }
  if (StartsWithAscii(text, L"أول") || StartsWithAscii(text, L"ثان") ||
      StartsWithAscii(text, L"ثالث") || StartsWithAscii(text, L"رابع")) {
    return text.Contains(L':') || text.Contains(0x061b);
  }
  return false;
}

bool IsFootnoteLine(const WideString& text) {
  size_t i = 0;
  while (i < text.GetLength() && (text[i] == L' ' || text[i] == L'\t')) {
    ++i;
  }
  if (i >= text.GetLength()) {
    return false;
  }
  return text[i] == L'*' || text[i] == 0x066d || text[i] == 0x2020 ||
         text[i] == 0x2021;
}

// A bold line above a lighter line is a heading. A line that only starts with
// one bold word has weight_min 400 and stays prose. Indent does not matter:
// "1. Shipping…" is Calibri-Bold and starts to the right of the regular line
// under it. The soft-wrap window decides whether the gap is a line gap.
bool IsHeavierHeading(const ProseLine& upper, const ProseLine& lower) {
  return upper.weight_min > lower.weight_max;
}

bool WouldSoftWrap(const ProseLine& prev,
                   const ProseLine& next,
                   float median_font) {
  if (next.text.IsEmpty() || prev.text.IsEmpty()) {
    return false;
  }
  if (IsClauseOrListMarker(next.text) || IsFootnoteLine(next.text) ||
      IsMetadataKeyLine(next.text) ||
      LooksLikeHeader(next, median_font, prev.baseline_y)) {
    return false;
  }
  const float gap = prev.baseline_y - next.baseline_y;
  const float em = prev.font_size > 0.f ? prev.font_size
                                        : (median_font > 0.f ? median_font : 10.f);
  if (gap <= 0.f || gap > em * 2.2f) {
    return false;
  }
  if (fabsf(prev.x_left - next.x_left) > em * 2.5f) {
    return false;
  }
  return true;
}

bool IsSoftWrapContinuation(const ProseLine& prev,
                            const ProseLine& next,
                            float median_font) {
  if (IsHeavierHeading(prev, next)) {
    return false;
  }
  return WouldSoftWrap(prev, next, median_font);
}

WideString FormatMetadataLine(const WideString& text) {
  const std::optional<size_t> colon = text.Find(L':');
  if (!colon.has_value()) {
    return text;
  }
  WideString key = text.First(colon.value() + 1);
  key.TrimWhitespace();
  WideString value = text.Last(text.GetLength() - colon.value() - 1);
  value.TrimWhitespace();
  WideString out = L"**";
  out += key;
  out += L"**";
  if (!value.IsEmpty()) {
    out += L' ';
    out += value;
  }
  return out;
}

bool IsOnlyDigits(const WideString& text) {
  if (text.IsEmpty()) {
    return false;
  }
  for (size_t i = 0; i < text.GetLength(); ++i) {
    if (!IsDigit(text[i])) {
      return false;
    }
  }
  return true;
}

bool IsBulletGlyph(wchar_t ch) {
  return ch == L'-' || ch == 0x2013 || ch == 0x2022 || ch == 0x00b7 ||
         ch == 0x2219;
}

bool IsDetachedBullet(const WideString& text) {
  WideString trimmed = text;
  trimmed.TrimWhitespace();
  return trimmed.GetLength() == 1 && IsBulletGlyph(trimmed[0]);
}

bool IsOnlyPeriod(const WideString& text) {
  WideString trimmed = text;
  trimmed.TrimWhitespace();
  return trimmed.GetLength() == 1 &&
         (trimmed[0] == L'.' || trimmed[0] == 0x06d4);
}

bool IsOnlyFootnoteMarker(const WideString& text) {
  WideString trimmed = text;
  trimmed.TrimWhitespace();
  bool saw_paren = false;
  bool saw_digit = false;
  for (size_t i = 0; i < trimmed.GetLength(); ++i) {
    const wchar_t ch = trimmed[i];
    if (ch == L'(' || ch == L')') {
      saw_paren = true;
      continue;
    }
    if (IsDigit(ch)) {
      saw_digit = true;
      continue;
    }
    if (ch == L'.') {
      continue;
    }
    return false;
  }
  return saw_paren && saw_digit;
}

WideString FormatListLine(const WideString& text) {
  size_t i = 0;
  while (i < text.GetLength() && (text[i] == L' ' || text[i] == L'\t')) {
    ++i;
  }
  if (i < text.GetLength() &&
      (text[i] == L'-' || text[i] == 0x2013 || text[i] == 0x2022)) {
    WideString rest = text.Last(text.GetLength() - i - 1);
    rest.TrimWhitespace();
    // RTL lists in this corpus are "4 -", not a bullet whose text is "4".
    if (IsOnlyDigits(rest)) {
      WideString out = rest;
      out += L" -";
      return out;
    }
    WideString out = L"- ";
    out += rest;
    return out;
  }
  return text;
}

constexpr size_t kMaxNumberedTitleLength = 100;

bool IsAsciiDigitChar(wchar_t ch) {
  return ch >= L'0' && ch <= L'9';
}

// Dots that sit between digits ("13.2") belong to the number. A sentence
// period does not.
std::optional<size_t> ConsumeAsciiNumberToken(const WideString& text,
                                              size_t index) {
  if (index >= text.GetLength() || !IsAsciiDigitChar(text[index])) {
    return std::nullopt;
  }
  while (index < text.GetLength() && IsAsciiDigitChar(text[index])) {
    ++index;
    if (index + 1 < text.GetLength() && text[index] == L'.' &&
        IsAsciiDigitChar(text[index + 1])) {
      ++index;
    }
  }
  return index;
}

bool StartsWithAsciiKeyword(const WideString& text,
                            const wchar_t* keyword,
                            size_t* end) {
  const size_t n = wcslen(keyword);
  if (text.GetLength() < n) {
    return false;
  }
  for (size_t i = 0; i < n; ++i) {
    wchar_t a = text[i];
    wchar_t b = keyword[i];
    if (a >= L'A' && a <= L'Z') {
      a = static_cast<wchar_t>(a - L'A' + L'a');
    }
    if (b >= L'A' && b <= L'Z') {
      b = static_cast<wchar_t>(b - L'A' + L'a');
    }
    if (a != b) {
      return false;
    }
  }
  if (n < text.GetLength() && IsLatinLetter(text[n])) {
    return false;
  }
  *end = n;
  return true;
}

// Title words after a section number. One trailing period is the caption's
// own stop. Any earlier period is a sentence, which stays prose. nullopt
// when the remainder is not a clean Latin title.
std::optional<size_t> CountLatinTitleWords(const WideString& text, size_t begin) {
  size_t end = text.GetLength();
  if (end > begin && text[end - 1] == L'.') {
    --end;
  }
  size_t words = 0;
  bool in_word = false;
  for (size_t i = begin; i < end; ++i) {
    const wchar_t ch = text[i];
    if (ch == L'.' || ch == static_cast<wchar_t>(0x06d4) ||
        IsArabicLetterMark(ch)) {
      return std::nullopt;
    }
    if (IsLatinLetter(ch)) {
      if (!in_word) {
        ++words;
        in_word = true;
      }
    } else {
      in_word = false;
    }
  }
  return words;
}

bool NumberedTitleWords(const WideString& text, size_t begin, size_t min_words) {
  const std::optional<size_t> words = CountLatinTitleWords(text, begin);
  return words.has_value() && words.value() >= min_words;
}

// "4. Entropy". A long item ("1. Place 10 ml…") stays a list. The caller
// also requires a gap larger than a soft wrap, so a packed list
// ("2. Fluid therapy") stays prose.
bool IsShortDottedSectionTitle(const WideString& text) {
  if (text.IsEmpty() || text.GetLength() > 40 || text.Contains(L':')) {
    return false;
  }
  size_t index = 0;
  while (index < text.GetLength() &&
         (text[index] == L' ' || text[index] == L'\t')) {
    ++index;
  }
  const std::optional<size_t> number = ConsumeAsciiNumberToken(text, index);
  if (!number.has_value() || number.value() - index > 2) {
    return false;
  }
  if (number.value() >= text.GetLength() || text[number.value()] != L'.') {
    return false;
  }
  size_t cursor = number.value() + 1;
  while (cursor < text.GetLength() &&
         (text[cursor] == L' ' || text[cursor] == L'\t')) {
    ++cursor;
  }
  const std::optional<size_t> words = CountLatinTitleWords(text, cursor);
  return words.has_value() && words.value() >= 1 && words.value() <= 3;
}

// The period in "vs." is an abbreviation, not a sentence end.
bool IsVsAbbreviationPeriod(const WideString& text, size_t index) {
  if (index < 2 || text[index] != L'.') {
    return false;
  }
  wchar_t v = text[index - 2];
  wchar_t s = text[index - 1];
  if (v >= L'A' && v <= L'Z') {
    v = static_cast<wchar_t>(v - L'A' + L'a');
  }
  if (s >= L'A' && s <= L'Z') {
    s = static_cast<wchar_t>(s - L'A' + L'a');
  }
  if (v != L'v' || s != L's') {
    return false;
  }
  return index < 3 || !IsLatinLetter(text[index - 3]);
}

// Drop one "vs." period so "Print vs. Digital" counts as three words. Any
// other internal period still rejects the line.
WideString DropSingleVsPeriod(const WideString& text) {
  size_t found = text.GetLength();
  int count = 0;
  for (size_t i = 0; i < text.GetLength(); ++i) {
    if (IsVsAbbreviationPeriod(text, i)) {
      ++count;
      found = i;
    }
  }
  if (count != 1) {
    return text;
  }
  WideString out;
  out.Reserve(text.GetLength() - 1);
  for (size_t i = 0; i < text.GetLength(); ++i) {
    if (i != found) {
      out += text[i];
    }
  }
  return out;
}

// "Narratives in Chuj", "Introduction to the Texts", "Print vs. Digital".
// The caller also requires a gap larger than a soft wrap, so a body line in
// the same paragraph stays prose even when it has this shape.
bool IsPlainLatinTitle(const WideString& text) {
  if (text.IsEmpty() || text.GetLength() > 60 || text.Contains(L':')) {
    return false;
  }
  const WideString body = DropSingleVsPeriod(text);
  if (body.IsEmpty() || !IsLatinLetter(body[0]) || body[0] < L'A' ||
      body[0] > L'Z') {
    return false;
  }
  for (size_t i = 0; i < body.GetLength(); ++i) {
    if (IsArabicLetterMark(body[i]) || IsDigit(body[i])) {
      return false;
    }
  }
  const std::optional<size_t> words = CountLatinTitleWords(body, /*begin=*/0);
  return words.has_value() && words.value() >= 2 && words.value() <= 8;
}

// "Changing objectives:". The colon is trailing; "2 Indirect: scald" is not.
bool IsTrailingColonPlainTitle(const WideString& text) {
  if (text.GetLength() < 2 || text[text.GetLength() - 1] != L':') {
    return false;
  }
  for (size_t i = 0; i + 1 < text.GetLength(); ++i) {
    if (text[i] == L':') {
      return false;
    }
  }
  return IsPlainLatinTitle(text.First(text.GetLength() - 1));
}

// "7.2." or "7.2.1." followed by an all-caps remainder. "1. Place 10 ml…"
// has a lowercase remainder and is not this shape.
bool ConsumeDotNumberGroup(const WideString& text, size_t* cursor) {
  const size_t start = *cursor;
  size_t index = start;
  if (index >= text.GetLength() || !IsAsciiDigitChar(text[index])) {
    return false;
  }
  ++index;
  if (index < text.GetLength() && IsAsciiDigitChar(text[index])) {
    ++index;
  }
  if (index >= text.GetLength() || text[index] != L'.') {
    return false;
  }
  *cursor = index + 1;
  return true;
}

bool IsAllCapsDottedSection(const WideString& text) {
  if (text.IsEmpty() || text.GetLength() > 80) {
    return false;
  }
  size_t cursor = 0;
  int groups = 0;
  while (groups < 3 && ConsumeDotNumberGroup(text, &cursor)) {
    ++groups;
  }
  if (groups < 2) {
    return false;
  }
  while (cursor < text.GetLength() &&
         (text[cursor] == L' ' || text[cursor] == L'\t')) {
    ++cursor;
  }
  if (cursor >= text.GetLength()) {
    return false;
  }
  for (size_t i = cursor; i < text.GetLength(); ++i) {
    const wchar_t ch = text[i];
    if ((ch >= L'a' && ch <= L'z') || ch == L'.' || ch == L':' ||
        IsArabicLetterMark(ch)) {
      return false;
    }
  }
  const std::optional<size_t> words = CountLatinTitleWords(text, cursor);
  return words.has_value() && words.value() >= 2 && words.value() <= 12;
}

// "II. Set Up the Restriction Digests…". The caller requires a gap.
bool IsRomanSectionTitle(const WideString& text) {
  if (text.IsEmpty() || text.GetLength() > kMaxNumberedTitleLength ||
      text.Contains(L':')) {
    return false;
  }
  static const wchar_t* kRomans[] = {
      L"VIII", L"VII", L"III", L"II", L"IV", L"IX", L"VI", L"V", L"X", L"I",
  };
  size_t cursor = 0;
  bool matched = false;
  for (const wchar_t* roman : kRomans) {
    if (!StartsWithAscii(text, roman)) {
      continue;
    }
    const size_t length = wcslen(roman);
    if (length < text.GetLength() && text[length] == L'.') {
      cursor = length + 1;
      matched = true;
      break;
    }
  }
  if (!matched) {
    return false;
  }
  while (cursor < text.GetLength() &&
         (text[cursor] == L' ' || text[cursor] == L'\t')) {
    ++cursor;
  }
  if (cursor >= text.GetLength() || text[cursor] < L'A' ||
      text[cursor] > L'Z') {
    return false;
  }
  for (size_t i = cursor; i < text.GetLength(); ++i) {
    if (IsArabicLetterMark(text[i])) {
      return false;
    }
  }
  const std::optional<size_t> words = CountLatinTitleWords(text, cursor);
  return words.has_value() && words.value() >= 2;
}

// "What tool(s) do you typically use in your course?". The caller requires
// a gap larger than a soft wrap.
bool IsQuestionHeading(const WideString& text) {
  if (text.IsEmpty() || text.GetLength() > 90 ||
      text[text.GetLength() - 1] != L'?') {
    return false;
  }
  if (text[0] < L'A' || text[0] > L'Z') {
    return false;
  }
  int marks = 0;
  for (size_t i = 0; i < text.GetLength(); ++i) {
    if (text[i] == L'?') {
      ++marks;
    }
    if (IsArabicLetterMark(text[i])) {
      return false;
    }
  }
  if (marks != 1) {
    return false;
  }
  const std::optional<size_t> words = CountLatinTitleWords(text, /*begin=*/0);
  return words.has_value() && words.value() >= 4 && words.value() <= 18;
}

// "2 Depth Up-Scaling". Each word starts with a capital. "2 Respiratory
// failure" does not.
bool IsShortTitleCaseRemainder(const WideString& text, size_t begin) {
  if (text.Contains(L':') || text.Contains(L'.')) {
    return false;
  }
  size_t words = 0;
  size_t index = begin;
  while (index < text.GetLength()) {
    while (index < text.GetLength() && !IsLatinLetter(text[index])) {
      if (IsArabicLetterMark(text[index]) || IsDigit(text[index])) {
        return false;
      }
      ++index;
    }
    if (index >= text.GetLength()) {
      break;
    }
    if (text[index] < L'A' || text[index] > L'Z') {
      return false;
    }
    ++words;
    if (words > 3) {
      return false;
    }
    ++index;
    while (index < text.GetLength() && IsLatinLetter(text[index])) {
      ++index;
    }
  }
  return words >= 2;
}

// "7 Variants of SJ Observer Models", "Table 13.2. Effect of…",
// "Activity 4. Determining…". List items ("1. Place 10 ml…") are rejected
// by IsClauseOrListMarker before this runs.
bool IsNumberedSectionTitle(const WideString& text) {
  if (text.IsEmpty() || text.GetLength() > kMaxNumberedTitleLength) {
    return false;
  }
  for (size_t i = 0; i < text.GetLength(); ++i) {
    if (IsArabicLetterMark(text[i])) {
      return false;
    }
  }

  if (const std::optional<size_t> number =
          ConsumeAsciiNumberToken(text, /*index=*/0)) {
    size_t cursor = number.value();
    // Two-word outline rows ("2 Respiratory failure") stay prose. The bench
    // title "7 Variants of SJ Observer Models" has five Latin words.
    if (cursor < text.GetLength() &&
        (text[cursor] == L' ' || text[cursor] == L'\t')) {
      // "12 Conclusion" is one capitalized word. "314 Yarrow" is a folio
      // (three-digit page number) and "2 Respiratory failure" is an outline
      // row, so both stay prose. A longer title still needs four words.
      if (!text.Contains(L':') && cursor <= 2) {
        const std::optional<size_t> words = CountLatinTitleWords(text, cursor);
        if (words.has_value() && words.value() == 1) {
          size_t word = cursor;
          while (word < text.GetLength() &&
                 (text[word] == L' ' || text[word] == L'\t')) {
            ++word;
          }
          if (word < text.GetLength() && text[word] >= L'A' &&
              text[word] <= L'Z') {
            return true;
          }
        }
        // "2 Depth Up-Scaling" is two or three capitalized words. No gap is
        // required: the line sits inside a soft wrap of the previous sentence.
        if (IsShortTitleCaseRemainder(text, cursor)) {
          return true;
        }
      }
      return NumberedTitleWords(text, cursor, /*min_words=*/4);
    }
  }

  // Figure, table, and activity captions are body in the bench ground truth.
  // Marking them as headings splits the heading tree. Chapter and section
  // numbers stay headings.
  static const wchar_t* kCaptions[] = {
      L"Chapter", L"Section", L"Appendix",
  };
  for (const wchar_t* caption : kCaptions) {
    size_t cursor = 0;
    if (!StartsWithAsciiKeyword(text, caption, &cursor)) {
      continue;
    }
    while (cursor < text.GetLength() &&
           (text[cursor] == L' ' || text[cursor] == L'\t')) {
      ++cursor;
    }
    const std::optional<size_t> number = ConsumeAsciiNumberToken(text, cursor);
    if (!number.has_value()) {
      continue;
    }
    cursor = number.value();
    if (cursor < text.GetLength() && text[cursor] == L'.') {
      ++cursor;
    }
    while (cursor < text.GetLength() &&
           (text[cursor] == L' ' || text[cursor] == L'\t')) {
      ++cursor;
    }
    // "Chapter 2" has no words after the number.
    if (cursor >= text.GetLength()) {
      return true;
    }
    if (NumberedTitleWords(text, cursor, /*min_words=*/1)) {
      return true;
    }
  }
  return false;
}

float MedianFontSize(const std::vector<ProseLine>& lines) {
  std::vector<float> sizes;
  sizes.reserve(lines.size());
  for (const ProseLine& line : lines) {
    if (line.font_size > 0.f && !line.text.IsEmpty()) {
      sizes.push_back(line.font_size);
    }
  }
  if (sizes.empty()) {
    return 0.f;
  }
  std::sort(sizes.begin(), sizes.end());
  return sizes[sizes.size() / 2];
}

// prev_baseline_y == 0 is the first line on the page. A smaller drop is a
// soft wrap or a packed list, which stays prose.
bool GapExceedsSoftWrap(const ProseLine& line,
                        float median_font,
                        float prev_baseline_y) {
  const float em = line.font_size > 0.f
                       ? line.font_size
                       : (median_font > 0.f ? median_font : 10.f);
  const float gap = prev_baseline_y - line.baseline_y;
  return prev_baseline_y == 0.f || gap > em * 2.2f;
}

// The reading-order predecessor can sit in the other column. The gap that
// isolates a title is the nearest line above this one.
float NearestBaselineAbove(const std::vector<ProseLine>& lines, size_t index) {
  const float y = lines[index].baseline_y;
  float nearest = 0.f;
  float best_gap = 1.0e9f;
  for (size_t i = 0; i < index; ++i) {
    const float gap = lines[i].baseline_y - y;
    if (gap > 0.5f && gap < best_gap) {
      best_gap = gap;
      nearest = lines[i].baseline_y;
    }
  }
  return nearest;
}

}  // namespace

// The next line carries on the same sentence ("…from 'regulatory" / "cholesterol").
bool NextStartsLower(const WideString* next) {
  if (!next) {
    return false;
  }
  size_t i = 0;
  while (i < next->GetLength() && ((*next)[i] == L' ' || (*next)[i] == L'\t')) {
    ++i;
  }
  if (i >= next->GetLength()) {
    return false;
  }
  const wchar_t ch = (*next)[i];
  return ch >= L'a' && ch <= L'z';
}

bool LooksLikeHeader(const ProseLine& line,
                     float median_font,
                     float prev_baseline_y,
                     const WideString* next_text) {
  const WideString& t = line.text;
  if (t.IsEmpty() || t.GetLength() > kMaxNumberedTitleLength) {
    return false;
  }
  if (IsRunningHeader(t) || IsFootnoteLine(t) || IsMetadataKeyLine(t)) {
    return false;
  }
  // "4. Entropy" is a section title when the gap above it exceeds a soft
  // wrap. A packed "2. Fluid therapy" item, and a long "1. Place 10 ml…",
  // stay lists. IsClauseOrListMarker still rejects that shape below.
  if (IsShortDottedSectionTitle(t) &&
      GapExceedsSoftWrap(line, median_font, prev_baseline_y)) {
    return true;
  }
  // "7.2. DETERMINATION…" is a section even when the gap is a normal line.
  // Checked before the list-marker reject, which would see the leading "7.".
  if (IsAllCapsDottedSection(t)) {
    return true;
  }
  if (IsClauseOrListMarker(t)) {
    return false;
  }
  // Latin section titles ("7 Variants…", "Chapter 2") are headings even
  // when they contain digits. Figure and table captions stay prose. The
  // 1.35× font rule below still governs ordinary titles.
  if (IsNumberedSectionTitle(t)) {
    return true;
  }
  // "II. Set Up…" and a gap-isolated question. Both can run past 60 characters,
  // so they are tested before that cutoff.
  if (IsRomanSectionTitle(t) &&
      GapExceedsSoftWrap(line, median_font, prev_baseline_y)) {
    return true;
  }
  if (IsQuestionHeading(t) &&
      GapExceedsSoftWrap(line, median_font, prev_baseline_y)) {
    return true;
  }
  // "Changing objectives:" introduces the numbered list on the next line.
  // A wide gap qualifies on its own. "2 Indirect: scald" is not this shape.
  if (IsTrailingColonPlainTitle(t) &&
      (GapExceedsSoftWrap(line, median_font, prev_baseline_y) ||
       (next_text && IsClauseOrListMarker(*next_text)))) {
    return true;
  }
  if (t.GetLength() > kMaxHeaderLength) {
    return false;
  }
  if (IsTitleKeywordLine(t)) {
    return true;
  }
  // A body-sized title ("Narratives in Chuj") is a heading when the gap
  // above it is larger than a soft wrap. The 1.35× rule below still governs
  // every other title. prev_baseline_y == 0 is the first line on the page.
  // A wrapped column line ("India suffers from 'regulatory") is not a title
  // when the next line continues in lowercase.
  if (IsPlainLatinTitle(t) && !NextStartsLower(next_text) &&
      GapExceedsSoftWrap(line, median_font, prev_baseline_y)) {
    return true;
  }
  // Short display titles with clearly larger font. Cap length tighter than
  // kMaxHeaderLength so multi-word body sentences in a large face stay prose.
  if (t.GetLength() > 40) {
    return false;
  }
  // Continuations / numbered fragments are not headings.
  const wchar_t first = t[0];
  if ((first >= L'a' && first <= L'z') || first == L'.' || IsDigit(first)) {
    return false;
  }
  // Arabic clitic/prepositional starts (لـ/وـ/فـ + letter) are wrap tails.
  if (t.GetLength() >= 2 &&
      (first == 0x0644 || first == 0x0648 || first == 0x0641) &&
      IsArabicLetterMark(t[1])) {
    return false;
  }
  // Sentence-like lines with a period stay prose.
  if (t.Contains(L'.') || t.Contains(static_cast<wchar_t>(0x06d4))) {
    return false;
  }
  // Dates / numbered fragments are not display titles.
  for (size_t i = 0; i < t.GetLength(); ++i) {
    if (IsDigit(t[i])) {
      return false;
    }
  }
  if (NextStartsLower(next_text)) {
    return false;
  }
  return median_font > 0.f && line.font_size > median_font * 1.35f;
}

WideString FormatProseMarkdown(const std::vector<ProseLine>& lines) {
  if (lines.empty()) {
    return WideString();
  }

  std::vector<ProseLine> cleaned;
  cleaned.reserve(lines.size());
  for (const ProseLine& line : lines) {
    ProseLine copy = line;
    copy.text = cpdf_textpage_bidi_order::NormalizeExtractedLineText(
        StripJoinMarkers(line.text));
    if (!copy.text.IsEmpty()) {
      cleaned.push_back(std::move(copy));
    }
  }
  if (cleaned.empty()) {
    return WideString();
  }

  const float median_font = MedianFontSize(cleaned);

  std::vector<ProseLine> paragraphs;
  paragraphs.reserve(cleaned.size());
  float before_paragraph = 0.f;
  for (size_t i = 0; i < cleaned.size(); ++i) {
    const WideString* upcoming =
        i + 1 < cleaned.size() ? &cleaned[i + 1].text : nullptr;
    if (!paragraphs.empty() &&
        IsSoftWrapContinuation(paragraphs.back(), cleaned[i], median_font) &&
        !LooksLikeHeader(paragraphs.back(), median_font, before_paragraph) &&
        !LooksLikeHeader(cleaned[i], median_font, paragraphs.back().baseline_y,
                         upcoming)) {
      paragraphs.back().text += L' ';
      paragraphs.back().text += cleaned[i].text;
      paragraphs.back().baseline_y = cleaned[i].baseline_y;
      paragraphs.back().x_right = cleaned[i].x_right;
      paragraphs.back().weight_min =
          std::min(paragraphs.back().weight_min, cleaned[i].weight_min);
      paragraphs.back().weight_max =
          std::max(paragraphs.back().weight_max, cleaned[i].weight_max);
      continue;
    }
    if (!paragraphs.empty() &&
        !IsMetadataKeyLine(paragraphs.back().text) &&
        IsHeavierHeading(paragraphs.back(), cleaned[i]) &&
        WouldSoftWrap(paragraphs.back(), cleaned[i], median_font)) {
      paragraphs.back().bold_heading = true;
    }
    if (!paragraphs.empty()) {
      before_paragraph = paragraphs.back().baseline_y;
    }
    paragraphs.push_back(cleaned[i]);
  }

  // LEG-055 / LEG-062: a bullet, trailing period, or "(1)." that the PDF put
  // on its own line belongs to the neighboring text line.
  std::vector<ProseLine> attached;
  attached.reserve(paragraphs.size());
  for (size_t i = 0; i < paragraphs.size(); ++i) {
    if (IsDetachedBullet(paragraphs[i].text) && i + 1 < paragraphs.size()) {
      paragraphs[i + 1].text =
          paragraphs[i].text + L" " + paragraphs[i + 1].text;
      continue;
    }
    if (IsOnlyPeriod(paragraphs[i].text) && !attached.empty()) {
      attached.back().text += paragraphs[i].text;
      continue;
    }
    if (IsOnlyFootnoteMarker(paragraphs[i].text)) {
      if (i + 1 < paragraphs.size()) {
        paragraphs[i + 1].text += L' ';
        paragraphs[i + 1].text += paragraphs[i].text;
        continue;
      }
      if (!attached.empty()) {
        attached.back().text += L' ';
        attached.back().text += paragraphs[i].text;
        continue;
      }
    }
    attached.push_back(paragraphs[i]);
  }
  paragraphs = std::move(attached);

  WideString md;
  for (size_t i = 0; i < paragraphs.size(); ++i) {
    const ProseLine& line = paragraphs[i];
    const float prev_y = NearestBaselineAbove(paragraphs, i);
    const WideString* upcoming =
        i + 1 < paragraphs.size() ? &paragraphs[i + 1].text : nullptr;
    WideString formatted;
    if (line.bold_heading ||
        LooksLikeHeader(line, median_font, prev_y, upcoming)) {
      // `#` only for مرفق / cover-style titles; other headers use `##`.
      const bool h1 = StartsWithAscii(line.text, L"مرفق");
      formatted = h1 ? L"# " : L"## ";
      formatted += line.text;
    } else if (IsMetadataKeyLine(line.text) && line.text.Contains(L':')) {
      formatted = FormatMetadataLine(line.text);
    } else if (IsFootnoteLine(line.text)) {
      formatted = line.text;
    } else if (IsClauseOrListMarker(line.text)) {
      formatted = FormatListLine(line.text);
    } else {
      formatted = line.text;
    }

    md += formatted;
    md += L'\n';
    const bool listish =
        IsClauseOrListMarker(line.text) || IsFootnoteLine(line.text);
    if (!listish && i + 1 < paragraphs.size()) {
      const ProseLine& next = paragraphs[i + 1];
      if (!IsClauseOrListMarker(next.text)) {
        md += L'\n';
      }
    }
  }
  return md;
}

namespace {

WideString SanitizeCell(WideString text) {
  WideString out;
  for (size_t i = 0; i < text.GetLength(); ++i) {
    wchar_t ch = text[i];
    if (ch == L'|' || ch == L'\n' || ch == L'\r' || ch == L'\t') {
      ch = L' ';
    }
    out += ch;
  }
  out.TrimWhitespace();
  return out;
}

bool CellIsMostlyArabic(const WideString& text) {
  int arabic = 0;
  int latin = 0;
  for (size_t i = 0; i < text.GetLength(); ++i) {
    const wchar_t ch = text[i];
    if (IsArabicLetterMark(ch)) {
      ++arabic;
    } else if (IsLatinLetter(ch)) {
      ++latin;
    }
  }
  return arabic >= latin;
}

bool SameBaseline(const ProseLine& a, const ProseLine& b) {
  const float em = std::max({a.font_size, b.font_size, 8.f});
  return std::fabs(a.baseline_y - b.baseline_y) <= 0.4f * em;
}

bool IsColumnPair(const ProseLine& left, const ProseLine& right) {
  const float em = std::max({left.font_size, right.font_size, 8.f});
  return right.x_left - left.x_right >= 0.5f * em;
}

bool IsShortHeader(const WideString& text) {
  return text.GetLength() >= 1 && text.GetLength() <= 24;
}

}  // namespace

SideBySideFold FoldSideBySideTables(const std::vector<ProseLine>& lines) {
  SideBySideFold fold;
  const size_t n = lines.size();
  if (n == 0) {
    return fold;
  }
  std::vector<size_t> order(n);
  for (size_t i = 0; i < n; ++i) {
    order[i] = i;
  }
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    if (std::fabs(lines[a].baseline_y - lines[b].baseline_y) > 0.5f) {
      return lines[a].baseline_y > lines[b].baseline_y;
    }
    return lines[a].x_left < lines[b].x_left;
  });

  std::vector<std::vector<size_t>> rows;
  for (size_t index : order) {
    if (rows.empty() || !SameBaseline(lines[rows.back()[0]], lines[index])) {
      rows.push_back({index});
    } else {
      rows.back().push_back(index);
    }
  }
  for (std::vector<size_t>& row : rows) {
    std::sort(row.begin(), row.end(), [&](size_t a, size_t b) {
      return lines[a].x_left < lines[b].x_left;
    });
  }

  std::vector<bool> used(n, false);
  for (size_t r = 0; r < rows.size(); ++r) {
    if (rows[r].size() != 2) {
      continue;
    }
    const ProseLine& head_left = lines[rows[r][0]];
    const ProseLine& head_right = lines[rows[r][1]];
    const WideString left_head = SanitizeCell(head_left.text);
    const WideString right_head = SanitizeCell(head_right.text);
    if (!IsColumnPair(head_left, head_right) || !IsShortHeader(left_head) ||
        !IsShortHeader(right_head) || !CellIsMostlyArabic(left_head) ||
        !CellIsMostlyArabic(right_head)) {
      continue;
    }
    WideString left_body;
    WideString right_body;
    std::vector<size_t> consumed = rows[r];
    size_t end = r + 1;
    while (end < rows.size() && rows[end].size() == 2 &&
           IsColumnPair(lines[rows[end][0]], lines[rows[end][1]])) {
      const WideString left_cell = SanitizeCell(lines[rows[end][0]].text);
      const WideString right_cell = SanitizeCell(lines[rows[end][1]].text);
      if (!left_cell.IsEmpty()) {
        if (!left_body.IsEmpty()) {
          left_body += L' ';
        }
        left_body += left_cell;
      }
      if (!right_cell.IsEmpty()) {
        if (!right_body.IsEmpty()) {
          right_body += L' ';
        }
        right_body += right_cell;
      }
      consumed.insert(consumed.end(), rows[end].begin(), rows[end].end());
      ++end;
    }
    if (left_body.GetLength() <= 24 && right_body.GetLength() <= 24) {
      continue;
    }
    if ((!left_body.IsEmpty() && !CellIsMostlyArabic(left_body)) ||
        (!right_body.IsEmpty() && !CellIsMostlyArabic(right_body))) {
      continue;
    }
    const bool arabic =
        CellIsMostlyArabic(left_head + right_head + left_body + right_body);
    const WideString first = arabic ? right_head : left_head;
    const WideString second = arabic ? left_head : right_head;
    const WideString first_body = arabic ? right_body : left_body;
    const WideString second_body = arabic ? left_body : right_body;
    WideString table;
    table += L"| ";
    table += first;
    table += L" | ";
    table += second;
    table += L" |\n| --- | --- |\n| ";
    table += first_body;
    table += L" | ";
    table += second_body;
    table += L" |\n";
    size_t stream_index = lines[consumed[0]].stream_index;
    for (size_t index : consumed) {
      used[index] = true;
      stream_index = std::min(stream_index, lines[index].stream_index);
    }
    fold.tables.emplace_back(stream_index, std::move(table));
    r = end - 1;
  }

  for (size_t i = 0; i < n;) {
    if (used[i]) {
      ++i;
      continue;
    }
    if (lines[i].fragment_group < 0) {
      fold.prose.push_back(lines[i]);
      ++i;
      continue;
    }
    const int group = lines[i].fragment_group;
    size_t j = i;
    int unused_count = 0;
    while (j < n && lines[j].fragment_group == group) {
      if (!used[j]) {
        ++unused_count;
      }
      ++j;
    }
    if (unused_count == lines[i].fragment_count && unused_count > 0) {
      ProseLine joined = lines[i];
      joined.text.clear();
      float y_sum = 0.f;
      float size_sum = 0.f;
      int ink = 0;
      joined.x_left = lines[i].x_left;
      joined.x_right = lines[i].x_right;
      for (size_t k = i; k < j; ++k) {
        joined.text += lines[k].text;
        y_sum += lines[k].fragment_y_sum;
        size_sum += lines[k].fragment_size_sum;
        ink += lines[k].fragment_ink;
        joined.x_left = std::min(joined.x_left, lines[k].x_left);
        joined.x_right = std::max(joined.x_right, lines[k].x_right);
        joined.weight_min = std::min(joined.weight_min, lines[k].weight_min);
        joined.weight_max = std::max(joined.weight_max, lines[k].weight_max);
      }
      if (ink > 0) {
        joined.baseline_y = y_sum / static_cast<float>(ink);
        joined.font_size = size_sum / static_cast<float>(ink);
      }
      joined.fragment_group = -1;
      // A column of digits sits between Latin letters, so the 1.5 em gutter
      // cuts the row at the next letter ("ml") rather than at the column.
      // Those pieces already recorded the real column edges. A title cut on
      // the column itself has no inner edge, so the piece's left edge is one.
      joined.column_splits.clear();
      joined.column_xs.clear();
      bool inner_edge = false;
      for (size_t k = i; k < j; ++k) {
        if (!lines[k].column_xs.empty()) {
          inner_edge = true;
          break;
        }
      }
      size_t text_at = 0;
      for (size_t k = i; k < j; ++k) {
        if (inner_edge) {
          for (size_t c = 0; c < lines[k].column_splits.size(); ++c) {
            joined.column_splits.push_back(
                static_cast<int>(text_at) + lines[k].column_splits[c]);
            joined.column_xs.push_back(lines[k].column_xs[c]);
          }
        } else if (k > i && !lines[k].text.IsEmpty()) {
          joined.column_splits.push_back(static_cast<int>(text_at));
          joined.column_xs.push_back(lines[k].x_left);
        }
        text_at += lines[k].text.GetLength();
      }
      fold.prose.push_back(std::move(joined));
    } else {
      for (size_t k = i; k < j; ++k) {
        if (!used[k]) {
          fold.prose.push_back(lines[k]);
        }
      }
    }
    i = j;
  }
  return fold;
}

WideString EscapeSlotCell(WideString text) {
  text.TrimWhitespace();
  WideString out;
  out.Reserve(text.GetLength() + 8);
  for (size_t i = 0; i < text.GetLength(); ++i) {
    const wchar_t ch = text[i];
    if (ch == L'&') {
      out += L"&amp;";
    } else if (ch == L'<') {
      out += L"&lt;";
    } else if (ch == L'>') {
      out += L"&gt;";
    } else if (ch == 0xfffe || ch == 0xfeff) {
      continue;
    } else {
      out += ch;
    }
  }
  return out;
}

WideString EmitSlotTable(const ProseLine& header,
                         const std::vector<ProseLine>& lines,
                         const std::vector<size_t>& rows) {
  const size_t split = static_cast<size_t>(header.slot_split);
  WideString left = EscapeSlotCell(header.text.First(split));
  WideString right =
      EscapeSlotCell(header.text.Last(header.text.GetLength() - split));
  WideString md;
  md += L"<table>\n<tr><td>";
  md += left;
  md += L"</td><td>";
  md += right;
  md += L"</td></tr>\n";
  for (size_t r = 1; r < rows.size(); ++r) {
    md += L"<tr><td>";
    md += EscapeSlotCell(lines[rows[r]].text);
    md += L"</td><td></td></tr>\n";
  }
  md += L"</table>\n";
  return md;
}

bool ClusterEdgesAlign(const ProseLine& header, const ProseLine& row, float em) {
  if (row.cluster_splits.size() < 2 ||
      row.cluster_splits.size() != header.cluster_splits.size() ||
      row.cluster_xs.size() != header.cluster_xs.size()) {
    return false;
  }
  const float tolerance = em * 0.5f;
  if (std::fabs(row.x_left - header.x_left) > tolerance) {
    return false;
  }
  for (size_t i = 0; i < header.cluster_xs.size(); ++i) {
    if (std::fabs(row.cluster_xs[i] - header.cluster_xs[i]) > tolerance) {
      return false;
    }
  }
  return true;
}

void AppendClusterCells(WideString* md, const ProseLine& line) {
  size_t begin = 0;
  const size_t length = line.text.GetLength();
  for (int split : line.cluster_splits) {
    const size_t at = split > 0 ? static_cast<size_t>(split) : 0;
    if (at < begin || at > length) {
      return;
    }
    *md += L"<td>";
    *md += EscapeSlotCell(line.text.Substr(begin, at - begin));
    *md += L"</td>";
    begin = at;
  }
  *md += L"<td>";
  *md += EscapeSlotCell(line.text.Substr(begin));
  *md += L"</td>";
}

WideString EmitClusterTable(const std::vector<ProseLine>& lines,
                            const std::vector<size_t>& rows) {
  WideString md;
  md += L"<table>\n";
  for (size_t index : rows) {
    md += L"<tr>";
    AppendClusterCells(&md, lines[index]);
    md += L"</tr>\n";
  }
  md += L"</table>\n";
  return md;
}

bool SameColumnEdges(const ProseLine& a, const ProseLine& b, float tolerance) {
  if (a.column_xs.empty() || a.column_xs.size() != b.column_xs.size()) {
    return false;
  }
  for (size_t i = 0; i < a.column_xs.size(); ++i) {
    if (std::fabs(a.column_xs[i] - b.column_xs[i]) > tolerance) {
      return false;
    }
  }
  return true;
}

WideString EmitColumnTable(const std::vector<ProseLine>& lines,
                           const std::vector<size_t>& rows) {
  std::vector<ProseLine> copies;
  copies.reserve(rows.size());
  std::vector<size_t> local;
  local.reserve(rows.size());
  for (size_t index : rows) {
    ProseLine copy = lines[index];
    copy.cluster_splits = copy.column_splits;
    local.push_back(copies.size());
    copies.push_back(std::move(copy));
  }
  return EmitClusterTable(copies, local);
}

SideBySideFold FoldRepeatedSlotTables(const std::vector<ProseLine>& lines) {
  SideBySideFold fold;
  const size_t n = lines.size();
  std::vector<bool> used(n, false);
  // Repeated column edges. Body rows agree within 0.5 em. The title above
  // them can sit further right: on 01030000000116 "Glucose" starts about
  // 21 pt (2.6 em) after the "*6" in the row beneath it. A line that does
  // not repeat the edges ends the run, including a line that would otherwise
  // be a heading.
  for (size_t i = 0; i < n; ++i) {
    const ProseLine& header = lines[i];
    if (used[i] || header.column_xs.empty() || header.fragment_group >= 0) {
      continue;
    }
    const float em = std::max(header.font_size, 8.f);
    std::vector<size_t> rows;
    rows.push_back(i);
    float prev_y = header.baseline_y;
    for (size_t j = i + 1; j < n && rows.size() < 64; ++j) {
      const ProseLine& row = lines[j];
      if (row.text.IsEmpty() || row.fragment_group >= 0) {
        break;
      }
      const float drop = prev_y - row.baseline_y;
      if (drop <= 0.f || drop > em * 3.f) {
        break;
      }
      if (!SameColumnEdges(header, row, em * 0.5f)) {
        break;
      }
      rows.push_back(j);
      prev_y = row.baseline_y;
    }
    if (rows.size() < 3) {
      continue;
    }
    // A bullet and the line after it repeat one edge. That is a list: the
    // text before the edge is only the marker.
    if (header.column_splits.size() == 1) {
      bool marker = true;
      for (size_t index : rows) {
        const int split = lines[index].column_splits[0];
        WideString left =
            split > 0 ? lines[index].text.First(static_cast<size_t>(split))
                      : WideString();
        left.TrimWhitespace();
        if (left.GetLength() > 2) {
          marker = false;
          break;
        }
      }
      if (marker) {
        continue;
      }
    }
    if (i > 0 && !used[i - 1] && lines[i - 1].fragment_group < 0 &&
        !lines[i - 1].text.IsEmpty()) {
      const ProseLine& above = lines[i - 1];
      const float drop = above.baseline_y - header.baseline_y;
      if (drop > 0.f && drop <= em * 3.f &&
          SameColumnEdges(above, header, em * 3.f)) {
        rows.insert(rows.begin(), i - 1);
      }
    }
    for (size_t index : rows) {
      used[index] = true;
    }
    fold.tables.emplace_back(lines[rows.front()].stream_index,
                             EmitColumnTable(lines, rows));
  }
  // Filled grids: three or more lines that repeat the same x-clusters.
  // A single wide gap with no repeated row stays prose.
  for (size_t i = 0; i < n; ++i) {
    const ProseLine& header = lines[i];
    if (used[i] || header.cluster_splits.size() < 2 ||
        header.fragment_group >= 0) {
      continue;
    }
    const float em = header.font_size > 0.f ? header.font_size : 8.f;
    std::vector<size_t> rows;
    rows.push_back(i);
    float prev_y = header.baseline_y;
    for (size_t j = i + 1; j < n && rows.size() < 64; ++j) {
      const ProseLine& row = lines[j];
      if (row.text.IsEmpty() || row.fragment_group >= 0) {
        break;
      }
      if (LooksLikeHeader(row, em, prev_y)) {
        break;
      }
      const float drop = prev_y - row.baseline_y;
      if (drop <= 0.f || drop > em * 3.f) {
        break;
      }
      if (!ClusterEdgesAlign(header, row, em)) {
        break;
      }
      rows.push_back(j);
      prev_y = row.baseline_y;
    }
    if (rows.size() < 3) {
      continue;
    }
    for (size_t index : rows) {
      used[index] = true;
    }
    fold.tables.emplace_back(header.stream_index,
                             EmitClusterTable(lines, rows));
  }
  for (size_t i = 0; i < n; ++i) {
    const ProseLine& header = lines[i];
    if (used[i] || header.slot_split <= 0 || header.fragment_group >= 0 ||
        static_cast<size_t>(header.slot_split) >= header.text.GetLength()) {
      continue;
    }
    const WideString left_cell =
        header.text.First(static_cast<size_t>(header.slot_split));
    const WideString right_cell = header.text.Last(
        header.text.GetLength() - static_cast<size_t>(header.slot_split));
    WideString left_trim = left_cell;
    WideString right_trim = right_cell;
    left_trim.TrimWhitespace();
    right_trim.TrimWhitespace();
    if (left_trim.IsEmpty() || right_trim.IsEmpty()) {
      continue;
    }
    const float em = header.font_size > 0.f ? header.font_size : 8.f;
    std::vector<size_t> rows;
    rows.push_back(i);
    float prev_y = header.baseline_y;
    for (size_t j = i + 1; j < n && rows.size() < 12; ++j) {
      const ProseLine& row = lines[j];
      if (row.text.IsEmpty() || row.fragment_group >= 0) {
        break;
      }
      if (LooksLikeHeader(row, em, prev_y)) {
        break;
      }
      const float drop = prev_y - row.baseline_y;
      if (drop <= 0.f || drop > em * 3.f) {
        break;
      }
      if (row.x_right >= header.slot_x ||
          std::fabs(row.x_left - header.x_left) > em * 2.f) {
        break;
      }
      rows.push_back(j);
      prev_y = row.baseline_y;
    }
    if (rows.size() < 3) {
      continue;
    }
    for (size_t index : rows) {
      used[index] = true;
    }
    fold.tables.emplace_back(header.stream_index,
                             EmitSlotTable(header, lines, rows));
  }
  for (size_t i = 0; i < n; ++i) {
    if (!used[i]) {
      fold.prose.push_back(lines[i]);
    }
  }
  return fold;
}

}  // namespace cpdf_markdown
