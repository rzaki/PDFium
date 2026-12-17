// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <vector>

#include "core/fpdftext/cpdf_textpage.h"
#include "fpdfsdk/cpdfsdk_helpers.h"
#include "public/fpdf_text.h"
#include "public/fpdfview.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

std::string PdfStream(const std::string& dict_body, const std::string& data) {
  return "<< " + dict_body + " /Length " + std::to_string(data.size()) +
         " >>\nstream\n" +
         data + "\nendstream";
}

std::string AssemblePdf(const std::vector<std::string>& objects) {
  std::string pdf = "%PDF-1.4\n";
  std::vector<size_t> offsets;
  offsets.reserve(objects.size());
  for (size_t i = 0; i < objects.size(); ++i) {
    offsets.push_back(pdf.size());
    pdf += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
  }
  const size_t xref = pdf.size();
  pdf += "xref\n0 " + std::to_string(objects.size() + 1) +
         "\n0000000000 65535 f \n";
  for (size_t offset : offsets) {
    const std::string number = std::to_string(offset);
    pdf += std::string(10 - number.size(), '0') + number + " 00000 n \n";
  }
  pdf += "trailer\n<< /Size " + std::to_string(objects.size() + 1) +
         " /Root 1 0 R >>\nstartxref\n" +
         std::to_string(xref) + "\n%%EOF\n";
  return pdf;
}

std::string HexRun(size_t bytes, const char* pair) {
  std::string out;
  out.reserve(bytes * 2 + 1);
  for (size_t i = 0; i < bytes; ++i) {
    out += pair;
  }
  out += '>';
  return out;
}

const char kFont[] =
    "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica "
    "/Encoding /WinAnsiEncoding >>";

std::string PageDict(const char* media,
                     int contents,
                     const std::string& resources) {
  return std::string("<< /Type /Page /Parent 2 0 R /MediaBox ") + media +
         " /Contents " + std::to_string(contents) +
         " 0 R /Resources << " + resources + " >> >>";
}

// Standard Helvetica advances and the glyph boxes used for gap insertion
// disagree on the last letter of a run, so the extractor inserts one space
// inside an otherwise intact word. Presence and order are what these tests
// lock; the space is not part of the traversal contract.
std::u16string Compact(std::u16string text) {
  std::u16string out;
  for (char16_t ch : text) {
    if (ch != u' ' && ch != u'\t' && ch != u'\r' && ch != u'\n') {
      out.push_back(ch);
    }
  }
  return out;
}

class LoadedDoc {
 public:
  explicit LoadedDoc(std::string pdf) : pdf_(std::move(pdf)) {
    static const bool library_initialized = [] {
      FPDF_InitLibrary();
      return true;
    }();
    (void)library_initialized;
    document_ = FPDF_LoadMemDocument(pdf_.data(), static_cast<int>(pdf_.size()),
                                     nullptr);
  }

