// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// LEG-022: CPDF_TextPage::Init() purges the `alef SPACE shadda letter`
// collision (`alef` meaning U+0627, U+0624 or U+0625) by swapping the shadda
// and the letter and deleting the space from both `char_list_` and
// `text_buf_`, then builds `char_indices_`. These tests build tiny PDFs in
// memory, extract them through the public API and check text, counts, the
// char <-> text index round trips and the char boxes of every case.
//
// Every line is drawn visually left to right as
//   letter, kern, shadda, painted space, alef
// with a Type1 font whose ToUnicode CMap maps the codes used below. Logical
// (RTL) order is therefore `alef SPACE shadda letter`.

#include <stddef.h>

#include <iterator>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "public/fpdf_searchex.h"
#include "public/fpdf_text.h"
#include "public/fpdfview.h"

namespace {

constexpr char16_t kAlef = 0x0627;
constexpr char16_t kWawHamza = 0x0624;
constexpr char16_t kAlefHamzaBelow = 0x0625;
constexpr char16_t kShadda = 0x0651;
constexpr char16_t kNoon = 0x0646;
constexpr char16_t kBa = 0x0628;
constexpr char16_t kLam = 0x0644;
constexpr char16_t kSpace = 0x0020;

// Font code -> Unicode, see the ToUnicode CMap below.
//   01 alef, 02 space, 03 shadda, 04 noon, 05 ba, 06 waw-hamza,
//   07 alef-hamza-below, 08 lam, 0A U+0002 (a control character, which is
//   stored in `char_list_` but never in `text_buf_`).
struct CodeMapping {
  int code;
  int unicode;
};
constexpr CodeMapping kCodeMap[] = {
    {0x01, 0x0627}, {0x02, 0x0020}, {0x03, 0x0651}, {0x04, 0x0646},
    {0x05, 0x0628}, {0x06, 0x0624}, {0x07, 0x0625}, {0x08, 0x0644},
    {0x0A, 0x0002},
};

std::string HexByte(int value, int digits) {
  static const char kDigits[] = "0123456789ABCDEF";
  std::string out(static_cast<size_t>(digits), '0');
  for (int i = digits - 1; i >= 0; --i) {
    out[static_cast<size_t>(i)] = kDigits[value & 0xF];
    value >>= 4;
  }
  return out;
}

std::string BuildToUnicodeCMap() {
  std::string cmap =
      "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
      "/CMapName /Adobe-Identity-UCS def /CMapType 2 def\n"
      "1 begincodespacerange <00> <FF> endcodespacerange\n";
  cmap += std::to_string(std::size(kCodeMap)) + " beginbfchar\n";
  for (const CodeMapping& mapping : kCodeMap) {
    cmap += "<" + HexByte(mapping.code, 2) + "> <" +
            HexByte(mapping.unicode, 4) + ">\n";
  }
  cmap +=
      "endbfchar\nendcmap CMapName currentdict /CMap defineresource pop end "
      "end";
  return cmap;
}

std::string Stream(const std::string& content) {
  return "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" +
         content + "\nendstream";
}

// Builds a one page PDF with |content| as its page content stream.
std::string BuildPdf(const std::string& content) {
  std::string widths;
  for (int i = 0; i < 256; ++i) {
    widths += "500 ";
  }
  const std::vector<std::string> objects = {
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 200] /Contents 4 0 R "
      "/Resources << /Font << /F1 5 0 R >> >> >>",
      Stream(content),
      "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /FirstChar 0 "
      "/LastChar 255 /Widths [" +
          widths + "] /ToUnicode 6 0 R >>",
      Stream(BuildToUnicodeCMap()),
  };
  std::string pdf = "%PDF-1.4\n";
  std::vector<size_t> offsets;
  for (size_t i = 0; i < objects.size(); ++i) {
    offsets.push_back(pdf.size());
    pdf += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
  }
  const size_t xref = pdf.size();
  pdf += "xref\n0 " + std::to_string(objects.size() + 1) +
         "\n0000000000 65535 f \n";
  for (size_t offset : offsets) {
    std::string number = std::to_string(offset);
    pdf += std::string(10 - number.size(), '0') + number + " 00000 n \n";
  }
  pdf += "trailer\n<< /Size " + std::to_string(objects.size() + 1) +
         " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
  return pdf;
}

