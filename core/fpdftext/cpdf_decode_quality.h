// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_CPDF_DECODE_QUALITY_H_
#define CORE_FPDFTEXT_CPDF_DECODE_QUALITY_H_

#include "core/fxcrt/widestring.h"

namespace cpdf_decode_quality {

// A page is flagged when at least this share of its Arabic tokens contain a
// glyph that is neither Arabic nor ordinary Latin text. Measured extracts of
// legacy-mapped pages sit well above this line; clean circulars sit at zero.
inline constexpr float kForeignShareFlag = 0.05f;

struct DecodeQuality {
  int dropped_glyphs = 0;
  int arabic_tokens = 0;
  int foreign_arabic_tokens = 0;

  float foreign_share() const {
    if (arabic_tokens <= 0) {
      return 0.0f;
    }
    return static_cast<float>(foreign_arabic_tokens) /
           static_cast<float>(arabic_tokens);
  }

  bool flagged() const {
    return arabic_tokens > 0 && foreign_share() >= kForeignShareFlag;
  }
};

// Scores the decoded page text. Dropped glyphs are counted by the text page
// while glyphs are omitted; this function fills the token fields only.
DecodeQuality ScorePageText(const WideString& text);

}  // namespace cpdf_decode_quality

#endif  // CORE_FPDFTEXT_CPDF_DECODE_QUALITY_H_
