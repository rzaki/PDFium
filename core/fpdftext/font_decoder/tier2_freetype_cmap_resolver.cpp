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
    return UniqueWesternDigitForGlyphIndex(face, target_glyph_index);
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
