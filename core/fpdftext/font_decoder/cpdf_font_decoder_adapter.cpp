// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/cpdf_font_decoder_adapter.h"

#include "core/fpdfapi/font/cpdf_font.h"
#include "core/fpdftext/font_decoder/outline_signature.h"
#include "core/fpdftext/font_decoder/system_font_outline_matcher.h"
#include "core/fxge/cfx_face.h"
#include "core/fxge/cfx_font.h"
#include "core/fxge/fx_font.h"
#include "core/fxge/cfx_path.h"

namespace pdfium_font_decoder {

namespace {

bool ProgramAnswersToUnicode(wchar_t tounicode,
                             const std::optional<wchar_t>& program_unicode) {
  if (!program_unicode.has_value()) {
    return false;
  }
  return IsAsciiDigit(tounicode) == IsAsciiDigit(*program_unicode);
}

bool IsSymbolicDecoderFont(const CPDF_Font* font) {
  return font && (FontStyleIsSymbolic(font->GetFontFlags()) ||
                  font->GetBaseFontName().Contains("Symbol"));
}

// ASCII punctuation/symbols and the Unicode dashes and minus.
bool IsPunctuationToUnicode(wchar_t c) {
  return (c >= 0x21 && c <= 0x2F) || (c >= 0x3A && c <= 0x40) ||
         (c >= 0x5B && c <= 0x60) || (c >= 0x7B && c <= 0x7E) ||
         c == 0x00AD || (c >= 0x2010 && c <= 0x2015) || c == 0x2212;
}

}  // namespace

bool IsOutlineReplaceableToUnicode(wchar_t tounicode) {
  // Blank or placeholder values stand for a missing mapping.
  if (tounicode <= 0x20 || tounicode == 0x00A0 || tounicode == 0xFFFD ||
      (tounicode >= 0xE000 && tounicode <= 0xF8FF)) {
    return true;
  }
  return IndexedCharacterForCodepoint(static_cast<uint32_t>(tounicode))
      .has_value();
}

WideString ApplyDisplayConflictPolicy(
    const WideString& tounicode,
    const std::optional<wchar_t>& program_unicode,
    const std::optional<wchar_t>& outline_unicode,
    bool symbolic_font) {
  if (tounicode.GetLength() != 1) {
    return tounicode;
  }

  const wchar_t tounicode_char = tounicode[0];
  // A symbolic font (SymbolMT, Wingdings, ...) carries real symbols whose
  // ToUnicode value is the only evidence there is. Neither the font program
  // nor the nearest Arabic letter outline may replace it: the minus-sign
  // bullet U+2212 became U+0635 because a bar is close to that raster.
  // Blank and placeholder values still mark a missing mapping.
  if (symbolic_font && !IsOutlineReplaceableToUnicode(tounicode_char)) {
    return tounicode;
  }
  if (ProgramAnswersToUnicode(tounicode_char, program_unicode)) {
    if (*program_unicode == tounicode_char) {
      return tounicode;
    }
    return WideString(*program_unicode);
  }

  // LEG-012: a hyphen is a bar, and the nearest indexed raster to a bar is
  // tatweel U+0640 (distance 62-64, just inside the accept limit). A real
  // punctuation ToUnicode must not become tatweel: it is a strong-RTL
  // character that flips the whole page to RTL ordering. Genuine tatweel keeps
  // its own ToUnicode U+0640 and never takes this path.
  if (outline_unicode == 0x0640 && IsPunctuationToUnicode(tounicode_char)) {
    return tounicode;
  }

  if (outline_unicode.has_value() && *outline_unicode != tounicode_char) {
    const std::optional<WideString> decomposed =
        DecomposeLamAlef(*outline_unicode);
    if (decomposed.has_value()) {
      return decomposed.value();
    }
    return WideString(*outline_unicode);
  }
  return tounicode;
}

bool ShouldDropOmittedGlyph(const WideString& tounicode,
                            const WideString& resolved,
                            bool reference_omits_glyph) {
  if (!reference_omits_glyph || tounicode.GetLength() != 1) {
    return false;
  }
  return resolved == tounicode && IsArabicLetterCodepoint(tounicode[0]);
}

CPDF_FontDecoderAdapter::CPDF_FontDecoderAdapter()
    : cascade_(FontDecoderCascade::CreateDefault()),
      outline_matcher_(std::make_unique<SystemFontOutlineMatcher>()) {}

CPDF_FontDecoderAdapter::~CPDF_FontDecoderAdapter() = default;

void CPDF_FontDecoderAdapter::EnsureFontBound(CPDF_Font* font) {
  if (!font || !font->HasFace()) {
    return;
  }
  CFX_Font* cfx_font = font->GetFont();
  if (!cfx_font) {
    return;
  }
  RetainPtr<CFX_Face> face = cfx_font->GetFace();
  if (!face) {
    return;
  }
  cascade_->BindFace(font->GetFontDictObjNum(), std::move(face));
}

DecodeRequest CPDF_FontDecoderAdapter::MakeRequest(
    CPDF_Font* font,
    uint32_t char_code,
    const CFX_FloatRect& bbox,
    const CFX_PointF& origin) {
  DecodeRequest request;
  request.font_obj_num = font ? font->GetFontDictObjNum() : 0;
  request.char_code = char_code;
  request.bbox = bbox;
  request.origin = origin;
  if (font && char_code) {
    bool vert_glyph = false;
    request.glyph_index = font->GlyphFromCharCode(char_code, &vert_glyph);
  }
  return request;
}

DecodeResult CPDF_FontDecoderAdapter::Decode(CPDF_Font* font,
                                             uint32_t char_code,
                                             const CFX_FloatRect& bbox,
                                             const CFX_PointF& origin) {
  EnsureFontBound(font);
  return cascade_->Decode(MakeRequest(font, char_code, bbox, origin));
}

std::optional<wchar_t> CPDF_FontDecoderAdapter::ResolveFromFontProgram(
    CPDF_Font* font,
    uint32_t char_code) {
  EnsureFontBound(font);
  return cascade_->ResolveFromFontProgram(
      MakeRequest(font, char_code, CFX_FloatRect(), CFX_PointF()));
}

WideString CPDF_FontDecoderAdapter::ResolveDisplayCharacter(
    CPDF_Font* font,
    uint32_t char_code,
    const WideString& tounicode,
    bool rtl_context) {
  (void)rtl_context;
  if (tounicode.GetLength() != 1 || !font || !char_code) {
    return tounicode;
  }

  EnsureFontBound(font);
  const std::optional<wchar_t> program_unicode =
      ResolveFromFontProgram(font, char_code);

  const DecodeRequest request =
      MakeRequest(font, char_code, CFX_FloatRect(), CFX_PointF());
  std::optional<wchar_t> outline_unicode;
  if (!ProgramAnswersToUnicode(tounicode[0], program_unicode) &&
      outline_matcher_) {
    CFX_Font* cfx_font = font->GetFont();
    RetainPtr<CFX_Face> face = cfx_font ? cfx_font->GetFace() : nullptr;
    if (face && request.glyph_index > 0) {
      outline_unicode = outline_matcher_->Match(face.Get(), request.font_obj_num,
                                                 request.glyph_index);
    }
  }

  const WideString resolved =
      ApplyDisplayConflictPolicy(tounicode, program_unicode, outline_unicode,
                                IsSymbolicDecoderFont(font));
  const bool reference_omits =
      outline_matcher_ &&
      outline_matcher_->ReferenceOmitsGlyph(request.glyph_index);
  if (ShouldDropOmittedGlyph(tounicode, resolved, reference_omits)) {
    return WideString();
  }
  return resolved;
}

WesternDigitTraceResult CPDF_FontDecoderAdapter::TraceWesternDigit(
    CPDF_Font* font,
    uint32_t char_code) {
  EnsureFontBound(font);
  return cascade_->TraceWesternDigit(
      MakeRequest(font, char_code, CFX_FloatRect(), CFX_PointF()));
}

BracketShape CPDF_FontDecoderAdapter::DrawnBracketShape(CPDF_Font* font,
                                                        uint32_t char_code) {
  if (!font || !char_code || !font->HasFace()) {
    return BracketShape::kUnknown;
  }
  bool vert_glyph = false;
  const int glyph_index = font->GlyphFromCharCode(char_code, &vert_glyph);
  if (glyph_index <= 0) {
    return BracketShape::kUnknown;
  }

  const auto key = std::make_pair(static_cast<const CPDF_Font*>(font),
                                  static_cast<uint32_t>(glyph_index));
  const auto it = bracket_shapes_.find(key);
  if (it != bracket_shapes_.end()) {
    return it->second;
  }

  BracketShape shape = BracketShape::kUnknown;
  CFX_Font* cfx_font = font->GetFont();
  RetainPtr<CFX_Face> face = cfx_font ? cfx_font->GetFace() : nullptr;
  if (face) {
    std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
        static_cast<uint32_t>(glyph_index), /*dest_width=*/0,
        /*is_vertical=*/false, /*subst_font=*/nullptr);
    if (path) {
      shape = ClassifyBracketShape(*path);
    }
  }
  bracket_shapes_[key] = shape;
  return shape;
}

bool CPDF_FontDecoderAdapter::IsBracketGlyphPreMirrored(CPDF_Font* font,
                                                        uint32_t char_code,
                                                        wchar_t ch,
                                                        bool x_flipped) {
  if (!StandardBracketShape(ch).has_value()) {
    return false;
  }
  return IsPreMirroredBracket(ch, DrawnBracketShape(font, char_code),
                              x_flipped);
}

IPatternRegistry* CPDF_FontDecoderAdapter::pattern_registry() {
  return cascade_->pattern_registry();
}

}  // namespace pdfium_font_decoder
