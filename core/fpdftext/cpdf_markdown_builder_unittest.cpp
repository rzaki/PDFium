// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_markdown_builder.h"
#include "core/fpdftext/cpdf_markdown_prose.h"
#include "core/fpdftext/cpdf_markdown_table.h"

#include <string>
#include <vector>

#include "core/fxcrt/fx_string.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using cpdf_markdown::BuildRuledTable;
using cpdf_markdown::BuildRuledTableMarkdown;
using cpdf_markdown::BuiltRuledTable;
using cpdf_markdown::EmitBuiltRuledTable;
using cpdf_markdown::MergeContinuationSlice;
using cpdf_markdown::FoldRepeatedSlotTables;
using cpdf_markdown::FormatProseMarkdown;
using cpdf_markdown::LooksLikeHeader;
using cpdf_markdown::MarkdownChar;
using cpdf_markdown::ProseLine;

MarkdownChar MakeChar(size_t index,
                      wchar_t unicode,
                      float left,
                      float bottom,
                      float right,
                      float top,
                      CFX_Matrix matrix = CFX_Matrix()) {
  MarkdownChar ch;
  ch.index = index;
  ch.unicode = unicode;
  ch.char_type = CPDF_TextPage::CharType::kNormal;
  ch.char_box = CFX_FloatRect(left, bottom, right, top);
  ch.matrix = matrix;
  return ch;
}

bool ContainsBiDiControls(const WideString& text) {
  for (size_t i = 0; i < text.GetLength(); ++i) {
    const wchar_t ch = text[i];
    if ((ch >= 0x200e && ch <= 0x200f) || (ch >= 0x202a && ch <= 0x202e) ||
        (ch >= 0x2066 && ch <= 0x2069)) {
      return true;
    }
  }
  return false;
}

std::string ToUtf8(const WideString& ws) {
  return std::string(FX_UTF8Encode(ws.AsStringView()).c_str());
}

}  // namespace

TEST(MarkdownTableTest, RuledGridEmitsEmptyCells) {
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(100, 100, 400, 300);
  frame.horizontal_rules = {
      CFX_FloatRect(100, 299.5f, 400, 300),
      CFX_FloatRect(100, 200, 400, 200.5f),
      CFX_FloatRect(100, 100, 400, 100.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(100, 100, 100.5f, 300),
      CFX_FloatRect(200, 100, 200.5f, 300),
      CFX_FloatRect(300, 100, 300.5f, 300),
      CFX_FloatRect(399.5f, 100, 400, 300),
  };

  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'A', 120, 240, 140, 260),
      MakeChar(1, L'C', 320, 240, 340, 260),
      MakeChar(2, L'E', 220, 140, 240, 160),
  };

  std::vector<bool> consumed;
  const WideString md = BuildRuledTableMarkdown(frame, chars, &consumed);
  ASSERT_FALSE(md.IsEmpty());
  EXPECT_FALSE(ContainsBiDiControls(md));

  const std::string utf8 = ToUtf8(md);
  EXPECT_NE(std::string::npos, utf8.find("| A |  | C |"));
  EXPECT_NE(std::string::npos, utf8.find("| --- | --- | --- |"));
  EXPECT_NE(std::string::npos, utf8.find("|  | E |  |"));
  ASSERT_GE(consumed.size(), 3u);
  EXPECT_TRUE(consumed[0]);
  EXPECT_TRUE(consumed[1]);
  EXPECT_TRUE(consumed[2]);
}

TEST(MarkdownTableTest, RotatedCharsStayInCellsWithoutBiDiControls) {
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(50, 50, 250, 250);
  frame.horizontal_rules = {
      CFX_FloatRect(50, 249.5f, 250, 250),
      CFX_FloatRect(50, 150, 250, 150.5f),
      CFX_FloatRect(50, 50, 250, 50.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(50, 50, 50.5f, 250),
      CFX_FloatRect(150, 50, 150.5f, 250),
      CFX_FloatRect(249.5f, 50, 250, 250),
  };

  CFX_Matrix rot(0.f, 1.f, -1.f, 0.f, 0.f, 0.f);
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'R', 70, 180, 90, 220, rot),
      MakeChar(1, L'L', 170, 180, 190, 220, rot),
      MakeChar(2, L'1', 70, 80, 90, 120, rot),
  };

  std::vector<bool> consumed;
  const WideString md = BuildRuledTableMarkdown(frame, chars, &consumed);
  ASSERT_FALSE(md.IsEmpty());
  EXPECT_FALSE(ContainsBiDiControls(md));
  const std::string utf8 = ToUtf8(md);
  EXPECT_NE(std::string::npos, utf8.find("| --- | --- |"));
  EXPECT_NE(std::string::npos, utf8.find("| R | L |"));
  EXPECT_NE(std::string::npos, utf8.find("| 1 |  |"));
}

TEST(MarkdownTableTest, WideFormKeepsGeometricColumnsWithoutScriptCollapse) {
  // LEG-059: 4+ columns must not dump all Latin into col0 / all Arabic into
  // the last col via RebuildMixedScriptRows (مرفق-style fusion).
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 100, 400, 200);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 199.5f, 400, 200),
      CFX_FloatRect(0, 100, 400, 100.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 100, 0.5f, 200),
      CFX_FloatRect(100, 100, 100.5f, 200),
      CFX_FloatRect(200, 100, 200.5f, 200),
      CFX_FloatRect(300, 100, 300.5f, 200),
      CFX_FloatRect(399.5f, 100, 400, 200),
  };

  // One Latin letter per column, plus Arabic alef deliberately in col0 so the
  // row would be "mixed" and trigger a script rebuild if un-gated.
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'S', 20, 140, 40, 160),
      MakeChar(1, 0x0627, 50, 140, 70, 160),  // Arabic in Latin col
      MakeChar(2, L'N', 120, 140, 140, 160),
      MakeChar(3, L'P', 220, 140, 240, 160),
      MakeChar(4, L'B', 320, 140, 340, 160),
  };

  std::vector<bool> consumed;
  const WideString md = BuildRuledTableMarkdown(frame, chars, &consumed);
  ASSERT_FALSE(md.IsEmpty());
  const std::string utf8 = ToUtf8(md);
  EXPECT_EQ(std::string::npos, utf8.find("SNPB"));
  EXPECT_NE(std::string::npos, utf8.find("| S"));
  EXPECT_NE(std::string::npos, utf8.find("| N |"));
  EXPECT_NE(std::string::npos, utf8.find("| P |"));
  EXPECT_NE(std::string::npos, utf8.find("| B |"));
}

TEST(MarkdownTableTest, StackedHeaderBandsGetSeparatingSpace) {
  // LEG-059: two Y-bands in one tall cell should not fuse into one token.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 100, 200);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 199.5f, 100, 200),
      CFX_FloatRect(0, 0, 100, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 200),
      CFX_FloatRect(99.5f, 0, 100, 200),
  };

  // Upper band "AB", lower band "CD" — heights ~10, gap ~40 (> 0.5*median).
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'A', 40, 160, 50, 170),
      MakeChar(1, L'B', 55, 160, 65, 170),
      MakeChar(2, L'C', 40, 40, 50, 50),
      MakeChar(3, L'D', 55, 40, 65, 50),
  };

  std::vector<bool> consumed;
  const WideString md = BuildRuledTableMarkdown(frame, chars, &consumed);
  ASSERT_FALSE(md.IsEmpty());
  const std::string utf8 = ToUtf8(md);
  EXPECT_NE(std::string::npos, utf8.find("AB<br>CD"));
  EXPECT_EQ(std::string::npos, utf8.find("ABCD"));
  EXPECT_EQ(std::string::npos, utf8.find("AB CD"));
}

TEST(MarkdownTableTest, AscendersStayInBaselineOrder) {
  // Caps and ascenders have a higher ink center than x-height letters on the
  // same baseline. A narrow wrapped cell is "stacked", but that must not pull
  // S/t in front of the rest of "Secret".
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 80, 80, 180);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 179.5f, 80, 180),
      CFX_FloatRect(0, 80, 80, 80.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 80, 0.5f, 180),
      CFX_FloatRect(79.5f, 80, 80, 180),
  };

  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'S', 10, 150, 22, 170),
      MakeChar(1, L'e', 22, 152, 30, 162),
      MakeChar(2, L'c', 30, 152, 38, 162),
      MakeChar(3, L'r', 38, 152, 46, 162),
      MakeChar(4, L'e', 46, 152, 54, 162),
      MakeChar(5, L't', 54, 150, 66, 170),
      MakeChar(6, L'N', 10, 100, 22, 110),
      MakeChar(7, L'u', 22, 100, 30, 110),
      MakeChar(8, L'm', 30, 100, 42, 110),
  };

  std::vector<bool> consumed;
  const WideString md = BuildRuledTableMarkdown(frame, chars, &consumed);
  const std::string utf8 = ToUtf8(md);
  EXPECT_NE(std::string::npos, utf8.find("Secret<br>Num"));
  EXPECT_EQ(std::string::npos, utf8.find("Stecre"));
}

TEST(MarkdownTableTest, MultiLineCellEmitsBrForPdfWraps) {
  // Two wrapped lines in one cell → <br>, matching PDF layout in GFM.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 200, 100);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 99.5f, 200, 100),
      CFX_FloatRect(0, 0, 200, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 100),
      CFX_FloatRect(199.5f, 0, 200, 100),
  };

  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'A', 20, 70, 30, 80),
      MakeChar(1, L'B', 35, 70, 45, 80),
      MakeChar(2, L'C', 20, 20, 30, 30),
      MakeChar(3, L'D', 35, 20, 45, 30),
  };

  std::vector<bool> consumed;
  const WideString md = BuildRuledTableMarkdown(frame, chars, &consumed);
  ASSERT_FALSE(md.IsEmpty());
  const std::string utf8 = ToUtf8(md);
  EXPECT_NE(std::string::npos, utf8.find("AB<br>CD"));
}

