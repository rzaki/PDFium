// Copyright 2014 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Original code copyright 2014 Foxit Software Inc. http://www.foxitsoftware.com

#include "core/fpdftext/cpdf_textpage.h"

#include "core/fpdftext/cpdf_textpage_arabic_char.h"
#include "core/fpdftext/cpdf_textpage_arabic_extract.h"
#include "core/fpdftext/cpdf_textpage_bidi_order.h"
#include "core/fpdftext/cpdf_textpage_columns.h"
#include "core/fpdftext/cpdf_textpage_diacritic_anchor.h"
#include "core/fpdftext/cpdf_textpage_diacritic_trace.h"
#include "core/fpdftext/cpdf_textpage_table_frame.h"
#include "core/fpdftext/cpdf_textpage_digit_trace.h"
#include "core/fpdftext/font_decoder/cpdf_font_decoder_adapter.h"
#include "core/fpdftext/font_decoder/font_decoder_types.h"

#include <math.h>
#include <stdint.h>

#include <cstdio>
#include <optional>
#include <string>

#include <algorithm>
#include <array>
#include <numeric>
#include <utility>
#include <vector>

#include "core/fpdfapi/font/cpdf_cidfont.h"
#include "core/fpdfapi/font/cpdf_font.h"
#include "core/fpdfapi/page/cpdf_form.h"
#include "core/fpdfapi/page/cpdf_formobject.h"
#include "core/fpdfapi/page/cpdf_page.h"
#include "core/fpdfapi/page/cpdf_pageobject.h"
#include "core/fpdfapi/page/cpdf_pathobject.h"
#include "core/fpdfapi/page/cpdf_textobject.h"
#include "core/fpdfapi/parser/cpdf_dictionary.h"
#include "core/fpdfapi/parser/cpdf_string.h"
#include "core/fpdftext/unicodenormalizationdata.h"
#include "core/fxcrt/check.h"
#include "core/fxcrt/check_op.h"
#include "core/fxcrt/compiler_specific.h"
#include "core/fxcrt/data_vector.h"
#include "core/fxcrt/fx_bidi.h"
#include "core/fxcrt/fx_extension.h"
#include "core/fxcrt/fx_unicode.h"
#include "core/fxcrt/notreached.h"
#include "core/fxcrt/span.h"
#include "core/fxcrt/stl_util.h"

namespace {

constexpr float kDefaultFontSize = 1.0f;
constexpr float kSizeEpsilon = 0.01f;

#if PDFIUM_RTL_DIGIT_TRACE
bool IsWesternDigitForTrace(wchar_t ch) {
  return ch >= L'0' && ch <= L'9';
}

void LogOptionalDigit(const char* label, std::optional<wchar_t> digit) {
  if (digit && IsWesternDigitForTrace(*digit)) {
    fprintf(stdout, "%s'%c'", label, static_cast<char>(*digit));
  } else {
    fprintf(stdout, "%s'-'", label);
  }
}

void LogWesternDigitGlyphTrace(
    uint32_t font_obj_num,
    uint32_t char_code,
    wchar_t tounicode,
    const pdfium_font_decoder::WesternDigitTraceResult& trace,
    wchar_t chosen,
    const CFX_FloatRect& char_box) {
  const char* tier1_name = trace.tier1_glyph_name.IsEmpty()
                               ? "(none)"
                               : trace.tier1_glyph_name.c_str();
  fprintf(
      stdout, "[FONT_%u] GID: 0x%04X | ToUnicode: '%c' | Tier1_Name: \"%s\" | ",
      font_obj_num, char_code,
      IsWesternDigitForTrace(tounicode) ? static_cast<char>(tounicode) : '?',
      tier1_name);
  LogOptionalDigit("Tier2b_CMap: ", trace.tier2b_unicode);
  fprintf(stdout, " | Chosen: '%c' | BBox_Left: %.2f | BBox_Right: %.2f\n",
          IsWesternDigitForTrace(chosen) ? static_cast<char>(chosen) : '?',
          char_box.left, char_box.right);
  fflush(stdout);
}
#endif  // PDFIUM_RTL_DIGIT_TRACE

constexpr std::array<pdfium::span<const uint16_t>, 3>
    kUnicodeDataNormalizationMaps = {{kUnicodeDataNormalizationMap2,
                                      kUnicodeDataNormalizationMap3,
                                      kUnicodeDataNormalizationMap4}};

float NormalizeThreshold(float threshold, int t1, int t2, int t3) {
  DCHECK(t1 < t2);
  DCHECK(t2 < t3);
  if (threshold < t1) {
    return threshold / 2.0f;
  }
  if (threshold < t2) {
    return threshold / 4.0f;
  }
  if (threshold < t3) {
    return threshold / 5.0f;
  }
  return threshold / 6.0f;
}

float CalculateBaseSpace(const CPDF_TextObject* pTextObj,
                         const CFX_Matrix& matrix) {
  const size_t nItems = pTextObj->CountItems();
  const float char_space = pTextObj->text_state().GetCharSpace();
  if (char_space == 0.0f || nItems < 3) {
    return 0.0f;
  }

  bool bAllChar = true;
  const float spacing = matrix.TransformDistance(char_space);
  const float fontsize_h = pTextObj->text_state().GetFontSizeH();
  float base_space = spacing;
  for (size_t i = 0; i < nItems; ++i) {
    CPDF_TextObject::Item item = pTextObj->GetItemInfo(i);
    if (item.char_code_ == 0xffffffff) {
      float kerning = -fontsize_h * item.origin_.x / 1000;
      base_space = std::min(base_space, kerning + spacing);
      bAllChar = false;
    }
  }
  if (base_space < 0.0 || (nItems == 3 && !bAllChar)) {
    return 0.0f;
  }

  return base_space;
}

float CalculateBaseSpaceAdjustment(const CPDF_TextObject* pTextObj,
                                   const CFX_Matrix& matrix) {
  float char_space = pTextObj->text_state().GetCharSpace();
  if (char_space > 0.001f) {
    return -matrix.TransformDistance(char_space);
  }
  if (char_space < -0.001f) {
    return matrix.TransformDistance(fabs(char_space));
  }
  return 0.0f;
}

DataVector<wchar_t> GetUnicodeNormalization(wchar_t wch) {
  wch = wch & 0xFFFF;
  wchar_t wFind = kUnicodeDataNormalization[wch];
  if (!wFind) {
    return DataVector<wchar_t>(1, wch);
  }
  if (wFind >= 0x8000) {
    return DataVector<wchar_t>(1,
                               kUnicodeDataNormalizationMap1[wFind - 0x8000]);
  }
  wch = wFind & 0x0FFF;
  wFind >>= 12;
  auto maps = kUnicodeDataNormalizationMaps[wFind - 2].subspan(
      static_cast<size_t>(wch));
  if (wFind == 4) {
    wFind = maps.front();
    maps = maps.subspan<1u>();
  }
  const auto range = maps.first(static_cast<size_t>(wFind));
  return DataVector<wchar_t>(range.begin(), range.end());
}

float MaskPercentFilled(const std::vector<bool>& mask,
                        int32_t start,
                        int32_t end) {
  if (start >= end) {
    return 0;
  }
  float count = std::count_if(mask.begin() + start, mask.begin() + end,
                              [](bool r) { return r; });
  return count / (end - start);
}

bool IsControlChar(const CPDF_TextPage::CharInfo& char_info) {
  switch (char_info.unicode()) {
    case 0x2:
    case 0x3:
    case 0x93:
    case 0x94:
    case 0x96:
    case 0x97:
    case 0x98:
    case 0xfffe:
      return char_info.char_type() != CPDF_TextPage::CharType::kHyphen;
    default:
      return false;
  }
}

bool IsHyphenCode(wchar_t c) {
  return c == 0x2D || c == 0xAD;
}

bool IsNormalCharacter(const CPDF_TextPage::CharInfo& char_info) {
  return char_info.unicode() != 0 ? !IsControlChar(char_info)
                                  : char_info.char_code() != 0;
}

bool IsRectIntersect(const CFX_FloatRect& rect1, const CFX_FloatRect& rect2) {
  CFX_FloatRect rect = rect1;
  rect.Intersect(rect2);
  return !rect.IsEmpty();
}

bool IsRightToLeft(const CPDF_TextObject& text_obj) {
  RetainPtr<const CPDF_Font> font = text_obj.GetFont();
  const size_t nItems = text_obj.CountItems();
  WideString str;
  str.Reserve(nItems);
  for (size_t i = 0; i < nItems; ++i) {
    CPDF_TextObject::Item item = text_obj.GetItemInfo(i);
    if (item.char_code_ == 0xffffffff) {
      continue;
    }
    WideString unicode = font->UnicodeFromCharCode(item.char_code_);
    wchar_t wChar = !unicode.IsEmpty() ? unicode[0] : 0;
    if (wChar == 0) {
      wChar = item.char_code_;
    }
    if (wChar) {
      str += wChar;
    }
  }
  return CFX_BidiString(str).OverallDirection() ==
         CFX_BidiChar::Direction::kRight;
}

// True when most glyphs have no Unicode mapping, so the direction cannot be
// read from the text itself.
bool HasMostlyUnresolvedGlyphs(const CPDF_TextObject& text_obj) {
  RetainPtr<const CPDF_Font> font = text_obj.GetFont();
  size_t total = 0;
  size_t unresolved = 0;
  for (size_t i = 0; i < text_obj.CountItems(); ++i) {
    CPDF_TextObject::Item item = text_obj.GetItemInfo(i);
    if (item.char_code_ == 0xffffffff) {
      continue;
    }
    ++total;
    if (font->UnicodeFromCharCode(item.char_code_).IsEmpty()) {
      ++unresolved;
    }
  }
  return total > 0 && unresolved * 2 > total;
}

bool HasBidiDigitInTextObject(const CPDF_TextObject& text_obj) {
  RetainPtr<const CPDF_Font> font = text_obj.GetFont();
  for (size_t i = 0; i < text_obj.CountItems(); ++i) {
    CPDF_TextObject::Item item = text_obj.GetItemInfo(i);
    if (item.char_code_ == 0xffffffff) {
      continue;
    }
    WideString unicode = font->UnicodeFromCharCode(item.char_code_);
    wchar_t wch = !unicode.IsEmpty() ? unicode[0] : 0;
    if (!wch) {
      wch = static_cast<wchar_t>(item.char_code_);
    }
    FX_BIDICLASS bidi_class = pdfium::unicode::GetBidiClass(wch);
    if (bidi_class == FX_BIDICLASS::kEN || bidi_class == FX_BIDICLASS::kAN) {
      return true;
    }
  }
  return false;
}

int GetCharWidth(uint32_t charCode, CPDF_Font* font) {
  if (charCode == CPDF_Font::kInvalidCharCode) {
    return 0;
  }

  int w = font->GetCharWidthF(charCode);
  if (w > 0) {
    return w;
  }

  ByteString str;
  font->AppendChar(&str, charCode);
  w = font->GetStringWidth(str.AsStringView());
  if (w > 0) {
    return w;
  }

  FX_RECT rect = font->GetCharBBox(charCode);
  if (!rect.Valid()) {
    return 0;
  }

  return std::max(rect.Width(), 0);
}

float CalculateSpaceThreshold(CPDF_Font* font,
                              float fontsize_h,
                              uint32_t char_code) {
  const uint32_t space_charcode = font->CharCodeFromUnicode(' ');
  float threshold = 0;
  if (space_charcode != CPDF_Font::kInvalidCharCode) {
    threshold = fontsize_h * font->GetCharWidthF(space_charcode) / 1000;
  }
  if (threshold > fontsize_h / 3) {
    threshold = 0;
  } else {
    threshold /= 2;
  }
  if (threshold == 0) {
    threshold = GetCharWidth(char_code, font);
    threshold = NormalizeThreshold(threshold, 300, 500, 700);
    threshold = fontsize_h * threshold / 1000;
  }
  return threshold;
}

bool GenerateSpace(const CFX_PointF& pos,
                   float last_pos,
                   float this_width,
                   float last_width,
                   float threshold) {
  if (fabs(last_pos + last_width - pos.x) <= threshold) {
    return false;
  }

  float threshold_pos = threshold + last_width;
  float pos_difference = pos.x - last_pos;
  if (fabs(pos_difference) > threshold_pos) {
    return true;
  }
  if (pos.x < 0 && -threshold_pos > pos_difference) {
    return true;
  }
  return pos_difference > this_width + last_width;
}

bool EndHorizontalLine(const CFX_FloatRect& this_rect,
                       const CFX_FloatRect& prev_rect) {
  if (this_rect.Height() <= 4.5 || prev_rect.Height() <= 4.5) {
    return false;
  }

  float top = std::min(this_rect.top, prev_rect.top);
  float bottom = std::max(this_rect.bottom, prev_rect.bottom);
  return bottom >= top;
}

bool EndVerticalLine(const CFX_FloatRect& this_rect,
                     const CFX_FloatRect& prev_rect,
                     const CFX_FloatRect& curline_rect,
                     float this_fontsize,
                     float prev_fontsize) {
  if (this_rect.Width() <= this_fontsize * 0.1f ||
      prev_rect.Width() <= prev_fontsize * 0.1f) {
    return false;
  }

  float left = std::max(this_rect.left, curline_rect.left);
  float right = std::min(this_rect.right, curline_rect.right);
  return right <= left;
}

float GetFontSize(const CPDF_TextObject* text_object) {
  bool has_font = text_object && text_object->GetFont();
  return has_font ? text_object->GetFontSize() : kDefaultFontSize;
}

CFX_FloatRect GetLooseBounds(const CPDF_TextPage::CharInfo& charinfo) {
  if (charinfo.char_box().IsEmpty()) {
    return charinfo.char_box();
  }

  const CPDF_TextObject* text_object = charinfo.text_object();
  float font_size = GetFontSize(text_object);
  if (text_object && !FXSYS_IsFloatZero(font_size) &&
      charinfo.char_code() != CPDF_Font::kInvalidCharCode) {
    RetainPtr<CPDF_Font> font = text_object->GetFont();
    bool is_vert_writing = font->IsVertWriting();
    if (is_vert_writing && font->IsCIDFont()) {
      CPDF_CIDFont* pCIDFont = font->AsCIDFont();
      uint16_t cid = pCIDFont->CIDFromCharCode(charinfo.char_code());

      CFX_Point16 vertical_origin = pCIDFont->GetVertOrigin(cid);
      double offsetx = (vertical_origin.x - 500) * font_size / 1000.0;
      double offsety = vertical_origin.y * font_size / 1000.0;
      // Note that `vert_width` is generally negative, and then so is `height`.
      int16_t vert_width = pCIDFont->GetVertWidth(cid);
      double height = vert_width * font_size / 1000.0;

      float left = charinfo.origin().x + offsetx;
      float right = left + font_size;
      float top = charinfo.origin().y + offsety;
      float bottom = top + height;
      CFX_FloatRect char_box(left, bottom, right, top);
      char_box.Union(charinfo.char_box());
      return char_box;
    }

    FX_RECT font_bbox = font->GetFontBBox();
    if (font_bbox.Valid() && font_bbox.Height() != 0) {
      // Compute `left` and `right` based on the individual character's `width`.
      float width = text_object->GetCharWidth(charinfo.char_code());
      CFX_Matrix inverse_matrix = charinfo.matrix().GetInverse();
      CFX_PointF original_origin = inverse_matrix.Transform(charinfo.origin());
      float left = original_origin.x;
      float right = original_origin.x + (is_vert_writing ? -width : width);

      // Compute `bottom` and `top` based on the font bounding box. This allows
      // the bounds to include diacritics, whereas using the ascent / descent
      // values will not.
      float bottom = font_bbox.bottom * font_size / 1000;
      float top = font_bbox.top * font_size / 1000;
      CFX_FloatRect char_box = charinfo.matrix().TransformRect(
          CFX_FloatRect(left, bottom, right, top));
      char_box.Union(charinfo.char_box());
      return char_box;
    }
  }

  // Fallback to the tight bounds in empty text scenarios, or bad font metrics
  return charinfo.char_box();
}

}  // namespace

