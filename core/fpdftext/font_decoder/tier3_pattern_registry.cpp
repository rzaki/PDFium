// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/tier3_pattern_registry.h"

namespace pdfium_font_decoder {

PatternRegistry::PatternRegistry() = default;
PatternRegistry::~PatternRegistry() = default;

PatternRegistry::PatternKey PatternRegistry::MakeKey(uint32_t font_obj_num,
                                                     uint32_t char_code) {
  return (static_cast<uint64_t>(font_obj_num) << 32) | char_code;
}

void PatternRegistry::Register(uint32_t font_obj_num,
                               uint32_t char_code,
                               wchar_t unicode) {
  std::unique_lock lock(mutex_);
  patterns_[MakeKey(font_obj_num, char_code)] = unicode;
}

std::optional<wchar_t> PatternRegistry::Lookup(uint32_t font_obj_num,
                                               uint32_t char_code) const {
  std::shared_lock lock(mutex_);
  auto it = patterns_.find(MakeKey(font_obj_num, char_code));
  if (it == patterns_.end()) {
    return std::nullopt;
  }
  return it->second;
}

}  // namespace pdfium_font_decoder
