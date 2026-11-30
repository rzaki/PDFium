// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/tier1_glyph_name_resolver.h"

#include <charconv>
#include <string_view>

#include "core/fxge/cfx_face.h"
#include "core/fxge/fx_font.h"

namespace pdfium_font_decoder {

namespace {

bool IsGenericGlyphName(std::string_view name) {
  return name.empty() || name == ".notdef" || name == ".null" ||
         name == "nonmarkingreturn";
}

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

}  // namespace

Tier1GlyphNameResolver::Tier1GlyphNameResolver() = default;
Tier1GlyphNameResolver::~Tier1GlyphNameResolver() = default;

std::optional<wchar_t> Tier1GlyphNameResolver::UnicodeFromGlyphName(
    const char* name) {
  if (!name || IsGenericGlyphName(name)) {
    return std::nullopt;
  }

  std::string_view glyph_name(name);
  if (glyph_name.size() >= 7 && glyph_name.substr(0, 3) == "uni") {
    uint32_t codepoint = 0;
    const std::string_view hex = glyph_name.substr(3);
    auto [ptr, ec] = std::from_chars(hex.begin(), hex.end(), codepoint, 16);
    if (ec == std::errc{} && ptr == hex.end() && codepoint <= 0x10FFFF) {
      return static_cast<wchar_t>(codepoint);
    }
    return std::nullopt;
  }

  wchar_t adobe = UnicodeFromAdobeName(name);
  return adobe ? std::optional<wchar_t>(adobe) : std::nullopt;
}

std::optional<wchar_t> Tier1GlyphNameResolver::Resolve(
    const FontContext& context,
    uint32_t char_code,
    int glyph_index) const {
  if (!context.face) {
    return std::nullopt;
  }

  if (auto cached = context.LookupCached(char_code)) {
    return cached;
  }

  if (!context.face->HasGlyphNames()) {
    return std::nullopt;
  }

  const int resolved_glyph_index =
      ResolveGlyphIndex(context, char_code, glyph_index);
  if (resolved_glyph_index <= 0) {
    return std::nullopt;
  }

  ByteString glyph_name = context.face->GetGlyphName(
      static_cast<uint32_t>(resolved_glyph_index));
  return UnicodeFromGlyphName(glyph_name.c_str());
}

}  // namespace pdfium_font_decoder
