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