TEST(MarkdownTableTest, HorizontalInkGapsDoNotSplitWords) {
  // bct.pdf table cells: Arabic side bearings leave large ink gaps mid-word
  // (قائم → قائ م). Only real space glyphs / vertical bands may insert spaces.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 100, 200, 160);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 159.5f, 200, 160),
      CFX_FloatRect(0, 100, 200, 100.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 100, 0.5f, 160),
      CFX_FloatRect(199.5f, 100, 200, 160),
  };

  // "قائم" with a 6pt ink gap between alef and meem (height 10 → gap > 0.25h).
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0642, 20, 120, 28, 130),   // ق
      MakeChar(1, 0x0627, 30, 120, 36, 130),   // ا
      MakeChar(2, 0x0626, 42, 120, 50, 130),   // ئ  (6pt gap after alef)
      MakeChar(3, 0x0645, 52, 120, 60, 130),   // م
      MakeChar(4, L' ', 62, 120, 68, 130),     // real word space
      MakeChar(5, 0x0639, 70, 120, 78, 130),   // ع
      MakeChar(6, 0x0644, 80, 120, 88, 130),   // ل
      MakeChar(7, 0x0649, 90, 120, 98, 130),   // ى
  };

  std::vector<bool> consumed;
  const WideString md = BuildRuledTableMarkdown(frame, chars, &consumed);
  ASSERT_FALSE(md.IsEmpty());
  const std::string utf8 = ToUtf8(md);
  EXPECT_NE(std::string::npos, utf8.find("\xd9\x82\xd8\xa7\xd8\xa6\xd9\x85"));
  EXPECT_EQ(std::string::npos, utf8.find("\xd9\x82\xd8\xa7 \xd8\xa6"));
  EXPECT_NE(std::string::npos,
            utf8.find("\xd9\x82\xd8\xa7\xd8\xa6\xd9\x85 \xd8\xb9\xd9\x84\xd9\x89"));
}

TEST(MarkdownTableTest, OpenHeaderBandEmitsColspan) {
  // Interior verticals stop on the divider (page 68). The open header band is
  // one cell; the number row above and the body below stay separate columns.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 300, 300);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 299.5f, 300, 300),
      CFX_FloatRect(0, 199.5f, 300, 200),
      CFX_FloatRect(0, 99.5f, 300, 100),
      CFX_FloatRect(0, 0, 300, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 300),
      CFX_FloatRect(299.5f, 0, 300, 300),
      CFX_FloatRect(99.5f, 0, 100.5f, 100),
      CFX_FloatRect(199.5f, 0, 200.5f, 100),
      CFX_FloatRect(99.5f, 200, 100.5f, 300),
      CFX_FloatRect(199.5f, 200, 200.5f, 300),
  };

  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'1', 20, 240, 40, 260),
      MakeChar(1, L'2', 120, 240, 140, 260),
      MakeChar(2, L'3', 220, 240, 240, 260),
      MakeChar(3, L'H', 140, 140, 160, 160),
      MakeChar(4, L'A', 20, 40, 40, 60),
      MakeChar(5, L'B', 120, 40, 140, 60),
      MakeChar(6, L'C', 220, 40, 240, 60),
  };

  std::vector<bool> consumed;
  const WideString md = BuildRuledTableMarkdown(frame, chars, &consumed);
  const std::string utf8 = ToUtf8(md);
  EXPECT_NE(std::string::npos, utf8.find("<table>"));
  EXPECT_NE(std::string::npos, utf8.find("colspan=\"3\""));
  EXPECT_NE(std::string::npos, utf8.find(">H</td>"));
  EXPECT_EQ(std::string::npos, utf8.find("| H |"));
}

TEST(MarkdownTableTest, SparseSlideGridStaysProse) {
  // Many quantized levels, but the interior strokes do not close cells, so
  // the page is one spanned cell. That is a slide, not a table.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 900, 600);
  // Outer horizontals plus short ticks. No stroke crosses a cell, so the
  // quantized levels collapse into one spanned cell.
  frame.horizontal_rules = {
      CFX_FloatRect(0, 599.5f, 900, 600),
      CFX_FloatRect(0, 0, 900, 0.5f),
  };
  frame.vertical_rules.clear();
  for (int i = 1; i <= 14; ++i) {
    const float y = static_cast<float>(i * 40);
    frame.horizontal_rules.push_back(CFX_FloatRect(0, y, 6, y + 0.4f));
  }
  for (int i = 0; i <= 8; ++i) {
    const float x = static_cast<float>(90 + i * 90);
    frame.vertical_rules.push_back(CFX_FloatRect(x, 594, x + 0.4f, 600));
  }

  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'F', 200, 300, 214, 318),
      MakeChar(1, L'i', 216, 300, 224, 318),
      MakeChar(2, L'r', 226, 300, 236, 318),
      MakeChar(3, L's', 238, 300, 248, 318),
      MakeChar(4, L't', 250, 300, 260, 318),
  };
  std::vector<bool> consumed(chars.size(), false);
  const WideString md = BuildRuledTableMarkdown(frame, chars, &consumed);
  EXPECT_TRUE(md.IsEmpty());
  EXPECT_EQ(std::string::npos, ToUtf8(md).find("<table>"));
  for (bool used : consumed) {
    EXPECT_FALSE(used);
  }
}

TEST(MarkdownTableTest, MixedScriptTocHeaderIsFilteredByColumn) {
  // 1-row header band, 3 columns. CONTENTS glyphs and المحتویات glyphs are
  // deliberately scattered across columns (as CBUAE TOC frames do).
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(50, 200, 550, 260);
  frame.horizontal_rules = {
      CFX_FloatRect(50, 259.5f, 550, 260),
      CFX_FloatRect(50, 200, 550, 200.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(50, 200, 50.5f, 260),
      CFX_FloatRect(200, 200, 200.5f, 260),
      CFX_FloatRect(350, 200, 350.5f, 260),
      CFX_FloatRect(549.5f, 200, 550, 260),
  };

  // Col0 gets "CO" + Arabic tatweel+teh; col1 gets "NTENT" + Arabic; col2 "S".
  // After filter: Latin | neutral/empty | Arabic (or majority-based).
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'C', 80, 220, 95, 240),
      MakeChar(1, L'O', 100, 220, 115, 240),
      MakeChar(2, 0x0640, 120, 220, 130, 240),  // tatweel (neutral)
      MakeChar(3, 0x0627, 140, 220, 155, 240),  // alef — Arabic in Latin col
      MakeChar(4, L'N', 220, 220, 235, 240),
      MakeChar(5, L'T', 240, 220, 255, 240),
      MakeChar(6, 0x0645, 280, 220, 295, 240),  // meem in mid col
      MakeChar(7, L'S', 400, 220, 415, 240),
      MakeChar(8, 0x062a, 450, 220, 465, 240),  // teh
  };

  std::vector<bool> consumed;
  size_t first = 0;
  const WideString md =
      BuildRuledTableMarkdown(frame, chars, &consumed, &first);
  ASSERT_FALSE(md.IsEmpty());
  EXPECT_EQ(0u, first);
  const std::string utf8 = ToUtf8(md);
  EXPECT_FALSE(ContainsBiDiControls(md));
  EXPECT_FALSE(ContainsBiDiControls(md));
  // Rebuilt by script: Latin in left col, Arabic in right.
  EXPECT_NE(std::string::npos, utf8.find("| CONT"));
  EXPECT_NE(std::string::npos, utf8.find("S |"));
  // Arabic meem U+0645 = UTF-8 D9 85 should appear in the rightmost cell.
  EXPECT_NE(std::string::npos, utf8.find("\xd9\x85"));
  EXPECT_EQ(std::string::npos, utf8.find("CO\xd8"));
}

TEST(MarkdownTableTest, ArabicColumnsEmitRightToLeft) {
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 100, 300, 200);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 199.5f, 300, 200),
      CFX_FloatRect(0, 100, 300, 100.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 100, 0.5f, 200),
      CFX_FloatRect(100, 100, 100.5f, 200),
      CFX_FloatRect(200, 100, 200.5f, 200),
      CFX_FloatRect(299.5f, 100, 300, 200),
  };
  // Left ا, middle ب, right ت. Arabic letters outnumber Latin, so the
  // rightmost column is emitted first.
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0627, 20, 140, 40, 160),
      MakeChar(1, 0x0628, 130, 140, 150, 160),
      MakeChar(2, 0x062A, 230, 140, 250, 160),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  const size_t teh = utf8.find("\xd8\xaa");
  const size_t beh = utf8.find("\xd8\xa8");
  const size_t alef = utf8.find("\xd8\xa7");
  ASSERT_NE(std::string::npos, teh);
  ASSERT_NE(std::string::npos, beh);
  ASSERT_NE(std::string::npos, alef);
  EXPECT_LT(teh, beh);
  EXPECT_LT(beh, alef);

  std::vector<MarkdownChar> latin = {
      MakeChar(0, L'A', 20, 140, 40, 160),
      MakeChar(1, L'B', 130, 140, 150, 160),
      MakeChar(2, L'C', 230, 140, 250, 160),
  };
  const std::string ltr =
      ToUtf8(BuildRuledTableMarkdown(frame, latin, &consumed));
  const size_t a = ltr.find("| A |");
  const size_t b = ltr.find("| B |");
  const size_t c = ltr.find("| C |");
  ASSERT_NE(std::string::npos, a);
  ASSERT_NE(std::string::npos, b);
  ASSERT_NE(std::string::npos, c);
  EXPECT_LT(a, b);
  EXPECT_LT(b, c);
}

TEST(MarkdownTableTest, NarrowEmptyCutIsDropped) {
  // A 3pt empty cut between real columns is a double rule, not a cell.
  // The 30pt empty band is a blank field and stays.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 100, 200, 200);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 199.5f, 200, 200),
      CFX_FloatRect(0, 100, 200, 100.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 100, 0.5f, 200),
      CFX_FloatRect(40, 100, 40.5f, 200),
      CFX_FloatRect(43, 100, 43.5f, 200),
      CFX_FloatRect(130, 100, 130.5f, 200),
      CFX_FloatRect(160, 100, 160.5f, 200),
      CFX_FloatRect(199.5f, 100, 200, 200),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'A', 10, 140, 25, 155),
      MakeChar(1, L'B', 70, 140, 85, 155),
      MakeChar(2, L'C', 170, 140, 185, 155),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("| A | B |  | C |"));
  EXPECT_EQ(std::string::npos, utf8.find("| A |  | B |"));
}

