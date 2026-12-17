// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_decode_quality.h"

namespace cpdf_decode_quality {
namespace {

bool IsArabicLetter(wchar_t ch) {
  return (ch >= 0x0621 && ch <= 0x064A) || (ch >= 0x0660 && ch <= 0x0669) ||
         (ch >= 0x0671 && ch <= 0x06D3);
}

bool IsTokenBreak(wchar_t ch) {
  return ch <= 0x20 || ch == 0x00A0 || ch == 0x200B;
}

// Ordinary Arabic marks, tatweel, and punctuation may sit inside an Arabic
// token. A Latin-1 letter, a symbol, or a mark outside the harakat range is
// the signature of a legacy mapping that the decoder trusted.
bool IsAllowedInArabicToken(wchar_t ch) {
  if (ch <= 0x7F || IsArabicLetter(ch)) {
    return true;
  }
  if (ch >= 0x064B && ch <= 0x0655) {
    return true;
  }
  if (ch == 0x0670) {
    return true;
  }
  switch (ch) {
    case 0x0640:
    case 0x060C:
    case 0x061B:
    case 0x061F:
    case 0x066A:
    case 0x066B:
    case 0x066C:
    case 0x00AB:
    case 0x00BB:
    case 0x2013:
    case 0x2014:
    case 0x2018:
    case 0x2019:
    case 0x201C:
    case 0x201D:
    case 0x2026:
      return true;
    default:
      return false;
  }
}

bool TokenHasArabic(const WideString& text, size_t begin, size_t end) {
  for (size_t i = begin; i < end; ++i) {
    if (IsArabicLetter(text[i])) {
      return true;
    }
  }
  return false;
}

bool TokenHasForeignGlyph(const WideString& text, size_t begin, size_t end) {
  for (size_t i = begin; i < end; ++i) {
    if (!IsAllowedInArabicToken(text[i])) {
      return true;
    }
  }
  return false;
}

}  // namespace

DecodeQuality ScorePageText(const WideString& text) {
  DecodeQuality quality;
  const size_t length = text.GetLength();
  size_t i = 0;
  while (i < length) {
    while (i < length && IsTokenBreak(text[i])) {
      ++i;
    }
    const size_t begin = i;
    while (i < length && !IsTokenBreak(text[i])) {
      ++i;
    }
    if (begin == i || !TokenHasArabic(text, begin, i)) {
      continue;
    }
    ++quality.arabic_tokens;
    if (TokenHasForeignGlyph(text, begin, i)) {
      ++quality.foreign_arabic_tokens;
    }
  }
  return quality;
}

}  // namespace cpdf_decode_quality
