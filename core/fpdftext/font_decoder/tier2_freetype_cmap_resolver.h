// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_TIER2_FREETYPE_CMAP_RESOLVER_H_
#define CORE_FPDFTEXT_FONT_DECODER_TIER2_FREETYPE_CMAP_RESOLVER_H_

#include "core/fpdftext/font_decoder/font_decoder_interfaces.h"

namespace pdfium_font_decoder {

class Tier2FreetypeCmapResolver final : public IFreetypeCmapResolver {
 public:
  Tier2FreetypeCmapResolver();
  ~Tier2FreetypeCmapResolver() override;

  std::optional<wchar_t> Resolve(const FontContext& context,
                                 uint32_t char_code,
                                 int glyph_index) const override;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_TIER2_FREETYPE_CMAP_RESOLVER_H_
