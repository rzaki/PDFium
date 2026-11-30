// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/tier4_ocr_placeholder.h"

#include "core/fxcrt/stl_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace pdfium_font_decoder {
namespace {

TEST(Tier4OcrPlaceholderTest, EmitsStructuredPlaceholder) {
  Tier4OcrPlaceholderEmitter emitter;
  DecodeRequest request;
  request.font_obj_num = 7;
  request.char_code = 0x15;
  request.bbox = CFX_FloatRect(1.0f, 2.0f, 3.0f, 4.0f);
  request.origin = CFX_PointF(1.0f, 2.0f);

  DecodeResult result = emitter.Emit(request, {DecodeTier::kGlyphName});
  EXPECT_TRUE(result.needs_ocr);
  EXPECT_EQ(DecodeTier::kOcrPlaceholder, result.tier);
  ASSERT_TRUE(result.ocr_metadata.has_value());
  EXPECT_EQ(7u, result.ocr_metadata->font_obj_num);
  EXPECT_FALSE(result.text.IsEmpty());
  EXPECT_TRUE(pdfium::Contains(result.text, L"UNRESOLVED"));
}

}  // namespace
}  // namespace pdfium_font_decoder
