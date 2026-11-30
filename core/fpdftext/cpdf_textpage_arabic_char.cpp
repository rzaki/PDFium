// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_textpage_arabic_char.h"

#include "core/fxcrt/fx_bidi.h"
#include "core/fxcrt/fx_unicode.h"

namespace cpdf_textpage_arabic_char {

bool ArabicChar::IsArabicDiacritic() const {
  return (value_ >= 0x064B && value_ <= 0x0652) || value_ == 0x0670;
}

bool ArabicChar::IsCombiningDiacriticChar() const {
  return (value_ >= 0x064B && value_ <= 0x065F) || value_ == 0x0670;
}

bool ArabicChar::IsArabicBaseConsonant() const {
  if (value_ < 0x0621 || value_ > 0x064A) {
    return false;
  }
  // Alef forms and ta marbuta are word letters, not mark-bearing base
  // consonants (see IsArabicWordLetter, which re-adds them explicitly).
  switch (value_) {
    case 0x0622:  // آ
    case 0x0623:  // أ
    case 0x0625:  // إ
    case 0x0627:  // ا
    case 0x0629:  // ة
      return false;
    default:
      return true;
  }
}

bool ArabicChar::IsArabicWordLetter() const {
  return IsArabicBaseConsonant() || value_ == 0x0627 || value_ == 0x0623 ||
         value_ == 0x0625 || value_ == 0x0622 || value_ == 0x0629 ||
         value_ == 0x0671;
}

bool ArabicChar::IsArabicVowelLetter() const {
  switch (value_) {
    case L'\u0622':
    case L'\u0623':
    case L'\u0625':
    case L'\u0627':
    case L'\u0671':
    case L'\u0624':
    case L'\u0648':
    case L'\u0626':
    case L'\u0649':
    case L'\u064A':
      return true;
    default:
      return false;
  }
}

bool ArabicChar::IsArabicIncomingWordLetter() const {
  return IsArabicBaseConsonant() || value_ == 0x0627 || value_ == 0x0623 ||
         value_ == 0x0625 || value_ == 0x0622;
}

bool ArabicChar::IsArabicParagraphBreakChar() const {
  switch (value_) {
    case L'.':
    case L':':
    case L'\u060C':
    case L'\u061B':
      return true;
    default:
      return false;
  }
}

bool ArabicChar::IsNeutralStreamGapChar() const {
  if (value_ == L' ' || IsArabicDiacritic()) {
    return true;
  }
  switch (pdfium::unicode::GetBidiClass(value_)) {
    case FX_BIDICLASS::kWS:
    case FX_BIDICLASS::kCS:
    case FX_BIDICLASS::kES:
    case FX_BIDICLASS::kET:
    case FX_BIDICLASS::kBN:
    case FX_BIDICLASS::kNSM:
      return true;
    default:
      return false;
  }
}

bool ArabicChar::IsShadda() const {
  return value_ == L'\u0651';
}

bool ArabicChar::IsLam() const {
  return value_ == L'\u0644';
}

bool ArabicChar::IsAlefHamzaFamily() const {
  switch (value_) {
    case L'\u0622':  // آ
    case L'\u0623':  // أ
    case L'\u0625':  // إ
      return true;
    default:
      return false;
  }
}

}  // namespace cpdf_textpage_arabic_char
