// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_arabic_extract.h"
#include "core/fpdftext/cpdf_textpage_diacritic_anchor.h"

#include <algorithm>
#include <deque>
#include <string>
#include <vector>

#include "core/fpdftext/cpdf_textpage.h"
#include "core/fpdftext/cpdf_textpage_bidi_order.h"
#include "core/fxcrt/fx_bidi.h"
#include "core/fxcrt/fx_unicode.h"
#include "core/fxcrt/span.h"
#include <gtest/gtest.h>

namespace {

using CharInfo = CPDF_TextPage::CharInfo;

CharInfo MakeChar(wchar_t ch,
                  float x,
                  float y = 100.0f,
                  float width = 10.0f,
                  float height = 12.0f,
                  uint32_t char_code = 0) {
  CFX_FloatRect box(x, y, x + width, y + height);
  CFX_PointF origin(x, y);
  return CharInfo(CPDF_TextPage::CharType::kNormal, char_code, ch, origin, box,
                  CFX_Matrix(), nullptr);
}

void AppendChar(std::deque<CharInfo>& char_list,
                WideTextBuffer& text_buf,
                wchar_t ch,
                float x,
                float y = 100.0f,
                float width = 10.0f,
                uint32_t char_code = 0) {
  char_list.push_back(MakeChar(ch, x, y, width, 12.0f, char_code));
  text_buf.AppendChar(ch);
}

WideString GetText(const WideTextBuffer& text_buf) {
  return text_buf.MakeString();
}

}  // namespace

TEST(CPDFTextPageDiacriticAnchorTest, ScenarioA_FathaAboveBaa) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0628', 100.0f, 100.0f);  // Baa
  AppendChar(char_list, text_buf, L'\u064E', 102.0f, 115.0f, 4.0f);  // Fatha

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());

  EXPECT_EQ(L"\u0628\u064E", GetText(text_buf));
  ASSERT_EQ(2u, char_list.size());
  EXPECT_EQ(CPDF_TextPage::CharType::kNormal, char_list[0].char_type());
  EXPECT_EQ(CPDF_TextPage::CharType::kPiece, char_list[1].char_type());
}

TEST(CPDFTextPageDiacriticAnchorTest, ScenarioB_OutOfOrderStreamPaint) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0628', 10.0f);
  AppendChar(char_list, text_buf, L'\u062A', 30.0f);
  AppendChar(char_list, text_buf, L'\u064E', 11.0f, 115.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u064F', 31.0f, 115.0f, 4.0f);

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());
  // بَتُ
  EXPECT_EQ(L"\u0628\u064E\u062A\u064F", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, ClosestMidpointOnOverlap) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0628', 10.0f, 100.0f, 10.0f);
  AppendChar(char_list, text_buf, L'\u062A', 22.0f, 100.0f, 10.0f);
  AppendChar(char_list, text_buf, L'\u064E', 16.0f, 115.0f, 4.0f);

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());
  std::cout << "GetText(text_buf): " << GetText(text_buf) << std::endl;
  EXPECT_EQ(L'\u0628', GetText(text_buf)[0]);
  EXPECT_EQ(L'\u064E', GetText(text_buf)[1]);
  EXPECT_EQ(L'\u062A', GetText(text_buf)[2]);
}

TEST(CPDFTextPageDiacriticAnchorTest, FallbackHorizontalEpsilon) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  // Base [10, 20]. Mark center 22 is outside strict span but inside +3pt window.
  AppendChar(char_list, text_buf, L'\u0628', 10.0f, 100.0f, 10.0f);
  AppendChar(char_list, text_buf, L'\u064E', 20.0f, 115.0f, 4.0f);

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());
  std::cout << "GetText(text_buf): " << GetText(text_buf) << std::endl;
  EXPECT_EQ(L"\u0628\u064E", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, OrphanMarkBeyondExpandedWindow) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0628', 10.0f, 100.0f, 10.0f);
  AppendChar(char_list, text_buf, L'\u062A', 30.0f, 100.0f, 10.0f);
  // Center 204 is outside expanded [7, 23] for base [10, 20].
  AppendChar(char_list, text_buf, L'\u064E', 202.0f, 115.0f, 4.0f);

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());
  std::cout << "GetText(text_buf): " << GetText(text_buf) << std::endl;
  EXPECT_EQ(L"\u0628\u062A\u064E", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, IsAtomicDiacriticComposite) {
  WideTextBuffer text_buf;
  text_buf.AppendChar(L'\u0628');
  text_buf.AppendChar(L'\u064E');
  text_buf.AppendChar(L'\u062A');
  pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  EXPECT_TRUE(
      cpdf_textpage_diacritic_anchor::IsAtomicDiacriticComposite(text, 0, 2));
  EXPECT_FALSE(
      cpdf_textpage_diacritic_anchor::IsAtomicDiacriticComposite(text, 0, 3));
}

TEST(CPDFTextPageDiacriticAnchorTest, BuildCompositeTokens_GroupsAttachedMarks) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0642', 50.0f);
  AppendChar(char_list, text_buf, L'\u0644', 40.0f);
  char_list.push_back(MakeChar(L'\u0651', 40.0f, 100.0f, 4.0f));
  char_list.back().set_char_type(CPDF_TextPage::CharType::kPiece);
  text_buf.AppendChar(L'\u0651');
  AppendChar(char_list, text_buf, L'\u0639', 30.0f);

  const pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  const auto tokens =
      cpdf_textpage_diacritic_anchor::BuildCompositeTokens(text, char_list, 0,
                                                           text.size());
  ASSERT_EQ(3u, tokens.size());
  EXPECT_EQ(0u, tokens[0].start);
  EXPECT_EQ(1u, tokens[0].count);
  EXPECT_EQ(1u, tokens[1].start);
  EXPECT_EQ(2u, tokens[1].count);
  EXPECT_EQ(3u, tokens[2].start);
  EXPECT_EQ(1u, tokens[2].count);
}

TEST(CPDFTextPageDiacriticAnchorTest,
     BuildTokenAwareEmitOrder_PreservesLamShaddaInRtlPhrase) {
  // Visual paint order (LTR in buffer): ق لّ ع ت م
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0642', 50.0f);
  AppendChar(char_list, text_buf, L'\u0644', 40.0f);
  char_list.push_back(MakeChar(L'\u0651', 40.0f, 100.0f, 4.0f));
  char_list.back().set_char_type(CPDF_TextPage::CharType::kPiece);
  text_buf.AppendChar(L'\u0651');
  AppendChar(char_list, text_buf, L'\u0639', 30.0f);
  AppendChar(char_list, text_buf, L'\u062A', 20.0f);
  AppendChar(char_list, text_buf, L'\u0645', 10.0f);

  const pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  const auto emit_order =
      cpdf_textpage_diacritic_anchor::BuildTokenAwareEmitOrder(
          text, char_list, 0, text.size(), true);
  ASSERT_EQ(6u, emit_order.size());
  WideString logical;
  for (size_t idx : emit_order) {
    logical += text[idx];
  }
  std::cout << "logical: " << logical << std::endl;
  EXPECT_EQ(L"\u0645\u062A\u0639\u0644\u0651\u0642", logical);
}

TEST(CPDFTextPageDiacriticAnchorTest,
     ReorderRangeByTokenAwareBidi_PreservesLamShaddaInPlace) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0642', 50.0f);
  AppendChar(char_list, text_buf, L'\u0644', 40.0f);
  char_list.push_back(MakeChar(L'\u0651', 40.0f, 100.0f, 4.0f));
  char_list.back().set_char_type(CPDF_TextPage::CharType::kPiece);
  text_buf.AppendChar(L'\u0651');
  AppendChar(char_list, text_buf, L'\u0639', 30.0f);
  AppendChar(char_list, text_buf, L'\u062A', 20.0f);
  AppendChar(char_list, text_buf, L'\u0645', 10.0f);

  cpdf_textpage_diacritic_anchor::ReorderRangeByTokenAwareBidi(
      char_list, text_buf, 0, char_list.size(), true);

  EXPECT_EQ(L"\u0645\u062A\u0639\u0644\u0651\u0642", GetText(text_buf));
  ASSERT_EQ(6u, char_list.size());
  EXPECT_EQ(CPDF_TextPage::CharType::kPiece, char_list[4].char_type());
  EXPECT_EQ(L'\u0651', char_list[4].unicode());
}

TEST(CPDFTextPageDiacriticAnchorTest, FallbackRejectsDistantLineStartBase) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  // Line-start qaf; orphan shadda at line end sits near baa, not qaf.
  AppendChar(char_list, text_buf, L'\u0642', 78.0f, 100.0f, 8.0f);
  for (int i = 0; i < 65; ++i) {
    AppendChar(char_list, text_buf, L'\u0627', 100.0f + i, 100.0f, 1.0f);
  }
  AppendChar(char_list, text_buf, L'\u0628', 84.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0651', 87.0f, 115.0f, 4.0f);

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());

  const WideString text = GetText(text_buf);
  ASSERT_GE(text.GetLength(), 2u);
  EXPECT_FALSE(text[0] == L'\u0642' && text[1] == L'\u0651');
  EXPECT_EQ(L'\u0628', text[text.GetLength() - 2]);
  EXPECT_EQ(L'\u0651', text[text.GetLength() - 1]);
}

TEST(CPDFTextPageDiacriticAnchorTest, MacroSpatialGap_BindsAcrossWhitespace) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0646', 10.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 18.0f, 100.0f, 4.0f);
  // Shadda painted after alef in stream but X-center over alef hamza.
  AppendChar(char_list, text_buf, L'\u0651', 14.0f, 115.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0625', 12.0f, 100.0f, 8.0f);

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());

  EXPECT_EQ(L"\u0646\u0651 \u0625", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest,
     MacroRejectsBindingAcrossConsonantRun_Bc4Line8) {
  // Mirrors bc4 line 8: orphan shadda X aligns with line-start qaf expanded
  // window, but many consonants lie between them in stream order.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0642', 78.26f, 100.0f, 7.7f);
  AppendChar(char_list, text_buf, L' ', 86.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'2', 90.0f, 100.0f, 5.0f);
  AppendChar(char_list, text_buf, L'0', 95.0f, 100.0f, 5.0f);
  AppendChar(char_list, text_buf, L'1', 100.0f, 100.0f, 5.0f);
  AppendChar(char_list, text_buf, L'6', 105.0f, 100.0f, 5.0f);
  AppendChar(char_list, text_buf, L'\u0628', 84.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0651', 85.94f, 115.0f, 2.49f);

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());

  const WideString result = GetText(text_buf);
  EXPECT_FALSE(result[0] == L'\u0642' && result.GetLength() > 1 &&
               result[1] == L'\u0651');
  ASSERT_GE(result.GetLength(), 2u);
  EXPECT_EQ(L'\u0628', result[result.GetLength() - 2]);
  EXPECT_EQ(L'\u0651', result[result.GetLength() - 1]);
}

