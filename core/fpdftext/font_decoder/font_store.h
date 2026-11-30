// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_FONT_STORE_H_
#define CORE_FPDFTEXT_FONT_DECODER_FONT_STORE_H_

#include <memory>
#include <shared_mutex>
#include <unordered_map>

#include "core/fpdftext/font_decoder/font_decoder_interfaces.h"

namespace pdfium_font_decoder {

class FontStore final : public IFontStore {
 public:
  FontStore();
  ~FontStore() override;

  FontContext* GetOrCreate(uint32_t font_obj_num) override;
  void BindFace(uint32_t font_obj_num, RetainPtr<CFX_Face> face) override;

 private:
  mutable std::shared_mutex mutex_;
  std::unordered_map<uint32_t, std::unique_ptr<FontContext>> cache_;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_FONT_STORE_H_
