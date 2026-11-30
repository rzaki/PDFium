// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_TIER3_PATTERN_REGISTRY_H_
#define CORE_FPDFTEXT_FONT_DECODER_TIER3_PATTERN_REGISTRY_H_

#include <shared_mutex>
#include <unordered_map>

#include "core/fpdftext/font_decoder/font_decoder_interfaces.h"

namespace pdfium_font_decoder {

class PatternRegistry final : public IPatternRegistry {
 public:
  PatternRegistry();
  ~PatternRegistry() override;

  void Register(uint32_t font_obj_num,
                uint32_t char_code,
                wchar_t unicode) override;
  std::optional<wchar_t> Lookup(uint32_t font_obj_num,
                                uint32_t char_code) const override;

 private:
  using PatternKey = uint64_t;

  static PatternKey MakeKey(uint32_t font_obj_num, uint32_t char_code);

  mutable std::shared_mutex mutex_;
  std::unordered_map<PatternKey, wchar_t> patterns_;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_TIER3_PATTERN_REGISTRY_H_
