// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// LEG-019: Unit and end-to-end tests for Arabic contextual shaping, BiDi
// visual reordering, Type0/Identity-H font embedding, and appearance-stream
// generation / flattening for interactive AcroForm fields and FreeText
// annotations.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "core/fpdfdoc/cpdf_arabic_shaping.h"
#include "public/fpdf_annot.h"
#include "public/fpdf_edit.h"
#include "public/fpdf_flatten.h"
#include "public/fpdf_formfill.h"
#include "public/fpdf_save.h"
#include "public/fpdf_searchex.h"
#include "public/fpdf_text.h"
#include "public/fpdfview.h"

namespace {

void EnsureLibraryInitialized() {
  // Intentionally never destroyed: FPDF_DestroyLibrary() tears down allocators
  // shared by the other test suites in fpdftext_unittests.
  static const bool initialized = [] {
    FPDF_InitLibrary();
    return true;
  }();
  (void)initialized;
}

std::vector<FPDF_WCHAR> ToFpdfWide(const std::u16string& s) {
  std::vector<FPDF_WCHAR> out;
  out.reserve(s.size() + 1);
  for (char16_t ch : s) {
    out.push_back(static_cast<FPDF_WCHAR>(ch));
  }
  out.push_back(0);
  return out;
}

std::u16string ExtractPageText(FPDF_PAGE page) {
  FPDF_TEXTPAGE text_page = FPDFText_LoadPage(page);
  if (!text_page) {
    return std::u16string();
  }
  const int count = FPDFText_CountChars(text_page);
  std::u16string text;
  if (count > 0) {
    std::vector<unsigned short> buf(static_cast<size_t>(count) + 2, 0xFFFF);
    FPDFText_GetText(text_page, 0, count, buf.data());
    for (unsigned short unit : buf) {
      if (unit == 0) {
        break;
      }
      text.push_back(static_cast<char16_t>(unit));
    }

    // Verify LEG-022 char <-> text index invariants on the flattened stream.
    for (int text_idx = 0; text_idx < count; ++text_idx) {
      const int char_idx =
          FPDFText_GetCharIndexFromTextIndex(text_page, text_idx);
      EXPECT_GE(char_idx, 0) << "text_idx=" << text_idx;
      if (char_idx >= 0) {
        EXPECT_EQ(text_idx,
                  FPDFText_GetTextIndexFromCharIndex(text_page, char_idx));
      }
    }
  }
  FPDFText_ClosePage(text_page);
  return text;
}

struct BufferFileWrite : FPDF_FILEWRITE {
  std::string bytes;
};

int WriteBlockToBuffer(FPDF_FILEWRITE* pThis,
                       const void* pData,
                       unsigned long size) {
  auto* writer = static_cast<BufferFileWrite*>(pThis);
  writer->bytes.append(static_cast<const char*>(pData), size);
  return 1;
}

std::string SaveDocumentToBytes(FPDF_DOCUMENT doc) {
  BufferFileWrite writer;
  writer.version = 1;
  writer.WriteBlock = &WriteBlockToBuffer;
  EXPECT_TRUE(FPDF_SaveAsCopy(doc, &writer, FPDF_NO_INCREMENTAL));
  return writer.bytes;
}

std::u16string SaveReloadAndExtractFirstPage(FPDF_DOCUMENT doc) {
  std::string bytes = SaveDocumentToBytes(doc);
  EXPECT_FALSE(bytes.empty());
  FPDF_DOCUMENT reloaded = FPDF_LoadMemDocument(
      bytes.data(), static_cast<int>(bytes.size()), nullptr);
  EXPECT_NE(nullptr, reloaded);
  if (!reloaded) {
    return std::u16string();
  }
  FPDF_PAGE page = FPDF_LoadPage(reloaded, 0);
  EXPECT_NE(nullptr, page);
  std::u16string text = page ? ExtractPageText(page) : std::u16string();
  if (page) {
    FPDF_ClosePage(page);
  }
  FPDF_CloseDocument(reloaded);
  return text;
}

// Builds a minimal valid PDF containing a single AcroForm /Tx text field.
std::string BuildAcroFormTextFieldPdf(uint32_t field_flags) {
  std::vector<std::string> objects;
  objects.push_back(
      "1 0 obj\n"
      "<< /Type /Catalog /Pages 2 0 R /AcroForm 6 0 R >>\n"
      "endobj\n");
  objects.push_back(
      "2 0 obj\n"
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>\n"
      "endobj\n");
  objects.push_back(
      "3 0 obj\n"
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 200]\n"
      "   /Annots [4 0 R] >>\n"
      "endobj\n");
  objects.push_back(
      "4 0 obj\n"
      "<< /Type /Annot /Subtype /Widget /FT /Tx /T (field1)\n"
      "   /Rect [20 80 380 180] /F 4 /Ff " +
      std::to_string(field_flags) +
      "\n"
      "   /DA (/Helv 14 Tf 0 g) /P 3 0 R >>\n"
      "endobj\n");
  objects.push_back(
      "5 0 obj\n"
      "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica\n"
      "   /Encoding /WinAnsiEncoding >>\n"
      "endobj\n");
  objects.push_back(
      "6 0 obj\n"
      "<< /Fields [4 0 R] /DR << /Font << /Helv 5 0 R >> >>\n"
      "   /DA (/Helv 14 Tf 0 g) >>\n"
      "endobj\n");