CPDF_TextPage::TransformedTextObject::TransformedTextObject() = default;

CPDF_TextPage::TransformedTextObject::TransformedTextObject(
    const TransformedTextObject& that) = default;

CPDF_TextPage::TransformedTextObject::~TransformedTextObject() = default;

CPDF_TextPage::CharInfo::CharInfo() = default;

CPDF_TextPage::CharInfo::CharInfo(CharType char_type,
                                  uint32_t char_code,
                                  wchar_t unicode,
                                  CFX_PointF origin,
                                  CFX_FloatRect char_box,
                                  CFX_Matrix matrix,
                                  CPDF_TextObject* text_object)
    : char_type_(char_type),
      unicode_(unicode),
      char_code_(char_code),
      origin_(origin),
      char_box_(char_box),
      matrix_(matrix),
      text_object_(text_object) {
  loose_char_box_ = GetLooseBounds(*this);
}

CPDF_TextPage::CharInfo::CharInfo(const CharInfo&) = default;

CPDF_TextPage::CharInfo::~CharInfo() = default;

CPDF_TextPage::CPDF_TextPage(const CPDF_Page* pPage, bool rtl)
    : page_(pPage),
      rtl_(rtl),
      display_matrix_(page_->GetDisplayMatrix()),
      font_decoder_(
          std::make_unique<pdfium_font_decoder::CPDF_FontDecoderAdapter>()) {
  Init();
}

CPDF_TextPage::~CPDF_TextPage() = default;

void CPDF_TextPage::Init() {
  text_buf_.SetAllocStep(10240);
  ProcessObject();
  // The purge edits `char_list_` and `text_buf_`, so `char_indices_` must be
  // built after it.
  PurgeAlefSpaceShaddaCollisions();
  BuildCharIndices();
}

void CPDF_TextPage::BuildCharIndices() {
  char_indices_.clear();
  const int nCount = CountChars();
  if (nCount) {
    char_indices_.push_back({0, 0});
  }
  bool skipped = false;
  for (int i = 0; i < nCount; ++i) {
    const CharInfo& charinfo = char_list_[i];
    if (charinfo.char_type() == CharType::kGenerated ||
        IsNormalCharacter(charinfo)) {
      char_indices_.back().count++;
      skipped = true;
    } else {
      if (skipped) {
        char_indices_.push_back({i + 1, 0});
        skipped = false;
      } else {
        char_indices_.back().index = i + 1;
      }
    }
  }
}

// Removes the stray space that some Arabic PDFs paint between an alef-family
// letter and a following shadda, and moves the shadda after the letter that
// follows it: `alef SPACE shadda letter` -> `alef letter shadda`.
//
// `char_list_` also holds characters that never reach `text_buf_` (see
// `AddCharInfoByLRDirection()`), so each match is mapped to its position in
// `text_buf_` by counting the entries `BuildCharIndices()` counts.
void CPDF_TextPage::PurgeAlefSpaceShaddaCollisions() {
  constexpr wchar_t kSpace = 0x20;
  constexpr wchar_t kShadda = 0x0651;

  const size_t size = char_list_.size();
  if (size < 4) {
    return;
  }

  // text_pos[i] is the position in `text_buf_` of `char_list_[i]` when that
  // entry is in the buffer, or of the next entry that is.
  std::vector<size_t> text_pos(size + 1);
  std::vector<bool> in_text(size);
  size_t in_text_count = 0;
  for (size_t i = 0; i < size; ++i) {
    const CharInfo& info = char_list_[i];
    in_text[i] = info.char_type() == CharType::kGenerated ||
                 IsNormalCharacter(info);
    text_pos[i] = in_text_count;
    if (in_text[i]) {
      ++in_text_count;
    }
  }
  text_pos[size] = in_text_count;

  if (in_text_count != text_buf_.GetLength()) {
    // The two containers disagree; editing either would corrupt both.
#if PDFIUM_ARABIC_DIACRITIC_TRACE
    fprintf(stdout,
            "[ALEF_SPACE_SHADDA] skipped: char_list_ maps to %zu text chars, "
            "text_buf_ has %zu\n",
            in_text_count, text_buf_.GetLength());
    fflush(stdout);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
    return;
  }

  // Candidates are `alef SPACE shadda letter` with every glyph in `text_buf_`.
  // The letter must not itself be a space, so two matches never overlap.
  // The space is purged whether it was painted or generated
  // (`CharType::kGenerated`): either way it separates a letter from its own
  // shadda.
  std::vector<size_t> spaces_to_remove;
  for (size_t i = 1; i + 2 < size; ++i) {
    if (char_list_[i].unicode() != kSpace ||
        char_list_[i + 1].unicode() != kShadda) {
      continue;
    }
    const wchar_t prev = char_list_[i - 1].unicode();
    if (prev != 0x0627 && prev != 0x0624 && prev != 0x0625) {
      continue;
    }
    if (!in_text[i] || !in_text[i + 1] || !in_text[i + 2] ||
        char_list_[i + 2].unicode() == kSpace) {
      continue;
    }
    spaces_to_remove.push_back(i);
#if PDFIUM_ARABIC_DIACRITIC_TRACE
    fprintf(stdout, "[ALEF_SPACE_SHADDA] space at %zu after 0x%x\n", i, prev);
    fflush(stdout);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
  }

  // Apply from the highest index down so the positions computed above stay
  // valid for the matches still to be processed.
  for (auto it = spaces_to_remove.rbegin(); it != spaces_to_remove.rend();
       ++it) {
    const size_t i = *it;
    const size_t pos = text_pos[i];
    // Guaranteed by the candidate scan: `i + 2 < size` and entries i..i+2 are
    // all in `text_buf_`, which holds exactly `in_text_count` characters.
    DCHECK_LT(i + 2, char_list_.size());
    DCHECK_LT(pos + 2, text_buf_.GetLength());
    pdfium::span<wchar_t> text_span = text_buf_.GetWideSpan();
    std::swap(text_span[pos + 1], text_span[pos + 2]);
    text_buf_.Delete(pos, 1);

    std::swap(char_list_[i + 1], char_list_[i + 2]);
    char_list_.erase(char_list_.begin() + i);
  }
}

int CPDF_TextPage::CountChars() const {
  return fxcrt::CollectionSize<int>(char_list_);
}

