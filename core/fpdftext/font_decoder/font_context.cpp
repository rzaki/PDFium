// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/font_context.h"

namespace pdfium_font_decoder {

FontContext::FontContext() = default;
FontContext::~FontContext() = default;

std::optional<wchar_t> FontContext::LookupCached(uint32_t char_code) const {
  std::lock_guard<std::mutex> lock(cache_mutex_);
  auto it = charcode_cache_.find(char_code);
  if (it == charcode_cache_.end()) {
    return std::nullopt;
  }
  return it->second;
}

void FontContext::CacheResult(uint32_t char_code, wchar_t unicode) {
  std::lock_guard<std::mutex> lock(cache_mutex_);
  charcode_cache_[char_code] = unicode;
}

void FontContext::EnsureLookupBuilt() {
  std::call_once(build_flag_, [this]() { BuildLookup(); });
}

void FontContext::BuildLookup() {
  // Pre-warm cache is populated lazily via CacheResult during tier resolution.
}

}  // namespace pdfium_font_decoder
