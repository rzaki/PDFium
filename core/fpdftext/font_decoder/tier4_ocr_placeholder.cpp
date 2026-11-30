// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/tier4_ocr_placeholder.h"

#include "core/fxcrt/bytestring.h"
#include "core/fxcrt/widestring.h"

namespace pdfium_font_decoder {

Tier4OcrPlaceholderEmitter::Tier4OcrPlaceholderEmitter() = default;
Tier4OcrPlaceholderEmitter::~Tier4OcrPlaceholderEmitter() = default;

DecodeResult Tier4OcrPlaceholderEmitter::Emit(
    const DecodeRequest& request,
    std::vector<DecodeTier> tier_trace) const {
  DecodeResult result;
  result.tier = DecodeTier::kOcrPlaceholder;
  result.needs_ocr = true;

  OcrTokenMetadata metadata;
  metadata.font_obj_num = request.font_obj_num;
  metadata.char_code = request.char_code;
  metadata.bbox = request.bbox;
  metadata.origin = request.origin;
  metadata.tier_trace = std::move(tier_trace);
  result.ocr_metadata = metadata;

  const ByteString placeholder = ByteString::Format(
      "[UNRESOLVED:obj=%u code=0x%X bbox=(%.2f,%.2f,%.2f,%.2f)]",
      request.font_obj_num, request.char_code, request.bbox.left,
      request.bbox.bottom, request.bbox.right, request.bbox.top);
  result.text = WideString::FromDefANSI(placeholder.AsStringView());
  return result;
}

}  // namespace pdfium_font_decoder