TEST(MarkdownTableTest, StraddlingGlyphStaysOutOfNarrowCut) {
  // The glyph center sits in the 3pt sliver, but most of its width is in the
  // column on the right. The sliver is dropped and the glyph goes with that
  // column.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 100, 200, 200);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 199.5f, 200, 200),
      CFX_FloatRect(0, 100, 200, 100.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 100, 0.5f, 200),
      CFX_FloatRect(100, 100, 100.5f, 200),
      CFX_FloatRect(103, 100, 103.5f, 200),
      CFX_FloatRect(199.5f, 100, 200, 200),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'A', 20, 140, 40, 155),
      MakeChar(1, L'Q', 96, 140, 110, 155),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("| A | Q |"));
  EXPECT_EQ(std::string::npos, utf8.find("| --- | --- | --- |"));
}

TEST(MarkdownTableTest, VerticalGlyphStackStaysOneWord) {
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 40, 80, 200);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 199.5f, 80, 200),
      CFX_FloatRect(0, 40, 80, 40.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 40, 0.5f, 200),
      CFX_FloatRect(79.5f, 40, 80, 200),
  };
  // ف ر ص, one glyph per step, same X. A rotated word, not three lines.
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0641, 30, 160, 42, 172),
      MakeChar(1, 0x0631, 30, 120, 42, 132),
      MakeChar(2, 0x0635, 30, 80, 42, 92),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("\xd9\x81\xd8\xb1\xd8\xb5"));
  EXPECT_EQ(std::string::npos, utf8.find("<br>"));
}

TEST(MarkdownTableTest, SmallBaselineWrapGainsASpace) {
  // The second baseline sits 4pt under the first, inside the band-jump, and
  // returns to the line start. "dinar" and "néttes" must not glue.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 80, 160, 180);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 179.5f, 160, 180),
      CFX_FloatRect(0, 80, 160, 80.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 80, 0.5f, 180),
      CFX_FloatRect(159.5f, 80, 160, 180),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'd', 20, 145, 28, 155),
      MakeChar(1, L'i', 28, 145, 36, 155),
      MakeChar(2, L'n', 36, 145, 44, 155),
      MakeChar(3, L'a', 44, 145, 52, 155),
      MakeChar(4, L'r', 52, 145, 60, 155),
      MakeChar(5, L'n', 20, 141, 28, 151),
      MakeChar(6, 0x00E9, 28, 141, 36, 151),
      MakeChar(7, L't', 36, 141, 44, 151),
      MakeChar(8, L't', 44, 141, 52, 151),
      MakeChar(9, L'e', 52, 141, 60, 151),
      MakeChar(10, L's', 60, 141, 68, 151),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_EQ(std::string::npos, utf8.find("dinarn\xc3\xa9ttes"));
  EXPECT_NE(std::string::npos, utf8.find("dinar"));
  EXPECT_NE(std::string::npos, utf8.find("n\xc3\xa9ttes"));
  EXPECT_NE(std::string::npos, utf8.find("dinar <br>n\xc3\xa9ttes"));
}

TEST(MarkdownTableTest, DriftedVerticalStackStaysOneWord) {
  // Centers wander by more than 8pt, but the boxes still share a column.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 40, 80, 200);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 199.5f, 80, 200),
      CFX_FloatRect(0, 40, 80, 40.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 40, 0.5f, 200),
      CFX_FloatRect(79.5f, 40, 80, 200),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0641, 20, 160, 36, 172),
      MakeChar(1, 0x0631, 28, 110, 44, 122),
      MakeChar(2, 0x0635, 24, 60, 40, 72),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("\xd9\x81\xd8\xb1\xd8\xb5"));
  EXPECT_EQ(std::string::npos, utf8.find("<br>"));
}

TEST(MarkdownTableTest, StrokeCapDoesNotSplitARotatedLabel) {
  // Page 28: the row rule stops on the divider, and the stroke cap enters the
  // label column by a little over a point. The label spans both rows.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 80, 80);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 79.5f, 80, 80),
      CFX_FloatRect(0, 39.5f, 51.2f, 40.5f),
      CFX_FloatRect(0, 0, 80, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 80),
      CFX_FloatRect(49.5f, 0, 50.5f, 80),
      CFX_FloatRect(79.5f, 0, 80, 80),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0623, 62, 28, 70, 34),  // أ
      MakeChar(1, 0x0644, 62, 36, 70, 42),  // ل
      MakeChar(2, 0x064A, 62, 44, 70, 50),  // ي
      MakeChar(3, L'1', 12, 52, 20, 64),
      MakeChar(4, L'2', 12, 16, 20, 28),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("rowspan=\"2\""));
  EXPECT_NE(std::string::npos, utf8.find("\xd8\xa3\xd9\x84\xd9\x8a"));
  EXPECT_EQ(std::string::npos, utf8.find("\xd8\xa3</td>"));
}

TEST(MarkdownTableTest, LooseSideBySideHeaderStacksStayWhole) {
  // Page 41: rotated stacks whose letters overlap, and a word gap of about
  // 3 pt with no space glyph in the cell. Reading across the baselines
  // interleaves the letters.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 80, 90);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 89.5f, 80, 90),
      CFX_FloatRect(0, 0, 80, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 90),
      CFX_FloatRect(79.5f, 0, 80, 90),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(10, 0x0645, 48, 10, 54, 16),   // م
      MakeChar(30, 0x0636, 28, 10, 34, 16),   // ض
      MakeChar(12, 0x0628, 48, 15, 54, 21),   // ب
      MakeChar(31, 0x0645, 28, 15, 34, 21),   // م
      MakeChar(14, 0x0631, 48, 20, 54, 26),   // ر
      MakeChar(32, 0x0627, 28, 20, 34, 26),   // ا
      MakeChar(16, 0x0631, 48, 25, 54, 31),   // ر
      MakeChar(33, 0x0646, 28, 25, 34, 31),   // ن
      MakeChar(18, 0x0627, 48, 30, 54, 36),   // ا
      MakeChar(34, 0x0627, 28, 30, 34, 36),   // ا
      MakeChar(20, 0x062A, 48, 35, 54, 41),   // ت
      MakeChar(35, 0x062A, 28, 35, 34, 41),   // ت
      MakeChar(36, 0x0623, 28, 44, 34, 50),   // أ  3 pt after ضمانات
      MakeChar(37, 0x0648, 28, 49, 34, 55),   // و
      // Index order can park another stack's space between two touching
      // letters. That space is not a break in this word.
      MakeChar(11, L' ', 28, 16, 29, 18),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos,
            utf8.find("\xd9\x85\xd8\xa8\xd8\xb1\xd8\xb1\xd8\xa7\xd8\xaa "
                      "\xd8\xb6\xd9\x85\xd8\xa7\xd9\x86\xd8\xa7\xd8\xaa "
                      "\xd8\xa3\xd9\x88"));
  EXPECT_EQ(std::string::npos, utf8.find("<br>"));
}

TEST(MarkdownTableTest, RotatedDigitsStayOneNumber) {
  // Page 21: ٥ and ٠ are 1.9 pt apart inside a rotated stack. That gap is
  // not a word space.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 80, 80);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 79.5f, 80, 80),
      CFX_FloatRect(0, 0, 80, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 80),
      CFX_FloatRect(79.5f, 0, 80, 80),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x062A, 48, 10, 54, 16),     // ت
      MakeChar(1, 0x0665, 28, 10, 34, 16),     // ٥
      MakeChar(2, 0x062C, 48, 15, 54, 21),     // ج
      MakeChar(3, 0x0660, 28, 17.9f, 34, 23),  // ٠  1.9 pt above ٥
      MakeChar(4, 0x0627, 48, 20, 54, 26),     // ا
      MakeChar(5, 0x066A, 28, 22.5f, 34, 28),  // ٪ overlaps ٠
      MakeChar(6, 0x0648, 48, 25, 54, 31),     // و
      MakeChar(7, 0x0632, 48, 30, 54, 36),     // ز
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("\xD9\xA5\xD9\xA0"));
  EXPECT_EQ(std::string::npos, utf8.find("\xD9\xA5 \xD9\xA0"));
}

TEST(MarkdownTableTest, SideBySideVerticalWordsStayWhole) {
  // Index order alternates two rotated words. Each stack is read upward,
  // and the right-hand stack comes first.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 80, 80);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 79.5f, 80, 80),
      CFX_FloatRect(0, 0, 80, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 80),
      CFX_FloatRect(79.5f, 0, 80, 80),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0641, 40, 10, 48, 22),  // ف
      MakeChar(1, 0x062A, 16, 10, 24, 22),  // ت
      MakeChar(2, 0x0631, 40, 21, 48, 34),  // ر
      MakeChar(3, 0x0644, 16, 21, 24, 34),  // ل
      MakeChar(4, 0x0635, 40, 33, 48, 48),  // ص
      MakeChar(5, 0x0627, 16, 33, 24, 48),  // ا
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos,
            utf8.find("\xd9\x81\xd8\xb1\xd8\xb5 \xd8\xaa\xd9\x84\xd8\xa7"));
  EXPECT_EQ(std::string::npos, utf8.find("<br>"));
}

