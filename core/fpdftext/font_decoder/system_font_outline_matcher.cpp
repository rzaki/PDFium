// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/system_font_outline_matcher.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "core/fxcrt/fx_codepage.h"
#include "core/fxcrt/retain_ptr.h"
#include "core/fxge/cfx_face.h"
#include "core/fxge/cfx_font.h"
#include "core/fxge/cfx_path.h"
#include "core/fxge/cfx_gemodule.h"
#include "core/fxge/fx_font.h"
#include "core/fxge/fx_fontencoding.h"

namespace pdfium_font_decoder {
namespace {

struct ReferenceFace {
  const char* name;
  int weight;
  bool add_rasters;
  bool index_gsub;
};

// Note: CFX_FontMapper::FindSubstFont resets weight to normal when an
// installed family matches and the name carries no style suffix, so bold
// reference faces must include ",Bold" in their name.
constexpr ReferenceFace kReferenceFaces[] = {
    {"Times New Roman", pdfium::kFontWeightNormal, true, false},
    {"Times New Roman,Bold", pdfium::kFontWeightBold, true, false},
    {"Arial", pdfium::kFontWeightNormal, true, false},
    {"Arial,Bold", pdfium::kFontWeightBold, true, false},
    {"Simplified Arabic", pdfium::kFontWeightNormal, false, true},
    {"Simplified Arabic,Bold", pdfium::kFontWeightBold, false, true},
};

constexpr uint32_t kGsubTableTag = 0x47535542u;  // 'GSUB'
constexpr size_t kMaxGsubTableBytes = 4 * 1024 * 1024;

uint64_t CacheKey(uint32_t font_obj_num, int glyph_index) {
  return (static_cast<uint64_t>(font_obj_num) << 32) |
         static_cast<uint32_t>(glyph_index);
}

}  // namespace

void SystemFontOutlineMatcher::GidMap::Add(int glyph_index,
                                           wchar_t character,
                                           uint64_t signature) {
  if (glyph_index <= 0 || character == 0 || ties.count(glyph_index) != 0) {
    return;
  }
  const auto it = characters.find(glyph_index);
  if (it == characters.end()) {
    characters.emplace(glyph_index, character);
    if (signature != 0) {
      signatures.emplace(glyph_index, signature);
    }
    return;
  }
  if (it->second != character) {
    characters.erase(it);
    signatures.erase(glyph_index);
    ties.insert(glyph_index);
  }
}

std::optional<wchar_t> SystemFontOutlineMatcher::GidMap::Lookup(
    int glyph_index) const {
  if (ties.count(glyph_index) != 0) {
    return std::nullopt;
  }
  const auto it = characters.find(glyph_index);
  if (it == characters.end()) {
    return std::nullopt;
  }
  return it->second;
}

bool SystemFontOutlineMatcher::GidMap::Omits(int glyph_index) const {
  return ties.count(glyph_index) == 0 && characters.count(glyph_index) == 0;
}

SystemFontOutlineMatcher::SystemFontOutlineMatcher() = default;
SystemFontOutlineMatcher::~SystemFontOutlineMatcher() = default;

std::optional<wchar_t> SystemFontOutlineMatcher::MatchByTrustedGid(
    uint32_t trusted_mask,
    int glyph_index) const {
  if (trusted_mask == 0) {
    return std::nullopt;
  }
  std::optional<wchar_t> agreed;
  for (size_t i = 0; i < gid_maps_.size(); ++i) {
    if ((trusted_mask & (1u << i)) == 0) {
      continue;
    }
    const std::optional<wchar_t> hit = gid_maps_[i].Lookup(glyph_index);
    if (!hit.has_value()) {
      return std::nullopt;
    }
    if (!agreed.has_value()) {
      agreed = hit;
    } else if (*agreed != *hit) {
      return std::nullopt;
    }
  }
  return agreed;
}

SystemFontOutlineMatcher::Result SystemFontOutlineMatcher::MatchWithConfidence(
    CFX_Face* face,
    uint32_t font_obj_num,
    int glyph_index) const {
  if (!face || glyph_index <= 0) {
    return Result();
  }

  const uint64_t key = CacheKey(font_obj_num, glyph_index);
  {
    std::lock_guard<std::mutex> lock(cache_mutex_);
    const auto it = cache_.find(key);
    if (it != cache_.end()) {
      return it->second;
    }
  }

  EnsureIndex();
  const uint32_t trusted_mask = ConfirmPreservedGlyphIds(face, font_obj_num);
  std::optional<wchar_t> matched;
  int raster_distance = -1;
  if (trusted_mask != 0) {
    // This font preserves the GID table of one or more reference faces. Trust
    // their exact GID mapping directly and do not let another face's outline
    // or fuzzy raster hijack an omitted glyph (e.g. a justification stretcher
    // bar like Times New Roman GID 0x0467 matching another face's tatweel).
    matched = MatchByTrustedGid(trusted_mask, glyph_index);
    if (!matched && !AllTrustedFacesOmit(trusted_mask, glyph_index)) {
      std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
          static_cast<uint32_t>(glyph_index), /*dest_width=*/0,
          /*is_vertical=*/false, /*subst_font=*/nullptr);
      if (path) {
        matched = index_.Lookup(OutlineSignature(*path));
      }
    }
  } else {
    std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
        static_cast<uint32_t>(glyph_index), /*dest_width=*/0,
        /*is_vertical=*/false, /*subst_font=*/nullptr);
    if (path) {
      const uint64_t signature = OutlineSignature(*path);
      matched = index_.Lookup(signature);
    }
    if (!matched && path) {
      int distance = 0;
      matched = index_.LookupNearest(RasterizeOutline(*path), &distance);
      if (matched) {
        raster_distance = distance;
      }
    }
  }

  Result result;
  result.character = matched;
  result.raster_distance = raster_distance;
  {
    std::lock_guard<std::mutex> lock(cache_mutex_);
    cache_[key] = result;
  }
  return result;
}

