// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_bidi_order.h"

#include <deque>
#include <string>

#include "core/fpdftext/cpdf_textpage.h"
#include "core/fxcrt/span.h"
#include <gtest/gtest.h>

namespace {

using CharInfo = CPDF_TextPage::CharInfo;

CharInfo MakeChar(wchar_t ch, float x, float y = 100.0f, float width = 10.0f) {
  CFX_FloatRect box(x, y, x + width, y + 12.0f);
  CFX_PointF origin(x, y);
  return CharInfo(CPDF_TextPage::CharType::kNormal, 0, ch, origin, box,
                  CFX_Matrix(), nullptr);
}

void AppendChar(std::deque<CharInfo>& char_list,
                WideTextBuffer& text_buf,
                wchar_t ch,
                float x,
                float y = 100.0f) {
  char_list.push_back(MakeChar(ch, x, y));
  text_buf.AppendChar(ch);
}

WideString GetText(const WideTextBuffer& text_buf) {
  return text_buf.MakeString();
}

void ReorderLine(std::deque<CharInfo>& char_list,
                 WideTextBuffer& text_buf,
                 bool rtl_line) {
  size_t range_end = char_list.size();
  cpdf_textpage_bidi_order::ReorderNumericClustersOnLine(
      char_list, text_buf, 0, range_end, CFX_Matrix(), rtl_line);
}

}  // namespace

TEST(CPDFTextPageBidiOrderTest, SortByDisplayX_RtlPaintDescendingX) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'0', 70.0f);
  AppendChar(char_list, text_buf, L'2', 50.0f);
  AppendChar(char_list, text_buf, L'0', 30.0f);
  AppendChar(char_list, text_buf, L'2', 10.0f);

  ReorderLine(char_list, text_buf, /*rtl_line=*/true);

  EXPECT_EQ(L"2020", GetText(text_buf));
}

TEST(CPDFTextPageBidiOrderTest, IncreasingX_PreservesLogicalOrder) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'2', 10.0f);
  AppendChar(char_list, text_buf, L'0', 30.0f);
  AppendChar(char_list, text_buf, L'1', 50.0f);
  AppendChar(char_list, text_buf, L'6', 70.0f);

  ReorderLine(char_list, text_buf, /*rtl_line=*/true);

  EXPECT_EQ(L"2016", GetText(text_buf));
}

TEST(CPDFTextPageBidiOrderTest, Cluster_MergesDigitsAcrossSpace) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'0', 70.0f);
  AppendChar(char_list, text_buf, L' ', 60.0f);
  AppendChar(char_list, text_buf, L'2', 50.0f);
  AppendChar(char_list, text_buf, L' ', 40.0f);
  AppendChar(char_list, text_buf, L'0', 30.0f);
  AppendChar(char_list, text_buf, L' ', 20.0f);
  AppendChar(char_list, text_buf, L'2', 10.0f);

  ReorderLine(char_list, text_buf, /*rtl_line=*/true);

  EXPECT_EQ(L"2020", GetText(text_buf));
}

TEST(CPDFTextPageBidiOrderTest, Cluster_DoesNotMergeAcrossLargeGap) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'6', 40.0f);
  AppendChar(char_list, text_buf, L'1', 30.0f);
  AppendChar(char_list, text_buf, L'0', 20.0f);
  AppendChar(char_list, text_buf, L'2', 10.0f);
  AppendChar(char_list, text_buf, L'0', 130.0f);
  AppendChar(char_list, text_buf, L'2', 120.0f);
  AppendChar(char_list, text_buf, L'0', 110.0f);
  AppendChar(char_list, text_buf, L'2', 100.0f);

  ReorderLine(char_list, text_buf, /*rtl_line=*/true);

  EXPECT_EQ(L"20162020", GetText(text_buf));
}

TEST(CPDFTextPageBidiOrderTest, FontA_2016_ResolvedDigits_RtlPaint) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'6', 40.0f);
  AppendChar(char_list, text_buf, L'1', 30.0f);
  AppendChar(char_list, text_buf, L'0', 20.0f);
  AppendChar(char_list, text_buf, L'2', 10.0f);

  ReorderLine(char_list, text_buf, /*rtl_line=*/true);

  EXPECT_EQ(L"2016", GetText(text_buf));
}

TEST(CPDFTextPageBidiOrderTest, FontA_6112_UnresolvedDigits_ProvesLimit) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'6', 40.0f);
  AppendChar(char_list, text_buf, L'1', 30.0f);
  AppendChar(char_list, text_buf, L'1', 20.0f);
  AppendChar(char_list, text_buf, L'2', 10.0f);

  ReorderLine(char_list, text_buf, /*rtl_line=*/true);

  EXPECT_EQ(L"2116", GetText(text_buf));
}

TEST(CPDFTextPageBidiOrderTest, Cluster_HandlesSlashSeparators) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'0', 90.0f);
  AppendChar(char_list, text_buf, L'2', 100.0f);
  AppendChar(char_list, text_buf, L'/', 85.0f);
  AppendChar(char_list, text_buf, L'0', 60.0f);
  AppendChar(char_list, text_buf, L'2', 70.0f);
  AppendChar(char_list, text_buf, L'/', 55.0f);
  AppendChar(char_list, text_buf, L'2', 40.0f);
  AppendChar(char_list, text_buf, L'0', 30.0f);
  AppendChar(char_list, text_buf, L'2', 20.0f);
  AppendChar(char_list, text_buf, L'0', 10.0f);

  ReorderLine(char_list, text_buf, /*rtl_line=*/true);

  EXPECT_EQ(L"02/02/2020", GetText(text_buf));
}

TEST(CPDFTextPageBidiOrderTest, FallbackReverse_WhenEqualX) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'0', 50.0f);
  AppendChar(char_list, text_buf, L'2', 50.0f);
  AppendChar(char_list, text_buf, L'0', 50.0f);
  AppendChar(char_list, text_buf, L'2', 50.0f);

  ReorderLine(char_list, text_buf, /*rtl_line=*/true);

  EXPECT_EQ(L"2020", GetText(text_buf));
}

TEST(CPDFTextPageBidiOrderTest, IsAtomicDigitCluster_PureDigits) {
  WideTextBuffer text_buf;
  text_buf.AppendChar(L'2');
  text_buf.AppendChar(L'0');
  text_buf.AppendChar(L'1');
  text_buf.AppendChar(L'6');
  pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  EXPECT_TRUE(cpdf_textpage_bidi_order::IsAtomicDigitCluster(text, 0, 4));
  EXPECT_FALSE(cpdf_textpage_bidi_order::IsAtomicDigitCluster(text, 0, 0));
}

// LEG-002: visual-gap space synthesis next to punctuation.
TEST(CPDFTextPageBidiOrderTest, GapPunctuationSet) {
  for (wchar_t ch : {L'.', L',', L';', L':', L'!', L'?', L')', L']', L'(', L'[',
                     L'\u00AB', L'\u00BB', L'\u060C', L'\u061B', L'\u061F',
                     L'\u06D4'}) {
    EXPECT_TRUE(cpdf_textpage_bidi_order::IsGapPunctuation(ch));
  }
  for (wchar_t ch : {L'a', L'1', L' ', L'\u0627', L'\u0661', L'-'}) {
    EXPECT_FALSE(cpdf_textpage_bidi_order::IsGapPunctuation(ch));
  }
}