TEST(MarkdownTableTest, WordCrossingNarrowColumnStaysWhole) {
  // LEG-039: an 8pt column is wide enough to keep, and it cuts كتاب. The
  // letters still touch, so they stay one word.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 100, 160, 180);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 179.5f, 160, 180),
      CFX_FloatRect(0, 100, 160, 100.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 100, 0.5f, 180),
      CFX_FloatRect(70, 100, 70.5f, 180),
      CFX_FloatRect(78, 100, 78.5f, 180),
      CFX_FloatRect(159.5f, 100, 160, 180),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0643, 40, 130, 55, 145),   // ك
      MakeChar(1, 0x062A, 56, 130, 72, 145),   // ت  crosses into the sliver
      MakeChar(2, 0x0627, 73, 130, 86, 145),   // ا
      MakeChar(3, 0x0628, 87, 130, 102, 145),  // ب
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos,
            utf8.find("\xd9\x83\xd8\xaa\xd8\xa7\xd8\xa8"));
  EXPECT_EQ(std::string::npos, utf8.find("\xd9\x83\xd8\xaa</td>"));
}

TEST(MarkdownTableTest, FormulaCrossingRuleStaysOneCell) {
  // LEG-050: the summary row is one phrase that crosses the interior rule.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 300, 80);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 79.5f, 300, 80),
      CFX_FloatRect(0, 0, 300, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 80),
      CFX_FloatRect(150, 0, 150.5f, 80),
      CFX_FloatRect(299.5f, 0, 300, 80),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'D', 40, 30, 55, 45),
      MakeChar(1, L'8', 130, 30, 148, 45),
      MakeChar(2, L'9', 149, 30, 165, 45),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("D89"));
  EXPECT_NE(std::string::npos, utf8.find("colspan=\"2\""));
  EXPECT_EQ(std::string::npos, utf8.find(">9</td>"));
}

TEST(MarkdownTableTest, CloseVerticalWordsJoinWithSpaces) {
  // LEG-066: three rotated words whose centers are 6pt apart. An 8pt cluster
  // would merge them; they stay separate words, right to left, with spaces.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 80, 80);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 79.5f, 80, 80),
      CFX_FloatRect(0, 0, 80, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 80),
      CFX_FloatRect(79.5f, 0, 80, 80),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0646, 26, 10, 34, 22),  // ن
      MakeChar(1, 0x0642, 34, 10, 42, 22),  // ق
      MakeChar(2, 0x0648, 18, 10, 26, 22),  // و
      MakeChar(3, 0x0642, 26, 20, 34, 32),  // ق
      MakeChar(4, 0x0637, 34, 20, 42, 32),  // ط
      MakeChar(5, 0x0627, 18, 20, 26, 32),  // ا
      MakeChar(6, 0x0644, 26, 30, 34, 42),  // ل
      MakeChar(7, 0x0627, 34, 30, 42, 42),  // ا
      MakeChar(8, 0x0644, 18, 30, 26, 42),  // ل
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos,
            utf8.find("\xd9\x82\xd8\xb7\xd8\xa7 \xd9\x86\xd9\x82\xd9\x84 "
                      "\xd9\x88\xd8\xa7\xd9\x84"));
  EXPECT_EQ(std::string::npos, utf8.find("<br>"));
}

TEST(MarkdownTableTest, NearVerticalWordsStaySeparateInStreamOrder) {
  // LEG-067: 4.6pt between stacks is past one word and short of the old 5pt
  // pitch. The right-hand letters are stored top-first, so a bottom-to-top
  // sort would spell the word backwards.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 80, 80);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 79.5f, 80, 80),
      CFX_FloatRect(0, 0, 80, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 80),
      CFX_FloatRect(79.5f, 0, 80, 80),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0642, 12, 34, 17.2f, 46),  // ق
      MakeChar(1, 0x0646, 6, 10, 14, 22),      // ن
      MakeChar(2, 0x0637, 12, 22, 17.2f, 34),  // ط
      MakeChar(3, 0x0642, 6, 22, 14, 34),      // ق
      MakeChar(4, 0x0627, 12, 10, 17.2f, 22),  // ا
      MakeChar(5, 0x0644, 6, 34, 14, 46),      // ل
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos,
            utf8.find("\xd9\x82\xd8\xb7\xd8\xa7 \xd9\x86\xd9\x82\xd9\x84"));
  EXPECT_EQ(std::string::npos, utf8.find("<br>"));
  EXPECT_EQ(std::string::npos, utf8.find("\xd8\xa7\xd8\xb7\xd9\x82"));
}

TEST(MarkdownTableTest, RotatedFormulaReadsTopOfParenthesisFirst) {
  // LEG-067: the bottom digit sits next to "(" in stream order. The sum is
  // read from the top of the column.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 40, 120);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 119.5f, 40, 120),
      CFX_FloatRect(0, 0, 40, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 120),
      CFX_FloatRect(39.5f, 0, 40, 120),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'9', 10, 10, 16, 16),
      MakeChar(1, L'=', 10, 18, 16, 24),
      MakeChar(2, L'(', 10, 26, 16, 30),
      MakeChar(3, L'1', 10, 32, 16, 38),
      MakeChar(4, L'+', 10, 38, 16, 44),
      MakeChar(5, L'3', 10, 44, 16, 50),
      MakeChar(6, L'+', 10, 50, 16, 56),
      MakeChar(7, L'5', 10, 56, 16, 62),
      MakeChar(8, L'+', 10, 62, 16, 68),
      MakeChar(9, L'6', 10, 68, 16, 74),
      MakeChar(10, L'+', 10, 74, 16, 80),
      MakeChar(11, L'8', 10, 80, 16, 86),
      MakeChar(12, L')', 10, 86, 16, 90),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("9 = (8+6+5+3+1)"));
  EXPECT_EQ(std::string::npos, utf8.find("(1"));
}

TEST(MarkdownTableTest, RotatedFormulaKeepsLeadingNumberInStreamOrder) {
  // The "1" of "10" sits above the "0". Reading the whole column upward
  // would emit "01"; the prefix stays in stream order and only the sum is
  // read from the top.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 40, 120);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 119.5f, 40, 120),
      CFX_FloatRect(0, 0, 40, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 120),
      CFX_FloatRect(39.5f, 0, 40, 120),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'1', 10, 40, 16, 46),
      MakeChar(1, L'0', 10, 30, 16, 36),
      MakeChar(2, L'=', 10, 48, 16, 54),
      MakeChar(3, L'(', 10, 56, 16, 60),
      MakeChar(4, L'4', 10, 80, 16, 86),
      MakeChar(5, L'+', 10, 72, 16, 78),
      MakeChar(6, L'2', 10, 64, 16, 70),
      MakeChar(7, L')', 10, 88, 16, 92),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("10 = (4+2)"));
  EXPECT_EQ(std::string::npos, utf8.find("01"));
  EXPECT_EQ(std::string::npos, utf8.find("(2+4)"));
}

TEST(MarkdownTableTest, CondensedGeneratedSpaceDoesNotSplitLatinWords) {
  // LEG-068: the generated space occupies the next glyph. A real word space
  // stays.
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 200, 40);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 39.5f, 200, 40),
      CFX_FloatRect(0, 0, 200, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 40),
      CFX_FloatRect(199.5f, 0, 200, 40),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'L', 10, 10, 16, 20),
      MakeChar(1, L'o', 16, 10, 22, 20),
      MakeChar(2, L'a', 22, 10, 28, 20),
      MakeChar(3, L'n', 28, 10, 34, 20),
      MakeChar(4, L' ', 36, 10, 40, 20),
      MakeChar(5, L'b', 42, 10, 48, 20),
      MakeChar(6, L'a', 48, 10, 54, 20),
      MakeChar(7, L'l', 54, 10, 58, 20),
      MakeChar(8, L'a', 58, 10, 64, 20),
      MakeChar(9, L'n', 64, 10, 70, 20),
      MakeChar(10, L' ', 70.4f, 10, 74, 20),
      MakeChar(11, L'c', 70.4f, 10, 74, 20),
      MakeChar(12, L'e', 74, 10, 80, 20),
  };
  chars[10].char_type = CPDF_TextPage::CharType::kGenerated;
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("Loan balance"));
  EXPECT_EQ(std::string::npos, utf8.find("balan ce"));
}

TEST(MarkdownProseTest, FormatsHeadersMetadataClausesAndBullets) {
  std::vector<ProseLine> lines = {
      {WideString(L"مرفق رقم (1)"), 700.f, 16.f, 100.f, 400.f, 0},
      {WideString(L"التاريخ: 5 ذو القعدة 1416 هـ"), 650.f, 11.f, 100.f, 350.f,
       10},
      {WideString(L"الموافق: 24 مارس 1996 م"), 630.f, 11.f, 100.f, 350.f, 20},
      {WideString(L"أ - تعليمات للبنوك بشأن البيانات"), 580.f, 11.f, 100.f,
       400.f, 30},
      {WideString(L"الدورية التي يتم موافاة البنك بها."), 560.f, 11.f, 100.f,
       400.f, 40},
      {WideString(L"ب - نظام الأخطار المصرفية."), 520.f, 11.f, 100.f, 400.f, 50},
      {WideString(L"- بند فرعي"), 480.f, 11.f, 120.f, 300.f, 60},
      {WideString(L"* أرسلت إلى البنوك."), 440.f, 10.f, 100.f, 300.f, 70},
  };

  const WideString md = FormatProseMarkdown(lines);
  ASSERT_FALSE(md.IsEmpty());
  EXPECT_FALSE(ContainsBiDiControls(md));
  const std::string utf8 = ToUtf8(md);

  EXPECT_NE(std::string::npos, utf8.find("# مرفق رقم (1)"));
  EXPECT_NE(std::string::npos, utf8.find("**التاريخ:**"));
  EXPECT_NE(std::string::npos, utf8.find("**الموافق:**"));
  EXPECT_NE(std::string::npos,
            utf8.find("أ - تعليمات للبنوك بشأن البيانات الدورية"));
  EXPECT_NE(std::string::npos, utf8.find("ب - نظام الأخطار المصرفية."));
  EXPECT_NE(std::string::npos, utf8.find("- بند فرعي"));
  EXPECT_NE(std::string::npos, utf8.find("* أرسلت إلى البنوك."));
}

