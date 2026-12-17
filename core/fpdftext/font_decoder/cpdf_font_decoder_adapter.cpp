// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/cpdf_font_decoder_adapter.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "core/fpdfapi/font/cpdf_font.h"
#include "core/fpdftext/font_decoder/outline_signature.h"
#include "core/fpdftext/font_decoder/system_font_outline_matcher.h"
#include "core/fxge/cfx_face.h"
#include "core/fxge/cfx_font.h"
#include "core/fxge/cfx_path.h"
#include "core/fxge/fx_font.h"
#include "core/fxge/fx_fontencoding.h"

namespace pdfium_font_decoder {

namespace {

bool ProgramAnswersToUnicode(wchar_t tounicode,
                             const std::optional<wchar_t>& program_unicode) {
  if (!program_unicode.has_value()) {
    return false;
  }
  return IsAsciiDigit(tounicode) == IsAsciiDigit(*program_unicode);
}

// A real alef is a stroke about 0.6 em tall. A producer that maps the small
// justification-kashida piece to alef leaves a glyph far smaller than that.
constexpr float kMaxKashidaFragmentExtent = 0.3f;

// Largest raster distance at which an outline match may still replace a
// /ToUnicode letter with a dot variant of it. Clear same-shape matches sit
// below 10; dot-variant noise sits above 25.
constexpr int kMaxDotVariantRasterDistance = 16;

bool IsAlefLetter(wchar_t ch) {
  return ch == 0x0627 || ch == 0x0622 || ch == 0x0623 || ch == 0x0625 ||
         ch == 0x0671;
}

bool IsSymbolicDecoderFont(const CPDF_Font* font) {
  return font && (FontStyleIsSymbolic(font->GetFontFlags()) ||
                  font->GetBaseFontName().Contains("Symbol"));
}

bool IsSymbolFaceName(const CPDF_Font* font) {
  if (!font) {
    return false;
  }
  const ByteString name = font->GetBaseFontName();
  return name.Contains("Symbol") || name.Contains("Wingdings") ||
         name.Contains("Webdings") || name.Contains("ZapfDingbats");
}

// Enough common letters to recognize an Arabic text CMap without walking it.
bool FontMapsArabicLetter(const CPDF_Font* font) {
  if (!font) {
    return false;
  }
  for (wchar_t ch : {wchar_t{0x0627}, wchar_t{0x0644}, wchar_t{0x0645},
                     wchar_t{0x0646}, wchar_t{0x064A}}) {
    if (font->CharCodeFromUnicode(ch) != 0) {
      return true;
    }
  }
  return false;
}

// ASCII punctuation/symbols and the Unicode dashes and minus.
bool IsPunctuationToUnicode(wchar_t c) {
  return (c >= 0x21 && c <= 0x2F) || (c >= 0x3A && c <= 0x40) ||
         (c >= 0x5B && c <= 0x60) || (c >= 0x7B && c <= 0x7E) ||
         c == 0x00AD || (c >= 0x2010 && c <= 0x2015) || c == 0x2212;
}

}  // namespace

bool IsBlankOrPlaceholderToUnicode(wchar_t tounicode) {
  return tounicode <= 0x20 || tounicode == 0x00A0 || tounicode == 0xFFFD ||
         (tounicode >= 0xE000 && tounicode <= 0xF8FF);
}

bool IsKashidaToUnicodeCandidate(wchar_t tounicode) {
  return IsAlefLetter(tounicode) || IsBlankOrPlaceholderToUnicode(tounicode);
}

bool IsOutlineReplaceableToUnicode(wchar_t tounicode) {
  // Blank or placeholder values stand for a missing mapping.
  if (IsBlankOrPlaceholderToUnicode(tounicode)) {
    return true;
  }
  return IndexedCharacterForCodepoint(static_cast<uint32_t>(tounicode))
      .has_value();
}

std::optional<wchar_t> RecoverBlankToUnicodeFromSameFont(
    wchar_t tounicode,
    const CFX_Path* path,
    const OutlineSignatureIndex& same_font_index) {
  if (!IsBlankOrPlaceholderToUnicode(tounicode) || !path ||
      path->GetPoints().empty()) {
    return std::nullopt;
  }
  const uint64_t sig = OutlineSignature(*path);
  if (sig == 0) {
    return std::nullopt;
  }
  return same_font_index.Lookup(sig);
}

std::optional<wchar_t> RecoverExactSameFontCharacter(
    const CFX_Path* path,
    const OutlineSignatureIndex& same_font_index) {
  if (!path || path->GetPoints().empty()) {
    return std::nullopt;
  }
  const uint64_t sig = OutlineSignature(*path);
  if (sig == 0) {
    return std::nullopt;
  }
  return same_font_index.Lookup(sig);
}

std::optional<wchar_t> RecoverExactAsciiDigit(
    wchar_t tounicode,
    const CFX_Path* path,
    const OutlineSignatureIndex& same_font_index) {
  if (tounicode < L'0' || tounicode > L'9') {
    return std::nullopt;
  }
  const std::optional<wchar_t> exact =
      RecoverExactSameFontCharacter(path, same_font_index);
  if (!exact.has_value() || *exact == tounicode || *exact < L'0' ||
      *exact > L'9') {
    return std::nullopt;
  }
  return exact;
}

// Exact/trusted matches use raster_distance < 0. Fuzzy Eastern digit hits must
// sit well inside the general accept limit; confusable 0/1 use a tighter cap.
constexpr int kMaxEasternDigitRasterDistance = 24;
constexpr int kMaxConfusableEasternDigitRasterDistance = 8;

bool IsUnambiguousArabicProgramCode(wchar_t program) {
  return (program >= 0x0621 && program <= 0x064A) ||
         (program >= 0x0660 && program <= 0x0669) ||
         (program >= 0xFE70 && program <= 0xFEFC);
}

bool IsLatinLetter(wchar_t ch) {
  return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
}

bool PreferArabicGlyphNameOverLegacyCode(wchar_t tounicode, wchar_t program) {
  if (program == tounicode || !IsUnambiguousArabicProgramCode(program)) {
    return false;
  }
  // A ToUnicode that is already Arabic, including tatweel and alef maksura,
  // stays. Mojibake outside that set (Latin or symbols such as U+00BB) loses.
  return !IsUnambiguousArabicProgramCode(tounicode);
}

bool PreferLatinLetterNameOverAsciiDigit(wchar_t tounicode, wchar_t program) {
  return IsAsciiDigit(tounicode) && IsLatinLetter(program);
}

bool IsIdentityGlyphDigit(wchar_t tounicode, wchar_t program, int glyph_index) {
  return IsAsciiDigit(tounicode) && IsAsciiDigit(program) &&
         program != tounicode && glyph_index == static_cast<int>(program);
}

bool LatinProgramApplies(wchar_t tounicode, wchar_t program) {
  if (!IsLatinLetter(program)) {
    return true;
  }
  // The letter confirms itself, or replaces a digit. It does not rewrite
  // Arabic, symbols, or a different letter.
  return program == tounicode || IsAsciiDigit(tounicode);
}

bool SymbolicFontBlocksEasternDigitPromotion(
    bool symbolic_font,
    bool maps_arabic_letter,
    bool symbol_face,
    const SystemFontOutlineMatcher::Result& match,
    wchar_t tounicode) {
  if (!symbolic_font) {
    return false;
  }
  // LEG-011 still wins for symbol faces, non-Arabic fonts, and any match that
  // is not an exact Eastern digit of the same value. LEG-058 only opens the
  // exact-outline case on an Arabic text font flagged symbolic.
  if (symbol_face || !maps_arabic_letter || !IsAsciiDigit(tounicode) ||
      !match.character.has_value() || match.raster_distance >= 0) {
    return true;
  }
  const int k = static_cast<int>(tounicode - L'0');
  return *match.character != static_cast<wchar_t>(0x0660 + k);
}

std::optional<wchar_t> TryPromoteAsciiDigitToEastern(
    wchar_t tounicode,
    const SystemFontOutlineMatcher::Result& match,
    bool symbolic_font) {
  if (!IsAsciiDigit(tounicode)) {
    return std::nullopt;
  }
  // LEG-011: symbolic fonts keep real symbol ToUnicode; only blank/placeholder
  // values may be remapped, never ASCII digit → Eastern promotion.
  if (symbolic_font && !IsBlankOrPlaceholderToUnicode(tounicode)) {
    return std::nullopt;
  }
  if (!match.character.has_value()) {
    return std::nullopt;
  }

  const int k = static_cast<int>(tounicode - L'0');
  const wchar_t western = static_cast<wchar_t>(L'0' + k);
  const wchar_t eastern = static_cast<wchar_t>(0x0660 + k);

  // Western outline confirms the ASCII digit — never Eastern-promote.
  if (*match.character == western) {
    return std::nullopt;
  }
  // Value-preserving only: Eastern must be U+0660+k, not a different digit.
  if (*match.character != eastern) {
    return std::nullopt;
  }

  const bool confusable = (k == 0 || k == 1);
  const int max_dist = confusable ? kMaxConfusableEasternDigitRasterDistance
                                  : kMaxEasternDigitRasterDistance;
  if (match.raster_distance >= 0 && match.raster_distance > max_dist) {
    return std::nullopt;
  }
  return eastern;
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

  // A nearest system-font outline may call an oldstyle 0 an 8 and a 1 a 9.
  // Digit-to-digit replacement is only the exact same-font hit, which has
  // already returned. A fuzzy ASCII outline does not replace the digit.
  if (IsAsciiDigit(tounicode_char) && outline_unicode.has_value() &&
      IsAsciiDigit(*outline_unicode) &&
      *outline_unicode != tounicode_char) {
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

bool CPDF_FontDecoderAdapter::IsKashidaDrop(CPDF_Font* font,
                                           uint32_t char_code,
                                           wchar_t tounicode) {
  return IsKashidaFragment(font, char_code, tounicode);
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

bool CPDF_FontDecoderAdapter::IsKashidaFragment(CPDF_Font* font,
                                                uint32_t char_code,
                                                wchar_t tounicode) {
  // Alef (false kashida→alef) or blank/placeholder (CBUAE FFFD stretchers).
  if (!IsKashidaToUnicodeCandidate(tounicode) || !font || !font->HasFace()) {
    return false;
  }
  bool vert_glyph = false;
  const int glyph_index = font->GlyphFromCharCode(char_code, &vert_glyph);
  if (glyph_index <= 0) {
    return false;
  }
  const auto key = std::make_pair(static_cast<const CPDF_Font*>(font),
                                  static_cast<uint32_t>(glyph_index));
  const auto it = kashida_fragments_.find(key);
  if (it != kashida_fragments_.end()) {
    return it->second;
  }

  bool fragment = false;
  CFX_Font* cfx_font = font->GetFont();
  RetainPtr<CFX_Face> face = cfx_font ? cfx_font->GetFace() : nullptr;
  if (face) {
    std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
        static_cast<uint32_t>(glyph_index), /*dest_width=*/0,
        /*is_vertical=*/false, /*subst_font=*/nullptr);
    if (path && !path->GetPoints().empty()) {
      const CFX_FloatRect box = path->GetBoundingBox();
      const float extent = std::max(box.Width(), box.Height());
      fragment = extent > 0.0f && extent < kMaxKashidaFragmentExtent;
    }
  }
  kashida_fragments_[key] = fragment;
  return fragment;
}

std::optional<OutlineDots> CPDF_FontDecoderAdapter::GlyphDots(CFX_Face* face,
                                                              CPDF_Font* font,
                                                              int glyph_index) {
  const auto key = std::make_pair(static_cast<const CPDF_Font*>(font),
                                  static_cast<uint32_t>(glyph_index));
  const auto it = glyph_dots_.find(key);
  if (it != glyph_dots_.end()) {
    return it->second;
  }
  std::optional<OutlineDots> dots;
  std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
      static_cast<uint32_t>(glyph_index), /*dest_width=*/0,
      /*is_vertical=*/false, /*subst_font=*/nullptr);
  if (path) {
    dots = CountOutlineDots(*path);
  }
  glyph_dots_[key] = dots;
  return dots;
}

std::optional<wchar_t> CPDF_FontDecoderAdapter::RefineByDots(
    CFX_Face* face,
    CPDF_Font* font,
    int glyph_index,
    wchar_t tounicode,
    const SystemFontOutlineMatcher::Result& match) {
  const std::optional<wchar_t> outline = match.character;
  // Exact contour signature or per-font confirmed GID matches already carry
  // full dot geometry; do not second-guess them with fuzzy dot heuristics.
  if (!outline || *outline == tounicode || match.raster_distance < 0) {
    return outline;
  }

  // The raster cannot see dots, so a weak match that only swaps a letter for
  // one of its dot variants is noise (ta read as nun, ya as ba). A close
  // match, an exact signature or a trusted glyph id still wins.
  const bool weak_dot_variant = match.raster_distance > kMaxDotVariantRasterDistance &&
                                AreDotVariants(tounicode, *outline);

  // Dots counted on the outline are used only as positive evidence. A glyph
  // drawn without any detected dot proves nothing: dots can fuse with the
  // body in some fonts.
  const std::optional<OutlineDots> dots = GlyphDots(face, font, glyph_index);
  if (!dots.has_value() || (dots->above == 0 && dots->below == 0)) {
    return weak_dot_variant ? std::nullopt : outline;
  }

  const std::optional<OutlineDots> expected_tounicode =
      ExpectedLetterDots(tounicode);
  if (expected_tounicode.has_value() && *expected_tounicode == *dots &&
      AreDotVariants(tounicode, *outline)) {
    return std::nullopt;  // The drawn dots confirm /ToUnicode.
  }
  const std::optional<OutlineDots> expected_outline =
      ExpectedLetterDots(*outline);
  if (expected_outline.has_value() && *expected_outline == *dots) {
    return outline;  // The drawn dots confirm the outline answer.
  }
  if (const std::optional<wchar_t> refined =
          LetterInFamilyWithDots(*outline, *dots)) {
    return refined;  // A dot variant of the outline answer fits the dots.
  }
  return weak_dot_variant ? std::nullopt : outline;
}

const OutlineSignatureIndex& CPDF_FontDecoderAdapter::GetSameFontOutlineIndex(
    CFX_Face* face,
    CPDF_Font* font) {
  const auto it = same_font_outlines_.find(font);
  if (it != same_font_outlines_.end()) {
    return it->second;
  }
  OutlineSignatureIndex& index = same_font_outlines_[font];
  const auto mappings = font->GetSingleCharToUnicodeMappings();
  for (const auto& entry : mappings) {
    if (IsBlankOrPlaceholderToUnicode(entry.second)) {
      continue;
    }
    const std::optional<wchar_t> indexed =
        IndexedCharacterForCodepoint(static_cast<uint32_t>(entry.second));
    if (!indexed.has_value()) {
      continue;
    }
    bool vert_glyph = false;
    const int gid = font->GlyphFromCharCode(entry.first, &vert_glyph);
    if (gid <= 0) {
      continue;
    }
    std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
        static_cast<uint32_t>(gid), /*dest_width=*/0,
        /*is_vertical=*/false, /*subst_font=*/nullptr);
    if (!path || path->GetPoints().empty()) {
      continue;
    }
    index.Add(OutlineSignature(*path), *indexed);
  }
  return index;
}

std::optional<wchar_t> CPDF_FontDecoderAdapter::ResolveBlankGlyphFallback(
    CFX_Face* face,
    CPDF_Font* font,
    int glyph_index,
    wchar_t tounicode) {
  if (!IsBlankOrPlaceholderToUnicode(tounicode) || !face || !font ||
      glyph_index <= 0) {
    return std::nullopt;
  }
  std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
      static_cast<uint32_t>(glyph_index), /*dest_width=*/0,
      /*is_vertical=*/false, /*subst_font=*/nullptr);
  if (!path || path->GetPoints().empty()) {
    // Real space or empty glyph: never replace.
    return std::nullopt;
  }