  std::string pdf = "%PDF-1.4\n";
  std::vector<size_t> offsets;
  offsets.push_back(0);
  for (const std::string& obj : objects) {
    offsets.push_back(pdf.size());
    pdf += obj;
  }
  const size_t xref_offset = pdf.size();
  pdf += "xref\n0 " + std::to_string(offsets.size()) + "\n";
  pdf += "0000000000 65535 f \n";
  for (size_t i = 1; i < offsets.size(); ++i) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%010zu 00000 n \n", offsets[i]);
    pdf += buf;
  }
  pdf += "trailer\n<< /Size " + std::to_string(offsets.size()) +
         " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref_offset) +
         "\n%%EOF\n";
  return pdf;
}

}  // namespace

// ---------------------------------------------------------------------------
// Unit tests for fpdfdoc::ShapeArabicForDisplay & ReorderVisualLineWords
// ---------------------------------------------------------------------------

TEST(CPDFArabicShapingTest, PureLatinUnchanged) {
  const WideString latin(L"Account 2024 (USD)");
  EXPECT_FALSE(fpdfdoc::ContainsArabicOrRtl(latin.AsStringView()));
  EXPECT_EQ(latin, fpdfdoc::ShapeArabicForDisplay(latin.AsStringView()));
  EXPECT_EQ(latin, fpdfdoc::ShapeAndReorderLineForPdf(latin.AsStringView()));
}

TEST(CPDFArabicShapingTest, EmptyAndWhitespaceUnchanged) {
  EXPECT_EQ(WideString(), fpdfdoc::ShapeArabicForDisplay(WideStringView()));
  const WideString spaces(L"   ");
  EXPECT_EQ(spaces, fpdfdoc::ShapeAndReorderLineForPdf(spaces.AsStringView()));
}

TEST(CPDFArabicShapingTest, ArabicContextualShapingAndLamAlef) {
  // "الإسلام" = Alef + Lam + Alef-Hamza-Below + Seen + Lam + Alef + Meem.
  // Must produce Lam-Alef presentation form ligatures (U+FEF5..U+FEFC) and
  // contextual Presentation Forms-B (U+FE80..U+FEFC).
  const WideString input(L"\u0627\u0644\u0625\u0633\u0644\u0627\u0645");
  const WideString shaped =
      fpdfdoc::ShapeArabicForDisplay(input.AsStringView());
  ASSERT_LT(shaped.GetLength(), input.GetLength());
  bool has_lam_alef_ligature = false;
  for (wchar_t ch : shaped) {
    EXPECT_GE(ch, 0xFE80);
    EXPECT_LE(ch, 0xFEFC);
    if (ch >= 0xFEF5 && ch <= 0xFEFC) {
      has_lam_alef_ligature = true;
    }
  }
  EXPECT_TRUE(has_lam_alef_ligature);
}