TEST(MarkdownProseTest, StripsHyphenJoinMarkers) {
  std::vector<ProseLine> lines = {
      {WideString(L"Non") + WideString(wchar_t{0xfffe}) + WideString(L"Cash"),
       100.f, 11.f, 50.f, 150.f, 0},
  };
  const WideString md = FormatProseMarkdown(lines);
  const std::string utf8 = ToUtf8(md);
  EXPECT_NE(std::string::npos, utf8.find("NonCash"));
  EXPECT_EQ(std::string::npos, utf8.find("\xef\xbf\xbe"));
}

TEST(MarkdownProseTest, BodyLinesAreNotHeadings) {
  // Slightly-above-median body must not become `#`.
  ProseLine body{WideString(L"وعلى البنوك اتخاذ كافة التدابیر المعقولة"),
                 500.f, 12.f, 100.f, 400.f, 0};
  EXPECT_FALSE(LooksLikeHeader(body, /*median_font=*/11.f, /*prev=*/520.f));

  ProseLine nizam_body{
      WideString(L"نظام حصص الملكیة الكبیرة: نظام نقل حصص الملكیة"),
      480.f, 11.f, 100.f, 400.f, 10};
  EXPECT_FALSE(LooksLikeHeader(nizam_body, 11.f, 500.f));

  ProseLine banner{WideString(L"CBUAE Classification: Public"), 700.f, 9.f, 50.f,
                   500.f, 0};
  EXPECT_FALSE(LooksLikeHeader(banner, 11.f, 0.f));

  ProseLine annex{WideString(L"مرفق رقم (1)"), 700.f, 16.f, 100.f, 400.f, 0};
  EXPECT_TRUE(LooksLikeHeader(annex, 11.f, 0.f));

  ProseLine objective{WideString(L"الھدف"), 600.f, 12.f, 200.f, 280.f, 0};
  EXPECT_TRUE(LooksLikeHeader(objective, 11.f, 0.f));
}

TEST(MarkdownProseTest, NumberedSectionTitleBecomesHeading) {
  // Body-sized font: the title shape is enough. The 1.35× gate stays for
  // ordinary titles.
  ProseLine variants{WideString(L"7 Variants of SJ Observer Models"), 500.f,
                     11.f, 72.f, 360.f, 0};
  EXPECT_TRUE(LooksLikeHeader(variants, /*median_font=*/11.f, /*prev=*/0.f));

  ProseLine table_caption{
      WideString(
          L"Table 13.2. Effect of cations on flocculation of a clay suspension."),
      480.f, 11.f, 72.f, 500.f, 10};
  EXPECT_FALSE(LooksLikeHeader(table_caption, 11.f, 500.f));

  ProseLine activity{
      WideString(L"Activity 4. Determining CEC by replacing adsorbed cations."),
      460.f, 11.f, 72.f, 480.f, 20};
  EXPECT_FALSE(LooksLikeHeader(activity, 11.f, 480.f));

  ProseLine acknowledgements{WideString(L"Acknowledgements"), 700.f, 11.f, 72.f,
                             180.f, 0};
  EXPECT_TRUE(LooksLikeHeader(acknowledgements, 11.f, 712.f));
  ProseLine wrapped{
      WideString(L"India suffers from regulatory"), 640.f, 11.f, 72.f, 280.f, 0};
  WideString cholesterol(L"cholesterol that is getting in");
  EXPECT_FALSE(LooksLikeHeader(wrapped, 11.f, 0.f, &cholesterol));

  const std::string md = ToUtf8(FormatProseMarkdown({variants}));
  EXPECT_NE(std::string::npos, md.find("## 7 Variants of SJ Observer Models"));

  ProseLine list_item{
      WideString(L"1. Place 10 ml of each filtrate into separate 125 ml flasks."),
      440.f, 11.f, 72.f, 480.f, 30};
  EXPECT_FALSE(LooksLikeHeader(list_item, 11.f, 460.f));

  ProseLine folio{WideString(L"314 Yarrow"), 700.f, 9.f, 72.f, 140.f, 0};
  EXPECT_FALSE(LooksLikeHeader(folio, 11.f, 0.f));

  ProseLine outline{WideString(L"2 Respiratory failure"), 420.f, 11.f, 72.f,
                    240.f, 0};
  EXPECT_FALSE(LooksLikeHeader(outline, 11.f, 440.f));

  ProseLine outline_colon{WideString(L"2 Indirect: scald"), 400.f, 11.f, 72.f,
                          220.f, 0};
  EXPECT_FALSE(LooksLikeHeader(outline_colon, 11.f, 420.f));

  ProseLine sentence{
      WideString(
          L"1999 such iterations to form parameter distributions. If these distributions are"),
      640.f, 11.f, 72.f, 500.f, 40};
  EXPECT_FALSE(LooksLikeHeader(sentence, 11.f, 660.f));

  // Body-sized titles. The gap above a soft wrap (2.2 em) is what marks them.
  // 11 pt * 2.2 = 24.2, so a 40 pt drop qualifies and a 10 pt drop does not.
  ProseLine narratives{WideString(L"Narratives in Chuj"), 500.f, 11.f, 72.f,
                       280.f, 0};
  EXPECT_TRUE(LooksLikeHeader(narratives, 11.f, 560.f));
  EXPECT_FALSE(LooksLikeHeader(narratives, 11.f, 510.f));

  ProseLine introduction{WideString(L"Introduction to the Texts"), 460.f, 11.f,
                         72.f, 320.f, 0};
  EXPECT_TRUE(LooksLikeHeader(introduction, 11.f, 520.f));

  ProseLine chapter{WideString(L"Chapter 2"), 700.f, 11.f, 72.f, 180.f, 0};
  EXPECT_TRUE(LooksLikeHeader(chapter, 11.f, 0.f));

  ProseLine conclusion{WideString(L"12 Conclusion"), 640.f, 11.f, 72.f, 220.f,
                       0};
  EXPECT_TRUE(LooksLikeHeader(conclusion, 11.f, 0.f));

  ProseLine entropy{WideString(L"4. Entropy"), 600.f, 11.f, 72.f, 180.f, 0};
  EXPECT_TRUE(LooksLikeHeader(entropy, 11.f, 0.f));
  // 11 pt * 2.2 = 24.2. A chapter gap qualifies; a packed list does not.
  EXPECT_TRUE(LooksLikeHeader(entropy, 11.f, 640.f));
  EXPECT_FALSE(LooksLikeHeader(entropy, 11.f, 610.f));

  ProseLine fluid{WideString(L"2. Fluid therapy"), 565.f, 10.f, 72.f, 220.f, 0};
  EXPECT_FALSE(LooksLikeHeader(fluid, 10.f, 582.f));
  ProseLine dynamics{WideString(L"5. The dynamics"), 673.f, 11.f, 72.f, 220.f,
                     0};
  EXPECT_TRUE(LooksLikeHeader(dynamics, 11.f, 709.f));

  // The English list item's reading-order predecessor is a line in the other
  // column. The nearer "3. Central line" keeps "4. Nasogastric tube" prose.
  ProseLine central{WideString(L"3. Central line"), 484.f, 10.f, 72.f, 200.f, 0};
  ProseLine cannula{WideString(L"1. Two wide bore peripheral cannula"), 518.f,
                    10.f, 72.f, 360.f, 0};
  ProseLine nasogastric{WideString(L"4. Nasogastric tube"), 467.f, 10.f, 72.f,
                        240.f, 0};
  const std::string packed = ToUtf8(
      FormatProseMarkdown({central, cannula, nasogastric}));
  EXPECT_EQ(std::string::npos, packed.find("## 4. Nasogastric tube"));

  ProseLine entropy_body{WideString(L"entropy."), 411.f, 10.f, 72.f, 160.f, 0};
  ProseLine entropy_title{WideString(L"4. Entropy"), 372.f, 10.f, 72.f, 180.f,
                          0};
  const std::string entropy_md =
      ToUtf8(FormatProseMarkdown({entropy_body, entropy_title}));
  EXPECT_NE(std::string::npos, entropy_md.find("## 4. Entropy"));

  const std::string plain = ToUtf8(FormatProseMarkdown({narratives}));
  EXPECT_NE(std::string::npos, plain.find("## Narratives in Chuj"));

  // A trailing colon is a title when the next line is a list, even if the
  // gap is only a normal line. A wide gap qualifies on its own.
  ProseLine objectives{WideString(L"Changing objectives:"), 400.f, 11.f, 72.f,
                       280.f, 0};
  const WideString objective_list(
      L"1. When changing objectives from scanning power");
  EXPECT_TRUE(LooksLikeHeader(objectives, 11.f, 410.f, &objective_list));
  EXPECT_FALSE(LooksLikeHeader(objectives, 11.f, 410.f, nullptr));
  EXPECT_TRUE(LooksLikeHeader(objectives, 11.f, 450.f, nullptr));
  ProseLine microscope{WideString(L"Steps for Using the Microscope:"), 360.f,
                       11.f, 72.f, 360.f, 0};
  const WideString microscope_list(L"1. Place the slide on the stage");
  EXPECT_TRUE(LooksLikeHeader(microscope, 11.f, 370.f, &microscope_list));

  ProseLine versus{WideString(L"Print vs. Digital"), 700.f, 11.f, 72.f, 240.f,
                   0};
  EXPECT_TRUE(LooksLikeHeader(versus, 11.f, 0.f));
  EXPECT_FALSE(LooksLikeHeader(versus, 11.f, 710.f));

  ProseLine discharge{
      WideString(L"7.2. DETERMINATION OF THE COEFFICIENT OF DISCHARGE"), 300.f,
      11.f, 72.f, 480.f, 0};
  EXPECT_TRUE(LooksLikeHeader(discharge, 11.f, 310.f));

  // 11 pt * 2.2 = 24.2. The page gap is about 28 pt; a packed line is not.
  ProseLine roman{WideString(L"II. Set Up the Restriction Digests"), 434.f,
                  11.f, 72.f, 420.f, 0};
  EXPECT_TRUE(LooksLikeHeader(roman, 11.f, 462.f));
  EXPECT_FALSE(LooksLikeHeader(roman, 11.f, 444.f));

  ProseLine depth{WideString(L"2 Depth Up-Scaling"), 490.f, 11.f, 72.f, 240.f,
                  0};
  EXPECT_TRUE(LooksLikeHeader(depth, 11.f, 500.f));
  ProseLine lead{WideString(L"for wider access globally."), 500.f, 11.f, 72.f,
                 400.f, 0};
  const std::string depth_md = ToUtf8(FormatProseMarkdown({lead, depth}));
  EXPECT_NE(std::string::npos, depth_md.find("## 2 Depth Up-Scaling"));
  EXPECT_EQ(std::string::npos, depth_md.find("globally. 2 Depth"));

  // 10 pt * 2.2 = 22. The question sits about 38 pt below the previous line.
  ProseLine question{
      WideString(L"What tool(s) do you typically use in your course?"), 316.f,
      10.f, 72.f, 420.f, 0};
  EXPECT_TRUE(LooksLikeHeader(question, 10.f, 354.f));
  EXPECT_FALSE(LooksLikeHeader(question, 10.f, 326.f));
}