  // 1) Try the embedded font face's own Unicode cmap (unique digit, Arabic
  // letter, or presentation-form/lam-alef reverse lookup).
  const auto key = std::make_pair(static_cast<const CPDF_Font*>(font),
                                  static_cast<uint32_t>(glyph_index));
  auto cache_it = embedded_cmap_cache_.find(key);
  if (cache_it == embedded_cmap_cache_.end()) {
    std::optional<wchar_t> found;
    bool ambiguous = false;
    CFX_Face::CharMap saved_cmap = face->GetCurrentCharMap();
    bool selected = false;
    const size_t cmap_count = face->GetCharMapCount();
    for (size_t i = 0; i < cmap_count; ++i) {
      if (face->GetCharMapIdByIndex(i) == CFX_Face::kWindowsUnicodeCmapId) {
        face->SetCharMapByIndex(i);
        selected = true;
        break;
      }
    }
    if (!selected) {
      selected = face->SelectCharMap(fxge::FontEncoding::kUnicode);
    }
    if (selected) {
      auto check_cp = [&](uint32_t cp) {
        if (ambiguous || face->GetCharIndex(cp) != glyph_index) {
          return;
        }
        const std::optional<wchar_t> indexed = IndexedCharacterForCodepoint(cp);
        if (!indexed.has_value()) {
          return;
        }
        if (!found.has_value()) {
          found = *indexed;
        } else if (*found != *indexed) {
          found = std::nullopt;
          ambiguous = true;
        }
      };
      for (uint32_t cp = '0'; cp <= '9' && !ambiguous; ++cp) {
        check_cp(cp);
      }
      for (uint32_t cp = 0x0660; cp <= 0x0669 && !ambiguous; ++cp) {
        check_cp(cp);
      }
      for (uint32_t cp = 0x0621; cp <= 0x064A && !ambiguous; ++cp) {
        check_cp(cp);
      }
      for (uint32_t cp = 0xFE80; cp <= 0xFEFC && !ambiguous; ++cp) {
        check_cp(cp);
      }
    }
    if (saved_cmap) {
      face->SetCharMap(saved_cmap);
    }
    cache_it = embedded_cmap_cache_.emplace(key, found).first;
  }
  if (cache_it->second.has_value()) {
    return cache_it->second;
  }

