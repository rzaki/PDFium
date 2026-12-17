// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <string>
#include <unordered_map>
#include <vector>

#include "core/fpdfapi/font/cpdf_tounicodemap.h"
#include "core/fpdfapi/parser/cpdf_stream.h"
#include "core/fpdftext/cpdf_textpage_arabic_extract.h"
#include "core/fpdftext/font_decoder/cpdf_font_decoder_adapter.h"
#include "core/fpdftext/font_decoder/font_decoder_cascade.h"
#include "core/fpdftext/font_decoder/font_store.h"
#include "core/fpdftext/font_decoder/outline_signature.h"
#include "core/fpdftext/font_decoder/system_font_outline_matcher.h"
#include "core/fpdftext/font_decoder/tier4_ocr_placeholder.h"
#include "core/fxcrt/fx_codepage.h"
#include "core/fxcrt/retain_ptr.h"
#include "core/fxge/cfx_face.h"
#include "core/fxge/cfx_font.h"
#include "core/fxge/cfx_gemodule.h"
#include "core/fxge/cfx_path.h"
#include "core/fxge/fx_font.h"
#include "core/fxge/fx_fontencoding.h"
#include <gtest/gtest.h>

namespace pdfium_font_decoder {
namespace {

wchar_t ApplyConflictPolicy(wchar_t tounicode,
                            const std::optional<wchar_t>& program_unicode) {
  const WideString resolved = ApplyDisplayConflictPolicy(
      WideString(tounicode), program_unicode, std::nullopt);
  EXPECT_EQ(1u, resolved.GetLength());
  return resolved[0];
}

class MockGlyphNameResolver : public IGlyphNameResolver {
 public:
  std::optional<wchar_t> Resolve(const FontContext&,
                                 uint32_t char_code,
                                 int) const override {
    if (char_code == 0x14) {
      return L'0';
    }
    return std::nullopt;
  }
};

class FontATier2Resolver : public IFreetypeCmapResolver {
 public:
  std::optional<wchar_t> Resolve(const FontContext&,
                                 uint32_t char_code,
                                 int glyph_index) const override {
    switch (glyph_index) {
      case 0x15:
        return L'2';
      case 0x13:
        return L'0';
      case 0x14:
        return L'1';
      case 0x19:
        return L'6';
      default:
        return std::nullopt;
    }
  }
};

class AmbiguousTier2Resolver : public IFreetypeCmapResolver {
 public:
  std::optional<wchar_t> Resolve(const FontContext&,
                                 uint32_t,
                                 int glyph_index) const override {
    if (glyph_index == 0x15) {
      return std::nullopt;
    }
    if (glyph_index == 0x13) {
      return L'2';
    }
    return std::nullopt;
  }
};

class MockPatternRegistry : public IPatternRegistry {
 public:
  void Register(uint32_t, uint32_t, wchar_t) override {}
  std::optional<wchar_t> Lookup(uint32_t, uint32_t) const override {
    return std::nullopt;
  }
};

FontDecoderCascade::Dependencies MakeDeps(
    std::unique_ptr<IFreetypeCmapResolver> tier2) {
  FontDecoderCascade::Dependencies deps;
  deps.font_store = std::make_unique<FontStore>();
  deps.tier1 = std::make_unique<MockGlyphNameResolver>();
  deps.tier2 = std::move(tier2);
  deps.tier3 = std::make_unique<MockPatternRegistry>();
  deps.tier4 = std::make_unique<Tier4OcrPlaceholderEmitter>();
  return deps;
}

std::optional<wchar_t> ResolveProgram(FontDecoderCascade& cascade,
                                      uint32_t char_code,
                                      int glyph_index) {
  DecodeRequest request;
  request.font_obj_num = 1;
  request.char_code = char_code;
  request.glyph_index = glyph_index;
  return cascade.ResolveFromFontProgram(request);
}

TEST(FontDecoderConflictTest, FontA6112_ResolvesTo2016Components) {
  FontDecoderCascade cascade(
      MakeDeps(std::make_unique<FontATier2Resolver>()));

  EXPECT_EQ(L'2', ApplyConflictPolicy(L'6', ResolveProgram(cascade, 0x15, 0x15)));
  EXPECT_EQ(L'0', ApplyConflictPolicy(L'1', ResolveProgram(cascade, 0x13, 0x13)));
  EXPECT_EQ(L'0', ApplyConflictPolicy(L'1', ResolveProgram(cascade, 0x14, 0x14)));
  EXPECT_EQ(L'6', ApplyConflictPolicy(L'2', ResolveProgram(cascade, 0x19, 0x19)));
}

TEST(FontDecoderConflictTest, KeepsToUnicodeWhenTier2Ambiguous) {
  FontDecoderCascade cascade(
      MakeDeps(std::make_unique<AmbiguousTier2Resolver>()));

  EXPECT_EQ(L'0', ApplyConflictPolicy(L'0', ResolveProgram(cascade, 0x15, 0x15)));
  EXPECT_EQ(L'2', ApplyConflictPolicy(L'2', ResolveProgram(cascade, 0x13, 0x13)));
}

TEST(FontDecoderConflictTest, ResolveFromFontProgram_DoesNotUseTier3) {
  FontDecoderCascade cascade(
      MakeDeps(std::make_unique<FontATier2Resolver>()));

  DecodeRequest request;
  request.font_obj_num = 1;
  request.char_code = 0x99;
  request.glyph_index = 0x99;
  EXPECT_FALSE(cascade.ResolveFromFontProgram(request).has_value());
}

TEST(FontDecoderConflictTest, OutlineMatchReplacesSingleToUnicode) {
  const WideString resolved = ApplyDisplayConflictPolicy(
      WideString(L'\u0632'), std::nullopt, L'\u064A');
  EXPECT_EQ(WideString(L'\u064A'), resolved);
}

TEST(FontDecoderConflictTest, OutlineTieKeepsToUnicode) {
  const WideString tounicode(L'\u0632');
  EXPECT_EQ(tounicode, ApplyDisplayConflictPolicy(tounicode, std::nullopt,
                                                   std::nullopt));
}

TEST(FontDecoderConflictTest, MultiCodepointToUnicodeIsNotReplaced) {
  const WideString ligature(L"\u0644\u0627");
  EXPECT_EQ(ligature, ApplyDisplayConflictPolicy(ligature, std::nullopt,
                                                  L'\u064A'));
}

TEST(FontDecoderConflictTest, FontProgramWinsBeforeOutline) {
  const WideString resolved =
      ApplyDisplayConflictPolicy(WideString(L'6'), L'2', L'9');
  EXPECT_EQ(WideString(L'2'), resolved);
}

TEST(OutlineSignatureIndexTest, NearestRasterRequiresAClearWinner) {
  GlyphRaster raster;
  raster.Set(4, 4);
  raster.Set(5, 4);
  raster.Set(6, 8);

  OutlineSignatureIndex index;
  index.AddRaster(raster, L'\u064A');
  ASSERT_TRUE(index.LookupNearest(raster).has_value());
  EXPECT_EQ(L'\u064A', index.LookupNearest(raster).value());

  index.AddRaster(raster, L'\u0632');
  EXPECT_FALSE(index.LookupNearest(raster).has_value());
}

TEST(OutlineSignatureIndexTest, UniqueMatchAndTie) {
  OutlineSignatureIndex index;
  index.Add(1, L'\u064A');
  index.Add(1, L'\u064A');
  ASSERT_TRUE(index.Lookup(1).has_value());
  EXPECT_EQ(L'\u064A', index.Lookup(1).value());

  index.Add(1, L'\u0632');
  EXPECT_FALSE(index.Lookup(1).has_value());

  index.Add(2, L'\u064A');
  ASSERT_TRUE(index.Lookup(2).has_value());
  EXPECT_EQ(L'\u064A', index.Lookup(2).value());
}

TEST(OutlineSignatureTest, IndexedCharacterMapsLamAlefLigatureToItself) {
  ASSERT_TRUE(IndexedCharacterForCodepoint(0xFE8E).has_value());
  EXPECT_EQ(L'\u0627', IndexedCharacterForCodepoint(0xFE8E).value());
  EXPECT_EQ(L'4', IndexedCharacterForCodepoint(static_cast<uint32_t>('4')).value());

  EXPECT_EQ(0xFEF5, IndexedCharacterForCodepoint(0xFEF5).value());
  EXPECT_EQ(0xFEF5, IndexedCharacterForCodepoint(0xFEF6).value());
  EXPECT_EQ(0xFEF7, IndexedCharacterForCodepoint(0xFEF7).value());
  EXPECT_EQ(0xFEF7, IndexedCharacterForCodepoint(0xFEF8).value());
  EXPECT_EQ(0xFEF9, IndexedCharacterForCodepoint(0xFEF9).value());
  EXPECT_EQ(0xFEF9, IndexedCharacterForCodepoint(0xFEFA).value());
  EXPECT_EQ(0xFEFB, IndexedCharacterForCodepoint(0xFEFB).value());
  EXPECT_EQ(0xFEFB, IndexedCharacterForCodepoint(0xFEFC).value());

  EXPECT_FALSE(IndexedCharacterForCodepoint(0xFEFD).has_value());
  EXPECT_FALSE(IndexedCharacterForCodepoint(0xFE70).has_value());
  EXPECT_FALSE(IndexedCharacterForCodepoint(0x0041).has_value());
}

TEST(OutlineSignatureTest, DecomposeLamAlefSplitsEveryLigatureForm) {
  const struct {
    wchar_t ligature;
    wchar_t alef;
  } kCases[] = {
      {0xFEF5, 0x0622}, {0xFEF6, 0x0622}, {0xFEF7, 0x0623}, {0xFEF8, 0x0623},
      {0xFEF9, 0x0625}, {0xFEFA, 0x0625}, {0xFEFB, 0x0627}, {0xFEFC, 0x0627},
  };
  for (const auto& test_case : kCases) {
    const std::optional<WideString> split = DecomposeLamAlef(test_case.ligature);
    ASSERT_TRUE(split.has_value());
    ASSERT_EQ(2u, split.value().GetLength());
    EXPECT_EQ(0x0644, split.value()[0]);
    EXPECT_EQ(test_case.alef, split.value()[1]);
  }
}

TEST(OutlineSignatureTest, DecomposeLamAlefIgnoresOtherCharacters) {
  EXPECT_FALSE(DecomposeLamAlef(0x0644).has_value());
  EXPECT_FALSE(DecomposeLamAlef(0x0627).has_value());
  EXPECT_FALSE(DecomposeLamAlef(L'4').has_value());
  EXPECT_FALSE(DecomposeLamAlef(0xFEF4).has_value());
  EXPECT_FALSE(DecomposeLamAlef(0xFEFD).has_value());
}

TEST(OutlineSignatureTest, CharacterClassBoundaries) {
  EXPECT_FALSE(IsArabicLetterCodepoint(0x0620));
  EXPECT_TRUE(IsArabicLetterCodepoint(0x0621));
  EXPECT_TRUE(IsArabicLetterCodepoint(0x064A));
  EXPECT_FALSE(IsArabicLetterCodepoint(0x064B));
  EXPECT_FALSE(IsArabicLetterCodepoint(0xFEFB));

  EXPECT_FALSE(IsAsciiDigit(L'/'));
  EXPECT_TRUE(IsAsciiDigit(L'0'));
  EXPECT_TRUE(IsAsciiDigit(L'9'));
  EXPECT_FALSE(IsAsciiDigit(L':'));
}

TEST(FontDecoderConflictTest, LamAlefOutlineBecomesTwoLetters) {
  EXPECT_EQ(WideString(L"\u0644\u0627"),
            ApplyDisplayConflictPolicy(WideString(L'\u0644'), std::nullopt,
                                       static_cast<wchar_t>(0xFEFB)));
  EXPECT_EQ(WideString(L"\u0644\u0622"),
            ApplyDisplayConflictPolicy(WideString(L'\u0632'), std::nullopt,
                                       static_cast<wchar_t>(0xFEF5)));
  EXPECT_EQ(WideString(L"\u0644\u0625"),
            ApplyDisplayConflictPolicy(WideString(L'\u0632'), std::nullopt,
                                       static_cast<wchar_t>(0xFEFA)));
}

TEST(FontDecoderConflictTest, LamAlefOutlineDoesNotReplaceMultiCodepoint) {
  const WideString ligature(L"\u0644\u0627");
  EXPECT_EQ(ligature,
            ApplyDisplayConflictPolicy(ligature, std::nullopt,
                                       static_cast<wchar_t>(0xFEF7)));
}

TEST(FontDecoderConflictTest, FontProgramDigitBeatsLamAlefOutline) {
  EXPECT_EQ(WideString(L'2'),
            ApplyDisplayConflictPolicy(WideString(L'6'), L'2',
                                       static_cast<wchar_t>(0xFEFB)));
}

TEST(FontDecoderConflictTest, NonLigatureOutlineStaysSingleCharacter) {
  const WideString resolved = ApplyDisplayConflictPolicy(
      WideString(L'\u0632'), std::nullopt, L'\u0627');
  EXPECT_EQ(WideString(L'\u0627'), resolved);
}

TEST(FontDecoderConflictTest, DropsUnchangedArabicLetterWhenReferenceOmits) {
  const WideString zain(L'\u0632');
  EXPECT_TRUE(ShouldDropOmittedGlyph(zain, zain, true));
  EXPECT_TRUE(ShouldDropOmittedGlyph(WideString(L'\u0621'),
                                     WideString(L'\u0621'), true));
  EXPECT_TRUE(ShouldDropOmittedGlyph(WideString(L'\u064A'),
                                     WideString(L'\u064A'), true));
}

TEST(FontDecoderConflictTest, KeepsGlyphWhenReferenceDoesNotOmit) {
  const WideString zain(L'\u0632');
  EXPECT_FALSE(ShouldDropOmittedGlyph(zain, zain, false));
}

TEST(FontDecoderConflictTest, KeepsNonLetterGlyphsEvenWhenReferenceOmits) {
  EXPECT_FALSE(ShouldDropOmittedGlyph(WideString(L'7'), WideString(L'7'), true));
  EXPECT_FALSE(ShouldDropOmittedGlyph(WideString(L' '), WideString(L' '), true));
  EXPECT_FALSE(ShouldDropOmittedGlyph(WideString(L'\u060C'),
                                      WideString(L'\u060C'), true));
  EXPECT_FALSE(ShouldDropOmittedGlyph(WideString(L'\u0651'),
                                      WideString(L'\u0651'), true));
  EXPECT_FALSE(ShouldDropOmittedGlyph(WideString(static_cast<wchar_t>(0xFEFB)),
                                      WideString(static_cast<wchar_t>(0xFEFB)),
                                      true));
}

TEST(FontDecoderConflictTest, KeepsGlyphWhenAnotherTierReplacedIt) {
  EXPECT_FALSE(ShouldDropOmittedGlyph(WideString(L'\u0632'),
                                      WideString(L'\u064A'), true));
  EXPECT_FALSE(ShouldDropOmittedGlyph(WideString(L'\u0644'),
                                      WideString(L"\u0644\u0627"), true));
}

TEST(FontDecoderConflictTest, KeepsMultiCodepointToUnicodeEvenWhenReferenceOmits) {
  const WideString ligature(L"\u0644\u0627");
  EXPECT_FALSE(ShouldDropOmittedGlyph(ligature, ligature, true));
}

TEST(OutlineSignatureTest, IgnoresTranslationAndScale) {
  CFX_Path left;
  left.AppendLine(CFX_PointF(0, 0), CFX_PointF(10, 0));
  left.AppendLine(CFX_PointF(10, 0), CFX_PointF(10, 4));

  CFX_Path right;
  right.AppendLine(CFX_PointF(100, 50), CFX_PointF(300, 50));
  right.AppendLine(CFX_PointF(300, 50), CFX_PointF(300, 130));

  EXPECT_NE(0u, OutlineSignature(left));
  EXPECT_EQ(OutlineSignature(left), OutlineSignature(right));

  CFX_Path vertical;
  vertical.AppendLine(CFX_PointF(0, 0), CFX_PointF(0, 10));
  EXPECT_NE(OutlineSignature(left), OutlineSignature(vertical));
}

// A parenthesis-like polygon: tips at x = `tip_x`, belly at x = `belly_x`.
// With the belly on the left the outline has the shape of "(".
CFX_Path MakeParenOutline(float tip_x, float belly_x) {
  const float thickness = 4.f;
  CFX_Path path;
  path.AppendPoint(CFX_PointF(tip_x, 100), CFX_Path::Point::Type::kMove);
  path.AppendPoint(CFX_PointF(belly_x, 50), CFX_Path::Point::Type::kLine);
  path.AppendPoint(CFX_PointF(tip_x, 0), CFX_Path::Point::Type::kLine);
  const float dir = tip_x > belly_x ? 1.f : -1.f;
  path.AppendPoint(CFX_PointF(tip_x + dir * thickness, 0),
                   CFX_Path::Point::Type::kLine);
  path.AppendPoint(CFX_PointF(belly_x + dir * thickness, 50),
                   CFX_Path::Point::Type::kLine);
  path.AppendPointAndClose(CFX_PointF(tip_x + dir * thickness, 100),
                           CFX_Path::Point::Type::kLine);
  return path;
}

TEST(BracketShapeTest, OpeningParenthesisOutline) {
  EXPECT_EQ(BracketShape::kOpening,
            ClassifyBracketShape(MakeParenOutline(10, 0)));
}

TEST(BracketShapeTest, ClosingParenthesisOutline) {
  EXPECT_EQ(BracketShape::kClosing,
            ClassifyBracketShape(MakeParenOutline(0, 10)));
}

TEST(BracketShapeTest, SquareBracketOutlines) {
  CFX_Path open;  // "[": a bar on the left with arms reaching right.
  open.AppendPoint(CFX_PointF(0, 0), CFX_Path::Point::Type::kMove);
  open.AppendPoint(CFX_PointF(8, 0), CFX_Path::Point::Type::kLine);
  open.AppendPoint(CFX_PointF(8, 4), CFX_Path::Point::Type::kLine);
  open.AppendPoint(CFX_PointF(4, 4), CFX_Path::Point::Type::kLine);
  open.AppendPoint(CFX_PointF(4, 96), CFX_Path::Point::Type::kLine);
  open.AppendPoint(CFX_PointF(8, 96), CFX_Path::Point::Type::kLine);
  open.AppendPoint(CFX_PointF(8, 100), CFX_Path::Point::Type::kLine);
  open.AppendPointAndClose(CFX_PointF(0, 100), CFX_Path::Point::Type::kLine);
  EXPECT_EQ(BracketShape::kOpening, ClassifyBracketShape(open));

  CFX_Path close;  // "]"
  close.AppendPoint(CFX_PointF(8, 0), CFX_Path::Point::Type::kMove);
  close.AppendPoint(CFX_PointF(0, 0), CFX_Path::Point::Type::kLine);
  close.AppendPoint(CFX_PointF(0, 4), CFX_Path::Point::Type::kLine);
  close.AppendPoint(CFX_PointF(4, 4), CFX_Path::Point::Type::kLine);
  close.AppendPoint(CFX_PointF(4, 96), CFX_Path::Point::Type::kLine);
  close.AppendPoint(CFX_PointF(0, 96), CFX_Path::Point::Type::kLine);
  close.AppendPoint(CFX_PointF(0, 100), CFX_Path::Point::Type::kLine);
  close.AppendPointAndClose(CFX_PointF(8, 100), CFX_Path::Point::Type::kLine);
  EXPECT_EQ(BracketShape::kClosing, ClassifyBracketShape(close));
}

TEST(BracketShapeTest, SymmetricOrEmptyOutlineIsUnknown) {
  EXPECT_EQ(BracketShape::kUnknown, ClassifyBracketShape(CFX_Path()));

  // A plain vertical bar has no orientation.
  CFX_Path bar;
  bar.AppendRect(0, 0, 4, 100);
  EXPECT_EQ(BracketShape::kUnknown, ClassifyBracketShape(bar));
}

TEST(BracketShapeTest, StandardShapeOfMirrorablePairs) {
  for (wchar_t ch : {L'(', L'[', L'{', L'<', wchar_t{0x00AB}, wchar_t{0x2039}}) {
    EXPECT_EQ(BracketShape::kOpening, StandardBracketShape(ch))
        << static_cast<int>(ch);
  }
  for (wchar_t ch : {L')', L']', L'}', L'>', wchar_t{0x00BB}, wchar_t{0x203A}}) {
    EXPECT_EQ(BracketShape::kClosing, StandardBracketShape(ch))
        << static_cast<int>(ch);
  }
  EXPECT_FALSE(StandardBracketShape(L'A').has_value());
  EXPECT_FALSE(StandardBracketShape(L'5').has_value());
  EXPECT_FALSE(StandardBracketShape(0x0627).has_value());
}

// bct.pdf and ordinary RTL text: the glyph is drawn like its ToUnicode value.
TEST(PreMirroredBracketTest, GlyphMatchingToUnicodeIsNotPreMirrored) {
  EXPECT_FALSE(IsPreMirroredBracket(L'(', BracketShape::kOpening, false));
  EXPECT_FALSE(IsPreMirroredBracket(L')', BracketShape::kClosing, false));
  EXPECT_FALSE(IsPreMirroredBracket(L'[', BracketShape::kOpening, false));
  EXPECT_FALSE(IsPreMirroredBracket(L'>', BracketShape::kClosing, false));
}

// bct2.pdf amounts: ToUnicode ")" on a glyph drawn "(" and vice versa.
TEST(PreMirroredBracketTest, GlyphOppositeToUnicodeIsPreMirrored) {
  EXPECT_TRUE(IsPreMirroredBracket(L')', BracketShape::kOpening, false));
  EXPECT_TRUE(IsPreMirroredBracket(L'(', BracketShape::kClosing, false));
  EXPECT_TRUE(IsPreMirroredBracket(L']', BracketShape::kOpening, false));
  EXPECT_TRUE(IsPreMirroredBracket(0x00AB, BracketShape::kClosing, false));
}

TEST(PreMirroredBracketTest, UnknownShapeOrNonBracketNeverPreMirrored) {
  EXPECT_FALSE(IsPreMirroredBracket(L'(', BracketShape::kUnknown, false));
  EXPECT_FALSE(IsPreMirroredBracket(L'A', BracketShape::kClosing, false));
  EXPECT_FALSE(IsPreMirroredBracket(L'5', BracketShape::kOpening, false));
}

TEST(PreMirroredBracketTest, FlippedTextMatrixSwapsTheDrawnShape) {
  // A mirrored text matrix turns a "(" outline into a drawn ")".
  EXPECT_FALSE(IsPreMirroredBracket(L')', BracketShape::kOpening, true));
  EXPECT_TRUE(IsPreMirroredBracket(L'(', BracketShape::kOpening, true));
}

TEST(PreMirroredBracketTest, ClassifiedOutlinesDriveTheDecision) {
  const BracketShape opening = ClassifyBracketShape(MakeParenOutline(10, 0));
  const BracketShape closing = ClassifyBracketShape(MakeParenOutline(0, 10));
  EXPECT_TRUE(IsPreMirroredBracket(L')', opening, false));
  EXPECT_FALSE(IsPreMirroredBracket(L'(', opening, false));
  EXPECT_TRUE(IsPreMirroredBracket(L'(', closing, false));
  EXPECT_FALSE(IsPreMirroredBracket(L')', closing, false));
}

// RTL emission: a standard bracket is mirrored, a pre-mirrored one is not.
// bct2.pdf visual "(50 000 دينار)" has ToUnicode ")" on the left "(" glyph and
// "(" on the right ")" glyph; both are logical already.
TEST(RtlEmissionCharTest, StandardBracketsAreMirrored) {
  EXPECT_EQ(L')', cpdf_textpage_arabic_extract::RtlEmissionChar(L'(', false));
  EXPECT_EQ(L'(', cpdf_textpage_arabic_extract::RtlEmissionChar(L')', false));
  EXPECT_EQ(L']', cpdf_textpage_arabic_extract::RtlEmissionChar(L'[', false));
  EXPECT_EQ(L'5', cpdf_textpage_arabic_extract::RtlEmissionChar(L'5', false));
}

TEST(RtlEmissionCharTest, PreMirroredBracketsAreNotMirroredAgain) {
  EXPECT_EQ(L'(', cpdf_textpage_arabic_extract::RtlEmissionChar(L'(', true));
  EXPECT_EQ(L')', cpdf_textpage_arabic_extract::RtlEmissionChar(L')', true));
}

TEST(RtlEmissionCharTest, AmountLineKeepsLogicalBracketOrder) {
  struct Glyph {
    wchar_t to_unicode;
    BracketShape drawn;
  };
  // Logical order (rightmost glyph first): "(" ... ")".
  const Glyph logical[] = {{L'(', BracketShape::kClosing},
                           {L')', BracketShape::kOpening}};
  std::wstring out;
  for (const Glyph& glyph : logical) {
    out.push_back(cpdf_textpage_arabic_extract::RtlEmissionChar(
        glyph.to_unicode, IsPreMirroredBracket(glyph.to_unicode, glyph.drawn,
                                               false)));
  }
  EXPECT_EQ(L"()", out);
}

// LEG-011: bct2.pdf bullets are SymbolMT gid 16 with ToUnicode U+2212. The
// outline of the minus bar is close to U+0635 and used to replace it.
TEST(FontDecoderConflictTest, SymbolicFontKeepsMinusSignToUnicode) {
  EXPECT_EQ(WideString(L'\u2212'),
            ApplyDisplayConflictPolicy(WideString(L'\u2212'), std::nullopt,
                                       L'\u0635', /*symbolic_font=*/true));
}

TEST(FontDecoderConflictTest, SymbolicFontKeepsSymbolOverFontProgram) {
  EXPECT_EQ(WideString(L'\u2212'),
            ApplyDisplayConflictPolicy(WideString(L'\u2212'), L'\u0635',
                                       std::nullopt, /*symbolic_font=*/true));
  EXPECT_EQ(WideString(L'\u2022'),
            ApplyDisplayConflictPolicy(WideString(L'\u2022'), std::nullopt,
                                       L'\u0635', /*symbolic_font=*/true));
}

TEST(FontDecoderConflictTest, SymbolicFontStillRepairsLettersDigitsAndBlanks) {
  EXPECT_EQ(WideString(L'\u064A'),
            ApplyDisplayConflictPolicy(WideString(L'\u0632'), std::nullopt,
                                       L'\u064A', /*symbolic_font=*/true));
  EXPECT_EQ(WideString(L'2'),
            ApplyDisplayConflictPolicy(WideString(L'6'), L'2', std::nullopt,
                                       /*symbolic_font=*/true));
  EXPECT_EQ(WideString(L'\u0635'),
            ApplyDisplayConflictPolicy(WideString(L' '), std::nullopt,
                                       L'\u0635', /*symbolic_font=*/true));
  EXPECT_EQ(WideString(L'\u0635'),
            ApplyDisplayConflictPolicy(WideString(L'\uFFFD'), std::nullopt,
                                       L'\u0635', /*symbolic_font=*/true));
}

TEST(FontDecoderConflictTest, NonSymbolicFontKeepsExistingOutlinePolicy) {
  // Without the symbolic flag the LEG-005 behavior is unchanged.
  EXPECT_EQ(WideString(L'\u0635'),
            ApplyDisplayConflictPolicy(WideString(L'\u2212'), std::nullopt,
                                       L'\u0635'));
  EXPECT_EQ(WideString(L'\u0635'),
            ApplyDisplayConflictPolicy(WideString(L'\u2212'), std::nullopt,
                                       L'\u0635', /*symbolic_font=*/false));
}

TEST(FontDecoderConflictTest, OutlineReplaceableToUnicodeClasses) {
  EXPECT_TRUE(IsOutlineReplaceableToUnicode(L'5'));
  EXPECT_TRUE(IsOutlineReplaceableToUnicode(L'\u0635'));
  EXPECT_TRUE(IsOutlineReplaceableToUnicode(L'\uFEFB'));
  EXPECT_TRUE(IsOutlineReplaceableToUnicode(L' '));
  EXPECT_TRUE(IsOutlineReplaceableToUnicode(L'\u00A0'));
  EXPECT_TRUE(IsOutlineReplaceableToUnicode(L'\uFFFD'));
  EXPECT_TRUE(IsOutlineReplaceableToUnicode(L'\uE001'));
  EXPECT_FALSE(IsOutlineReplaceableToUnicode(L'\u2212'));
  EXPECT_FALSE(IsOutlineReplaceableToUnicode(L'\u2022'));
  EXPECT_FALSE(IsOutlineReplaceableToUnicode(L'-'));
  EXPECT_FALSE(IsOutlineReplaceableToUnicode(L'A'));
}

// CBUAE / LEG-016: kashida stretchers may be named as a false alef or as a
// blank/placeholder (U+FFFD). Real letters, digits, tatweel, and punctuation
// must not be treated as kashida ToUnicode candidates.
TEST(FontDecoderConflictTest, KashidaToUnicodeCandidateClasses) {
  EXPECT_TRUE(IsKashidaToUnicodeCandidate(L'\u0627'));  // alef
  EXPECT_TRUE(IsKashidaToUnicodeCandidate(L'\u0622'));
  EXPECT_TRUE(IsKashidaToUnicodeCandidate(L'\u0623'));
  EXPECT_TRUE(IsKashidaToUnicodeCandidate(L'\u0625'));
  EXPECT_TRUE(IsKashidaToUnicodeCandidate(L'\u0671'));
  EXPECT_TRUE(IsKashidaToUnicodeCandidate(L' '));
  EXPECT_TRUE(IsKashidaToUnicodeCandidate(L'\u00A0'));
  EXPECT_TRUE(IsKashidaToUnicodeCandidate(L'\uFFFD'));
  EXPECT_TRUE(IsKashidaToUnicodeCandidate(L'\uE001'));
  EXPECT_TRUE(IsKashidaToUnicodeCandidate(L'\0'));

  EXPECT_FALSE(IsKashidaToUnicodeCandidate(L'\u0640'));  // tatweel
  EXPECT_FALSE(IsKashidaToUnicodeCandidate(L'\u0635'));  // sad
  EXPECT_FALSE(IsKashidaToUnicodeCandidate(L'\u0645'));  // meem
  EXPECT_FALSE(IsKashidaToUnicodeCandidate(L'5'));
  EXPECT_FALSE(IsKashidaToUnicodeCandidate(L'-'));
  EXPECT_FALSE(IsKashidaToUnicodeCandidate(L'\u2212'));
  EXPECT_FALSE(IsKashidaToUnicodeCandidate(L'A'));
}

// LEG-012: in non-symbolic fonts (Times New Roman gid 16, Helvetica gid 16,
// Cambria gid 486, ...) the outline of "-" is 62-64 raster units from tatweel,
// inside the accept limit. Tatweel is strong RTL (AL), so one replaced hyphen
// flipped a whole Latin page to RTL ordering.
TEST(FontDecoderConflictTest, NonSymbolicHyphenIsNotReplacedByTatweel) {
  EXPECT_EQ(WideString(L'-'),
            ApplyDisplayConflictPolicy(WideString(L'-'), std::nullopt,
                                       L'\u0640', /*symbolic_font=*/false));
  EXPECT_EQ(WideString(L'-'),
            ApplyDisplayConflictPolicy(WideString(L'-'), std::nullopt,
                                       L'\u0640'));
  EXPECT_EQ(WideString(L'\u00AD'),
            ApplyDisplayConflictPolicy(WideString(L'\u00AD'), std::nullopt,
                                       L'\u0640'));
}

TEST(FontDecoderConflictTest, OtherPunctuationIsNotReplacedByTatweel) {
  for (wchar_t ch : {L'.', L',', L'_', L'~', L'=', L'+', L'\u2010', L'\u2013',
                     L'\u2014', L'\u2212'}) {
    EXPECT_EQ(WideString(ch),
              ApplyDisplayConflictPolicy(WideString(ch), std::nullopt,
                                         L'\u0640'))
        << static_cast<int>(ch);
  }
}

TEST(FontDecoderConflictTest, GenuineTatweelKeepsItsToUnicode) {
  EXPECT_EQ(WideString(L'\u0640'),
            ApplyDisplayConflictPolicy(WideString(L'\u0640'), std::nullopt,
                                       L'\u0640'));
  // A blank or placeholder mapping on a tatweel-shaped glyph is still
  // repaired by the outline.
  EXPECT_EQ(WideString(L'\u0640'),
            ApplyDisplayConflictPolicy(WideString(L' '), std::nullopt,
                                       L'\u0640'));
  EXPECT_EQ(WideString(L'\u0640'),
            ApplyDisplayConflictPolicy(WideString(L'\uFFFD'), std::nullopt,
                                       L'\u0640'));
}

TEST(FontDecoderConflictTest, HyphenGuardOnlyBlocksTatweel) {
  // Another Arabic letter still repairs a punctuation mapping (LEG-005), and
  // a letter or digit mapping still follows a tatweel outline.
  EXPECT_EQ(WideString(L'\u0635'),
            ApplyDisplayConflictPolicy(WideString(L'-'), std::nullopt,
                                       L'\u0635'));
  EXPECT_EQ(WideString(L'\u0640'),
            ApplyDisplayConflictPolicy(WideString(L'a'), std::nullopt,
                                       L'\u0640'));
}

TEST(FontDecoderConflictTest, HyphenToUnicodeStaysWhenNoOutlineMatches) {
  EXPECT_EQ(WideString(L'-'),
            ApplyDisplayConflictPolicy(WideString(L'-'), std::nullopt,
                                       std::nullopt));
}

// LEG-016: dot variants and dot counting.

// Appends a rectangular contour. A counter winds against the body.
void AppendContour(CFX_Path* path,
                   float left,
                   float bottom,
                   float right,
                   float top,
                   bool counter_clockwise) {
  if (counter_clockwise) {
    path->AppendPoint(CFX_PointF(left, bottom), CFX_Path::Point::Type::kMove);
    path->AppendPoint(CFX_PointF(right, bottom), CFX_Path::Point::Type::kLine);
    path->AppendPoint(CFX_PointF(right, top), CFX_Path::Point::Type::kLine);
    path->AppendPointAndClose(CFX_PointF(left, top),
                              CFX_Path::Point::Type::kLine);
    return;
  }
  path->AppendPoint(CFX_PointF(left, bottom), CFX_Path::Point::Type::kMove);
  path->AppendPoint(CFX_PointF(left, top), CFX_Path::Point::Type::kLine);
  path->AppendPoint(CFX_PointF(right, top), CFX_Path::Point::Type::kLine);
  path->AppendPointAndClose(CFX_PointF(right, bottom),
                            CFX_Path::Point::Type::kLine);
}

TEST(DotVariantTest, FamiliesGroupLettersThatDifferOnlyByDots) {
  EXPECT_TRUE(AreDotVariants(L'\u062A', L'\u0646'));  // ta, nun
  EXPECT_TRUE(AreDotVariants(L'\u064A', L'\u0628'));  // ya, ba
  EXPECT_TRUE(AreDotVariants(L'\u062C', L'\u062E'));  // jim, kha
  EXPECT_TRUE(AreDotVariants(L'\u0641', L'\u0642'));  // fa, qaf
  EXPECT_FALSE(AreDotVariants(L'\u062A', L'\u062A'));
  EXPECT_FALSE(AreDotVariants(L'\u0628', L'\u0631'));
  // Alef and waw carry a hamza, which a raster does see.
  EXPECT_FALSE(AreDotVariants(L'\u0627', L'\u0623'));
  EXPECT_FALSE(AreDotVariants(L'\u0648', L'\u0624'));
}

TEST(DotVariantTest, LetterInFamilyWithDotsPicksTheMatchingMember) {
  EXPECT_EQ(L'\u0628', LetterInFamilyWithDots(L'\u0646', {0, 1}).value());
  EXPECT_EQ(L'\u062A', LetterInFamilyWithDots(L'\u0646', {2, 0}).value());
  EXPECT_EQ(L'\u062B', LetterInFamilyWithDots(L'\u0628', {3, 0}).value());
  EXPECT_EQ(L'\u064A', LetterInFamilyWithDots(L'\u0628', {0, 2}).value());
  EXPECT_EQ(L'\u062D', LetterInFamilyWithDots(L'\u062E', {0, 0}).value());
  EXPECT_EQ(L'\u0642', LetterInFamilyWithDots(L'\u0641', {2, 0}).value());
  // No member carries these dots, or the letter has no family.
  EXPECT_FALSE(LetterInFamilyWithDots(L'\u0628', {5, 5}).has_value());
  EXPECT_FALSE(LetterInFamilyWithDots(L'\u0627', {1, 0}).has_value());
}

TEST(DotVariantTest, CountOutlineDotsSeesDotsAboveAndBelow) {
  CFX_Path above;
  AppendContour(&above, 0.0f, 0.06f, 0.28f, 0.37f, true);
  AppendContour(&above, 0.08f, 0.43f, 0.19f, 0.54f, true);
  ASSERT_TRUE(CountOutlineDots(above).has_value());
  EXPECT_EQ((OutlineDots{1, 0}), CountOutlineDots(above).value());

  // Two dots drawn as one wide contour under the body.
  CFX_Path below;
  AppendContour(&below, 0.0f, 0.06f, 0.28f, 0.37f, true);
  AppendContour(&below, 0.03f, -0.13f, 0.25f, -0.01f, true);
  ASSERT_TRUE(CountOutlineDots(below).has_value());
  EXPECT_EQ((OutlineDots{0, 2}), CountOutlineDots(below).value());

  CFX_Path bare;
  AppendContour(&bare, 0.0f, 0.06f, 0.28f, 0.37f, true);
  ASSERT_TRUE(CountOutlineDots(bare).has_value());
  EXPECT_EQ((OutlineDots{0, 0}), CountOutlineDots(bare).value());
}

TEST(DotVariantTest, CountOutlineDotsIgnoresCounters) {
  // The hole of fa winds against the body and is not a dot.
  CFX_Path path;
  AppendContour(&path, 0.0f, 0.06f, 0.30f, 0.46f, true);
  AppendContour(&path, 0.13f, 0.30f, 0.22f, 0.38f, false);
  AppendContour(&path, 0.12f, 0.53f, 0.24f, 0.64f, true);
  ASSERT_TRUE(CountOutlineDots(path).has_value());
  EXPECT_EQ((OutlineDots{1, 0}), CountOutlineDots(path).value());
}

// LEG-016: CPDF_ToUnicodeMap empty destinations and single-char enumeration
// (run here inside fpdftext_unittests since cpdf_tounicodemap_unittest.cpp is
// not built in the CMake fpdftext_unittests target).

TEST(ToUnicodeMapLeg016Test, EmptyDestinationIsExplicitlyEmpty) {
  static constexpr uint8_t kInput[] =
      "3 beginbfchar<01><0627><02><><03><0020>endbfchar";
  CPDF_ToUnicodeMap map(pdfium::MakeRetain<CPDF_Stream>(kInput));
  EXPECT_EQ(L"\x0627", map.Lookup(0x01));
  EXPECT_TRUE(map.Lookup(0x02).IsEmpty());
  EXPECT_FALSE(map.IsExplicitlyEmpty(0x01));
  EXPECT_TRUE(map.IsExplicitlyEmpty(0x02));
  EXPECT_FALSE(map.IsExplicitlyEmpty(0x03));
  EXPECT_FALSE(map.IsExplicitlyEmpty(0x04));
}

TEST(ToUnicodeMapLeg016Test, EmptyDestinationInRangeArrayAndSingleMappings) {
  static constexpr uint8_t kInput[] =
      "1 beginbfrange<10><13>[<0627><><06440627><0628>]endbfrange";
  CPDF_ToUnicodeMap map(pdfium::MakeRetain<CPDF_Stream>(kInput));
  EXPECT_TRUE(map.IsExplicitlyEmpty(0x11));
  EXPECT_FALSE(map.IsExplicitlyEmpty(0x12));
  const auto singles = map.GetSingleCharMappings();
  ASSERT_EQ(2u, singles.size());
  EXPECT_EQ(0x10u, singles[0].first);
  EXPECT_EQ(L'\u0627', singles[0].second);
  EXPECT_EQ(0x13u, singles[1].first);
  EXPECT_EQ(L'\u0628', singles[1].second);
}

// LEG-016: same-font outline consistency and non-empty-outline <0020> recovery.

TEST(SameFontRecoveryTest, BlankToUnicodeRecoversNonEmptyOutline) {
  CFX_Path letter_path;
  AppendContour(&letter_path, 0.0f, 0.0f, 0.4f, 0.6f, true);

  OutlineSignatureIndex same_font_index;
  same_font_index.Add(OutlineSignature(letter_path), L'\u0648');

  // Translated copy of the exact same glyph outline mapped to <0020>.
  CFX_Path shifted_copy;
  AppendContour(&shifted_copy, 0.15f, 0.05f, 0.55f, 0.65f, true);
  EXPECT_EQ(L'\u0648',
            RecoverBlankToUnicodeFromSameFont(0x0020, &shifted_copy,
                                              same_font_index)
                .value_or(0));
  EXPECT_EQ(L'\u0648',
            RecoverBlankToUnicodeFromSameFont(0x00A0, &shifted_copy,
                                              same_font_index)
                .value_or(0));
  EXPECT_EQ(L'\u0648',
            RecoverBlankToUnicodeFromSameFont(0xFFFD, &shifted_copy,
                                              same_font_index)
                .value_or(0));
  EXPECT_EQ(L'\u0648',
            RecoverBlankToUnicodeFromSameFont(0xE010, &shifted_copy,
                                              same_font_index)
                .value_or(0));
  EXPECT_EQ(L'\u0648',
            RecoverExactSameFontCharacter(&shifted_copy, same_font_index)
                .value_or(0));
}

TEST(SameFontRecoveryTest, RealSpaceEmptyOutlineAndNonBlankLetterStayIntact) {
  CFX_Path letter_path;
  AppendContour(&letter_path, 0.0f, 0.0f, 0.4f, 0.6f, true);
  OutlineSignatureIndex same_font_index;
  same_font_index.Add(OutlineSignature(letter_path), L'\u0648');

  // Empty contours (real space glyph) or null path must never be replaced.
  CFX_Path empty_path;
  EXPECT_FALSE(
      RecoverBlankToUnicodeFromSameFont(0x0020, &empty_path, same_font_index)
          .has_value());
  EXPECT_FALSE(
      RecoverBlankToUnicodeFromSameFont(0x0020, nullptr, same_font_index)
          .has_value());

  // Non-blank ToUnicode values are not replaced by same-font blank recovery.
  EXPECT_FALSE(RecoverBlankToUnicodeFromSameFont(L'\u0627', &letter_path,
                                                 same_font_index)
                   .has_value());

  // Signature tie across two different letters in the same font returns nullopt.
  same_font_index.Add(OutlineSignature(letter_path), L'\u0643');
  EXPECT_FALSE(
      RecoverBlankToUnicodeFromSameFont(0x0020, &letter_path, same_font_index)
          .has_value());
  EXPECT_FALSE(
      RecoverExactSameFontCharacter(&letter_path, same_font_index).has_value());
}

TEST(SameFontRecoveryTest, ExactDigitReplacesConflictingToUnicode) {
  CFX_Path one_path;
  AppendContour(&one_path, 0.0f, 0.0f, 0.2f, 0.9f, true);
  OutlineSignatureIndex index;
  index.Add(OutlineSignature(one_path), L'1');
  EXPECT_EQ(L'1',
            RecoverExactAsciiDigit(L'9', &one_path, index).value_or(0));
  EXPECT_FALSE(RecoverExactAsciiDigit(L'1', &one_path, index).has_value());

  index.Add(OutlineSignature(one_path), L'9');
  EXPECT_FALSE(RecoverExactAsciiDigit(L'9', &one_path, index).has_value());

  CFX_Path letter_path;
  AppendContour(&letter_path, 0.3f, 0.1f, 0.8f, 0.7f, true);
  OutlineSignatureIndex letters;
  letters.Add(OutlineSignature(letter_path), L'o');
  EXPECT_FALSE(RecoverExactAsciiDigit(L'0', &letter_path, letters).has_value());
  EXPECT_FALSE(RecoverExactAsciiDigit(L'o', &letter_path, letters).has_value());
}

// LEG-016: OpenType GSUB single/alternate-substitution closure tests.

void AppendBeU16(std::vector<uint8_t>* buf, uint16_t v) {
  buf->push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
  buf->push_back(static_cast<uint8_t>(v & 0xFF));
}

void AppendBeU32(std::vector<uint8_t>* buf, uint32_t v) {
  buf->push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
  buf->push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
  buf->push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
  buf->push_back(static_cast<uint8_t>(v & 0xFF));
}

TEST(GsubClosureTest, SingleExtensionAndAlternateSubstPropagateSeeds) {
  // Build a minimal valid GSUB table with 2 lookups:
  //   Lookup 0: LookupType 7 (ExtensionSubst) -> LookupType 1 Format 2
  //             maps GID 195 (waw) -> GID 680, GID 366 (shin) -> GID 695.
  //   Lookup 1: LookupType 3 (AlternateSubst)
  //             maps GID 680 -> [GID 900], and GID 100 -> [GID 999],
  //             GID 101 -> [GID 999] (ambiguous collision).
  std::vector<uint8_t> gsub;
  // Header (10 bytes): major=1, minor=0, scriptList=0, featureList=0,
  // lookupList=10.
  AppendBeU16(&gsub, 1);
  AppendBeU16(&gsub, 0);
  AppendBeU16(&gsub, 0);
  AppendBeU16(&gsub, 0);
  AppendBeU16(&gsub, 10);

  // LookupList at offset 10: count=2, offsets filled below.
  const size_t ll_off = gsub.size();
  AppendBeU16(&gsub, 2);
  const size_t l0_ptr_pos = gsub.size();
  AppendBeU16(&gsub, 0);
  const size_t l1_ptr_pos = gsub.size();
  AppendBeU16(&gsub, 0);

  auto patch_u16 = [&](size_t pos, uint16_t val) {
    gsub[pos] = static_cast<uint8_t>((val >> 8) & 0xFF);
    gsub[pos + 1] = static_cast<uint8_t>(val & 0xFF);
  };

  // Lookup 0 (ExtensionSubst -> SingleSubst format 2)
  const size_t l0_off = gsub.size();
  patch_u16(l0_ptr_pos, static_cast<uint16_t>(l0_off - ll_off));
  AppendBeU16(&gsub, 7);  // lookupType = ExtensionSubst
  AppendBeU16(&gsub, 0);  // lookupFlag
  AppendBeU16(&gsub, 1);  // subTableCount
  AppendBeU16(&gsub, 8);  // subtable[0] offset from l0_off
  // ExtensionSubst subtable at l0_off + 8 (8 bytes):
  AppendBeU16(&gsub, 1);  // substFormat = 1
  AppendBeU16(&gsub, 1);  // extensionLookupType = SingleSubst
  AppendBeU32(&gsub, 8);  // extensionOffset = 8 (immediately follows)
  // SingleSubst format 2 at l0_off + 16:
  AppendBeU16(&gsub, 2);   // substFormat = 2
  AppendBeU16(&gsub, 10);  // coverageOffset = 10
  AppendBeU16(&gsub, 2);   // glyphCount = 2
  AppendBeU16(&gsub, 680);
  AppendBeU16(&gsub, 695);
  // Coverage format 1 (6 bytes): [195, 366]
  AppendBeU16(&gsub, 1);
  AppendBeU16(&gsub, 2);
  AppendBeU16(&gsub, 195);
  AppendBeU16(&gsub, 366);

  // Lookup 1 (AlternateSubst)
  const size_t l1_off = gsub.size();
  patch_u16(l1_ptr_pos, static_cast<uint16_t>(l1_off - ll_off));
  AppendBeU16(&gsub, 3);  // lookupType = AlternateSubst
  AppendBeU16(&gsub, 0);
  AppendBeU16(&gsub, 1);
  AppendBeU16(&gsub, 8);  // subtable[0] offset from l1_off
  // AlternateSubst subtable at l1_off + 8:
  const size_t a_off = gsub.size();
  AppendBeU16(&gsub, 1);   // substFormat = 1
  AppendBeU16(&gsub, 12);  // coverageOffset
  AppendBeU16(&gsub, 3);   // alternateSetCount = 3
  const size_t alt0_pos = gsub.size();
  AppendBeU16(&gsub, 0);
  const size_t alt1_pos = gsub.size();
  AppendBeU16(&gsub, 0);
  const size_t alt2_pos = gsub.size();
  AppendBeU16(&gsub, 0);
  // Coverage format 1 at a_off + 12: [100, 101, 680]
  AppendBeU16(&gsub, 1);
  AppendBeU16(&gsub, 3);
  AppendBeU16(&gsub, 100);
  AppendBeU16(&gsub, 101);
  AppendBeU16(&gsub, 680);
  // AltSet 0 (for 100): [999]
  patch_u16(alt0_pos, static_cast<uint16_t>(gsub.size() - a_off));
  AppendBeU16(&gsub, 1);
  AppendBeU16(&gsub, 999);
  // AltSet 1 (for 101): [999]
  patch_u16(alt1_pos, static_cast<uint16_t>(gsub.size() - a_off));
  AppendBeU16(&gsub, 1);
  AppendBeU16(&gsub, 999);
  // AltSet 2 (for 680): [900]
  patch_u16(alt2_pos, static_cast<uint16_t>(gsub.size() - a_off));
  AppendBeU16(&gsub, 1);
  AppendBeU16(&gsub, 900);

  const std::unordered_map<uint16_t, wchar_t> seeds = {
      {195, L'\u0648'},  // waw
      {366, L'\u0634'},  // shin
      {100, L'\u0628'},  // ba
      {101, L'\u062A'},  // ta
  };
  const auto derived = DeriveGsubSingleLetterGids(gsub, seeds);
  ASSERT_EQ(1u, derived.count(680));
  EXPECT_EQ(L'\u0648', derived.at(680));
  ASSERT_EQ(1u, derived.count(900));
  EXPECT_EQ(L'\u0648', derived.at(900));
  ASSERT_EQ(1u, derived.count(695));
  EXPECT_EQ(L'\u0634', derived.at(695));
  // GID 999 is reachable from both ba and ta -> dropped as ambiguous.
  EXPECT_EQ(0u, derived.count(999));
}

TEST(GsubClosureTest, TruncatedTableReturnsSeedsSafely) {
  static constexpr uint8_t kShort[] = {0x00, 0x01, 0x00, 0x00, 0x00};
  const std::unordered_map<uint16_t, wchar_t> seeds = {{195, L'\u0648'}};
  const auto derived = DeriveGsubSingleLetterGids(kShort, seeds);
  ASSERT_EQ(1u, derived.count(195));
  EXPECT_EQ(L'\u0648', derived.at(195));
}

// LEG-016: Per-font GID trust isolation, bold reference loading, omitted-glyph
// non-hijack, and Simplified Arabic GSUB alternate resolution.
struct ScopedGEModule {
  ScopedGEModule() { CFX_GEModule::Create(nullptr); }
  ~ScopedGEModule() { CFX_GEModule::Destroy(); }
};

TEST(SystemFontOutlineMatcherTest,
     TrustIsIsolatedPerFontObjectAndOmittedGlyphNotHijacked) {
  ScopedGEModule ge;
  CFX_Font times_bold;
  times_bold.LoadSubst("Times New Roman,Bold", /*bTrueType=*/true,
                       FXFONT_USEEXTERNATTR, pdfium::kFontWeightBold,
                       /*italic_angle=*/0, FX_CodePage::kDefANSI,
                       /*bVertical=*/false);
  RetainPtr<CFX_Face> bold_face = times_bold.GetFace();
  if (!bold_face || bold_face->GetFamilyName() != "Times New Roman") {
    GTEST_SKIP() << "Times New Roman,Bold system font not available";
  }
  bold_face->SelectCharMap(fxge::FontEncoding::kUnicode);
  const int lam_final_gid = bold_face->GetCharIndex(0xFEDE);
  if (lam_final_gid <= 0) {
    GTEST_SKIP() << "Times New Roman,Bold lacks Arabic presentation forms";
  }

  SystemFontOutlineMatcher matcher;
  // Confirm font_obj_num 483 as Times New Roman,Bold via a real Arabic GID.
  const auto lam_match =
      matcher.MatchWithConfidence(bold_face.Get(), 483, lam_final_gid);
  ASSERT_TRUE(lam_match.character.has_value());
  EXPECT_EQ(L'\u0644', *lam_match.character);
  EXPECT_EQ(-1, lam_match.raster_distance);

  // Justification stretcher GID 0x0467 is omitted by Times New Roman,Bold:
  // it must NOT be hijacked by another face's tatweel raster, and
  // ReferenceOmitsGlyph must report true ONLY for confirmed font 483,
  // never leaking to an unrelated font_obj_num (e.g. 2347 on the same page).
  const auto stretcher =
      matcher.MatchWithConfidence(bold_face.Get(), 483, 0x0467);
  EXPECT_FALSE(stretcher.character.has_value());
  EXPECT_TRUE(matcher.ReferenceOmitsGlyph(483, 0x0467));
  EXPECT_FALSE(matcher.ReferenceOmitsGlyph(2347, 0x0467));
}

TEST(SystemFontOutlineMatcherTest,
     SimplifiedArabicResolvesCmapAndGsubAlternates) {
  ScopedGEModule ge;
  CFX_Font simpo;
  simpo.LoadSubst("Simplified Arabic", /*bTrueType=*/true, FXFONT_USEEXTERNATTR,
                  pdfium::kFontWeightNormal, /*italic_angle=*/0,
                  FX_CodePage::kDefANSI, /*bVertical=*/false);
  RetainPtr<CFX_Face> face = simpo.GetFace();
  if (!face || face->GetFamilyName() != "Simplified Arabic") {
    GTEST_SKIP() << "Simplified Arabic system font not available";
  }
  face->SelectCharMap(fxge::FontEncoding::kUnicode);
  const int waw_iso = face->GetCharIndex(0x0648);
  if (waw_iso <= 0) {
    GTEST_SKIP() << "Simplified Arabic lacks Arabic cmap";
  }

  SystemFontOutlineMatcher matcher;
  // Isolated waw (in cmap, GID 0x00C3 in Windows simpo.ttf).
  const auto iso_match = matcher.MatchWithConfidence(face.Get(), 2347, waw_iso);
  ASSERT_TRUE(iso_match.character.has_value());
  EXPECT_EQ(L'\u0648', *iso_match.character);
  EXPECT_EQ(-1, iso_match.raster_distance);

  // Contextual GSUB alternates in Windows simpo.ttf (0x02A8 = final waw,
  // 0x02B7 = medial shin) are only present when GSUB closure indexed them.
  if (waw_iso == 0x00C3) {
    const auto final_waw =
        matcher.MatchWithConfidence(face.Get(), 2347, 0x02A8);
    ASSERT_TRUE(final_waw.character.has_value());
    EXPECT_EQ(L'\u0648', *final_waw.character);
    EXPECT_EQ(-1, final_waw.raster_distance);

    const auto medial_shin =
        matcher.MatchWithConfidence(face.Get(), 2347, 0x02B7);
    ASSERT_TRUE(medial_shin.character.has_value());
    EXPECT_EQ(L'\u0634', *medial_shin.character);
    EXPECT_EQ(-1, medial_shin.raster_distance);
  }
}

// LEG-057: Eastern Arabic-Indic digit indexing and ASCII→Eastern promotion.
TEST(OutlineSignatureIndexTest, IndexedCharacterAcceptsEasternDigits) {
  for (uint32_t cp = 0x0660; cp <= 0x0669; ++cp) {
    ASSERT_TRUE(IndexedCharacterForCodepoint(cp).has_value()) << cp;
    EXPECT_EQ(static_cast<wchar_t>(cp),
              IndexedCharacterForCodepoint(cp).value());
  }
  EXPECT_TRUE(IsEasternArabicIndicDigit(0x0665));
  EXPECT_FALSE(IsEasternArabicIndicDigit(L'5'));
}

TEST(FontDecoderConflictTest, PromoteAsciiDigitToEasternWhenOutlineStrong) {
  for (int k = 0; k <= 9; ++k) {
    SystemFontOutlineMatcher::Result match;
    match.character = static_cast<wchar_t>(0x0660 + k);
    match.raster_distance = -1;  // exact / trusted
    const std::optional<wchar_t> promoted =
        TryPromoteAsciiDigitToEastern(static_cast<wchar_t>(L'0' + k), match,
                                      /*symbolic_font=*/false);
    ASSERT_TRUE(promoted.has_value()) << k;
    EXPECT_EQ(static_cast<wchar_t>(0x0660 + k), *promoted);
  }
}

TEST(FontDecoderConflictTest, WesternOutlineKeepsAsciiDigit) {
  for (wchar_t ascii : {L'0', L'1', L'5', L'9'}) {
    SystemFontOutlineMatcher::Result match;
    match.character = ascii;
    match.raster_distance = -1;
    EXPECT_FALSE(TryPromoteAsciiDigitToEastern(ascii, match, false).has_value())
        << static_cast<int>(ascii);
  }
}

TEST(FontDecoderConflictTest, ConfusableZeroOneRequireTightEasternMatch) {
  // Weak Eastern hit for '0' / '1' must not promote (٥ / ١ confusable).
  {
    SystemFontOutlineMatcher::Result weak;
    weak.character = 0x0660;
    weak.raster_distance = 20;
    EXPECT_FALSE(TryPromoteAsciiDigitToEastern(L'0', weak, false).has_value());
  }
  {
    SystemFontOutlineMatcher::Result weak;
    weak.character = 0x0661;
    weak.raster_distance = 16;
    EXPECT_FALSE(TryPromoteAsciiDigitToEastern(L'1', weak, false).has_value());
  }
  // Strong fuzzy Eastern still promotes non-confusable digits (e.g. '3').
  {
    SystemFontOutlineMatcher::Result ok;
    ok.character = 0x0663;
    ok.raster_distance = 20;
    ASSERT_TRUE(TryPromoteAsciiDigitToEastern(L'3', ok, false).has_value());
    EXPECT_EQ(0x0663, *TryPromoteAsciiDigitToEastern(L'3', ok, false));
  }
}

TEST(FontDecoderConflictTest, EasternPromoteIsValuePreserving) {
  // Outline for ٥ must not promote ASCII '0'.
  SystemFontOutlineMatcher::Result match;
  match.character = 0x0665;
  match.raster_distance = -1;
  EXPECT_FALSE(TryPromoteAsciiDigitToEastern(L'0', match, false).has_value());
  EXPECT_FALSE(TryPromoteAsciiDigitToEastern(L'1', match, false).has_value());
  ASSERT_TRUE(TryPromoteAsciiDigitToEastern(L'5', match, false).has_value());
  EXPECT_EQ(0x0665, *TryPromoteAsciiDigitToEastern(L'5', match, false));
}

TEST(FontDecoderConflictTest, Leg036GlyphNameBeatsLegacyLatinCode) {
  EXPECT_TRUE(PreferArabicGlyphNameOverLegacyCode(L'N', 0x0646));
  EXPECT_TRUE(PreferArabicGlyphNameOverLegacyCode(L'3', 0x0663));
  EXPECT_FALSE(PreferArabicGlyphNameOverLegacyCode(0x0645, 0x0646));
  EXPECT_FALSE(PreferArabicGlyphNameOverLegacyCode(L'N', L'N'));
  EXPECT_FALSE(PreferArabicGlyphNameOverLegacyCode(L'A', L'B'));
  EXPECT_FALSE(PreferArabicGlyphNameOverLegacyCode(L'6', L'2'));
  // Symbols outside the Latin block, and a word-final alef maksura, stay put
  // only when ToUnicode is already Arabic.
  EXPECT_TRUE(PreferArabicGlyphNameOverLegacyCode(0x00BB, 0x0646));
  EXPECT_TRUE(PreferArabicGlyphNameOverLegacyCode(0x2264, 0x0642));
  EXPECT_FALSE(PreferArabicGlyphNameOverLegacyCode(0x0649, 0x064A));
}

TEST(FontDecoderConflictTest, LatinLetterNameBeatsDigitToUnicode) {
  EXPECT_TRUE(PreferLatinLetterNameOverAsciiDigit(L'0', L'o'));
  EXPECT_TRUE(PreferLatinLetterNameOverAsciiDigit(L'0', L'O'));
  EXPECT_FALSE(PreferLatinLetterNameOverAsciiDigit(L'0', L'0'));
  EXPECT_FALSE(PreferLatinLetterNameOverAsciiDigit(L'o', L'o'));
  EXPECT_FALSE(PreferLatinLetterNameOverAsciiDigit(L'6', 0x0666));

  EXPECT_TRUE(LatinProgramApplies(L'o', L'o'));
  EXPECT_TRUE(LatinProgramApplies(L'0', L'o'));
  EXPECT_FALSE(LatinProgramApplies(0x0646, L'o'));
  EXPECT_FALSE(LatinProgramApplies(L'Y', L'o'));
  EXPECT_FALSE(LatinProgramApplies(0x00BB, L'o'));
  EXPECT_TRUE(LatinProgramApplies(0x0646, 0x0642));
}

TEST(FontDecoderConflictTest, SymbolicArabicBodyExactEasternDigitPromotes) {
  SystemFontOutlineMatcher::Result exact;
  exact.character = 0x0666;
  exact.raster_distance = -1;
  EXPECT_FALSE(SymbolicFontBlocksEasternDigitPromotion(
      /*symbolic_font=*/true, /*maps_arabic_letter=*/true,
      /*symbol_face=*/false, exact, L'6'));

  // A fuzzy Eastern hit on the same font stays ASCII (LEG-057 distance cap).
  SystemFontOutlineMatcher::Result fuzzy;
  fuzzy.character = 0x0661;
  fuzzy.raster_distance = 60;
  EXPECT_TRUE(SymbolicFontBlocksEasternDigitPromotion(
      true, true, false, fuzzy, L'1'));

  // Wingdings / Symbol keep their ToUnicode even on an exact Eastern outline.
  EXPECT_TRUE(SymbolicFontBlocksEasternDigitPromotion(
      true, true, /*symbol_face=*/true, exact, L'6'));
  EXPECT_TRUE(SymbolicFontBlocksEasternDigitPromotion(
      true, /*maps_arabic_letter=*/false, false, exact, L'6'));

  // Non-symbolic fonts are decided by TryPromoteAsciiDigitToEastern itself.
  EXPECT_FALSE(SymbolicFontBlocksEasternDigitPromotion(
      false, false, false, exact, L'6'));
}

TEST(FontDecoderConflictTest, SymbolicFontDoesNotEasternPromoteAsciiDigit) {
  SystemFontOutlineMatcher::Result match;
  match.character = 0x0662;
  match.raster_distance = -1;
  EXPECT_FALSE(
      TryPromoteAsciiDigitToEastern(L'2', match, /*symbolic_font=*/true)
          .has_value());
}

TEST(FontDecoderConflictTest, IdentityGlyphDigitKeepsToUnicode) {
  EXPECT_TRUE(IsIdentityGlyphDigit(L'1', L'9', 57));
  EXPECT_TRUE(IsIdentityGlyphDigit(L'0', L'8', 56));
  EXPECT_FALSE(IsIdentityGlyphDigit(L'6', L'2', 0x15));
  EXPECT_FALSE(IsIdentityGlyphDigit(L'1', L'1', 49));
}

TEST(FontDecoderConflictTest, FuzzyOutlineDoesNotSwapAsciiDigits) {
  EXPECT_EQ(WideString(L'0'),
            ApplyDisplayConflictPolicy(WideString(L'0'), std::nullopt, L'8'));
  EXPECT_EQ(WideString(L'1'),
            ApplyDisplayConflictPolicy(WideString(L'1'), std::nullopt, L'9'));
  EXPECT_EQ(WideString(L'2'),
            ApplyDisplayConflictPolicy(WideString(L'6'), L'2', L'9'));
}

TEST(FontDecoderConflictTest, FontAProgramDigitRemapUnchanged) {
  // program '2' vs ToUnicode '6' — Western remap, not Eastern.
  EXPECT_EQ(WideString(L'2'),
            ApplyDisplayConflictPolicy(WideString(L'6'), L'2', std::nullopt));
  EXPECT_EQ(WideString(L'2'),
            ApplyDisplayConflictPolicy(WideString(L'6'), L'2', L'9'));
  // Even if outline claims Eastern ٦, FontA program path wins in policy.
  EXPECT_EQ(WideString(L'2'),
            ApplyDisplayConflictPolicy(WideString(L'6'), L'2',
                                       static_cast<wchar_t>(0x0666)));
}

}  // namespace
}  // namespace pdfium_font_decoder