TEST(MarkdownProseTest, BoldLineAboveRegularTextIsHeading) {
  // 11 pt * 2.2 = 24.2. A 12 pt drop would otherwise soft-wrap the title
  // onto the sentence.
  ProseLine title{WideString(L"1. Shipping as a vector for marine IAS"), 500.f,
                  11.f, 72.f, 400.f, 0};
  title.weight_min = 700;
  title.weight_max = 700;
  ProseLine body{WideString(L"Shipping remains the documented pathway"), 488.f,
                 11.f, 72.f, 420.f, 1};
  const std::string md = ToUtf8(FormatProseMarkdown({title, body}));
  EXPECT_NE(std::string::npos, md.find("## 1. Shipping as a vector for marine IAS"));
  EXPECT_EQ(std::string::npos, md.find("IAS Shipping"));

  ProseLine mixed{WideString(L"note the rest of the sentence"), 500.f, 11.f,
                  72.f, 400.f, 0};
  mixed.weight_min = 400;
  mixed.weight_max = 700;
  ProseLine rest{WideString(L"continues on the next line"), 488.f, 11.f, 72.f,
                 360.f, 1};
  const std::string mixed_md = ToUtf8(FormatProseMarkdown({mixed, rest}));
  EXPECT_EQ(std::string::npos, mixed_md.find("##"));
  EXPECT_NE(std::string::npos, mixed_md.find("sentence continues"));

  // 18 pt to the right is still inside 2.5 em, so the indented bold title
  // is a heading. 11 * 2.5 = 27.5.
  ProseLine indented{WideString(L"1. Shipping as a vector for marine IAS"),
                     500.f, 11.f, 90.f, 400.f, 0};
  indented.weight_min = 700;
  indented.weight_max = 700;
  // The body wraps, so its baseline ends far below the title. The heading
  // decision uses the first body line, the one the title would have joined.
  ProseLine body_wrap{WideString(L"for marine invasion"), 470.f, 11.f, 72.f,
                      280.f, 2};
  const std::string indented_md =
      ToUtf8(FormatProseMarkdown({indented, body, body_wrap}));
  EXPECT_NE(std::string::npos,
            indented_md.find("## 1. Shipping as a vector for marine IAS"));
  EXPECT_EQ(std::string::npos, indented_md.find("IAS Shipping"));

  // 40 pt to the right is outside the soft-wrap window, so it stays prose.
  ProseLine wide{WideString(L"1. Shipping as a vector for marine IAS"), 500.f,
                 11.f, 112.f, 400.f, 0};
  wide.weight_min = 700;
  wide.weight_max = 700;
  const std::string wide_md = ToUtf8(FormatProseMarkdown({wide, body}));
  EXPECT_EQ(std::string::npos, wide_md.find("##"));
  EXPECT_EQ(std::string::npos, wide_md.find("IAS Shipping"));
}

TEST(MarkdownProseTest, RepeatedSlotRowsBecomeTdTable) {
  ProseLine header{
      WideString(L"Added cation Relative Size & Settling Rates of Floccules"),
      640.f, 8.1f, 60.f, 281.f, 0};
  header.slot_split = 13;
  header.slot_x = 118.f;
  ProseLine potassium{WideString(L"K+"), 624.f, 8.1f, 60.f, 70.f, 1};
  ProseLine sodium{WideString(L"Na+"), 608.f, 8.1f, 60.f, 75.f, 2};
  ProseLine calcium{WideString(L"Ca2+"), 592.f, 8.1f, 60.f, 80.f, 3};
  ProseLine aluminum{WideString(L"Al3+"), 576.f, 8.1f, 60.f, 78.f, 4};
  ProseLine check{WideString(L"Check"), 560.f, 8.1f, 60.f, 90.f, 5};
  ProseLine activity{
      WideString(L"Activity 4. Determining CEC by replacing adsorbed cations."),
      520.f, 8.1f, 60.f, 400.f, 6};

  const cpdf_markdown::SideBySideFold fold = FoldRepeatedSlotTables(
      {header, potassium, sodium, calcium, aluminum, check, activity});
  ASSERT_EQ(fold.tables.size(), 1u);
  ASSERT_EQ(fold.prose.size(), 1u);
  const std::string table = ToUtf8(fold.tables[0].second);
  EXPECT_NE(std::string::npos, table.find("<td>Added cation</td>"));
  EXPECT_NE(std::string::npos,
            table.find("<td>Relative Size &amp; Settling Rates of Floccules</td>"));
  EXPECT_NE(std::string::npos, table.find("<td>K+</td><td></td>"));
  EXPECT_NE(std::string::npos, table.find("<td>Check</td><td></td>"));
  EXPECT_EQ(std::string::npos, table.find("<th>"));
  EXPECT_NE(std::string::npos,
            ToUtf8(fold.prose[0].text).find("Activity 4."));

  ProseLine only_one{WideString(L"K+"), 624.f, 8.1f, 60.f, 70.f, 1};
  const cpdf_markdown::SideBySideFold short_fold =
      FoldRepeatedSlotTables({header, only_one});
  EXPECT_TRUE(short_fold.tables.empty());
  EXPECT_EQ(short_fold.prose.size(), 2u);
}

TEST(MarkdownProseTest, FilledClusterRowsBecomeTdTable) {
  // Four columns, left edges 40 / 120 / 200 / 280. The gap that defines a
  // cluster is 0.5 em; these edges repeat, so each cluster is a cell.
  ProseLine titles{
      WideString(L"Temperature Kinematic Temperature Kinematic"),
      400.f, 8.f, 40.f, 360.f, 0};
  titles.cluster_splits = {12, 22, 34};
  titles.cluster_xs = {120.f, 200.f, 280.f};
  ProseLine cold{WideString(L"0 1.793E-06 25 8.930E-07"), 388.f, 8.f, 40.f,
                360.f, 1};
  cold.cluster_splits = {2, 12, 15};
  cold.cluster_xs = {120.f, 200.f, 280.f};
  ProseLine next{WideString(L"1 1.732E-06 26 8.760E-07"), 376.f, 8.f, 40.f,
                 360.f, 2};
  next.cluster_splits = {2, 12, 15};
  next.cluster_xs = {120.f, 200.f, 280.f};
  // The second cluster is only spaces, so the cell stays empty.
  ProseLine gap_row{WideString(L"1   26 8.760E-07"), 364.f, 8.f, 40.f, 360.f, 3};
  gap_row.cluster_splits = {1, 4, 7};
  gap_row.cluster_xs = {120.f, 200.f, 280.f};

  const cpdf_markdown::SideBySideFold fold =
      FoldRepeatedSlotTables({titles, cold, next, gap_row});
  ASSERT_EQ(fold.tables.size(), 1u);
  EXPECT_TRUE(fold.prose.empty());
  const std::string table = ToUtf8(fold.tables[0].second);
  EXPECT_NE(std::string::npos,
            table.find("<td>Temperature</td><td>Kinematic</td><td>"
                       "Temperature</td><td>Kinematic</td>"));
  EXPECT_NE(std::string::npos,
            table.find("<td>0</td><td>1.793E-06</td><td>25</td><td>8.930E-07</td>"));
  EXPECT_NE(std::string::npos, table.find("<td>1</td><td></td><td>26</td>"));
  EXPECT_EQ(std::string::npos, table.find("<th>"));
  EXPECT_EQ(std::string::npos, table.find("|"));

  ProseLine lone{WideString(L"Alpha Beta Gamma"), 100.f, 8.f, 40.f, 300.f, 0};
  lone.cluster_splits = {6, 11};
  lone.cluster_xs = {120.f, 200.f};
  EXPECT_TRUE(FoldRepeatedSlotTables({lone}).tables.empty());

  EXPECT_TRUE(FoldRepeatedSlotTables({titles, cold}).tables.empty());
}