TEST(CPDFTextPageDiacriticAnchorTest,
     MacroSpatialGap_BindsShaddaAcrossSpaceBeforeAlef) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0646', 10.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0651', 16.0f, 115.0f, 4.0f);
  AppendChar(char_list, text_buf, L' ', 18.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0625', 12.0f, 100.0f, 8.0f);

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());

  EXPECT_EQ(L"\u0646\u0651 \u0625", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest,
     AppendIndexAwareRtlEmitOrder_PreservesLamShaddaCluster) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0642', 50.0f);
  AppendChar(char_list, text_buf, L'\u0644', 40.0f);
  char_list.push_back(MakeChar(L'\u0651', 40.0f, 100.0f, 4.0f));
  char_list.back().set_char_type(CPDF_TextPage::CharType::kPiece);
  text_buf.AppendChar(L'\u0651');
  AppendChar(char_list, text_buf, L'\u0639', 30.0f);
  AppendChar(char_list, text_buf, L'\u062A', 20.0f);
  AppendChar(char_list, text_buf, L'\u0645', 10.0f);

  const pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  std::vector<size_t> emit_order;
  cpdf_textpage_diacritic_anchor::AppendIndexAwareRtlEmitOrder(
      text, char_list, 0, text.size(), emit_order);
  ASSERT_EQ(6u, emit_order.size());
  WideString logical;
  for (size_t idx : emit_order) {
    logical += text[idx];
  }
  EXPECT_EQ(L"\u0645\u062A\u0639\u0644\u0651\u0642", logical);
}

TEST(CPDFTextPageDiacriticAnchorTest,
     DisplayMatrixUniformScale2x_PreservesStrictBinding) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0628', 100.0f, 100.0f);
  AppendChar(char_list, text_buf, L'\u064E', 102.0f, 115.0f, 4.0f);

  const CFX_Matrix display_scale(2.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f);
  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         display_scale);

  EXPECT_EQ(L"\u0628\u064E", GetText(text_buf));
  ASSERT_EQ(2u, char_list.size());
  EXPECT_EQ(CPDF_TextPage::CharType::kPiece, char_list[1].char_type());
}

TEST(CPDFTextPageDiacriticAnchorTest,
     DisplayMatrixTranslation_PreservesStrictBinding) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0628', 100.0f, 100.0f);
  AppendChar(char_list, text_buf, L'\u064E', 102.0f, 115.0f, 4.0f);

  const CFX_Matrix display_translate(1.0f, 0.0f, 0.0f, 1.0f, 500.0f, 200.0f);
  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(
      char_list, text_buf, display_translate);

  EXPECT_EQ(L"\u0628\u064E", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest,
     RemovesPostDiacriticSpaceBeforeAnchor) {
  // Pre-pass strips artifact space after shadda: ن ّ space إ → ن ّإ before bind.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0646', 440.15f, 100.0f, 7.18f);
  char_list.push_back(MakeChar(L'\u0651', 442.13f, 115.0f, 2.48f));
  text_buf.AppendChar(L'\u0651');
  AppendChar(char_list, text_buf, L' ', 448.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0625', 439.0f, 100.0f, 8.0f);
  ASSERT_EQ(4u, char_list.size());

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());

  EXPECT_EQ(L"\u0646\u0651\u0625", GetText(text_buf));
  ASSERT_EQ(3u, char_list.size());
  EXPECT_EQ(CPDF_TextPage::CharType::kPiece, char_list[1].char_type());
}

TEST(CPDFTextPageDiacriticAnchorTest, CarriedOrphanRejectsBaselineMismatch) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  char_list.push_back(MakeChar(L'\u0651', 85.94f, 115.0f, 2.49f));
  text_buf.AppendChar(L'\u0651');
  AppendChar(char_list, text_buf, L'\u0644', 85.36f, 100.0f, 3.37f);
  AppendChar(char_list, text_buf, L'\u0639', 80.0f, 100.0f, 4.0f);

  cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions options;
  options.carried_orphan_index = 0;
  options.carried_orphan_display_y = 115.0f;
  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(
      char_list, text_buf, CFX_Matrix(), options);

  EXPECT_EQ(L"\u0651\u0644\u0639", GetText(text_buf));
  EXPECT_EQ(CPDF_TextPage::CharType::kNormal, char_list[0].char_type());
}

TEST(CPDFTextPageDiacriticAnchorTest, CarriedOrphanBindsWhenBaselineMatches) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  char_list.push_back(MakeChar(L'\u0651', 87.0f, 100.0f, 2.49f));
  text_buf.AppendChar(L'\u0651');
  AppendChar(char_list, text_buf, L'\u0644', 85.36f, 100.0f, 3.37f);

  cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions options;
  options.carried_orphan_index = 0;
  options.carried_orphan_display_y = 100.0f;
  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(
      char_list, text_buf, CFX_Matrix(), options);

  EXPECT_EQ(L"\u0644\u0651", GetText(text_buf));
  ASSERT_EQ(2u, char_list.size());
  EXPECT_EQ(CPDF_TextPage::CharType::kPiece, char_list[1].char_type());
}

TEST(CPDFTextPageDiacriticAnchorTest, ShaddaRejectsVowelLetterBase) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0646', 10.0f, 100.0f, 8.0f);
  char_list.push_back(MakeChar(L'\u0651', 12.0f, 115.0f, 4.0f));
  text_buf.AppendChar(L'\u0651');
  AppendChar(char_list, text_buf, L'\u0625', 11.0f, 100.0f, 8.0f);

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());

  EXPECT_EQ(L"\u0646\u0651\u0625", GetText(text_buf));
  ASSERT_EQ(3u, char_list.size());
  EXPECT_EQ(CPDF_TextPage::CharType::kPiece, char_list[1].char_type());
}

TEST(CPDFTextPageDiacriticAnchorTest, ClassificationHelpers) {
  EXPECT_TRUE(cpdf_textpage_diacritic_anchor::IsArabicDiacritic(L'\u064E'));
  EXPECT_TRUE(cpdf_textpage_diacritic_anchor::IsArabicDiacritic(L'\u0670'));
  EXPECT_FALSE(cpdf_textpage_diacritic_anchor::IsArabicDiacritic(L'\u0628'));
  EXPECT_TRUE(cpdf_textpage_diacritic_anchor::IsArabicBaseConsonant(L'\u0628'));
  EXPECT_FALSE(
      cpdf_textpage_diacritic_anchor::IsArabicBaseConsonant(L'\u064E'));
}

TEST(CPDFTextPageDiacriticAnchorTest, ShaddaExtractBuildOption) {
  EXPECT_TRUE(
      cpdf_textpage_arabic_extract::ShouldEmitExtractedChar(L'\u0646'));
#if PDFIUM_ARABIC_EXTRACT_SHADDA
  EXPECT_TRUE(
      cpdf_textpage_arabic_extract::ShouldExtractShaddaInOutput());
  EXPECT_TRUE(
      cpdf_textpage_arabic_extract::ShouldEmitExtractedChar(L'\u0651'));
#else
  EXPECT_FALSE(
      cpdf_textpage_arabic_extract::ShouldExtractShaddaInOutput());
  EXPECT_FALSE(
      cpdf_textpage_arabic_extract::ShouldEmitExtractedChar(L'\u0651'));
#endif
}

// LEG-006: only a tight (sub half-line) vertical offset is a word wrap; the
// full-line-pitch variant of these scenarios is RtlWrap_RejectsVerticalRowBreaks.
TEST(CPDFTextPageDiacriticAnchorTest,
     RtlWrap_SuppressesBreakForQafTailAndAlefStart) {
  const CharInfo last_char =
      MakeChar(L'\u0642', 100.0f, 200.0f, 8.0f, 12.0f);
  const CFX_PointF incoming_pos(0.0f, 2.88f);
  const CFX_PointF incoming_origin(400.0f, 202.88f);
  const CFX_Matrix display_matrix;
  const wchar_t temp_line[] = {L'6', L' ', L'\u0642'};
  const CharInfo temp_chars[] = {MakeChar(L'6', 0, 0, 1, 1), MakeChar(L' ', 0, 0, 1, 1),
                                 last_char};
  const std::deque<CharInfo> temp_char_deque(temp_chars, temp_chars + 3);

  EXPECT_TRUE(cpdf_textpage_diacritic_anchor::ShouldSuppressLineBreakForArabicRtlWrap(
      cpdf_textpage_diacritic_anchor::ArabicLayoutContext(
        L'\u0627', nullptr, nullptr, incoming_pos, incoming_origin, &last_char,
        L'\u0642', pdfium::span<const wchar_t>(temp_line), temp_char_deque,
        display_matrix)));
}

TEST(CPDFTextPageDiacriticAnchorTest,
     RtlWrap_SuppressesBreakAfterOrphanShaddaTail) {
  const CharInfo beh_char =
      MakeChar(L'\u0628', 100.0f, 200.0f, 8.0f, 12.0f);
  const CharInfo shadda_char =
      MakeChar(L'\u0651', 102.0f, 215.0f, 2.0f, 4.0f);
  const CFX_PointF incoming_pos(0.0f, 2.88f);
  const CFX_PointF incoming_origin(400.0f, 202.88f);
  const CFX_Matrix display_matrix;
  const wchar_t temp_line[] = {L'\u062F', L'\u0639', L'\u0628', L' ',
                               L'\u0651'};
  const CharInfo temp_chars[] = {
      MakeChar(L'\u062F', 90.0f, 200.0f, 8.0f, 12.0f),
      MakeChar(L'\u0639', 95.0f, 200.0f, 8.0f, 12.0f),
      beh_char,
      MakeChar(L' ', 105.0f, 200.0f, 4.0f, 4.0f),
      shadda_char};
  const std::deque<CharInfo> temp_char_deque(temp_chars, temp_chars + 5);

  EXPECT_TRUE(cpdf_textpage_diacritic_anchor::ShouldSuppressLineBreakForArabicRtlWrap(
      cpdf_textpage_diacritic_anchor::ArabicLayoutContext(
        L'\u0644', nullptr, nullptr, incoming_pos, incoming_origin, &shadda_char,
        L'\u0651', pdfium::span<const wchar_t>(temp_line), temp_char_deque,
        display_matrix)));
}

TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_RejectsParagraphGap) {
  const CharInfo last_char =
      MakeChar(L'\u0642', 100.0f, 200.0f, 8.0f, 12.0f);
  const CFX_PointF incoming_pos(0.0f, 48.0f);
  const CFX_PointF incoming_origin(400.0f, 260.0f);
  const CFX_Matrix display_matrix;
  const wchar_t temp_line[] = {L'\u0642'};
  const CharInfo temp_chars[] = {last_char};
  const std::deque<CharInfo> temp_char_deque(temp_chars, temp_chars + 1);

  EXPECT_FALSE(cpdf_textpage_diacritic_anchor::ShouldSuppressLineBreakForArabicRtlWrap(
      cpdf_textpage_diacritic_anchor::ArabicLayoutContext(
        L'\u0627', nullptr, nullptr, incoming_pos, incoming_origin, &last_char,
        L'\u0642', pdfium::span<const wchar_t>(temp_line), temp_char_deque,
        display_matrix)));
}

TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_RejectsLongTail) {
  const CharInfo last_char =
      MakeChar(L'\u0642', 100.0f, 200.0f, 8.0f, 12.0f);
  const CFX_PointF incoming_pos(0.0f, 12.0f);
  const CFX_PointF incoming_origin(400.0f, 212.0f);
  const CFX_Matrix display_matrix;
  const wchar_t temp_line[] = {L'\u0627', L'\u0644', L'\u0645', L'\u062A',
                                 L'\u0639', L'\u0644', L'\u0642'};
  const CharInfo temp_chars[] = {
      MakeChar(L'\u0627', 0, 0, 1, 1), MakeChar(L'\u0644', 0, 0, 1, 1),
      MakeChar(L'\u0645', 0, 0, 1, 1), MakeChar(L'\u062A', 0, 0, 1, 1),
      MakeChar(L'\u0639', 0, 0, 1, 1), MakeChar(L'\u0644', 0, 0, 1, 1),
      last_char};
  const std::deque<CharInfo> temp_char_deque(temp_chars, temp_chars + 7);

  EXPECT_FALSE(cpdf_textpage_diacritic_anchor::ShouldSuppressLineBreakForArabicRtlWrap(
      cpdf_textpage_diacritic_anchor::ArabicLayoutContext(
        L'\u0627', nullptr, nullptr, incoming_pos, incoming_origin, &last_char,
        L'\u0642', pdfium::span<const wchar_t>(temp_line), temp_char_deque,
        display_matrix)));
}

TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_SuppressesTightOverlapWrap) {
  const CharInfo beh_char =
      MakeChar(L'\u0628', 100.0f, 200.0f, 8.0f, 12.0f);
  const CFX_PointF incoming_pos(0.0f, 2.88f);
  const CFX_PointF incoming_origin(400.0f, 202.88f);
  const CFX_Matrix display_matrix;
  const wchar_t temp_line[] = {L'\u062F', L'\u0639', L'\u0628'};
  const CharInfo temp_chars[] = {
      MakeChar(L'\u062F', 90.0f, 200.0f, 8.0f, 12.0f),
      MakeChar(L'\u0639', 95.0f, 200.0f, 8.0f, 12.0f),
      beh_char};
  const std::deque<CharInfo> temp_char_deque(temp_chars, temp_chars + 3);

    EXPECT_TRUE(cpdf_textpage_diacritic_anchor::ShouldSuppressLineBreakForArabicRtlWrap(
      cpdf_textpage_diacritic_anchor::ArabicLayoutContext(
        L'\u0644', nullptr, nullptr, incoming_pos, incoming_origin, &beh_char,
        L'\u0628', pdfium::span<const wchar_t>(temp_line), temp_char_deque,
        display_matrix)));
}

namespace {

// Runs the RTL wrap gate for a Qaf tail followed by an Alef that starts |dy|
// (display units) below it, far to the side (|dx| > 20, so the RTL wrap
// signature holds). With null prev_object the line height is the fallback 12
// times |line_height_scale|, so the effective line height is
// 12 * line_height_scale.
bool RtlWrapGateAtDy(float dy,
                     bool table_boundary,
                     bool use_line_break_gate,
                     float line_height_scale = 1.0f) {
  const CharInfo last_char = MakeChar(L'\u0642', 100.0f, 200.0f, 8.0f, 12.0f);
  const CFX_PointF incoming_pos(0.0f, dy);
  const CFX_PointF incoming_origin(400.0f, 200.0f * line_height_scale + dy);
  const CFX_Matrix display_matrix(1.0f, 0.0f, 0.0f, line_height_scale, 0.0f,
                                  0.0f);
  const wchar_t temp_line[] = {L'6', L' ', L'\u0642'};
  const CharInfo temp_chars[] = {MakeChar(L'6', 0, 0, 1, 1),
                                 MakeChar(L' ', 0, 0, 1, 1), last_char};
  const std::deque<CharInfo> temp_char_deque(temp_chars, temp_chars + 3);
  const cpdf_textpage_diacritic_anchor::ArabicLayoutContext context(
      L'\u0627', nullptr, nullptr, incoming_pos, incoming_origin, &last_char,
      L'\u0642', pdfium::span<const wchar_t>(temp_line), temp_char_deque,
      display_matrix, table_boundary);
  return use_line_break_gate
             ? cpdf_textpage_diacritic_anchor::
                   ShouldSuppressLineBreakForArabicLineBreak(context)
             : cpdf_textpage_diacritic_anchor::
                   ShouldSuppressLineBreakForArabicRtlWrap(context);
}

}  // namespace

TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_RejectsTableBoundary) {
  // Identical to RtlWrap_SuppressesBreakForQafTailAndAlefStart (tight dy) but
  // the previous line is prose and the incoming line is a table cell.
  EXPECT_TRUE(RtlWrapGateAtDy(2.88f, false, false));
  EXPECT_FALSE(RtlWrapGateAtDy(2.88f, true, false));
  EXPECT_TRUE(RtlWrapGateAtDy(2.88f, false, true));
  EXPECT_FALSE(RtlWrapGateAtDy(2.88f, true, true));
}

TEST(CPDFTextPageDiacriticAnchorTest,
     BaseAfterStandaloneDiacriticSuppressesSameLineBreak) {
  // Mirrors Kuwait page 2 ("إلحاقاً", "واضحاً", "تحديداً"): a standalone
  // fathatan U+064B sits ~3.85 pt above its base alef U+0627 (or teh marbuta
  // U+0629) at nearly the same X coordinate.
  const CharInfo mark = MakeChar(L'\u064B', 470.4f, 530.8f, 2.3f, 2.5f);
  const wchar_t temp_line[] = {L'\u064B'};
  const std::deque<CharInfo> temp_chars = {mark};
  const CFX_Matrix display_matrix;  // identity (1:1 page/display scale)

  const auto run_gate = [&](wchar_t incoming, float dx, float dy,
                            bool table_boundary) {
    const CFX_PointF incoming_pos(0.0f, -0.28f);
    const CFX_PointF incoming_origin(mark.origin().x + dx,
                                     mark.origin().y - dy);
    const cpdf_textpage_diacritic_anchor::ArabicLayoutContext context(
        incoming, nullptr, nullptr, incoming_pos, incoming_origin, &mark,
        L'\u064B', pdfium::span<const wchar_t>(temp_line), temp_chars,
        display_matrix, table_boundary);
    return cpdf_textpage_diacritic_anchor::
        ShouldSuppressLineBreakForArabicLineBreak(context);
  };

  // Same-line base alef and teh marbuta right under the fathatan -> suppress.
  EXPECT_TRUE(run_gate(L'\u0627', 0.0f, 3.85f, false));
  EXPECT_TRUE(run_gate(L'\u0629', -1.5f, 4.37f, false));
  // Real next-line break (~18.6 pt below) -> must NOT suppress.
  EXPECT_FALSE(run_gate(L'\u0627', 0.0f, 18.6f, false));
  // Distant horizontal jump (different word/column) -> must NOT suppress.
  EXPECT_FALSE(run_gate(L'\u0627', -60.0f, 3.85f, false));
  // Crossing a table boundary -> must NOT suppress.
  EXPECT_FALSE(run_gate(L'\u0627', 0.0f, 3.85f, true));
  // Non-Arabic incoming punctuation -> must NOT suppress.
  EXPECT_FALSE(run_gate(L'-', 0.0f, 3.85f, false));
}

TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_TableBoundaryDefaultsToFalse) {
  const CharInfo last_char = MakeChar(L'\u0642', 100.0f, 200.0f, 8.0f, 12.0f);
  const CFX_PointF incoming_pos(0.0f, 12.0f);
  const CFX_PointF incoming_origin(400.0f, 212.0f);
  const CFX_Matrix display_matrix;
  const wchar_t temp_line[] = {L'\u0642'};
  const CharInfo temp_chars[] = {last_char};
  const std::deque<CharInfo> temp_char_deque(temp_chars, temp_chars + 1);
  const cpdf_textpage_diacritic_anchor::ArabicLayoutContext context(
      L'\u0627', nullptr, nullptr, incoming_pos, incoming_origin, &last_char,
      L'\u0642', pdfium::span<const wchar_t>(temp_line), temp_char_deque,
      display_matrix);
  EXPECT_FALSE(context.table_boundary);
}

// LEG-006: bct2.pdf page 2 has rows 12.60 / 13.44 apart with a line height of
// 10.36 (ratio 1.22 / 1.30). They are ordinary line breaks, not wraps, even
// though the previous row ends in a short word and the next row starts far to
// the side. Merging them interleaved the glyphs of both rows.
TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_RejectsVerticalRowBreaks) {
  // Fallback line height 12 scaled to exactly 10.36.
  const float scale = 10.36f / 12.0f;
  EXPECT_FALSE(RtlWrapGateAtDy(12.60f, false, false, scale));
  EXPECT_FALSE(RtlWrapGateAtDy(13.44f, false, false, scale));
  EXPECT_FALSE(RtlWrapGateAtDy(12.60f, false, true, scale));
  EXPECT_FALSE(RtlWrapGateAtDy(13.44f, false, true, scale));
  // The same holds for the unscaled fallback line height (ratios 1.05 / 1.12)
  // and for pitches that used to fall inside the old [0.5, 1.5] window.
  EXPECT_FALSE(RtlWrapGateAtDy(12.0f, false, false));
  EXPECT_FALSE(RtlWrapGateAtDy(16.2f, false, false));
  EXPECT_FALSE(RtlWrapGateAtDy(18.0f, false, false));
  // Paragraph gaps and the bct.pdf prose-to-table-header distance stay
  // rejected as before.
  EXPECT_FALSE(RtlWrapGateAtDy(24.0f, false, false));
  EXPECT_FALSE(RtlWrapGateAtDy(31.8f, false, false));
  EXPECT_FALSE(RtlWrapGateAtDy(31.8f, false, true));
}

// Positive controls: a sub half-line offset (the 1.56 pt mid-word glyph
// pieces seen on bct2.pdf, ratio 0.15) is still a wrap and is suppressed.
TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_StillSuppressesTightOffsets) {
  const float scale = 10.36f / 12.0f;
  EXPECT_TRUE(RtlWrapGateAtDy(1.56f, false, false, scale));
  EXPECT_TRUE(RtlWrapGateAtDy(1.56f, false, true, scale));
  // Just under half a line height (5.18) is tight; at half it is not.
  EXPECT_TRUE(RtlWrapGateAtDy(5.0f, false, false, scale));
  EXPECT_FALSE(RtlWrapGateAtDy(5.2f, false, false, scale));
}

// LEG-052: a single Arabic letter a few points off the baseline, and only
// about one em along the line, stays with its word. A row pitch still breaks,
// and a table boundary still breaks.
TEST(CPDFTextPageDiacriticAnchorTest, InlineDrift_KeepsShiftedArabicNeighbor) {
  const CharInfo last_char = MakeChar(L'\u0645', 100.0f, 200.0f, 8.0f, 12.0f);
  const wchar_t temp_line[] = {L'\u0645'};
  const std::deque<CharInfo> temp_chars = {last_char};
  const CFX_Matrix display_matrix;

  const auto gate = [&](float dx, float dy, bool table_boundary) {
    const CFX_PointF incoming_pos(dx, dy);
    const CFX_PointF incoming_origin(last_char.origin().x + dx,
                                     last_char.origin().y + dy);
    const cpdf_textpage_diacritic_anchor::ArabicLayoutContext context(
        L'\u0646', nullptr, nullptr, incoming_pos, incoming_origin, &last_char,
        L'\u0645', pdfium::span<const wchar_t>(temp_line), temp_chars,
        display_matrix, table_boundary);
    return cpdf_textpage_diacritic_anchor::
        ShouldSuppressLineBreakForArabicLineBreak(context);
  };

  EXPECT_TRUE(gate(8.0f, 3.0f, false));
  EXPECT_TRUE(gate(-6.0f, 3.0f, false));
  EXPECT_FALSE(gate(8.0f, 14.0f, false));
  EXPECT_FALSE(gate(8.0f, 3.0f, true));
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_SwapsWhenAlefLeftOfLam) {
  // Ligature paint: Alef-Hamza left of Lam, but stream is ل ثم أ.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 40.0f);  // Lam (right)
  AppendChar(char_list, text_buf, L'\u0623', 30.0f);  // Alef Hamza (left)

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0623\u0644", GetText(text_buf));
  EXPECT_EQ(L'\u0623', char_list[0].unicode());
  EXPECT_EQ(L'\u0644', char_list[1].unicode());
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_SwapsMaddaAndHamzaBelowWhenLeft) {
  const CFX_Matrix display_matrix;
  {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    AppendChar(char_list, text_buf, L'\u0644', 40.0f);
    AppendChar(char_list, text_buf, L'\u0622', 30.0f);  // Alef with Madda (left)
    cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
        char_list, text_buf, display_matrix);
    EXPECT_EQ(L"\u0622\u0644", GetText(text_buf));
  }
  {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    AppendChar(char_list, text_buf, L'\u0644', 40.0f);
    AppendChar(char_list, text_buf, L'\u0625', 30.0f);  // Alef Hamza below (left)
    cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
        char_list, text_buf, display_matrix);
    EXPECT_EQ(L"\u0625\u0644", GetText(text_buf));
  }
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_LeavesIlaWhenLamLeftOfAlef) {
  // إلى visual fragment: ل then إ with Lam left of إ — must not swap.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);  // Lam (left)
  AppendChar(char_list, text_buf, L'\u0625', 18.0f);  // Alef Hamza below (right)

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0644\u0625", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_LeavesPlainAlefAlone) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 40.0f);
  AppendChar(char_list, text_buf, L'\u0627', 30.0f);  // Plain Alef even if left

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0644\u0627", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_LeavesAlreadyCorrectOrder) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0623', 10.0f);
  AppendChar(char_list, text_buf, L'\u0644', 18.0f);

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0623\u0644", GetText(text_buf));
}