  // 2) Try same-font exact outline clustering: if another glyph in the same
  // font draws the exact same contour and carries a unique non-space ToUnicode.
  return RecoverBlankToUnicodeFromSameFont(
      tounicode, path.get(), GetSameFontOutlineIndex(face, font));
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
  std::optional<wchar_t> program_unicode =
      ResolveFromFontProgram(font, char_code);
  if (IsKashidaFragment(font, char_code, tounicode[0])) {
    return WideString();
  }

  const bool symbolic = IsSymbolicDecoderFont(font);
  const DecodeRequest request =
      MakeRequest(font, char_code, CFX_FloatRect(), CFX_PointF());
  const wchar_t tu = tounicode[0];
  // A unique Latin cmap hit on a nameless subset is the letter. Keep it when
  // it agrees with ToUnicode or replaces a digit; drop it otherwise so it
  // cannot rewrite Arabic or a symbol through the non-digit conflict path.
  if (program_unicode.has_value() &&
      !LatinProgramApplies(tu, *program_unicode)) {
    program_unicode.reset();
  }
  // Lora on 01030000000165 reports glyph 56 as '8' and glyph 57 as '9'
  // while ToUnicode says '0' and '1'. That is the glyph id used as a
  // character, not a cmap. A real remap such as FontA (glyph 0x15 → '2')
  // does not have the program equal the glyph id, so it still applies.
  if (program_unicode.has_value() &&
      IsIdentityGlyphDigit(tu, *program_unicode, request.glyph_index)) {
    program_unicode.reset();
  }
  const bool program_answers =
      ProgramAnswersToUnicode(tu, program_unicode);