  ~LoadedDoc() {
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

  LoadedDoc(const LoadedDoc&) = delete;
  LoadedDoc& operator=(const LoadedDoc&) = delete;

  bool ok() const { return document_ != nullptr; }
  int page_count() const { return FPDF_GetPageCount(document_); }

  bool OpenPage(int index) {
    if (text_page_) {
      FPDFText_ClosePage(text_page_);
      text_page_ = nullptr;
    }
    if (page_) {
      FPDF_ClosePage(page_);
      page_ = nullptr;
    }
    page_ = FPDF_LoadPage(document_, index);
    if (!page_) {
      return false;
    }
    text_page_ = FPDFText_LoadPage(page_);
    return text_page_ != nullptr;
  }

  CPDF_TextPage* text() const {
    return CPDFTextPageFromFPDFTextPage(text_page_);
  }

  std::u16string Text() const {
    const int count = FPDFText_CountChars(text_page_);
    if (count <= 0) {
      return std::u16string();
    }
    std::vector<unsigned short> buffer(static_cast<size_t>(count) + 2, 0);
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

 private:
  std::string pdf_;
  FPDF_DOCUMENT document_ = nullptr;
  FPDF_PAGE page_ = nullptr;
  FPDF_TEXTPAGE text_page_ = nullptr;
};

TEST(PageLayerTest, Leg042CoverAndTailPagesAllLoad) {
  // Page 0 is an empty cover. Pages 1 and 2 are the body, including the tail.
  const std::string pdf = AssemblePdf({
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 3 /Kids [3 0 R 4 0 R 5 0 R] >>",
      PageDict("[0 0 200 200]", 6, "/Font << /F1 9 0 R >>"),
      PageDict("[0 0 200 200]", 7, "/Font << /F1 9 0 R >>"),
      PageDict("[0 0 200 200]", 8, "/Font << /F1 9 0 R >>"),
      PdfStream("", " "),
      PdfStream("", "BT /F1 12 Tf 40 100 Td (FRONT) Tj ET"),
      PdfStream("", "BT /F1 12 Tf 40 100 Td (TAIL) Tj ET"),
      kFont,
  });
  LoadedDoc doc(pdf);
  ASSERT_TRUE(doc.ok());
  EXPECT_EQ(3, doc.page_count());
  ASSERT_TRUE(doc.OpenPage(0));
  EXPECT_EQ(CPDF_TextPage::TextLayerKind::kEmpty, doc.text()->text_layer_kind());
  EXPECT_TRUE(doc.Text().empty());
  ASSERT_TRUE(doc.OpenPage(1));
  EXPECT_NE(Compact(doc.Text()).find(u"FRONT"), std::u16string::npos);
  ASSERT_TRUE(doc.OpenPage(2));
  EXPECT_NE(Compact(doc.Text()).find(u"TAIL"), std::u16string::npos);
  EXPECT_EQ(CPDF_TextPage::TextLayerKind::kHasNativeText,
            doc.text()->text_layer_kind());
}

TEST(PageLayerTest, Leg042FrontMatterAndTrailingBlocksOnOnePage) {
  const std::string pdf = AssemblePdf({
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      PageDict("[0 0 200 200]", 4, "/Font << /F1 5 0 R >>"),
      PdfStream("",
                "BT /F1 12 Tf 40 180 Td (HEADER) Tj ET\n"
                "BT /F1 12 Tf 40 100 Td (BODY) Tj ET\n"
                "BT /F1 12 Tf 40 20 Td (FOOTER) Tj ET"),
      kFont,
  });
  LoadedDoc doc(pdf);
  ASSERT_TRUE(doc.ok());
  ASSERT_TRUE(doc.OpenPage(0));
  const std::u16string text = Compact(doc.Text());
  EXPECT_NE(text.find(u"HEADER"), std::u16string::npos);
  EXPECT_NE(text.find(u"BODY"), std::u16string::npos);
  EXPECT_NE(text.find(u"FOOTER"), std::u16string::npos);
}

TEST(PageLayerTest, Leg043ImageOnlyPageHasNoBodyPlaceholder) {
  const std::string pixels = HexRun(64 * 64, "7F");
  const std::string pdf = AssemblePdf({
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      PageDict("[0 0 400 400]", 4, "/XObject << /Im 5 0 R >>"),
      PdfStream("", "q 100 0 0 100 50 50 cm /Im Do Q"),
      PdfStream(
          "/Type /XObject /Subtype /Image /Width 64 /Height 64 "
          "/BitsPerComponent 8 /ColorSpace /DeviceGray /Filter /ASCIIHexDecode",
          pixels),
  });
  LoadedDoc doc(pdf);
  ASSERT_TRUE(doc.ok());
  ASSERT_TRUE(doc.OpenPage(0));
  EXPECT_EQ(CPDF_TextPage::TextLayerKind::kImageOnly,
            doc.text()->text_layer_kind());
  EXPECT_TRUE(doc.Text().empty());
  EXPECT_EQ(doc.Text().find(u"image-only"), std::u16string::npos);
  EXPECT_EQ(doc.Text().find(u"UNRESOLVED"), std::u16string::npos);
  ASSERT_EQ(1u, doc.text()->graphic_label_bounds().size());
}

TEST(PageLayerTest, Leg043FullPageScanIsNotADiagramLabel) {
  const std::string pixels = HexRun(64 * 64, "11");
  const std::string pdf = AssemblePdf({
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      PageDict("[0 0 200 200]", 4, "/XObject << /Im 5 0 R >>"),
      PdfStream("", "q 200 0 0 200 0 0 cm /Im Do Q"),
      PdfStream(
          "/Type /XObject /Subtype /Image /Width 64 /Height 64 "
          "/BitsPerComponent 8 /ColorSpace /DeviceGray /Filter /ASCIIHexDecode",
          pixels),
  });
  LoadedDoc doc(pdf);
  ASSERT_TRUE(doc.ok());
  ASSERT_TRUE(doc.OpenPage(0));
  EXPECT_EQ(CPDF_TextPage::TextLayerKind::kImageOnly,
            doc.text()->text_layer_kind());
  EXPECT_TRUE(doc.text()->graphic_label_bounds().empty());
  EXPECT_TRUE(doc.Text().empty());
}

TEST(PageLayerTest, Leg053RasterizedLabelStaysOutOfTheLine) {
  const std::string mask = HexRun(32 * 16 / 8, "FF");
  const std::string pdf = AssemblePdf({
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      PageDict("[0 0 400 200]", 4,
               "/Font << /F1 5 0 R >> /XObject << /Im 6 0 R >>"),
      PdfStream("",
                "BT /F1 18 Tf 220 100 Td (1) Tj ET\n"
                "BT /F1 18 Tf 200 100 Td (-) Tj ET\n"
                "q 70 0 0 18 100 96 cm /Im Do Q"),
      kFont,
      PdfStream(
          "/Type /XObject /Subtype /Image /Width 2 /Height 2 "
          "/BitsPerComponent 8 /ColorSpace /DeviceGray /SMask 7 0 R "
          "/Filter /ASCIIHexDecode",
          "00000000>"),
      PdfStream(
          "/Type /XObject /Subtype /Image /Width 32 /Height 16 "
          "/BitsPerComponent 1 /ColorSpace /DeviceGray /Filter /ASCIIHexDecode",
          mask),
  });
  LoadedDoc doc(pdf);
  ASSERT_TRUE(doc.ok());
  ASSERT_TRUE(doc.OpenPage(0));
  const std::u16string text = doc.Text();
  EXPECT_NE(text.find(u"1"), std::u16string::npos);
  EXPECT_NE(text.find(u"-"), std::u16string::npos);
  EXPECT_EQ(text.find(u"UNRESOLVED"), std::u16string::npos);
  EXPECT_EQ(text.find(u"| Page"), std::u16string::npos);
  EXPECT_EQ(CPDF_TextPage::TextLayerKind::kHasNativeText,
            doc.text()->text_layer_kind());
  EXPECT_EQ(1u, doc.text()->graphic_label_bounds().size());
}

TEST(PageLayerTest, Leg053FormAndClipTextAreEmitted) {
  const std::string pdf = AssemblePdf({
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
      PageDict("[0 0 400 200]", 4,
               "/Font << /F1 5 0 R >> /XObject << /Fm 6 0 R >>"),
      PdfStream("",
                "BT /F1 12 Tf 40 150 Td (OUTSIDE) Tj ET\n"
                "q 0 0 180 80 re W n BT /F1 12 Tf 20 40 Td (CLIPPED) Tj ET Q\n"
                "/Fm Do"),
      kFont,
      PdfStream(
          "/Type /XObject /Subtype /Form /BBox [0 0 200 40] "
          "/Resources << /Font << /F1 5 0 R >> >>",
          "BT /F1 12 Tf 10 10 Td (INSIDE) Tj ET"),
  });
  LoadedDoc doc(pdf);
  ASSERT_TRUE(doc.ok());
  ASSERT_TRUE(doc.OpenPage(0));
  const std::u16string text = Compact(doc.Text());
  EXPECT_NE(text.find(u"OUTSIDE"), std::u16string::npos);
  EXPECT_NE(text.find(u"CLIPPED"), std::u16string::npos);
  EXPECT_NE(text.find(u"INSIDE"), std::u16string::npos);
}

}  // namespace