// LEG-010: a mark anchored to the Lam sits between Lam and Alef-Hamza.
TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_SwapsAcrossMarkOnLam) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 40.0f);
  AppendChar(char_list, text_buf, L'\u0651', 42.0f, 115.0f, 4.0f);  // Lam's
  AppendChar(char_list, text_buf, L'\u0623', 30.0f);

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0623\u0644\u0651", GetText(text_buf));
  EXPECT_EQ(L'\u0623', char_list[0].unicode());
  EXPECT_EQ(L'\u0644', char_list[1].unicode());
  EXPECT_EQ(L'\u0651', char_list[2].unicode());
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_KeepsMarksOfBothLetters) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 40.0f);
  AppendChar(char_list, text_buf, L'\u0651', 42.0f, 115.0f, 4.0f);  // Lam's
  AppendChar(char_list, text_buf, L'\u0623', 30.0f);
  AppendChar(char_list, text_buf, L'\u064E', 32.0f, 115.0f, 4.0f);  // Alef's

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0623\u064E\u0644\u0651", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest,
     LamAlefHamza_LeavesLamMarkAlefWhenLamIsLeft) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);
  AppendChar(char_list, text_buf, L'\u0651', 12.0f, 115.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0625', 30.0f);

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0644\u0651\u0625", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, ShaddaTightlyCenteredBindsToWaw) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0648', 10.0f, 100.0f, 10.0f);  // [10,20]
  AppendChar(char_list, text_buf, L'\u0628', 20.0f, 100.0f, 8.0f);
  // Shadda centre 15, painted after the baa in the stream.
  char_list.push_back(MakeChar(L'\u0651', 14.5f, 98.7f, 1.0f));
  text_buf.AppendChar(L'\u0651');

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());

  EXPECT_EQ(L"\u0648\u0651\u0628", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, ShaddaOffCenterStillRejectsWaw) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0648', 10.0f, 100.0f, 10.0f);  // [10,20]
  AppendChar(char_list, text_buf, L'\u0628', 17.0f, 100.0f, 8.0f);   // [17,25]
  // Shadda centre 19 is over the waw but 4 from its middle (> 0.3 of width).
  char_list.push_back(MakeChar(L'\u0651', 18.0f, 98.7f, 2.0f));
  text_buf.AppendChar(L'\u0651');

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());

  const WideString text = GetText(text_buf);
  ASSERT_EQ(3u, text.GetLength());
  EXPECT_FALSE(text[0] == L'\u0648' && text[1] == L'\u0651');
}

// bct2.pdf page 1 "لأوّل": the shadda sits on the waw, the second lam and the
// hamza-alef share one ligature glyph and arrive in lam, alef order.
TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_ShaddaOverWawThenLigature) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 382.78f, 100.0f, 5.6f);
  AppendChar(char_list, text_buf, L'\u0648', 388.30f, 100.0f, 4.77f);
  char_list.push_back(MakeChar(L'\u0651', 390.60f, 98.7f, 1.95f));
  text_buf.AppendChar(L'\u0651');
  AppendChar(char_list, text_buf, L'\u0644', 393.31f, 100.0f, 5.39f);
  AppendChar(char_list, text_buf, L'\u0623', 393.31f, 100.0f, 5.39f);

  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         display_matrix);
  EXPECT_EQ(L"\u0644\u0648\u0651\u0644\u0623", GetText(text_buf));

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);
  EXPECT_EQ(L"\u0644\u0648\u0651\u0623\u0644", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_FixesAfradVisualPrefix) {
  // X-sorted visual …ف ل أ ا… (Lam left of Alef) still needs swap via
  // trailing plain Alef (ال+أ pattern).
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'.', 0.0f);
  AppendChar(char_list, text_buf, L'\u062F', 8.0f);   // Dal
  AppendChar(char_list, text_buf, L'\u0627', 16.0f);  // Alef
  AppendChar(char_list, text_buf, L'\u0631', 24.0f);  // Reh
  AppendChar(char_list, text_buf, L'\u0641', 32.0f);  // Feh
  AppendChar(char_list, text_buf, L'\u0644', 40.0f);  // Lam
  AppendChar(char_list, text_buf, L'\u0623', 48.0f);  // Alef Hamza
  AppendChar(char_list, text_buf, L'\u0627', 56.0f);  // Plain Alef (ال)

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L".\u062F\u0627\u0631\u0641\u0623\u0644\u0627", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_LeavesAlfWithoutTrailingAlef) {
  // ألف visual …ف ل أ — Lam+أ without trailing ا must not swap.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0641', 0.0f);
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);
  AppendChar(char_list, text_buf, L'\u0623', 18.0f);

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0641\u0644\u0623", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_KeepsFathaWithAlefOnGeometricSwap) {
  // Alef-Hamza painted left of Lam with fatha on the hamza. After the swap the
  // fatha must still follow أ, not drift onto ل.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 40.0f);  // Lam (right)
  AppendChar(char_list, text_buf, L'\u0623', 30.0f);  // Alef Hamza (left)
  AppendChar(char_list, text_buf, L'\u064E', 31.0f, 115.0f, 4.0f);  // Fatha

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0623\u064E\u0644", GetText(text_buf));
  ASSERT_EQ(3u, char_list.size());
  EXPECT_EQ(L'\u0623', char_list[0].unicode());
  EXPECT_EQ(L'\u064E', char_list[1].unicode());
  EXPECT_EQ(L'\u0644', char_list[2].unicode());
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_TrailingAlefSwapKeepsFatha) {
  // ال+أ pattern with fatha on the hamza: visual ل أ َ ا -> أ َ ل ا.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);  // Lam
  AppendChar(char_list, text_buf, L'\u0623', 18.0f);  // Alef Hamza
  AppendChar(char_list, text_buf, L'\u064E', 19.0f, 115.0f, 4.0f);  // Fatha
  AppendChar(char_list, text_buf, L'\u0627', 26.0f);  // Plain Alef

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0623\u064E\u0644\u0627", GetText(text_buf));
  ASSERT_EQ(4u, char_list.size());
  EXPECT_EQ(L'\u064E', char_list[1].unicode());
  EXPECT_EQ(L'\u0644', char_list[2].unicode());
}

TEST(CPDFTextPageDiacriticAnchorTest, LamAlefHamza_IlaWithKasraUnchanged) {
  // إلى with kasra on the hamza: Lam left of إ and no trailing ا -> no swap.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);  // Lam
  AppendChar(char_list, text_buf, L'\u0625', 18.0f);  // Alef Hamza below
  AppendChar(char_list, text_buf, L'\u0650', 19.0f, 115.0f, 4.0f);  // Kasra
  AppendChar(char_list, text_buf, L'\u0649', 26.0f);  // Alef Maksura

  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0644\u0625\u0650\u0649", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, LamPlainAlefTie_SwapsToAlefFirst) {
  // Lam and plain Alef painted over the same box: one ligature glyph whose
  // stream order is logical (ل ا); visual order must be ا ل.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);  // Lam
  AppendChar(char_list, text_buf, L'\u0627', 10.0f);  // Plain Alef (tied)

  cpdf_textpage_diacritic_anchor::NormalizeLamPlainAlefLigatureOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0627\u0644", GetText(text_buf));
  ASSERT_EQ(2u, char_list.size());
  EXPECT_EQ(L'\u0627', char_list[0].unicode());
  EXPECT_EQ(L'\u0644', char_list[1].unicode());
}

TEST(CPDFTextPageDiacriticAnchorTest, LamPlainAlefTie_KeepsFathaWithAlef) {
  // ل ا َ over the same box: the fatha belongs to the Alef and must stay on
  // it after the swap, so the result is ا َ ل.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);  // Lam
  AppendChar(char_list, text_buf, L'\u0627', 10.0f);  // Plain Alef (tied)
  AppendChar(char_list, text_buf, L'\u064E', 11.0f, 115.0f, 4.0f);  // Fatha

  cpdf_textpage_diacritic_anchor::NormalizeLamPlainAlefLigatureOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0627\u064E\u0644", GetText(text_buf));
  ASSERT_EQ(3u, char_list.size());
  EXPECT_EQ(L'\u0627', char_list[0].unicode());
  EXPECT_EQ(L'\u064E', char_list[1].unicode());
  EXPECT_EQ(L'\u0644', char_list[2].unicode());
}

TEST(CPDFTextPageDiacriticAnchorTest, LamPlainAlefTie_SwapsWordFinalPair) {
  // ب ل ا with the ل ا tie at the end of the stream word: still reordered,
  // since the tie is a logical ل ا ligature (e.g. ولا).
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0628', 0.0f);   // Beh
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);  // Lam
  AppendChar(char_list, text_buf, L'\u0627', 10.0f);  // Plain Alef (tied)

  cpdf_textpage_diacritic_anchor::NormalizeLamPlainAlefLigatureOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0628\u0627\u0644", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, LamPlainAlefTie_LeavesDistinctBoxesAlone) {
  // Lam and Alef at different X positions are separate glyphs; no swap.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);  // Lam
  AppendChar(char_list, text_buf, L'\u0627', 18.0f);  // Plain Alef

  cpdf_textpage_diacritic_anchor::NormalizeLamPlainAlefLigatureOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0644\u0627", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, LamPlainAlefTie_LeavesArticleOrderAlone) {
  // ا ل (article order) with tied boxes is already visual; only ل ا is
  // reordered.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0627', 10.0f);  // Plain Alef
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);  // Lam (tied)

  cpdf_textpage_diacritic_anchor::NormalizeLamPlainAlefLigatureOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0627\u0644", GetText(text_buf));
}

// LEG-051: logical ligature scalars that share one box must be stored in
// visual order so the RTL emit restores logical order, and neither scalar
// is dropped.
TEST(CPDFTextPageDiacriticAnchorTest, TiedArabicDigraph_ReversesLamMeem) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);  // Lam
  AppendChar(char_list, text_buf, L'\u0645', 10.0f);  // Meem (tied)

  cpdf_textpage_diacritic_anchor::NormalizeTiedArabicDigraphOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0645\u0644", GetText(text_buf));
  const pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  const auto plan = cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
      text, char_list, /*rtl_context=*/true);
  WideString emitted;
  for (const auto& step : plan) {
    emitted += text[step.index];
  }
  EXPECT_EQ(L"\u0644\u0645", emitted);
}