struct CharBox {
  double left = 0;
  double right = 0;
  double bottom = 0;
  double top = 0;
};

// Owns the document, page and text page for one in-memory PDF.
class LoadedPage {
 public:
  explicit LoadedPage(const std::string& content)
      : pdf_(BuildPdf(content)) {
    // Intentionally never destroyed: FPDF_DestroyLibrary() would also tear
    // down the allocators that the other suites in this binary rely on.
    static const bool library_initialized = [] {
      FPDF_InitLibrary();
      return true;
    }();
    (void)library_initialized;
    document_ = FPDF_LoadMemDocument(pdf_.data(),
                                     static_cast<int>(pdf_.size()), nullptr);
    if (!document_) {
      return;
    }
    page_ = FPDF_LoadPage(document_, 0);
    if (!page_) {
      return;
    }
    text_page_ = FPDFText_LoadPage(page_);
  }

  ~LoadedPage() {
    if (text_page_) {
      FPDFText_ClosePage(text_page_);
    }
    if (page_) {
      FPDF_ClosePage(page_);
    }
    if (document_) {
      FPDF_CloseDocument(document_);
    }
  }

  LoadedPage(const LoadedPage&) = delete;
  LoadedPage& operator=(const LoadedPage&) = delete;

  bool ok() const { return text_page_ != nullptr; }
  FPDF_TEXTPAGE text_page() const { return text_page_; }

  int CountChars() const { return FPDFText_CountChars(text_page_); }

  // All text of the page (the `text_buf_` contents), without terminator.
  std::u16string Text() const {
    const int count = CountChars();
    if (count <= 0) {
      return std::u16string();
    }
    std::vector<unsigned short> buffer(static_cast<size_t>(count) + 2, 0xFFFF);
    FPDFText_GetText(text_page_, 0, count, buffer.data());
    std::u16string text;
    for (unsigned short unit : buffer) {
      if (unit == 0) {
        break;
      }
      text.push_back(static_cast<char16_t>(unit));
    }
    return text;
  }

  char16_t CharAt(int index) const {
    return static_cast<char16_t>(FPDFText_GetUnicode(text_page_, index));
  }

  bool IsGenerated(int index) const {
    return FPDFText_IsGenerated(text_page_, index) == 1;
  }

  CharBox Box(int index) const {
    CharBox box;
    EXPECT_TRUE(FPDFText_GetCharBox(text_page_, index, &box.left, &box.right,
                                    &box.bottom, &box.top))
        << "char index " << index;
    return box;
  }

  // Char indices holding |unicode|, in char order.
  std::vector<int> FindChars(char16_t unicode) const {
    std::vector<int> found;
    for (int i = 0; i < CountChars(); ++i) {
      if (CharAt(i) == unicode) {
        found.push_back(i);
      }
    }
    return found;
  }

 private:
  std::string pdf_;
  FPDF_DOCUMENT document_ = nullptr;
  FPDF_PAGE page_ = nullptr;
  FPDF_TEXTPAGE text_page_ = nullptr;
};

// A control character (code 0A) is never part of the page text.
size_t CountControlChars(const std::string& content) {
  size_t count = 0;
  for (size_t pos = content.find("0A"); pos != std::string::npos;
       pos = content.find("0A", pos + 2)) {
    ++count;
  }
  return count;
}

