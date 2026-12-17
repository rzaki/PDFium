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
    {0x0A, 0x0002}, {0x0B, 0x0031}, {0x0C, 0x002E}, {0x0D, 0x0028},
    {0x0E, 0x0029}, {0x0F, 0x0053}, {0x10, 0x004E}, {0x11, 0x0042},
    {0x12, 0x0061}, {0x13, 0x006E}, {0x14, 0x006B}, {0x15, 0x0030},
    {0x16, 0x006D}, {0x17, 0x0065}, {0x1A, 0x060C}, {0x1B, 0x003A},
    {0x1C, 0x1F600},  // U+1F600 as a UTF-16 surrogate pair (LEG-018)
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

// UTF-16BE hex of one code point: a surrogate pair above U+FFFF (LEG-018).
std::string UnicodeHex(int unicode) {
  if (unicode <= 0xFFFF) {
    return HexByte(unicode, 4);
  }
  const int v = unicode - 0x10000;
  return HexByte(0xD800 + (v >> 10), 4) + HexByte(0xDC00 + (v & 0x3FF), 4);
}

std::string BuildToUnicodeCMap() {
  std::string cmap =
      "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
      "/CMapName /Adobe-Identity-UCS def /CMapType 2 def\n"
      "1 begincodespacerange <00> <FF> endcodespacerange\n";
  cmap += std::to_string(std::size(kCodeMap)) + " beginbfchar\n";
  for (const CodeMapping& mapping : kCodeMap) {
    cmap += "<" + HexByte(mapping.code, 2) + "> <" +
            UnicodeHex(mapping.unicode) + ">\n";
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
//
// With |type3_font| the font is a Type3 font whose glyphs are 500 x 700 boxes,
// so a text object has a real height. The Type1 font has no glyph for the
// control codes used here, so every object is zero high. That is enough for the
// text tests but hides the page from the table detector (LEG-015), whose rows
// are built from object heights.
std::string BuildPdf(const std::string& content, bool type3_font = false) {
  std::string widths;
  for (int i = 0; i < 256; ++i) {
    widths += "500 ";
  }
  std::string font =
      "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /FirstChar 0 "
      "/LastChar 255 /Widths [" +
      widths + "] /ToUnicode 6 0 R >>";
  std::vector<std::string> glyph_procs;
  if (type3_font) {
    std::string char_procs;
    std::string differences;
    for (const CodeMapping& mapping : kCodeMap) {
      if (mapping.code == 0x0A) {
        continue;  // the control character needs no glyph
      }
      const std::string name = "/g" + std::to_string(mapping.code);
      // Object numbers 7, 8, ... follow the six fixed objects below.
      char_procs += name + " " + std::to_string(7 + glyph_procs.size()) +
                    " 0 R ";
      differences += std::to_string(mapping.code) + " " + name + " ";
      glyph_procs.push_back(Stream("500 0 0 0 500 700 d1 0 0 500 700 re f"));
    }
    font =
        "<< /Type /Font /Subtype /Type3 /FontBBox [0 0 500 700] /FontMatrix "
        "[0.001 0 0 0.001 0 0] /CharProcs << " +
        char_procs + ">> /Encoding << /Type /Encoding /Differences [" +
        differences + "] >> /FirstChar 0 /LastChar 255 /Widths [" + widths +
        "] /ToUnicode 6 0 R >>";
  }
  std::vector<std::string> objects = {
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 200] /Contents 4 0 R "
      "/Resources << /Font << /F1 5 0 R >> >> >>",
      Stream(content),
      font,
      Stream(BuildToUnicodeCMap()),
  };
  objects.insert(objects.end(), glyph_procs.begin(), glyph_procs.end());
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

struct RawPdfTag {};

// Owns the document, page and text page for one in-memory PDF.
class LoadedPage {
 public:
  explicit LoadedPage(const std::string& content, bool type3_font = false)
      : LoadedPage(RawPdfTag{}, BuildPdf(content, type3_font)) {}

  LoadedPage(RawPdfTag, std::string raw_pdf) : pdf_(std::move(raw_pdf)) {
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

// LEG-015E x LEG-022: the table gate decides whether a region is emitted cell
// by cell (the table path closes the line after every cell) or by the prose
// planner. Either way the purge must keep `char_list_`, `text_buf_` and the
// char boxes in step.
//
// Font codes used below (see kCodeMap): 04 noon, 05 ba, 08 lam, 0B "1",
// 0C ".". These pages use the Type3 font so every object has a height.
namespace {

// Right-hand column at x=300, left-hand column at x=100.
constexpr int kRightX = 300;
constexpr int kLeftX = 100;

// `noon kern shadda space alef` laid out visually: the purge pattern.
const char kPurgeCell[] = "<04> -50 <03 02 01>";

// A 4 x 2 grid of Arabic cells; the top-left cell holds a purge pattern.
std::string AcceptedGridContent() {
  return Line(kPurgeCell, kLeftX, 170) + Line("<04 05 08>", kRightX, 170) +
         Line("<05 08 04>", kLeftX, 150) + Line("<08 05 04>", kRightX, 150) +
         Line("<04 08 05>", kLeftX, 130) + Line("<05 04 08>", kRightX, 130) +
         Line("<08 04 05>", kLeftX, 110) + Line("<04 05 04>", kRightX, 110);
}

// A numbered list: markers "1." on every second baseline, wrapped text beside
// them. The purge pattern is in the first text line.
std::string RejectedListContent() {
  std::string content;
  for (int line = 0; line < 6; ++line) {
    const int y = 170 - 20 * line;
    if (line % 2 == 0) {
      content += Line("<0B 0C>", kRightX, y);
    }
    content += Line(line == 0 ? std::string(kPurgeCell)
                              : std::string("<05 08 04 05>"),
                    kLeftX, y);
  }
  return content;
}

// Every char of the page that was not generated lies in one of the two columns.
void ExpectCharBoxesInColumns(const LoadedPage& page) {
  for (int i = 0; i < page.CountChars(); ++i) {
    if (page.IsGenerated(i)) {
      continue;
    }
    const CharBox box = page.Box(i);
    const bool in_left = box.left >= 95.0 && box.right <= 135.0;
    const bool in_right = box.left >= 295.0 && box.right <= 325.0;
    EXPECT_TRUE(in_left || in_right)
        << "char index " << i << " box " << box.left << " " << box.right;
    EXPECT_GT(box.top, box.bottom) << "char index " << i;
  }
}

}  // namespace

// The grid is accepted: each cell is its own line, right cell first, and the
// purge inside the first left cell leaves the index maps and boxes in step.
TEST(CPDFTextPageAlefShaddaTest, AcceptedTableKeepsIndexInvariants) {
  const std::string content = AcceptedGridContent();
  SCOPED_TRACE(content);
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  ExpectCharBoxesInColumns(page);

  const std::u16string kBreak = u"\r\n";
  const std::u16string expected =
      u"\u0644\u0628\u0646" + kBreak + u"\u0627\u0646\u0651" + kBreak +
      u"\u0646\u0628\u0644" + kBreak + u"\u0646\u0644\u0628" + kBreak +
      u"\u0644\u0646\u0628" + kBreak + u"\u0628\u0644\u0646" + kBreak +
      u"\u0646\u0628\u0646" + kBreak + u"\u0628\u0646\u0644";
  EXPECT_EQ(expected, page.Text());
  EXPECT_EQ(static_cast<size_t>(page.CountChars()), expected.size());

  // The seven breaks between the eight cells are generated, in both containers.
  const std::vector<int> breaks = page.FindChars(u'\r');
  ASSERT_EQ(7u, breaks.size());
  for (int index : breaks) {
    EXPECT_TRUE(page.IsGenerated(index));
    EXPECT_EQ(u'\n', page.CharAt(index + 1));
    EXPECT_TRUE(page.IsGenerated(index + 1));
  }
}

// The numbered list is rejected as a table: it stays prose, "1." keeps its text
// on one line and the purge is still applied.
TEST(CPDFTextPageAlefShaddaTest, RejectedListKeepsIndexInvariants) {
  const std::string content = RejectedListContent();
  SCOPED_TRACE(content);
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  ExpectCharBoxesInColumns(page);

  const std::u16string kBreak = u"\r\n";
  const std::u16string expected =
      u"1. \u0627\u0646\u0651" + kBreak + u"\u0628\u0646\u0644\u0628" + kBreak +
      u"1. \u0628\u0646\u0644\u0628" + kBreak + u"\u0628\u0646\u0644\u0628" +
      kBreak + u"1. \u0628\u0646\u0644\u0628" + kBreak +
      u"\u0628\u0646\u0644\u0628";
  EXPECT_EQ(expected, page.Text());
  EXPECT_EQ(3u, page.FindChars(u'1').size());
  // The break after "1." never separates a marker from its text.
  EXPECT_EQ(5u, page.FindChars(u'\r').size());
}

TEST(CPDFTextPageAlefShaddaTest, TableAndListAreStableAcrossLoads) {
  for (const std::string& content :
       {AcceptedGridContent(), RejectedListContent()}) {
    LoadedPage first(content, /*type3_font=*/true);
    LoadedPage second(content, /*type3_font=*/true);
    ASSERT_TRUE(first.ok());
    ASSERT_TRUE(second.ok());
    EXPECT_EQ(first.Text(), second.Text());
    EXPECT_EQ(first.CountChars(), second.CountChars());
  }
}

// LEG-015A TC-015-01 x LEG-022: a grid with empty middle cells. Rows 1 and 3
// have no middle cell. The grid must still be read row by row, right to left,
// a number with a space ("1 11") keeps its space, and the purge in the first
// left cell keeps `char_list_`, `text_buf_` and the char boxes in step.
namespace {

constexpr int kMiddleX = 200;

std::string SparseGridContent() {
  return Line("<04 05 08>", kRightX, 170) + Line("<05 08 04>", kMiddleX, 170) +
         Line(kPurgeCell, kLeftX, 170) +
         Line("<08 05 04>", kRightX, 150) + Line("<04 08 05>", kLeftX, 150) +
         Line("<05 04 08>", kRightX, 130) + Line("<08 04 05>", kMiddleX, 130) +
         Line("<04 05 04>", kLeftX, 130) +
         Line("<0B 02 0B 0B>", kRightX, 110) + Line("<0B 0C 0B>", kLeftX, 110) +
         Line("<08 04 05>", kRightX, 90) + Line("<04 08 05>", kMiddleX, 90) +
         Line("<05 08 04>", kLeftX, 90);
}

}  // namespace

TEST(CPDFTextPageAlefShaddaTest, SparseGridKeepsRowOrderAndIndexInvariants) {
  const std::string content = SparseGridContent();
  SCOPED_TRACE(content);
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);

  // The number cell must read exactly as the same object does on a prose page
  // of the same direction: the table path adds the cell break and nothing
  // else. (The order of the digit groups themselves is decided by the digit
  // pipeline of the RTL line, not by the table code.)
  LoadedPage reference(Line("<04 05 08>", kRightX, 170) +
                           Line("<0B 02 0B 0B>", kRightX, 110) +
                           Line("<05 08 04>", kRightX, 50),
                       /*type3_font=*/true);
  ASSERT_TRUE(reference.ok());
  const std::u16string reference_text = reference.Text();
  const size_t first_break = reference_text.find(u"\r\n");
  const size_t last_break = reference_text.rfind(u"\r\n");
  ASSERT_NE(std::u16string::npos, first_break);
  ASSERT_GT(last_break, first_break);
  const std::u16string number_cell =
      reference_text.substr(first_break + 2, last_break - first_break - 2);
  EXPECT_EQ(4u, number_cell.size());
  EXPECT_NE(std::u16string::npos, number_cell.find(u' '));

  const std::u16string kBreak = u"\r\n";
  const std::u16string expected =
      u"\u0644\u0628\u0646" + kBreak + u"\u0646\u0644\u0628" + kBreak +
      u"\u0627\u0646\u0651" + kBreak +                           // row 0
      u"\u0646\u0628\u0644" + kBreak + u"\u0628\u0644\u0646" + kBreak +  // row 1
      u"\u0644\u0646\u0628" + kBreak + u"\u0628\u0646\u0644" + kBreak +
      u"\u0646\u0628\u0646" + kBreak +                           // row 2
      number_cell + kBreak + u"1.1" + kBreak +                   // row 3
      u"\u0628\u0646\u0644" + kBreak + u"\u0628\u0644\u0646" + kBreak +
      u"\u0646\u0644\u0628";                                     // row 4
  EXPECT_EQ(expected, page.Text());
  EXPECT_EQ(static_cast<size_t>(page.CountChars()), expected.size());

  // The number keeps its space as a real (not generated) character.
  const std::vector<int> spaces = page.FindChars(u' ');
  ASSERT_EQ(1u, spaces.size());
  EXPECT_FALSE(page.IsGenerated(spaces[0]));
  // 12 breaks between the 13 cells, all generated.
  const std::vector<int> breaks = page.FindChars(u'\r');
  ASSERT_EQ(12u, breaks.size());
  for (int index : breaks) {
    EXPECT_TRUE(page.IsGenerated(index));
    EXPECT_EQ(u'\n', page.CharAt(index + 1));
  }
}

TEST(CPDFTextPageAlefShaddaTest, SparseGridIsStableAcrossLoads) {
  const std::string content = SparseGridContent();
  LoadedPage first(content, /*type3_font=*/true);
  LoadedPage second(content, /*type3_font=*/true);
  ASSERT_TRUE(first.ok());
  ASSERT_TRUE(second.ok());
  EXPECT_EQ(first.Text(), second.Text());
  EXPECT_EQ(first.CountChars(), second.CountChars());
}

// LEG-015C TC-015-06 x LEG-022: bilingual annex header. Each cell is an Arabic
// title with an English parenthetical under it, on an RTL page. The English
// part is its own left-to-right run: "(S.N.)" and "(Bank Name)" come out as
// they were typed, with both brackets and the word order intact, and the text
// and char indexes stay in step.
namespace {

std::string BilingualHeaderContent() {
  return Line("<04 05 08>", 300, 170) + Line("<0D 0F 0C 10 0C 0E>", 300, 150) +
         Line("<05 08 04>", 200, 170) +
         Line("<0D 11 12 13 14 02 10 12 16 17 0E>", 200, 150) +
         Line("<08 04 05>", 100, 170) + Line("<0D 0F 0C 10 0C 0E>", 100, 150);
}

}  // namespace

TEST(CPDFTextPageAlefShaddaTest, BilingualHeaderKeepsParenthesesAndWordOrder) {
  const std::string content = BilingualHeaderContent();
  SCOPED_TRACE(content);
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  const std::u16string kBreak = u"\r\n";
  const std::u16string expected =
      u"\u0644\u0628\u0646" + kBreak + u"(S.N.)" + kBreak +
      u"\u0646\u0644\u0628" + kBreak + u"(Bank Name)" + kBreak +
      u"\u0628\u0646\u0644" + kBreak + u"(S.N.)";
  EXPECT_EQ(expected, page.Text());
  EXPECT_EQ(static_cast<size_t>(page.CountChars()), expected.size());
  // Two brackets per cell, none mirrored into the other kind.
  EXPECT_EQ(3u, page.FindChars(u'(').size());
  EXPECT_EQ(3u, page.FindChars(u')').size());
}

TEST(CPDFTextPageAlefShaddaTest, LatinOnlyHeaderIsTheSameOnAnLtrPage) {
  // Control: with no Arabic on the page nothing is reversed either.
  LoadedPage page(Line("<0D 0F 0C 10 0C 0E>", 300, 150) +
                      Line("<0D 11 12 13 14 02 10 12 16 17 0E>", 100, 150),
                  /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  const std::u16string text = page.Text();
  EXPECT_NE(std::u16string::npos, text.find(u"(S.N.)"));
  EXPECT_NE(std::u16string::npos, text.find(u"(Bank Name)"));
  ExpectIndexInvariants(page);
}

// LEG-015C TC-015-05 x LEG-022: a side-by-side form header. The reference cell
// (a dot leader and a label) is first in the stream, the issuer label second
// and its full stop is the last glyph of the issuer's own object, as in the Kuwait
// forms. The issuer is read first, each cell ends its own line, and the full stop
// stays anchored to the issuer label.
namespace {

std::string FormHeaderContent() {
  // Row 1 and row 2: reference cell on the left, issuer on the right.
  // Row 3 and row 4: issuer on the right, a title in the middle.
  return Line("<0C 0C 0C 0C 0C 0C>", 20, 170) + Line("<08 05 04>", 60, 170) +
         Line("<04 05 08>", 300, 170) +
         Line("<0C 0C 0C 0C 0C 0C>", 20, 150) + Line("<08 05 04>", 60, 150) +
         Line("<04 05 08 0C>", 300, 150) +
         Line("<05 04 08>", 300, 130) + Line("<08 08 05>", 150, 130) +
         Line("<04 08 04>", 300, 110) + Line("<05 05 08>", 150, 110);
}

}  // namespace

TEST(CPDFTextPageAlefShaddaTest, FormHeaderCellsSplitAtTheGutter) {
  const std::string content = FormHeaderContent();
  SCOPED_TRACE(content);
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  const std::u16string kBreak = u"\r\n";
  // LEG-054 drops the fill-in leaders (six dots). The cells still split
  // at the gutter: each label keeps its own line.
  const std::u16string expected =
      u"\u0644\u0628\u0646" + kBreak +          // row 1, issuer
      u"\u0646\u0628\u0644" + kBreak +          // row 1, reference
      u".\u0644\u0628\u0646" + kBreak +         // row 2, issuer
      u"\u0646\u0628\u0644" + kBreak +          // row 2, reference
      u"\u0644\u0646\u0628" + kBreak + u"\u0628\u0644\u0644" + kBreak +
      u"\u0646\u0644\u0646" + kBreak + u"\u0644\u0628\u0628";
  EXPECT_EQ(expected, page.Text());
  EXPECT_EQ(static_cast<size_t>(page.CountChars()), expected.size());
  // The line breaks are generated, never real characters.
  for (int index : page.FindChars(u'\r')) {
    EXPECT_TRUE(page.IsGenerated(index));
  }
}

TEST(CPDFTextPageAlefShaddaTest, FormHeaderIsStableAcrossLoads) {
  const std::string content = FormHeaderContent();
  LoadedPage first(content, /*type3_font=*/true);
  LoadedPage second(content, /*type3_font=*/true);
  ASSERT_TRUE(first.ok());
  ASSERT_TRUE(second.ok());
  EXPECT_EQ(first.Text(), second.Text());
  EXPECT_EQ(first.CountChars(), second.CountChars());
}

TEST(CPDFTextPageAlefShaddaTest, NarrowHeaderGutterKeepsTheLineTogether) {
  // Control: with only 30 pt between the cells there is no gutter, and the
  // stream path is unchanged: no cell break between the two labels.
  LoadedPage page(Line("<08 05 04>", 60, 170) + Line("<04 05 08>", 108, 170) +
                      Line("<08 04 05>", 60, 150) + Line("<05 04 08>", 108, 150),
                  /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  const std::u16string text = page.Text();
  ASSERT_EQ(1u, page.FindChars(u'\r').size());
  ExpectIndexInvariants(page);
}

// LEG-015B TC-015-07 x LEG-022: a regulatory paragraph with a summary table
// floated beside it. The paragraph is Arabic and the table cells are Latin and
// digits, so a table cell inside the paragraph shows at once. The stream
// alternates paragraph lines with table cells, as a generator that writes the
// objects by top edge does. Each block is read whole: the paragraph first, then
// the table cell by cell.
namespace {

std::string FloatedUnit(const char* codes, int count) {
  std::string tj;
  for (int i = 0; i < count; ++i) {
    tj += codes;
    tj += i + 1 < count ? " " : "";
  }
  return "<" + tj + ">";
}

struct FloatedObject {
  std::string tj;
  int x;
  int y;
};

const std::string kProseTitle = "<04 05 08 01 08 04 05 08 04 05>";
const std::string kProseLine1 = FloatedUnit("01 08 04 05 02", 5);
const std::string kProseLine2 = FloatedUnit("08 04 05 01 02", 6);
const std::string kProseLine3 = FloatedUnit("04 05 08 01 02", 5);
const std::string kTableTitle = "<0F 10 11 12 13 14 0F 10>";
const std::string kLabel1 = "<0F 10 0F 10 0F 10>";
// No space inside the number: on an RTL page "10 000" would be two numbers,
// read right to left.
const std::string kValue1 = "<0B 15 15 15 15>";
const std::string kLabel2 = "<11 12 13 14 11>";
const std::string kValue2 = "<0B 15 15>";

FloatedObject ProseTitle() { return {kProseTitle, 330, 170}; }
FloatedObject TableTitle() { return {kTableTitle, 60, 170}; }
FloatedObject Prose1() { return {kProseLine1, 240, 150}; }
FloatedObject Label1() { return {kLabel1, 110, 150}; }
FloatedObject Value1() { return {kValue1, 30, 150}; }
FloatedObject Prose2() { return {kProseLine2, 210, 135}; }
FloatedObject Label2() { return {kLabel2, 110, 135}; }
FloatedObject Value2() { return {kValue2, 30, 135}; }
FloatedObject Prose3() { return {kProseLine3, 240, 120}; }

std::string FloatedContent(const std::vector<FloatedObject>& objects) {
  std::string content;
  for (const FloatedObject& object : objects) {
    content += Line(object.tj, object.x, object.y);
  }
  return content;
}

// What one object reads as on a page of its own.
std::u16string ObjectText(const FloatedObject& object) {
  LoadedPage page(FloatedContent({object}), /*type3_font=*/true);
  EXPECT_TRUE(page.ok());
  return page.Text();
}

std::u16string JoinLines(const std::vector<FloatedObject>& objects) {
  std::u16string text;
  for (const FloatedObject& object : objects) {
    if (!text.empty()) {
      text += u"\r\n";
    }
    text += ObjectText(object);
  }
  return text;
}

bool IsTableChar(char16_t ch) {
  return (ch >= u'0' && ch <= u'9') || (ch >= u'A' && ch <= u'Z') ||
         (ch >= u'a' && ch <= u'z');
}

bool IsProseChar(char16_t ch) {
  return ch >= 0x0600 && ch <= 0x06FF;
}

// No table cell may sit between two letters of the paragraph.
void ExpectProseIsOneBlock(const std::u16string& text) {
  size_t first_prose = std::u16string::npos;
  size_t last_prose = std::u16string::npos;
  size_t first_table = std::u16string::npos;
  for (size_t i = 0; i < text.size(); ++i) {
    if (IsProseChar(text[i])) {
      if (first_prose == std::u16string::npos) {
        first_prose = i;
      }
      last_prose = i;
    } else if (IsTableChar(text[i]) &&
               first_table == std::u16string::npos) {
      first_table = i;
    }
  }
  ASSERT_NE(std::u16string::npos, first_prose);
  ASSERT_NE(std::u16string::npos, first_table);
  EXPECT_LT(last_prose, first_table);
}

}  // namespace

TEST(CPDFTextPageAlefShaddaTest, FloatedTableDoesNotInterleaveWithProse) {
  // Stream order: by top edge, paragraph line then table cells.
  const std::string content = FloatedContent(
      {ProseTitle(), TableTitle(), Prose1(), Label1(), Value1(), Prose2(),
       Label2(), Value2(), Prose3()});
  SCOPED_TRACE(content);
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  const std::u16string text = page.Text();
  ExpectProseIsOneBlock(text);
  // The paragraph, then the table in row bands, one cell per line.
  EXPECT_EQ(JoinLines({ProseTitle(), Prose1(), Prose2(), Prose3(),
                       TableTitle(), Label1(), Value1(), Label2(), Value2()}),
            text);
  EXPECT_EQ(static_cast<size_t>(page.CountChars()), text.size());
  for (int index : page.FindChars(u'\r')) {
    EXPECT_TRUE(page.IsGenerated(index));
  }
}

TEST(CPDFTextPageAlefShaddaTest, FloatedTableReadsTheSameInAnyStreamOrder) {
  const std::u16string expected =
      JoinLines({ProseTitle(), Prose1(), Prose2(), Prose3(), TableTitle(),
                 Label1(), Value1(), Label2(), Value2()});
  const std::vector<std::vector<FloatedObject>> orders = {
      // The paragraph, then the table.
      {ProseTitle(), Prose1(), Prose2(), Prose3(), TableTitle(), Label1(),
       Value1(), Label2(), Value2()},
      // The table, then the paragraph.
      {TableTitle(), Label1(), Value1(), Label2(), Value2(), ProseTitle(),
       Prose1(), Prose2(), Prose3()},
      // The table cells run ahead of each paragraph line.
      {TableTitle(), ProseTitle(), Value1(), Label1(), Prose1(), Value2(),
       Label2(), Prose2(), Prose3()},
  };
  for (const std::vector<FloatedObject>& order : orders) {
    const std::string content = FloatedContent(order);
    SCOPED_TRACE(content);
    LoadedPage page(content, /*type3_font=*/true);
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    EXPECT_EQ(expected, page.Text());
  }
}

TEST(CPDFTextPageAlefShaddaTest, FloatedTableWithOnePerRowCellsKeepsProseWhole) {
  // A summary row can be one object ("label : value"). The table baselines
  // also need not match the paragraph's.
  const FloatedObject row1{"<0F 10 0F 10 0F 10 02 0B 15 15 15>", 40, 143};
  const FloatedObject row2{"<11 12 13 14 11 02 0B 15 15>", 40, 128};
  const std::string content = FloatedContent(
      {ProseTitle(), Prose1(), row1, Prose2(), row2, Prose3()});
  SCOPED_TRACE(content);
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  const std::u16string text = page.Text();
  ExpectProseIsOneBlock(text);
  EXPECT_EQ(JoinLines({ProseTitle(), Prose1(), Prose2(), Prose3(), row1, row2}),
            text);
}

// Controls.

TEST(CPDFTextPageAlefShaddaTest, StandaloneProseIsUnchanged) {
  const std::string content = FloatedContent(
      {ProseTitle(), Prose1(), Prose2(), Prose3()});
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(JoinLines({ProseTitle(), Prose1(), Prose2(), Prose3()}),
            page.Text());
}

TEST(CPDFTextPageAlefShaddaTest, StandaloneTableKeepsEveryCell) {
  const std::string content = FloatedContent(
      {TableTitle(), Label1(), Value1(), Label2(), Value2()});
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  const std::u16string text = page.Text();
  for (const FloatedObject& cell : {TableTitle(), Label1(), Value1(),
                                    Label2(), Value2()}) {
    EXPECT_NE(std::u16string::npos, text.find(ObjectText(cell)));
  }
}

TEST(CPDFTextPageAlefShaddaTest, MarkerColumnBesideProseStaysOnItsLines) {
  // A column of bullets is not a block: each bullet stays on its line.
  std::string content;
  const int ys[] = {170, 150, 135, 120};
  for (int y : ys) {
    content += Line("<0C>", 380, y);
    content += Line(FloatedUnit("01 08 04 05 02", 5), 200, y);
  }
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  size_t breaks = 0;
  for (char16_t ch : page.Text()) {
    breaks += ch == u'\n' ? 1u : 0u;
  }
  EXPECT_EQ(3u, breaks);
  EXPECT_EQ(4u, page.FindChars(u'.').size());
}

// LEG-017: /ActualText spans starting an Arabic RTL segment must derive
// direction and visual-X slot layout from /ActualText itself rather than from
// the underlying font/charcodes (e.g. Helvetica or Type0 without /ToUnicode).
namespace {

enum class ActualTextFontVariant {
  kHelveticaNoToUnicode,   // Variant A
  kArabicToUnicode,        // Variant B
  kType0ArialNoToUnicode,  // Variant C
};

std::string EncodeUtf16BeHex(std::u16string_view text) {
  std::string out = "<FEFF";
  for (char16_t ch : text) {
    out += HexByte(static_cast<int>(ch), 4);
  }
  out += ">";
  return out;
}

std::string BuildActualTextPdf(const std::string& content,
                               ActualTextFontVariant variant) {
  std::vector<std::string> objects = {
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 600 200] /Contents 4 0 R "
      "/Resources << /Font << /F1 5 0 R >> >> >>",
      Stream(content),
  };
  if (variant == ActualTextFontVariant::kHelveticaNoToUnicode) {
    objects.push_back(
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica "
        "/Encoding /WinAnsiEncoding >>");
  } else if (variant == ActualTextFontVariant::kArabicToUnicode) {
    std::string widths;
    for (int i = 0; i < 256; ++i) {
      widths += "500 ";
    }
    objects.push_back(
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /FirstChar 0 "
        "/LastChar 255 /Widths [" +
        widths + "] /ToUnicode 6 0 R >>");
    objects.push_back(Stream(BuildToUnicodeCMap()));
  } else {
    objects.push_back(
        "<< /Type /Font /Subtype /Type0 /BaseFont /Arial "
        "/Encoding /Identity-H /DescendantFonts [6 0 R] >>");
    objects.push_back(
        "<< /Type /Font /Subtype /CIDFontType2 /BaseFont /Arial "
        "/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) "
        "/Supplement 0 >> /DW 500 >>");
  }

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

std::string ActualTextSpanStream(std::u16string_view actual_text,
                                 const std::string& tj_operand,
                                 int x = 100,
                                 int y = 100) {
  return "/Span << /ActualText " + EncodeUtf16BeHex(actual_text) +
         " >> BDC\nBT /F1 12 Tf 1 0 0 1 " + std::to_string(x) + " " +
         std::to_string(y) + " Tm " + tj_operand + " Tj ET\nEMC\n";
}

constexpr char16_t kCentralBankTunisia[] =
    u"\u0627\u0644\u0628\u0646\u0643 \u0627\u0644\u0645\u0631\u0643\u0632\u064A "
    u"\u0627\u0644\u062A\u0648\u0646\u0633\u064A";

}  // namespace

TEST(CPDFTextPageActualTextTest, VariantAHelveticaExtractsArabicLogicalOrder) {
  const std::string content =
      ActualTextSpanStream(kCentralBankTunisia, "(placeholder text)");
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kHelveticaNoToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(std::u16string(kCentralBankTunisia), page.Text());
}

TEST(CPDFTextPageActualTextTest, VariantBCleanToUnicodeExtractsArabicLogicalOrder) {
  const std::string content =
      ActualTextSpanStream(kCentralBankTunisia, "<05 04 08 01>");
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kArabicToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(std::u16string(kCentralBankTunisia), page.Text());
}

TEST(CPDFTextPageActualTextTest, VariantCType0NoToUnicodeExtractsArabicLogicalOrder) {
  const std::string content =
      ActualTextSpanStream(kCentralBankTunisia, "<00010002000300040005>");
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kType0ArialNoToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(std::u16string(kCentralBankTunisia), page.Text());
}

TEST(CPDFTextPageActualTextTest, MixedArabicDigitsLatinAndBracketsPreserveOrder) {
  const std::vector<std::u16string> cases = {
      // Arabic + digits + Latin in parens
      u"\u0627\u0644\u0628\u0646\u0643 \u0627\u0644\u0645\u0631\u0643\u0632\u064A 2024 (CBK)",
      // Arabic with parenthesized Arabic (LEG-009: brackets must not mirror)
      u"\u0627\u0644\u0628\u0646\u0643 (\u062A\u0648\u0646\u0633)",
      // Arabic + Latin in parens + Arabic (LEG-008 neutral between LTR and RTL)
      u"\u0627\u0644\u0628\u0646\u0643 (CBK) \u062A\u0648\u0646\u0633",
      // Arabic + digits in parens + Arabic
      u"\u0627\u0644\u0628\u0646\u0643 (2024) \u062A\u0648\u0646\u0633",
      // LTR-majority words with an embedded Arabic word
      u"\u0627\u0644\u0628\u0646\u0643 Central Bank",
  };
  for (const std::u16string& expected : cases) {
    const std::string content = ActualTextSpanStream(expected, "(xxxxxxxxxxxx)");
    LoadedPage page(
        RawPdfTag{},
        BuildActualTextPdf(content,
                           ActualTextFontVariant::kHelveticaNoToUnicode));
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    EXPECT_EQ(expected, page.Text());
  }
}

TEST(CPDFTextPageActualTextTest, ArabicCombiningDiacriticsStayAnchoredToBases) {
  // مُتَعَلِّق
  const std::u16string expected =
      u"\u0645\u064F\u062A\u064E\u0639\u064E\u0644\u0651\u0650\u0642";
  const std::string content = ActualTextSpanStream(expected, "(xxxxxx)");
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kHelveticaNoToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(expected, page.Text());
}

TEST(CPDFTextPageActualTextTest, LtrActualTextDoesNotContaminatePageDirection) {
  const std::string content =
      ActualTextSpanStream(u"Central Bank (2024)", "(xxxx)", 100, 140) +
      "BT /F1 12 Tf 1 0 0 1 100 100 Tm (Report 123) Tj ET\n";
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kHelveticaNoToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(u"Central Bank (2024)\r\nReport 123", page.Text());
}

TEST(CPDFTextPageActualTextTest, NestedMarkedContentPreservesOuterActualText) {
  const std::string content =
      "/Span << /ActualText " + EncodeUtf16BeHex(kCentralBankTunisia) +
      " >> BDC\n/P << /MCID 0 >> BDC\n"
      "BT /F1 12 Tf 1 0 0 1 100 100 Tm (xxxx) Tj ET\nEMC\nEMC\n";
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kHelveticaNoToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(std::u16string(kCentralBankTunisia), page.Text());
}

// LEG-044: Chromium #593748671. Nested /ReversedChars must not also emit the
// raw (reversed) glyphs, and a per-glyph repeat of the same replacement must
// not be written once per glyph. An unnested bilingual replacement keeps
// logical segment order even when RTL segments outnumber LTR segments.
TEST(CPDFTextPageActualTextTest, Leg044_ReversedCharsInsideSpanDoesNotInterleave) {
  const std::u16string expected = u"Hello";
  const std::string content =
      "/Span << /ActualText " + EncodeUtf16BeHex(expected) + " >> BDC\n"
      "BT /F1 12 Tf 1 0 0 1 100 100 Tm\n"
      "/ReversedChars BMC\n"
      "(olleH) Tj\n"
      "EMC\n"
      "ET\nEMC\n";
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kHelveticaNoToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(expected, page.Text());
}

TEST(CPDFTextPageActualTextTest, Leg044_PerGlyphActualTextDoesNotRepeat) {
  const std::u16string expected = u"Hello";
  std::string content;
  int x = 100;
  for (char glyph : {'H', 'e', 'l', 'l', 'o'}) {
    content += "/Span << /ActualText " + EncodeUtf16BeHex(expected) +
               " >> BDC\nBT /F1 12 Tf 1 0 0 1 " + std::to_string(x) +
               " 100 Tm (" + std::string(1, glyph) + ") Tj ET\nEMC\n";
    x += 14;
  }
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kHelveticaNoToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(expected, page.Text());
}

TEST(CPDFTextPageActualTextTest, Leg044_NestedPerGlyphEmitsOuterOnce) {
  const std::u16string expected = u"Hello";
  std::string content =
      "/Span << /ActualText " + EncodeUtf16BeHex(expected) + " >> BDC\n";
  int x = 100;
  for (char piece : std::string("Hello")) {
    content += "/Span << /ActualText " +
               EncodeUtf16BeHex(std::u16string(1, static_cast<char16_t>(piece))) +
               " >> BDC\nBT /F1 12 Tf 1 0 0 1 " + std::to_string(x) +
               " 100 Tm (" + std::string(1, piece) + ") Tj ET\nEMC\n";
    x += 14;
  }
  content += "EMC\n";
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kHelveticaNoToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(expected, page.Text());
}

TEST(CPDFTextPageActualTextTest, Leg044_BilingualActualTextKeepsSegmentOrder) {
  const std::u16string expected =
      u"\u0627\u0644\u0628\u0646\u0643 \u0627\u0644\u0645\u0631\u0643\u0632\u064A Bank";
  const std::string content = ActualTextSpanStream(expected, "(xxxxxxxxxxxx)");
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kHelveticaNoToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(expected, page.Text());
}

TEST(CPDFTextPageActualTextTest, Leg044_PerGlyphReversedCharsStayLogical) {
  // Each glyph carries its own one-character ActualText and is painted at a
  // visual X inside /ReversedChars (LEG-022). The line comes back in logical
  // order.
  const std::u16string logical = u"\u0627\u0644\u0628\u0646\u0643";
  std::string content = "/ReversedChars BMC\n";
  int x = 160;
  for (char16_t ch : logical) {
    content += "/Span << /ActualText " +
               EncodeUtf16BeHex(std::u16string(1, ch)) +
               " >> BDC\nBT /F1 12 Tf 1 0 0 1 " + std::to_string(x) +
               " 100 Tm (A) Tj ET\nEMC\n";
    x -= 7;
  }
  content += "EMC\n";
  LoadedPage page(
      RawPdfTag{},
      BuildActualTextPdf(content, ActualTextFontVariant::kHelveticaNoToUnicode));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(logical, page.Text());
}

// LEG-030: intra-word false spaces on stretched / Word-authored Arabic lines.
// The tests below build tiny PDFs whose font maps code 09 to U+0020 (a
// kashida-like fragment: width 100) and codes 09 and 19 to an *empty*
// destination in /ToUnicode (LEG-016), next to the letters of `kCodeMap`.
// Every glyph is 500 wide (6 pt at 12 pt) except code 09 (1.2 pt).
namespace {

constexpr char16_t kLeg030Ba = 0x0628;
constexpr char16_t kLeg030Noon = 0x0646;
constexpr char16_t kLeg030Lam = 0x0644;

std::string BuildLeg030ToUnicodeCMap() {
  std::string cmap =
      "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
      "/CMapName /Adobe-Identity-UCS def /CMapType 2 def\n"
      "1 begincodespacerange <00> <FF> endcodespacerange\n";
  cmap += std::to_string(std::size(kCodeMap) + 2) + " beginbfchar\n";
  for (const CodeMapping& mapping : kCodeMap) {
    cmap += "<" + HexByte(mapping.code, 2) + "> <" +
            UnicodeHex(mapping.unicode) + ">\n";
  }
  // Glyphs that continue the previous cluster: listed, but with no text.
  cmap += "<09> <>\n<19> <>\n";
  cmap +=
      "endbfchar\nendcmap CMapName currentdict /CMap defineresource pop end "
      "end";
  return cmap;
}

std::string BuildLeg030Pdf(const std::string& content) {
  std::string widths;
  for (int i = 0; i < 256; ++i) {
    widths += (i == 0x09 ? "100 " : "500 ");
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
      Stream(BuildLeg030ToUnicodeCMap()),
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

// Loads |content|, checks the LEG-022 index invariants and returns the page
// text through |text|.
void ExtractLeg030(const std::string& content, std::u16string* text) {
  SCOPED_TRACE(content);
  LoadedPage page(RawPdfTag{}, BuildLeg030Pdf(content));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  *text = page.Text();
}

// One text object per `Tj`, placed at |x| on the shared baseline.
std::string Tj(const char* hex_codes, double x) {
  return "BT /F1 12 Tf " + std::to_string(x) + " 100 Td <" + hex_codes +
         "> Tj ET ";
}

}  // namespace

// Fix A: the second text object starts with two dropped fragments (empty
// /ToUnicode destination) followed by two letters. Its first glyph is 1.65 pt
// (0.1375 em) after the noon it continues, which makes PDFium synthesize a
// space before the object. The fragments touch the noon, so that space is
// removed and the noon's box grows over them; the letters then follow without
// a visual gap and the word stays whole. (Text objects need two glyphs here:
// the test font has no glyph boxes, so a one-glyph object has no width and is
// skipped.)
TEST(CPDFTextPageLeg030Test, OmittedFragmentTouchingPreviousLetterDropsSpace) {
  // lam noon (10..22), fragments (23.65..26.05), ba ba (26.05..38.05).
  const std::string content =
      Tj("08 04", 10) + Tj("09 09 05 05", 23.65);
  std::u16string text;
  ExtractLeg030(content, &text);
  ASSERT_FALSE(HasFatalFailure());
  // Visual left to right: lam noon ba ba. Logical (RTL) order is reversed.
  EXPECT_EQ(std::u16string({kLeg030Ba, kLeg030Ba, kLeg030Noon, kLeg030Lam}),
            text);
}

// Fix A, negative: fragments 3 pt (0.25 em) away are not contiguous with the
// noon, so the generated space is a real word boundary and stays.
TEST(CPDFTextPageLeg030Test, DistantOmittedFragmentKeepsSpace) {
  const std::string content =
      Tj("08 04", 10) + Tj("09 09 05 05", 25.0);
  std::u16string text;
  ExtractLeg030(content, &text);
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_EQ(std::u16string({kLeg030Ba, kLeg030Ba, u' ', kLeg030Noon,
                            kLeg030Lam}),
            text);
}

// Fix A, negative: omitted glyphs as wide as letters (0.5 em) are not
// kashida-like fragments; the space before them stays.
TEST(CPDFTextPageLeg030Test, WideOmittedGlyphKeepsSpace) {
  const std::string content =
      Tj("08 04", 10) + Tj("19 19 05 05", 23.65);
  std::u16string text;
  ExtractLeg030(content, &text);
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_EQ(std::u16string({kLeg030Ba, kLeg030Ba, u' ', kLeg030Noon,
                            kLeg030Lam}),
            text);
}

// Fix C: Word writes `[<space> 500 <glyphs>] TJ`; the adjustment backs the pen
// over the space, so the next glyph starts where the space starts. The space
// is a phantom and must not split the word.
TEST(CPDFTextPageLeg030Test, BackspacedSpaceInsideWordIsSkipped) {
  // ba at 10, phantom space at 16, noon at 16, lam at 22.
  const std::string content =
      "BT /F1 12 Tf 10 100 Td [<05> <02> 500 <04 08>] TJ ET ";
  std::u16string text;
  ExtractLeg030(content, &text);
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_EQ(std::u16string({kLeg030Lam, kLeg030Noon, kLeg030Ba}), text);
}

// Fix C, preserved: a space that advances the pen by its width is a real word
// space, even in the same TJ array.
TEST(CPDFTextPageLeg030Test, RealWordSpaceInSameArrayIsKept) {
  const std::string content =
      "BT /F1 12 Tf 10 100 Td [<05> <02> <04 08>] TJ ET ";
  std::u16string text;
  ExtractLeg030(content, &text);
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_EQ(std::u16string({kLeg030Lam, kLeg030Noon, u' ', kLeg030Ba}), text);
}

// Fix C, negative: a wide gutter after the space (the pen moves forward past
// the space) is a real boundary.
TEST(CPDFTextPageLeg030Test, SpaceBeforeWideGutterIsKept) {
  const std::string content =
      "BT /F1 12 Tf 10 100 Td [<05> <02> -2000 <04 08>] TJ ET ";
  std::u16string text;
  ExtractLeg030(content, &text);
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_EQ(std::u16string({kLeg030Lam, kLeg030Noon, u' ', kLeg030Ba}), text);
}

// Fix C is limited to Arabic words: a backspaced space before a digit is left
// alone, because removing it would change how the bidi pass orders numbers.
TEST(CPDFTextPageLeg030Test, BackspacedSpaceBeforeDigitIsKept) {
  const std::string content =
      "BT /F1 12 Tf 10 100 Td [<05> <02> 500 <0B>] TJ ET ";
  std::u16string text;
  ExtractLeg030(content, &text);
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_NE(std::u16string::npos, text.find(u' '));
}

// LEG-023: end-to-end CPDF_TextPage checks with LEG-022 index invariants.
namespace {

std::string BuildLeg023Pdf(const std::string& content,
                          int page_width = 500,
                          int page_height = 200) {
  static constexpr CodeMapping kMap[] = {
      {0x01, 0x0627},  // alef
      {0x02, 0x0020},  // space
      {0x04, 0x0646},  // noon
      {0x05, 0x0628},  // ba
      {0x06, 0x0645},  // meem
      {0x07, 0x0639},  // ain
      {0x08, 0x0644},  // lam
      {0x0B, 0x002F},  // '/'
      {0x10, 0x0030},  // '0'
      {0x11, 0x0031},  // '1'
      {0x12, 0x0032},  // '2'
      {0x13, 0x0033},  // '3'
      {0x14, 0x0034},  // '4'
      {0x15, 0x0035},  // '5'
      {0x16, 0x0036},  // '6'
      {0x17, 0x0037},  // '7'
      {0x18, 0x0038},  // '8'
      {0x19, 0x0039},  // '9'
      {0x1A, 0x002E},  // '.'
  };
  std::string cmap =
      "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
      "/CMapName /Adobe-Identity-UCS def /CMapType 2 def\n"
      "1 begincodespacerange <00> <FF> endcodespacerange\n";
  cmap += std::to_string(std::size(kMap)) + " beginbfchar\n";
  for (const CodeMapping& m : kMap) {
    cmap += "<" + HexByte(m.code, 2) + "> <" + HexByte(m.unicode, 4) + ">\n";
  }
  cmap +=
      "endbfchar\nendcmap CMapName currentdict /CMap defineresource pop end "
      "end";
  std::string widths;
  for (int i = 0; i < 256; ++i) {
    widths += "500 ";
  }
  const std::string media_box = "[0 0 " + std::to_string(page_width) + " " +
                                std::to_string(page_height) + "]";
  const std::vector<std::string> objects = {
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox " + media_box +
          " /Contents 4 0 R "
          "/Resources << /Font << /F1 5 0 R >> >> >>",
      Stream(content),
      "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /FirstChar 0 "
      "/LastChar 255 /Widths [" +
          widths + "] /ToUnicode 6 0 R >>",
      Stream(cmap),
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

void ExtractLeg023(const std::string& content, std::u16string* text) {
  SCOPED_TRACE(content);
  LoadedPage page(RawPdfTag{}, BuildLeg023Pdf(content));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  *text = page.Text();
}

}  // namespace

TEST(CPDFTextPageLeg023Test, MixedSpacedDateOnRtlLineEmitsLogicalOrder) {
  // Visual left-to-right on an RTL line: "2003/6 /22 ب ن" ->
  // logical: "ن ب 22/ 6/2003".
  const std::string content =
      "BT /F1 12 Tf 10 100 Td <12 10 10 13 0B 16 02 0B 12 12 02 05 04> Tj ET";
  std::u16string text;
  ExtractLeg023(content, &text);
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_EQ(std::u16string({0x0646, 0x0628, u' ', u'2', u'2', u'/', u' ',
                            u'6', u'/', u'2', u'0', u'0', u'3'}),
            text);
}

TEST(CPDFTextPageLeg023Test, MixedSpacedDateWithTrailingPeriodAndArabic) {
  // Visual: ".1995/3/ 19 ب ن" -> logical: "ن ب 19 /3/1995.".
  const std::string content =
      "BT /F1 12 Tf 10 100 Td <1A 11 19 19 15 0B 13 0B 02 11 19 02 05 04> "
      "Tj ET";
  std::u16string text;
  ExtractLeg023(content, &text);
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_EQ(std::u16string({0x0646, 0x0628, u' ', u'1', u'9', u' ', u'/',
                            u'3', u'/', u'1', u'9', u'9', u'5', u'.'}),
            text);
}

TEST(CPDFTextPageLeg023Test, SameRowTrailingMeemWithYearStaysIntact) {
  // Visual: "م 1996 ب ن ل" all on y = 100 -> NormalizeRtlWrapWordFragmentOnLine
  // is enabled in CloseTempLine() and must NOT swallow the same-row "م".
  const std::string content =
      "BT /F1 12 Tf 10 100 Td <06 02 11 19 19 16 02 05 04 08> Tj ET";
  std::u16string text;
  ExtractLeg023(content, &text);
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_EQ(std::u16string({0x0644, 0x0646, 0x0628, u' ', u'1', u'9', u'9',
                            u'6', u' ', 0x0645}),
            text);
}

// LEG-015 / LEG-023 Step 1 & Step 2 end-to-end CPDF_TextPage tests.
// Uses a Type3 font with distinct per-glyph vertical ink boxes (x-height,
// ascender, descender) so rotated glyphs have real non-zero widths AND distinct
// horizontal-X centers when rotated 90 degrees (causing a naive horizontal-X
// sort to scramble them by height).
namespace {

std::string BuildStep12Pdf(const std::string& content,
                           int page_width = 600,
                           int page_height = 600) {
  struct GlyphSpec {
    int code;
    int unicode;
    int y0;
    int y1;
  };
  static constexpr GlyphSpec kMap[] = {
      {0x01, 0x0627, 0, 750},     // alef (tall ascender)
      {0x02, 0x0020, 0, 100},     // space
      {0x04, 0x0646, -150, 550},  // noon (descender)
      {0x05, 0x0628, 0, 420},     // ba (short x-height)
      {0x06, 0x0645, -200, 480},  // meem (deep descender)
      {0x07, 0x0639, -180, 520},  // ain
      {0x08, 0x0644, 0, 780},     // lam (tall ascender)
      {0x10, 0x0030, 0, 700},     // '0'
      {0x11, 0x0031, 0, 680},     // '1'
      {0x12, 0x0032, 0, 700},     // '2'
      {0x13, 0x0033, 0, 700},     // '3'
      {0x14, 0x0034, 0, 700},     // '4'
      {0x15, 0x0035, 0, 700},     // '5'
      {0x16, 0x0036, 0, 700},     // '6'
      {0x17, 0x0037, 0, 700},     // '7'
  };
  std::string cmap =
      "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
      "/CMapName /Adobe-Identity-UCS def /CMapType 2 def\n"
      "1 begincodespacerange <00> <FF> endcodespacerange\n";
  cmap += std::to_string(std::size(kMap)) + " beginbfchar\n";
  for (const GlyphSpec& m : kMap) {
    cmap += "<" + HexByte(m.code, 2) + "> <" + HexByte(m.unicode, 4) + ">\n";
  }
  cmap +=
      "endbfchar\nendcmap CMapName currentdict /CMap defineresource pop end "
      "end";
  std::string widths;
  for (int i = 0; i < 256; ++i) {
    widths += "500 ";
  }
  std::string char_procs;
  std::string differences;
  std::vector<std::string> glyph_procs;
  for (const GlyphSpec& m : kMap) {
    const std::string name = "/g" + std::to_string(m.code);
    char_procs += name + " " + std::to_string(7 + glyph_procs.size()) + " 0 R ";
    differences += std::to_string(m.code) + " " + name + " ";
    const std::string proc =
        "500 0 0 " + std::to_string(m.y0) + " 500 " + std::to_string(m.y1) +
        " d1 0 " + std::to_string(m.y0) + " 500 " +
        std::to_string(m.y1 - m.y0) + " re f";
    glyph_procs.push_back(Stream(proc));
  }
  const std::string font =
      "<< /Type /Font /Subtype /Type3 /FontBBox [0 -200 500 780] /FontMatrix "
      "[0.001 0 0 0.001 0 0] /CharProcs << " +
      char_procs + ">> /Encoding << /Type /Encoding /Differences [" +
      differences + "] >> /FirstChar 0 /LastChar 255 /Widths [" + widths +
      "] /ToUnicode 6 0 R >>";
  const std::string media_box = "[0 0 " + std::to_string(page_width) + " " +
                                std::to_string(page_height) + "]";
  std::vector<std::string> objects = {
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox " + media_box +
          " /Contents 4 0 R "
          "/Resources << /Font << /F1 5 0 R >> >> >>",
      Stream(content),
      font,
      Stream(cmap),
  };
  objects.insert(objects.end(), glyph_procs.begin(), glyph_procs.end());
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

}  // namespace

// LEG-015 / LEG-023 Step 1: 90-CW rotated Arabic + digits sort along their
// baseline axis (not by horizontal X / glyph ascender height) and maintain
// LEG-022 index invariants.
TEST(CPDFTextPageLeg023Test, Rotated90CWSortsAlongBaselineAndPreservesDigits) {
  // Tm = [0 -10 10 0 x y]: baseline advances along -y_pdf.
  // Visual "100 ب ن م" -> logical "م ن ب 100".
  const std::string content =
      "BT /F1 1 Tf 0 -10 10 0 250 400 Tm <11 10 10 02 05 04 06> Tj ET";
  LoadedPage page(RawPdfTag{}, BuildStep12Pdf(content, 600, 600));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(std::u16string({0x0645, 0x0646, 0x0628, u' ', u'1', u'0', u'0'}),
            page.Text());
}

// LEG-015 / LEG-023 Step 1: 90-CCW rotated Arabic + digits sort along their
// baseline axis and maintain LEG-022 index invariants.
TEST(CPDFTextPageLeg023Test, Rotated90CCWSortsAlongBaselineAndPreservesDigits) {
  // Tm = [0 10 -10 0 x y]: baseline advances along +y_pdf.
  // Visual "25 ب ن ل" -> logical "ل ن ب 25".
  const std::string content =
      "BT /F1 1 Tf 0 10 -10 0 250 100 Tm <12 15 02 05 04 08> Tj ET";
  LoadedPage page(RawPdfTag{}, BuildStep12Pdf(content, 600, 600));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(std::u16string({0x0644, 0x0646, 0x0628, u' ', u'2', u'5'}),
            page.Text());
}

// LEG-015 Step 2: Ruled-frame cell-scoped emission + rotated margin isolation.
// Column-index cells ("1", "2", "3", "4") emit as separate cells rather than
// fusing into "4321", split-object digits inside one cell ("1"+"0" -> "10",
// LEG-007) stay joined, and a rotated margin header outside the frame stays
// isolated and readable along its rotated baseline.
TEST(CPDFTextPageLeg023Test, RuledFrameIsolatesCellsAndRotatedMarginHeader) {
  std::string content;
  // 4-column x 3-row ruled frame with a spanning super-header in Row 1:
  // x in [100..500] (cols 100..200..300..400..500),
  // y in [100..280] (rows 220..280, 160..220, 100..160).
  content += "100 280 400 0.5 re f\n";
  content += "100 220 400 0.5 re f\n";
  content += "100 160 400 0.5 re f\n";
  content += "100 100 400 0.5 re f\n";
  content += "100 100 0.5 180.5 re f\n";
  // Col divider at x=200 pauses across Row 1 (spanning super-header x=100..300).
  content += "200 220 0.5 60.5 re f\n";
  content += "200 100 0.5 60.5 re f\n";
  content += "300 100 0.5 180.5 re f\n";
  content += "400 100 0.5 180.5 re f\n";
  content += "500 100 0.5 180.5 re f\n";
  // Row 0 (y=245): column-index cells 1..4 in separate text objects.
  content += "BT /F1 10 Tf 445 245 Td <11> Tj ET\n";
  content += "BT /F1 10 Tf 345 245 Td <12> Tj ET\n";
  content += "BT /F1 10 Tf 245 245 Td <13> Tj ET\n";
  content += "BT /F1 10 Tf 145 245 Td <14> Tj ET\n";
  // Row 1 (y=185): 2 regular headers + 1 spanning super-header across x=100..300.
  content += "BT /F1 10 Tf 430 185 Td <05 04 06> Tj ET\n";
  content += "BT /F1 10 Tf 330 185 Td <08 04 05> Tj ET\n";
  content += "BT /F1 10 Tf 185 185 Td <07 06 04 02 01 08 06> Tj ET\n";
  // Row 2 (y=125): Arabic cells + LEG-007 split-object number "1" + "0" inside
  // ONE cell [300..400] (gap > 1 em so it stays joined as "10", not split).
  content += "BT /F1 10 Tf 430 125 Td <05 04> Tj ET\n";
  content += "BT /F1 10 Tf 330 125 Td <11> Tj ET\n";
  content += "BT /F1 10 Tf 348 125 Td <10> Tj ET\n";
  content += "BT /F1 10 Tf 230 125 Td <08 06> Tj ET\n";
  content += "BT /F1 10 Tf 130 125 Td <07 04> Tj ET\n";
  // Rotated 90-CW margin header outside the frame (x=40, y=320..240).
  content += "BT /F1 1 Tf 0 -10 10 0 40 320 Tm <16 17 02 05 04> Tj ET\n";

  LoadedPage page(RawPdfTag{}, BuildStep12Pdf(content, 600, 400));
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  const std::u16string text = page.Text();
  // Column index cells 1..4 must NOT fuse into "4321" or "1234".
  EXPECT_EQ(std::u16string::npos, text.find(u"4321"));
  EXPECT_EQ(std::u16string::npos, text.find(u"1234"));
  // Each column index sits on its own cell line in RTL order: 1, 2, 3, 4.
  const size_t p1 = text.find(u"1\r\n");
  const size_t p2 = text.find(u"2\r\n");
  const size_t p3 = text.find(u"3\r\n");
  const size_t p4 = text.find(u"4\r\n");
  ASSERT_NE(std::u16string::npos, p1);
  ASSERT_NE(std::u16string::npos, p2);
  ASSERT_NE(std::u16string::npos, p3);
  ASSERT_NE(std::u16string::npos, p4);
  EXPECT_LT(p1, p2);
  EXPECT_LT(p2, p3);
  EXPECT_LT(p3, p4);
  // Split-object digits inside one cell stay joined as "10" (LEG-007).
  EXPECT_NE(std::u16string::npos, text.find(u"10"));
  // Rotated margin header extracts cleanly as logical "ن ب 67".
  EXPECT_NE(std::u16string::npos,
            text.find(std::u16string({0x0646, 0x0628, u' ', u'6', u'7'})));
}

// LEG-002: End-to-end CPDF_TextPage verification that spurious spaces (stream
// U+0020, backed-over TJ phantom spaces, and synthetic visual-gap spaces)
// immediately preceding trailing `.`, `،`, `:` are removed while intentional
// label/leader patterns (`label : ......`) and opening brackets stay intact,
// preserving LEG-022 1:1 char/text index invariants.
TEST(CPDFTextPageTest, NoSpaceBeforeTrailingPunctuation) {
  // 1. Explicit stream spaces before trailing `.`, `،`, `:` on RTL Arabic lines
  //    (including a control char <0A> in `char_list_` to exercise LEG-022).
  {
    const std::string content =
        "BT /F1 12 Tf 40 160 Td <0C 02 05 04 0A 08> Tj ET\n"  // ل ن ب . -> لنب.
        "BT /F1 12 Tf 40 130 Td <1A 02 05 04 08> Tj ET\n"     // ل ن ب ، -> لنب،
        "BT /F1 12 Tf 40 100 Td <1B 02 05 04 08> Tj ET\n";    // ل ن ب : -> لنب:
    LoadedPage page(content, /*type3_font=*/true);
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    const std::u16string expected =
        std::u16string({kLam, kNoon, kBa, u'.'}) + u"\r\n" +
        std::u16string({kLam, kNoon, kBa, 0x060C}) + u"\r\n" +
        std::u16string({kLam, kNoon, kBa, u':'});
    EXPECT_EQ(expected, page.Text());
  }

  // 2. Phantom backed-over TJ space before trailing `.` (Cir_2026_10__ar.pdf
  //    pattern: `[<space> 500 <dot> <arabic...>] TJ`).
  {
    const std::string content =
        "BT /F1 12 Tf 40 140 Td [<02> 500 <0C 05 04 08>] TJ ET\n";
    LoadedPage page(content, /*type3_font=*/true);
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    EXPECT_EQ(std::u16string({kLam, kNoon, kBa, u'.'}), page.Text());
  }

  // 3. Synthetic visual-gap space between separate text objects before `.`
  //    (gap = 4 pt > 0.25 * 12 pt = 3 pt triggers visual-gap space insertion,
  //    which LEG-002 strips on emission).
  {
    const std::string content =
        "BT /F1 12 Tf 40 140 Td <0C> Tj ET\n"
        "BT /F1 12 Tf 50 140 Td <05 04 08> Tj ET\n";
    LoadedPage page(content, /*type3_font=*/true);
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    EXPECT_EQ(std::u16string({kLam, kNoon, kBa, u'.'}), page.Text());
  }

  // 4. A label keeps the space before `:`. The fill-in leader (six dots)
  //    is removed (LEG-054). Latin trailing `.` and `:` still strip their spaces.
  {
    const std::string content =
        "BT /F1 12 Tf 40 160 Td <0C 0C 0C 0C 0C 0C 02 1B 02 05 04 08> Tj ET\n"
        "BT /F1 12 Tf 40 130 Td <11 12 13 14 02 0C> Tj ET\n"  // "Bank ."
        "BT /F1 12 Tf 40 100 Td <11 12 13 14 02 1B> Tj ET\n";  // "Bank :"
    LoadedPage page(content, /*type3_font=*/true);
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    const std::u16string expected =
        std::u16string({kLam, kNoon, kBa}) + u" :\r\nBank.\r\nBank:";
    EXPECT_EQ(expected, page.Text());
  }
}

namespace {

std::string EncodeUtf16BeHex(const std::u16string& text) {
  std::string hex = "<FEFF";
  for (char16_t unit : text) {
    hex += HexByte(static_cast<int>(unit), 4);
  }
  hex += ">";
  return hex;
}

// Builds a one-page PDF with a Form XObject `/Fm1` (containing `form_content`)
// invoked by `page_content`. Uses the same Type3 font (`kCodeMap`) as
// `BuildPdf` so glyph rects have real page-space boxes. Optionally adds an
// indirect `/Properties << /P1 << /ActualText ... >> >>` resource dictionary
// for testing repeated Form XObject draws with shared marked-content dicts.
std::string BuildFormXObjectPdf(const std::string& form_content,
                                const std::string& page_content,
                                const std::u16string& shared_actual_text = {}) {
  std::string widths;
  for (int i = 0; i < 256; ++i) {
    widths += "500 ";
  }
  std::vector<std::string> glyph_procs;
  std::string char_procs;
  std::string differences;
  // Fixed objects:
  //   1 Catalog, 2 Pages, 3 Page, 4 PageContents, 5 Font, 6 ToUnicode,
  //   7 Form XObject /Fm1, 8 Properties dict (when shared_actual_text non-empty).
  const size_t first_glyph_obj = shared_actual_text.empty() ? 8 : 9;
  for (const CodeMapping& mapping : kCodeMap) {
    if (mapping.code == 0x0A) {
      continue;
    }
    const std::string name = "/g" + std::to_string(mapping.code);
    char_procs += name + " " +
                  std::to_string(first_glyph_obj + glyph_procs.size()) +
                  " 0 R ";
    differences += std::to_string(mapping.code) + " " + name + " ";
    glyph_procs.push_back(Stream("500 0 0 0 500 700 d1 0 0 500 700 re f"));
  }
  const std::string font =
      "<< /Type /Font /Subtype /Type3 /FontBBox [0 0 500 700] /FontMatrix "
      "[0.001 0 0 0.001 0 0] /CharProcs << " +
      char_procs + ">> /Encoding << /Type /Encoding /Differences [" +
      differences + "] >> /FirstChar 0 /LastChar 255 /Widths [" + widths +
      "] /ToUnicode 6 0 R >>";
  const std::string form_resources =
      shared_actual_text.empty()
          ? "<< /Font << /F1 5 0 R >> >>"
          : "<< /Font << /F1 5 0 R >> /Properties << /P1 8 0 R >> >>";
  const std::string form_stream =
      "<< /Type /XObject /Subtype /Form /BBox [0 0 200 40] /Resources " +
      form_resources + " /Length " + std::to_string(form_content.size()) +
      " >>\nstream\n" + form_content + "\nendstream";

  std::vector<std::string> objects = {
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 200] /Contents 4 0 R "
      "/Resources << /Font << /F1 5 0 R >> /XObject << /Fm1 7 0 R >> >> >>",
      Stream(page_content),
      font,
      Stream(BuildToUnicodeCMap()),
      form_stream,
  };
  if (!shared_actual_text.empty()) {
    objects.push_back("<< /ActualText " + EncodeUtf16BeHex(shared_actual_text) +
                      " >>");
  }
  objects.insert(objects.end(), glyph_procs.begin(), glyph_procs.end());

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

}  // namespace

// LEG-018: UTF-16 surrogate pairs adjacent to Arabic /ActualText spans and
// digits remain atomic (high surrogate before low surrogate) and preserve
// logical order + LEG-022 index invariants.
TEST(CPDFTextPageLeg018Test, SurrogatePairsAdjacentToArabicActualText) {
  const std::u16string kGrin = {0xD83D, 0xDE00};  // 😀 U+1F600
  const std::u16string kPage = {0xD83D, 0xDCC4};  // 📄 U+1F4C4
  const std::u16string kScales = {0x2696, 0xFE0F};  // ⚖️ U+2696 U+FE0F
  const std::u16string kWord = {kLam, kNoon, kBa};

  // 1. Single /ActualText spans combining Arabic, surrogate pairs, variation
  //    selectors, and digits in every relative position (c002_emoji_a style).
  const std::vector<std::u16string> single_span_cases = {
      kWord + u" " + kGrin + u" 100",
      kPage + u" " + kWord,
      u"100 " + kGrin + u" " + kWord,
      kWord + u" 100 " + kPage,
      kWord + u" " + kScales + u" 100",
  };
  for (const std::u16string& expected : single_span_cases) {
    const std::string content =
        "/Span << /ActualText " + EncodeUtf16BeHex(expected) +
        " >> BDC BT /F1 12 Tf 40 120 Td <11 12 13 14 11 12> Tj ET EMC";
    LoadedPage page(content, /*type3_font=*/true);
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    EXPECT_EQ(expected, page.Text());
  }

  // 2. Separate adjacent /ActualText objects on one line (emoji span adjacent
  //    to Arabic span + digits) and an emoji+digits /ActualText line on the
  //    same RTL page (c002_emoji_b style).
  {
    const std::string content =
        // Line 1 (y=150): visual left->right: "100" at x=40, "😀" at x=80,
        // Arabic "لنب" at x=120 -> logical "لنب 😀 100".
        "BT /F1 12 Tf 40 150 Td <0B 15 15> Tj ET\n"
        "/Span << /ActualText " +
        EncodeUtf16BeHex(kGrin) +
        " >> BDC BT /F1 12 Tf 80 150 Td <11> Tj ET EMC\n"
        "/Span << /ActualText " +
        EncodeUtf16BeHex(kWord) +
        " >> BDC BT /F1 12 Tf 120 150 Td <11 12 13> Tj ET EMC\n"
        // Line 2 (y=110): /ActualText "📄 100" on an already-RTL page.
        "/Span << /ActualText " +
        EncodeUtf16BeHex(kPage + u" 100") +
        " >> BDC BT /F1 12 Tf 40 110 Td <11 12 13 14> Tj ET EMC\n";
    LoadedPage page(content, /*type3_font=*/true);
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    const std::u16string expected =
        kWord + u" " + kGrin + u" 100\r\n" + kPage + u" 100";
    EXPECT_EQ(expected, page.Text());
  }
}

// LEG-020: Form XObjects drawn repeatedly across vertical offsets must emit
// separate lines rather than merging onto one line and doubling/interleaving
// characters, while keeping same-line Form XObject runs intact.
TEST(CPDFTextPageLeg020Test, RepeatedFormXObjectDrawsDoNotMergeOrDouble) {
  // 1. Latin Form XObject ("Bank") drawn at three vertical offsets
  //    (c008_forms_latin style).
  {
    const std::string form = "BT /F1 12 Tf 0 0 Td <11 12 13 14> Tj ET";
    const std::string page_stream =
        "q 1 0 0 1 40 160 cm /Fm1 Do Q\n"
        "q 1 0 0 1 40 130 cm /Fm1 Do Q\n"
        "q 1 0 0 1 40 100 cm /Fm1 Do Q\n";
    LoadedPage page(RawPdfTag{}, BuildFormXObjectPdf(form, page_stream));
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    EXPECT_EQ(u"Bank\r\nBank\r\nBank", page.Text());
  }

  // 2. Arabic Form XObject ("لنب") drawn at three vertical offsets
  //    (c008_forms_arabic style).
  {
    const std::string form = "BT /F1 12 Tf 0 0 Td <05 04 08> Tj ET";
    const std::string page_stream =
        "q 1 0 0 1 40 160 cm /Fm1 Do Q\n"
        "q 1 0 0 1 40 130 cm /Fm1 Do Q\n"
        "q 1 0 0 1 40 100 cm /Fm1 Do Q\n";
    LoadedPage page(RawPdfTag{}, BuildFormXObjectPdf(form, page_stream));
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    const std::u16string word = {kLam, kNoon, kBa};
    EXPECT_EQ(word + u"\r\n" + word + u"\r\n" + word, page.Text());
  }

  // 3. Legitimate same-line Form XObject placements stay on one line, while a
  //    lower placement starts a new line.
  {
    const std::string form = "BT /F1 12 Tf 0 0 Td <11 12 13 14> Tj ET";
    const std::string page_stream =
        "q 1 0 0 1 40 150 cm /Fm1 Do Q\n"
        "q 1 0 0 1 110 150 cm /Fm1 Do Q\n"
        "q 1 0 0 1 40 110 cm /Fm1 Do Q\n";
    LoadedPage page(RawPdfTag{}, BuildFormXObjectPdf(form, page_stream));
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    EXPECT_EQ(u"Bank Bank\r\nBank", page.Text());
  }

  // 4. Repeated Form XObject referencing a shared indirect /Properties
  //    /ActualText dictionary emits both lines instead of dropping the second.
  {
    const std::u16string word = {kLam, kNoon, kBa};
    const std::string form =
        "/Span /P1 BDC BT /F1 12 Tf 0 0 Td <11 12 13> Tj ET EMC";
    const std::string page_stream =
        "q 1 0 0 1 40 160 cm /Fm1 Do Q\n"
        "q 1 0 0 1 40 120 cm /Fm1 Do Q\n";
    LoadedPage page(RawPdfTag{},
                    BuildFormXObjectPdf(form, page_stream, word));
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    EXPECT_EQ(word + u"\r\n" + word, page.Text());
  }

  // 5. A Form XObject drawn over itself (overprint / fake bold) must not
  //    double its glyphs, whatever the text length. The per-glyph duplicate
  //    check only sees the last 7 glyphs, so "Bank Bank mean" used to come out
  //    as "BBaannkk BBaannkk mmeeaann". Exact and slightly offset repeats are
  //    both duplicates.
  {
    const std::string latin =
        "BT /F1 12 Tf 0 0 Td <11 12 13 14 02 11 12 13 14 02 16 17 12 13> Tj ET";
    const std::string arabic =
        "BT /F1 12 Tf 0 0 Td <05 04 08 02 08 04 05 02 05 04 08 02 08 04 05> "
        "Tj ET";
    for (const char* second_offset :
         {"40 160", "40.5 160", "41 160", "40 161"}) {
      const std::string page_stream =
          "q 1 0 0 1 40 160 cm /Fm1 Do Q\n"
          "q 1 0 0 1 " + std::string(second_offset) + " cm /Fm1 Do Q\n";
      SCOPED_TRACE(second_offset);
      LoadedPage once(RawPdfTag{},
                      BuildFormXObjectPdf(latin, "q 1 0 0 1 40 160 cm /Fm1 Do Q"));
      LoadedPage twice(RawPdfTag{}, BuildFormXObjectPdf(latin, page_stream));
      ASSERT_TRUE(once.ok());
      ASSERT_TRUE(twice.ok());
      ExpectIndexInvariants(twice);
      EXPECT_EQ(u"Bank Bank mean", once.Text());
      EXPECT_EQ(once.Text(), twice.Text());

      LoadedPage arabic_once(
          RawPdfTag{},
          BuildFormXObjectPdf(arabic, "q 1 0 0 1 40 160 cm /Fm1 Do Q"));
      LoadedPage arabic_twice(RawPdfTag{},
                              BuildFormXObjectPdf(arabic, page_stream));
      ASSERT_TRUE(arabic_once.ok());
      ASSERT_TRUE(arabic_twice.ok());
      ExpectIndexInvariants(arabic_twice);
      EXPECT_EQ(arabic_once.Text(), arabic_twice.Text());
    }
  }

  // 6. Placements that are a full word apart are real repeats and both stay.
  {
    const std::string latin =
        "BT /F1 12 Tf 0 0 Td <11 12 13 14 02 11 12 13 14 02 16 17 12 13> Tj ET";
    const std::string page_stream =
        "q 1 0 0 1 20 160 cm /Fm1 Do Q\n"
        "q 1 0 0 1 220 160 cm /Fm1 Do Q\n";
    LoadedPage page(RawPdfTag{}, BuildFormXObjectPdf(latin, page_stream));
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    EXPECT_EQ(u"Bank Bank mean Bank Bank mean", page.Text());
  }
}

// LEG-018: a glyph whose /ToUnicode destination is a surrogate pair puts both
// UTF-16 units in the text. The pair must stay high-then-low next to Arabic
// letters, digits and spaces, however the RTL pass reorders its neighbours.
TEST(CPDFTextPageLeg018Test, SurrogateGlyphStaysAtomicInRtlLines) {
  const std::u16string kGrin = {0xD83D, 0xDE00};
  const std::u16string kLamS = {kLam};
  const std::u16string kNoonBa = {kNoon, kBa};
  struct Case {
    const char* codes;  // visual left to right
    std::u16string expected;
  };
  const Case cases[] = {
      {"05 04 1C 08", kLamS + kGrin + kNoonBa},
      {"1C 05 04 08", std::u16string({kLam, kNoon, kBa}) + kGrin},
      {"05 04 08 1C", kGrin + std::u16string({kLam, kNoon, kBa})},
      {"05 04 02 1C 02 08", kLamS + u" " + kGrin + u" " + kNoonBa},
      {"05 1C 1C 08", kLamS + kGrin + kGrin + std::u16string({kBa})},
      {"05 04 1C 0B 15 15 08", kLamS + u"100" + kGrin + kNoonBa},
      {"11 12 1C 13 14", u"Ba" + kGrin + u"nk"},
      {"11 12 02 1C 02 05 04 08",
       std::u16string({kLam, kNoon, kBa}) + u" " + kGrin + u" Ba"},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(c.codes);
    const std::string content = std::string("BT /F1 12 Tf 40 120 Td <") +
                                c.codes + "> Tj ET";
    LoadedPage page(content, /*type3_font=*/true);
    ASSERT_TRUE(page.ok());
    ExpectIndexInvariants(page);
    EXPECT_EQ(c.expected, page.Text());
  }
}

// LEG-052: a single Arabic glyph shifted 3.36pt or 5.76pt off the baseline
// stays on the word. A 14pt row pitch is still its own line.
TEST(CPDFTextPageLeg052Test, ShiftedSingleGlyphStaysWithWord) {
  const std::string drifted =
      "BT /F1 12 Tf 1 0 0 1 80 100 Tm <05> Tj ET "
      "BT /F1 12 Tf 1 0 0 1 92 103.36 Tm <04> Tj ET "
      "BT /F1 12 Tf 1 0 0 1 104 100 Tm <08> Tj ET "
      "BT /F1 12 Tf 1 0 0 1 116 105.76 Tm <05> Tj ET";
  LoadedPage drifted_page(drifted, /*type3_font=*/true);
  ASSERT_TRUE(drifted_page.ok());
  ExpectIndexInvariants(drifted_page);
  const std::u16string drifted_text = drifted_page.Text();
  EXPECT_EQ(std::u16string::npos, drifted_text.find(u'\n'));
  EXPECT_EQ(std::u16string::npos, drifted_text.find(u'\r'));
  EXPECT_NE(std::u16string::npos, drifted_text.find(kNoon));
  EXPECT_NE(std::u16string::npos, drifted_text.find(kLam));

  const std::string rows =
      "BT /F1 12 Tf 1 0 0 1 80 100 Tm <05> Tj ET "
      "BT /F1 12 Tf 1 0 0 1 92 100 Tm <04> Tj ET "
      "BT /F1 12 Tf 1 0 0 1 80 86 Tm <08> Tj ET "
      "BT /F1 12 Tf 1 0 0 1 92 86 Tm <05> Tj ET";
  LoadedPage row_page(rows, /*type3_font=*/true);
  ASSERT_TRUE(row_page.ok());
  EXPECT_NE(std::u16string::npos, row_page.Text().find(u'\n'));
}

namespace {

bool LineContainsBoth(const std::u16string& text,
                       char16_t first,
                       char16_t second) {
  size_t start = 0;
  while (start <= text.size()) {
    const size_t end = text.find(u'\n', start);
    const size_t stop = end == std::u16string::npos ? text.size() : end;
    const std::u16string line = text.substr(start, stop - start);
    if (line.find(first) != std::u16string::npos &&
        line.find(second) != std::u16string::npos) {
      return true;
    }
    if (end == std::u16string::npos) {
      break;
    }
    start = end + 1;
    if (start < text.size() && text[start] == u'\r') {
      // Lines are "\r\n". find() above matches '\n' only.
    }
  }
  return false;
}

}  // namespace

// pdf29: the shifted noon is a one-glyph object, and the next object is the
// space 4.44pt below it. The Y-queue would close the noon before the word
// is queued. The far letter on the previous baseline must stay its own line.
TEST(CPDFTextPageLeg052Test, ShiftedGlyphBeforeSpaceStaysWithWord) {
  // The far glyph is Latin, so the 1-3 letter Arabic tail gate cannot pull
  // the noon back onto that baseline. The space 4.44pt below the noon is
  // what used to close it.
  const std::string content =
      "BT /F1 12 Tf 40 100 Td <11> Tj "
      "80 3.36 Td <04> Tj "
      "4.8 -4.44 Td <02> Tj "
      "8 1.08 Td <08> Tj ET";
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  const std::u16string text = page.Text();
  EXPECT_TRUE(LineContainsBoth(text, kNoon, kLam));
  EXPECT_FALSE(LineContainsBoth(text, u'B', kNoon));
}

// pdf29 reh: the queue tail is a far glyph, and the letter 12.84pt beside
// the shifted glyph is earlier in the queue. A 14pt drop is still a new line.
TEST(CPDFTextPageLeg052Test, ShiftedGlyphBesideQueuedNeighborStays) {
  const std::string beside =
      "BT /F1 12 Tf 200 100 Td <08> Tj "
      "-107.16 0 Td <05> Tj "
      "12.84 5.76 Td <04> Tj "
      "-6.36 -5.76 Td <08> Tj ET";
  LoadedPage beside_page(beside, /*type3_font=*/true);
  ASSERT_TRUE(beside_page.ok());
  ExpectIndexInvariants(beside_page);
  EXPECT_TRUE(LineContainsBoth(beside_page.Text(), kNoon, kBa));

  const std::string dropped =
      "BT /F1 12 Tf 80 100 Td <04> Tj "
      "4.8 -14 Td <02> Tj "
      "8 0 Td <08> Tj ET";
  LoadedPage dropped_page(dropped, /*type3_font=*/true);
  ASSERT_TRUE(dropped_page.ok());
  EXPECT_FALSE(LineContainsBoth(dropped_page.Text(), kNoon, kLam));
}

// The raised glyph's origin sits a few points to the right of the letter it
// belongs on the left of. Logical order is the RTL reverse of that corrected
// visual order: ba, lam, noon.
TEST(CPDFTextPageLeg052Test, ShiftedGlyphSortsLeftOfBaselineNeighbor) {
  const std::string content =
      "BT /F1 12 Tf 100 100 Td <08> Tj "
      "3 3.36 Td <04> Tj "
      "9 -3.36 Td <05> Tj ET";
  LoadedPage page(content, /*type3_font=*/true);
  ASSERT_TRUE(page.ok());
  ExpectIndexInvariants(page);
  EXPECT_EQ(std::u16string({kBa, kSpace, kLam, kNoon}), page.Text());
}
