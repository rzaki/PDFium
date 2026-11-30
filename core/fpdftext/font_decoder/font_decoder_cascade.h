// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_FONT_DECODER_CASCADE_H_
#define CORE_FPDFTEXT_FONT_DECODER_FONT_DECODER_CASCADE_H_

#include <memory>

#include "core/fpdftext/font_decoder/font_decoder_interfaces.h"

namespace pdfium_font_decoder {

class FontDecoderCascade final : public IFontDecoder {
 public:
  struct Dependencies {
    std::unique_ptr<IFontStore> font_store;
    std::unique_ptr<IGlyphNameResolver> tier1;
    std::unique_ptr<IFreetypeCmapResolver> tier2;
    std::unique_ptr<IPatternRegistry> tier3;
    std::unique_ptr<IOcrPlaceholderEmitter> tier4;
  };

  explicit FontDecoderCascade(Dependencies deps);
  ~FontDecoderCascade() override;

  IPatternRegistry* pattern_registry() { return tier3_.get(); }

  DecodeResult Decode(const DecodeRequest& request) override;

  std::optional<wchar_t> ResolveFromFontProgram(
      const DecodeRequest& request) override;

  WesternDigitTraceResult TraceWesternDigit(const DecodeRequest& request);

  void BindFace(uint32_t font_obj_num, RetainPtr<CFX_Face> face);

  static std::unique_ptr<FontDecoderCascade> CreateDefault();

 private:
  std::unique_ptr<IFontStore> font_store_;
  std::unique_ptr<IGlyphNameResolver> tier1_;
  std::unique_ptr<IFreetypeCmapResolver> tier2_;
  std::unique_ptr<IPatternRegistry> tier3_;
  std::unique_ptr<IOcrPlaceholderEmitter> tier4_;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_FONT_DECODER_CASCADE_H_
