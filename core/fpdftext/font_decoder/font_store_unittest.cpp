// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/font_store.h"

#include <thread>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace pdfium_font_decoder {
namespace {

TEST(FontStoreTest, CacheHitReturnsSameContext) {
  FontStore store;
  FontContext* first = store.GetOrCreate(100);
  FontContext* second = store.GetOrCreate(100);
  EXPECT_EQ(first, second);
  EXPECT_EQ(100u, first->font_obj_num);
}

TEST(FontStoreTest, DifferentObjNumsAreIsolated) {
  FontStore store;
  FontContext* a = store.GetOrCreate(1);
  FontContext* b = store.GetOrCreate(2);
  EXPECT_NE(a, b);
}

TEST(FontStoreTest, ConcurrentGetOrCreate) {
  FontStore store;
  std::vector<FontContext*> contexts(8, nullptr);
  std::vector<std::thread> threads;
  for (size_t i = 0; i < threads.capacity(); ++i) {
    threads.emplace_back([&store, &contexts, i]() {
      contexts[i] = store.GetOrCreate(999);
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  for (FontContext* context : contexts) {
    EXPECT_EQ(contexts[0], context);
  }
}

}  // namespace
}  // namespace pdfium_font_decoder
