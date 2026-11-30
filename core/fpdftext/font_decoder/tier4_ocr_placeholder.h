// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_TIER4_OCR_PLACEHOLDER_H_
#define CORE_FPDFTEXT_FONT_DECODER_TIER4_OCR_PLACEHOLDER_H_

#include "core/fpdftext/font_decoder/font_decoder_interfaces.h"

namespace pdfium_font_decoder {

class Tier4OcrPlaceholderEmitter final : public IOcrPlaceholderEmitter {
 public:
  Tier4OcrPlaceholderEmitter();
  ~Tier4OcrPlaceholderEmitter() override;

  DecodeResult Emit(const DecodeRequest& request,
                    std::vector<DecodeTier> tier_trace) const override;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_TIER4_OCR_PLACEHOLDER_H_