TEST(CPDFTextPageBidiOrderTest, VisualGapSpace_BearingGapNextToPunctuation) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpace;
  // Measured on bct.pdf: ink gaps from side bearings only.
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'.', L'\u062F', 1.613f, 5.854f,
                                          14.04f));
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'\u060C', L'2', 1.351f, 9.631f,
                                          14.04f));
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L')', L'1', 1.4f, 9.033f, 10.0f));
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'.', L'1', 2.610f, 9.631f, 14.04f));
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'\u060C', L'\u0621', 1.923f, 4.689f,
                                          14.04f));
}

TEST(CPDFTextPageBidiOrderTest, VisualGapSpace_IntentionalGapNextToPunctuation) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpace;
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'\u0625', L':', 5.320f, 11.850f,
                                         14.04f));
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L':', L'\u064A', 4.79f, 7.497f,
                                         14.04f));
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'e', L':', 4.66f, 6.259f, 13.0f));
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'\u00AB', L'C', 3.0f, 6.882f, 10.0f));
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L's', L'\u00BB', 3.299f, 4.711f,
                                         10.0f));
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'\u0639', L'\u060C', 8.163f, 4.717f,
                                         14.04f));
}

TEST(CPDFTextPageBidiOrderTest, VisualGapSpace_NonPunctuationUsesGlyphHeightRule) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpace;
  // Letter/letter: 0.22 * line_height = 2.2.
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'a', L'b', 2.3f, 10.0f, 14.0f));
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'a', L'b', 2.1f, 10.0f, 14.0f));
  // Digit/letter: 0.12 * line_height = 1.2.
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'2', L'\u0645', 1.3f, 10.0f, 14.0f));
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'2', L'\u0645', 1.1f, 10.0f, 14.0f));
  // Zero-height glyphs never synthesize a space.
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'a', L'b', 5.0f, 0.0f, 14.0f));
}

// LEG-030: between two Arabic letters the gap must also reach 0.16 em. The
// glyph-height rule alone is ~1.3 pt for short glyphs (dal, alef, kashida),
// which stretched or justified lines exceed inside one word. Measurements are
// from 1part1-112461_v90_tcm11-112461.pdf (14.04 pt) and Cir_2026_10__ar.pdf.
TEST(CPDFTextPageBidiOrderTest, VisualGapSpace_ShortArabicPairInsideWordStaysJoined) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpace;
  // dal/ain, dal/heh, alef/ain, kashida/kashida: 0.22 * line_height would
  // insert a space, but the gap is < 0.16 em.
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'\u062F', L'\u0639', 1.362f, 5.855f,
                                          14.04f));
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'\u062F', L'\u0647', 1.474f, 6.164f,
                                          14.04f));
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'\u0627', L'\u0639', 1.98f, 8.72f,
                                          14.04f));
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'\u0640', L'\u0640', 0.56f, 1.04f,
                                          12.0f));
}

TEST(CPDFTextPageBidiOrderTest, VisualGapSpace_ArabicWordGapStillInsertsSpace) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpace;
  // Genuine word gaps (0.22-0.45 em) between Arabic letters.
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'\u0645', L'\u0647', 3.187f, 6.304f,
                                         14.04f));
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'\u0637', L'\u0627', 2.61f, 7.55f,
                                         11.0f));
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'\u0629', L'\u0643', 3.61f, 8.91f,
                                         14.04f));
  // Word gaps of 0.17 em in pdfium_an_and_cand.pdf (8.5 pt, tall pair): the
  // glyph-height threshold is already above the 0.16 em floor there.
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'\u0621', L'\u0627', 1.445f, 6.554f,
                                         8.5f));
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'\u0642', L'\u0627', 1.479f, 6.554f,
                                         8.5f));
  // Bahij title "التجارة": reh→alef ink gap is 0.171 em (2.05 pt at 12 pt).
  // It sits on the 0.170 em word-gap band above, so it still splits.
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'\u0631', L'\u0627', 2.052f, 8.0f,
                                         12.0f));
}

TEST(CPDFTextPageBidiOrderTest, VisualGapSpace_CondensedLatinKerningStaysInWord) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpace;
  // Ink is about half the em. A 1pt kerning gap must not split "balance";
  // a 2.8pt gap is still the space in "Listed Shares".
  EXPECT_FALSE(
      ShouldInsertVisualGapSpace(L'n', L'c', 1.0f, 3.4f, 8.0f));
  EXPECT_FALSE(
      ShouldInsertVisualGapSpace(L'n', L'-', 0.7f, 3.3f, 8.0f));
  EXPECT_FALSE(
      ShouldInsertVisualGapSpace(0x2019, L's', 1.0f, 3.4f, 8.0f));
  EXPECT_TRUE(
      ShouldInsertVisualGapSpace(L'd', L'S', 2.8f, 4.6f, 8.0f));
}

TEST(CPDFTextPageBidiOrderTest, VisualGapSpace_ArabicFloorDoesNotAffectOtherPairs) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpace;
  // Latin keeps the glyph-height rule: 1.0 > 0.22 * 2.0 although 1.0 < 0.16 em.
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'a', L'b', 1.0f, 2.0f, 14.0f));
  // Digit/Arabic pairs use the 0.12 digit factor, no floor.
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'2', L'\u0645', 0.6f, 4.0f, 14.0f));
  // Without a font size the Arabic pair keeps the old rule (1.362 > 1.288).
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'\u062F', L'\u0639', 1.362f, 5.855f,
                                         0.0f));
}

TEST(CPDFTextPageBidiOrderTest, VisualGapSpace_UnknownFontSizeFallsBackToOldRule) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpace;
  // Old rule: 0.22 * 5.854 = 1.288, so a 1.613 gap still inserts a space.
  EXPECT_TRUE(ShouldInsertVisualGapSpace(L'.', L'\u062F', 1.613f, 5.854f,
                                         0.0f));
  EXPECT_FALSE(ShouldInsertVisualGapSpace(L'.', L'\u062F', 1.0f, 5.854f, 0.0f));
}

// LEG-007: measurements below are from bct2.pdf (font size 11.04).
TEST(CPDFTextPageBidiOrderTest, PairGapSpace_LamAlefWordBoundaryWithStreamSpace) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair;
  // `طبقا للأنموذج`, `طبقا لهذا`, `طبقا للشروط`: Lam (visual left) then the
  // final Alef of the previous word, 0.22 * 7.11 = 1.56 threshold.
  EXPECT_TRUE(ShouldInsertVisualGapSpaceForPair(
      L'\u0644', L'\u0627', 3.218f, 7.11f, 11.04f, true));
  EXPECT_TRUE(ShouldInsertVisualGapSpaceForPair(
      L'\u0644', L'\u0627', 3.450f, 7.11f, 11.04f, true));
  EXPECT_TRUE(ShouldInsertVisualGapSpaceForPair(
      L'\u0644', L'\u0627', 4.229f, 7.11f, 11.04f, true));
}

TEST(CPDFTextPageBidiOrderTest, PairGapSpace_LamAlefInWordStaysJoined) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair;
  // Tight in-word `ال` pairs (gap <= 0.90 pt, no stream space).
  for (float gap : {-5.448f, 0.099f, 0.342f, 0.762f, 0.864f, 0.900f}) {
    EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(
        L'\u0644', L'\u0627', gap, 7.11f, 11.04f, false))
        << gap;
  }
  // Alef with hamza is a Lam-Alef partner too.
  EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(
      L'\u0644', L'\u0623', 0.342f, 8.424f, 11.04f, false));
  // Without a stream space the pair stays joined even for a wide gap.
  EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(
      L'\u0644', L'\u0627', 3.2f, 7.11f, 11.04f, false));
}