TEST(MarkdownProseTest, RepeatedColumnGapsBecomeTdTable) {
  // "Saccharometer" / "DI Water" / "Glucose" / "Yeast", edges shared with
  // the three rows. The title would otherwise be a heading.
  ProseLine header{WideString(L"Saccharometer DI Water Glucose Yeast"),
                   240.f, 8.f, 70.f, 480.f, 0};
  header.column_splits = {13, 22, 30};
  header.column_xs = {195.f, 272.f, 404.f};
  ProseLine row1{WideString(L"1*8 ml*6 ml0 ml"), 223.f, 8.f, 70.f, 480.f, 1};
  row1.column_splits = {1, 6, 11};
  row1.column_xs = {195.f, 272.f, 404.f};
  ProseLine row2{WideString(L"2*12 ml0 ml*2 ml"), 206.f, 8.f, 70.f, 480.f, 2};
  row2.column_splits = {1, 7, 12};
  row2.column_xs = {195.f, 272.f, 404.f};
  ProseLine row3{WideString(L"3*6 ml*6 ml*2 ml"), 189.f, 8.f, 70.f, 480.f, 3};
  row3.column_splits = {1, 6, 11};
  row3.column_xs = {195.3f, 272.3f, 404.7f};

  const cpdf_markdown::SideBySideFold fold =
      FoldRepeatedSlotTables({header, row1, row2, row3});
  ASSERT_EQ(fold.tables.size(), 1u);
  EXPECT_TRUE(fold.prose.empty());
  const std::string table = ToUtf8(fold.tables[0].second);
  EXPECT_NE(std::string::npos, table.find("<td>Saccharometer</td><td>DI Water</td>"));
  EXPECT_NE(std::string::npos, table.find("<td>1</td><td>*8 ml</td><td>*6 ml</td><td>0 ml</td>"));
  EXPECT_EQ(std::string::npos, table.find("##"));
  EXPECT_EQ(std::string::npos, table.find("|"));

  // The real title starts about 2 em to the right of the cell text.
  header.column_xs = {207.f, 293.f, 426.f};
  const cpdf_markdown::SideBySideFold shifted =
      FoldRepeatedSlotTables({header, row1, row2, row3});
  ASSERT_EQ(shifted.tables.size(), 1u);
  EXPECT_NE(std::string::npos,
            ToUtf8(shifted.tables[0].second).find("<td>Saccharometer</td>"));

  ProseLine sentence{WideString(L"The dye stream will wander"), 500.f, 8.f,
                     70.f, 400.f, 0};
  sentence.column_splits = {4, 8};
  sentence.column_xs = {40.f, 90.f};
  ProseLine next_sentence{WideString(L"about and show intermittent"), 488.f,
                          8.f, 70.f, 400.f, 1};
  next_sentence.column_splits = {6, 10};
  next_sentence.column_xs = {110.f, 180.f};
  ProseLine third{WideString(L"bursts of mixing today"), 476.f, 8.f, 70.f,
                  400.f, 2};
  third.column_splits = {7, 10};
  third.column_xs = {200.f, 260.f};
  EXPECT_TRUE(
      FoldRepeatedSlotTables({sentence, next_sentence, third}).tables.empty());
}

TEST(MarkdownProseTest, StreamOrderPreservesBilingualBlocks) {
  // Same Y band: Arabic then English in stream order must stay AR then EN.
  std::vector<ProseLine> lines = {
      {WideString(L"ینص قانون المصرف المركزي"), 500.f, 11.f, 300.f, 500.f, 0},
      {WideString(L"The Central Bank Law stipulates"), 498.f, 11.f, 50.f, 250.f,
       100},
  };
  const std::string utf8 = ToUtf8(FormatProseMarkdown(lines));
  const size_t ar = utf8.find("ينص");
  const size_t en = utf8.find("Central Bank");
  ASSERT_NE(std::string::npos, ar);
  ASSERT_NE(std::string::npos, en);
  EXPECT_LT(ar, en);
}

TEST(MarkdownProseTest, DetachedBulletJoinsTheNextLine) {
  std::vector<ProseLine> lines = {
      {WideString(L"\u2022"), 500.f, 11.f, 400.f, 410.f, 0},
      {WideString(L"\u0646"), 480.f, 11.f, 360.f, 372.f, 1},
  };
  const std::string utf8 = ToUtf8(FormatProseMarkdown(lines));
  EXPECT_NE(std::string::npos, utf8.find("- \xd9\x86"));
  EXPECT_EQ(std::string::npos, utf8.find("\n- \n"));
  EXPECT_EQ(utf8.find("\n- \n"), std::string::npos);
}

TEST(MarkdownProseTest, RtlNumberedItemKeepsNumberBeforeDash) {
  std::vector<ProseLine> lines = {
      {WideString(L"1 -"), 500.f, 11.f, 100.f, 140.f, 0},
      {WideString(L"-4"), 480.f, 11.f, 100.f, 140.f, 1},
      {WideString(L"- 5"), 460.f, 11.f, 100.f, 140.f, 2},
      {WideString(L"- \u0628\u0646\u062f \u0641\u0631\u0639\u064a"), 440.f, 11.f,
       100.f, 220.f, 3},
  };
  const std::string utf8 = ToUtf8(FormatProseMarkdown(lines));
  EXPECT_NE(std::string::npos, utf8.find("1 -"));
  EXPECT_NE(std::string::npos, utf8.find("4 -"));
  EXPECT_NE(std::string::npos, utf8.find("5 -"));
  EXPECT_EQ(std::string::npos, utf8.find("- 4"));
  EXPECT_EQ(std::string::npos, utf8.find("- 5"));
  EXPECT_NE(std::string::npos, utf8.find("- \xd8\xa8\xd9\x86\xd8\xaf"));
}

TEST(MarkdownProseTest, FootnoteMarkerJoinsItsParagraph) {
  std::vector<ProseLine> lines = {
      {WideString(L"(1)."), 500.f, 11.f, 200.f, 230.f, 0},
      {WideString(L"\u0646\u0635 \u0627\u0644\u0641\u0642\u0631\u0629"), 470.f,
       11.f, 100.f, 320.f, 1},
  };
  const std::string utf8 = ToUtf8(FormatProseMarkdown(lines));
  EXPECT_NE(std::string::npos, utf8.find("(1)."));
  EXPECT_EQ(utf8.find("\n(1)."), std::string::npos);
}

TEST(MarkdownTableTest, DetachedPeriodAndParenthesesStayWithTheCell) {
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 200, 100);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 99.5f, 200, 100),
      CFX_FloatRect(0, 0, 200, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 100),
      CFX_FloatRect(99.5f, 0, 100, 100),
      CFX_FloatRect(199.5f, 0, 200, 100),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L'c', 10, 60, 18, 72),
      MakeChar(1, L'a', 18, 60, 26, 72),
      MakeChar(2, L's', 26, 60, 34, 72),
      MakeChar(3, L'h', 34, 60, 42, 72),
      MakeChar(4, L'.', 10, 20, 14, 28),
      MakeChar(5, L'(', 110, 70, 118, 82),
      MakeChar(6, L'1', 150, 40, 158, 52),
      MakeChar(7, L'4', 158, 40, 166, 52),
      MakeChar(8, L')', 110, 10, 118, 22),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("cash."));
  EXPECT_NE(std::string::npos, utf8.find("(14)"));
  EXPECT_EQ(std::string::npos, utf8.find("<br>."));
  EXPECT_EQ(std::string::npos, utf8.find("<br>(<br>"));
}

TEST(MarkdownTableTest, MirroredEasternReferenceParenthesesAreRestored) {
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 120, 40);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 39.5f, 120, 40),
      CFX_FloatRect(0, 0, 120, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 40),
      CFX_FloatRect(119.5f, 0, 120, 40),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L')', 20, 12, 28, 24),
      MakeChar(1, 0x0661, 30, 12, 38, 24),  // ١
      MakeChar(2, 0x0664, 40, 12, 48, 24),  // ٤
      MakeChar(3, L'(', 50, 12, 58, 24),
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("(\xd9\xa1\xd9\xa4)"));
  EXPECT_EQ(std::string::npos, utf8.find(")\xd9\xa1\xd9\xa4("));
}

ProseLine MakeLine(const wchar_t* text,
                   float y,
                   float left,
                   float right,
                   size_t stream_index) {
  ProseLine line;
  line.text = WideString(text);
  line.baseline_y = y;
  line.font_size = 12.f;
  line.x_left = left;
  line.x_right = right;
  line.stream_index = stream_index;
  return line;
}

TEST(MarkdownProseTest, SideBySideHeaderBecomesPipeTable) {
  const std::vector<ProseLine> lines = {
      MakeLine(L"العيوب", 100.f, 20.f, 80.f, 1),
      MakeLine(L"المزايا", 100.f, 220.f, 300.f, 2),
      MakeLine(L"لا يناسب الترخيص تلك الشركة التي لا تمتلك ميزة", 80.f, 20.f,
               180.f, 3),
      MakeLine(L"لا يحتاج الترخيص لتدفقات رأسمالية خارجة فهو وسيلة", 80.f,
               220.f, 400.f, 4),
      MakeLine(L"ج/ عقود الامتياز", 40.f, 20.f, 200.f, 5),
  };
  const cpdf_markdown::SideBySideFold fold =
      cpdf_markdown::FoldSideBySideTables(lines);
  ASSERT_EQ(1u, fold.tables.size());
  const std::string table = ToUtf8(fold.tables[0].second);
  EXPECT_NE(std::string::npos, table.find("| المزايا | العيوب |"));
  EXPECT_NE(std::string::npos, table.find("| --- | --- |"));
  ASSERT_EQ(1u, fold.prose.size());
  EXPECT_EQ(WideString(L"ج/ عقود الامتياز"), fold.prose[0].text);
}

TEST(MarkdownProseTest, ShortSideBySideLabelsStayProse) {
  const std::vector<ProseLine> lines = {
      MakeLine(L"عالمية", 100.f, 20.f, 80.f, 1),
      MakeLine(L"إقليمية", 100.f, 220.f, 300.f, 2),
      MakeLine(L"مجلس الأمن", 80.f, 20.f, 120.f, 3),
      MakeLine(L"وزارة العدل", 80.f, 220.f, 320.f, 4),
  };
  const cpdf_markdown::SideBySideFold fold =
      cpdf_markdown::FoldSideBySideTables(lines);
  EXPECT_TRUE(fold.tables.empty());
  EXPECT_EQ(4u, fold.prose.size());
}