TEST(CPDFTextPageDiacriticAnchorTest, TiedArabicDigraph_KeepsTrailingYehNoon) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u064A', 10.0f);  // Yeh
  AppendChar(char_list, text_buf, L'\u0646', 10.0f);  // Noon (tied)

  cpdf_textpage_diacritic_anchor::NormalizeTiedArabicDigraphOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0646\u064A", GetText(text_buf));
  ASSERT_EQ(2u, char_list.size());
  EXPECT_EQ(L'\u0646', char_list[0].unicode());
  EXPECT_EQ(L'\u064A', char_list[1].unicode());
}

TEST(CPDFTextPageDiacriticAnchorTest, TiedArabicDigraph_LeavesDistinctBoxes) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);
  AppendChar(char_list, text_buf, L'\u0645', 22.0f);

  cpdf_textpage_diacritic_anchor::NormalizeTiedArabicDigraphOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0644\u0645", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, TiedArabicDigraph_LeavesAlefLamVisualOrder) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0627', 10.0f);
  AppendChar(char_list, text_buf, L'\u0644', 10.0f);

  cpdf_textpage_diacritic_anchor::NormalizeTiedArabicDigraphOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0627\u0644", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, TiedArabicDigraph_LeavesVisualJeemMeem) {
  // Sultan CID 0x97 stores meem-jeem in visual order. The RTL emit reverses
  // it; swapping here would emit جملة instead of مجلة.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u062C', 10.0f, 100.0f, 10.0f, 151);
  AppendChar(char_list, text_buf, L'\u0645', 10.0f, 100.0f, 10.0f, 151);

  cpdf_textpage_diacritic_anchor::NormalizeTiedArabicDigraphOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u062C\u0645", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, TiedArabicDigraph_LeavesDistinctCharCodes) {
  // Overlapping boxes from two glyphs (مجلة) are not one ligature expansion.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_Matrix display_matrix;
  AppendChar(char_list, text_buf, L'\u0645', 10.0f, 100.0f, 10.0f, 11);
  AppendChar(char_list, text_buf, L'\u062C', 10.0f, 100.0f, 10.0f, 22);

  cpdf_textpage_diacritic_anchor::NormalizeTiedArabicDigraphOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0645\u062C", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, TiedArabicDigraph_LeavesDistinctOrigins) {
  // Same ink box, but two pen positions: not one ligature expansion.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const CFX_FloatRect box(10.0f, 100.0f, 20.0f, 112.0f);
  const CFX_Matrix display_matrix;
  char_list.push_back(CharInfo(CPDF_TextPage::CharType::kNormal, 7, L'\u0644',
                               CFX_PointF(10.0f, 100.0f), box, display_matrix,
                               nullptr));
  text_buf.AppendChar(L'\u0644');
  char_list.push_back(CharInfo(CPDF_TextPage::CharType::kNormal, 7, L'\u0645',
                               CFX_PointF(16.0f, 100.0f), box, display_matrix,
                               nullptr));
  text_buf.AppendChar(L'\u0645');

  cpdf_textpage_diacritic_anchor::NormalizeTiedArabicDigraphOrderOnLine(
      char_list, text_buf, display_matrix);

  EXPECT_EQ(L"\u0644\u0645", GetText(text_buf));
}

TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_NormalizesLeadingOrphanOntoFragment) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0642', 50.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 55.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'2', 60.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'0', 68.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'1', 76.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'6', 84.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 92.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0628', 100.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'2', 200.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'0', 208.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'1', 216.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'6', 224.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 232.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0639', 300.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0644', 400.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0639', 392.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u062A', 384.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0645', 376.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0644', 368.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0627', 360.0f, 112.0f, 8.0f);

  cpdf_textpage_diacritic_anchor::NormalizeRtlWrapWordFragmentOnLine(char_list,
                                                                     text_buf);

  // Qaf merges onto the front of the fragment (stream order is visual) and
  // the word is spliced before the year nearest the orphan, with one space
  // separating it from the year.
  EXPECT_EQ(L"\u0642\u0644\u0639\u062A\u0645\u0644\u0627 2016 \u0628"
            L"2016 \u0639",
            GetText(text_buf));
  ASSERT_EQ(20u, char_list.size());
}

TEST(CPDFTextPageDiacriticAnchorTest,
     RtlWrap_NormalizesTrailingOrphanBeforeFragment) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0628', 10.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0639', 18.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u062F', 26.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 34.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'2', 40.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'0', 48.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'1', 56.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'6', 64.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 72.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0642', 80.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 88.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0644', 400.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0639', 392.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u062A', 384.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0645', 376.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0644', 368.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0627', 360.0f, 112.0f, 8.0f);

  cpdf_textpage_diacritic_anchor::NormalizeRtlWrapWordFragmentOnLine(char_list,
                                                                     text_buf);

  // Qaf merges onto the front of the fragment and the word is spliced before
  // the year nearest the orphan, with one space separating it from the year.
  EXPECT_EQ(L"\u0628\u0639\u062F \u0642\u0644\u0639\u062A\u0645\u0644\u0627 2016 ",
            GetText(text_buf));
  ASSERT_EQ(17u, char_list.size());
}

TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_EmitsMovedWordAfterYear) {
  // Line 8 shape: leading orphan qaf, a year, then the split word at the end of
  // the stream. In emitted (reading) order the whole word must follow the year.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0642', 50.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 55.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'2', 60.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'0', 68.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'1', 76.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'6', 84.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 92.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0644', 400.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0639', 392.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u062A', 384.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0645', 376.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0644', 368.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0627', 360.0f, 112.0f, 8.0f);

  cpdf_textpage_diacritic_anchor::NormalizeRtlWrapWordFragmentOnLine(char_list,
                                                                     text_buf);

  const pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  std::vector<size_t> emit_order;
  cpdf_textpage_diacritic_anchor::AppendIndexAwareRtlEmitOrder(
      text, char_list, 0, text.size(), emit_order);
  WideString logical;
  for (size_t idx : emit_order) {
    logical += text[idx];
  }
  // The digit run is reversed here because this helper does not apply the
  // digit-cluster LTR rule that CPDF_TextPage uses. The assertion is on the
  // word order: the whole word follows the year.
  EXPECT_EQ(L" 6102 \u0627\u0644\u0645\u062A\u0639\u0644\u0642", logical);
}

TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_KeepsSameRowSuffixWithoutOrphan) {
  // Same-row suffix with no orphan consonant at line start or before it. There
  // is nothing to merge, so the line must stay as it is.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'2', 60.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'0', 68.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'1', 76.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'6', 84.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 92.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0628', 100.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'2', 200.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'0', 208.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'1', 216.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'6', 224.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 232.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0639', 300.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0644', 400.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0639', 392.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u062A', 384.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0645', 376.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0644', 368.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0627', 360.0f, 100.0f, 8.0f);

  const WideString before = GetText(text_buf);
  cpdf_textpage_diacritic_anchor::NormalizeRtlWrapWordFragmentOnLine(char_list,
                                                                     text_buf);

  EXPECT_EQ(before, GetText(text_buf));
  ASSERT_EQ(18u, char_list.size());
}

// LEG-023: an isolated single consonant on the same row as the trailing word
// (e.g. "الموافق : 24 مارس 1996 م" in visual order) is not a wrapped-word
// orphan and must stay untouched.
TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_SkipsOrphanOnSameRowAsFragment) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  // Visual: "م 1996 مارس 24 : قفاوملا" all at y = 100.
  const std::wstring line =
      L"\u0645 1996 \u0633\u0631\u0627\u0645 24 : "
      L"\u0642\u0641\u0627\u0648\u0645\u0644\u0627";
  float x = 50.0f;
  for (wchar_t ch : line) {
    AppendChar(char_list, text_buf, ch, x, 100.0f, ch == L' ' ? 4.0f : 8.0f);
    x += 10.0f;
  }

  const WideString before = GetText(text_buf);
  cpdf_textpage_diacritic_anchor::NormalizeRtlWrapWordFragmentOnLine(char_list,
                                                                     text_buf);

  EXPECT_EQ(before, GetText(text_buf));
  EXPECT_EQ(char_list.size(), text_buf.GetLength());
}

// LEG-023 / LEG-022: moving a wrapped fragment preserves text_buf/char_list
// 1:1 parity including sentinel entries whose text_buf code differs from
// CharInfo::unicode() (e.g. U+FFFE hyphen marker).
TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_PreservesSentinelTextParity) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0642', 50.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L' ', 55.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'2', 60.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'0', 68.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'1', 76.0f, 100.0f, 8.0f);
  AppendChar(char_list, text_buf, L'6', 84.0f, 100.0f, 8.0f);
  // Sentinel: CharInfo::unicode() is '-' while text_buf holds U+FFFE.
  CharInfo hyphen = MakeChar(L'-', 90.0f, 100.0f, 4.0f, 12.0f);
  hyphen.set_char_type(CPDF_TextPage::CharType::kHyphen);
  char_list.push_back(hyphen);
  text_buf.AppendChar(0xFFFE);
  AppendChar(char_list, text_buf, L' ', 96.0f, 100.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u0644', 400.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u0639', 392.0f, 112.0f, 8.0f);
  AppendChar(char_list, text_buf, L'\u062A', 384.0f, 112.0f, 8.0f);

  cpdf_textpage_diacritic_anchor::NormalizeRtlWrapWordFragmentOnLine(char_list,
                                                                     text_buf);

  EXPECT_EQ(char_list.size(), text_buf.GetLength());
  const WideString out = GetText(text_buf);
  const std::optional<size_t> pos = out.Find(static_cast<wchar_t>(0xFFFE));
  ASSERT_TRUE(pos.has_value());
  EXPECT_EQ(CPDF_TextPage::CharType::kHyphen, char_list[*pos].char_type());
  EXPECT_EQ(L'-', char_list[*pos].unicode());
}

TEST(CPDFTextPageDiacriticAnchorTest, RtlWrap_RejectsAfterPunctuation) {
  const CharInfo last_char =
      MakeChar(L'\u0642', 100.0f, 200.0f, 8.0f, 12.0f);
  const CFX_PointF incoming_pos(0.0f, 12.0f);
  const CFX_PointF incoming_origin(400.0f, 212.0f);
  const CFX_Matrix display_matrix;
  const wchar_t temp_line[] = {L'\u060C', L'\u0642'};
  const CharInfo temp_chars[] = {MakeChar(L'\u060C', 0, 0, 1, 1), last_char};
  const std::deque<CharInfo> temp_char_deque(temp_chars, temp_chars + 2);

  EXPECT_FALSE(cpdf_textpage_diacritic_anchor::ShouldSuppressLineBreakForArabicRtlWrap(   
      cpdf_textpage_diacritic_anchor::ArabicLayoutContext(
        L'\u0627', nullptr, nullptr, incoming_pos, incoming_origin, &last_char,
        L'\u0642', pdfium::span<const wchar_t>(temp_line), temp_char_deque,
        display_matrix)));
}

// ---------------------------------------------------------------------------
// BuildLineEmitPlan (LEG-001: marks must follow their base in RTL emission).
// ---------------------------------------------------------------------------