int CPDF_TextPage::CharIndexFromTextIndex(int text_index) const {
  int count = 0;
  for (const auto& info : char_indices_) {
    count += info.count;
    if (count > text_index) {
      return text_index - count + info.count + info.index;
    }
  }
  return -1;
}

int CPDF_TextPage::TextIndexFromCharIndex(int char_index) const {
  int count = 0;
  for (const auto& info : char_indices_) {
    int text_index = char_index - info.index;
    if (text_index < info.count) {
      return text_index >= 0 ? text_index + count : -1;
    }

    count += info.count;
  }
  return -1;
}

std::vector<CFX_FloatRect> CPDF_TextPage::GetRectArray(int start,
                                                       int count) const {
  std::vector<CFX_FloatRect> rects;
  if (start < 0 || count == 0) {
    return rects;
  }

  const int number_of_chars = CountChars();
  if (start >= number_of_chars) {
    return rects;
  }

  if (count < 0 || start + count > number_of_chars) {
    count = number_of_chars - start;
  }
  DCHECK(count > 0);

  const CPDF_TextObject* text_object = nullptr;
  CFX_FloatRect rect;
  int pos = start;
  bool is_new_rect = true;
  while (count--) {
    const CharInfo& charinfo = char_list_[pos++];
    if (charinfo.char_type() == CharType::kGenerated) {
      continue;
    }
    if (charinfo.char_box().Width() < kSizeEpsilon ||
        charinfo.char_box().Height() < kSizeEpsilon) {
      continue;
    }
    if (!text_object) {
      text_object = charinfo.text_object();
    }
    if (text_object != charinfo.text_object()) {
      rects.push_back(rect);
      text_object = charinfo.text_object();
      is_new_rect = true;
    }
    if (is_new_rect) {
      is_new_rect = false;
      rect = charinfo.char_box();
      rect.Normalize();
      continue;
    }
    rect.Union(charinfo.char_box());
  }
  rects.push_back(rect);
  return rects;
}

int CPDF_TextPage::GetIndexAtPos(const CFX_PointF& point,
                                 const CFX_SizeF& tolerance) const {
  int pos;
  int NearPos = -1;
  double xdif = 5000;
  double ydif = 5000;
  const int nCount = CountChars();
  for (pos = 0; pos < nCount; ++pos) {
    const CFX_FloatRect& orig_charrect = char_list_[pos].char_box();
    if (orig_charrect.Contains(point)) {
      break;
    }

    if (tolerance.width <= 0 && tolerance.height <= 0) {
      continue;
    }

    CFX_FloatRect charrect = orig_charrect;
    charrect.Normalize();
    CFX_FloatRect char_rect_ext(charrect.left - tolerance.width / 2,
                                charrect.bottom - tolerance.height / 2,
                                charrect.right + tolerance.width / 2,
                                charrect.top + tolerance.height / 2);
    if (!char_rect_ext.Contains(point)) {
      continue;
    }

    double curXdif =
        std::min(fabs(point.x - charrect.left), fabs(point.x - charrect.right));
    double curYdif =
        std::min(fabs(point.y - charrect.bottom), fabs(point.y - charrect.top));
    if (curYdif + curXdif < xdif + ydif) {
      ydif = curYdif;
      xdif = curXdif;
      NearPos = pos;
    }
  }
  return pos < nCount ? pos : NearPos;
}

WideString CPDF_TextPage::GetTextByPredicate(
    const std::function<bool(const CharInfo&)>& predicate) const {
  float posy = 0;
  bool IsContainPreChar = false;
  bool IsAddLineFeed = false;
  WideString strText;
  for (const auto& charinfo : char_list_) {
    if (predicate(charinfo)) {
      if (fabs(posy - charinfo.origin().y) > 0 && !IsContainPreChar &&
          IsAddLineFeed) {
        posy = charinfo.origin().y;
        if (!strText.IsEmpty()) {
          strText += L"\r\n";
        }
      }
      IsContainPreChar = true;
      IsAddLineFeed = false;
      if (charinfo.unicode()) {
        strText += charinfo.unicode();
      }
    } else if (charinfo.unicode() == L' ') {
      if (IsContainPreChar) {
        strText += L' ';
        IsContainPreChar = false;
        IsAddLineFeed = false;
      }
    } else {
      IsContainPreChar = false;
      IsAddLineFeed = true;
    }
  }
  return strText;
}

WideString CPDF_TextPage::GetTextByRect(const CFX_FloatRect& rect) const {
  return GetTextByPredicate([&rect](const CharInfo& charinfo) {
    return IsRectIntersect(rect, charinfo.char_box());
  });
}

WideString CPDF_TextPage::GetTextByObject(
    const CPDF_TextObject* pTextObj) const {
  return GetTextByPredicate([pTextObj](const CharInfo& charinfo) {
    return charinfo.text_object() == pTextObj;
  });
}

const CPDF_TextPage::CharInfo& CPDF_TextPage::GetCharInfo(size_t index) const {
  CHECK_LT(index, char_list_.size());
  return char_list_[index];
}

CPDF_TextPage::CharInfo& CPDF_TextPage::GetCharInfo(size_t index) {
  CHECK_LT(index, char_list_.size());
  return char_list_[index];
}

float CPDF_TextPage::GetCharFontSize(size_t index) const {
  CHECK_LT(index, char_list_.size());
  return GetFontSize(char_list_[index].text_object());
}

CFX_FloatRect CPDF_TextPage::GetCharLooseBounds(size_t index) const {
  CHECK_LT(index, char_list_.size());
  return char_list_[index].loose_char_box();
}

WideString CPDF_TextPage::GetPageText(int start, int count) const {
  if (start < 0 || start >= CountChars() || count <= 0 || char_list_.empty() ||
      text_buf_.IsEmpty()) {
    return WideString();
  }

  const int count_chars = CountChars();
  int text_start = TextIndexFromCharIndex(start);

  // If the character at |start| is a non-printing character, then
  // TextIndexFromCharIndex will return -1, so scan ahead to the first printing
  // character.
  while (text_start < 0) {
    if (start >= count_chars) {
      return WideString();
    }
    start++;
    text_start = TextIndexFromCharIndex(start);
  }

  count = std::min(count, count_chars - start);

  int last = start + count - 1;
  int text_last = TextIndexFromCharIndex(last);

  // If the character at |last| is a non-printing character, then
  // TextIndexFromCharIndex will return -1, so scan back to the last printing
  // character.
  while (text_last < 0) {
    if (last < text_start) {
      return WideString();
    }

    last--;
    text_last = TextIndexFromCharIndex(last);
  }

  if (text_last < text_start) {
    return WideString();
  }

  int text_count = text_last - text_start + 1;

  return WideString(text_buf_.AsStringView().Substr(text_start, text_count));
}

int CPDF_TextPage::CountRects(int start, int nCount) {
  if (start < 0) {
    return -1;
  }

  sel_rects_ = GetRectArray(start, nCount);
  return fxcrt::CollectionSize<int>(sel_rects_);
}

bool CPDF_TextPage::GetRect(int rectIndex, CFX_FloatRect* pRect) const {
  if (!fxcrt::IndexInBounds(sel_rects_, rectIndex)) {
    return false;
  }

  *pRect = sel_rects_[rectIndex];
  return true;
}

CPDF_TextPage::TextOrientation CPDF_TextPage::FindTextlineFlowOrientation()
    const {
  const int32_t nPageWidth = static_cast<int32_t>(page_->GetPageWidth());
  const int32_t nPageHeight = static_cast<int32_t>(page_->GetPageHeight());
  if (nPageWidth <= 0 || nPageHeight <= 0) {
    return TextOrientation::kUnknown;
  }

  std::vector<bool> nHorizontalMask(nPageWidth);
  std::vector<bool> nVerticalMask(nPageHeight);
  float fLineHeight = 0.0f;
  int32_t nStartH = nPageWidth;
  int32_t nEndH = 0;
  int32_t nStartV = nPageHeight;
  int32_t nEndV = 0;
  for (const auto& pPageObj : *page_) {
    if (!pPageObj->IsActive() || !pPageObj->IsText()) {
      continue;
    }

    int32_t minH = static_cast<int32_t>(
        std::clamp<float>(pPageObj->GetRect().left, 0.0f, nPageWidth));
    int32_t maxH = static_cast<int32_t>(
        std::clamp<float>(pPageObj->GetRect().right, 0.0f, nPageWidth));
    int32_t minV = static_cast<int32_t>(
        std::clamp<float>(pPageObj->GetRect().bottom, 0.0f, nPageHeight));
    int32_t maxV = static_cast<int32_t>(
        std::clamp<float>(pPageObj->GetRect().top, 0.0f, nPageHeight));
    if (minH >= maxH || minV >= maxV) {
      continue;
    }

    for (int32_t i = minH; i < maxH; ++i) {
      nHorizontalMask[i] = true;
    }
    for (int32_t i = minV; i < maxV; ++i) {
      nVerticalMask[i] = true;
    }

    nStartH = std::min(nStartH, minH);
    nEndH = std::max(nEndH, maxH);
    nStartV = std::min(nStartV, minV);
    nEndV = std::max(nEndV, maxV);

    if (fLineHeight <= 0.0f) {
      fLineHeight = pPageObj->GetRect().Height();
    }
  }
  const int32_t nDoubleLineHeight = 2 * fLineHeight;
  if ((nEndV - nStartV) < nDoubleLineHeight) {
    return TextOrientation::kHorizontal;
  }
  if ((nEndH - nStartH) < nDoubleLineHeight) {
    return TextOrientation::kVertical;
  }

  const float nSumH = MaskPercentFilled(nHorizontalMask, nStartH, nEndH);
  if (nSumH > 0.8f) {
    return TextOrientation::kHorizontal;
  }

  const float nSumV = MaskPercentFilled(nVerticalMask, nStartV, nEndV);
  if (nSumH > nSumV) {
    return TextOrientation::kHorizontal;
  }
  if (nSumH < nSumV) {
    return TextOrientation::kVertical;
  }
  return TextOrientation::kUnknown;
}

void CPDF_TextPage::AppendGeneratedCharacter(wchar_t unicode,
                                             const CFX_Matrix& form_matrix,
                                             bool use_temp_buffer) {
  std::optional<CharInfo> charinfo = GenerateCharInfo(unicode, form_matrix);
  if (!charinfo.has_value()) {
    return;
  }

  if (use_temp_buffer) {
    temp_text_buf_.AppendChar(unicode);
    temp_char_list_.push_back(charinfo.value());
  } else {
    text_buf_.AppendChar(unicode);
    char_list_.push_back(charinfo.value());
  }
}

void CPDF_TextPage::ProcessObject() {
  if (page_->GetActivePageObjectCount() == 0) {
    return;
  }

  CollectTableFrames();
  textline_dir_ = FindTextlineFlowOrientation();
  if (ProcessObjectsInColumnOrder()) {
    return;
  }
  for (auto it = page_->begin(); it != page_->end(); ++it) {
    CPDF_PageObject* pObj = it->get();
    if (!pObj->IsActive()) {
      continue;
    }

    if (pObj->IsText()) {
      ProcessTextObject(pObj->AsText(), CFX_Matrix(), page_, it);
    } else if (pObj->IsForm()) {
      ProcessFormObject(pObj->AsForm(), CFX_Matrix());
    }
  }
  for (const auto& obj : text_objects_) {
    ProcessTextObject(obj);
  }

  text_objects_.clear();
  CloseTempLine();
}

