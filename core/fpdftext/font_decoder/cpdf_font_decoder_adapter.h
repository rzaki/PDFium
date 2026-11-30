// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_CPDF_FONT_DECODER_ADAPTER_H_
#define CORE_FPDFTEXT_FONT_DECODER_CPDF_FONT_DECODER_ADAPTER_H_

#include <map>
#include <memory>
#include <utility>

#include "core/fpdftext/font_decoder/font_decoder_cascade.h"
#include "core/fpdftext/font_decoder/font_decoder_types.h"
#include "core/fpdftext/font_decoder/outline_signature.h"

class CPDF_Font;

namespace pdfium_font_decoder {

class SystemFontOutlineMatcher;

// True when ToUnicode may be replaced by the font program or an outline
// match even in a symbolic font: digits, Arabic letters and presentation
// forms, and blank or placeholder values (space, controls, U+FFFD, private
// use) that mark a missing mapping. Real symbols such as U+2212 are kept
// (LEG-011).
bool IsOutlineReplaceableToUnicode(wchar_t tounicode);

// Replaces a single-codepoint ToUnicode value when the font program or an
// outline match disagrees with it. Multi-codepoint values are returned as-is.
// A lam-alef ligature outline match is returned as lam plus alef.
// A font-program answer of the same class (digit or non-digit) wins over the
// outline match.
WideString ApplyDisplayConflictPolicy(
    const WideString& tounicode,
    const std::optional<wchar_t>& program_unicode,
    const std::optional<wchar_t>& outline_unicode,
    bool symbolic_font = false);

// True when the glyph must be dropped from extracted text: ToUnicode named a
// single Arabic letter, nothing replaced it, and a confirmed reference font
// has no letter or digit at this glyph id.
bool ShouldDropOmittedGlyph(const WideString& tounicode,
                            const WideString& resolved,
                            bool reference_omits_glyph);

class CPDF_FontDecoderAdapter {
 public:
  CPDF_FontDecoderAdapter();
  ~CPDF_FontDecoderAdapter();

  CPDF_FontDecoderAdapter(const CPDF_FontDecoderAdapter&) = delete;
  CPDF_FontDecoderAdapter& operator=(const CPDF_FontDecoderAdapter&) = delete;

  DecodeResult Decode(CPDF_Font* font,
                      uint32_t char_code,
                      const CFX_FloatRect& bbox,
                      const CFX_PointF& origin);

  std::optional<wchar_t> ResolveFromFontProgram(CPDF_Font* font,
                                                uint32_t char_code);

  WideString ResolveDisplayCharacter(CPDF_Font* font,
                                     uint32_t char_code,
                                     const WideString& tounicode,
                                     bool rtl_context);

  WesternDigitTraceResult TraceWesternDigit(CPDF_Font* font,
                                            uint32_t char_code);

  // True when `ch` (the ToUnicode value of `char_code`) is a bracket whose
  // glyph the font program already draws mirrored. RTL emission must not
  // mirror such a character again. Returns false when the outline cannot be
  // read or its orientation is unclear.
  bool IsBracketGlyphPreMirrored(CPDF_Font* font,
                                 uint32_t char_code,
                                 wchar_t ch,
                                 bool x_flipped);

  IPatternRegistry* pattern_registry();

 private:
  void EnsureFontBound(CPDF_Font* font);

  DecodeRequest MakeRequest(CPDF_Font* font,
                            uint32_t char_code,
                            const CFX_FloatRect& bbox,
                            const CFX_PointF& origin);

  BracketShape DrawnBracketShape(CPDF_Font* font, uint32_t char_code);

  // Drawn bracket orientation per (font, glyph id).
  std::map<std::pair<const CPDF_Font*, uint32_t>, BracketShape> bracket_shapes_;
  std::unique_ptr<FontDecoderCascade> cascade_;
  std::unique_ptr<SystemFontOutlineMatcher> outline_matcher_;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_CPDF_FONT_DECODER_ADAPTER_H_