  // LEG-036: an Arabic glyph name or a unique Arabic cmap hit beats a
  // non-Arabic ToUnicode, including symbols outside U+007E. A Latin letter
  // name or unique cmap hit beats a digit ToUnicode ("o" stored as "0")
  // before Eastern promotion. ResolveFromFontProgram is the glyph name, or
  // the cmap when the name is missing. An empty or ambiguous cmap does not
  // reach this branch.
  if (program_unicode.has_value() &&
      (PreferArabicGlyphNameOverLegacyCode(tu, *program_unicode) ||
       PreferLatinLetterNameOverAsciiDigit(tu, *program_unicode))) {
    return WideString(*program_unicode);
  }

  // FontA Western remap: program digit disagrees with ToUnicode digit → keep
  // ApplyDisplayConflictPolicy; do not Eastern-promote (LEG-057).
  if (program_answers && program_unicode.has_value() &&
      *program_unicode != tu) {
    const WideString resolved = ApplyDisplayConflictPolicy(
        tounicode, program_unicode, std::nullopt, symbolic);
    const bool reference_omits =
        outline_matcher_ &&
        outline_matcher_->ReferenceOmitsGlyph(request.font_obj_num,
                                              request.glyph_index);
    if (ShouldDropOmittedGlyph(tounicode, resolved, reference_omits)) {
      return WideString();
    }
    return resolved;
  }