bool SystemFontOutlineMatcher::AllTrustedFacesOmit(uint32_t trusted_mask,
                                                   int glyph_index) const {
  if (trusted_mask == 0 || glyph_index <= 0) {
    return false;
  }
  for (size_t i = 0; i < gid_maps_.size(); ++i) {
    if ((trusted_mask & (1u << i)) == 0) {
      continue;
    }
    if (!gid_maps_[i].Omits(glyph_index)) {
      return false;
    }
  }
  return true;
}

bool SystemFontOutlineMatcher::ReferenceOmitsGlyph(uint32_t font_obj_num,
                                                   int glyph_index) const {
  if (glyph_index <= 0) {
    return false;
  }
  EnsureIndex();
  uint32_t trusted_mask = 0;
  {
    std::lock_guard<std::mutex> lock(cache_mutex_);
    const auto it = trusted_faces_by_font_.find(font_obj_num);
    if (it == trusted_faces_by_font_.end()) {
      return false;
    }
    trusted_mask = it->second;
  }
  return AllTrustedFacesOmit(trusted_mask, glyph_index);
}

void SystemFontOutlineMatcher::EnsureIndex() const {
  std::call_once(index_once_, [this] { BuildIndex(); });
}

uint32_t SystemFontOutlineMatcher::ConfirmPreservedGlyphIds(
    CFX_Face* face,
    uint32_t font_obj_num) const {
  {
    std::lock_guard<std::mutex> lock(cache_mutex_);
    const auto it = trusted_faces_by_font_.find(font_obj_num);
    if (it != trusted_faces_by_font_.end()) {
      return it->second;
    }
  }

  uint32_t mask = 0;
  for (size_t i = 0; i < gid_maps_.size(); ++i) {
    const GidMap& gid_map = gid_maps_[i];
    if (gid_map.signatures.empty()) {
      continue;
    }
    std::vector<std::pair<int, uint64_t>> entries(gid_map.signatures.begin(),
                                                  gid_map.signatures.end());
    std::sort(entries.begin(), entries.end(),
              [](const std::pair<int, uint64_t>& a,
                 const std::pair<int, uint64_t>& b) {
                return a.first < b.first;
              });
    for (const auto& entry : entries) {
      const auto char_it = gid_map.characters.find(entry.first);
      if (char_it == gid_map.characters.end() || char_it->second == 0x0640) {
        continue;
      }
      std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
          static_cast<uint32_t>(entry.first), /*dest_width=*/0,
          /*is_vertical=*/false, /*subst_font=*/nullptr);
      if (!path) {
        continue;
      }
      const uint64_t sig = OutlineSignature(*path);
      if (sig != 0 && sig == entry.second) {
        mask |= (1u << i);
        break;
      }
    }
  }

  std::lock_guard<std::mutex> lock(cache_mutex_);
  trusted_faces_by_font_[font_obj_num] = mask;
  return mask;
}

