// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_CPDF_TEXTPAGE_ARABIC_EXTRACT_H_
#define CORE_FPDFTEXT_CPDF_TEXTPAGE_ARABIC_EXTRACT_H_

#include "core/fxcrt/fx_unicode.h"

// When 0, U+0651 (shadda) is omitted from extracted page text (FPDFText_GetText).
// Controlled at configure time via CMake option PDFIUM_ARABIC_EXTRACT_SHADDA.
#ifndef PDFIUM_ARABIC_EXTRACT_SHADDA
#define PDFIUM_ARABIC_EXTRACT_SHADDA 1
#endif

namespace cpdf_textpage_arabic_extract {

inline constexpr wchar_t kArabicShadda = L'\u0651';

inline bool ShouldExtractShaddaInOutput() {
#if PDFIUM_ARABIC_EXTRACT_SHADDA
  return true;
#else
  return false;
#endif
}

inline bool ShouldEmitExtractedChar(wchar_t ch) {
  return ShouldExtractShaddaInOutput() || ch != kArabicShadda;
}

// The character emitted for a glyph placed in an RTL run. Characters with a
// mirrored counterpart are mirrored, unless the font program already draws
// the mirrored shape (`pre_mirrored`): ToUnicode then names the logical
// character and mirroring again would swap the bracket pair.
inline wchar_t RtlEmissionChar(wchar_t ch, bool pre_mirrored) {
  return pre_mirrored ? ch : pdfium::unicode::GetMirrorChar(ch);
}

}  // namespace cpdf_textpage_arabic_extract

#endif  // CORE_FPDFTEXT_CPDF_TEXTPAGE_ARABIC_EXTRACT_H_
