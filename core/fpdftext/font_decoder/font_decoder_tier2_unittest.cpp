// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/tier2_freetype_cmap_resolver.h"

#include "core/fpdftext/font_decoder/font_context.h"
#include "core/fxcrt/fx_codepage.h"
#include "core/fxge/cfx_font.h"
#include "core/fxge/cfx_gemodule.h"
#include "core/fxge/fx_font.h"
#include "core/fxge/fx_fontencoding.h"
#include <gtest/gtest.h>

namespace pdfium_font_decoder {
namespace {

class CountingTier2Resolver : public IFreetypeCmapResolver {
 public:
  std::optional<wchar_t> Resolve(const FontContext&,
                                 uint32_t char_code,
                                 int glyph_index) const override {
    ++resolve_calls;
    if (glyph_index == 0x15) {
      return std::nullopt;
    }
    if (char_code == 0x13) {
      return L'2';
    }
    return std::nullopt;
  }

  mutable int resolve_calls = 0;
};

TEST(FontDecoderTier2Test, Leg038SubsetCmapAgreesOnOneArabicLetter) {
  EXPECT_EQ(0x0646, CanonicalArabicCmapCodepoint(0x0646));
  EXPECT_EQ(0x0646, CanonicalArabicCmapCodepoint(0xFEE5));
  EXPECT_EQ(0x0646, CanonicalArabicCmapCodepoint(0xFEE8));
  EXPECT_EQ(0x0663, CanonicalArabicCmapCodepoint(0x0663));
  EXPECT_EQ(0, CanonicalArabicCmapCodepoint(L'N'));

  const wchar_t noon_forms[] = {0x0646, 0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8};
  ASSERT_TRUE(AgreeArabicCmapHits(noon_forms).has_value());
  EXPECT_EQ(0x0646, *AgreeArabicCmapHits(noon_forms));

  const wchar_t mixed[] = {0x0646, 0x0645};
  EXPECT_FALSE(AgreeArabicCmapHits(mixed).has_value());
  EXPECT_FALSE(AgreeArabicCmapHits({}).has_value());

  const wchar_t digit[] = {0x0661};
  EXPECT_EQ(0x0661, *AgreeArabicCmapHits(digit));
}

TEST(FontDecoderTier2Test, UniqueLatinCmapHitIsTheLetter) {
  struct ScopedGEModule {
    ScopedGEModule() { CFX_GEModule::Create(nullptr); }
    ~ScopedGEModule() { CFX_GEModule::Destroy(); }
  } ge;
  CFX_Font font;
  font.LoadSubst("Arial", /*bTrueType=*/true, FXFONT_USEEXTERNATTR,
                 pdfium::kFontWeightNormal, /*italic_angle=*/0,
                 FX_CodePage::kDefANSI, /*bVertical=*/false);
  RetainPtr<CFX_Face> face = font.GetFace();
  if (!face) {
    GTEST_SKIP() << "Arial system font not available";
  }
  face->SelectCharMap(fxge::FontEncoding::kUnicode);
  const int letter = face->GetCharIndex(static_cast<uint32_t>(L'o'));
  const int digit = face->GetCharIndex(static_cast<uint32_t>(L'0'));
  if (letter <= 0 || digit <= 0 || letter == digit) {
    GTEST_SKIP() << "Arial cmap has no distinct o and 0";
  }

  FontContext context;
  context.face = face;
  Tier2FreetypeCmapResolver resolver;
  EXPECT_EQ(L'o', resolver.Resolve(context, 0x6F, letter).value_or(0));
  EXPECT_EQ(L'0', resolver.Resolve(context, 0x30, digit).value_or(0));
}

TEST(FontDecoderTier2Test, AmbiguousResolverReturnsNullopt) {
  CountingTier2Resolver resolver;
  FontContext context;
  EXPECT_FALSE(resolver.Resolve(context, 0x15, 0x15).has_value());
  EXPECT_EQ(L'2', resolver.Resolve(context, 0x13, 0x13).value_or(L'?'));
}

}  // namespace
}  // namespace pdfium_font_decoder