TEST(CPDFTextPageBidiOrderTest, PairGapSpace_DigitBoundaryWithStreamSpace) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair;
  // `000 500` (gap 4.575) and `000 50` (gap 4.215); threshold 0.22 * 8.18.
  EXPECT_TRUE(ShouldInsertVisualGapSpaceForPair(L'0', L'5', 4.575f, 8.181f,
                                                11.04f, true));
  EXPECT_TRUE(ShouldInsertVisualGapSpaceForPair(L'0', L'5', 4.215f, 8.181f,
                                                11.04f, true));
  // Arabic-Indic digits behave the same way.
  EXPECT_TRUE(ShouldInsertVisualGapSpaceForPair(L'\u0660', L'\u0665', 4.575f,
                                                8.181f, 11.04f, true));
}

TEST(CPDFTextPageBidiOrderTest, PairGapSpace_DigitInsideNumberStaysJoined) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair;
  // "201|8", "1|994": the side bearing of "1" gives 2.0-3.2 pt ink gaps.
  for (float gap : {0.975f, 2.020f, 2.146f, 2.466f, 3.080f, 3.205f}) {
    EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'1', L'8', gap, 8.18f,
                                                   11.04f, false))
        << gap;
    EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'\u0661', L'\u0669', gap,
                                                   8.18f, 11.04f, false))
        << gap;
  }
}

// LEG-056: digit↔slash bearing gaps must not inject a synthetic space (EN/AN).
TEST(CPDFTextPageBidiOrderTest, PairGapSpace_DigitSlashDateStaysJoined) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair;
  // Typical date gaps (~0.12–0.22 * line_height) around '/' on 1part1 Page 0.
  const float line_height = 10.0f;
  const float font_size = 11.0f;
  for (float gap : {1.0f, 1.2f, 2.0f, 3.0f}) {
    EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'4', L'/', gap, line_height,
                                                   font_size, false))
        << gap;
    EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'/', L'3', gap, line_height,
                                                   font_size, false))
        << gap;
    EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'\u0664', L'/', gap,
                                                   line_height, font_size,
                                                   false))
        << gap;
    EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'/', L'\u0663', gap,
                                                   line_height, font_size,
                                                   false))
        << gap;
  }
  // A real stream space between digit and slash may still insert when the
  // geometric gap exceeds the threshold.
  EXPECT_TRUE(ShouldInsertVisualGapSpaceForPair(L'3', L'/', 3.0f, line_height,
                                                font_size, true));
  // Digit↔Arabic letter across '/' is not this rule; letter side uses normal
  // gaps. Digit/slash itself stays joined (circular refs: "2/رب").
  EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'2', L'/', 2.0f, line_height,
                                                 font_size, false));
}

TEST(CPDFTextPageBidiOrderTest, PairGapSpace_FarApartSplitDigitsStayJoined) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair;
  // arabic_digits_split_objects.pdf ("2020", 15.068 pt = 1.26 em) and
  // bug_547706.pdf: a generated space sits between the digit objects, but the
  // pair is a split number, not a boundary.
  EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'2', L'0', 15.068f, 8.568f,
                                                 12.0f, true));
  EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'1', L'2', 450.032f, 25.884f,
                                                 36.0f, true));
  // Just under one em is still a boundary; unknown font size disables the cap.
  EXPECT_TRUE(ShouldInsertVisualGapSpaceForPair(L'0', L'5', 11.0f, 8.181f,
                                                12.0f, true));
  EXPECT_TRUE(ShouldInsertVisualGapSpaceForPair(L'0', L'5', 15.0f, 8.181f,
                                                0.0f, true));
  // The cap is for digit pairs only.
  EXPECT_TRUE(ShouldInsertVisualGapSpaceForPair(L'\u0644', L'\u0627', 15.0f,
                                                7.11f, 11.04f, true));
}

TEST(CPDFTextPageBidiOrderTest, PairGapSpace_StreamSpaceStillNeedsAGap) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair;
  // A stream space with a tight ink gap (below 0.22 * height) adds nothing.
  EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'\u0644', L'\u0627', 0.5f,
                                                 7.11f, 11.04f, true));
  EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(L'0', L'5', 0.5f, 8.181f,
                                                 11.04f, true));
}

TEST(CPDFTextPageBidiOrderTest, PairGapSpace_OtherPairsIgnoreStreamSpaceFlag) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpace;
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair;
  struct Case {
    wchar_t prev;
    wchar_t curr;
    float gap;
    float height;
  };
  const Case kCases[] = {
      {L'a', L'b', 2.3f, 10.0f},           {L'a', L'b', 2.1f, 10.0f},
      {L'2', L'\u0645', 1.3f, 10.0f},      {L'2', L'\u0645', 1.1f, 10.0f},
      {L'\u0645', L'\u0627', 3.0f, 7.0f},  {L'\u0644', L'\u0628', 3.0f, 7.0f},
      {L'.', L'\u062F', 1.613f, 5.854f},
  };
  for (const Case& c : kCases) {
    const bool expected =
        ShouldInsertVisualGapSpace(c.prev, c.curr, c.gap, c.height, 14.04f);
    EXPECT_EQ(expected, ShouldInsertVisualGapSpaceForPair(
                            c.prev, c.curr, c.gap, c.height, 14.04f, false));
    EXPECT_EQ(expected, ShouldInsertVisualGapSpaceForPair(
                            c.prev, c.curr, c.gap, c.height, 14.04f, true));
  }
}

// LEG-012: hyphenated joins across baselines (bug_431824298, bug_650,
// weblinks_across_lines).
namespace {

cpdf_textpage_bidi_order::SortGlyph JoinGlyph(float x,
                                              float y,
                                              bool marker = false) {
  cpdf_textpage_bidi_order::SortGlyph glyph;
  glyph.x = x;
  glyph.y = y;
  glyph.font_size = 12.0f;
  glyph.height = 12.0f;
  glyph.hyphen_join_marker = marker;
  return glyph;
}

}  // namespace

TEST(CPDFTextPageBidiOrderTest, BaselineBreakAfterHyphenJoin_Distances) {
  using cpdf_textpage_bidi_order::IsBaselineBreakAfterHyphenJoin;
  // 20 and 24 point drops (bug_431824298, bug_650) are other baselines.
  EXPECT_TRUE(IsBaselineBreakAfterHyphenJoin(250.0f, 270.0f, 12.0f, 12.0f));
  EXPECT_TRUE(IsBaselineBreakAfterHyphenJoin(540.72f, 564.72f, 12.0f, 12.0f));
  EXPECT_TRUE(IsBaselineBreakAfterHyphenJoin(564.72f, 540.72f, 12.0f, 12.0f));
  // Sub-pixel and sub-half-em offsets stay on one baseline.
  EXPECT_FALSE(IsBaselineBreakAfterHyphenJoin(250.0f, 250.0f, 12.0f, 12.0f));
  EXPECT_FALSE(IsBaselineBreakAfterHyphenJoin(250.0f, 253.0f, 12.0f, 12.0f));
}

