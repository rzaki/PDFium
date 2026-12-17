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
#include "core/fpdftext/font_decoder/system_font_outline_matcher.h"

class CFX_Face;
class CPDF_Font;

namespace pdfium_font_decoder {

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

// LEG-057: when /ToUnicode is ASCII digit `d` but the outline is the Eastern
// Arabic-Indic digit U+0660+(d-'0'), promote only if Western fails and Eastern
// strongly matches. Symbolic fonts are not promoted unless ToUnicode is blank.
// LEG-058: returns false for a symbolic Arabic text font whose outline is an
// exact value-preserving Eastern digit, so the caller can promote it. Symbol
// faces and fuzzy matches stay blocked.
// LEG-036: a custom encoding that stores a non-Arabic code for an Arabic glyph
// loses to an explicit Arabic glyph name (uni06xx / afii). Arabic ToUnicode
// and non-Arabic glyph names are left alone.
bool PreferArabicGlyphNameOverLegacyCode(wchar_t tounicode, wchar_t program);

// A glyph named "o" / uni006F whose ToUnicode is the digit 0 is the letter.
// A digit name (uni0030, "zero") is not a Latin letter and stays a digit.
bool PreferLatinLetterNameOverAsciiDigit(wchar_t tounicode, wchar_t program);

// True when a disagreeing program digit is just the glyph index, not a cmap.
bool IsIdentityGlyphDigit(wchar_t tounicode, wchar_t program, int glyph_index);

// A Latin name or cmap hit may confirm that letter or replace an ASCII digit.
// It must not replace Arabic, a symbol, or a different letter.
bool LatinProgramApplies(wchar_t tounicode, wchar_t program);

bool SymbolicFontBlocksEasternDigitPromotion(
    bool symbolic_font,
    bool maps_arabic_letter,
    bool symbol_face,
    const SystemFontOutlineMatcher::Result& match,
    wchar_t tounicode);

std::optional<wchar_t> TryPromoteAsciiDigitToEastern(
    wchar_t tounicode,
    const SystemFontOutlineMatcher::Result& match,
    bool symbolic_font);

// True when `tounicode` is a blank, control, or placeholder value (space,
// NBSP, U+FFFD, or private use) that may mask a missing CMap entry.
bool IsBlankOrPlaceholderToUnicode(wchar_t tounicode);

// True when ToUnicode may name a justification kashida fragment: a false
// alef (LEG-016) or a blank/placeholder (space, U+FFFD, PUA) that CBUAE-style
// producers map onto stretch glyphs. Real tatweel U+0640 is not a candidate.
bool IsKashidaToUnicodeCandidate(wchar_t tounicode);

// Recovers a character for a blank/placeholder ToUnicode value (`<0020>`, etc.)
// whose glyph outline has non-empty contours by looking up its exact contour
// signature in a same-font `OutlineSignatureIndex`. Returns nullopt for real
// spaces (empty contours), non-blank ToUnicode values, or ties/misses.
std::optional<wchar_t> RecoverBlankToUnicodeFromSameFont(
    wchar_t tounicode,
    const CFX_Path* path,
    const OutlineSignatureIndex& same_font_index);

// Exact contour hash of a non-blank glyph against a same-font index. Lookup
// already returns nullopt on a tie. Nearest-raster matching is not used.
std::optional<wchar_t> RecoverExactSameFontCharacter(
    const CFX_Path* path,
    const OutlineSignatureIndex& same_font_index);

// When ToUnicode is an ASCII digit and the same-font outline uniquely names a
// different ASCII digit, return that digit. A tie, a non-digit, an agreeing
// digit, or a non-digit ToUnicode returns nullopt. Nearest-raster is not used.
std::optional<wchar_t> RecoverExactAsciiDigit(
    wchar_t tounicode,
    const CFX_Path* path,
    const OutlineSignatureIndex& same_font_index);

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

  // True when an empty ResolveDisplayCharacter result is a justification
  // kashida fragment, not an unresolved glyph.
  bool IsKashidaDrop(CPDF_Font* font, uint32_t char_code, wchar_t tounicode);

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

  // True when `tounicode` names an alef but the glyph is a tiny fragment, as
  // for a justification kashida that the producer mapped to alef (LEG-016).
  bool IsKashidaFragment(CPDF_Font* font,
                         uint32_t char_code,
                         wchar_t tounicode);

  // Dots drawn on a glyph, per (font, glyph id).
  std::optional<OutlineDots> GlyphDots(CFX_Face* face,
                                       CPDF_Font* font,
                                       int glyph_index);

  // The outline answer for a glyph, corrected by the dots it is drawn with
  // (LEG-016). `match` is the nearest-reference result; the raster cannot see
  // dots, so ba, ta, tha, nun and ya (and the other dotted families) are told
  // apart by counting the dot contours instead.
  std::optional<wchar_t> RefineByDots(
      CFX_Face* face,
      CPDF_Font* font,
      int glyph_index,
      wchar_t tounicode,
      const SystemFontOutlineMatcher::Result& match);

  // Font-agnostic recovery for blank/placeholder ToUnicode entries (e.g.
  // `<0020>`) whose glyph has non-empty contours: first tries the embedded
  // face's own Unicode cmap, then same-font exact outline clustering.
  std::optional<wchar_t> ResolveBlankGlyphFallback(CFX_Face* face,
                                                   CPDF_Font* font,
                                                   int glyph_index,
                                                   wchar_t tounicode);
  const OutlineSignatureIndex& GetSameFontOutlineIndex(CFX_Face* face,
                                                       CPDF_Font* font);

  std::map<std::pair<const CPDF_Font*, uint32_t>, std::optional<OutlineDots>>
      glyph_dots_;
  std::map<std::pair<const CPDF_Font*, uint32_t>, std::optional<wchar_t>>
      embedded_cmap_cache_;
  std::map<const CPDF_Font*, OutlineSignatureIndex> same_font_outlines_;

  // Whether a glyph is a kashida fragment, per (font, glyph id).
  std::map<std::pair<const CPDF_Font*, uint32_t>, bool> kashida_fragments_;

  // Drawn bracket orientation per (font, glyph id).
  std::map<std::pair<const CPDF_Font*, uint32_t>, BracketShape> bracket_shapes_;
  std::unique_ptr<FontDecoderCascade> cascade_;
  std::unique_ptr<SystemFontOutlineMatcher> outline_matcher_;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_CPDF_FONT_DECODER_ADAPTER_H_
