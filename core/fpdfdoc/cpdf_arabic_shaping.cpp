// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdfdoc/cpdf_arabic_shaping.h"

#include <algorithm>
#include <memory>

#include "build/build_config.h"

#if defined(USE_SYSTEM_ICUUC)
#if defined(COMPILER_MSVC)
#include <um/icu.h>
#else
#include <unicode/ubidi.h>
#include <unicode/uchar.h>
#include <unicode/ushape.h>
#endif
#else
#include "third_party/icu/source/common/unicode/ubidi.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/ushape.h"
#endif

namespace fpdfdoc {

namespace {

struct UBiDiDeleter {
  void operator()(UBiDi* bidi) const {
    if (bidi) {
      ubidi_close(bidi);
    }
  }
};

using ScopedUBiDi = std::unique_ptr<UBiDi, UBiDiDeleter>;

bool IsArabicOrRtlCodePoint(uint32_t ch) {
  return (ch >= 0x0590 && ch <= 0x08FF) || (ch >= 0xFB1D && ch <= 0xFEFF);
}

// Restores ICU u_shapeArabic's spacing Presentation Forms-B tashkeel
// (U+FE70..U+FE7F) back to zero-width combining marks (U+064B..U+0652) so
// they overlay their preceding base glyph cleanly and extract back without
// introducing stray spaces or tatweels.
UChar RestoreCombiningTashkeel(UChar ch) {
  switch (ch) {
    case 0xFE70:
    case 0xFE71:
      return 0x064B;
    case 0xFE72:
      return 0x064C;
    case 0xFE74:
      return 0x064D;
    case 0xFE76:
    case 0xFE77:
      return 0x064E;
    case 0xFE78:
    case 0xFE79:
      return 0x064F;
    case 0xFE7A:
    case 0xFE7B:
      return 0x0650;
    case 0xFE7C:
    case 0xFE7D:
      return 0x0651;
    case 0xFE7E:
    case 0xFE7F:
      return 0x0652;
    default:
      return ch;
  }
}

void ShapeSegment(WideStringView segment, WideString* out) {
  if (segment.IsEmpty()) {
    return;
  }
  if (!ContainsArabicOrRtl(segment)) {
    *out += segment;
    return;
  }

  std::vector<UChar> src;
  src.reserve(segment.GetLength());
  for (wchar_t ch : segment) {
    src.push_back(static_cast<UChar>(ch));
  }

  constexpr uint32_t kShapeOptions =
      U_SHAPE_LETTERS_SHAPE | U_SHAPE_LENGTH_GROW_SHRINK |
      U_SHAPE_TEXT_DIRECTION_LOGICAL;

  std::vector<UChar> dst(src.size() + 16, 0);
  UErrorCode status = U_ZERO_ERROR;
  int32_t out_len = u_shapeArabic(src.data(), static_cast<int32_t>(src.size()),
                                  dst.data(), static_cast<int32_t>(dst.size()),
                                  kShapeOptions, &status);
  if (status == U_BUFFER_OVERFLOW_ERROR && out_len > 0) {
    dst.resize(static_cast<size_t>(out_len) + 1, 0);
    status = U_ZERO_ERROR;
    out_len = u_shapeArabic(src.data(), static_cast<int32_t>(src.size()),
                            dst.data(), static_cast<int32_t>(dst.size()),
                            kShapeOptions, &status);
  }
  if (U_FAILURE(status) || out_len < 0) {
    *out += segment;
    return;
  }

  for (int32_t i = 0; i < out_len; ++i) {
    *out += static_cast<wchar_t>(RestoreCombiningTashkeel(dst[i]));
  }
}

}  // namespace

bool ContainsArabicOrRtl(WideStringView text) {
  for (wchar_t ch : text) {
    if (IsArabicOrRtlCodePoint(static_cast<uint32_t>(ch))) {
      return true;
    }
  }
  return false;
}

bool ContainsArabicOrRtl(pdfium::span<const uint16_t> chars) {
  for (uint16_t ch : chars) {
    if (IsArabicOrRtlCodePoint(ch)) {
      return true;
    }
  }
  return false;
}

WideString ShapeArabicForDisplay(WideStringView logical_text) {
  if (logical_text.IsEmpty() || !ContainsArabicOrRtl(logical_text)) {
    return WideString(logical_text);
  }

  WideString result;
  result.Reserve(logical_text.GetLength());

  size_t seg_start = 0;
  for (size_t i = 0; i < logical_text.GetLength(); ++i) {
    wchar_t ch = logical_text[i];
    if (ch == L'\r' || ch == L'\n') {
      if (i > seg_start) {
        ShapeSegment(logical_text.Substr(seg_start, i - seg_start), &result);
      }
      result += ch;
      seg_start = i + 1;
    }
  }
  if (seg_start < logical_text.GetLength()) {
    ShapeSegment(logical_text.Substr(seg_start), &result);
  }
  return result;
}

std::vector<VisualWordOrder> ReorderVisualLineWords(
    pdfium::span<const uint16_t> logical_chars) {
  std::vector<VisualWordOrder> result;
  result.reserve(logical_chars.size());
  if (logical_chars.empty()) {
    return result;
  }

  auto build_identity = [&]() {
    result.clear();
    for (size_t i = 0; i < logical_chars.size(); ++i) {
      result.push_back({i, logical_chars[i]});
    }
    return result;
  };

  if (!ContainsArabicOrRtl(logical_chars)) {
    return build_identity();
  }

  std::vector<UChar> chars(logical_chars.begin(), logical_chars.end());
  ScopedUBiDi bidi(ubidi_open());
  if (!bidi) {
    return build_identity();
  }

  ubidi_setReorderingOptions(bidi.get(), UBIDI_OPTION_REMOVE_CONTROLS);

  UErrorCode status = U_ZERO_ERROR;
  ubidi_setPara(bidi.get(), chars.data(), static_cast<int32_t>(chars.size()),
                UBIDI_DEFAULT_RTL, nullptr, &status);
  if (U_FAILURE(status)) {
    return build_identity();
  }

  const int32_t visual_len = ubidi_getResultLength(bidi.get());
  if (visual_len <= 0) {
    return result;
  }

  std::vector<int32_t> visual_map(static_cast<size_t>(visual_len), -1);
  ubidi_getVisualMap(bidi.get(), visual_map.data(), &status);
  if (U_FAILURE(status)) {
    return build_identity();
  }

  std::vector<UBiDiLevel> visual_levels;
  visual_levels.reserve(visual_map.size());
  for (int32_t logical_idx : visual_map) {
    if (logical_idx < 0 ||
        static_cast<size_t>(logical_idx) >= logical_chars.size()) {
      continue;
    }
    const size_t src_idx = static_cast<size_t>(logical_idx);
    const UBiDiLevel level = ubidi_getLevelAt(bidi.get(), logical_idx);
    uint16_t ch = logical_chars[src_idx];
    if ((level & 1) != 0) {
      ch = static_cast<uint16_t>(u_charMirror(static_cast<UChar32>(ch)));
    }
    result.push_back({src_idx, ch});
    visual_levels.push_back(level);
  }

  // Keep combining marks immediately after their base character in RTL runs
  // (equivalent to UBIDI_KEEP_BASE_COMBINING) so zero-width Arabic diacritics
  // render over their preceding base glyph in left-to-right PDF Tj streams.
  size_t i = 0;
  while (i < result.size()) {
    if ((visual_levels[i] & 1) != 0 &&
        u_charType(static_cast<UChar32>(result[i].visual_char)) ==
            U_NON_SPACING_MARK) {
      size_t j = i;
      while (j < result.size() && (visual_levels[j] & 1) != 0 &&
             u_charType(static_cast<UChar32>(result[j].visual_char)) ==
                 U_NON_SPACING_MARK) {
        ++j;
      }
      if (j < result.size() && (visual_levels[j] & 1) != 0 &&
          result[j].source_index < result[j - 1].source_index) {
        std::reverse(result.begin() + static_cast<ptrdiff_t>(i),
                     result.begin() + static_cast<ptrdiff_t>(j + 1));
        i = j + 1;
        continue;
      }
      i = j;
      continue;
    }
    ++i;
  }

  return result;
}

WideString ShapeAndReorderLineForPdf(WideStringView logical_line) {
  WideString shaped = ShapeArabicForDisplay(logical_line);
  if (shaped.IsEmpty() || !ContainsArabicOrRtl(shaped.AsStringView())) {
    return shaped;
  }

  std::vector<uint16_t> chars;
  chars.reserve(shaped.GetLength());
  for (wchar_t ch : shaped) {
    chars.push_back(static_cast<uint16_t>(ch));
  }

  std::vector<VisualWordOrder> ordered = ReorderVisualLineWords(chars);
  WideString out;
  out.Reserve(ordered.size());
  for (const auto& entry : ordered) {
    out += static_cast<wchar_t>(entry.visual_char);
  }
  return out;
}

}  // namespace fpdfdoc
