// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_arabic_char.h"
#include "core/fpdftext/cpdf_textpage_diacritic_anchor.h"

#include <gtest/gtest.h>

namespace {

using cpdf_textpage_arabic_char::ArabicChar;

TEST(CPDFTextPageArabicCharTest, IsArabicDiacriticRange) {
  EXPECT_TRUE(ArabicChar(L'\u064B').IsArabicDiacritic());
  EXPECT_TRUE(ArabicChar(L'\u0652').IsArabicDiacritic());
  EXPECT_TRUE(ArabicChar(L'\u0670').IsArabicDiacritic());
  EXPECT_FALSE(ArabicChar(L'\u0653').IsArabicDiacritic());
  EXPECT_FALSE(ArabicChar(L'\u0628').IsArabicDiacritic());
}

TEST(CPDFTextPageArabicCharTest, IsCombiningDiacriticCharRange) {
  EXPECT_TRUE(ArabicChar(L'\u064B').IsCombiningDiacriticChar());
  EXPECT_TRUE(ArabicChar(L'\u065F').IsCombiningDiacriticChar());
  EXPECT_TRUE(ArabicChar(L'\u0670').IsCombiningDiacriticChar());
  EXPECT_TRUE(ArabicChar(L'\u0653').IsCombiningDiacriticChar());
  EXPECT_FALSE(ArabicChar(L'\u0628').IsCombiningDiacriticChar());
}

TEST(CPDFTextPageArabicCharTest, IsArabicBaseConsonantRange) {
  EXPECT_TRUE(ArabicChar(L'\u0621').IsArabicBaseConsonant());
  EXPECT_TRUE(ArabicChar(L'\u064A').IsArabicBaseConsonant());
  EXPECT_FALSE(ArabicChar(L'\u060C').IsArabicBaseConsonant());
  EXPECT_FALSE(ArabicChar(L'\u0627').IsArabicBaseConsonant());
}

TEST(CPDFTextPageArabicCharTest, IsArabicWordLetterIncludesTaMarbutaAndAlefWasla) {
  EXPECT_TRUE(ArabicChar(L'\u0629').IsArabicWordLetter());
  EXPECT_TRUE(ArabicChar(L'\u0671').IsArabicWordLetter());
  EXPECT_FALSE(ArabicChar(L'\u0629').IsArabicIncomingWordLetter());
  EXPECT_FALSE(ArabicChar(L'\u0671').IsArabicIncomingWordLetter());
}

TEST(CPDFTextPageArabicCharTest, IsArabicIncomingWordLetterIncludesAlefVariants) {
  EXPECT_TRUE(ArabicChar(L'\u0627').IsArabicIncomingWordLetter());
  EXPECT_TRUE(ArabicChar(L'\u0623').IsArabicIncomingWordLetter());
  EXPECT_TRUE(ArabicChar(L'\u0625').IsArabicIncomingWordLetter());
  EXPECT_TRUE(ArabicChar(L'\u0622').IsArabicIncomingWordLetter());
  EXPECT_TRUE(ArabicChar(L'\u0642').IsArabicIncomingWordLetter());
}

TEST(CPDFTextPageArabicCharTest, IsArabicParagraphBreakChar) {
  EXPECT_TRUE(ArabicChar(L'.').IsArabicParagraphBreakChar());
  EXPECT_TRUE(ArabicChar(L':').IsArabicParagraphBreakChar());
  EXPECT_TRUE(ArabicChar(L'\u060C').IsArabicParagraphBreakChar());
  EXPECT_TRUE(ArabicChar(L'\u061B').IsArabicParagraphBreakChar());
  EXPECT_FALSE(ArabicChar(L'\u0642').IsArabicParagraphBreakChar());
}

TEST(CPDFTextPageArabicCharTest, IsArabicVowelLetter) {
  EXPECT_TRUE(ArabicChar(L'\u0627').IsArabicVowelLetter());
  EXPECT_TRUE(ArabicChar(L'\u0648').IsArabicVowelLetter());
  EXPECT_FALSE(ArabicChar(L'\u0642').IsArabicVowelLetter());
}

TEST(CPDFTextPageArabicCharTest, IsShadda) {
  EXPECT_TRUE(ArabicChar(L'\u0651').IsShadda());
  EXPECT_FALSE(ArabicChar(L'\u064E').IsShadda());
}

TEST(CPDFTextPageArabicCharTest, IsLamAndAlefHamzaFamily) {
  EXPECT_TRUE(ArabicChar(L'\u0644').IsLam());
  EXPECT_FALSE(ArabicChar(L'\u0627').IsLam());

  EXPECT_TRUE(ArabicChar(L'\u0622').IsAlefHamzaFamily());
  EXPECT_TRUE(ArabicChar(L'\u0623').IsAlefHamzaFamily());
  EXPECT_TRUE(ArabicChar(L'\u0625').IsAlefHamzaFamily());
  EXPECT_FALSE(ArabicChar(L'\u0627').IsAlefHamzaFamily());
  EXPECT_FALSE(ArabicChar(L'\u0644').IsAlefHamzaFamily());
}

TEST(CPDFTextPageArabicCharTest, IsNeutralStreamGapChar) {
  EXPECT_TRUE(ArabicChar(L' ').IsNeutralStreamGapChar());
  EXPECT_TRUE(ArabicChar(L'\u064E').IsNeutralStreamGapChar());
  EXPECT_TRUE(ArabicChar(L'\u00A0').IsNeutralStreamGapChar());
  EXPECT_FALSE(ArabicChar(L'\u0642').IsNeutralStreamGapChar());
}

TEST(CPDFTextPageArabicCharTest, WrapperParityWithArabicChar) {
  EXPECT_EQ(cpdf_textpage_diacritic_anchor::IsArabicDiacritic(L'\u064E'),
            ArabicChar(L'\u064E').IsArabicDiacritic());
  EXPECT_EQ(cpdf_textpage_diacritic_anchor::IsCombiningDiacriticChar(L'\u0653'),
            ArabicChar(L'\u0653').IsCombiningDiacriticChar());
  EXPECT_EQ(cpdf_textpage_diacritic_anchor::IsArabicBaseConsonant(L'\u0628'),
            ArabicChar(L'\u0628').IsArabicBaseConsonant());
  EXPECT_EQ(cpdf_textpage_diacritic_anchor::IsArabicWordLetter(L'\u0629'),
            ArabicChar(L'\u0629').IsArabicWordLetter());
}

TEST(CPDFTextPageArabicCharTest, AtHelper) {
  const wchar_t text[] = {L'\u0628', L'\u064E'};
  const pdfium::span<const wchar_t> span(text);
  EXPECT_EQ(L'\u0628', cpdf_textpage_arabic_char::At(span, 0).value());
  EXPECT_TRUE(cpdf_textpage_arabic_char::At(span, 1).IsArabicDiacritic());
}

}  // namespace
