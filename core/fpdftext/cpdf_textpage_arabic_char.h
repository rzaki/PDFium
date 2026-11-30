// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_CPDF_TEXTPAGE_ARABIC_CHAR_H_
#define CORE_FPDFTEXT_CPDF_TEXTPAGE_ARABIC_CHAR_H_

#include <stddef.h>

#include "core/fxcrt/span.h"

namespace cpdf_textpage_arabic_char {

class ArabicChar {
 public:
  explicit ArabicChar(wchar_t ch) : value_(ch) {}

  wchar_t value() const { return value_; }

  bool IsArabicDiacritic() const;
  bool IsCombiningDiacriticChar() const;
  bool IsArabicBaseConsonant() const;
  bool IsArabicWordLetter() const;
  bool IsArabicVowelLetter() const;
  bool IsArabicIncomingWordLetter() const;
  bool IsArabicParagraphBreakChar() const;
  bool IsNeutralStreamGapChar() const;
  bool IsShadda() const;
  bool IsLam() const;
  // Alef with madda/hamza above/hamza below (Lam-Alef ligature partners).
  // Plain Alef U+0627 is excluded here. Plain ل+ا pairs are handled by
  // NormalizeLamPlainAlefLigatureOrderOnLine, which gates on identical display
  // boxes (a ligature glyph), not on the character alone.
  bool IsAlefHamzaFamily() const;

 private:
  wchar_t value_;
};

inline ArabicChar At(pdfium::span<const wchar_t> text, size_t index) {
  return ArabicChar(text[index]);
}

}  // namespace cpdf_textpage_arabic_char

#endif  // CORE_FPDFTEXT_CPDF_TEXTPAGE_ARABIC_CHAR_H_