TEST(MarkdownTableTest, MultilineMirroredParenthesesAreRestored) {
  cpdf_textpage_table_frame::TableFrame frame;
  frame.bounds = CFX_FloatRect(0, 0, 80, 80);
  frame.horizontal_rules = {
      CFX_FloatRect(0, 79.5f, 80, 80),
      CFX_FloatRect(0, 40, 80, 40.5f),
      CFX_FloatRect(0, 0, 80, 0.5f),
  };
  frame.vertical_rules = {
      CFX_FloatRect(0, 0, 0.5f, 80),
      CFX_FloatRect(39.5f, 0, 40, 80),
      CFX_FloatRect(79.5f, 0, 80, 80),
  };
  // Two stacked Arabic lines in the right-hand cell, with the parentheses
  // mirrored across the line break. The left cell keeps the grid from being
  // a single column.
  std::vector<MarkdownChar> chars = {
      MakeChar(0, L')', 50, 62, 56, 72),
      MakeChar(1, 0x0643, 58, 62, 66, 72),  // ك
      MakeChar(2, 0x0645, 66, 62, 74, 72),  // م
      MakeChar(3, 0x0627, 50, 48, 56, 58),  // ا
      MakeChar(4, L'(', 58, 48, 64, 58),
      MakeChar(5, 0x0647, 20, 62, 28, 72),  // ه
  };
  std::vector<bool> consumed;
  const std::string utf8 =
      ToUtf8(BuildRuledTableMarkdown(frame, chars, &consumed));
  EXPECT_NE(std::string::npos, utf8.find("(\xd9\x83\xd9\x85<br>\xd8\xa7)"));
  EXPECT_EQ(std::string::npos, utf8.find(")\xd9\x83"));
}

TEST(MarkdownTableTest, ContinuationSlicesMergeOnColumnNumbers) {
  auto slice = [](float bottom, float top, wchar_t first, wchar_t second,
                  int rows) {
    cpdf_textpage_table_frame::TableFrame frame;
    frame.bounds = CFX_FloatRect(0, bottom, 80, top);
    const float step = (top - bottom) / static_cast<float>(rows);
    for (int r = 0; r <= rows; ++r) {
      const float y = top - step * static_cast<float>(r);
      frame.horizontal_rules.push_back(CFX_FloatRect(0, y - 0.2f, 80, y + 0.2f));
    }
    frame.vertical_rules = {
        CFX_FloatRect(0, bottom, 0.4f, top),
        CFX_FloatRect(39.8f, bottom, 40.2f, top),
        CFX_FloatRect(79.6f, bottom, 80, top),
    };
    (void)first;
    (void)second;
    return frame;
  };
  // Upper slice: numbers ١ ٢, a header that spans both columns, one empty row.
  cpdf_textpage_table_frame::TableFrame upper = slice(50, 110, 0, 0, 3);
  // The header row has no divider, so the slice is an HTML table.
  upper.vertical_rules[1] = CFX_FloatRect(39.8f, 90, 40.2f, 110);
  // Lower slice: numbers ٣ ٤, a header, and one empty row.
  cpdf_textpage_table_frame::TableFrame lower = slice(0, 40, 0, 0, 3);
  lower.vertical_rules[1] = CFX_FloatRect(39.8f, 26.f, 40.2f, 40);

  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0661, 62, 96, 70, 106),
      MakeChar(1, 0x0662, 22, 96, 30, 106),
      MakeChar(2, 0x0645, 30, 74, 50, 86),
      MakeChar(3, 0x0646, 55, 22, 63, 28),
      MakeChar(4, 0x0663, 62, 32, 70, 38),
      MakeChar(5, 0x0664, 22, 32, 30, 38),
      MakeChar(6, 0x0647, 30, 22, 50, 28),
  };

  std::vector<bool> consumed;
  BuiltRuledTable upper_table;
  BuiltRuledTable lower_table;
  ASSERT_TRUE(BuildRuledTable(upper, chars, &consumed, &upper_table));
  std::vector<bool> consumed_lower;
  ASSERT_TRUE(BuildRuledTable(lower, chars, &consumed_lower, &lower_table));
  ASSERT_TRUE(MergeContinuationSlice(&upper_table, lower_table));
  const std::string utf8 = ToUtf8(EmitBuiltRuledTable(upper_table));
  EXPECT_NE(std::string::npos, utf8.find("\xd9\xa1"));
  EXPECT_NE(std::string::npos, utf8.find("\xd9\xa4"));
  // One table, four columns.
  EXPECT_EQ(std::string::npos, utf8.find("</table>\n<table>"));
  const size_t first_row = utf8.find("<tr>");
  const size_t first_row_end = utf8.find("</tr>", first_row);
  ASSERT_NE(std::string::npos, first_row);
  ASSERT_NE(std::string::npos, first_row_end);
  size_t cells = 0;
  for (size_t i = first_row; i < first_row_end; ++i) {
    if (utf8.compare(i, 4, "<td>") == 0 || utf8.compare(i, 4, "<td ") == 0) {
      ++cells;
    }
  }
  EXPECT_EQ(4u, cells);
}

TEST(MarkdownTableTest, SeparateTablesStayApartWithoutColumnNumbers) {
  cpdf_textpage_table_frame::TableFrame upper;
  upper.bounds = CFX_FloatRect(0, 50, 80, 110);
  upper.horizontal_rules = {
      CFX_FloatRect(0, 109.8f, 80, 110),
      CFX_FloatRect(0, 79.8f, 80, 80.2f),
      CFX_FloatRect(0, 50, 80, 50.2f),
  };
  upper.vertical_rules = {
      CFX_FloatRect(0, 50, 0.4f, 110),
      CFX_FloatRect(39.8f, 50, 40.2f, 110),
      CFX_FloatRect(79.6f, 50, 80, 110),
  };
  cpdf_textpage_table_frame::TableFrame lower = upper;
  lower.bounds = CFX_FloatRect(0, 0, 80, 40);
  lower.horizontal_rules = {
      CFX_FloatRect(0, 39.8f, 80, 40),
      CFX_FloatRect(0, 19.8f, 80, 20.2f),
      CFX_FloatRect(0, 0, 80, 0.2f),
  };
  lower.vertical_rules = {
      CFX_FloatRect(0, 0, 0.4f, 40),
      CFX_FloatRect(39.8f, 0, 40.2f, 40),
      CFX_FloatRect(79.6f, 0, 80, 40),
  };
  std::vector<MarkdownChar> chars = {
      MakeChar(0, 0x0645, 55, 90, 65, 102),
      MakeChar(1, 0x0646, 15, 90, 25, 102),
      MakeChar(2, 0x0647, 55, 55, 65, 67),
      MakeChar(3, 0x0648, 55, 24, 65, 36),
      MakeChar(4, 0x064a, 15, 24, 25, 36),
  };
  std::vector<bool> consumed;
  BuiltRuledTable upper_table;
  BuiltRuledTable lower_table;
  ASSERT_TRUE(BuildRuledTable(upper, chars, &consumed, &upper_table));
  std::vector<bool> consumed_lower;
  ASSERT_TRUE(BuildRuledTable(lower, chars, &consumed_lower, &lower_table));
  EXPECT_FALSE(MergeContinuationSlice(&upper_table, lower_table));
}

TEST(MarkdownProseTest, RotatedMarginRunsBecomeWholeLines) {
  std::vector<MarkdownChar> chars;
  // Three vertical runs. Stream order interleaves them; each run is read
  // from the top down.
  const wchar_t runs[3][12] = {
      {0x0646, 0x0639, 0x0645, 0x064A, 0x0645, 0x0631, 0x0642, 0x0645, 0x0627,
       0x0644, 0x0649, 0x0643},
      {0x0639, 0x0646, 0x0645, 0x062F, 0x064A, 0x0648, 0x0646, 0x064A, 0x0629,
       0x0627, 0x0644, 0x0639},
      {0x0643, 0x0627, 0x0641, 0x0629, 0x0627, 0x0644, 0x0628, 0x0646, 0x0648,
       0x0643, 0x0627, 0x0644},
  };
  // 90-degree matrix: the run is rotated, which the margin reader requires.
  const CFX_Matrix rotated(0.f, 1.f, -1.f, 0.f, 0.f, 0.f);
  size_t index = 0;
  for (int step = 0; step < 24; ++step) {
    for (int run = 0; run < 3; ++run) {
      const float x = 10.f + static_cast<float>(run) * 16.f;
      // The first letter of each run sits at the bottom.
      const float y = 20.f + static_cast<float>(step) * 6.f;
      chars.push_back(MakeChar(index++, runs[run][step % 12], x, y, x + 6.f,
                               y + 7.f, rotated));
    }
  }
  std::vector<bool> consumed(chars.size(), false);
  const std::vector<ProseLine> lines =
      cpdf_markdown::BuildRotatedMarginLines(chars, &consumed, {});
  ASSERT_EQ(3u, lines.size());
  EXPECT_EQ(WideString(L"\u0646\u0639\u0645\u064A\u0645\u0631\u0642\u0645"
                       L"\u0627\u0644\u064A\u0643"
                       L"\u0646\u0639\u0645\u064A\u0645\u0631\u0642\u0645"
                       L"\u0627\u0644\u064A\u0643"),
            lines[0].text);
  EXPECT_EQ(WideString(L"\u0639\u0646\u0645\u062F\u064A\u0648\u0646\u064A"
                       L"\u0629\u0627\u0644\u0639"
                       L"\u0639\u0646\u0645\u062F\u064A\u0648\u0646\u064A"
                       L"\u0629\u0627\u0644\u0639"),
            lines[1].text);
  EXPECT_EQ(WideString(L"\u0643\u0627\u0641\u0629\u0627\u0644\u0628\u0646"
                       L"\u0648\u0643\u0627\u0644"
                       L"\u0643\u0627\u0641\u0629\u0627\u0644\u0628\u0646"
                       L"\u0648\u0643\u0627\u0644"),
            lines[2].text);
  EXPECT_TRUE(consumed[0]);
}

TEST(MarkdownProseTest, BilingualColumnsStayProse) {
  const std::vector<ProseLine> lines = {
      MakeLine(L"Definition:", 100.f, 20.f, 140.f, 1),
      MakeLine(L"التعريف:", 100.f, 220.f, 320.f, 2),
      MakeLine(L"Coagulative necrosis of tissues due to physical agents",
               80.f, 20.f, 180.f, 3),
      MakeLine(L"نخر تجلطي للأنسجة بسبب عوامل فيزيائية", 80.f, 220.f, 400.f,
               4),
  };
  const cpdf_markdown::SideBySideFold fold =
      cpdf_markdown::FoldSideBySideTables(lines);
  EXPECT_TRUE(fold.tables.empty());
  EXPECT_EQ(4u, fold.prose.size());
}