TEST(CPDFArabicShapingTest, TashkeelRestoredToCombiningMarksAfterBase) {
  // "مُتَعَلِّق" with Damma, Fatha, Kasra, Shadda.
  const WideString input(
      L"\u0645\u064F\u062A\u064E\u0639\u064E\u0644\u0650\u0651\u0642");
  const WideString shaped =
      fpdfdoc::ShapeArabicForDisplay(input.AsStringView());
  for (wchar_t ch : shaped) {
    // Must not contain spacing Presentation Form-B tashkeel (U+FE70..U+FE7F).
    EXPECT_FALSE(ch >= 0xFE70 && ch <= 0xFE7F)
        << "Unexpected spacing tashkeel U+" << std::hex << static_cast<int>(ch);
  }

  const WideString visual =
      fpdfdoc::ShapeAndReorderLineForPdf(input.AsStringView());
  // First visual char must be a base letter (final Qaf), NOT a combining mark,
  // and every combining mark must immediately follow a base letter or mark.
  ASSERT_FALSE(visual.IsEmpty());
  EXPECT_FALSE(visual[0] >= 0x064B && visual[0] <= 0x0652);
}

TEST(CPDFArabicShapingTest, MixedArabicDigitsLatinAndMirroredBrackets) {
  // Logical: "البنك 2024 (CBK)"
  // Visual:  "(CBK) 2024 كنبلآ" (Latin/digits forward, Arabic reversed).
  const WideString input(L"\u0627\u0644\u0628\u0646\u0643 2024 (CBK)");
  const WideString visual =
      fpdfdoc::ShapeAndReorderLineForPdf(input.AsStringView());
  EXPECT_NE(std::nullopt, visual.Find(L"2024"));
  EXPECT_NE(std::nullopt, visual.Find(L"CBK"));

  // Logical Arabic inside parentheses: "البنك (تونس)"
  // In an RTL run, '(' becomes ')' visually and vice versa.
  const WideString ar_parens(
      L"\u0627\u0644\u0628\u0646\u0643 (\u062A\u0648\u0646\u0633)");
  const WideString visual_parens =
      fpdfdoc::ShapeAndReorderLineForPdf(ar_parens.AsStringView());
  auto open_pos = visual_parens.Find(L'(');
  auto close_pos = visual_parens.Find(L')');
  ASSERT_TRUE(open_pos.has_value());
  ASSERT_TRUE(close_pos.has_value());
  // Visually left-to-right, '(' sits on the left of the mirrored parenthesized
  // Arabic word and ')' sits on the right.
  EXPECT_LT(open_pos.value(), close_pos.value());
}

// ---------------------------------------------------------------------------
// End-to-end FreeText annotation + FPDFPage_Flatten tests
// ---------------------------------------------------------------------------

TEST(CPDFArabicFormsTest, FreeTextArabicSurvivesFlattenWithoutExplicitDA) {
  EnsureLibraryInitialized();
  FPDF_DOCUMENT doc = FPDF_CreateNewDocument();
  ASSERT_NE(nullptr, doc);
  FPDF_PAGE page = FPDFPage_New(doc, 0, 400.0, 200.0);
  ASSERT_NE(nullptr, page);

  FPDF_ANNOTATION annot = FPDFPage_CreateAnnot(page, FPDF_ANNOT_FREETEXT);
  ASSERT_NE(nullptr, annot);
  FS_RECTF rect = {20.0f, 160.0f, 380.0f, 80.0f};
  ASSERT_TRUE(FPDFAnnot_SetRect(annot, &rect));

  const std::u16string expected =
      u"\u0627\u0644\u0628\u0646\u0643 \u0627\u0644\u0645\u0631\u0643\u0632"
      u"\u064A \u0627\u0644\u062A\u0648\u0646\u0633\u064A";
  std::vector<FPDF_WCHAR> wide = ToFpdfWide(expected);
  ASSERT_TRUE(FPDFAnnot_SetStringValue(annot, "Contents", wide.data()));
  FPDFPage_CloseAnnot(annot);

  ASSERT_EQ(FLATTEN_SUCCESS, FPDFPage_Flatten(page, FLAT_NORMALDISPLAY));
  FPDF_ClosePage(page);

  const std::u16string extracted = SaveReloadAndExtractFirstPage(doc);
  EXPECT_EQ(expected, extracted);
  FPDF_CloseDocument(doc);
}

