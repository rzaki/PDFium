// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/font_decoder_default_patterns.h"

namespace pdfium_font_decoder {

void RegisterDefaultPatterns(PatternRegistry& registry) {
  // Adobe Courier obfuscation regression defaults (font_obj_num 0 = wildcard).
  registry.Register(0, 0x41, L'A');
  registry.Register(0, 0x42, L'B');
}

}  // namespace pdfium_font_decoder