void CPDF_TextPage::CollectTableFrames() {
  table_frames_.clear();
  std::vector<CFX_FloatRect> candidates;
  CollectRuleCandidates(page_, CFX_Matrix(), &candidates);
  table_frames_ = cpdf_textpage_table_frame::BuildTableFrames(
      candidates, &table_frame_horizontal_rules_);
}

void CPDF_TextPage::CollectPendingTextObjects(
    const CPDF_PageObjectHolder* holder,
    const CFX_Matrix& form_matrix,
    std::vector<PendingTextObject>* out) const {
  for (auto it = holder->begin(); it != holder->end(); ++it) {
    CPDF_PageObject* object = it->get();
    if (!object->IsActive()) {
      continue;
    }
    if (object->IsText()) {
      PendingTextObject pending;
      pending.text_obj = object->AsText();
      pending.form_matrix = form_matrix;
      pending.holder = holder;
      pending.pos = it;
      out->push_back(pending);
    } else if (object->IsForm()) {
      CPDF_FormObject* form_object = object->AsForm();
      CollectPendingTextObjects(form_object->form(),
                                form_object->form_matrix() * form_matrix, out);
    }
  }
}

// LEG-014: objects of side-by-side columns that share a baseline were grouped
// into one line, and SortTempLineByVisualX then interleaved their glyphs. The
// column layout is detected on the whole page first and the objects are fed
// to the line pipeline one column at a time.
bool CPDF_TextPage::ProcessObjectsInColumnOrder() {
  // A table frame with more than one row is a table, not a column layout.
  constexpr size_t kMaxFrameRulesForColumns = 2;

  std::vector<PendingTextObject> pending;
  CollectPendingTextObjects(page_, CFX_Matrix(), &pending);
  if (pending.empty()) {
    return false;
  }

  std::vector<CFX_FloatRect> rects;
  rects.reserve(pending.size());
  size_t rtl_objects = 0;
  for (const PendingTextObject& object : pending) {
    CFX_FloatRect rect =
        object.form_matrix.TransformRect(object.text_obj->GetRect());
    const int frame =
        cpdf_textpage_table_frame::FindFrameAtCenter(table_frames_, rect);
    if (frame >= 0 && table_frame_horizontal_rules_[frame] >
                          kMaxFrameRulesForColumns) {
      rect = table_frames_[frame];
    }
    rects.push_back(rect);
    if (IsRightToLeft(*object.text_obj) ||
        HasMostlyUnresolvedGlyphs(*object.text_obj)) {
      ++rtl_objects;
    }
  }
  const bool rtl_page = rtl_objects > 0 && rtl_objects * 5 >= pending.size();

  const std::vector<cpdf_textpage_columns::PlannedItem> plan =
      cpdf_textpage_columns::PlanReadingOrder(rects, rtl_page);
  if (plan.empty()) {
    return false;
  }

  for (const cpdf_textpage_columns::PlannedItem& item : plan) {
    if (item.starts_column) {
      BreakLineAtColumnBoundary();
    }
    const PendingTextObject& object = pending[item.index];
    ProcessTextObject(object.text_obj, object.form_matrix, object.holder,
                      object.pos);
  }
  for (const auto& obj : text_objects_) {
    ProcessTextObject(obj);
  }
  text_objects_.clear();
  CloseTempLine();
  return true;
}

void CPDF_TextPage::BreakLineAtColumnBoundary() {
  for (const auto& obj : text_objects_) {
    ProcessTextObject(obj);
  }
  text_objects_.clear();
  CloseTempLine();
  if (text_buf_.GetSize() && text_buf_.AsStringView().Back() != L'\n') {
    AppendGeneratedCharacter(L'\r', CFX_Matrix(), /*use_temp_buffer=*/false);
    AppendGeneratedCharacter(L'\n', CFX_Matrix(), /*use_temp_buffer=*/false);
  }
  // The next object starts a new line; do not compare it with the last object
  // of the previous column.
  prev_text_obj_ = nullptr;
}

void CPDF_TextPage::CollectRuleCandidates(
    const CPDF_PageObjectHolder* holder,
    const CFX_Matrix& form_matrix,
    std::vector<CFX_FloatRect>* candidates) const {
  namespace table_frame = cpdf_textpage_table_frame;
  for (auto it = holder->begin(); it != holder->end(); ++it) {
    if (candidates->size() >= table_frame::kMaxRuleCandidates) {
      return;
    }
    const CPDF_PageObject* object = it->get();
    if (!object->IsActive()) {
      continue;
    }
    if (object->IsForm()) {
      const CPDF_FormObject* form_object = object->AsForm();
      CollectRuleCandidates(form_object->form(),
                            form_object->form_matrix() * form_matrix,
                            candidates);
      continue;
    }
    if (!object->IsPath()) {
      continue;
    }
    const CPDF_PathObject* path_object = object->AsPath();
    if (path_object->has_no_filltype() && !path_object->stroke()) {
      continue;
    }

    // Thin filled (or hairline-stroked) rectangles: classify the bounding box.
    const CFX_FloatRect bounds = form_matrix.TransformRect(path_object->GetRect());
    if (table_frame::ClassifyRule(bounds) != table_frame::RuleOrientation::kNone) {
      candidates->push_back(bounds);
      continue;
    }

    // Stroked outlines (rectangles or polylines): axis-aligned line segments
    // are rules of their own.
    if (!path_object->stroke() || !path_object->path().HasRef()) {
      continue;
    }
    constexpr float kAxisTolerance = 0.25f;
    const CFX_Matrix matrix = path_object->matrix() * form_matrix;
    const std::vector<CFX_Path::Point>& points = path_object->path().GetPoints();
    CFX_PointF start;
    CFX_PointF prev;
    bool has_prev = false;
    const auto add_segment = [&](const CFX_PointF& a, const CFX_PointF& b) {
      CFX_FloatRect rect;
      if (fabsf(a.y - b.y) <= kAxisTolerance) {
        rect = CFX_FloatRect(std::min(a.x, b.x), a.y - kAxisTolerance,
                             std::max(a.x, b.x), a.y + kAxisTolerance);
      } else if (fabsf(a.x - b.x) <= kAxisTolerance) {
        rect = CFX_FloatRect(a.x - kAxisTolerance, std::min(a.y, b.y),
                             a.x + kAxisTolerance, std::max(a.y, b.y));
      } else {
        return;
      }
      if (table_frame::ClassifyRule(rect) !=
          table_frame::RuleOrientation::kNone) {
        candidates->push_back(rect);
      }
    };
    for (const CFX_Path::Point& point : points) {
      const CFX_PointF current = matrix.Transform(point.point_);
      switch (point.type_) {
        case CFX_Path::Point::Type::kMove:
          start = current;
          has_prev = true;
          break;
        case CFX_Path::Point::Type::kLine:
          if (has_prev) {
            add_segment(prev, current);
          }
          has_prev = true;
          break;
        case CFX_Path::Point::Type::kBezier:
          has_prev = true;
          break;
      }
      if (point.close_figure_ && has_prev) {
        if (point.type_ == CFX_Path::Point::Type::kLine) {
          add_segment(current, start);
        }
        prev = start;
      } else {
        prev = current;
      }
    }
  }
}

bool CPDF_TextPage::TableBoundaryBetween(const CFX_FloatRect& prev,
                                         const CFX_FloatRect& incoming) const {
  return cpdf_textpage_table_frame::TableBoundaryBetween(table_frames_, prev,
                                                        incoming);
}

void CPDF_TextPage::ProcessFormObject(CPDF_FormObject* pFormObj,
                                      const CFX_Matrix& form_matrix) {
  CFX_Matrix curFormMatrix = pFormObj->form_matrix() * form_matrix;
  const CPDF_PageObjectHolder* pHolder = pFormObj->form();
  for (auto it = pHolder->begin(); it != pHolder->end(); ++it) {
    CPDF_PageObject* pPageObj = it->get();
    if (!pPageObj->IsActive()) {
      continue;
    }

    if (pPageObj->IsText()) {
      ProcessTextObject(pPageObj->AsText(), curFormMatrix, pHolder, it);
    } else if (pPageObj->IsForm()) {
      ProcessFormObject(pPageObj->AsForm(), curFormMatrix);
    }
  }
}

void CPDF_TextPage::AddCharInfoByLRDirection(wchar_t wChar,
                                             const CharInfo& info) {
  if (!IsNormalCharacter(info)) {
    char_list_.push_back(info);
    return;
  }

  DataVector<wchar_t> normalized;
  if (wChar >= 0xFB00 && wChar <= 0xFB06) {
    normalized = GetUnicodeNormalization(wChar);
  }
  if (normalized.empty()) {
    if (!cpdf_textpage_arabic_extract::ShouldEmitExtractedChar(wChar)) {
      return;
    }
    text_buf_.AppendChar(wChar);
    char_list_.push_back(info);
    return;
  }
  CharInfo modified_info = info;
  modified_info.set_char_type(CharType::kPiece);
  for (wchar_t normalized_char : normalized) {
    if (!cpdf_textpage_arabic_extract::ShouldEmitExtractedChar(
            normalized_char)) {
      continue;
    }
    modified_info.set_unicode(normalized_char);
    text_buf_.AppendChar(normalized_char);
    char_list_.push_back(modified_info);
  }
}

void CPDF_TextPage::AddCharInfoByRLDirection(wchar_t wChar,
                                             const CharInfo& info) {
  if (!IsNormalCharacter(info)) {
    char_list_.push_back(info);
    return;
  }

  CharInfo modified_info = info;
  // A bracket drawn mirrored by the font program already names its logical
  // character in ToUnicode; mirroring it again would swap the pair.
  wChar = cpdf_textpage_arabic_extract::RtlEmissionChar(wChar,
                                                        info.pre_mirrored());
  DataVector<wchar_t> normalized = GetUnicodeNormalization(wChar);
  if (normalized.empty()) {
    if (!cpdf_textpage_arabic_extract::ShouldEmitExtractedChar(wChar)) {
      return;
    }
    modified_info.set_unicode(wChar);
    text_buf_.AppendChar(wChar);
    char_list_.push_back(modified_info);
    return;
  }
  modified_info.set_char_type(CharType::kPiece);
  for (wchar_t normalized_char : normalized) {
    if (!cpdf_textpage_arabic_extract::ShouldEmitExtractedChar(
            normalized_char)) {
      continue;
    }
    modified_info.set_unicode(normalized_char);
    text_buf_.AppendChar(normalized_char);
    char_list_.push_back(modified_info);
  }
}

cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions
CPDF_TextPage::ConsumePendingOrphanMark() {
  cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions options;
  if (!pending_orphan_mark_.has_value()) {
    return options;
  }

  const OrphanMark orphan = *pending_orphan_mark_;
  pending_orphan_mark_.reset();

  temp_char_list_.push_front(orphan.char_info);
  temp_text_buf_.Clear();
  for (const CharInfo& info : temp_char_list_) {
    temp_text_buf_.AppendChar(info.unicode());
  }

  options.carried_orphan_index = 0;
  options.carried_orphan_display_y = orphan.display_origin_y;
  return options;
}