TEST(CPDFTextPageBidiOrderTest, BaselineBreakAfterHyphenJoin_Fallbacks) {
  using cpdf_textpage_bidi_order::IsBaselineBreakAfterHyphenJoin;
  // Unknown font size falls back to the glyph height.
  EXPECT_TRUE(IsBaselineBreakAfterHyphenJoin(0.0f, 20.0f, 0.0f, 12.0f));
  EXPECT_FALSE(IsBaselineBreakAfterHyphenJoin(0.0f, 4.0f, 0.0f, 12.0f));
  // Without any size information only a 1pt shift counts.
  EXPECT_TRUE(IsBaselineBreakAfterHyphenJoin(0.0f, 5.0f, 0.0f, 0.0f));
  EXPECT_FALSE(IsBaselineBreakAfterHyphenJoin(0.0f, 0.5f, 0.0f, 0.0f));
}

TEST(CPDFTextPageBidiOrderTest, HyphenJoinedBaselinesAreNotInterleavedByX) {
  using cpdf_textpage_bidi_order::OrderGlyphsBySegmentThenX;
  // Stream order of bug_431824298 line 2: "-world" + U+FFFE marker on y=250,
  // then two CJK glyphs on y=270 that overlap the Latin glyphs in X. Sorting
  // all of them by X used to give "-<501F>wo<6B3E>rld<FFFE>".
  const std::vector<cpdf_textpage_bidi_order::SortGlyph> glyphs = {
      JoinGlyph(20.0f, 250.0f),        // 0 '-'
      JoinGlyph(30.0f, 250.0f),        // 1 'w'
      JoinGlyph(40.0f, 250.0f),        // 2 'o'
      JoinGlyph(50.0f, 250.0f),        // 3 'r'
      JoinGlyph(60.0f, 250.0f),        // 4 'l'
      JoinGlyph(70.0f, 250.0f),        // 5 'd'
      JoinGlyph(80.0f, 250.0f, true),  // 6 U+FFFE (the join marker)
      JoinGlyph(25.0f, 270.0f),        // 7 U+501F
      JoinGlyph(45.0f, 270.0f),        // 8 U+6B3E
  };
  std::vector<size_t> segments;
  const std::vector<size_t> order =
      OrderGlyphsBySegmentThenX(glyphs, &segments);
  EXPECT_EQ((std::vector<size_t>{0, 1, 2, 3, 4, 5, 6, 7, 8}), order);
  EXPECT_EQ((std::vector<size_t>{0, 0, 0, 0, 0, 0, 0, 1, 1}), segments);
}

TEST(CPDFTextPageBidiOrderTest, HyphenJoinedSegmentsAreSortedIndependently) {
  using cpdf_textpage_bidi_order::OrderGlyphsBySegmentThenX;
  // Each segment is still X-sorted inside (objects out of stream order), and
  // the whole second segment stays after the first.
  const std::vector<cpdf_textpage_bidi_order::SortGlyph> glyphs = {
      JoinGlyph(40.0f, 300.0f),        // 0 second glyph of line 1
      JoinGlyph(30.0f, 300.0f),        // 1 first glyph of line 1
      JoinGlyph(50.0f, 300.0f, true),  // 2 marker
      JoinGlyph(60.0f, 276.0f),        // 3 second glyph of line 2
      JoinGlyph(10.0f, 276.0f),        // 4 first glyph of line 2
  };
  const std::vector<size_t> order = OrderGlyphsBySegmentThenX(glyphs, nullptr);
  EXPECT_EQ((std::vector<size_t>{1, 0, 2, 4, 3}), order);
}

TEST(CPDFTextPageBidiOrderTest, HyphenJoinOnSameBaselineKeepsPlainXSort) {
  using cpdf_textpage_bidi_order::OrderGlyphsBySegmentThenX;
  // A join marker with the next glyph on the same baseline does not split.
  const std::vector<cpdf_textpage_bidi_order::SortGlyph> glyphs = {
      JoinGlyph(50.0f, 100.0f, true),
      JoinGlyph(10.0f, 100.0f),
      JoinGlyph(30.0f, 101.0f),
  };
  std::vector<size_t> segments;
  const std::vector<size_t> order =
      OrderGlyphsBySegmentThenX(glyphs, &segments);
  EXPECT_EQ((std::vector<size_t>{1, 2, 0}), order);
  EXPECT_EQ((std::vector<size_t>{0, 0, 0}), segments);
}

TEST(CPDFTextPageBidiOrderTest, LinesWithoutJoinMarkersAreOneSegment) {
  using cpdf_textpage_bidi_order::OrderGlyphsBySegmentThenX;
  // Baseline changes without a join marker (Arabic continuation merges,
  // superscripts) are not split.
  const std::vector<cpdf_textpage_bidi_order::SortGlyph> glyphs = {
      JoinGlyph(30.0f, 100.0f),
      JoinGlyph(10.0f, 130.0f),
      JoinGlyph(20.0f, 100.0f),
  };
  std::vector<size_t> segments;
  const std::vector<size_t> order =
      OrderGlyphsBySegmentThenX(glyphs, &segments);
  EXPECT_EQ((std::vector<size_t>{1, 2, 0}), order);
  EXPECT_EQ((std::vector<size_t>{0, 0, 0}), segments);
  EXPECT_TRUE(OrderGlyphsBySegmentThenX({}, nullptr).empty());
}

// LEG-023: ReorderNumericClustersOnLine uses display-space X and leaves
// vertically stacked digit columns untouched.
TEST(CPDFTextPageBidiOrderTest, ReorderNumericClusters_UsesDisplayMatrixX) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  // 90 deg CCW display rotation: display_x = -page_y, display_y = page_x.
  // Digits painted at descending display X (page_y = 10, 20, 30, 40 ->
  // display_x = -10, -20, -30, -40) share page_x = 100 (so display_y = 100).
  AppendChar(char_list, text_buf, L'6', 100.0f, 10.0f);
  AppendChar(char_list, text_buf, L'1', 100.0f, 20.0f);
  AppendChar(char_list, text_buf, L'0', 100.0f, 30.0f);
  AppendChar(char_list, text_buf, L'2', 100.0f, 40.0f);

  const CFX_Matrix rot90(0.0f, 1.0f, -1.0f, 0.0f, 0.0f, 0.0f);
  size_t range_end = char_list.size();
  cpdf_textpage_bidi_order::ReorderNumericClustersOnLine(
      char_list, text_buf, 0, range_end, rot90, /*rtl_context=*/true);

  EXPECT_EQ(L"2016", GetText(text_buf));
  EXPECT_EQ(char_list.size(), text_buf.GetLength());
}

TEST(CPDFTextPageBidiOrderTest, ReorderNumericClusters_SkipsVerticalColumn) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  // Digits stacked in a table-header column (near-equal X, different Y):
  // not a horizontal numeric cluster, so order must stay unchanged.
  AppendChar(char_list, text_buf, L'4', 311.58f, 548.65f);
  AppendChar(char_list, text_buf, L'3', 311.59f, 578.48f);
  AppendChar(char_list, text_buf, L'2', 311.61f, 607.68f);
  AppendChar(char_list, text_buf, L'1', 311.63f, 637.33f);

  ReorderLine(char_list, text_buf, /*rtl_line=*/true);

  EXPECT_EQ(L"4321", GetText(text_buf));
  EXPECT_EQ(char_list.size(), text_buf.GetLength());
}