namespace {

bool IsTestArabicMark(wchar_t ch) {
  return (ch >= 0x064B && ch <= 0x0652) || ch == 0x0670;
}

// Builds a visual-LTR line from a logical RTL string: clusters (base + marks)
// are reversed, marks stay right after their base and are flagged kPiece.
void BuildVisualLineFromLogical(const std::wstring& logical,
                                std::deque<CharInfo>& char_list,
                                WideTextBuffer& text_buf) {
  std::vector<std::wstring> clusters;
  for (wchar_t ch : logical) {
    if (IsTestArabicMark(ch) && !clusters.empty()) {
      clusters.back().push_back(ch);
    } else {
      clusters.push_back(std::wstring(1, ch));
    }
  }
  float x = 0.0f;
  for (auto it = clusters.rbegin(); it != clusters.rend(); ++it) {
    for (size_t i = 0; i < it->size(); ++i) {
      char_list.push_back(MakeChar((*it)[i], x, i == 0 ? 100.0f : 115.0f,
                                   i == 0 ? 10.0f : 4.0f));
      if (i > 0) {
        char_list.back().set_char_type(CPDF_TextPage::CharType::kPiece);
      }
      text_buf.AppendChar((*it)[i]);
    }
    x += 12.0f;
  }
}

void AppendPiece(std::deque<CharInfo>& char_list,
                 WideTextBuffer& text_buf,
                 wchar_t ch) {
  char_list.push_back(MakeChar(ch, 0.0f, 115.0f, 4.0f));
  char_list.back().set_char_type(CPDF_TextPage::CharType::kPiece);
  text_buf.AppendChar(ch);
}

std::wstring PlanToString(const WideTextBuffer& text_buf,
                          const std::vector<cpdf_textpage_diacritic_anchor::EmitStep>& plan) {
  const pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  std::wstring out;
  for (const auto& step : plan) {
    out.push_back(text[step.index]);
  }
  return out;
}

std::wstring PlanLogical(const std::deque<CharInfo>& char_list,
                         const WideTextBuffer& text_buf,
                         bool rtl_context) {
  return PlanToString(
      text_buf, cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
                    text_buf.GetWideSpan(), char_list, rtl_context));
}

// Copy of the raw-string segmentation (pre-LEG-001, plus the LEG-008 neutral
// look-ahead), as the reference for lines without marks.
std::vector<cpdf_textpage_diacritic_anchor::EmitStep> ReferencePlan(
    pdfium::span<const wchar_t> text,
    const std::deque<CharInfo>& char_list,
    bool rtl_context) {
  using cpdf_textpage_diacritic_anchor::EmitStep;
  std::vector<EmitStep> plan;
  const size_t limit = std::min(text.size(), char_list.size());
  WideString str;
  for (wchar_t ch : text) {
    str += ch;
  }
  CFX_BidiString bidi(str);
  if (rtl_context) {
    bidi.SetOverallDirectionRight();
  }
  const CFX_BidiChar::Direction overall = bidi.OverallDirection();
  CFX_BidiChar::Direction current = overall;
  std::vector<size_t> emit_order;
  std::vector<CFX_BidiChar::Segment> all_segments;
  for (const CFX_BidiChar::Segment& segment : bidi) {
    all_segments.push_back(segment);
  }
  for (size_t segment_index = 0; segment_index < all_segments.size();
       ++segment_index) {
    const CFX_BidiChar::Segment& segment = all_segments[segment_index];
    if (segment.start < 0 || segment.count <= 0) {
      continue;
    }
    const size_t start = static_cast<size_t>(segment.start);
    const size_t count = static_cast<size_t>(segment.count);
    if (start + count > limit) {
      continue;
    }
    if (cpdf_textpage_bidi_order::IsAtomicDigitCluster(text, start,
                                                       start + count)) {
      for (size_t i = start; i < start + count; ++i) {
        plan.push_back({i, false});
      }
      continue;
    }
    // LEG-008: neutral run between LTR and RTL in an RTL line is RTL.
    const bool neutral_between_ltr_and_rtl =
        segment.direction == CFX_BidiChar::Direction::kNeutral &&
        current == CFX_BidiChar::Direction::kLeft &&
        overall == CFX_BidiChar::Direction::kRight &&
        segment_index + 1 < all_segments.size() &&
        all_segments[segment_index + 1].direction ==
            CFX_BidiChar::Direction::kRight;
    const bool rtl_segment =
        segment.direction == CFX_BidiChar::Direction::kRight ||
        (segment.direction == CFX_BidiChar::Direction::kNeutral &&
         current == CFX_BidiChar::Direction::kRight) ||
        neutral_between_ltr_and_rtl;
    if (rtl_segment) {
      current = CFX_BidiChar::Direction::kRight;
      emit_order.clear();
      cpdf_textpage_diacritic_anchor::AppendIndexAwareRtlEmitOrder(
          text, char_list, start, count, emit_order);
      for (size_t idx : emit_order) {
        plan.push_back({idx, true});
      }
      continue;
    }
    if (segment.direction != CFX_BidiChar::Direction::kLeftWeak) {
      current = CFX_BidiChar::Direction::kLeft;
    }
    for (size_t i = start; i < start + count; ++i) {
      plan.push_back({i, false});
    }
  }
  return plan;
}

bool SamePlan(const std::vector<cpdf_textpage_diacritic_anchor::EmitStep>& a,
              const std::vector<cpdf_textpage_diacritic_anchor::EmitStep>& b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i].index != b[i].index || a[i].rtl != b[i].rtl) {
      return false;
    }
  }
  return true;
}

}  // namespace

TEST(CPDFTextPageEmitPlanTest, RawBidiSegmentsSplitBaseFromMark) {
  // Documents the root cause: the NSM shadda forms its own BiDi segment.
  const WideString raw = L"\u0646\u0651\u0627";
  int segments = 0;
  CFX_BidiString bidi(raw);
  for (const CFX_BidiChar::Segment& segment : bidi) {
    if (segment.count > 0) {
      ++segments;
    }
  }
  EXPECT_EQ(3, segments);
}

TEST(CPDFTextPageEmitPlanTest, ShaddaFollowsBase_InnaWord) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  BuildVisualLineFromLogical(L"\u0625\u0646\u0651", char_list, text_buf);
  EXPECT_EQ(L"\u0646\u0651\u0625", std::wstring(GetText(text_buf).c_str()));
  EXPECT_EQ(L"\u0625\u0646\u0651", PlanLogical(char_list, text_buf, true));
}

TEST(CPDFTextPageEmitPlanTest, ShaddaFollowsBase_Bct001Words) {
  const wchar_t* const kWords[] = {
      L"\u0627\u0644\u0645\u0624\u0631\u0651\u062E",              // المؤرّخ
      L"\u0627\u0644\u0645\u062A\u0639\u0644\u0651\u0642",        // المتعلّق
      L"\u063A\u0631\u0651\u0629",                                // غرّة
      L"\u0628\u0645\u0624\u0634\u0651\u0631",                    // بمؤشّر
      L"\u0642\u0631\u0651\u0631",                                // قرّر
      L"\u0627\u0644\u0646\u0651\u0638\u0631",                    // النّظر
      L"\u0648\u064A\u062A\u0651\u0645",                          // ويتّم
      L"\u0627\u0644\u0639\u0628\u0651\u0627\u0633\u064A",        // العبّاسي
  };
  for (const wchar_t* word : kWords) {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    BuildVisualLineFromLogical(word, char_list, text_buf);
    EXPECT_EQ(std::wstring(word), PlanLogical(char_list, text_buf, true));
  }
}

TEST(CPDFTextPageEmitPlanTest, ConsecutiveMarkedBasesAndMultiWordLine) {
  const std::wstring logical =
      L"\u0627\u0645\u0651\u0646\u0651\u0627 "
      L"\u0642\u0631\u0651\u0631 \u0628\u0651\u0627";
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  BuildVisualLineFromLogical(logical, char_list, text_buf);
  EXPECT_EQ(logical, PlanLogical(char_list, text_buf, true));
}

TEST(CPDFTextPageEmitPlanTest, StackedMarksKeepOrderAfterAnchoring) {
  // Alef | Baa with shadda then fatha stacked above; anchoring binds both.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0627', 80.0f);
  AppendChar(char_list, text_buf, L'\u0628', 100.0f);
  AppendChar(char_list, text_buf, L'\u0651', 102.0f, 115.0f, 4.0f);
  AppendChar(char_list, text_buf, L'\u064E', 103.0f, 120.0f, 4.0f);
  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(char_list, text_buf,
                                                         CFX_Matrix());
  EXPECT_EQ(L"\u0628\u0651\u064E\u0627", PlanLogical(char_list, text_buf, true));
}

TEST(CPDFTextPageEmitPlanTest, MarkedBaseBeforeSpaceAndDigit) {
  {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    AppendChar(char_list, text_buf, L'\u0628', 0.0f);
    AppendPiece(char_list, text_buf, L'\u0651');
    AppendChar(char_list, text_buf, L' ', 20.0f);
    EXPECT_EQ(L" \u0628\u0651", PlanLogical(char_list, text_buf, true));
  }
  {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    AppendChar(char_list, text_buf, L'\u0628', 0.0f);
    AppendPiece(char_list, text_buf, L'\u0651');
    AppendChar(char_list, text_buf, L'1', 20.0f);
    EXPECT_EQ(L"1\u0628\u0651", PlanLogical(char_list, text_buf, true));
  }
}

TEST(CPDFTextPageEmitPlanTest, DigitClusterStaysAtomicBesideMarkedWord) {
  const std::wstring word = L"\u0627\u0644\u0645\u0624\u0631\u0651\u062E";
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  for (wchar_t ch : std::wstring(L"2016 ")) {
    AppendChar(char_list, text_buf, ch, 0.0f);
  }
  std::deque<CharInfo> word_chars;
  WideTextBuffer word_buf;
  BuildVisualLineFromLogical(word, word_chars, word_buf);
  const pdfium::span<const wchar_t> word_span = word_buf.GetWideSpan();
  for (size_t i = 0; i < word_chars.size(); ++i) {
    char_list.push_back(word_chars[i]);
    text_buf.AppendChar(word_span[i]);
  }
  EXPECT_EQ(word + L" 2016", PlanLogical(char_list, text_buf, true));
}

TEST(CPDFTextPageEmitPlanTest, LamAlefHamzaWithMarkKeepsMarkOnHamza) {
  // Visual (after Lam-Alef normalization): أ َ ل ا -> logical ا ل أ َ.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'\u0623', 0.0f);
  AppendPiece(char_list, text_buf, L'\u064E');
  AppendChar(char_list, text_buf, L'\u0644', 20.0f);
  AppendChar(char_list, text_buf, L'\u0627', 30.0f);
  EXPECT_EQ(L"\u0627\u0644\u0623\u064E", PlanLogical(char_list, text_buf, true));
}

TEST(CPDFTextPageEmitPlanTest, OrphanMarksMatchReferenceSegmentation) {
  const std::wstring lines[] = {
      L"\u0651\u0628",           // leading orphan
      L"\u0628 \u0651",          // orphan after space
      L"\u0628\u0651\u064E",     // trailing marks, unanchored (kNormal)
  };
  for (const std::wstring& line : lines) {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    float x = 0.0f;
    for (wchar_t ch : line) {
      AppendChar(char_list, text_buf, ch, x);
      x += 12.0f;
    }
    for (bool rtl : {false, true}) {
      EXPECT_TRUE(SamePlan(ReferencePlan(text_buf.GetWideSpan(), char_list, rtl),
                           cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
                               text_buf.GetWideSpan(), char_list, rtl)));
    }
  }
}

TEST(CPDFTextPageEmitPlanTest, OutOfSyncBuffersFallBackToRawSegmentation) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendChar(char_list, text_buf, L'a', 0.0f);
  AppendChar(char_list, text_buf, L'b', 12.0f);
  text_buf.AppendChar(L'c');  // text longer than char_list
  const auto plan = cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
      text_buf.GetWideSpan(), char_list, false);
  ASSERT_EQ(2u, plan.size());
  EXPECT_EQ(0u, plan[0].index);
  EXPECT_EQ(1u, plan[1].index);
  EXPECT_FALSE(plan[0].rtl);
  EXPECT_FALSE(plan[1].rtl);
}

TEST(CPDFTextPageEmitPlanTest, EmptyLineYieldsEmptyPlan) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  EXPECT_TRUE(cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
                  text_buf.GetWideSpan(), char_list, true)
                  .empty());
}

