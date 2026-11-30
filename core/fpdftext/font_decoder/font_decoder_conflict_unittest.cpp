// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "core/fpdftext/cpdf_textpage_arabic_extract.h"
#include "core/fpdftext/font_decoder/cpdf_font_decoder_adapter.h"
#include "core/fpdftext/font_decoder/font_decoder_cascade.h"
#include "core/fpdftext/font_decoder/font_store.h"
#include "core/fpdftext/font_decoder/outline_signature.h"
#include "core/fpdftext/font_decoder/tier4_ocr_placeholder.h"
#include "core/fxge/cfx_path.h"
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

}  // namespace
}  // namespace pdfium_font_decoder