// LEG-015 / LEG-023: Step 1 baseline-axis detection for horizontal, 90-CW,
// and 90-CCW rotated lines.
TEST(CPDFTextPageBidiOrderTest, ResolveLineDisplayMatrix_HorizontalUnchanged) {
  const CFX_Matrix display(1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 800.0f);
  const CFX_Matrix horiz_tm(10.0f, 0.0f, 0.0f, 10.0f, 100.0f, 200.0f);
  EXPECT_FALSE(
      cpdf_textpage_bidi_order::IsRotatedInDisplaySpace(horiz_tm, display));

  std::deque<CharInfo> char_list;
  char_list.emplace_back(CPDF_TextPage::CharType::kNormal, 0, L'1',
                         CFX_PointF(100.0f, 200.0f),
                         CFX_FloatRect(100.0f, 200.0f, 106.0f, 210.0f),
                         horiz_tm, nullptr);
  bool is_rotated = true;
  const CFX_Matrix resolved =
      cpdf_textpage_bidi_order::ResolveLineDisplayMatrix(
          char_list, 0, char_list.size(), display, &is_rotated);
  EXPECT_FALSE(is_rotated);
  EXPECT_FLOAT_EQ(display.a, resolved.a);
  EXPECT_FLOAT_EQ(display.b, resolved.b);
  EXPECT_FLOAT_EQ(display.c, resolved.c);
  EXPECT_FLOAT_EQ(display.d, resolved.d);
  EXPECT_FLOAT_EQ(display.e, resolved.e);
  EXPECT_FLOAT_EQ(display.f, resolved.f);
}

TEST(CPDFTextPageBidiOrderTest, ResolveLineDisplayMatrix_90CWAnd90CCW) {
  const CFX_Matrix display(1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 800.0f);
  // 90-CW on /Rotate 0: Tm = [0 -s s 0 tx ty]. Baseline advances along -y_pdf
  // (+y_disp), glyph ascent along +x_pdf (+x_disp).
  const CFX_Matrix cw_tm(0.0f, -10.0f, 10.0f, 0.0f, 300.0f, 500.0f);
  EXPECT_TRUE(
      cpdf_textpage_bidi_order::IsRotatedInDisplaySpace(cw_tm, display));
  std::deque<CharInfo> cw_list;
  // Generated space with identity matrix must not bias orientation detection.
  cw_list.emplace_back(CPDF_TextPage::CharType::kGenerated, 0, L' ',
                       CFX_PointF(300.0f, 500.0f), CFX_FloatRect(),
                       CFX_Matrix(10.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f),
                       nullptr);
  cw_list.emplace_back(CPDF_TextPage::CharType::kNormal, 0, 0x0645,
                       CFX_PointF(300.0f, 500.0f),
                       CFX_FloatRect(300.0f, 490.0f, 310.0f, 500.0f), cw_tm,
                       nullptr);
  bool cw_rotated = false;
  const CFX_Matrix cw_resolved =
      cpdf_textpage_bidi_order::ResolveLineDisplayMatrix(
          cw_list, 0, cw_list.size(), display, &cw_rotated);
  EXPECT_TRUE(cw_rotated);
  const CFX_Matrix cw_effective = cw_tm * cw_resolved;
  EXPECT_NEAR(10.0f, cw_effective.a, 1e-4f);
  EXPECT_NEAR(0.0f, cw_effective.b, 1e-4f);
  EXPECT_NEAR(0.0f, cw_effective.c, 1e-4f);
  EXPECT_NEAR(-10.0f, cw_effective.d, 1e-4f);

  // 90-CCW on /Rotate 0: Tm = [0 +s -s 0 tx ty]. Baseline advances along
  // +y_pdf (-y_disp), glyph ascent along -x_pdf (-x_disp).
  const CFX_Matrix ccw_tm(0.0f, 10.0f, -10.0f, 0.0f, 300.0f, 200.0f);
  EXPECT_TRUE(
      cpdf_textpage_bidi_order::IsRotatedInDisplaySpace(ccw_tm, display));
  std::deque<CharInfo> ccw_list;
  ccw_list.emplace_back(CPDF_TextPage::CharType::kNormal, 0, 0x0645,
                        CFX_PointF(300.0f, 200.0f),
                        CFX_FloatRect(290.0f, 200.0f, 300.0f, 210.0f), ccw_tm,
                        nullptr);
  bool ccw_rotated = false;
  const CFX_Matrix ccw_resolved =
      cpdf_textpage_bidi_order::ResolveLineDisplayMatrix(
          ccw_list, 0, ccw_list.size(), display, &ccw_rotated);
  EXPECT_TRUE(ccw_rotated);
  const CFX_Matrix ccw_effective = ccw_tm * ccw_resolved;
  EXPECT_NEAR(10.0f, ccw_effective.a, 1e-4f);
  EXPECT_NEAR(0.0f, ccw_effective.b, 1e-4f);
  EXPECT_NEAR(0.0f, ccw_effective.c, 1e-4f);
  EXPECT_NEAR(-10.0f, ccw_effective.d, 1e-4f);
}

// LEG-002: Strip spurious spaces before trailing punctuation while keeping
// `char_list` and `text_buf` strictly 1:1 (LEG-022).
namespace {

std::wstring RunStripTrailingPunct(const std::wstring& input,
                                   bool generated_spaces = false,
                                   bool with_control_char = false) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  // Prefix an earlier line so non-zero `char_line_start`/`text_line_start`
  // offsets are exercised as well.
  char_list.emplace_back(CPDF_TextPage::CharType::kNormal, 1, L'X',
                         CFX_PointF(), CFX_FloatRect(), CFX_Matrix(), nullptr);
  text_buf.AppendChar(L'X');
  if (with_control_char) {
    // Control char U+0002 lives in `char_list` only, never in `text_buf`.
    char_list.emplace_back(CPDF_TextPage::CharType::kNormal, 2, 0x0002,
                           CFX_PointF(), CFX_FloatRect(), CFX_Matrix(),
                           nullptr);
  }
  const size_t char_start = char_list.size();
  const size_t text_start = text_buf.GetLength();
  for (size_t i = 0; i < input.size(); ++i) {
    if (with_control_char && i == 1) {
      char_list.emplace_back(CPDF_TextPage::CharType::kNormal, 3, 0x0002,
                             CFX_PointF(), CFX_FloatRect(), CFX_Matrix(),
                             nullptr);
    }
    const wchar_t ch = input[i];
    const auto type = (generated_spaces && ch == L' ')
                          ? CPDF_TextPage::CharType::kGenerated
                          : CPDF_TextPage::CharType::kNormal;
    char_list.emplace_back(type, static_cast<uint32_t>(i + 10), ch,
                           CFX_PointF(), CFX_FloatRect(), CFX_Matrix(),
                           nullptr);
    text_buf.AppendChar(ch);
  }
  cpdf_textpage_bidi_order::StripSpuriousSpaceBeforeTrailingPunctuation(
      char_list, text_buf, char_start, text_start);

  // Verify 1:1 synchronization between non-control `char_list` entries and
  // `text_buf` (LEG-022).
  size_t non_control_count = 0;
  for (const CharInfo& info : char_list) {
    if (info.unicode() != 0x0002) {
      EXPECT_LT(non_control_count, text_buf.GetLength());
      if (non_control_count < text_buf.GetLength()) {
        EXPECT_EQ(info.unicode(), text_buf.GetWideSpan()[non_control_count]);
      }
      ++non_control_count;
    }
  }
  EXPECT_EQ(text_buf.GetLength(), non_control_count);
  const auto span = text_buf.GetWideSpan().subspan(text_start);
  return std::wstring(span.begin(), span.end());
}

}  // namespace