TEST(CPDFTextPageEmitPlanTest, MarkFreeLinesMatchReferenceSegmentation) {
  const std::wstring lines[] = {
      L"abc",
      L"2016",
      L"35/2016",
      L"abc \u0627\u0628\u062C 12",
      L"\u0627\u0644 \u0628\u0627 2016",
      L"\u0644\u0627 \u0623\u0644",
      L"\u060C\u0642\u0631 (12) \u0628",
      L"\u0627\u0644\u0645\u0624\u0631\u062E \u0642\u0631\u0631",
  };
  for (const std::wstring& line : lines) {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    float x = 0.0f;
    for (wchar_t ch : line) {
      AppendChar(char_list, text_buf, ch, x);
      x += 12.0f;
    }
    for (bool rtl : {false, true}) {
      EXPECT_TRUE(SamePlan(ReferencePlan(text_buf.GetWideSpan(), char_list, rtl),
                           cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
                               text_buf.GetWideSpan(), char_list, rtl)))
          << "rtl=" << rtl;
    }
  }
}
TEST(CPDFTextPageEmitPlanTest, TrailingCsPunctuationStaysAfterDigitCluster) {
  // Visual: punctuation left of the digits (RTL trailing punctuation). Without
  // the BiDi probe fix the CS char fuses with the digits and is emitted first.
  const struct {
    wchar_t punct;
    const wchar_t* digits;
  } kCases[] = {{L'\u060C', L"2020"}, {L'.', L"1991"}, {L',', L"2018"}};
  for (const auto& test_case : kCases) {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    float x = 0.0f;
    AppendChar(char_list, text_buf, test_case.punct, x);
    for (const wchar_t* d = test_case.digits; *d; ++d) {
      x += 12.0f;
      AppendChar(char_list, text_buf, *d, x);
    }
    EXPECT_EQ(std::wstring(test_case.digits) + test_case.punct,
              PlanLogical(char_list, text_buf, true));
  }
}

TEST(CPDFTextPageEmitPlanTest, CsPunctuationBetweenDigitsStaysInNumber) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  float x = 0.0f;
  for (wchar_t ch : std::wstring(L"35/2016")) {
    AppendChar(char_list, text_buf, ch, x);
    x += 12.0f;
  }
  EXPECT_EQ(L"35/2016", PlanLogical(char_list, text_buf, true));
}

namespace {

// Lays `visual` out left to right, 12 units per glyph.
void AppendVisualLine(const std::wstring& visual,
                      std::deque<CharInfo>& char_list,
                      WideTextBuffer& text_buf) {
  float x = 0.0f;
  for (wchar_t ch : visual) {
    AppendChar(char_list, text_buf, ch, x);
    x += 12.0f;
  }
}

std::vector<cpdf_textpage_diacritic_anchor::EmitStep> PlanVisual(
    const std::wstring& visual,
    bool rtl_context,
    std::deque<CharInfo>& char_list,
    WideTextBuffer& text_buf) {
  AppendVisualLine(visual, char_list, text_buf);
  return cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
      text_buf.GetWideSpan(), char_list, rtl_context);
}

// Final extracted text: RTL steps are mirrored like AddCharInfoByRLDirection.
std::wstring MirroredText(
    const WideTextBuffer& text_buf,
    const std::vector<cpdf_textpage_diacritic_anchor::EmitStep>& plan) {
  const pdfium::span<const wchar_t> text = text_buf.GetWideSpan();
  std::wstring out;
  for (const auto& step : plan) {
    const wchar_t ch = text[step.index];
    out.push_back(step.rtl ? pdfium::unicode::GetMirrorChar(ch) : ch);
  }
  return out;
}

}  // namespace

// LEG-008 (bct2.pdf page 3): the neutral run after an LTR acronym inside an
// RTL line used to inherit LTR and stay unmirrored: "(SED (".
TEST(CPDFTextPageEmitPlanTest, NeutralBetweenLtrAndRtlIsReversedAndMirrored) {
  // Visual left to right: ب, space, "(", SED, ")", space, ا.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan =
      PlanVisual(L"\u0628 (SED) \u0627", true, char_list, text_buf);
  EXPECT_EQ(L"\u0627 (SED) \u0628", MirroredText(text_buf, plan));
  // The run after SED (visual indices 1-2) is emitted as RTL.
  for (const auto& step : plan) {
    if (step.index == 1 || step.index == 2) {
      EXPECT_TRUE(step.rtl) << step.index;
    }
    if (step.index >= 3 && step.index <= 5) {
      EXPECT_FALSE(step.rtl) << step.index;
    }
  }
}

TEST(CPDFTextPageEmitPlanTest, BracketAfterLtrWithoutSpaceIsMirrored) {
  // Visual: ب, "(", SED, ")", space (the third (SED) line of bct2.pdf).
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan = PlanVisual(L"\u0628(SED) ", true, char_list, text_buf);
  EXPECT_EQ(L" (SED)\u0628", MirroredText(text_buf, plan));
}

TEST(CPDFTextPageEmitPlanTest, NeutralBetweenTwoLtrSegmentsStaysForward) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan = PlanVisual(L"abc (x) def", true, char_list, text_buf);
  for (const auto& step : plan) {
    EXPECT_FALSE(step.rtl) << step.index;
  }
}

TEST(CPDFTextPageEmitPlanTest, NeutralBetweenTwoRtlSegmentsStaysRtl) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan = PlanVisual(L"\u0628 \u0627", true, char_list, text_buf);
  ASSERT_EQ(3u, plan.size());
  for (const auto& step : plan) {
    EXPECT_TRUE(step.rtl) << step.index;
  }
}

TEST(CPDFTextPageEmitPlanTest, NeutralAtLineEndAfterLtrStaysForward) {
  // Visual: "(" and space left of SED with nothing further left: there is no
  // following RTL segment, so the old inheritance still applies.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan = PlanVisual(L"( SED \u0627", true, char_list, text_buf);
  EXPECT_EQ(L"\u0627 SED( ", MirroredText(text_buf, plan));
}

TEST(CPDFTextPageEmitPlanTest, NeutralBetweenLtrAndRtlLeavesLtrLinesAlone) {
  // Without an RTL context and without Arabic before the neutral run the
  // line has no RTL overall direction, so nothing is reversed.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan = PlanVisual(L"SED (abc)", false, char_list, text_buf);
  for (const auto& step : plan) {
    EXPECT_FALSE(step.rtl) << step.index;
  }
}

// LEG-012: a preserved hyphen is neutral, so a Latin line stays LTR when the
// page has no strong RTL character; tatweel (AL) in the same place made the
// builder reverse the line.
TEST(CPDFTextPageEmitPlanTest, HyphenatedLatinLineStaysLtrWithoutRtlContext) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan = PlanVisual(L"-hello-", false, char_list, text_buf);
  ASSERT_EQ(7u, plan.size());
  for (size_t i = 0; i < plan.size(); ++i) {
    EXPECT_FALSE(plan[i].rtl) << i;
    EXPECT_EQ(i, plan[i].index);
  }
}

TEST(CPDFTextPageEmitPlanTest, TatweelInsideLatinLineIsStrongRtl) {
  // The wrong U+0640 for "-" is what flipped the page: with the RTL context
  // it reverses the Latin line, which is the symptom LEG-012 removes.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan =
      PlanVisual(L"\u0640hello\u0640", true, char_list, text_buf);
  EXPECT_EQ(L"\u0640hello\u0640", MirroredText(text_buf, plan));
  bool any_rtl = false;
  for (const auto& step : plan) {
    any_rtl |= step.rtl;
  }
  EXPECT_TRUE(any_rtl);
}

// Lays glyphs at explicit left edges so a cell gutter can exceed the median gap.
void AppendAt(std::deque<CharInfo>& char_list,
              WideTextBuffer& text_buf,
              const std::wstring& chars,
              const std::vector<float>& xs) {
  ASSERT_EQ(chars.size(), xs.size());
  for (size_t i = 0; i < chars.size(); ++i) {
    AppendChar(char_list, text_buf, chars[i], xs[i]);
  }
}

TEST(CPDFTextPageEmitPlanTest, CellGapIsolatesParenthesesFromArabic) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  // Three Arabic letters on a 12-unit pitch, then "(S.N.)" after a cell gutter.
  AppendAt(char_list, text_buf, L"\u0627\u0628\u062c(S.N.)",
           {0.f, 12.f, 24.f, 200.f, 212.f, 224.f, 236.f, 248.f, 260.f});
  const auto plan = cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
      text_buf.GetWideSpan(), char_list, true);
  ASSERT_EQ(9u, plan.size());
  // The line is RTL, so the right-hand isolate "(S.N.)" is emitted first and
  // stays left to right. The Arabic isolate is reversed on its own.
  EXPECT_EQ((std::vector<size_t>{3, 4, 5, 6, 7, 8, 2, 1, 0}),
            [&plan] {
              std::vector<size_t> indexes;
              for (const auto& step : plan) {
                indexes.push_back(step.index);
              }
              return indexes;
            }());
  for (const auto& step : plan) {
    EXPECT_EQ(step.index < 3, step.rtl) << step.index;
  }
}

TEST(CPDFTextPageEmitPlanTest, DigitRunGapDoesNotSplitColumnNumbers) {
  const std::wstring chars = L"24 25 26 27 28 29";
  std::vector<float> tight;
  tight.reserve(chars.size());
  for (size_t i = 0; i < chars.size(); ++i) {
    tight.push_back(static_cast<float>(i) * 8.f);
  }
  // '7' is index 10 (left 80, center 85). Shift the following glyphs so the
  // center gap to the '2' of 28 is 66, above both the 40pt floor and 3x the
  // median of the 8/16pt digit gaps. That gap must not start an isolate.
  std::vector<float> gapped = tight;
  for (size_t i = 11; i < gapped.size(); ++i) {
    gapped[i] += 50.f;
  }

  std::deque<CharInfo> tight_chars;
  WideTextBuffer tight_text;
  AppendAt(tight_chars, tight_text, chars, tight);
  std::deque<CharInfo> gapped_chars;
  WideTextBuffer gapped_text;
  AppendAt(gapped_chars, gapped_text, chars, gapped);

  const auto tight_plan = cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
      tight_text.GetWideSpan(), tight_chars, true);
  const auto gapped_plan = cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
      gapped_text.GetWideSpan(), gapped_chars, true);
  ASSERT_EQ(tight_plan.size(), gapped_plan.size());
  for (size_t i = 0; i < tight_plan.size(); ++i) {
    EXPECT_EQ(tight_plan[i].index, gapped_plan[i].index) << i;
    EXPECT_EQ(tight_plan[i].rtl, gapped_plan[i].rtl) << i;
  }
}

TEST(CPDFTextPageEmitPlanTest, ParenthesisCellJustAboveFloorStaysLtr) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  // Last Arabic glyph is at left 24, so its center is 29. Place '(' one point
  // past the absolute floor from that center.
  const float paren_left =
      29.f + cpdf_textpage_diacritic_anchor::kGapIsolateMinAbsolute + 1.f -
      5.f;
  AppendAt(char_list, text_buf, L"\u0627\u0628\u062c(S.N.)",
           {0.f, 12.f, 24.f, paren_left, paren_left + 12.f, paren_left + 24.f,
            paren_left + 36.f, paren_left + 48.f, paren_left + 60.f});
  const auto plan = cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
      text_buf.GetWideSpan(), char_list, true);
  ASSERT_EQ(9u, plan.size());
  EXPECT_EQ((std::vector<size_t>{3, 4, 5, 6, 7, 8, 2, 1, 0}),
            [&plan] {
              std::vector<size_t> indexes;
              for (const auto& step : plan) {
                indexes.push_back(step.index);
              }
              return indexes;
            }());
  for (const auto& step : plan) {
    if (step.index >= 3) {
      EXPECT_FALSE(step.rtl) << step.index;
    }
  }
}