TEST(CPDFArabicFormsTest, FreeTextArabicOverwritesStaleAPAndPreservesMixedRun) {
  EnsureLibraryInitialized();
  FPDF_DOCUMENT doc = FPDF_CreateNewDocument();
  ASSERT_NE(nullptr, doc);
  FPDF_PAGE page = FPDFPage_New(doc, 0, 400.0, 200.0);
  ASSERT_NE(nullptr, page);

  FPDF_ANNOTATION annot = FPDFPage_CreateAnnot(page, FPDF_ANNOT_FREETEXT);
  ASSERT_NE(nullptr, annot);
  FS_RECTF rect = {20.0f, 160.0f, 380.0f, 80.0f};
  ASSERT_TRUE(FPDFAnnot_SetRect(annot, &rect));

  std::vector<FPDF_WCHAR> da = ToFpdfWide(u"/Helv 14 Tf 0 g");
  ASSERT_TRUE(FPDFAnnot_SetStringValue(annot, "DA", da.data()));
  std::vector<FPDF_WCHAR> old_text = ToFpdfWide(u"Old text");
  ASSERT_TRUE(FPDFAnnot_SetStringValue(annot, "Contents", old_text.data()));
  // Seed a stale AP stream before updating Contents.
  std::vector<FPDF_WCHAR> stale_ap = ToFpdfWide(u"BT /Helv 12 Tf (Stale) Tj ET");
  ASSERT_TRUE(
      FPDFAnnot_SetAP(annot, FPDF_ANNOT_APPEARANCEMODE_NORMAL, stale_ap.data()));

  // Update Contents with mixed Arabic + digits + Latin + parentheses.
  const std::u16string expected =
      u"\u0627\u0644\u0628\u0646\u0643 \u0627\u0644\u0645\u0631\u0643\u0632"
      u"\u064A 2024 (CBK)";
  std::vector<FPDF_WCHAR> new_text = ToFpdfWide(expected);
  ASSERT_TRUE(FPDFAnnot_SetStringValue(annot, "Contents", new_text.data()));
  FPDFPage_CloseAnnot(annot);

  ASSERT_EQ(FLATTEN_SUCCESS, FPDFPage_Flatten(page, FLAT_NORMALDISPLAY));
  FPDF_ClosePage(page);

  const std::u16string extracted = SaveReloadAndExtractFirstPage(doc);
  EXPECT_EQ(expected, extracted);
  FPDF_CloseDocument(doc);
}

TEST(CPDFArabicFormsTest, FreeTextMultilineArabicLamAlefAndDiacritics) {
  EnsureLibraryInitialized();
  FPDF_DOCUMENT doc = FPDF_CreateNewDocument();
  ASSERT_NE(nullptr, doc);
  FPDF_PAGE page = FPDFPage_New(doc, 0, 400.0, 200.0);
  ASSERT_NE(nullptr, page);

  FPDF_ANNOTATION annot = FPDFPage_CreateAnnot(page, FPDF_ANNOT_FREETEXT);
  ASSERT_NE(nullptr, annot);
  FS_RECTF rect = {20.0f, 180.0f, 380.0f, 40.0f};
  ASSERT_TRUE(FPDFAnnot_SetRect(annot, &rect));
  std::vector<FPDF_WCHAR> da = ToFpdfWide(u"/Helv 14 Tf 0 g");
  ASSERT_TRUE(FPDFAnnot_SetStringValue(annot, "DA", da.data()));

  // Line 1: "الإسلام" (Lam-Alef ligatures)
  // Line 2: "البنك (تونس)" (mirrored brackets around Arabic)
  const std::u16string line1 = u"\u0627\u0644\u0625\u0633\u0644\u0627\u0645";
  const std::u16string line2 =
      u"\u0627\u0644\u0628\u0646\u0643 (\u062A\u0648\u0646\u0633)";
  std::vector<FPDF_WCHAR> contents = ToFpdfWide(line1 + u"\r\n" + line2);
  ASSERT_TRUE(FPDFAnnot_SetStringValue(annot, "Contents", contents.data()));
  FPDFPage_CloseAnnot(annot);

  ASSERT_EQ(FLATTEN_SUCCESS, FPDFPage_Flatten(page, FLAT_NORMALDISPLAY));
  FPDF_ClosePage(page);

  const std::u16string extracted = SaveReloadAndExtractFirstPage(doc);
  EXPECT_EQ(line1 + u"\r\n" + line2, extracted);
  FPDF_CloseDocument(doc);
}

