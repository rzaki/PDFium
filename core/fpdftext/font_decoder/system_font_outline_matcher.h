// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_SYSTEM_FONT_OUTLINE_MATCHER_H_
#define CORE_FPDFTEXT_FONT_DECODER_SYSTEM_FONT_OUTLINE_MATCHER_H_

#include <stdint.h>

#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include "core/fpdftext/font_decoder/outline_signature.h"

class CFX_Face;

namespace pdfium_font_decoder {

// Matches a glyph outline against installed Times New Roman and Arial
// (regular and bold). The font files are not vendored. A miss, or a signature
// shared by two characters, returns nullopt.
class SystemFontOutlineMatcher {
 public:
  SystemFontOutlineMatcher();
  ~SystemFontOutlineMatcher();

  SystemFontOutlineMatcher(const SystemFontOutlineMatcher&) = delete;
  SystemFontOutlineMatcher& operator=(const SystemFontOutlineMatcher&) = delete;

  std::optional<wchar_t> Match(CFX_Face* face,
                               uint32_t font_obj_num,
                               int glyph_index) const;

  // True when a confirmed reference font has no digit or Arabic letter at
  // this glyph id. Subsets that keep original ids use this for ToUnicode
  // values that name a letter the reference font does not.
  bool ReferenceOmitsGlyph(int glyph_index) const;

 private:
  struct GidMap {
    std::unordered_map<int, wchar_t> characters;
    std::unordered_set<int> ties;
    bool trusted = false;

    void Add(int glyph_index, wchar_t character);
    std::optional<wchar_t> Lookup(int glyph_index) const;
    bool Omits(int glyph_index) const;
  };

  void EnsureIndex() const;
  void BuildIndex() const;
  void IndexFace(CFX_Face* face, GidMap* gid_map) const;
  void ConfirmPreservedGlyphIds(CFX_Face* face) const;
  std::optional<wchar_t> MatchByTrustedGid(int glyph_index) const;

  mutable std::once_flag index_once_;
  mutable OutlineSignatureIndex index_;
  mutable GidMap times_gids_;
  mutable GidMap arial_gids_;
  mutable std::mutex cache_mutex_;
  mutable std::unordered_map<uint64_t, std::optional<wchar_t>> cache_;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_SYSTEM_FONT_OUTLINE_MATCHER_H_