  // Exact same-font contour, only when the program does not already agree.
  // A symbol face and an already-indexed ToUnicode (Arabic or a digit) stay.
  // Nearest-raster matching is unchanged below.
  const bool program_agrees =
      program_unicode.has_value() && *program_unicode == tu;
  // A ToUnicode digit is already indexed, so the letter outline path below
  // skips it. An exact same-font digit may still disagree with that code.
  if (IsAsciiDigit(tu) && !IsSymbolFaceName(font) &&
      request.glyph_index > 0) {
    CFX_Font* digit_font = font->GetFont();
    RetainPtr<CFX_Face> digit_face =
        digit_font ? digit_font->GetFace() : nullptr;
    if (digit_face) {
      std::unique_ptr<CFX_Path> digit_path = digit_face->LoadGlyphPath(
          static_cast<uint32_t>(request.glyph_index), /*dest_width=*/0,
          /*is_vertical=*/false, /*subst_font=*/nullptr);
      const std::optional<wchar_t> digit = RecoverExactAsciiDigit(
          tu, digit_path.get(),
          GetSameFontOutlineIndex(digit_face.Get(), font));
      if (digit.has_value()) {
        return WideString(*digit);
      }
    }
  }
  if (!program_agrees && !IsSymbolFaceName(font) &&
      !IndexedCharacterForCodepoint(static_cast<uint32_t>(tu)).has_value() &&
      request.glyph_index > 0) {
    CFX_Font* exact_font = font->GetFont();
    RetainPtr<CFX_Face> exact_face =
        exact_font ? exact_font->GetFace() : nullptr;
    if (exact_face) {
      std::unique_ptr<CFX_Path> exact_path = exact_face->LoadGlyphPath(
          static_cast<uint32_t>(request.glyph_index), /*dest_width=*/0,
          /*is_vertical=*/false, /*subst_font=*/nullptr);
      std::optional<wchar_t> exact = RecoverExactSameFontCharacter(
          exact_path.get(), GetSameFontOutlineIndex(exact_face.Get(), font));
      // A 32-cell contour hash collides inside a dot family (noon read as
      // yeh). Accept a dotted letter only when the drawn dots match it.
      if (exact.has_value() && *exact != tu) {
        const std::optional<OutlineDots> expected = ExpectedLetterDots(*exact);
        if (expected.has_value() &&
            (expected->above > 0 || expected->below > 0)) {
          const std::optional<OutlineDots> dots =
              GlyphDots(exact_face.Get(), font, request.glyph_index);
          if (!dots.has_value() || *dots != *expected) {
            exact = std::nullopt;
          }
        }
      }
      if (exact.has_value() && *exact != tu) {
        return WideString(*exact);
      }
    }
  }

