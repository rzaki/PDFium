// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/tier1_glyph_name_resolver.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace pdfium_font_decoder {
namespace {

TEST(Tier1GlyphNameResolverTest, UniHexName) {
  auto result = Tier1GlyphNameResolver::UnicodeFromGlyphName("uni2016");
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(static_cast<wchar_t>(0x2016), *result);
}

TEST(Tier1GlyphNameResolverTest, AdobeName) {
  auto result = Tier1GlyphNameResolver::UnicodeFromGlyphName("space");
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(L' ', *result);
}

TEST(Tier1GlyphNameResolverTest, GenericNameFails) {
  EXPECT_FALSE(Tier1GlyphNameResolver::UnicodeFromGlyphName(".notdef"));
  EXPECT_FALSE(Tier1GlyphNameResolver::UnicodeFromGlyphName(nullptr));
}

}  // namespace
}  // namespace pdfium_font_decoder
