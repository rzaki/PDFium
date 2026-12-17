// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/tier2_freetype_cmap_resolver.h"

#include "core/fxge/cfx_face.h"
#include "core/fxge/fx_fontencoding.h"

namespace pdfium_font_decoder {

namespace {

constexpr wchar_t kWesternDigitMin = L'0';
constexpr wchar_t kWesternDigitMax = L'9';

int ResolveGlyphIndex(const FontContext& context,
                      uint32_t char_code,
                      int glyph_index) {
  if (glyph_index > 0) {
    return glyph_index;
  }
  if (!context.face) {
    return -1;
  }
  return context.face->GetCharIndex(char_code);
}

std::optional<wchar_t> UniqueWesternDigitForGlyphIndex(CFX_Face* face,
                                                       int target_glyph_index) {
  if (!face || target_glyph_index <= 0) {
    return std::nullopt;
  }

  std::optional<wchar_t> unique_digit;
  int digit_count = 0;
  for (wchar_t cp = kWesternDigitMin; cp <= kWesternDigitMax; ++cp) {
    if (face->GetCharIndex(static_cast<uint32_t>(cp)) != target_glyph_index) {
      continue;
    }
    unique_digit = cp;
    ++digit_count;
    if (digit_count > 1) {
      return std::nullopt;
    }
  }
  if (digit_count == 1) {
    return unique_digit;
  }
  return std::nullopt;
}

// Post format 3 subsets store no glyph names. The Unicode cmap is the name.
// 'o' and 'O' are different letters, so both mapping to one glyph is ambiguous.
std::optional<wchar_t> UniqueLatinLetterForGlyphIndex(CFX_Face* face,
                                                     int target_glyph_index) {
  if (!face || target_glyph_index <= 0) {
    return std::nullopt;
  }
  std::optional<wchar_t> unique;
  int count = 0;
  auto consider = [&](uint32_t codepoint) {
    if (count > 1) {
      return;
    }
    if (face->GetCharIndex(codepoint) != target_glyph_index) {
      return;
    }
    unique = static_cast<wchar_t>(codepoint);
    ++count;
  };
  for (uint32_t cp = 'A'; cp <= 'Z'; ++cp) {
    consider(cp);
  }
  for (uint32_t cp = 'a'; cp <= 'z'; ++cp) {
    consider(cp);
  }
  if (count == 1) {
    return unique;
  }
  return std::nullopt;
}

}  // namespace

wchar_t CanonicalArabicCmapCodepoint(wchar_t codepoint) {
  if ((codepoint >= 0x0621 && codepoint <= 0x064A) ||
      (codepoint >= 0x0660 && codepoint <= 0x0669)) {
    return codepoint;
  }
  struct Span {
    wchar_t first;
    wchar_t last;
    wchar_t base;
  };
  // Same spans as the outline index. Lam-alef ligatures stay ligatures.
  static constexpr Span kSpans[] = {
      {0xFE80, 0xFE80, 0x0621}, {0xFE81, 0xFE82, 0x0622},
      {0xFE83, 0xFE84, 0x0623}, {0xFE85, 0xFE86, 0x0624},
      {0xFE87, 0xFE88, 0x0625}, {0xFE89, 0xFE8C, 0x0626},
      {0xFE8D, 0xFE8E, 0x0627}, {0xFE8F, 0xFE92, 0x0628},
      {0xFE93, 0xFE94, 0x0629}, {0xFE95, 0xFE98, 0x062A},
      {0xFE99, 0xFE9C, 0x062B}, {0xFE9D, 0xFEA0, 0x062C},
      {0xFEA1, 0xFEA4, 0x062D}, {0xFEA5, 0xFEA8, 0x062E},
      {0xFEA9, 0xFEAA, 0x062F}, {0xFEAB, 0xFEAC, 0x0630},
      {0xFEAD, 0xFEAE, 0x0631}, {0xFEAF, 0xFEB0, 0x0632},
      {0xFEB1, 0xFEB4, 0x0633}, {0xFEB5, 0xFEB8, 0x0634},
      {0xFEB9, 0xFEBC, 0x0635}, {0xFEBD, 0xFEC0, 0x0636},
      {0xFEC1, 0xFEC4, 0x0637}, {0xFEC5, 0xFEC8, 0x0638},
      {0xFEC9, 0xFECC, 0x0639}, {0xFECD, 0xFED0, 0x063A},
      {0xFED1, 0xFED4, 0x0641}, {0xFED5, 0xFED8, 0x0642},
      {0xFED9, 0xFEDC, 0x0643}, {0xFEDD, 0xFEE0, 0x0644},
      {0xFEE1, 0xFEE4, 0x0645}, {0xFEE5, 0xFEE8, 0x0646},
      {0xFEE9, 0xFEEC, 0x0647}, {0xFEED, 0xFEEE, 0x0648},
      {0xFEEF, 0xFEF0, 0x0649}, {0xFEF1, 0xFEF4, 0x064A},
      {0xFEF5, 0xFEF6, 0xFEF5}, {0xFEF7, 0xFEF8, 0xFEF7},
      {0xFEF9, 0xFEFA, 0xFEF9}, {0xFEFB, 0xFEFC, 0xFEFB},
  };
  for (const Span& span : kSpans) {
    if (codepoint >= span.first && codepoint <= span.last) {
      return span.base;
    }
  }
  return 0;
}

std::optional<wchar_t> AgreeArabicCmapHits(pdfium::span<const wchar_t> hits) {
  std::optional<wchar_t> agreed;
  for (wchar_t hit : hits) {
    const wchar_t base = CanonicalArabicCmapCodepoint(hit);
    if (!base) {
      continue;
    }
    if (!agreed.has_value()) {
      agreed = base;
    } else if (*agreed != base) {
      return std::nullopt;
    }
  }
  return agreed;
}

namespace {

std::optional<wchar_t> UniqueArabicForGlyphIndex(CFX_Face* face,
                                                 int target_glyph_index) {
  if (!face || target_glyph_index <= 0 ||
      !face->SelectCharMap(fxge::FontEncoding::kUnicode)) {
    return std::nullopt;
  }
  wchar_t agreed = 0;
  auto consider = [&](uint32_t codepoint) {
    if (agreed == 0xFFFF) {
      return;
    }
    if (face->GetCharIndex(codepoint) != target_glyph_index) {
      return;
    }
    const wchar_t base =
        CanonicalArabicCmapCodepoint(static_cast<wchar_t>(codepoint));
    if (!base) {
      return;
    }
    if (agreed == 0) {
      agreed = base;
    } else if (agreed != base) {
      agreed = 0xFFFF;
    }
  };
  for (uint32_t cp = 0x0621; cp <= 0x064A; ++cp) {
    consider(cp);
  }
  for (uint32_t cp = 0x0660; cp <= 0x0669; ++cp) {
    consider(cp);
  }
  for (uint32_t cp = 0xFE70; cp <= 0xFEFC; ++cp) {
    consider(cp);
  }
  if (agreed == 0 || agreed == 0xFFFF) {
    return std::nullopt;
  }
  return agreed;
}

std::optional<wchar_t> ReverseLookupGlyphIndex(CFX_Face* face,
                                               int target_glyph_index) {
  const size_t cmap_count = face->GetCharMapCount();
  for (size_t index = 0; index < cmap_count; ++index) {
    const CFX_Face::CharMapId id = face->GetCharMapIdByIndex(index);
    if (id != CFX_Face::kWindowsUnicodeCmapId &&
        id != CFX_Face::kMacRomanCmapId &&
        id != CFX_Face::kWindowsSymbolCmapId) {
      continue;
    }
    face->SetCharMapByIndex(index);
    if (auto match = UniqueWesternDigitForGlyphIndex(face, target_glyph_index)) {
      return match;
    }
  }

  if (face->SelectCharMap(fxge::FontEncoding::kUnicode)) {
    if (auto digit =
            UniqueWesternDigitForGlyphIndex(face, target_glyph_index)) {
      return digit;
    }
    // LEG-038: a subset font with no /ToUnicode still has a Unicode cmap.
    // Use it only when every hit is the same Arabic letter or Eastern digit.
    if (auto arabic = UniqueArabicForGlyphIndex(face, target_glyph_index)) {
      return arabic;
    }
    // Nameless Latin subsets (post format 3). A unique ASCII letter keeps
    // "o" from being rewritten as "0" by a later outline match.
    return UniqueLatinLetterForGlyphIndex(face, target_glyph_index);
  }

  return std::nullopt;
}

}  // namespace

Tier2FreetypeCmapResolver::Tier2FreetypeCmapResolver() = default;
Tier2FreetypeCmapResolver::~Tier2FreetypeCmapResolver() = default;

std::optional<wchar_t> Tier2FreetypeCmapResolver::Resolve(
    const FontContext& context,
    uint32_t char_code,
    int glyph_index) const {
  if (!context.face) {
    return std::nullopt;
  }

  if (auto cached = context.LookupCached(char_code)) {
    return cached;
  }

  const int resolved_glyph_index =
      ResolveGlyphIndex(context, char_code, glyph_index);
  if (resolved_glyph_index <= 0) {
    return std::nullopt;
  }

  return ReverseLookupGlyphIndex(context.face.Get(), resolved_glyph_index);
}

}  // namespace pdfium_font_decoder