  // Outline when the program does not answer (legacy), or when an agreeing
  // ASCII digit may need LEG-057 Eastern promotion. Agreeing letters still
  // skip outline matching to preserve prior behavior.
  const bool need_outline_for_eastern =
      IsAsciiDigit(tu) &&
      (!program_unicode.has_value() || *program_unicode == tu);
  const bool need_outline = !program_answers || need_outline_for_eastern;

  std::optional<wchar_t> outline_unicode;
  SystemFontOutlineMatcher::Result match;
  bool have_match = false;
  if (need_outline && outline_matcher_) {
    CFX_Font* cfx_font = font->GetFont();
    RetainPtr<CFX_Face> face = cfx_font ? cfx_font->GetFace() : nullptr;
    if (face && request.glyph_index > 0) {
      match = outline_matcher_->MatchWithConfidence(
          face.Get(), request.font_obj_num, request.glyph_index);
      have_match = true;
      outline_unicode = RefineByDots(face.Get(), font, request.glyph_index, tu,
                                     match);
      if (!outline_unicode.has_value() &&
          IsBlankOrPlaceholderToUnicode(tu)) {
        outline_unicode = ResolveBlankGlyphFallback(
            face.Get(), font, request.glyph_index, tu);
      }
    }
  }

  if (have_match) {
    const bool block_symbolic = SymbolicFontBlocksEasternDigitPromotion(
        symbolic, FontMapsArabicLetter(font), IsSymbolFaceName(font), match,
        tu);
    if (const std::optional<wchar_t> eastern =
            TryPromoteAsciiDigitToEastern(tu, match, block_symbolic)) {
      return WideString(*eastern);
    }
    // Promotion refused: do not let a weak/wrong Eastern outline replace
    // ASCII via ApplyDisplayConflictPolicy.
    if (IsAsciiDigit(tu) && outline_unicode.has_value() &&
        IsEasternArabicIndicDigit(*outline_unicode)) {
      outline_unicode = std::nullopt;
    }
  }

  const WideString resolved = ApplyDisplayConflictPolicy(
      tounicode, program_unicode, outline_unicode, symbolic);
  const bool reference_omits =
      outline_matcher_ &&
      outline_matcher_->ReferenceOmitsGlyph(request.font_obj_num,
                                            request.glyph_index);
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