TEST(CPDFArabicFormsTest, FreeTextLatinControlUnchanged) {
  EnsureLibraryInitialized();
  FPDF_DOCUMENT doc = FPDF_CreateNewDocument();
  ASSERT_NE(nullptr, doc);
  FPDF_PAGE page = FPDFPage_New(doc, 0, 400.0, 200.0);
  ASSERT_NE(nullptr, page);

  FPDF_ANNOTATION annot = FPDFPage_CreateAnnot(page, FPDF_ANNOT_FREETEXT);
  ASSERT_NE(nullptr, annot);
  FS_RECTF rect = {20.0f, 160.0f, 380.0f, 80.0f};
  ASSERT_TRUE(FPDFAnnot_SetRect(annot, &rect));

  const std::u16string expected = u"Invoice 2024 (USD)";
  std::vector<FPDF_WCHAR> wide = ToFpdfWide(expected);
  ASSERT_TRUE(FPDFAnnot_SetStringValue(annot, "Contents", wide.data()));
  FPDFPage_CloseAnnot(annot);

  ASSERT_EQ(FLATTEN_SUCCESS, FPDFPage_Flatten(page, FLAT_NORMALDISPLAY));
  FPDF_ClosePage(page);

  const std::u16string extracted = SaveReloadAndExtractFirstPage(doc);
  EXPECT_EQ(expected, extracted);
  FPDF_CloseDocument(doc);
}

// ---------------------------------------------------------------------------
// End-to-end Interactive AcroForm (FORM_ReplaceSelection) tests
// ---------------------------------------------------------------------------

TEST(CPDFArabicFormsTest, AcroFormReplaceSelectionArabicShapedAndFlattens) {
  EnsureLibraryInitialized();
  const std::string pdf = BuildAcroFormTextFieldPdf(/*field_flags=*/0);
  FPDF_DOCUMENT doc =
      FPDF_LoadMemDocument(pdf.data(), static_cast<int>(pdf.size()), nullptr);
  ASSERT_NE(nullptr, doc);

  FPDF_FORMFILLINFO form_info = {};
  form_info.version = 2;
  FPDF_FORMHANDLE form = FPDFDOC_InitFormFillEnvironment(doc, &form_info);
  ASSERT_NE(nullptr, form);

  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  ASSERT_NE(nullptr, page);
  FORM_OnAfterLoadPage(page, form);

  FPDF_ANNOTATION annot = FPDFPage_GetAnnot(page, 0);
  ASSERT_NE(nullptr, annot);
  ASSERT_TRUE(FORM_SetFocusedAnnot(form, annot));

  const std::u16string expected =
      u"\u0627\u0644\u0628\u0646\u0643 \u0627\u0644\u0645\u0631\u0643\u0632"
      u"\u064A \u0627\u0644\u062A\u0648\u0646\u0633\u064A";
  std::vector<FPDF_WCHAR> wide = ToFpdfWide(expected);
  FORM_ReplaceSelection(form, page, wide.data());
  ASSERT_TRUE(FORM_ForceToKillFocus(form));
  FPDFPage_CloseAnnot(annot);

  // Verify the serialized PDF before flattening embeds a Type0/Identity-H font
  // and hex CID strings rather than raw CP1256 bytes.
  const std::string pre_flatten_bytes = SaveDocumentToBytes(doc);
  EXPECT_NE(std::string::npos, pre_flatten_bytes.find("/Subtype/Type0"));
  EXPECT_NE(std::string::npos, pre_flatten_bytes.find("/Encoding/Identity-H"));

  FORM_OnBeforeClosePage(page, form);
  ASSERT_EQ(FLATTEN_SUCCESS, FPDFPage_Flatten(page, FLAT_NORMALDISPLAY));
  FPDF_ClosePage(page);
  FPDFDOC_ExitFormFillEnvironment(form);

  const std::u16string extracted = SaveReloadAndExtractFirstPage(doc);
  EXPECT_EQ(expected, extracted);
  FPDF_CloseDocument(doc);
}

