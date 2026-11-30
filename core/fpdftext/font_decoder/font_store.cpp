// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/font_store.h"

#include "core/fxge/cfx_face.h"

namespace pdfium_font_decoder {

FontStore::FontStore() = default;
FontStore::~FontStore() = default;

FontContext* FontStore::GetOrCreate(uint32_t font_obj_num) {
  {
    std::shared_lock read_lock(mutex_);
    auto it = cache_.find(font_obj_num);
    if (it != cache_.end()) {
      return it->second.get();
    }
  }
  std::unique_lock write_lock(mutex_);
  auto& slot = cache_[font_obj_num];
  if (!slot) {
    slot = std::make_unique<FontContext>();
    slot->font_obj_num = font_obj_num;
  }
  return slot.get();
}

void FontStore::BindFace(uint32_t font_obj_num, RetainPtr<CFX_Face> face) {
  FontContext* context = GetOrCreate(font_obj_num);
  context->face = std::move(face);
}

}  // namespace pdfium_font_decoder