// Checks every invariant that must hold between `char_list_`, `text_buf_` and
// `char_indices_` after the purge, whatever the page contains:
//  * every char index maps to a text index that maps back to it, and the
//    Unicode value of both sides agree;
//  * every text index maps to a char index that maps back to it;
//  * text indices are strictly increasing with the char index;
//  * the in-text chars are exactly the chars of the page text.
void ExpectIndexInvariants(const LoadedPage& page) {
  ASSERT_TRUE(page.ok());
  const std::u16string text = page.Text();
  const int count = page.CountChars();
  ASSERT_GE(count, 0);
  ASSERT_GE(static_cast<size_t>(count), text.size());

  int in_text_chars = 0;
  int previous_text_index = -1;
  for (int i = 0; i < count; ++i) {
    const int t = FPDFText_GetTextIndexFromCharIndex(page.text_page(), i);
    if (t < 0) {
      continue;
    }
    ++in_text_chars;
    ASSERT_LT(static_cast<size_t>(t), text.size()) << "char index " << i;
    EXPECT_GT(t, previous_text_index) << "char index " << i;
    previous_text_index = t;
    EXPECT_EQ(i, FPDFText_GetCharIndexFromTextIndex(page.text_page(), t))
        << "char index " << i << " text index " << t;
    EXPECT_EQ(page.CharAt(i), text[static_cast<size_t>(t)])
        << "char index " << i << " text index " << t;
  }
  EXPECT_EQ(static_cast<size_t>(in_text_chars), text.size());

  for (size_t t = 0; t < text.size(); ++t) {
    const int i =
        FPDFText_GetCharIndexFromTextIndex(page.text_page(), static_cast<int>(t));
    ASSERT_GE(i, 0) << "text index " << t;
    ASSERT_LT(i, count) << "text index " << t;
    EXPECT_EQ(static_cast<int>(t),
              FPDFText_GetTextIndexFromCharIndex(page.text_page(), i))
        << "text index " << t << " char index " << i;
    EXPECT_EQ(text[t], page.CharAt(i)) << "text index " << t;
  }

  // Out of range queries must not read outside either container.
  EXPECT_LT(FPDFText_GetTextIndexFromCharIndex(page.text_page(), count), 0);
  EXPECT_LT(FPDFText_GetTextIndexFromCharIndex(page.text_page(), -1), 0);
  EXPECT_LT(FPDFText_GetCharIndexFromTextIndex(
                page.text_page(), static_cast<int>(text.size())),
            0);
  // Not asserted: a negative text index. The unmodified upstream
  // CharIndexFromTextIndex() returns `first_segment.index - 1` for it, which is
  // 0 when a non-text char leads the page. That is independent of the purge.
}

// Loads |content|, checks the text and the index invariants.
void ExpectText(const std::string& content,
                const std::u16string& expected_text,
                size_t expected_control_chars = 0) {
  SCOPED_TRACE(content);
  LoadedPage page(content);
  ASSERT_TRUE(page.ok());
  EXPECT_EQ(expected_text, page.Text());
  EXPECT_EQ(expected_text.size() + expected_control_chars,
            static_cast<size_t>(page.CountChars()));
  EXPECT_EQ(expected_control_chars, CountControlChars(content));
  ExpectIndexInvariants(page);
}

// |letter| ... |alef| laid out visually as `letter kern shadda space alef`.
std::string Word(const char* letter_code, const char* alef_code) {
  return std::string("<") + letter_code + "> -50 <03 02 " + alef_code + ">";
}

std::string Line(const std::string& tj_array, int x = 10, int y = 100) {
  return "BT /F1 12 Tf " + std::to_string(x) + " " + std::to_string(y) +
         " Td [" + tj_array + "] TJ ET ";
}

}  // namespace

// T1: one collision. `alef SPACE shadda noon` becomes `alef noon shadda` and
// the space is gone from both containers.
TEST(CPDFTextPageAlefShaddaTest, SinglePurge) {
  const std::string content = Line(Word("04", "01"));
  ExpectText(content, {kAlef, kNoon, kShadda});

  LoadedPage page(content);
  ASSERT_TRUE(page.ok());
  EXPECT_TRUE(page.FindChars(kSpace).empty());
  ASSERT_EQ(1u, page.FindChars(kAlef).size());
  ASSERT_EQ(1u, page.FindChars(kNoon).size());
  ASSERT_EQ(1u, page.FindChars(kShadda).size());
  EXPECT_EQ(0, page.FindChars(kAlef)[0]);
  EXPECT_EQ(1, page.FindChars(kNoon)[0]);
  EXPECT_EQ(2, page.FindChars(kShadda)[0]);
}

