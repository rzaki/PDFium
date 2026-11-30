// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_FONT_CONTEXT_H_
#define CORE_FPDFTEXT_FONT_DECODER_FONT_CONTEXT_H_

#include <mutex>
#include <optional>
#include <unordered_map>

#include "core/fxge/cfx_face.h"
#include "core/fxcrt/retain_ptr.h"

namespace pdfium_font_decoder {

struct FontContext {
  FontContext();
  ~FontContext();

  uint32_t font_obj_num = 0;
  RetainPtr<CFX_Face> face;

  std::optional<wchar_t> LookupCached(uint32_t char_code) const;
  void CacheResult(uint32_t char_code, wchar_t unicode);

  void EnsureLookupBuilt();

 private:
  void BuildLookup();

  mutable std::mutex cache_mutex_;
  std::unordered_map<uint32_t, wchar_t> charcode_cache_;
  std::once_flag build_flag_;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_FONT_CONTEXT_H_