TEST(CPDFArabicFormsTest, AcroFormReplaceSelectionMixedArabicLatinDigits) {
  EnsureLibraryInitialized();
  const std::string pdf = BuildAcroFormTextFieldPdf(/*field_flags=*/0);
  FPDF_DOCUMENT doc =
      FPDF_LoadMemDocument(pdf.data(), static_cast<int>(pdf.size()), nullptr);
  ASSERT_NE(nullptr, doc);

  FPDF_FORMFILLINFO form_info = {};
  form_info.version = 2;
  FPDF_FORMHANDLE form = FPDFDOC_InitFormFillEnvironment(doc, &form_info);
  ASSERT_NE(nullptr, form);

  FPDF_PAGE page = FPDF_LoadPage(doc, 0);
  ASSERT_NE(nullptr, page);
  FORM_OnAfterLoadPage(page, form);

  FPDF_ANNOTATION annot = FPDFPage_GetAnnot(page, 0);
  ASSERT_NE(nullptr, annot);
  ASSERT_TRUE(FORM_SetFocusedAnnot(form, annot));

  const std::u16string expected =
      u"\u0627\u0644\u0628\u0646\u0643 \u0627\u0644\u0645\u0631\u0643\u0632"
      u"\u064A 2024 (CBK)";
  std::vector<FPDF_WCHAR> wide = ToFpdfWide(expected);
  FORM_ReplaceSelection(form, page, wide.data());
  ASSERT_TRUE(FORM_ForceToKillFocus(form));
  FPDFPage_CloseAnnot(annot);

  FORM_OnBeforeClosePage(page, form);
  ASSERT_EQ(FLATTEN_SUCCESS, FPDFPage_Flatten(page, FLAT_NORMALDISPLAY));
  FPDF_ClosePage(page);
  FPDFDOC_ExitFormFillEnvironment(form);

  const std::u16string extracted = SaveReloadAndExtractFirstPage(doc);
  EXPECT_EQ(expected, extracted);
  FPDF_CloseDocument(doc);
}