// T1b: the glyph boxes follow the swapped characters, not their old indices:
// painted left to right the order is noon, shadda, alef.
TEST(CPDFTextPageAlefShaddaTest, CharBoxesFollowSwappedChars) {
  LoadedPage page(Line(Word("04", "01")));
  ASSERT_TRUE(page.ok());
  const std::vector<int> alef = page.FindChars(kAlef);
  const std::vector<int> noon = page.FindChars(kNoon);
  const std::vector<int> shadda = page.FindChars(kShadda);
  ASSERT_EQ(1u, alef.size());
  ASSERT_EQ(1u, noon.size());
  ASSERT_EQ(1u, shadda.size());
  const CharBox alef_box = page.Box(alef[0]);
  const CharBox noon_box = page.Box(noon[0]);
  const CharBox shadda_box = page.Box(shadda[0]);
  EXPECT_LT(noon_box.left, shadda_box.left);
  EXPECT_LT(shadda_box.left, alef_box.left);
  // The three glyphs are on the same baseline.
  EXPECT_DOUBLE_EQ(noon_box.bottom, alef_box.bottom);
}

// T1c: the trailing digits are anchors on the same line and keep their
// indices and boxes: they come first in logical order and lie right of alef.
TEST(CPDFTextPageAlefShaddaTest, SinglePurgeWithTrailingDigits) {
  const std::string content = "BT /F1 12 Tf 10 100 Td [" + Word("04", "01") +
                              "] TJ ( 2026) Tj ET";
  ExpectText(content, u"2026 \u0627\u0646\u0651");

  LoadedPage page(content);
  ASSERT_TRUE(page.ok());
  const std::vector<int> alef = page.FindChars(kAlef);
  ASSERT_EQ(1u, alef.size());
  const CharBox alef_box = page.Box(alef[0]);
  // Chars 0..3 are the digits "2026" in logical order, painted left to right.
  double previous_left = -1;
  for (int index = 0; index < 4; ++index) {
    ASSERT_GE(page.CharAt(index), u'0');
    ASSERT_LE(page.CharAt(index), u'9');
    const CharBox box = page.Box(index);
    EXPECT_GE(box.left, alef_box.right - 0.01) << "digit at " << index;
    EXPECT_GT(box.left, previous_left) << "digit at " << index;
    previous_left = box.left;
  }
}

// T2: three collisions on one line, one per alef family letter (U+0627,
// U+0624, U+0625). Purged highest index first, none disturbs the others.
TEST(CPDFTextPageAlefShaddaTest, ThreePurgesOnOneLine) {
  const std::string content =
      Line(Word("04", "01") + " -800 " + Word("08", "06") + " -800 " +
           Word("05", "07"));
  ExpectText(content,
             {kAlefHamzaBelow, kBa, kShadda, kSpace, kWawHamza, kLam, kShadda,
              kSpace, kAlef, kNoon, kShadda});

  LoadedPage page(content);
  ASSERT_TRUE(page.ok());
  // The two word separating spaces (inserted for the wide kerns, not painted)
  // are preceded by a shadda and followed by an alef family letter, i.e. not
  // the purge pattern, so they must survive at char indices 3 and 7.
  EXPECT_EQ((std::vector<int>{3, 7}), page.FindChars(kSpace));
}

// T3: the purge sits next to an inserted word space (gap between separate text
// objects) and neither that space nor its neighbours are touched.
TEST(CPDFTextPageAlefShaddaTest, AdjacentToGeneratedSpaces) {
  const std::string content =
      Line(Word("04", "01")) + Line(Word("08", "01"), 120);
  ExpectText(content, {kAlef, kLam, kShadda, kSpace, kAlef, kNoon, kShadda});

  LoadedPage page(content);
  ASSERT_TRUE(page.ok());
  const std::vector<int> spaces = page.FindChars(kSpace);
  ASSERT_EQ(1u, spaces.size());
  EXPECT_EQ(3, spaces[0]);
}