TEST(CPDFTextPageBidiOrderTest,
     StripSpaceBeforePunct_RemovesTrailingDotCommaColon) {
  // Trailing `.`, `،`, `:` after Arabic words (stream and generated spaces).
  EXPECT_EQ(L"\u0627\u0644\u062A\u0648\u0646\u0633\u064A.",
            RunStripTrailingPunct(
                L"\u0627\u0644\u062A\u0648\u0646\u0633\u064A .", false));
  EXPECT_EQ(L"\u0627\u0644\u062A\u0648\u0646\u0633\u064A.",
            RunStripTrailingPunct(
                L"\u0627\u0644\u062A\u0648\u0646\u0633\u064A .", true, true));
  EXPECT_EQ(L"\u0648\u0628\u0639\u062F\u060C",
            RunStripTrailingPunct(L"\u0648\u0628\u0639\u062F \u060C"));
  EXPECT_EQ(L"\u0627\u0644\u062A\u0645\u0646\u064A\u0627\u062A\u060C\u060C",
            RunStripTrailingPunct(
                L"\u0627\u0644\u062A\u0645\u0646\u064A\u0627\u062A \u060C\u060C"));
  EXPECT_EQ(L"\u0645\u0627 \u064A\u0644\u064A:",
            RunStripTrailingPunct(L"\u0645\u0627 \u064A\u0644\u064A :"));
  // Mid-line sentence period and mid-line non-leader colon.
  EXPECT_EQ(
      L"\u0627\u0644\u062D\u0631\u064A\u0641. \u0648\u064A\u0648\u0636\u0639",
      RunStripTrailingPunct(
          L"\u0627\u0644\u062D\u0631\u064A\u0641 . "
          L"\u0648\u064A\u0648\u0636\u0639"));
  EXPECT_EQ(L"\u0627\u0644\u0645\u0648\u0636\u0648\u0639: \u0642\u0631\u0627\u0631",
            RunStripTrailingPunct(
                L"\u0627\u0644\u0645\u0648\u0636\u0648\u0639 : "
                L"\u0642\u0631\u0627\u0631"));
  // Closing bracket/quote before trailing `.`, and Latin trailing `.` / `:`.
  EXPECT_EQ(L"(\u0627\u0644\u062A\u0645\u0648\u064A\u0644).",
            RunStripTrailingPunct(L"(\u0627\u0644\u062A\u0645\u0648\u064A\u0644) ."));
  EXPECT_EQ(L"Hello world.", RunStripTrailingPunct(L"Hello world ."));
  EXPECT_EQ(L"Summary:", RunStripTrailingPunct(L"Summary :"));
}

TEST(CPDFTextPageBidiOrderTest,
     StripSpaceBeforePunct_PreservesLeadersBracketsAndCode) {
  // Intentional label/leader patterns stay intact.
  const std::wstring dotted_leader =
      L"\u0627\u0644\u0648\u0644\u0627\u064A\u0629 : ............";
  EXPECT_EQ(dotted_leader, RunStripTrailingPunct(dotted_leader));
  const std::wstring spaced_leader =
      L"\u0627\u0644\u0625\u0634\u0627\u0631\u0629 : . . . .";
  EXPECT_EQ(spaced_leader, RunStripTrailingPunct(spaced_leader));
  const std::wstring underscore_leader =
      L"\u0627\u0644\u0627\u0633\u0645 : ____";
  EXPECT_EQ(underscore_leader, RunStripTrailingPunct(underscore_leader));
  // Opening brackets are never pulled into punctuation.
  EXPECT_EQ(L"( .", RunStripTrailingPunct(L"( ."));
  EXPECT_EQ(L"[ :", RunStripTrailingPunct(L"[ :"));
  EXPECT_EQ(L"\u00AB \u060C", RunStripTrailingPunct(L"\u00AB \u060C"));
  // Ellipses, scope operators, paths/extensions, decimals, and prefix colons.
  EXPECT_EQ(L"word ...", RunStripTrailingPunct(L"word ..."));
  EXPECT_EQ(L"CPDF_TextPage : : Init()",
            RunStripTrailingPunct(L"CPDF_TextPage : : Init()"));
  EXPECT_EQ(L"run ./tool", RunStripTrailingPunct(L"run ./tool"));
  EXPECT_EQ(L"running . / extract",
            RunStripTrailingPunct(L"running . / extract"));
  EXPECT_EQ(L"file . cpp", RunStripTrailingPunct(L"file . cpp"));
  EXPECT_EQ(L"2 . 78", RunStripTrailingPunct(L"2 . 78"));
  EXPECT_EQ(L"Step :Stage", RunStripTrailingPunct(L"Step :Stage"));
}

// LEG-018: Visual gap spacing must never split a UTF-16 surrogate pair or
// detach an emoji variation selector.
TEST(CPDFTextPageBidiOrderTest,
     PairGapSpace_NeverSplitsSurrogatePairOrVariationSelector) {
  using cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair;
  EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(0xD83D, 0xDE00, 10.0f, 12.0f,
                                                 12.0f, true));
  EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(0xD83D, 0xDCC4, 10.0f, 12.0f,
                                                 12.0f, false));
  EXPECT_FALSE(ShouldInsertVisualGapSpaceForPair(0x2696, 0xFE0F, 10.0f, 12.0f,
                                                 12.0f, true));
}

TEST(CPDFTextPageBidiOrderTest, Leg047MedialAlefMaksuraBecomesYeh) {
  using cpdf_textpage_bidi_order::NormalizeExtractedLineText;
  EXPECT_EQ(WideString(L"\u0627\u0644\u0648\u0637\u0646\u064A\u0629"),
            NormalizeExtractedLineText(
                WideString(L"\u0627\u0644\u0648\u0637\u0646\u0649\u0629")));
  EXPECT_EQ(WideString(L"\u064A\u062C\u0628"),
            NormalizeExtractedLineText(WideString(L"\u0649\u062C\u0628")));
  EXPECT_EQ(WideString(L"\u0627\u0644\u062A\u0627\u0631\u064A\u062E"),
            NormalizeExtractedLineText(
                WideString(L"\u0627\u0644\u062A\u0627\u0631\u0649\u062E")));
  EXPECT_EQ(WideString(L"\u0639\u0644\u0649"),
            NormalizeExtractedLineText(WideString(L"\u0639\u0644\u0649")));
  EXPECT_EQ(WideString(L"\u0625\u0644\u0649"),
            NormalizeExtractedLineText(WideString(L"\u0625\u0644\u0649")));
  EXPECT_EQ(WideString(L"\u062D\u062A\u0649"),
            NormalizeExtractedLineText(WideString(L"\u062D\u062A\u0649")));
  EXPECT_EQ(WideString(L"\u0623\u062E\u0631\u0649"),
            NormalizeExtractedLineText(WideString(L"\u0623\u062E\u0631\u0649")));
  EXPECT_EQ(WideString(L"\u0644\u0625\u0650\u0649"),
            NormalizeExtractedLineText(WideString(L"\u0644\u0625\u0650\u0649")));
  EXPECT_EQ(WideString(L"\u064A\u062C\u0628"),
            NormalizeExtractedLineText(WideString(L"\u06CC\u062C\u0628")));
  EXPECT_EQ(WideString(L"\u0627\u0644\u0648\u0637\u0646\u064A\u0629"),
            NormalizeExtractedLineText(
                WideString(L"\u0627\u0644\u0648\u0637\u0646\u06CC\u0629")));
  EXPECT_EQ(WideString(L"\u0627\u0644\u0647\u062F\u0641"),
            NormalizeExtractedLineText(
                WideString(L"\u0627\u0644\u06BE\u062F\u0641")));
  EXPECT_EQ(WideString(L"\u0627\u0644\u0645\u0633\u0627\u0647\u0645\u0629"),
            NormalizeExtractedLineText(
                WideString(L"\u0627\u0644\u0645\u0633\u0627\u06BE\u0645\u0629")));
  EXPECT_EQ(WideString(L"\u0644\u0647"),
            NormalizeExtractedLineText(WideString(L"\u0644\u06BE")));
}