void CPDF_TextPage::SortTempLineByVisualX(
    cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions* anchor_options) {
  const pdfium::span<const wchar_t> text = temp_text_buf_.GetWideSpan();
  if (temp_char_list_.size() != text.size() || temp_char_list_.size() <= 1) {
    return;
  }

  auto is_mark = [](wchar_t c) {
    return cpdf_textpage_diacritic_anchor::IsCombiningDiacritic(c);
  };

  // 1. Keep real glyphs and drop generated spaces before sorting.
  std::vector<size_t> glyph_indices;
  glyph_indices.reserve(temp_char_list_.size());
  for (size_t i = 0; i < temp_char_list_.size(); ++i) {
    if (text[i] == L' ' &&
        temp_char_list_[i].char_type() == CharType::kGenerated) {
      continue;
    }
    glyph_indices.push_back(i);
  }

  // 2. Sort by visual display-space X.
  std::vector<float> sort_x(temp_char_list_.size());
  std::vector<CFX_FloatRect> disp_boxes(temp_char_list_.size());
  for (size_t idx : glyph_indices) {
    const CFX_FloatRect& raw_box = temp_char_list_[idx].char_box();
    if (!raw_box.IsEmpty()) {
      disp_boxes[idx] = display_matrix_.TransformRect(raw_box);
      sort_x[idx] = (disp_boxes[idx].left + disp_boxes[idx].right) * 0.5f;
    } else {
      sort_x[idx] = display_matrix_.Transform(temp_char_list_[idx].origin()).x;
    }
  }
  // LEG-012: a hyphenated line break joins two baselines into this temp line.
  // Sort each baseline segment on its own and keep the segments in stream
  // order, otherwise "...-day" + "166/" interleave by X.
  std::vector<cpdf_textpage_bidi_order::SortGlyph> sort_glyphs;
  sort_glyphs.reserve(glyph_indices.size());
  for (size_t idx : glyph_indices) {
    cpdf_textpage_bidi_order::SortGlyph glyph;
    glyph.x = sort_x[idx];
    glyph.y = display_matrix_.Transform(temp_char_list_[idx].origin()).y;
    glyph.height = disp_boxes[idx].Height();
    glyph.hyphen_join_marker =
        temp_char_list_[idx].char_type() == CharType::kHyphen &&
        text[idx] == 0xfffe;
    if (const CPDF_TextObject* text_object =
            temp_char_list_[idx].text_object()) {
      glyph.font_size = fabsf(display_matrix_.TransformXDistance(
          temp_char_list_[idx].matrix().TransformXDistance(
              text_object->GetFontSize())));
    }
    sort_glyphs.push_back(glyph);
  }
  std::vector<size_t> segment_of_position;
  const std::vector<size_t> sorted_positions =
      cpdf_textpage_bidi_order::OrderGlyphsBySegmentThenX(
          sort_glyphs, &segment_of_position);
  std::vector<size_t> segment_of(temp_char_list_.size(), 0);
  {
    std::vector<size_t> sorted_indices;
    sorted_indices.reserve(glyph_indices.size());
    for (size_t position : sorted_positions) {
      sorted_indices.push_back(glyph_indices[position]);
    }
    for (size_t position = 0; position < glyph_indices.size(); ++position) {
      segment_of[glyph_indices[position]] = segment_of_position[position];
    }
    glyph_indices = std::move(sorted_indices);
  }

  // `space_prefix[i]` counts U+0020 in text[0, i). Generated spaces between
  // consecutive text objects (Word's zero-width space objects are dropped, so
  // PDFium synthesizes the word gap) and real spaces both count; they were
  // all in the stream between two glyphs if the count differs (LEG-007).
  std::vector<size_t> space_prefix(text.size() + 1, 0);
  for (size_t i = 0; i < text.size(); ++i) {
    space_prefix[i + 1] = space_prefix[i] + (text[i] == L' ' ? 1 : 0);
  }
  auto stream_space_between = [&space_prefix](size_t a, size_t b) {
    const size_t lo = std::min(a, b);
    const size_t hi = std::max(a, b);
    return space_prefix[hi] - space_prefix[lo + 1] > 0;
  };

  // 3. Rebuild the line and re-inject spaces between visually separated glyphs.
  using cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions;
  const size_t tracked_orphan = anchor_options
                                    ? anchor_options->carried_orphan_index
                                    : DiacriticAnchorOptions::kNoCarriedOrphan;
  size_t new_orphan_index = DiacriticAnchorOptions::kNoCarriedOrphan;

  std::deque<CharInfo> sorted_chars;
  std::vector<wchar_t> sorted_wchars;
  sorted_wchars.reserve(glyph_indices.size() + 16);
  bool has_prev_non_mark = false;
  wchar_t prev_non_mark_ch = 0;
  CFX_FloatRect prev_non_mark_box;
  size_t prev_non_mark_out_idx = 0;
  size_t prev_non_mark_stream_idx = 0;

  for (size_t k = 0; k < glyph_indices.size(); ++k) {
    const size_t idx = glyph_indices[k];
    const wchar_t curr_ch = text[idx];
    const CFX_FloatRect& curr_box = disp_boxes[idx];
    if (k > 0 && segment_of[idx] != segment_of[glyph_indices[k - 1]]) {
      has_prev_non_mark = false;  // LEG-012: no visual gap across baselines.
    }
    if (curr_ch == L' ') {
      has_prev_non_mark = false;
    } else if (!is_mark(curr_ch)) {
      if (has_prev_non_mark) {
        const float gap = curr_box.left - prev_non_mark_box.right;
        const float line_height =
            std::max(prev_non_mark_box.Height(), curr_box.Height());
        // Em size in display space, used for punctuation pairs (LEG-002).
        float font_size = 0.0f;
        if (const CPDF_TextObject* text_object =
                temp_char_list_[idx].text_object()) {
          font_size = fabsf(display_matrix_.TransformXDistance(
              temp_char_list_[idx].matrix().TransformXDistance(
                  text_object->GetFontSize())));
        }
        // Digit->digit and Lam->Alef pairs stay joined unless a space was in
        // the stream between the two glyphs (LEG-007).
        if (cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair(
                prev_non_mark_ch, curr_ch, gap, line_height, font_size,
                stream_space_between(prev_non_mark_stream_idx, idx))) {
          CharInfo space_info = temp_char_list_[idx];
          space_info.set_unicode(L' ');
          space_info.set_char_type(CharType::kGenerated);
          const size_t insert_pos = prev_non_mark_out_idx + 1;
          sorted_chars.insert(sorted_chars.begin() + insert_pos, space_info);
          sorted_wchars.insert(sorted_wchars.begin() + insert_pos, L' ');
          if (new_orphan_index != DiacriticAnchorOptions::kNoCarriedOrphan &&
              new_orphan_index >= insert_pos) {
            ++new_orphan_index;
          }
        }
      }
      has_prev_non_mark = true;
      prev_non_mark_ch = curr_ch;
      prev_non_mark_box = curr_box;
      prev_non_mark_out_idx = sorted_chars.size();
      prev_non_mark_stream_idx = idx;
    }
    if (idx == tracked_orphan) {
      new_orphan_index = sorted_chars.size();
    }
    sorted_chars.push_back(std::move(temp_char_list_[idx]));
    sorted_wchars.push_back(curr_ch);
  }

  if (anchor_options) {
    anchor_options->carried_orphan_index = new_orphan_index;
  }
  temp_char_list_ = std::move(sorted_chars);
  temp_text_buf_.Clear();
  for (wchar_t ch : sorted_wchars) {
    temp_text_buf_.AppendChar(ch);
  }
}

void CPDF_TextPage::CollapseConsecutiveTempSpaces(
    cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions* anchor_options) {
  const pdfium::span<wchar_t> text_span = temp_text_buf_.GetWideSpan();
  const size_t count = std::min(text_span.size(), temp_char_list_.size());

  size_t write = 0;
  bool prev_space = false;
  for (size_t read = 0; read < count; ++read) {
    const bool is_space = text_span[read] == L' ';
    if (is_space && prev_space) {
      continue;
    }
    if (anchor_options && anchor_options->carried_orphan_index == read) {
      anchor_options->carried_orphan_index = write;
    }
    if (write != read) {
      text_span[write] = text_span[read];
      temp_char_list_[write] = temp_char_list_[read];
    }
    ++write;
    prev_space = is_space;
  }

  if (write < count) {
    temp_text_buf_.Delete(write, count - write);
    temp_char_list_.erase(temp_char_list_.begin() + write,
                          temp_char_list_.begin() + count);
  }
}

void CPDF_TextPage::CaptureTrailingOrphanMark() {
  if (temp_char_list_.empty() || temp_text_buf_.GetLength() == 0) {
    return;
  }

  const CharInfo& last_info = temp_char_list_.back();
  const wchar_t last_cp = temp_text_buf_.AsStringView().Back();
  if (!cpdf_textpage_diacritic_anchor::IsCombiningDiacritic(last_cp) ||
      last_info.char_type() == CharType::kPiece) {
    return;
  }

  if (cpdf_textpage_arabic_extract::ShouldEmitExtractedChar(last_cp)) {
    pending_orphan_mark_ = OrphanMark{
        last_info,
        display_matrix_.Transform(last_info.origin()).y,
    };
  }
  temp_char_list_.pop_back();
  temp_text_buf_.Delete(temp_text_buf_.GetLength() - 1, 1);
}

void CPDF_TextPage::EmitTempLineByBidiOrder() {
  const pdfium::span<const wchar_t> text_span = temp_text_buf_.GetWideSpan();
  const std::vector<cpdf_textpage_diacritic_anchor::EmitStep> plan =
      cpdf_textpage_diacritic_anchor::BuildLineEmitPlan(
          text_span, temp_char_list_, rtl_ || rtl_context_on_page_);
  for (const cpdf_textpage_diacritic_anchor::EmitStep& step : plan) {
    if (step.rtl) {
      AddCharInfoByRLDirection(text_span[step.index],
                               temp_char_list_[step.index]);
    } else {
      AddCharInfoByLRDirection(text_span[step.index],
                               temp_char_list_[step.index]);
    }
  }
}

void CPDF_TextPage::CloseTempLine() {
  if (temp_char_list_.empty()) {
    return;
  }
  // ── RC-2 carry-in ─────────────────────────────────────────────────────────
  // If a shadda/diacritic was orphaned at the end of the previous line
  // (MuPDF split a word across two line objects), prepend it here so that
  // AnchorDiacriticsOnLine() can bind it to the first base on this line.
  cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions anchor_options =
      ConsumePendingOrphanMark();
  SortTempLineByVisualX(&anchor_options);
  CollapseConsecutiveTempSpaces(&anchor_options);
#if PDFIUM_ARABIC_DIACRITIC_TRACE
  fprintf(stdout, "[DIACRITIC_ANCHOR] CloseTempLine: pre-anchor len=%zu\n",
          temp_text_buf_.GetLength());
  fflush(stdout);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(
      temp_char_list_, temp_text_buf_, display_matrix_, anchor_options);
  //cpdf_textpage_diacritic_anchor::NormalizeRtlWrapWordFragmentOnLine(
  //    temp_char_list_, temp_text_buf_);
  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      temp_char_list_, temp_text_buf_, display_matrix_);
  cpdf_textpage_diacritic_anchor::NormalizeLamPlainAlefLigatureOrderOnLine(
      temp_char_list_, temp_text_buf_, display_matrix_);
  // ── RC-2 carry-out ────────────────────────────────────────────────────────
  // A combining mark at the last position was not bound (its base is on the
  // next MuPDF line object). Save it and strip it from this line's output.
  CaptureTrailingOrphanMark();
  EmitTempLineByBidiOrder();

  temp_char_list_.clear();
  temp_text_buf_.Clear();
}

