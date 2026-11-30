// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/font_decoder_cascade.h"

#include "core/fpdftext/font_decoder/font_store.h"
#include "core/fpdftext/font_decoder/tier4_ocr_placeholder.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace pdfium_font_decoder {
namespace {

class MockGlyphNameResolver : public IGlyphNameResolver {
 public:
  std::optional<wchar_t> Resolve(const FontContext&,
                                 uint32_t char_code,
                                 int) const override {
    if (char_code == 0x41) {
      return L'A';
    }
    return std::nullopt;
  }
};

class MockFreetypeCmapResolver : public IFreetypeCmapResolver {
 public:
  std::optional<wchar_t> Resolve(const FontContext&,
                                 uint32_t char_code,
                                 int) const override {
    if (char_code == 0x42) {
      return L'B';
    }
    return std::nullopt;
  }
};

class MockPatternRegistry : public IPatternRegistry {
 public:
  void Register(uint32_t, uint32_t, wchar_t) override {}
  std::optional<wchar_t> Lookup(uint32_t, uint32_t char_code) const override {
    if (char_code == 0x43) {
      return L'C';
    }
    return std::nullopt;
  }
};

TEST(FontDecoderCascadeTest, Tier1WinsOverTier2) {
  FontDecoderCascade::Dependencies deps;
  deps.font_store = std::make_unique<FontStore>();
  deps.tier1 = std::make_unique<MockGlyphNameResolver>();
  deps.tier2 = std::make_unique<MockFreetypeCmapResolver>();
  deps.tier3 = std::make_unique<MockPatternRegistry>();
  deps.tier4 = std::make_unique<Tier4OcrPlaceholderEmitter>();
  FontDecoderCascade cascade(std::move(deps));

  DecodeRequest request;
  request.font_obj_num = 1;
  request.char_code = 0x41;
  DecodeResult result = cascade.Decode(request);
  EXPECT_EQ(DecodeTier::kGlyphName, result.tier);
  ASSERT_EQ(1, result.text.GetLength());
  EXPECT_EQ(L'A', result.text[0]);
}

TEST(FontDecoderCascadeTest, FallsThroughToTier3) {
  FontDecoderCascade::Dependencies deps;
  deps.font_store = std::make_unique<FontStore>();
  deps.tier1 = std::make_unique<MockGlyphNameResolver>();
  deps.tier2 = std::make_unique<MockFreetypeCmapResolver>();
  deps.tier3 = std::make_unique<MockPatternRegistry>();
  deps.tier4 = std::make_unique<Tier4OcrPlaceholderEmitter>();
  FontDecoderCascade cascade(std::move(deps));

  DecodeRequest request;
  request.font_obj_num = 1;
  request.char_code = 0x43;
  DecodeResult result = cascade.Decode(request);
  EXPECT_EQ(DecodeTier::kPatternRegistry, result.tier);
  EXPECT_EQ(L'C', result.text[0]);
}

TEST(FontDecoderCascadeTest, Tier4WhenAllFail) {
  FontDecoderCascade::Dependencies deps;
  deps.font_store = std::make_unique<FontStore>();
  deps.tier1 = std::make_unique<MockGlyphNameResolver>();
  deps.tier2 = std::make_unique<MockFreetypeCmapResolver>();
  deps.tier3 = std::make_unique<MockPatternRegistry>();
  deps.tier4 = std::make_unique<Tier4OcrPlaceholderEmitter>();
  FontDecoderCascade cascade(std::move(deps));

  DecodeRequest request;
  request.font_obj_num = 1;
  request.char_code = 0x99;
  DecodeResult result = cascade.Decode(request);
  EXPECT_EQ(DecodeTier::kOcrPlaceholder, result.tier);
  EXPECT_TRUE(result.needs_ocr);
}

}  // namespace
}  // namespace pdfium_font_decoder