TEST(CPDFTextPageBidiOrderTest, FormLeadersAndPageBannersAreRemoved) {
  using cpdf_textpage_bidi_order::NormalizeExtractedLineText;
  EXPECT_EQ(WideString(L"\u0645\u062f\u0631\u0633\u0629"),
            NormalizeExtractedLineText(
                WideString(L"\u0645\u062f\u0631\u0633\u0629 ..... ... ... ...")));
  EXPECT_EQ(WideString(L"word ..."),
            NormalizeExtractedLineText(WideString(L"word ...")));
  EXPECT_EQ(WideString(L"2.78"),
            NormalizeExtractedLineText(WideString(L"2.78")));
  EXPECT_TRUE(
      NormalizeExtractedLineText(WideString(L"| P a g e 1")).IsEmpty());
  EXPECT_TRUE(
      NormalizeExtractedLineText(WideString(L"......1......")).IsEmpty());
  EXPECT_TRUE(
      NormalizeExtractedLineText(WideString(L"----------")).IsEmpty());
}

TEST(CPDFTextPageBidiOrderTest, HyphenatedReferenceAndEnglishWordSpaces) {
  using cpdf_textpage_bidi_order::NormalizeExtractedLineText;
  EXPECT_EQ(WideString(L"(3-1)"),
            NormalizeExtractedLineText(WideString(L"(-3 1)")));
  EXPECT_EQ(WideString(L"Bank: Any"),
            NormalizeExtractedLineText(WideString(L"Bank:Any")));
  EXPECT_EQ(WideString(L"General Assembly Meeting"),
            NormalizeExtractedLineText(WideString(L"GeneralAssemblyMeeting")));
  EXPECT_EQ(WideString(L"Central Bank Powers"),
            NormalizeExtractedLineText(WideString(L"Central BankPowers")));
  EXPECT_EQ(WideString(L"2. Central"),
            NormalizeExtractedLineText(WideString(L"2.Central")));
  EXPECT_EQ(WideString(L"(14) of"),
            NormalizeExtractedLineText(WideString(L"(14)of")));
  EXPECT_EQ(WideString(L"2018 regarding"),
            NormalizeExtractedLineText(WideString(L"2018regarding")));
  EXPECT_EQ(WideString(L"45j"),
            NormalizeExtractedLineText(WideString(L"45j")));
  EXPECT_EQ(WideString(L"S.N."),
            NormalizeExtractedLineText(WideString(L"S.N.")));
  EXPECT_EQ(WideString(L"(CD)"),
            NormalizeExtractedLineText(WideString(L"(CD(")));
  EXPECT_EQ(WideString(L"(Mainframe)"),
            NormalizeExtractedLineText(WideString(L"(Mainframe )")));
  EXPECT_EQ(WideString(L"(1)"),
            NormalizeExtractedLineText(WideString(L") 1 ()")));
  EXPECT_EQ(WideString(L"(11 + 12 + 13)"),
            NormalizeExtractedLineText(WideString(L")11 + 12 + 13(")));
  EXPECT_EQ(WideString(L"131211)11 + 12 + 13("),
            NormalizeExtractedLineText(WideString(L"131211)11 + 12 + 13(")));
  EXPECT_EQ(WideString(L"131211 (11 + 12 + 13)"),
            NormalizeExtractedLineText(WideString(L"131211 )11 + 12 + 13(")));
  EXPECT_EQ(WideString(L"\u0631\u0642\u0645 "),
            NormalizeExtractedLineText(WideString(L"\u0631\u0642\u0645 ")));
  EXPECT_EQ(WideString(L")CD"),
            NormalizeExtractedLineText(WideString(L")CD")));
  EXPECT_EQ(WideString(L"(5 + 6 + 7 + 8)"),
            NormalizeExtractedLineText(WideString(L")5 + 6 + 7 + 8(")));
  EXPECT_EQ(WideString(L"\u0646\u0645\u0648\u0630\u062c \u0623.\u0645 (\u0661/\u0623)"),
            NormalizeExtractedLineText(
                WideString(L"\u0646\u0645\u0648\u0630\u062c \u0623.\u0645 )\u0661/\u0623(")));
  EXPECT_EQ(WideString(L"\u0646\u0645\u0648\u0630\u062c \u0623.\u0645 (\u0662)"),
            NormalizeExtractedLineText(
                WideString(L"\u0646\u0645\u0648\u0630\u062c \u0623.\u0645 )\u0662(")));
  EXPECT_EQ(WideString(L"(6)"),
            NormalizeExtractedLineText(WideString(L")6(")));
  EXPECT_EQ(WideString(L") 2("),
            NormalizeExtractedLineText(WideString(L") 2(")));
}