void CPDF_TextPage::ProcessTextObject(
    CPDF_TextObject* pTextObj,
    const CFX_Matrix& form_matrix,
    const CPDF_PageObjectHolder* pObjList,
    CPDF_PageObjectHolder::const_iterator ObjPos) {
  if (fabs(pTextObj->GetRect().Width()) < kSizeEpsilon) {
    return;
  }

  size_t count = text_objects_.size();
  TransformedTextObject new_obj;
  new_obj.text_obj_ = pTextObj;
  new_obj.form_matrix_ = form_matrix;
  if (count == 0) {
    text_objects_.push_back(new_obj);
    return;
  }
  if (IsSameAsPreTextObject(pTextObj, pObjList, ObjPos)) {
    return;
  }

  TransformedTextObject prev_obj = text_objects_[count - 1];
  size_t nItem = prev_obj.text_obj_->CountItems();
  if (nItem == 0) {
    return;
  }

  CPDF_TextObject::Item item = prev_obj.text_obj_->GetItemInfo(nItem - 1);
  float prev_width =
      GetCharWidth(item.char_code_, prev_obj.text_obj_->GetFont().Get()) *
      prev_obj.text_obj_->GetFontSize() / 1000;

  CFX_Matrix prev_matrix =
      prev_obj.text_obj_->GetTextMatrix() * prev_obj.form_matrix_;
  prev_width = prev_matrix.TransformDistance(fabs(prev_width));
  item = pTextObj->GetItemInfo(0);
  float this_width = GetCharWidth(item.char_code_, pTextObj->GetFont().Get()) *
                     pTextObj->GetFontSize() / 1000;
  this_width = fabs(this_width);

  CFX_Matrix this_matrix = pTextObj->GetTextMatrix() * form_matrix;
  this_width = this_matrix.TransformDistance(fabs(this_width));

  float threshold = std::max(prev_width, this_width) / 4;
  CFX_PointF prev_pos = display_matrix_.Transform(
      prev_obj.form_matrix_.Transform(prev_obj.text_obj_->GetPos()));
  CFX_PointF this_pos =
      display_matrix_.Transform(form_matrix.Transform(pTextObj->GetPos()));
  if (fabs(this_pos.y - prev_pos.y) > threshold * 2) {
    for (size_t i = 0; i < count; ++i) {
      ProcessTextObject(text_objects_[i]);
    }
    text_objects_.clear();
    text_objects_.push_back(new_obj);
    return;
  }

  for (size_t i = count; i > 0; --i) {
    TransformedTextObject prev_text_obj = text_objects_[i - 1];
    CFX_PointF new_prev_pos =
        display_matrix_.Transform(prev_text_obj.form_matrix_.Transform(
            prev_text_obj.text_obj_->GetPos()));
    if (this_pos.x >= new_prev_pos.x) {
      text_objects_.insert(text_objects_.begin() + i, new_obj);
      return;
    }
  }
  text_objects_.insert(text_objects_.begin(), new_obj);
}

CPDF_TextPage::MarkedContentState CPDF_TextPage::PreMarkedContent(
    const CPDF_TextObject* pTextObj) {
  const CPDF_ContentMarks* pMarks = pTextObj->GetContentMarks();
  const size_t nContentMarks = pMarks->CountItems();
  if (nContentMarks == 0) {
    return MarkedContentState::kPass;
  }

  WideString actual_text;
  bool bExist = false;
  RetainPtr<const CPDF_Dictionary> dict;
  for (size_t i = 0; i < nContentMarks; ++i) {
    const CPDF_ContentMarkItem* item = pMarks->GetItem(i);
    dict = item->GetParam();
    if (!dict) {
      continue;
    }
    RetainPtr<const CPDF_String> temp = dict->GetStringFor("ActualText");
    if (temp) {
      bExist = true;
      actual_text = temp->GetUnicodeText();
    }
  }
  if (!bExist) {
    return MarkedContentState::kPass;
  }

  if (prev_text_obj_) {
    const CPDF_ContentMarks* pPrevMarks = prev_text_obj_->GetContentMarks();
    if (pPrevMarks->CountItems() == nContentMarks &&
        pPrevMarks->GetItem(nContentMarks - 1)->GetParam() == dict) {
      return MarkedContentState::kDone;
    }
  }

  if (actual_text.IsEmpty()) {
    return MarkedContentState::kPass;
  }

  bExist = false;
  for (size_t i = 0; i < actual_text.GetLength(); ++i) {
    wchar_t wChar = actual_text[i];
    if ((wChar > 0x80 && wChar < 0xFFFD) || (wChar <= 0x80 && isprint(wChar))) {
      bExist = true;
      break;
    }
  }
  if (!bExist) {
    return MarkedContentState::kDone;
  }

  return MarkedContentState::kDelay;
}

void CPDF_TextPage::ProcessMarkedContent(const TransformedTextObject& obj) {
  CPDF_TextObject* const pTextObj = obj.text_obj_;
  const CPDF_ContentMarks* pMarks = pTextObj->GetContentMarks();
  const size_t nContentMarks = pMarks->CountItems();
  WideString actual_text;
  for (size_t n = 0; n < nContentMarks; ++n) {
    const CPDF_ContentMarkItem* item = pMarks->GetItem(n);
    RetainPtr<const CPDF_Dictionary> dict = item->GetParam();
    if (dict) {
      actual_text = dict->GetUnicodeTextFor("ActualText");
    }
  }
  if (actual_text.IsEmpty()) {
    return;
  }

  const bool bR2L = IsRightToLeft(*pTextObj);
  CFX_Matrix matrix = pTextObj->GetTextMatrix() * obj.form_matrix_;
  CFX_FloatRect rect = pTextObj->GetRect();
  float step = 0;

  if (bR2L) {
    rect.left = rect.right - (rect.Width() / actual_text.GetLength());
    step = -rect.Width();
  } else {
    rect.right = rect.left + (rect.Width() / actual_text.GetLength());
    step = rect.Width();
  }

  RetainPtr<CPDF_Font> const font = pTextObj->GetFont();
  for (size_t k = 0; k < actual_text.GetLength(); ++k) {
    wchar_t wChar = actual_text[k];
    if (wChar <= 0x80 && !isprint(wChar)) {
      wChar = 0x20;
    }
    if (wChar >= 0xFFFD) {
      continue;
    }

    CFX_FloatRect char_box(rect);
    char_box.Translate(k * step, 0);
    temp_text_buf_.AppendChar(wChar);
    temp_char_list_.push_back(
        CharInfo(CharType::kPiece, CPDF_Font::kInvalidCharCode, wChar,
                 pTextObj->GetPos(), char_box, matrix, pTextObj));
  }
}

void CPDF_TextPage::FindPreviousTextObject() {
  const CharInfo* pPrevCharInfo = GetPrevCharInfo();
  if (!pPrevCharInfo) {
    return;
  }

  if (pPrevCharInfo->text_object()) {
    prev_text_obj_ = pPrevCharInfo->text_object();
  }
}

void CPDF_TextPage::FixMirroredTextObjectOrder(size_t iCharListStartAppend,
                                               size_t iBufStartAppend) {
  (void)iBufStartAppend;
  cpdf_textpage_bidi_order::FixMirroredTextSegmentOrder(
      temp_char_list_, temp_text_buf_, iCharListStartAppend,
      temp_char_list_.size(), display_matrix_, rtl_ || rtl_context_on_page_);
}

void CPDF_TextPage::ProcessTextObject(const TransformedTextObject& obj) {
  CPDF_TextObject* const pTextObj = obj.text_obj_;
  if (fabs(pTextObj->GetRect().Width()) < kSizeEpsilon) {
    return;
  }

  const CFX_Matrix form_matrix = obj.form_matrix_;
  const MarkedContentState ePreMKC = PreMarkedContent(pTextObj);
  if (ePreMKC == MarkedContentState::kDone) {
    prev_text_obj_ = pTextObj;
    prev_matrix_ = form_matrix;
    return;
  }

  if (prev_text_obj_) {
    GenerateCharacter type = ProcessInsertObject(pTextObj, form_matrix);
    if (type == GenerateCharacter::kLineBreak) {
      curline_rect_ = pTextObj->GetRect();
    } else {
      curline_rect_.Union(pTextObj->GetRect());
    }

    if (!ProcessGenerateCharacter(type, pTextObj, form_matrix)) {
      return;
    }
  } else {
    curline_rect_ = pTextObj->GetRect();
  }

  if (ePreMKC == MarkedContentState::kDelay) {
    ProcessMarkedContent(obj);
    prev_text_obj_ = pTextObj;
    prev_matrix_ = form_matrix;
    return;
  }

  prev_text_obj_ = pTextObj;
  prev_matrix_ = form_matrix;

  const bool bR2L = IsRightToLeft(*pTextObj);
  if (bR2L) {
    rtl_context_on_page_ = true;
  }
  const CFX_Matrix matrix = pTextObj->GetTextMatrix() * form_matrix;
  const bool bIsBidiAndMirrorInverse =
      bR2L && (matrix.a * matrix.d - matrix.b * matrix.c) < 0;
  const bool has_digits = HasBidiDigitInTextObject(*pTextObj);
  const size_t iBufStartAppend = temp_text_buf_.GetLength();
  const size_t iCharListStartAppend = temp_char_list_.size();

  ProcessTextObjectItems(pTextObj, form_matrix, matrix);
  for (size_t i = iCharListStartAppend; i < temp_char_list_.size(); ++i) {
    FX_BIDICLASS bidi_class =
        pdfium::unicode::GetBidiClass(temp_char_list_[i].unicode());
    if (bidi_class == FX_BIDICLASS::kAL || bidi_class == FX_BIDICLASS::kR) {
      rtl_context_on_page_ = true;
      break;
    }
  }
  bool split_from_prev_object = false;
  if (iCharListStartAppend > 0) {
    split_from_prev_object =
        temp_text_buf_.GetWideSpan()[iCharListStartAppend - 1] == L' ';
  }
  const bool arabic_in_append = cpdf_textpage_bidi_order::HasArabicInRange(
      temp_char_list_, iCharListStartAppend, temp_char_list_.size());
  if (!arabic_in_append &&
      (bIsBidiAndMirrorInverse ||
       (has_digits && !split_from_prev_object && rtl_context_on_page_))) {
    FixMirroredTextObjectOrder(iCharListStartAppend, iBufStartAppend);
  }
}