TEST(CPDFTextPageEmitPlanTest, JustifiedGapBelowMedianRatioStaysOneSegment) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  // Centers step by 12, except one justification gap of 28, under 3x the median.
  AppendAt(char_list, text_buf, L"\u0627\u0628\u062c\u062f\u0647\u0648",
           {0.f, 12.f, 24.f, 52.f, 64.f, 76.f});
  const auto plan = cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
      text_buf.GetWideSpan(), char_list, true);
  ASSERT_EQ(6u, plan.size());
  for (size_t i = 0; i < plan.size(); ++i) {
    EXPECT_EQ(5 - i, plan[i].index);
    EXPECT_TRUE(plan[i].rtl);
  }
}

// TC-015-06 (LEG-015C, pages 68-69 of the Kuwait annex). A header cell that
// holds Latin letters and no Arabic letter, "(S.N.)" or "(Bank Name)", is a
// left-to-right run of its own even when the page is RTL. Reversing it as part
// of the page swapped its words and mirrored only one of its two brackets:
// "(.N.S(" and ")Name Bank(".

namespace {

std::vector<size_t> StepIndexes(
    const std::vector<cpdf_textpage_diacritic_anchor::EmitStep>& plan) {
  std::vector<size_t> indexes;
  for (const auto& step : plan) {
    indexes.push_back(step.index);
  }
  return indexes;
}

std::vector<size_t> Range(size_t first, size_t count) {
  std::vector<size_t> indexes;
  for (size_t i = 0; i < count; ++i) {
    indexes.push_back(first + i);
  }
  return indexes;
}

}  // namespace

TEST(CPDFTextPageEmitPlanTest, LatinOnlyCellOnAnRtlPageStaysLeftToRight) {
  for (const std::wstring& cell :
       {std::wstring(L"(S.N.)"), std::wstring(L"(Period)"),
        std::wstring(L"(Bank Name)"), std::wstring(L"(Total Loans)"),
        std::wstring(L"(Loan 12)")}) {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    const auto plan = PlanVisual(cell, true, char_list, text_buf);
    EXPECT_EQ(Range(0, cell.size()), StepIndexes(plan));
    for (const auto& step : plan) {
      EXPECT_FALSE(step.rtl) << step.index;
    }
    EXPECT_EQ(cell, MirroredText(text_buf, plan));
  }
}

TEST(CPDFTextPageEmitPlanTest, LatinSentenceOnAnRtlPageKeepsItsWordOrder) {
  // "Note: The table below must be kept" was emitted last word first.
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const std::wstring sentence = L"Note: The table below must be kept.";
  const auto plan = PlanVisual(sentence, true, char_list, text_buf);
  EXPECT_EQ(sentence, MirroredText(text_buf, plan));
}

TEST(CPDFTextPageEmitPlanTest, LatinCellWithoutRtlContextIsUnchanged) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan = PlanVisual(L"(S.N.)", false, char_list, text_buf);
  EXPECT_EQ(L"(S.N.)", MirroredText(text_buf, plan));
}

// Controls: the isolate keeps the page direction when it has an Arabic letter,
// or when it has no Latin letter at all.
TEST(CPDFTextPageEmitPlanTest, ArabicCellOnAnRtlPageIsStillReversed) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan =
      PlanVisual(L"\u0627\u0628\u062c", true, char_list, text_buf);
  EXPECT_EQ((std::vector<size_t>{2, 1, 0}), StepIndexes(plan));
  for (const auto& step : plan) {
    EXPECT_TRUE(step.rtl) << step.index;
  }
}

TEST(CPDFTextPageEmitPlanTest, LatinNextToArabicInOneCellStaysRtl) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  const auto plan =
      PlanVisual(L"\u0628 (S.N.)", true, char_list, text_buf);
  bool any_rtl = false;
  for (const auto& step : plan) {
    any_rtl |= step.rtl;
  }
  EXPECT_TRUE(any_rtl);
}

// Cells that share one line are isolates: the right cell is read first and each
// Latin cell stays left to right.
TEST(CPDFTextPageEmitPlanTest, TwoLatinCellsOnOneLineReadRightToLeft) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  std::vector<float> xs;
  for (size_t i = 0; i < 8; ++i) {
    xs.push_back(static_cast<float>(i) * 12.f);  // "(Period)"
  }
  for (size_t i = 0; i < 6; ++i) {
    xs.push_back(200.f + static_cast<float>(i) * 12.f);  // "(S.N.)"
  }
  AppendAt(char_list, text_buf, L"(Period)(S.N.)", xs);
  const auto plan = cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
      text_buf.GetWideSpan(), char_list, true);
  std::vector<size_t> expected = Range(8, 6);
  const std::vector<size_t> first = Range(0, 8);
  expected.insert(expected.end(), first.begin(), first.end());
  EXPECT_EQ(expected, StepIndexes(plan));
  for (const auto& step : plan) {
    EXPECT_FALSE(step.rtl) << step.index;
  }
  EXPECT_EQ(L"(S.N.)(Period)", MirroredText(text_buf, plan));
}

TEST(CPDFTextPageEmitPlanTest, ArabicAndLatinCellsKeepTheirOwnDirection) {
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendAt(char_list, text_buf, L"\u0627\u0628\u062c(S.N.)",
           {0.f, 12.f, 24.f, 200.f, 212.f, 224.f, 236.f, 248.f, 260.f});
  const auto plan = cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
      text_buf.GetWideSpan(), char_list, true);
  EXPECT_EQ(L"(S.N.)\u062c\u0628\u0627", MirroredText(text_buf, plan));
}

// LEG-023: slash-separated dates on RTL lines that mix glued and spaced
// slashes ("2003/6 /22", "2009/7/ 15", "1996 /3/24", "1995/3/ 19") must reverse
// all three components consistently instead of fusing two forward.
TEST(CPDFTextPageEmitPlanTest, MixedSpacedGluedDatesReverseAllComponents) {
  const struct {
    const wchar_t* visual;
    const wchar_t* expected;
  } kCases[] = {
      {L"2003/6 /22", L"22/ 6/2003"},
      {L"2009/7/ 15", L"15 /7/2009"},
      {L"1996 /3/24", L"24/3/ 1996"},
      {L"1995/3/ 19", L"19 /3/1995"},
      // Fully spaced dates stay ordered identically.
      {L"2008/ 12 /28", L"28/ 12 /2008"},
      {L"2008/ 4 /2", L"2/ 4 /2008"},
      // Fully glued tokens (circular numbers, fractions, ISO dates) stay
      // atomic and forward.
      {L"35/2016", L"35/2016"},
      {L"2008/7/3", L"2008/7/3"},
      {L"1.5", L"1.5"},
      // LEG-056/057: Eastern Arabic-Indic glued dates stay contiguous (AN).
      {L"\u0662\u0660\u0660\u0668/\u0667/\u0663",
       L"\u0662\u0660\u0660\u0668/\u0667/\u0663"},
      {L"\u0661\u0669\u0669\u0666/\u0663/\u0662\u0664",
       L"\u0661\u0669\u0669\u0666/\u0663/\u0662\u0664"},
  };
  for (const auto& c : kCases) {
    SCOPED_TRACE(c.visual);
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    AppendVisualLine(c.visual, char_list, text_buf);
    EXPECT_EQ(c.expected, PlanLogical(char_list, text_buf, true));
  }
}

// LEG-018: UTF-16 surrogate pairs and emoji variation selectors stay atomic
// (high surrogate before low surrogate, VS after its base) during RTL emission.
TEST(CPDFTextPageEmitPlanTest,
     SurrogatePairAndVariationSelectorStayAtomicInRtlEmission) {
  {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    // Visual: "2025 \xD83D\xDE00 ابحرم" -> logical: "مرحبا \xD83D\xDE00 2025".
    const std::wstring visual =
        L"2025 \xD83D\xDE00 \u0627\u0628\u062D\u0631\u0645";
    const std::wstring expected =
        L"\u0645\u0631\u062D\u0628\u0627 \xD83D\xDE00 2025";
    AppendVisualLine(visual, char_list, text_buf);
    EXPECT_EQ(expected, PlanLogical(char_list, text_buf, true));
  }
  {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    // Visual: "\xD83D\xDCC4 2025 ابحرم" -> logical: "مرحبا 2025 \xD83D\xDCC4".
    const std::wstring visual =
        L"\xD83D\xDCC4 2025 \u0627\u0628\u062D\u0631\u0645";
    const std::wstring expected =
        L"\u0645\u0631\u062D\u0628\u0627 2025 \xD83D\xDCC4";
    AppendVisualLine(visual, char_list, text_buf);
    EXPECT_EQ(expected, PlanLogical(char_list, text_buf, true));
  }
  {
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    // Emoji + variation selector U+FE0F between Arabic and digits.
    const std::wstring visual =
        L"2025 \u2696\uFE0F \u0627\u0628\u062D\u0631\u0645";
    const std::wstring expected =
        L"\u0645\u0631\u062D\u0628\u0627 \u2696\uFE0F 2025";
    AppendVisualLine(visual, char_list, text_buf);
    EXPECT_EQ(expected, PlanLogical(char_list, text_buf, true));
  }
}

TEST(CPDFTextPageEmitPlanTest, MixedSpacedDateInsideArabicSentence) {
  // Visual: ".1995/3/ 19 خ ر ؤ م" -> logical: "م ؤ ر خ 19 /3/1995."
  // (trailing period in RTL is visually at the left edge).
  std::deque<CharInfo> char_list;
  WideTextBuffer text_buf;
  AppendVisualLine(L".1995/3/ 19 \u062E\u0631\u0624\u0645", char_list,
                   text_buf);
  EXPECT_EQ(L"\u0645\u0624\u0631\u062E 19 /3/1995.",
            PlanLogical(char_list, text_buf, true));
}

// LEG-060: embedded English phrases / emails inside an RTL Arabic line must
// keep internal LTR word order (BuildBidiProbe coalesces Latin-flanked joiners
// before SetOverallDirectionRight reverses segments).
TEST(CPDFTextPageEmitPlanTest, EmbeddedLatinPhrasesKeepInternalOrder) {
  const struct {
    const wchar_t* visual;
    const wchar_t* needle;
  } kCases[] = {
      {L"\u0628 (Main Frame) \u0627", L"(Main Frame)"},
      {L"\u0628 (On Line) \u0627", L"(On Line)"},
      {L"\u0628 (Ci-Net) \u0627", L"(Ci-Net)"},
      {L"\u0628 (submissions@cbk.com.kw) \u0627",
       L"(submissions@cbk.com.kw)"},
  };
  for (const auto& c : kCases) {
    SCOPED_TRACE(c.needle);
    std::deque<CharInfo> char_list;
    WideTextBuffer text_buf;
    const auto plan = PlanVisual(c.visual, true, char_list, text_buf);
    const std::wstring got = MirroredText(text_buf, plan);
    EXPECT_NE(std::wstring::npos, got.find(c.needle)) << got;
    // Explicitly reject the previously reversed forms.
    EXPECT_EQ(std::wstring::npos, got.find(L"(Frame Main)"));
    EXPECT_EQ(std::wstring::npos, got.find(L"(Line On)"));
    EXPECT_EQ(std::wstring::npos, got.find(L"(Net-Ci)"));
    EXPECT_EQ(std::wstring::npos, got.find(L"(kw.com.cbk@submissions)"));
  }
}