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
#include <vector>

#include "core/fpdftext/font_decoder/outline_signature.h"

class CFX_Face;

namespace pdfium_font_decoder {

// Matches a glyph outline against installed Times New Roman, Arial, and
// Simplified Arabic (regular and bold). The font files are not vendored.
// A miss, or a signature shared by two characters, returns nullopt.
class SystemFontOutlineMatcher {
 public:
  SystemFontOutlineMatcher();
  ~SystemFontOutlineMatcher();

  SystemFontOutlineMatcher(const SystemFontOutlineMatcher&) = delete;
  SystemFontOutlineMatcher& operator=(const SystemFontOutlineMatcher&) = delete;

  // `raster_distance` is -1 for an exact outline signature or a trusted glyph
  // id answer, otherwise the Hamming distance of the nearest-raster match.
  struct Result {
    std::optional<wchar_t> character;
    int raster_distance = -1;
  };

  Result MatchWithConfidence(CFX_Face* face,
                             uint32_t font_obj_num,
                             int glyph_index) const;

  std::optional<wchar_t> Match(CFX_Face* face,
                               uint32_t font_obj_num,
                               int glyph_index) const {
    return MatchWithConfidence(face, font_obj_num, glyph_index).character;
  }

  // True when every reference font confirmed for `font_obj_num` has no digit
  // or Arabic letter at this glyph id. Subsets that keep original ids use this
  // for ToUnicode values that name a letter the reference font does not.
  // Trust is tracked strictly per `font_obj_num` so a second font on the same
  // page cannot contaminate unrelated fonts (LEG-016).
  bool ReferenceOmitsGlyph(uint32_t font_obj_num, int glyph_index) const;

 private:
  struct GidMap {
    std::unordered_map<int, wchar_t> characters;
    std::unordered_map<int, uint64_t> signatures;
    std::unordered_set<int> ties;

    void Add(int glyph_index, wchar_t character, uint64_t signature);
    std::optional<wchar_t> Lookup(int glyph_index) const;
    bool Omits(int glyph_index) const;
  };

  void EnsureIndex() const;
  void BuildIndex() const;
  void IndexFace(CFX_Face* face,
                 GidMap* gid_map,
                 bool add_rasters,
                 bool index_gsub) const;
  uint32_t ConfirmPreservedGlyphIds(CFX_Face* face,
                                    uint32_t font_obj_num) const;
  std::optional<wchar_t> MatchByTrustedGid(uint32_t trusted_mask,
                                           int glyph_index) const;
  bool AllTrustedFacesOmit(uint32_t trusted_mask, int glyph_index) const;

  mutable std::once_flag index_once_;
  mutable OutlineSignatureIndex index_;
  mutable std::vector<GidMap> gid_maps_;
  mutable std::mutex cache_mutex_;
  mutable std::unordered_map<uint32_t, uint32_t> trusted_faces_by_font_;
  mutable std::unordered_map<uint64_t, Result> cache_;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_SYSTEM_FONT_OUTLINE_MATCHER_H_