CPDF_TextPage::TextOrientation CPDF_TextPage::GetTextObjectWritingMode(
    const CPDF_TextObject* pTextObj) const {
  size_t nChars = pTextObj->CountChars();
  if (nChars <= 1) {
    return textline_dir_;
  }

  CPDF_TextObject::Item first = pTextObj->GetCharInfo(0);
  CPDF_TextObject::Item last = pTextObj->GetCharInfo(nChars - 1);
  CFX_Matrix text_matrix = pTextObj->GetTextMatrix();
  first.origin_ = text_matrix.Transform(first.origin_);
  last.origin_ = text_matrix.Transform(last.origin_);

  static constexpr float kEpsilon = 0.0001f;
  float dX = fabs(last.origin_.x - first.origin_.x);
  float dY = fabs(last.origin_.y - first.origin_.y);
  if (dX <= kEpsilon && dY <= kEpsilon) {
    return TextOrientation::kUnknown;
  }

  static constexpr float kThreshold = 0.0872f;
  CFX_VectorF v(dX, dY);
  v.Normalize();
  bool bXUnderThreshold = v.x <= kThreshold;
  if (v.y <= kThreshold) {
    return bXUnderThreshold ? textline_dir_ : TextOrientation::kHorizontal;
  }
  return bXUnderThreshold ? TextOrientation::kVertical : textline_dir_;
}

bool CPDF_TextPage::IsHyphen(wchar_t curChar) const {
  WideStringView curText = temp_text_buf_.AsStringView();
  if (curText.IsEmpty()) {
    curText = text_buf_.AsStringView();
  }

  if (curText.IsEmpty()) {
    return false;
  }

  auto iter = curText.rbegin();
  for (; (iter + 1) != curText.rend() && *iter == 0x20; ++iter) {
    // Do nothing
  }

  if (!IsHyphenCode(*iter)) {
    return false;
  }

  if ((iter + 1) != curText.rend()) {
    iter++;
    if (FXSYS_iswalpha(*iter) && FXSYS_iswalnum(curChar)) {
      return true;
    }
  }

  const CharInfo* pPrevCharInfo = GetPrevCharInfo();
  return pPrevCharInfo && pPrevCharInfo->char_type() == CharType::kPiece &&
         IsHyphenCode(pPrevCharInfo->unicode());
}

const CPDF_TextPage::CharInfo* CPDF_TextPage::GetPrevCharInfo() const {
  if (!temp_char_list_.empty()) {
    return &temp_char_list_.back();
  }
  return !char_list_.empty() ? &char_list_.back() : nullptr;
}

CPDF_TextPage::GenerateCharacter CPDF_TextPage::ProcessInsertObject(
    const CPDF_TextObject* pObj,
    const CFX_Matrix& form_matrix) {
  FindPreviousTextObject();
  TextOrientation WritingMode = GetTextObjectWritingMode(pObj);
  if (WritingMode == TextOrientation::kUnknown) {
    WritingMode = GetTextObjectWritingMode(prev_text_obj_);
  }

  size_t nItem = GetPrevCountItems();
  if (nItem == 0) {
    return GenerateCharacter::kNone;
  }

  CPDF_TextObject::Item PrevItem = PrevItemInfo(nItem - 1);
  CPDF_TextObject::Item item = ItemInfo(pObj, 0);
  const CFX_FloatRect& this_rect = GetRect(pObj);
  const CFX_FloatRect& prev_rect = GetPrevRect(prev_text_obj_);

  WideString unicode = pObj->GetFont()->UnicodeFromCharCode(item.char_code_);
  if (unicode.IsEmpty()) {
    unicode += static_cast<wchar_t>(item.char_code_);
  }

  wchar_t curChar = unicode[0];

  float last_pos = PrevItem.origin_.x;

  int nLastWidth =
      GetCharWidth(PrevItem.char_code_, prev_text_obj_->GetFont().Get());
  float last_width = fabs(nLastWidth * prev_text_obj_->GetFontSize() / 1000);

  int nThisWidth = GetCharWidth(item.char_code_, pObj->GetFont().Get());

  float this_width = fabs(nThisWidth * pObj->GetFontSize() / 1000);

  CFX_Matrix prev_matrix = prev_text_obj_->GetTextMatrix() * prev_matrix_;
  CFX_Matrix prev_reverse = prev_matrix.GetInverse();
  CFX_PointF pos =
      prev_reverse.Transform(form_matrix.Transform(pObj->GetPos()));
  const CFX_Matrix incoming_matrix = pObj->GetTextMatrix() * form_matrix;
  const CFX_PointF incoming_display_origin =
      display_matrix_.Transform(incoming_matrix.Transform(item.origin_));

  const CharInfo* last_temp_char = GetPrevCharInfo();
  const wchar_t last_temp_char_code =
      last_temp_char ? last_temp_char->unicode() : 0;
  // LEG-004: both rects must be in page space (raw GetRect() is object space).
  const bool table_boundary = TableBoundaryBetween(
      prev_matrix_.TransformRect(prev_rect), form_matrix.TransformRect(this_rect));
  const auto suppress_arabic_line_break = [&]() {
    return cpdf_textpage_diacritic_anchor::
        ShouldSuppressLineBreakForArabicLineBreak(
            cpdf_textpage_diacritic_anchor::ArabicLayoutContext(
                curChar, pObj, prev_text_obj_, pos, incoming_display_origin,
                last_temp_char, last_temp_char_code,
                temp_text_buf_.GetWideSpan(), temp_char_list_,
                display_matrix_, table_boundary));
  };

  if (WritingMode == TextOrientation::kHorizontal) {
    if (EndHorizontalLine(this_rect, prev_rect) &&
        !suppress_arabic_line_break()) {
      return IsHyphen(curChar) ? GenerateCharacter::kHyphen
                               : GenerateCharacter::kLineBreak;
    }
  } else if (WritingMode == TextOrientation::kVertical) {
    if (EndVerticalLine(this_rect, prev_rect, curline_rect_,
                        pObj->GetFontSize(), prev_text_obj_->GetFontSize())) {
      return IsHyphen(curChar) ? GenerateCharacter::kHyphen
                               : GenerateCharacter::kLineBreak;
    }
  }

  float threshold = std::max(last_width, this_width) / 4;
  if (last_width < this_width) {
    threshold = prev_reverse.TransformDistance(threshold);
  }

  bool bNewline = false;
  if (WritingMode == TextOrientation::kHorizontal) {
    CFX_FloatRect rect = prev_text_obj_->GetRect();
    float rect_height = rect.Height();
    rect.Normalize();
    if ((rect.IsEmpty() && rect_height > 5) ||
        ((pos.y > threshold * 2 || pos.y < threshold * -3) &&
         (fabs(pos.y) >= 1 || fabs(pos.y) > fabs(pos.x)))) {
      bNewline = true;
      if (nItem > 1) {
        CPDF_TextObject::Item tempItem = prev_text_obj_->GetItemInfo(0);
        CFX_Matrix m = prev_text_obj_->GetTextMatrix();
        if (PrevItem.origin_.x > tempItem.origin_.x &&
            display_matrix_.a > 0.9 && display_matrix_.b < 0.1 &&
            display_matrix_.c < 0.1 && display_matrix_.d < -0.9 && m.b < 0.1 &&
            m.c < 0.1) {
          CFX_FloatRect re(0, prev_text_obj_->GetRect().bottom, 1000,
                           prev_text_obj_->GetRect().top);
          if (re.Contains(pObj->GetPos())) {
            bNewline = false;
          } else {
            if (CFX_FloatRect(0, pObj->GetRect().bottom, 1000,
                              pObj->GetRect().top)
                    .Contains(prev_text_obj_->GetPos())) {
              bNewline = false;
            }
          }
        }
      }
    }
  }
  if (bNewline && suppress_arabic_line_break()) {
#if PDFIUM_ARABIC_DIACRITIC_TRACE
    fprintf(stdout,
            "[DIACRITIC_ANCHOR] ProcessInsertObject: suppressed line break "
            "for Arabic continuation U+%04X\n",
            static_cast<unsigned>(curChar & 0xFFFF));
    fflush(stdout);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
    bNewline = false;
  }
  if (bNewline) {
    return IsHyphen(curChar) ? GenerateCharacter::kHyphen
                             : GenerateCharacter::kLineBreak;
  }

  if (pObj->CountChars() == 1 && IsHyphenCode(curChar) && IsHyphen(curChar)) {
    return GenerateCharacter::kHyphen;
  }

  if (curChar == L' ') {
    return GenerateCharacter::kNone;
  }

  WideString PrevStr =
      prev_text_obj_->GetFont()->UnicodeFromCharCode(PrevItem.char_code_);
  wchar_t preChar = PrevStr.Back();
  if (preChar == L' ') {
    return GenerateCharacter::kNone;
  }

  CFX_Matrix matrix = pObj->GetTextMatrix() * form_matrix;
  float threshold2 = std::max(nLastWidth, nThisWidth);
  threshold2 = NormalizeThreshold(threshold2, 400, 700, 800);
  if (nLastWidth >= nThisWidth) {
    threshold2 *= fabs(prev_text_obj_->GetFontSize());
  } else {
    threshold2 *= fabs(pObj->GetFontSize());
    threshold2 = matrix.TransformDistance(threshold2);
    threshold2 = prev_reverse.TransformDistance(threshold2);
  }
  threshold2 /= 1000;
  if ((threshold2 < 1.4881 && threshold2 > 1.4879) ||
      (threshold2 < 1.39001 && threshold2 > 1.38999)) {
    threshold2 *= 1.5;
  }
  return GenerateSpace(pos, last_pos, this_width, last_width, threshold2)
             ? GenerateCharacter::kSpace
             : GenerateCharacter::kNone;
}

bool CPDF_TextPage::ProcessGenerateCharacter(GenerateCharacter type,
                                             const CPDF_TextObject* text_object,
                                             const CFX_Matrix& form_matrix) {
  switch (type) {
    case GenerateCharacter::kNone:
      return true;
    case GenerateCharacter::kSpace: {
      AppendGeneratedCharacter(L' ', form_matrix, /*use_temp_buffer=*/true);
      return true;
    }
    case GenerateCharacter::kLineBreak:
      CloseTempLine();
      if (text_buf_.GetSize()) {
        AppendGeneratedCharacter(L'\r', form_matrix, /*use_temp_buffer=*/false);
        AppendGeneratedCharacter(L'\n', form_matrix, /*use_temp_buffer=*/false);
      }
      return true;
    case GenerateCharacter::kHyphen:
      if (text_object->CountChars() == 1) {
        CPDF_TextObject::Item item = text_object->GetCharInfo(0);
        WideString unicode =
            text_object->GetFont()->UnicodeFromCharCode(item.char_code_);
        if (unicode.IsEmpty()) {
          unicode += static_cast<wchar_t>(item.char_code_);
        }
        wchar_t curChar = unicode[0];
        if (IsHyphenCode(curChar)) {
          return false;
        }
      }
      while (temp_text_buf_.GetSize() > 0 &&
             temp_text_buf_.AsStringView().Back() == 0x20) {
        temp_text_buf_.Delete(temp_text_buf_.GetLength() - 1, 1);
        temp_char_list_.pop_back();
      }
      CharInfo& charinfo = temp_char_list_.back();
      temp_text_buf_.Delete(temp_text_buf_.GetLength() - 1, 1);
      charinfo.set_char_type(CharType::kHyphen);
      charinfo.set_unicode(0x2);
      temp_text_buf_.AppendChar(0xfffe);
      return true;
  }
  NOTREACHED();
}