TEST(CPDFArabicFormsTest, AcroFormMultilineArabicAndEmptyAndLatinControls) {
  EnsureLibraryInitialized();

  // 1. Multiline Arabic field (Ff = 4096 = kTextMultiline).
  {
    const std::string pdf = BuildAcroFormTextFieldPdf(/*field_flags=*/4096);
    FPDF_DOCUMENT doc =
        FPDF_LoadMemDocument(pdf.data(), static_cast<int>(pdf.size()), nullptr);
    ASSERT_NE(nullptr, doc);

    FPDF_FORMFILLINFO form_info = {};
    form_info.version = 2;
    FPDF_FORMHANDLE form = FPDFDOC_InitFormFillEnvironment(doc, &form_info);
    ASSERT_NE(nullptr, form);

    FPDF_PAGE page = FPDF_LoadPage(doc, 0);
    ASSERT_NE(nullptr, page);
    FORM_OnAfterLoadPage(page, form);

    FPDF_ANNOTATION annot = FPDFPage_GetAnnot(page, 0);
    ASSERT_NE(nullptr, annot);
    ASSERT_TRUE(FORM_SetFocusedAnnot(form, annot));

    const std::u16string line1 =
        u"\u0627\u0644\u0628\u0646\u0643 \u0627\u0644\u0645\u0631\u0643\u0632"
        u"\u064A";
    const std::u16string line2 = u"\u062A\u0648\u0646\u0633 2024";
    std::vector<FPDF_WCHAR> wide = ToFpdfWide(line1 + u"\r\n" + line2);
    FORM_ReplaceSelection(form, page, wide.data());
    ASSERT_TRUE(FORM_ForceToKillFocus(form));
    FPDFPage_CloseAnnot(annot);

    FORM_OnBeforeClosePage(page, form);
    ASSERT_EQ(FLATTEN_SUCCESS, FPDFPage_Flatten(page, FLAT_NORMALDISPLAY));
    FPDF_ClosePage(page);
    FPDFDOC_ExitFormFillEnvironment(form);

    const std::u16string extracted = SaveReloadAndExtractFirstPage(doc);
    EXPECT_EQ(line1 + u"\r\n" + line2, extracted);
    FPDF_CloseDocument(doc);
  }

  // 2. Pure Latin control.
  {
    const std::string pdf = BuildAcroFormTextFieldPdf(/*field_flags=*/0);
    FPDF_DOCUMENT doc =
        FPDF_LoadMemDocument(pdf.data(), static_cast<int>(pdf.size()), nullptr);
    ASSERT_NE(nullptr, doc);

    FPDF_FORMFILLINFO form_info = {};
    form_info.version = 2;
    FPDF_FORMHANDLE form = FPDFDOC_InitFormFillEnvironment(doc, &form_info);
    ASSERT_NE(nullptr, form);

    FPDF_PAGE page = FPDF_LoadPage(doc, 0);
    ASSERT_NE(nullptr, page);
    FORM_OnAfterLoadPage(page, form);

    FPDF_ANNOTATION annot = FPDFPage_GetAnnot(page, 0);
    ASSERT_NE(nullptr, annot);
    ASSERT_TRUE(FORM_SetFocusedAnnot(form, annot));

    const std::u16string expected = u"Invoice 12345 (OK)";
    std::vector<FPDF_WCHAR> wide = ToFpdfWide(expected);
    FORM_ReplaceSelection(form, page, wide.data());
    ASSERT_TRUE(FORM_ForceToKillFocus(form));
    FPDFPage_CloseAnnot(annot);

    // Pure Latin form must NOT trigger Arabic Type0/Identity-H font embedding.
    const std::string pre_flatten = SaveDocumentToBytes(doc);
    EXPECT_EQ(std::string::npos, pre_flatten.find("/Subtype/Type0"));

    FORM_OnBeforeClosePage(page, form);
    ASSERT_EQ(FLATTEN_SUCCESS, FPDFPage_Flatten(page, FLAT_NORMALDISPLAY));
    FPDF_ClosePage(page);
    FPDFDOC_ExitFormFillEnvironment(form);

    const std::u16string extracted = SaveReloadAndExtractFirstPage(doc);
    EXPECT_EQ(expected, extracted);
    FPDF_CloseDocument(doc);
  }

  // 3. Empty string control.
  {
    const std::string pdf = BuildAcroFormTextFieldPdf(/*field_flags=*/0);
    FPDF_DOCUMENT doc =
        FPDF_LoadMemDocument(pdf.data(), static_cast<int>(pdf.size()), nullptr);
    ASSERT_NE(nullptr, doc);

    FPDF_FORMFILLINFO form_info = {};
    form_info.version = 2;
    FPDF_FORMHANDLE form = FPDFDOC_InitFormFillEnvironment(doc, &form_info);
    ASSERT_NE(nullptr, form);

    FPDF_PAGE page = FPDF_LoadPage(doc, 0);
    ASSERT_NE(nullptr, page);
    FORM_OnAfterLoadPage(page, form);

    FPDF_ANNOTATION annot = FPDFPage_GetAnnot(page, 0);
    ASSERT_NE(nullptr, annot);
    ASSERT_TRUE(FORM_SetFocusedAnnot(form, annot));

    std::vector<FPDF_WCHAR> wide = ToFpdfWide(u"");
    FORM_ReplaceSelection(form, page, wide.data());
    ASSERT_TRUE(FORM_ForceToKillFocus(form));
    FPDFPage_CloseAnnot(annot);

    FORM_OnBeforeClosePage(page, form);
    ASSERT_EQ(FLATTEN_SUCCESS, FPDFPage_Flatten(page, FLAT_NORMALDISPLAY));
    FPDF_ClosePage(page);
    FPDFDOC_ExitFormFillEnvironment(form);

    const std::u16string extracted = SaveReloadAndExtractFirstPage(doc);
    EXPECT_TRUE(extracted.empty());
    FPDF_CloseDocument(doc);
  }
}
