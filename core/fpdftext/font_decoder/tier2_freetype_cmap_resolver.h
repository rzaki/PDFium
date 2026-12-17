// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_TIER2_FREETYPE_CMAP_RESOLVER_H_
#define CORE_FPDFTEXT_FONT_DECODER_TIER2_FREETYPE_CMAP_RESOLVER_H_

#include "core/fpdftext/font_decoder/font_decoder_interfaces.h"
#include "core/fxcrt/span.h"

namespace pdfium_font_decoder {

// Base Arabic letter or Eastern digit for a cmap hit. Presentation forms
// fold to their base letter. Returns 0 when `codepoint` is outside that set.
wchar_t CanonicalArabicCmapCodepoint(wchar_t codepoint);

// The single base character among `hits`, or nullopt when the hits name more
// than one letter or none. LEG-038: a subset cmap may list several contextual
// forms of one letter for the same glyph.
std::optional<wchar_t> AgreeArabicCmapHits(
    pdfium::span<const wchar_t> hits);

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
