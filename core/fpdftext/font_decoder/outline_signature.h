// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_FONT_DECODER_OUTLINE_SIGNATURE_H_
#define CORE_FPDFTEXT_FONT_DECODER_OUTLINE_SIGNATURE_H_

#include <stdint.h>

#include <optional>
#include <unordered_map>
#include <vector>

#include "core/fxcrt/span.h"
#include "core/fxcrt/widestring.h"

class CFX_Path;

namespace pdfium_font_decoder {

// Scale-invariant contour hash. Empty outlines hash to 0 and are not indexed.
uint64_t OutlineSignature(const CFX_Path& path);

// 32x32 occupancy of the normalized outline. Used when the exact hash misses
// because a subset dropped or added a few contour points.
struct GlyphRaster {
  static constexpr int kSize = 32;
  static constexpr int kWordCount = kSize * kSize / 64;
  uint64_t words[kWordCount] = {};

  void Set(int x, int y);
  int Hamming(const GlyphRaster& other) const;
  bool IsEmpty() const;
};

GlyphRaster RasterizeOutline(const CFX_Path& path);

// Drawn orientation of a bracket-like glyph. kOpening opens toward +x, like
// the shape of "(" "[" "{" "<" "«"; kClosing opens toward -x, like ")" "]".
enum class BracketShape { kUnknown, kOpening, kClosing };

// Classifies a bracket outline in glyph space: the tips of an opening bracket
// lie to the right of its middle, those of a closing bracket to the left.
// Returns kUnknown when the outline is empty or too symmetric to tell.
BracketShape ClassifyBracketShape(const CFX_Path& path);

// The shape a character is normally drawn with. nullopt for characters that
// have no mirrored counterpart among ( ) [ ] { } < > « » ‹ ›.
std::optional<BracketShape> StandardBracketShape(wchar_t ch);

// True when a glyph that ToUnicode names `ch` is drawn with the opposite
// shape, i.e. the font program already holds the mirrored (RTL) form and the
// character is the logical one. Mirroring it again for RTL emission would
// swap the brackets. `drawn` is the outline orientation in glyph space and
// `x_flipped` tells that the text matrix mirrors the x axis.
bool IsPreMirroredBracket(wchar_t ch, BracketShape drawn, bool x_flipped);

bool IsAsciiDigit(wchar_t ch);

// Eastern Arabic-Indic digits U+0660..U+0669 (Hindi digits).
bool IsEasternArabicIndicDigit(wchar_t ch);

// Basic Arabic letters U+0621..U+064A.
bool IsArabicLetterCodepoint(wchar_t ch);

// Base letter of the dotless skeleton `ch` is drawn on (ba for ba ta tha nun
// ya, ha for jim ha kha, ...), or 0 when `ch` has no dot or hamza variants.
wchar_t DotlessLetterFamily(wchar_t ch);

// True when `a` and `b` are different letters that share a skeleton and differ
// only by dots or a hamza. A 32x32 raster cannot tell these apart reliably.
bool AreDotVariants(wchar_t a, wchar_t b);

// Dots counted on a glyph outline: small closed contours above and below the
// centre of the largest contour.
struct OutlineDots {
  int above = 0;
  int below = 0;
  bool operator==(const OutlineDots& other) const {
    return above == other.above && below == other.below;
  }
};

// nullopt when the outline is empty.
std::optional<OutlineDots> CountOutlineDots(const CFX_Path& path);

// Dots a letter carries (ba: one below, ta: two above). nullopt for letters
// outside the dotted families.
std::optional<OutlineDots> ExpectedLetterDots(wchar_t letter);

// The one letter of `member`'s family that carries `dots`, or nullopt when
// none or several do.
std::optional<wchar_t> LetterInFamilyWithDots(wchar_t member,
                                              const OutlineDots& dots);

// Digits, Arabic letters, and Arabic presentation forms. Single-letter forms
// map to the base letter. Lam-alef ligatures (U+FEF5..U+FEFC) map to the
// isolated ligature codepoint (U+FEF5, U+FEF7, U+FEF9 or U+FEFB); use
// DecomposeLamAlef() to turn that into two letters.
std::optional<wchar_t> IndexedCharacterForCodepoint(uint32_t codepoint);

// Splits a lam-alef ligature codepoint (U+FEF5..U+FEFC) into lam followed by
// the matching alef variant. Returns nullopt for any other character.
std::optional<WideString> DecomposeLamAlef(wchar_t ligature);

// Walks single-glyph substitution edges (LookupType 1 SingleSubst and
// LookupType 3 AlternateSubst, unwrapping LookupType 7 ExtensionSubst) in an
// OpenType GSUB table, starting from `seed_gids` (GID -> base letter).
// Returns every GID that resolves to a single unambiguous letter; any GID
// reachable from two different letters is omitted.
std::unordered_map<uint16_t, wchar_t> DeriveGsubSingleLetterGids(
    pdfium::span<const uint8_t> gsub_data,
    const std::unordered_map<uint16_t, wchar_t>& seed_gids);

// Maps a signature to one character. A signature claimed by two different
// characters is a tie and Lookup() returns nullopt.
class OutlineSignatureIndex {
 public:
  void Add(uint64_t signature, wchar_t character);
  void AddRaster(const GlyphRaster& raster, wchar_t character);
  std::optional<wchar_t> Lookup(uint64_t signature) const;
  // Nearest raster when one character is clearly closer than the rest.
  // When `distance_out` is set and a character is returned, it receives the
  // Hamming distance of the winning raster.
  std::optional<wchar_t> LookupNearest(const GlyphRaster& raster,
                                       int* distance_out = nullptr) const;

 private:
  struct Slot {
    wchar_t character = 0;
    bool tie = false;
  };
  struct RasterEntry {
    GlyphRaster raster;
    wchar_t character = 0;
  };

  std::unordered_map<uint64_t, Slot> slots_;
  std::vector<RasterEntry> rasters_;
};

}  // namespace pdfium_font_decoder

#endif  // CORE_FPDFTEXT_FONT_DECODER_OUTLINE_SIGNATURE_H_
