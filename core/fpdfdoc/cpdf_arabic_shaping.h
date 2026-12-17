// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFDOC_CPDF_ARABIC_SHAPING_H_
#define CORE_FPDFDOC_CPDF_ARABIC_SHAPING_H_

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "core/fxcrt/span.h"
#include "core/fxcrt/widestring.h"

namespace fpdfdoc {

struct VisualWordOrder {
  size_t source_index = 0;
  uint16_t visual_char = 0;
};

// Returns true if |text| contains any Arabic or other strong RTL script
// codepoints (Hebrew/Arabic/Syriac/Thaana or Presentation Forms A/B).
bool ContainsArabicOrRtl(WideStringView text);
bool ContainsArabicOrRtl(pdfium::span<const uint16_t> chars);

// Shapes logical Arabic letters into contextual Arabic Presentation Forms-B
// (including Lam-Alef ligatures) while preserving combining tashkeel marks
// (U+064B..U+0652) and line breaks. Returns |logical_text| unchanged if it
// contains no Arabic/RTL characters.
WideString ShapeArabicForDisplay(WideStringView logical_text);

// Reorders a single visual line of UTF-16 code units from logical order into
// left-to-right visual order using UAX #9 BiDi (default RTL paragraph
// direction), mirroring paired brackets in RTL runs and keeping combining
// marks immediately after their base character for PDF Tj emission.
std::vector<VisualWordOrder> ReorderVisualLineWords(
    pdfium::span<const uint16_t> logical_chars);

// Convenience helper for a single line: shapes Arabic and reorders visually.
WideString ShapeAndReorderLineForPdf(WideStringView logical_line);

}  // namespace fpdfdoc

#endif  // CORE_FPDFDOC_CPDF_ARABIC_SHAPING_H_
