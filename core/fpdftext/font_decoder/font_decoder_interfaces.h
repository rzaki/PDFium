// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_FONT_DECODER_INTERFACES_H_
#define CORE_FPDFTEXT_FONT_DECODER_FONT_DECODER_INTERFACES_H_

#include <memory>
#include <optional>
#include <vector>

#include "core/fpdftext/font_decoder/font_context.h"
#include "core/fpdftext/font_decoder/font_decoder_types.h"
#include "core/fxcrt/retain_ptr.h"

class CFX_Face;

namespace pdfium_font_decoder {

class IGlyphNameResolver {
 public:
  virtual ~IGlyphNameResolver() = default;
  virtual std::optional<wchar_t> Resolve(const FontContext& context,
                                         uint32_t char_code,
                                         int glyph_index) const = 0;
};

class IFreetypeCmapResolver {
 public:
  virtual ~IFreetypeCmapResolver() = default;
  virtual std::optional<wchar_t> Resolve(const FontContext& context,
                                         uint32_t char_code,
                                         int glyph_index) const = 0;
};

class IPatternRegistry {
 public:
  virtual ~IPatternRegistry() = default;
  virtual void Register(uint32_t font_obj_num,
                        uint32_t char_code,
                        wchar_t unicode) = 0;
  virtual std::optional<wchar_t> Lookup(uint32_t font_obj_num,
                                        uint32_t char_code) const = 0;
};

class IOcrPlaceholderEmitter {
 public:
  virtual ~IOcrPlaceholderEmitter() = default;
  virtual DecodeResult Emit(const DecodeRequest& request,
                            std::vector<DecodeTier> tier_trace) const = 0;
};

class IFontStore {
 public:
  virtual ~IFontStore() = default;
  virtual FontContext* GetOrCreate(uint32_t font_obj_num) = 0;
  virtual void BindFace(uint32_t font_obj_num, RetainPtr<CFX_Face> face) = 0;
};

class IFontDecoder {
 public:
  virtual ~IFontDecoder() = default;
  virtual DecodeResult Decode(const DecodeRequest& request) = 0;
  virtual std::optional<wchar_t> ResolveFromFontProgram(
      const DecodeRequest& request) = 0;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_FONT_DECODER_INTERFACES_H_
