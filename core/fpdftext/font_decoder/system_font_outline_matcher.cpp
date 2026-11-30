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
};

constexpr ReferenceFace kReferenceFaces[] = {
    {"Times New Roman", pdfium::kFontWeightNormal},
    {"Times New Roman", pdfium::kFontWeightBold},
    {"Arial", pdfium::kFontWeightNormal},
    {"Arial", pdfium::kFontWeightBold},
};

uint64_t CacheKey(uint32_t font_obj_num, int glyph_index) {
  return (static_cast<uint64_t>(font_obj_num) << 32) |
         static_cast<uint32_t>(glyph_index);
}

}  // namespace

void SystemFontOutlineMatcher::GidMap::Add(int glyph_index, wchar_t character) {
  if (glyph_index <= 0 || character == 0 || ties.count(glyph_index) != 0) {
    return;
  }
  const auto it = characters.find(glyph_index);
  if (it == characters.end()) {
    characters.emplace(glyph_index, character);
    return;
  }
  if (it->second != character) {
    characters.erase(it);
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
  return trusted && ties.count(glyph_index) == 0 &&
         characters.count(glyph_index) == 0;
}

SystemFontOutlineMatcher::SystemFontOutlineMatcher() = default;
SystemFontOutlineMatcher::~SystemFontOutlineMatcher() = default;

std::optional<wchar_t> SystemFontOutlineMatcher::MatchByTrustedGid(
    int glyph_index) const {
  const std::optional<wchar_t> times = times_gids_.Lookup(glyph_index);
  const std::optional<wchar_t> arial = arial_gids_.Lookup(glyph_index);
  if (times_gids_.trusted && arial_gids_.trusted) {
    if (times && arial && *times == *arial) {
      return times;
    }
    return std::nullopt;
  }
  if (times_gids_.trusted) {
    return times;
  }
  if (arial_gids_.trusted) {
    return arial;
  }
  return std::nullopt;
}

std::optional<wchar_t> SystemFontOutlineMatcher::Match(
    CFX_Face* face,
    uint32_t font_obj_num,
    int glyph_index) const {
  if (!face || glyph_index <= 0) {
    return std::nullopt;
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
  ConfirmPreservedGlyphIds(face);
  std::optional<wchar_t> matched;
  std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
      static_cast<uint32_t>(glyph_index), /*dest_width=*/0,
      /*is_vertical=*/false, /*subst_font=*/nullptr);
  bool confirm_times = false;
  bool confirm_arial = false;
  if (path) {
    const uint64_t signature = OutlineSignature(*path);
    matched = index_.Lookup(signature);
    if (matched) {
      const std::optional<wchar_t> times_gid = times_gids_.Lookup(glyph_index);
      const std::optional<wchar_t> arial_gid = arial_gids_.Lookup(glyph_index);
      confirm_times = times_gid && *times_gid == *matched;
      confirm_arial = arial_gid && *arial_gid == *matched;
    } else {
      matched = index_.LookupNearest(RasterizeOutline(*path));
    }
  }

  std::lock_guard<std::mutex> lock(cache_mutex_);
  const bool gained_trust =
      (confirm_times && !times_gids_.trusted) ||
      (confirm_arial && !arial_gids_.trusted);
  if (confirm_times) {
    times_gids_.trusted = true;
  }
  if (confirm_arial) {
    arial_gids_.trusted = true;
  }
  if (gained_trust) {
    for (auto it = cache_.begin(); it != cache_.end();) {
      if (!it->second.has_value()) {
        it = cache_.erase(it);
      } else {
        ++it;
      }
    }
  }
  if (!matched) {
    matched = MatchByTrustedGid(glyph_index);
  }
  if (matched.has_value() || times_gids_.trusted || arial_gids_.trusted) {
    cache_[key] = matched;
  }
  return matched;
}

bool SystemFontOutlineMatcher::ReferenceOmitsGlyph(int glyph_index) const {
  if (glyph_index <= 0) {
    return false;
  }
  EnsureIndex();
  const bool times_omits = times_gids_.Omits(glyph_index);
  const bool arial_omits = arial_gids_.Omits(glyph_index);
  if (times_gids_.trusted && arial_gids_.trusted) {
    return times_omits && arial_omits;
  }
  if (times_gids_.trusted) {
    return times_omits;
  }
  if (arial_gids_.trusted) {
    return arial_omits;
  }
  return false;
}

void SystemFontOutlineMatcher::EnsureIndex() const {
  std::call_once(index_once_, [this] { BuildIndex(); });
}

void SystemFontOutlineMatcher::ConfirmPreservedGlyphIds(CFX_Face* face) const {
  auto confirm = [this, face](GidMap& gid_map) {
    if (gid_map.trusted || gid_map.characters.empty()) {
      return;
    }
    std::vector<std::pair<int, wchar_t>> entries(gid_map.characters.begin(),
                                                 gid_map.characters.end());
    std::sort(entries.begin(), entries.end(),
              [](const std::pair<int, wchar_t>& a,
                 const std::pair<int, wchar_t>& b) { return a.first < b.first; });
    for (const auto& entry : entries) {
      std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
          static_cast<uint32_t>(entry.first), /*dest_width=*/0,
          /*is_vertical=*/false, /*subst_font=*/nullptr);
      if (!path) {
        continue;
      }
      const std::optional<wchar_t> hit = index_.Lookup(OutlineSignature(*path));
      if (hit && *hit == entry.second) {
        gid_map.trusted = true;
        return;
      }
    }
  };
  confirm(times_gids_);
  confirm(arial_gids_);
}

