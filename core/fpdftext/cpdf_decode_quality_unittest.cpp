// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_decode_quality.h"

#include "testing/gtest/include/gtest/gtest.h"

TEST(DecodeQualityTest, CleanArabicAndLatinTokensAreNotForeign) {
  const cpdf_decode_quality::DecodeQuality quality =
      cpdf_decode_quality::ScorePageText(
          L"تعميم رقم On Line والتجارة ١٢٣");
  EXPECT_EQ(4, quality.arabic_tokens);
  EXPECT_EQ(0, quality.foreign_arabic_tokens);
  EXPECT_FALSE(quality.flagged());
}

TEST(DecodeQualityTest, HarakatAndTatweelStayInsideTheToken) {
  const cpdf_decode_quality::DecodeQuality quality =
      cpdf_decode_quality::ScorePageText(L"مُحَمَّد قـــسم");
  EXPECT_EQ(2, quality.arabic_tokens);
  EXPECT_EQ(0, quality.foreign_arabic_tokens);
  EXPECT_FALSE(quality.flagged());
}

TEST(DecodeQualityTest, LatinLetterInsideArabicTokenIsForeign) {
  // pdf3 stores Arabic glyphs under a Latin /ToUnicode, so a decoded word
  // mixes Arabic letters with Latin-1 letters.
  const cpdf_decode_quality::DecodeQuality quality =
      cpdf_decode_quality::ScorePageText(L"وع\u00F7 ص");
  EXPECT_EQ(2, quality.arabic_tokens);
  EXPECT_EQ(1, quality.foreign_arabic_tokens);
  EXPECT_TRUE(quality.flagged());
}

TEST(DecodeQualityTest, MarkOutsideHarakatRangeIsForeign) {
  // pdf31 emits marks such as U+0658 inside otherwise Arabic words.
  const cpdf_decode_quality::DecodeQuality quality =
      cpdf_decode_quality::ScorePageText(L"الدرج\u0658 نظيف نظيف نظيف");
  EXPECT_EQ(4, quality.arabic_tokens);
  EXPECT_EQ(1, quality.foreign_arabic_tokens);
  EXPECT_FLOAT_EQ(0.25f, quality.foreign_share());
  EXPECT_TRUE(quality.flagged());
}

TEST(DecodeQualityTest, ShareBelowFlagStaysUnflagged) {
  WideString text;
  text += L"الدرج\u0658";
  for (int i = 0; i < 20; ++i) {
    text += L" نظيف";
  }
  const cpdf_decode_quality::DecodeQuality quality =
      cpdf_decode_quality::ScorePageText(text);
  EXPECT_EQ(21, quality.arabic_tokens);
  EXPECT_EQ(1, quality.foreign_arabic_tokens);
  EXPECT_LT(quality.foreign_share(), cpdf_decode_quality::kForeignShareFlag);
  EXPECT_FALSE(quality.flagged());
}
