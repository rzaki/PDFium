// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/tier3_pattern_registry.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace pdfium_font_decoder {
namespace {

TEST(Tier3PatternRegistryTest, RegisterAndLookup) {
  PatternRegistry registry;
  registry.Register(42, 0x15, L'X');
  auto result = registry.Lookup(42, 0x15);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(L'X', *result);
}

TEST(Tier3PatternRegistryTest, WildcardFontZero) {
  PatternRegistry registry;
  registry.Register(0, 0x41, L'A');
  auto result = registry.Lookup(0, 0x41);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(L'A', *result);
}

TEST(Tier3PatternRegistryTest, MissReturnsNullopt) {
  PatternRegistry registry;
  EXPECT_FALSE(registry.Lookup(1, 2).has_value());
}

}  // namespace
}  // namespace pdfium_font_decoder