// T4: a shadda directly after a space but without a letter behind it is not
// the purge pattern: nothing may be swapped or deleted by it.
TEST(CPDFTextPageAlefShaddaTest, NoLetterAfterShaddaIsNotPurged) {
  ExpectText("BT /F1 12 Tf 10 100 Td <030201> Tj ET", u"\u0627\u0651");
}

// T4b: the match is the last four chars of the page (`i + 2` is the last
// valid index), which is the smallest buffer the pass accepts.
TEST(CPDFTextPageAlefShaddaTest, PatternAtStartAndEndOfPage) {
  ExpectText(Line(Word("04", "01")), {kAlef, kNoon, kShadda});
}

// T4c: the space is followed by a shadda but not preceded by an alef family
// letter, so it is not a collision.
TEST(CPDFTextPageAlefShaddaTest, PrecededByOtherLetterIsNotPurged) {
  ExpectText(Line("<04> -50 <03 02 04>"), {kNoon, kShadda, kNoon});
}

// T5: zero collision control: nothing to purge, nothing changes.
TEST(CPDFTextPageAlefShaddaTest, ZeroCollisionControl) {
  ExpectText("BT /F1 12 Tf 10 100 Td <040401> Tj ET", {kAlef, kNoon, kNoon});
}

// T6: LTR text on the same line is unaffected and keeps the index mapping.
TEST(CPDFTextPageAlefShaddaTest, MixedLtrAndPurge) {
  const std::string content = "BT /F1 12 Tf 10 100 Td [" + Word("04", "01") +
                              "] TJ (abc) Tj ET";
  ExpectText(content, u"abc\u0627\u0646\u0651");
}

// T7: control characters live only in `char_list_`, so `char_list_` and
// `text_buf_` are not 1:1 around the purge. The purge must map positions
// through the in-text chars only.
TEST(CPDFTextPageAlefShaddaTest, ControlCharsAroundThePatternKeepIndexSync) {
  // Control char after alef, before noon and on both sides.
  ExpectText(Line("<04> -50 <03 02 01 0A>"), {kAlef, kNoon, kShadda}, 1);
  ExpectText(Line("<0A 04> -50 <03 02 01>"), {kAlef, kNoon, kShadda}, 1);
  ExpectText(Line("<0A 04> -50 <03 02 01 0A>"), {kAlef, kNoon, kShadda}, 2);
}

// T8: two lines, each with a collision: the purge of the first line must not
// shift the second, and the generated line break stays in both containers.
TEST(CPDFTextPageAlefShaddaTest, TwoLinesEachPurged) {
  const std::string content =
      Line(Word("04", "01"), 10, 150) + Line(Word("08", "01"), 10, 100);
  SCOPED_TRACE(content);
  LoadedPage page(content);
  ASSERT_TRUE(page.ok());
  const std::u16string text = page.Text();
  const size_t first = text.find(u"\u0627\u0646\u0651");
  const size_t second = text.find(u"\u0627\u0644\u0651");
  ASSERT_NE(std::u16string::npos, first);
  ASSERT_NE(std::u16string::npos, second);
  EXPECT_LT(first, second);
  EXPECT_EQ(std::u16string::npos, text.find(kSpace));
  // The line break is a `kGenerated` char stored in both containers; it sits
  // between the two purged words and must keep its generated flag.
  const std::vector<int> breaks = page.FindChars(u'\r');
  ASSERT_EQ(1u, breaks.size());
  EXPECT_TRUE(page.IsGenerated(breaks[0]));
  EXPECT_EQ(u'\n', page.CharAt(breaks[0] + 1));
  EXPECT_TRUE(page.IsGenerated(breaks[0] + 1));
  ExpectIndexInvariants(page);
}

// T9: loading the same page twice yields the same text, so the purge is
// deterministic and does not depend on stale state.
TEST(CPDFTextPageAlefShaddaTest, RepeatedLoadIsStable) {
  const std::string content = Line(Word("04", "01"));
  LoadedPage first(content);
  LoadedPage second(content);
  ASSERT_TRUE(first.ok());
  ASSERT_TRUE(second.ok());
  EXPECT_EQ(first.Text(), second.Text());
  EXPECT_EQ(first.CountChars(), second.CountChars());
}
