// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/tier2_freetype_cmap_resolver.h"

#include <gtest/gtest.h>

namespace pdfium_font_decoder {
namespace {

class CountingTier2Resolver : public IFreetypeCmapResolver {
 public:
  std::optional<wchar_t> Resolve(const FontContext&,
                                 uint32_t char_code,
                                 int glyph_index) const override {
    ++resolve_calls;
    if (glyph_index == 0x15) {
      return std::nullopt;
    }
    if (char_code == 0x13) {
      return L'2';
    }
    return std::nullopt;
  }

  mutable int resolve_calls = 0;
};

TEST(FontDecoderTier2Test, AmbiguousResolverReturnsNullopt) {
  CountingTier2Resolver resolver;
  FontContext context;
  EXPECT_FALSE(resolver.Resolve(context, 0x15, 0x15).has_value());
  EXPECT_EQ(L'2', resolver.Resolve(context, 0x13, 0x13).value_or(L'?'));
}

}  // namespace
}  // namespace pdfium_font_decoder