void SystemFontOutlineMatcher::BuildIndex() const {
  if (!CFX_GEModule::Get()) {
    return;
  }

  for (const ReferenceFace& reference : kReferenceFaces) {
    CFX_Font font;
    font.LoadSubst(reference.name, /*bTrueType=*/true, FXFONT_USEEXTERNATTR,
                   reference.weight, /*italic_angle=*/0, FX_CodePage::kDefANSI,
                   /*bVertical=*/false);
    RetainPtr<CFX_Face> face = font.GetFace();
    if (!face) {
      continue;
    }
    face->SelectCharMap(fxge::FontEncoding::kUnicode);
    GidMap* gid_map =
        reference.name[0] == 'A' ? &arial_gids_ : &times_gids_;
    IndexFace(face.Get(), gid_map);
  }
}

void SystemFontOutlineMatcher::IndexFace(CFX_Face* face, GidMap* gid_map) const {
  auto consider = [this, face, gid_map](uint32_t codepoint) {
    const std::optional<wchar_t> indexed =
        IndexedCharacterForCodepoint(codepoint);
    if (!indexed.has_value()) {
      return;
    }
    const int glyph_index = face->GetCharIndex(codepoint);
    if (glyph_index <= 0) {
      return;
    }
    gid_map->Add(glyph_index, *indexed);
    std::unique_ptr<CFX_Path> path = face->LoadGlyphPath(
        static_cast<uint32_t>(glyph_index), /*dest_width=*/0,
        /*is_vertical=*/false, /*subst_font=*/nullptr);
    if (!path) {
      return;
    }
    const uint64_t signature = OutlineSignature(*path);
    index_.Add(signature, *indexed);
    index_.AddRaster(RasterizeOutline(*path), *indexed);
  };

  for (uint32_t codepoint = '0'; codepoint <= '9'; ++codepoint) {
    consider(codepoint);
  }
  for (uint32_t codepoint = 0x0621; codepoint <= 0x064A; ++codepoint) {
    consider(codepoint);
  }
  for (uint32_t codepoint = 0xFE80; codepoint <= 0xFEFC; ++codepoint) {
    consider(codepoint);
  }
}

}  // namespace pdfium_font_decoder
