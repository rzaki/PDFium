// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_FONT_DECODER_TYPES_H_
#define CORE_FPDFTEXT_FONT_DECODER_FONT_DECODER_TYPES_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "core/fxcrt/fx_coordinates.h"
#include "core/fxcrt/fx_string.h"
#include "core/fxcrt/widestring.h"

namespace pdfium_font_decoder {

enum class DecodeTier : uint8_t {
  kNone = 0,
  kGlyphName = 1,
  kFreetypeCmap = 2,
  kPatternRegistry = 3,
  kOcrPlaceholder = 4,
};

struct OcrTokenMetadata {
  uint32_t font_obj_num = 0;
  uint32_t char_code = 0;
  CFX_FloatRect bbox;
  CFX_PointF origin;
  std::vector<DecodeTier> tier_trace;
};

struct DecodeRequest {
  uint32_t font_obj_num = 0;
  uint32_t char_code = 0;
  int glyph_index = -1;
  CFX_FloatRect bbox;
  CFX_PointF origin;
};

struct DecodeResult {
  WideString text;
  DecodeTier tier = DecodeTier::kNone;
  bool needs_ocr = false;
  std::optional<OcrTokenMetadata> ocr_metadata;
};

struct WesternDigitTraceResult {
  ByteString tier1_glyph_name;
  std::optional<wchar_t> tier1_unicode;
  std::optional<wchar_t> tier2b_unicode;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_FONT_DECODER_TYPES_H_
