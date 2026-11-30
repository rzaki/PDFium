// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fxcrt/fx_memory.h"
#include <gtest/gtest.h>

int main(int argc, char** argv) {
  FX_InitializeMemoryAllocators();
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