void CPDF_TextPage::ProcessTextObjectItems(CPDF_TextObject* text_object,
                                           const CFX_Matrix& form_matrix,
                                           const CFX_Matrix& matrix) {
  const float base_space = CalculateBaseSpace(text_object, matrix) +
                           CalculateBaseSpaceAdjustment(text_object, matrix);
  RetainPtr<CPDF_Font> const font = text_object->GetFont();

  float spacing = 0;
  const size_t nItems = text_object->CountItems();
  for (size_t i = 0; i < nItems; ++i) {
    CPDF_TextObject::Item item = text_object->GetItemInfo(i);
    if (item.char_code_ == 0xffffffff) {
      WideStringView str = temp_text_buf_.AsStringView();
      if (str.IsEmpty()) {
        str = text_buf_.AsStringView();
      }
      if (!str.IsEmpty() && str.Back() != L' ') {
        float fontsize_h = text_object->text_state().GetFontSizeH();
        spacing = -fontsize_h * item.origin_.x / 1000;
      }
      continue;
    }

    spacing -= base_space;

    if (spacing && i > 0) {
      const float threshold = CalculateSpaceThreshold(
          font, text_object->text_state().GetFontSizeH(), item.char_code_);
      if (threshold && spacing && spacing >= threshold) {
        temp_text_buf_.AppendChar(L' ');
        CFX_PointF origin = matrix.Transform(item.origin_);
        temp_char_list_.push_back(CharInfo(
            CharType::kGenerated, CPDF_Font::kInvalidCharCode, L' ', origin,
            CFX_FloatRect(origin.x, origin.y, origin.x, origin.y), form_matrix,
            text_object));
      }
      if (item.char_code_ == CPDF_Font::kInvalidCharCode) {
        continue;
      }
    }

    spacing = 0;
    WideString unicode = font->UnicodeFromCharCode(item.char_code_);

    CharType char_type = CharType::kNormal;

    const FX_RECT rect = font->GetCharBBox(item.char_code_);
    const float fFontSize = text_object->GetFontSize() / 1000;
    CFX_FloatRect char_box(rect.left * fFontSize + item.origin_.x,
                           rect.bottom * fFontSize + item.origin_.y,
                           rect.right * fFontSize + item.origin_.x,
                           rect.top * fFontSize + item.origin_.y);
    if (fabsf(char_box.top - char_box.bottom) < kSizeEpsilon) {
      char_box.top = char_box.bottom + fFontSize;
    }
    if (fabsf(char_box.right - char_box.left) < kSizeEpsilon) {
      char_box.right =
          char_box.left + text_object->GetCharWidth(item.char_code_);
    }
    char_box = matrix.TransformRect(char_box);
    const CFX_PointF char_origin = matrix.Transform(item.origin_);

    wchar_t tounicode_char =
        !unicode.IsEmpty() ? unicode[0] : static_cast<wchar_t>(0);
    wchar_t chosen_char = tounicode_char;

    if (!unicode.IsEmpty() && item.char_code_ && font_decoder_) {
      const bool effective_rtl = rtl_ || rtl_context_on_page_;
      WideString chosen = font_decoder_->ResolveDisplayCharacter(
          font.Get(), item.char_code_, unicode, effective_rtl);
      if (chosen.IsEmpty()) {
        // The omitted glyph still occupies advance. Extend the previous box
        // across it so a later visual gap pass does not invent a word space.
        if (!temp_char_list_.empty() &&
            temp_char_list_.back().char_type() != CharType::kGenerated) {
          CFX_FloatRect box = temp_char_list_.back().char_box();
          box.Union(char_box);
          temp_char_list_.back().set_char_box(box);
        }
        continue;
      }
      if (chosen != unicode) {
        unicode = std::move(chosen);
      }
      chosen_char = unicode[0];
    }

    if (unicode.IsEmpty() && item.char_code_ && font_decoder_) {
      pdfium_font_decoder::DecodeResult decoded = font_decoder_->Decode(
          font.Get(), item.char_code_, char_box, char_origin);
      if (!decoded.text.IsEmpty()) {
        unicode = decoded.text;
        chosen_char = unicode[0];
        if (decoded.tier == pdfium_font_decoder::DecodeTier::kOcrPlaceholder) {
          char_type = CharType::kOcrPending;
        }
      }
    }
    if (unicode.IsEmpty() && item.char_code_) {
      unicode += static_cast<wchar_t>(item.char_code_);
      chosen_char = unicode[0];
      char_type = CharType::kNotUnicode;
    }

#if PDFIUM_RTL_DIGIT_TRACE
    if (font_decoder_ && item.char_code_ &&
        (IsWesternDigitForTrace(tounicode_char) ||
         IsWesternDigitForTrace(chosen_char))) {
      const pdfium_font_decoder::WesternDigitTraceResult trace =
          font_decoder_->TraceWesternDigit(font.Get(), item.char_code_);
      LogWesternDigitGlyphTrace(font->GetFontDictObjNum(), item.char_code_,
                                tounicode_char, trace, chosen_char, char_box);
    }
#endif  // PDFIUM_RTL_DIGIT_TRACE

    CharInfo charinfo(char_type, item.char_code_, 0, char_origin, char_box,
                      matrix, text_object);
    if (font_decoder_ && item.char_code_ && unicode.GetLength() == 1 &&
        char_type == CharType::kNormal &&
        fabsf(matrix.a) >= fabsf(matrix.b)) {
      charinfo.set_pre_mirrored(font_decoder_->IsBracketGlyphPreMirrored(
          font.Get(), item.char_code_, unicode[0], matrix.a < 0));
    }
    if (unicode.IsEmpty()) {
      temp_char_list_.push_back(charinfo);
      temp_text_buf_.AppendChar(0xfffe);
      continue;
    }

    bool add_unicode = true;
    const int count = std::min(fxcrt::CollectionSize<int>(temp_char_list_), 7);
    static constexpr float kTextCharRatioGapDelta = 0.07f;
    float threshold = charinfo.matrix().TransformXDistance(
        kTextCharRatioGapDelta * text_object->GetFontSize());
    for (int n = fxcrt::CollectionSize<int>(temp_char_list_);
         n > fxcrt::CollectionSize<int>(temp_char_list_) - count; --n) {
      const CharInfo& charinfo1 = temp_char_list_[n - 1];
      CFX_PointF diff = charinfo1.origin() - charinfo.origin();
      if (charinfo1.char_code() == charinfo.char_code() &&
          charinfo1.text_object()->GetFont() ==
              charinfo.text_object()->GetFont() &&
          fabs(diff.x) < threshold && fabs(diff.y) < threshold) {
        add_unicode = false;
        break;
      }
    }
    if (add_unicode) {
      for (wchar_t c : unicode) {
        charinfo.set_unicode(c);
        temp_text_buf_.AppendChar(c ? c : 0xfffe);
        temp_char_list_.push_back(charinfo);
      }
    } else if (i == 0) {
      WideStringView str = temp_text_buf_.AsStringView();
      if (!str.IsEmpty() && str.Back() == L' ') {
        temp_text_buf_.Delete(temp_text_buf_.GetLength() - 1, 1);
        temp_char_list_.pop_back();
      }
    }
  }
}

bool CPDF_TextPage::IsSameTextObject(CPDF_TextObject* pTextObj1,
                                     CPDF_TextObject* pTextObj2) const {
  if (!pTextObj1 || !pTextObj2) {
    return false;
  }

  CFX_FloatRect rcPreObj = pTextObj2->GetRect();
  const CFX_FloatRect& rcCurObj = pTextObj1->GetRect();
  if (rcPreObj.IsEmpty() && rcCurObj.IsEmpty()) {
    float dbXdif = fabs(rcPreObj.left - rcCurObj.left);
    size_t nCount = char_list_.size();
    if (nCount >= 2) {
      float dbSpace = char_list_[nCount - 2].char_box().Width();
      if (dbXdif > dbSpace) {
        return false;
      }
    }
  }
  if (!rcPreObj.IsEmpty() || !rcCurObj.IsEmpty()) {
    rcPreObj.Intersect(rcCurObj);
    if (rcPreObj.IsEmpty()) {
      return false;
    }
    if (fabs(rcPreObj.Width() - rcCurObj.Width()) > rcCurObj.Width() / 2) {
      return false;
    }
    if (pTextObj2->GetFontSize() != pTextObj1->GetFontSize()) {
      return false;
    }
  }

  size_t nPreCount = pTextObj2->CountItems();
  if (nPreCount != pTextObj1->CountItems()) {
    return false;
  }

  // If both objects have no items, consider them same.
  if (nPreCount == 0) {
    return true;
  }

  CPDF_TextObject::Item itemPer;
  CPDF_TextObject::Item itemCur;
  for (size_t i = 0; i < nPreCount; ++i) {
    itemPer = pTextObj2->GetItemInfo(i);
    itemCur = pTextObj1->GetItemInfo(i);
    if (itemCur.char_code_ != itemPer.char_code_) {
      return false;
    }
  }

  CFX_PointF diff = pTextObj1->GetPos() - pTextObj2->GetPos();
  float font_size = pTextObj2->GetFontSize();
  float char_size =
      GetCharWidth(itemPer.char_code_, pTextObj2->GetFont().Get());
  float max_pre_size =
      std::max(std::max(rcPreObj.Height(), rcPreObj.Width()), font_size);
  return fabs(diff.x) <= 0.9 * char_size * font_size / 1000 &&
         fabs(diff.y) <= max_pre_size / 8;
}

bool CPDF_TextPage::IsSameAsPreTextObject(
    CPDF_TextObject* pTextObj,
    const CPDF_PageObjectHolder* pObjList,
    CPDF_PageObjectHolder::const_iterator iter) const {
  int i = 0;
  while (i < 5 && iter != pObjList->begin()) {
    --iter;
    CPDF_PageObject* pOtherObj = iter->get();
    if (pOtherObj == pTextObj || !pOtherObj->IsText()) {
      continue;
    }
    if (IsSameTextObject(pOtherObj->AsText(), pTextObj)) {
      return true;
    }
    ++i;
  }
  return false;
}

std::optional<CPDF_TextPage::CharInfo> CPDF_TextPage::GenerateCharInfo(
    wchar_t unicode,
    const CFX_Matrix& form_matrix) {
  const CharInfo* pPrevCharInfo = GetPrevCharInfo();
  if (!pPrevCharInfo) {
    return std::nullopt;
  }

  int pre_width = 0;
  if (pPrevCharInfo->text_object() &&
      pPrevCharInfo->char_code() != CPDF_Font::kInvalidCharCode) {
    pre_width = GetCharWidth(pPrevCharInfo->char_code(),
                             pPrevCharInfo->text_object()->GetFont().Get());
  }

  float fFontSize = pPrevCharInfo->text_object()
                        ? pPrevCharInfo->text_object()->GetFontSize()
                        : pPrevCharInfo->char_box().Height();
  if (!fFontSize) {
    fFontSize = kDefaultFontSize;
  }

  CFX_PointF origin(pPrevCharInfo->origin().x + pre_width * (fFontSize) / 1000,
                    pPrevCharInfo->origin().y);
  return CharInfo(CharType::kGenerated, CPDF_Font::kInvalidCharCode, unicode,
                  origin, CFX_FloatRect(origin.x, origin.y, origin.x, origin.y),
                  form_matrix, /*text_object=*/nullptr);
}