void SystemFontOutlineMatcher::BuildIndex() const {
  if (!CFX_GEModule::Get()) {
    return;
  }

  gid_maps_.resize(std::size(kReferenceFaces));
  for (size_t i = 0; i < std::size(kReferenceFaces); ++i) {
    const ReferenceFace& reference = kReferenceFaces[i];
    CFX_Font font;
    font.LoadSubst(reference.name, /*bTrueType=*/true, FXFONT_USEEXTERNATTR,
                   reference.weight, /*italic_angle=*/0, FX_CodePage::kDefANSI,
                   /*bVertical=*/false);
    RetainPtr<CFX_Face> face = font.GetFace();
    if (!face) {
      continue;
    }
    face->SelectCharMap(fxge::FontEncoding::kUnicode);
    IndexFace(face.Get(), &gid_maps_[i], reference.add_rasters,
              reference.index_gsub);
  }
}

void SystemFontOutlineMatcher::IndexFace(CFX_Face* face,
                                         GidMap* gid_map,
                                         bool add_rasters,
                                         bool index_gsub) const {
  std::unordered_map<uint16_t, wchar_t> gsub_seeds;
  std::unordered_set<uint16_t> gsub_seed_ties;

  auto consider = [this, face, gid_map, add_rasters, &gsub_seeds,
                   &gsub_seed_ties](uint32_t codepoint) {
    const std::optional<wchar_t> indexed =
        IndexedCharacterForCodepoint(codepoint);
    if (!indexed.has_value()) {
      return;
    }
    const int glyph_index = face->GetCharIndex(codepoint);
    if (glyph_index <= 0) {
      return;
    }
    uint64_t signature = 0;
    std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
        static_cast<uint32_t>(glyph_index), /*dest_width=*/0,
        /*is_vertical=*/false, /*subst_font=*/nullptr);
    if (path) {
      signature = OutlineSignature(*path);
      index_.Add(signature, *indexed);
      if (add_rasters) {
        index_.AddRaster(RasterizeOutline(*path), *indexed);
      }
    }
    gid_map->Add(glyph_index, *indexed, signature);

    if (IsArabicLetterCodepoint(*indexed) && glyph_index <= 0xFFFF) {
      const uint16_t gid16 = static_cast<uint16_t>(glyph_index);
      if (gsub_seed_ties.count(gid16) == 0) {
        const auto it = gsub_seeds.find(gid16);
        if (it == gsub_seeds.end()) {
          gsub_seeds.emplace(gid16, *indexed);
        } else if (it->second != *indexed) {
          gsub_seeds.erase(it);
          gsub_seed_ties.insert(gid16);
        }
      }
    }
  };

  for (uint32_t codepoint = '0'; codepoint <= '9'; ++codepoint) {
    consider(codepoint);
  }
  // LEG-057: Eastern Arabic-Indic (Hindi) digits so lying ASCII /ToUnicode
  // maps can be corrected from the glyph outline.
  for (uint32_t codepoint = 0x0660; codepoint <= 0x0669; ++codepoint) {
    consider(codepoint);
  }
  for (uint32_t codepoint = 0x0621; codepoint <= 0x064A; ++codepoint) {
    consider(codepoint);
  }
  for (uint32_t codepoint = 0xFE80; codepoint <= 0xFEFC; ++codepoint) {
    consider(codepoint);
  }

  if (!index_gsub) {
    return;
  }

  // Index OpenType GSUB single/alternate-substituted contextual Arabic glyphs
  // (e.g. Simplified Arabic medial/final alternates not listed in cmap).
  const size_t gsub_size = face->GetSfntTable(kGsubTableTag, {});
  if (gsub_size < 10 || gsub_size > kMaxGsubTableBytes || gsub_seeds.empty()) {
    return;
  }
  std::vector<uint8_t> gsub_data(gsub_size);
  if (face->GetSfntTable(kGsubTableTag, gsub_data) != gsub_size) {
    return;
  }
  const std::unordered_map<uint16_t, wchar_t> derived =
      DeriveGsubSingleLetterGids(gsub_data, gsub_seeds);
  for (const auto& entry : derived) {
    const int glyph_index = entry.first;
    if (gid_map->characters.count(glyph_index) != 0 ||
        gid_map->ties.count(glyph_index) != 0) {
      continue;
    }
    uint64_t signature = 0;
    std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
        static_cast<uint32_t>(glyph_index), /*dest_width=*/0,
        /*is_vertical=*/false, /*subst_font=*/nullptr);
    if (path) {
      signature = OutlineSignature(*path);
      index_.Add(signature, entry.second);
    }
    gid_map->Add(glyph_index, entry.second, signature);
  }
}

}  // namespace pdfium_font_decoder