TEST(CPDFTextPageBidiOrderTest, MirroredPhraseParenthesesAreRestored) {
  using cpdf_textpage_bidi_order::NormalizeExtractedLineText;
  using cpdf_textpage_bidi_order::RepairExtractedParentheses;
  EXPECT_EQ(WideString(L"(\u0627\u0644\u0646\u0642\u062f\u064a\u0629 \u0648\u063a\u064a\u0631 "
                       L"\u0627\u0644\u0646\u0642\u062f\u064a\u0629)"),
            NormalizeExtractedLineText(WideString(
                L")\u0627\u0644\u0646\u0642\u062f\u064a\u0629 \u0648\u063a\u064a\u0631 "
                L"\u0627\u0644\u0646\u0642\u062f\u064a\u0629(")));
  EXPECT_EQ(WideString(L"(\u066a)"),
            NormalizeExtractedLineText(WideString(L")\u066a(")));
  EXPECT_EQ(WideString(L"(*)"),
            NormalizeExtractedLineText(WideString(L")*(")));
  EXPECT_EQ(WideString(L"(***)"),
            NormalizeExtractedLineText(WideString(L")*** (")));
  EXPECT_EQ(WideString(L"(CD)"),
            NormalizeExtractedLineText(WideString(L")CD )")));
  EXPECT_EQ(WideString(L"(\u0661\u0661 + \u0661\u0662 + \u0661\u0663)"),
            NormalizeExtractedLineText(
                WideString(L")\u0661\u0661 + \u0661\u0662 + \u0661\u0663(")));
  EXPECT_EQ(WideString(L"\u0664) \u062a\u0627\u0631\u064a\u062e (\u0623\u0648"),
            NormalizeExtractedLineText(
                WideString(L"\u0664) \u062a\u0627\u0631\u064a\u062e (\u0623\u0648")));
  EXPECT_EQ(WideString(L"\u0645\u0628\u0627\u0634\u0631\u0629)\u060c (\u0628\u0645\u0627"),
            NormalizeExtractedLineText(
                WideString(L"\u0645\u0628\u0627\u0634\u0631\u0629)\u060c (\u0628\u0645\u0627")));
  EXPECT_EQ(WideString(L"(\u0643\u0645\u0627 \u0647\u0648\n\u0645\u0633\u062c\u0644) "),
            RepairExtractedParentheses(
                WideString(L")\u0643\u0645\u0627 \u0647\u0648\n\u0645\u0633\u062c\u0644( ")));
  EXPECT_EQ(WideString(L"(\u0643\u0645\u0627 \u0647\u0648 \u0641\u0639\u0644\u0627)\u064b"),
            RepairExtractedParentheses(
                WideString(L")\u0643\u0645\u0627 \u0647\u0648 \u0641\u0639\u0644\u0627(\u064b")));
  EXPECT_EQ(WideString(L"x (\u0646\u0645\u0648\u0630\u062c\u064a)"),
            RepairExtractedParentheses(
                WideString(L"x )\u0646\u0645\u0648\u0630\u062c\u064a(")));
  EXPECT_EQ(
      WideString(L"(***) x (\u0646\u0645\u0648\u0630\u062c\u064a) (CD)."),
      RepairExtractedParentheses(
          WideString(L")*** ( x )\u0646\u0645\u0648\u0630\u062c\u064a( )CD ).")));
  // Markdown normalizes a line the text page already repaired.
  const WideString footnote = WideString(
      L"(***) \u062a\u062a\u0637\u0627\u0628\u0642 \u0645\u0639 "
      L"\u0627\u0644\u0628\u064a\u0627\u0646\u0627\u062a \u0627\u0644\u0634\u0647\u0631\u064a\u0629 "
      L"\u0627\u0644\u0648\u0627\u0631\u062f\u0629 \u0645\u0646 "
      L"\u0645\u0635\u0631\u0641\u0643\u0645 \u0639\u0628\u0631 \u062e\u0637 "
      L"\u0627\u0644\u0627\u062a\u0635\u0627\u0644 \u0627\u0644\u0645\u0628\u0627\u0634\u0631 "
      L"(\u0646\u0645\u0648\u0630\u062c\u064a \u0623\u0645 3 \u0648 \u0623\u0645 20) "
      L"\u0648\u0627\u0644\u0634\u0631\u064a\u0637 \u0627\u0644\u0645\u0645\u063a\u0646\u0637 "
      L"(CD).");
  EXPECT_EQ(footnote, NormalizeExtractedLineText(footnote));
  const WideString tables = WideString(
      L"(****) \u0648\u0641\u0642\u064b\u0627 \u0644\u0644\u062c\u062f\u0648\u0644\u064a\u0646 "
      L"(9) \u0648 (10) \u0627\u0644\u0645\u0631\u0641\u0642\u064a\u0646.");
  EXPECT_EQ(tables, NormalizeExtractedLineText(tables));
  EXPECT_EQ(footnote, NormalizeExtractedLineText(NormalizeExtractedLineText(
                          WideString(L")*** ( \u062a\u062a\u0637\u0627\u0628\u0642 \u0645\u0639 "
                                     L"\u0627\u0644\u0628\u064a\u0627\u0646\u0627\u062a "
                                     L"\u0627\u0644\u0634\u0647\u0631\u064a\u0629 "
                                     L"\u0627\u0644\u0648\u0627\u0631\u062f\u0629 \u0645\u0646 "
                                     L"\u0645\u0635\u0631\u0641\u0643\u0645 \u0639\u0628\u0631 "
                                     L"\u062e\u0637 \u0627\u0644\u0627\u062a\u0635\u0627\u0644 "
                                     L"\u0627\u0644\u0645\u0628\u0627\u0634\u0631 "
                                     L")\u0646\u0645\u0648\u0630\u062c\u064a \u0623\u0645 3 "
                                     L"\u0648 \u0623\u0645 20( "
                                     L"\u0648\u0627\u0644\u0634\u0631\u064a\u0637 "
                                     L"\u0627\u0644\u0645\u0645\u063a\u0646\u0637 )CD )."))));
  EXPECT_EQ(WideString(L"\u0647\u0640 ) \u0631\u0623\u0633 \u0627\u0644\u0645\u0627\u0644 "
                       L"(\u0645\u0642\u0648\u0645\u0629 \u0628\u0627\u0644\u0646\u0642\u062f)"),
            NormalizeExtractedLineText(WideString(
                L"\u0647\u0640 ) \u0631\u0623\u0633 \u0627\u0644\u0645\u0627\u0644 "
                L"(\u0645\u0642\u0648\u0645\u0629 \u0628\u0627\u0644\u0646\u0642\u062f)")));
  EXPECT_EQ(WideString(L"\u062f ) \u064a\u062a\u0639\u064a\u0646 (On Line) \u0641\u064a"),
            NormalizeExtractedLineText(
                WideString(L"\u062f ) \u064a\u062a\u0639\u064a\u0646 (On Line) \u0641\u064a")));
  EXPECT_EQ(WideString(L"\u0647\u0640 ) \u062a\u0637\u0628\u0642 \u0627\u0644\u0642\u0648\u0627\u0639\u062f "
                       L"(\u0627\u0644\u0628\u0646\u0648\u0643 \u0648\u0634\u0631\u0643\u0627\u062a"),
            NormalizeExtractedLineText(WideString(
                L"\u0647\u0640 ) \u062a\u0637\u0628\u0642 \u0627\u0644\u0642\u0648\u0627\u0639\u062f "
                L"(\u0627\u0644\u0628\u0646\u0648\u0643 \u0648\u0634\u0631\u0643\u0627\u062a")));
  EXPECT_EQ(WideString(L"(\u0627\u0644\u0645\u0628\u0627\u0644\u063a \u0628\u0627\u0644\u0623\u0644\u0641 "
                       L"\u062f\u064a\u0646\u0627\u0631)"),
            RepairExtractedParentheses(WideString(
                L")\u0627\u0644\u0645\u0628\u0627\u0644\u063a \u0628\u0627\u0644\u0623\u0644\u0641 "
                L"\u062f\u064a\u0646\u0627\u0631(")));
  EXPECT_EQ(WideString(L"( \u0627\u0644\u0645\u0628\u0627\u0644\u063a \u0628\u0627\u0644\u0623\u0644\u0641 "
                       L"\u062f\u064a\u0646\u0627\u0631 )"),
            RepairExtractedParentheses(WideString(
                L") \u0627\u0644\u0645\u0628\u0627\u0644\u063a \u0628\u0627\u0644\u0623\u0644\u0641 "
                L"\u062f\u064a\u0646\u0627\u0631 (")));
  EXPECT_EQ(WideString(L"\u0648\u0641\u0642\u064b\u0627 \u0644\u0644\u0648\u0636\u0639 \u0641\u064a / /"),
            NormalizeExtractedLineText(WideString(
                L"\u0648\u0641\u0642\u064b\u0627 \u0644\u0644\u0648\u0636\u0639 \u0641\u064a / /")));
}

