// Copyright 2014 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Original code copyright 2014 Foxit Software Inc. http://www.foxitsoftware.com

#include "core/fpdftext/cpdf_textpage.h"

#include "core/fpdftext/cpdf_decode_quality.h"
#include "core/fpdftext/cpdf_textpage_arabic_char.h"
#include "core/fpdftext/cpdf_textpage_arabic_extract.h"
#include "core/fpdftext/cpdf_textpage_bidi_order.h"

#include "core/fpdftext/cpdf_textpage_diacritic_anchor.h"
#include "core/fpdftext/cpdf_textpage_diacritic_trace.h"
#include "core/fpdftext/cpdf_textpage_table_frame.h"
#include "core/fpdftext/cpdf_textpage_digit_trace.h"
#include "core/fpdftext/font_decoder/cpdf_font_decoder_adapter.h"
#include "core/fpdftext/font_decoder/font_decoder_types.h"

#include <math.h>
#include <stdint.h>

#include <cstdio>
#include <cstdlib>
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
#include "core/fpdfapi/page/cpdf_image.h"
#include "core/fpdfapi/page/cpdf_imageobject.h"
#include "core/fpdfapi/page/cpdf_page.h"
#include "core/fpdfapi/page/cpdf_pageobject.h"
#include "core/fpdfapi/page/cpdf_pathobject.h"
#include "core/fpdfapi/page/cpdf_textobject.h"
#include "core/fpdfapi/parser/cpdf_dictionary.h"
#include "core/fpdfapi/parser/cpdf_stream.h"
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

// LEG-052. pdf29 paints ن and ر as their own text objects, 3.36pt and 5.76pt
// off the word, so the Y-queue flush (half a glyph width) closes them before
// the neighboring letter is queued. A real row is about an em away.
constexpr float kIsolatedDriftMin = 2.0f;
constexpr float kIsolatedDriftMax = 6.0f;

float DisplayAxisScale(const CFX_Matrix& matrix, float x, float y) {
  const CFX_PointF origin = matrix.Transform(CFX_PointF(0, 0));
  const CFX_PointF unit = matrix.Transform(CFX_PointF(x, y));
  const float dx = unit.x - origin.x;
  const float dy = unit.y - origin.y;
  return sqrtf(dx * dx + dy * dy);
}

bool ObjectHasArabicWordLetter(const CPDF_TextObject* obj) {
  if (!obj || !obj->GetFont()) {
    return false;
  }
  const size_t count = obj->CountChars();
  for (size_t i = 0; i < count; ++i) {
    const WideString unicode =
        obj->GetFont()->UnicodeFromCharCode(obj->GetCharCode(i));
    if (!unicode.IsEmpty() &&
        cpdf_textpage_arabic_char::ArabicChar(unicode[0]).IsArabicWordLetter()) {
      return true;
    }
  }
  return false;
}

bool ObjectIsSingleArabicWordLetter(const CPDF_TextObject* obj) {
  return obj && obj->CountChars() == 1 && ObjectHasArabicWordLetter(obj);
}

bool ObjectIsSpaceOrArabicLetter(const CPDF_TextObject* obj) {
  if (!obj || obj->CountChars() != 1 || !obj->GetFont()) {
    return false;
  }
  const WideString unicode =
      obj->GetFont()->UnicodeFromCharCode(obj->GetCharCode(0));
  if (unicode.IsEmpty()) {
    return false;
  }
  return unicode[0] == L' ' ||
         cpdf_textpage_arabic_char::ArabicChar(unicode[0]).IsArabicWordLetter();
}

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

// Outermost /ActualText on the mark stack. ISO 32000-1 §14.9.4: that
// replacement covers the whole marked-content sequence, including nested
// /ReversedChars and per-glyph spans. The innermost string is not a second
// copy of the text.
struct OutermostActualText {
  const CPDF_ContentMarkItem* item = nullptr;
  RetainPtr<const CPDF_Dictionary> dict;
  WideString text;
};

OutermostActualText FindOutermostActualText(const CPDF_TextObject& text_obj) {
  OutermostActualText found;
  const CPDF_ContentMarks* marks = text_obj.GetContentMarks();
  if (!marks) {
    return found;
  }
  for (size_t i = 0; i < marks->CountItems(); ++i) {
    const CPDF_ContentMarkItem* item = marks->GetItem(i);
    RetainPtr<const CPDF_Dictionary> dict = item->GetParam();
    if (!dict) {
      continue;
    }
    RetainPtr<const CPDF_String> temp = dict->GetStringFor("ActualText");
    if (!temp) {
      continue;
    }
    found.item = item;
    found.dict = std::move(dict);
    found.text = temp->GetUnicodeText();
    return found;
  }
  return found;
}

WideString GetActualTextFromContentMarks(const CPDF_TextObject& text_obj) {
  return FindOutermostActualText(text_obj).text;
}

bool HasStrongRtlChar(const std::vector<wchar_t>& chars) {
  for (wchar_t ch : chars) {
    const FX_BIDICLASS klass = pdfium::unicode::GetBidiClass(ch);
    if (klass == FX_BIDICLASS::kAL || klass == FX_BIDICLASS::kR) {
      return true;
    }
  }
  return false;
}


bool IsRightToLeft(const CPDF_TextObject& text_obj) {
  const WideString actual_text = GetActualTextFromContentMarks(text_obj);
  if (!actual_text.IsEmpty()) {
    return CFX_BidiString(actual_text).OverallDirection() ==
           CFX_BidiChar::Direction::kRight;
  }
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

// The mapped Unicode text of |text_obj| in stream order, for the table gate
// (LEG-015E). Glyphs without a Unicode mapping are left out, so unmapped codes
// never look like list markers.
std::wstring ObjectUnicodeText(const CPDF_TextObject& text_obj) {
  std::wstring text;
  const WideString actual_text = GetActualTextFromContentMarks(text_obj);
  if (!actual_text.IsEmpty()) {
    text.reserve(actual_text.GetLength());
    for (wchar_t ch : actual_text) {
      text.push_back(ch);
    }
    return text;
  }
  RetainPtr<const CPDF_Font> font = text_obj.GetFont();
  if (!font) {
    return text;
  }
  for (size_t i = 0; i < text_obj.CountItems(); ++i) {
    CPDF_TextObject::Item item = text_obj.GetItemInfo(i);
    if (item.char_code_ == CPDF_Font::kInvalidCharCode) {
      continue;
    }
    WideString unicode = font->UnicodeFromCharCode(item.char_code_);
    if (unicode.IsEmpty()) {
      continue;
    }
    for (wchar_t ch : unicode) {
      text.push_back(ch);
    }
  }
  return text;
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

// LEG-030: Word and justified-text writers emit `[<space> 259 <glyph...>] TJ`
// where the TJ adjustment backs the pen up over the space, so the following
// glyph starts where the space starts. Such a space is not a word boundary
// (the visible gap, if any, is carried by the glyph positions), and keeping it
// splits the word. Returns true when the space item at `item_indexes[pos]`
// is followed, in the same text object, by a real glyph that does not start
// past the space's own advance. Real word spaces advance the pen by the space
// width and so are not matched.
bool IsPhantomSpaceItem(const CPDF_TextObject* text_object,
                        const std::vector<size_t>& item_indexes,
                        size_t pos) {
  constexpr float kPhantomAdvanceRatio = 0.05f;
  const size_t item_count = text_object->CountItems();
  const CPDF_TextObject::Item space_item =
      text_object->GetItemInfo(item_indexes[pos]);
  for (size_t next = pos + 1; next < item_indexes.size(); ++next) {
    if (item_indexes[next] >= item_count) {
      continue;
    }
    const CPDF_TextObject::Item next_item =
        text_object->GetItemInfo(item_indexes[next]);
    if (next_item.char_code_ == CPDF_Font::kInvalidCharCode) {
      continue;
    }
    // Only Arabic words are affected: dropping the space inside digit runs
    // (dates such as "15 /7 /2009") changes how the bidi pass orders them.
    const WideString next_text =
        text_object->GetFont()->UnicodeFromCharCode(next_item.char_code_);
    if (next_text.IsEmpty()) {
      return false;
    }
    const wchar_t next_ch = next_text[0];
    const FX_BIDICLASS next_class = pdfium::unicode::GetBidiClass(next_ch);
    const bool is_arabic_letter =
        next_class == FX_BIDICLASS::kAL || next_class == FX_BIDICLASS::kR;
    // LEG-002: Word/justified writers also emit `[<space> 259 <punct> <arabic>]`
    // TJ runs where the pen backs over the space before trailing punctuation
    // (e.g. Cir_2026_10__ar.pdf). Because `.` is CS rather than AL/R, keeping
    // the backed-over space causes visual sorting to place it between the word
    // and `.`. Digits and `/` remain excluded so date runs stay intact.
    const bool is_trailing_punct =
        next_ch == L'.' || next_ch == 0x060C || next_ch == L':' ||
        next_ch == 0x061B || next_ch == 0x061F || next_ch == 0x06D4;
    if (!is_arabic_letter && !is_trailing_punct) {
      return false;
    }
    const float space_width = text_object->GetCharWidth(space_item.char_code_);
    const float advance = next_item.origin_.x - space_item.origin_.x;
    return advance <= kPhantomAdvanceRatio * fabsf(space_width);
  }
  return false;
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
  dropped_glyph_count_ = 0;
  ProcessObject();
  // The purge edits `char_list_` and `text_buf_`, so `char_indices_` must be
  // built after it.
  PurgeAlefSpaceShaddaCollisions();
  BuildCharIndices();
  CollectGraphicLabels();
  decode_quality_ = cpdf_decode_quality::ScorePageText(GetAllPageText());
  decode_quality_.dropped_glyphs = dropped_glyph_count_;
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
  table_frame_horizontal_rules_.clear();
  table_frame_grids_.clear();
  horizontal_rule_segments_.clear();
  std::vector<CFX_FloatRect> candidates;
  CollectRuleCandidates(page_, CFX_Matrix(), &candidates);
  table_frame_grids_ =
      cpdf_textpage_table_frame::BuildTableFrameGrids(candidates);
  table_frames_.reserve(table_frame_grids_.size());
  table_frame_horizontal_rules_.reserve(table_frame_grids_.size());
  for (const cpdf_textpage_table_frame::TableFrame& grid : table_frame_grids_) {
    table_frames_.push_back(grid.bounds);
    table_frame_horizontal_rules_.push_back(grid.horizontal_rules.size());
  }
  // LEG-015E: the table gate counts horizontal rules inside a candidate region.
  // The merged rules are in the same page space as the text rectangles.
  for (const CFX_FloatRect& rule : cpdf_textpage_table_frame::MergeCollinearRules(
           candidates, cpdf_textpage_table_frame::RuleOrientation::kHorizontal)) {
    cpdf_textpage_columns::HorizontalRuleSegment segment;
    segment.y = (rule.top + rule.bottom) * 0.5f;
    segment.x_left = rule.left;
    segment.x_right = rule.right;
    horizontal_rule_segments_.push_back(segment);
  }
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
//
// LEG-015: a table region is not handed to that planner. Its cells are emitted
// one row band at a time, right to left, and each cell closes the temp line so
// BiDi and diacritic anchoring stay inside the cell.
bool CPDF_TextPage::ProcessObjectsInColumnOrder() {
  // A table frame with more than one row is a table, not a column layout.
  constexpr size_t kMaxFrameRulesForColumns = 2;
  namespace columns = cpdf_textpage_columns;

  std::vector<PendingTextObject> pending;
  CollectPendingTextObjects(page_, CFX_Matrix(), &pending);
  if (pending.empty()) {
    return false;
  }

  std::vector<CFX_FloatRect> rects;
  std::vector<bool> is_rotated(pending.size(), false);
  std::vector<CFX_FloatRect> horiz_rects;
  std::vector<size_t> horiz_index;
  rects.reserve(pending.size());
  horiz_rects.reserve(pending.size());
  horiz_index.reserve(pending.size());
  size_t rtl_objects = 0;
  for (size_t i = 0; i < pending.size(); ++i) {
    const PendingTextObject& object = pending[i];
    const CFX_FloatRect rect =
        object.form_matrix.TransformRect(object.text_obj->GetRect());
    rects.push_back(rect);
    // LEG-015: Exclude rotated margin header/footer objects (|b| > |a| in
    // display space) from horizontal row clustering, table detection, and
    // column planning so portrait margin text never contaminates landscape
    // table rows/gutters (e.g. CBK pp. 68-69).
    if (cpdf_textpage_bidi_order::IsRotatedInDisplaySpace(
            object.text_obj->GetTextMatrix() * object.form_matrix,
            display_matrix_)) {
      is_rotated[i] = true;
      continue;
    }
    horiz_rects.push_back(rect);
    horiz_index.push_back(i);
    if (IsRightToLeft(*object.text_obj) ||
        HasMostlyUnresolvedGlyphs(*object.text_obj)) {
      ++rtl_objects;
    }
  }
  if (horiz_index.empty()) {
    return false;
  }
  const bool rtl_page =
      rtl_objects > 0 && rtl_objects * 5 >= horiz_index.size();

  // Row-band order is right to left. An LTR page keeps stream order.
  std::vector<std::vector<size_t>> table_regions;
  if (rtl_page) {
    table_regions = columns::FindTableRegions(horiz_rects);
    for (std::vector<size_t>& region : table_regions) {
      for (size_t& idx : region) {
        idx = horiz_index[idx];
      }
    }
  }
  // LEG-015E
  const float page_width = page_ ? page_->GetPageWidth() : 0.0f;
  const bool leg015_debug = []() {
    const char* env = std::getenv("LEG015_DEBUG");
    return env != nullptr && env[0] != '\0' && env[0] != '0';
  }();
  const size_t raw_candidates = table_regions.size();
  if (leg015_debug) {
    std::fprintf(stderr,
                 "[LEG015_DEBUG] Page: pending=%zu horiz=%zu rtl=%zu/%zu(%d) "
                 "page_w=%.1f h_rules=%zu frames=%zu raw_table_candidates=%zu\n",
                 pending.size(), horiz_index.size(), rtl_objects,
                 horiz_index.size(), rtl_page ? 1 : 0, page_width,
                 horizontal_rule_segments_.size(), table_frame_grids_.size(),
                 raw_candidates);
    if (std::getenv("LEG015_DUMP") != nullptr) {
      for (size_t i = 0; i < pending.size(); ++i) {
        const std::wstring text = ObjectUnicodeText(*pending[i].text_obj);
        std::fprintf(stderr, "[LEG015_DUMP] %zu%s [%.1f %.1f %.1f %.1f] ", i,
                     is_rotated[i] ? "(R)" : "", rects[i].left, rects[i].bottom,
                     rects[i].right, rects[i].top);
        for (wchar_t ch : text) {
          if (ch < 128) {
            std::fprintf(stderr, "%c", static_cast<int>(ch));
          } else {
            std::fprintf(stderr, "\\u%04X", static_cast<unsigned>(ch));
          }
        }
        std::fprintf(stderr, "\n");
      }
    }
  }

  // Gate the candidates first. Only accepted regions mark their objects as
  // table cells; a rejected region's objects stay with the prose planner.
  std::vector<std::wstring> item_texts;
  const bool need_item_texts =
      !table_regions.empty() || (rtl_page && !table_frame_grids_.empty());
  if (need_item_texts) {
    item_texts.reserve(pending.size());
    for (const PendingTextObject& object : pending) {
      item_texts.push_back(ObjectUnicodeText(*object.text_obj));
    }
  }
  table_regions.erase(
      std::remove_if(table_regions.begin(), table_regions.end(),
                     [&](const std::vector<size_t>& region) {
                       return !columns::IsAcceptedTableRegion(
                           rects, region, horizontal_rule_segments_, page_width,
                           item_texts);
                     }),
      table_regions.end());
  std::vector<bool> in_table(rects.size(), false);
  for (const std::vector<size_t>& region : table_regions) {
    for (size_t index : region) {
      if (index < in_table.size()) {
        in_table[index] = true;
      }
    }
  }

  // LEG-015: Ruled-frame cell-scoped emission. Multi-row, multi-column ruled
  // frames (e.g. CBK pp. 68-69 landscape tables with spanning headers and
  // column-index rows 1..11, 12..23, 24..38) that were not already claimed by
  // unruled FindTableRegions are partitioned directly by their local H/V rules
  // after passing the LEG-015E IsAcceptedTableRegion veto gate.
  std::vector<columns::ReadGroup> ruled_frame_groups;
  if (rtl_page) {
    for (const cpdf_textpage_table_frame::TableFrame& frame :
         table_frame_grids_) {
      if (frame.horizontal_rules.size() < 3 ||
          frame.vertical_rules.size() < 3) {
        continue;
      }
      std::vector<size_t> frame_indices;
      for (size_t i : horiz_index) {
        if (in_table[i]) {
          continue;
        }
        CFX_FloatRect r = rects[i];
        r.Normalize();
        const float cx = (r.left + r.right) * 0.5f;
        const float cy = (r.bottom + r.top) * 0.5f;
        if (cx >= frame.bounds.left && cx <= frame.bounds.right &&
            cy >= frame.bounds.bottom && cy <= frame.bounds.top) {
          frame_indices.push_back(i);
        }
      }
      if (frame_indices.size() < 2) {
        continue;
      }
      const columns::TableRegionDecision decision =
          columns::EvaluateTableRegion(rects, frame_indices,
                                       horizontal_rule_segments_, page_width,
                                       item_texts);
      // Accept when LEG-015E accepts the frame, or when unruled X-clustering
      // collapsed tightly-packed ruled columns / spanning headers into 1 blob
      // despite >= kGridMinInteriorRules interior horizontal rules (LEG-015).
      // OrderRuledFrameCells still requires >= 3 distinct H/V rule levels and
      // at least two occupied ink cells in one row band.
      const bool ruled_grid_ok =
          decision.accepted ||
          (decision.column_count < 2 &&
           decision.interior_rules >= columns::kGridMinInteriorRules);
      if (!ruled_grid_ok) {
        continue;
      }
      std::vector<columns::PlannedItem> ordered_cells =
          columns::OrderRuledFrameCells(rects, frame_indices, frame.bounds,
                                        frame.horizontal_rules,
                                        frame.vertical_rules, /*rtl=*/true,
                                        item_texts);
      if (ordered_cells.empty()) {
        continue;
      }
      columns::ReadGroup group;
      group.from_table = true;
      group.anchor = frame_indices.front();
      for (size_t idx : frame_indices) {
        group.anchor = std::min(group.anchor, idx);
        in_table[idx] = true;
      }
      group.items = std::move(ordered_cells);
      ruled_frame_groups.push_back(std::move(group));
    }
  }
  const bool has_any_table =
      !table_regions.empty() || !ruled_frame_groups.empty();

  // Prose keeps the ruled-frame collapse: a cell in a multi-row frame is the
  // frame rectangle, so FindColumns cannot slice that table. Table regions and
  // rotated margin objects are excluded from this vector.
  std::vector<CFX_FloatRect> prose_rects;
  std::vector<size_t> prose_index;
  for (size_t i : horiz_index) {
    if (in_table[i]) {
      continue;
    }
    CFX_FloatRect rect = rects[i];
    const int frame =
        cpdf_textpage_table_frame::FindFrameAtCenter(table_frames_, rect);
    if (frame >= 0 && table_frame_horizontal_rules_[frame] >
                          kMaxFrameRulesForColumns) {
      rect = table_frames_[frame];
    }
    prose_rects.push_back(rect);
    prose_index.push_back(i);
  }

  std::vector<columns::ReadGroup> groups =
      columns::PlanReadingGroups(prose_rects, rtl_page);
  for (columns::ReadGroup& group : groups) {
    if (group.anchor < prose_index.size()) {
      group.anchor = prose_index[group.anchor];
    }
    for (columns::PlannedItem& item : group.items) {
      if (item.index < prose_index.size()) {
        item.index = prose_index[item.index];
      }
    }
  }
  // A table with no prose columns still has to emit the objects the planner
  // would have left in stream order (a heading, a footer).
  if (groups.empty() && has_any_table) {
    for (size_t index : prose_index) {
      columns::ReadGroup group;
      group.anchor = index;
      group.items.push_back({index, false});
      groups.push_back(std::move(group));
    }
  }
  for (const std::vector<size_t>& region : table_regions) {
    if (region.empty()) {
      continue;
    }
    columns::ReadGroup group;
    group.from_table = true;
    group.anchor = region.front();
    for (size_t index : region) {
      group.anchor = std::min(group.anchor, index);
    }
    group.items = columns::OrderTableRegion(rects, region);
    groups.push_back(std::move(group));
  }
  for (columns::ReadGroup& group : ruled_frame_groups) {
    groups.push_back(std::move(group));
  }
  // TC-015-05: an RTL page with no table and no prose column keeps stream
  // order, unless it has form-header rows (two cells split by a wide gutter).
  // Those rows are the only reason to leave the stream path, so every object
  // becomes its own group and the rows are merged below.
  const bool stream_groups = groups.empty() && rtl_page;
  if (stream_groups) {
    for (size_t index : prose_index) {
      columns::ReadGroup group;
      group.anchor = index;
      group.items.push_back({index, false});
      groups.push_back(std::move(group));
    }
  }
  size_t form_row_count = 0;
  if (rtl_page) {
    std::vector<size_t> eligible;
    for (const columns::ReadGroup& group : groups) {
      if (!group.from_table && group.items.size() == 1) {
        eligible.push_back(group.items.front().index);
      }
    }
    std::vector<columns::SideBySideRow> form_rows;
    if (eligible.size() >= 2) {
      if (item_texts.empty()) {
        item_texts.reserve(pending.size());
        for (const PendingTextObject& object : pending) {
          item_texts.push_back(ObjectUnicodeText(*object.text_obj));
        }
      }
      form_rows = columns::FindSideBySideRows(rects, item_texts, eligible);
    }
    form_row_count = form_rows.size();
    if (leg015_debug && std::getenv("LEG015_DUMP") != nullptr) {
      for (const columns::SideBySideRow& row : form_rows) {
        std::fprintf(stderr, "[LEG015_DUMP] row right=");
        for (size_t index : row.right) {
          std::fprintf(stderr, "%zu,", index);
        }
        std::fprintf(stderr, " left=");
        for (size_t index : row.left) {
          std::fprintf(stderr, "%zu,", index);
        }
        std::fprintf(stderr, "\n");
      }
    }
    if (!form_rows.empty()) {
      std::vector<bool> in_row(rects.size(), false);
      std::vector<columns::ReadGroup> row_groups;
      for (const columns::SideBySideRow& row : form_rows) {
        columns::ReadGroup group;
        group.anchor = std::min(row.right.front(), row.left.front());
        for (size_t index : row.right) {
          group.items.push_back({index, false});
          in_row[index] = true;
        }
        for (size_t i = 0; i < row.left.size(); ++i) {
          group.items.push_back({row.left[i], i == 0});
          in_row[row.left[i]] = true;
        }
        for (const columns::PlannedItem& item : group.items) {
          group.anchor = std::min(group.anchor, item.index);
        }
        row_groups.push_back(std::move(group));
      }
      groups.erase(std::remove_if(groups.begin(), groups.end(),
                                  [&in_row](const columns::ReadGroup& group) {
                                    return !group.from_table &&
                                           group.items.size() == 1 &&
                                           in_row[group.items.front().index];
                                  }),
                   groups.end());
      for (columns::ReadGroup& group : row_groups) {
        groups.push_back(std::move(group));
      }
    } else if (stream_groups) {
      groups.clear();
    }
  }
  if (leg015_debug && rtl_page) {
    std::fprintf(stderr, "[LEG015_DEBUG] FormRows: side_by_side_rows=%zu\n",
                 form_row_count);
  }
  if (groups.empty()) {
    if (leg015_debug) {
      std::fprintf(stderr,
                   "[LEG015_DEBUG] Page done: accepted_tables=%zu "
                   "ruled_frames=%zu prose_groups=0 (fallback stream)\n",
                   table_regions.size(), ruled_frame_groups.size());
    }
    return false;
  }
  // Keep excluded rotated objects (e.g. portrait margin headers/footers on a
  // landscape table page) in stream order without mixing them into horizontal
  // row/gutter planning.
  for (size_t i = 0; i < pending.size(); ++i) {
    if (is_rotated[i]) {
      columns::ReadGroup group;
      group.anchor = i;
      group.items.push_back({i, false});
      groups.push_back(std::move(group));
    }
  }
  std::vector<size_t> pair_eligible;
  for (const columns::ReadGroup& group : groups) {
    if (group.from_table || group.items.size() != 1 ||
        is_rotated[group.items.front().index]) {
      continue;
    }
    pair_eligible.push_back(group.items.front().index);
  }
  // A page that only left the stream path for its form-header rows keeps
  // everything else as it was; the pair rule never ran there.
  const std::vector<size_t> pair_breaks =
      stream_groups ? std::vector<size_t>()
                    : columns::BaselinePairBreaks(rects, pair_eligible);
  if (leg015_debug) {
    size_t multi_prose_groups = 0;
    for (const columns::ReadGroup& g : groups) {
      if (!g.from_table && g.items.size() > 1) {
        ++multi_prose_groups;
      }
    }
    std::fprintf(stderr,
                 "[LEG015_DEBUG] Page done: accepted_tables=%zu "
                 "ruled_frames=%zu multi_prose_groups=%zu pair_breaks=%zu\n",
                 table_regions.size(), ruled_frame_groups.size(),
                 multi_prose_groups, pair_breaks.size());
  }
  if (!pair_breaks.empty()) {
    std::vector<bool> break_at(rects.size(), false);
    for (size_t index : pair_breaks) {
      if (index < break_at.size()) {
        break_at[index] = true;
      }
    }
    for (columns::ReadGroup& group : groups) {
      for (columns::PlannedItem& item : group.items) {
        if (item.index < break_at.size() && break_at[item.index]) {
          item.starts_column = true;
        }
      }
    }
  }
  std::stable_sort(groups.begin(), groups.end(),
                   [](const columns::ReadGroup& a, const columns::ReadGroup& b) {
                     return a.anchor < b.anchor;
                   });

  bool emitted = false;
  bool prev_from_table = false;
  for (const columns::ReadGroup& group : groups) {
    bool first_in_group = true;
    for (const columns::PlannedItem& item : group.items) {
      if (item.index >= pending.size()) {
        continue;
      }
      if (item.starts_column ||
          (first_in_group && emitted &&
           (group.from_table || prev_from_table))) {
        BreakLineAtColumnBoundary();
      }
      first_in_group = false;
      const PendingTextObject& object = pending[item.index];
      ProcessTextObject(object.text_obj, object.form_matrix, object.holder,
                        object.pos);
      emitted = true;
    }
    prev_from_table = group.from_table;
  }
  for (const auto& obj : text_objects_) {
    ProcessTextObject(obj);
  }
  text_objects_.clear();
  CloseTempLine();
  return true;
}

void CPDF_TextPage::FinishCellLine() {
  CloseTempLine();
  if (text_buf_.GetSize() && text_buf_.AsStringView().Back() != L'\n') {
    AppendGeneratedCharacter(L'\r', CFX_Matrix(), /*use_temp_buffer=*/false);
    AppendGeneratedCharacter(L'\n', CFX_Matrix(), /*use_temp_buffer=*/false);
  }
}

void CPDF_TextPage::BreakLineAtColumnBoundary() {
  for (const auto& obj : text_objects_) {
    ProcessTextObject(obj);
  }
  text_objects_.clear();
  FinishCellLine();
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

namespace {

// Word/PowerPoint paints a text label as a tiny color image plus a large
// 1-bit soft mask that is the glyph bitmap.
bool ImageIsRasterizedText(const CPDF_Image* image) {
  if (!image || image->GetPixelWidth() > 8 || image->GetPixelHeight() > 8) {
    return false;
  }
  const CPDF_Dictionary* dict = image->GetDict().Get();
  const CPDF_Stream* mask = dict ? dict->GetStreamFor("SMask").Get() : nullptr;
  const CPDF_Dictionary* mask_dict = mask ? mask->GetDict().Get() : nullptr;
  if (!mask_dict) {
    return false;
  }
  const int width = mask_dict->GetIntegerFor("Width");
  const int height = mask_dict->GetIntegerFor("Height");
  return width >= 32 && height >= 16;
}

bool ImageIsDiagram(const CPDF_Image* image, const CFX_FloatRect& box,
                    float page_width, float page_height) {
  if (!image || ImageIsRasterizedText(image)) {
    return false;
  }
  if (image->GetPixelWidth() < 64 || image->GetPixelHeight() < 64) {
    return false;
  }
  const float width = box.Width();
  const float height = box.Height();
  const float shorter = std::min(width, height);
  const float longer = std::max(width, height);
  if (shorter < 40.0f || longer > shorter * 2.5f) {
    return false;
  }
  if (page_width > 0.0f && page_height > 0.0f &&
      width > page_width * 0.85f && height > page_height * 0.85f) {
    return false;
  }
  return true;
}

void VisitGraphicLabels(const CPDF_PageObjectHolder* holder,
                        const CFX_Matrix& matrix,
                        float page_width,
                        float page_height,
                        bool* saw_image,
                        std::vector<CFX_FloatRect>* labels) {
  if (!holder) {
    return;
  }
  for (auto it = holder->begin(); it != holder->end(); ++it) {
    const CPDF_PageObject* object = it->get();
    if (!object->IsActive()) {
      continue;
    }
    if (object->IsForm()) {
      const CPDF_FormObject* form = object->AsForm();
      VisitGraphicLabels(form->form(), form->form_matrix() * matrix, page_width,
                         page_height, saw_image, labels);
      continue;
    }
    if (!object->IsImage()) {
      continue;
    }
    *saw_image = true;
    CFX_FloatRect box = matrix.TransformRect(object->GetRect());
    box.Normalize();
    const CPDF_Image* image = object->AsImage()->GetImage().Get();
    if (ImageIsRasterizedText(image) ||
        ImageIsDiagram(image, box, page_width, page_height)) {
      labels->push_back(box);
    }
  }
}

bool PageHasNativeProse(const std::deque<CPDF_TextPage::CharInfo>& chars) {
  for (const CPDF_TextPage::CharInfo& info : chars) {
    if (info.char_type() == CPDF_TextPage::CharType::kGenerated) {
      continue;
    }
    const wchar_t ch = info.unicode();
    if (ch == 0 || ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n') {
      continue;
    }
    return true;
  }
  return false;
}

}  // namespace

void CPDF_TextPage::CollectGraphicLabels() {
  graphic_label_bounds_.clear();
  bool saw_image = false;
  const float page_width = page_ ? page_->GetPageWidth() : 0.0f;
  const float page_height = page_ ? page_->GetPageHeight() : 0.0f;
  VisitGraphicLabels(page_, CFX_Matrix(), page_width, page_height, &saw_image,
                     &graphic_label_bounds_);
  if (PageHasNativeProse(char_list_)) {
    text_layer_kind_ = TextLayerKind::kHasNativeText;
  } else if (saw_image) {
    text_layer_kind_ = TextLayerKind::kImageOnly;
  } else {
    text_layer_kind_ = TextLayerKind::kEmpty;
  }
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
    const CFX_Matrix& line_display_matrix,
    cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions* anchor_options) {
  const pdfium::span<const wchar_t> text = temp_text_buf_.GetWideSpan();
  if (temp_char_list_.size() != text.size() || temp_char_list_.size() <= 1) {
    return;
  }
#if PDFIUM_ARABIC_DIACRITIC_TRACE
  // Stream-order code points of this temp line, for matching SPACE_TRACE rows.
  fprintf(stdout, "[SPACE_TRACE] line");
  for (wchar_t trace_ch : text) {
    fprintf(stdout, " %04X", static_cast<unsigned>(trace_ch & 0xFFFF));
  }
  fprintf(stdout, "\n");
  fflush(stdout);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE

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

  // 2. Sort along the line's baseline axis in `line_display_matrix` space.
  // For standard horizontal lines `line_display_matrix` equals `display_matrix_`
  // unchanged; for 90-CW / 90-CCW rotated lines it maps the baseline onto +X
  // so rotated glyphs are ordered along their reading axis rather than by
  // glyph ascender height (LEG-015 / LEG-023).
  std::vector<float> sort_x(temp_char_list_.size());
  std::vector<CFX_FloatRect> disp_boxes(temp_char_list_.size());
  for (size_t idx : glyph_indices) {
    const CFX_FloatRect& raw_box = temp_char_list_[idx].char_box();
    if (!raw_box.IsEmpty()) {
      disp_boxes[idx] = line_display_matrix.TransformRect(raw_box);
      sort_x[idx] = (disp_boxes[idx].left + disp_boxes[idx].right) * 0.5f;
    } else {
      sort_x[idx] =
          line_display_matrix.Transform(temp_char_list_[idx].origin()).x;
    }
  }
  // LEG-052: pdf29's raised noon and reh are painted a few points above the
  // baseline and their origin sits just to the right of the letter they
  // belong on the left of (نسختين, استرشادي). The ink box is only the
  // overshoot, so a plain center sort swaps the pair. Step that one glyph
  // to the left of its nearest baseline neighbor.
  {
    const float vscale = DisplayAxisScale(line_display_matrix, 0.0f, 1.0f);
    const float hscale = DisplayAxisScale(line_display_matrix, 1.0f, 0.0f);
    const float min_dy = kIsolatedDriftMin * vscale;
    const float max_dy = kIsolatedDriftMax * vscale;
    const float max_step = 8.0f * hscale;
    for (size_t idx : glyph_indices) {
      if (!cpdf_textpage_arabic_char::ArabicChar(text[idx])
               .IsArabicWordLetter()) {
        continue;
      }
      const CPDF_TextObject* text_object = temp_char_list_[idx].text_object();
      if (!text_object || text_object->CountChars() != 1 ||
          std::find(isolated_drift_glyphs_.begin(),
                    isolated_drift_glyphs_.end(),
                    text_object) == isolated_drift_glyphs_.end()) {
        continue;
      }
      const float y =
          line_display_matrix.Transform(temp_char_list_[idx].origin()).y;
      size_t neighbor = temp_char_list_.size();
      float neighbor_dx = max_step;
      for (size_t other : glyph_indices) {
        if (other == idx ||
            !cpdf_textpage_arabic_char::ArabicChar(text[other])
                 .IsArabicWordLetter()) {
          continue;
        }
        const float dx = sort_x[idx] - sort_x[other];
        if (dx <= 0.0f || dx > neighbor_dx) {
          continue;
        }
        neighbor_dx = dx;
        neighbor = other;
      }
      if (neighbor >= temp_char_list_.size()) {
        continue;
      }
      const float neighbor_y =
          line_display_matrix.Transform(temp_char_list_[neighbor].origin()).y;
      const float dy = fabsf(y - neighbor_y);
      if (dy >= min_dy && dy <= max_dy) {
        sort_x[idx] = sort_x[neighbor] - 0.01f;
      }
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
    glyph.y = line_display_matrix.Transform(temp_char_list_[idx].origin()).y;
    glyph.height = disp_boxes[idx].Height();
    glyph.hyphen_join_marker =
        temp_char_list_[idx].char_type() == CharType::kHyphen &&
        text[idx] == 0xfffe;
    if (const CPDF_TextObject* text_object =
            temp_char_list_[idx].text_object()) {
      glyph.font_size = fabsf(line_display_matrix.TransformXDistance(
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
          font_size = fabsf(line_display_matrix.TransformXDistance(
              temp_char_list_[idx].matrix().TransformXDistance(
                  text_object->GetFontSize())));
        }
        // Digit->digit and Lam->Alef pairs stay joined unless a space was in
        // the stream between the two glyphs (LEG-007).
        const bool stream_space =
            stream_space_between(prev_non_mark_stream_idx, idx);
        // LEG-052: the raised glyph's ink box stays at the overshot origin,
        // so the gap to the letter it actually joins looks like a word space.
        bool isolated_drift_pair = false;
        if (!stream_space) {
          const auto single_arabic = [&](size_t index) {
            const CPDF_TextObject* glyph_object =
                temp_char_list_[index].text_object();
            return glyph_object && glyph_object->CountChars() == 1 &&
                   cpdf_textpage_arabic_char::ArabicChar(text[index])
                       .IsArabicWordLetter();
          };
          const bool remembered_drift =
              (single_arabic(idx) &&
               std::find(isolated_drift_glyphs_.begin(),
                         isolated_drift_glyphs_.end(),
                         temp_char_list_[idx].text_object()) !=
                   isolated_drift_glyphs_.end()) ||
              (single_arabic(prev_non_mark_stream_idx) &&
               std::find(isolated_drift_glyphs_.begin(),
                         isolated_drift_glyphs_.end(),
                         temp_char_list_[prev_non_mark_stream_idx]
                             .text_object()) != isolated_drift_glyphs_.end());
          if (remembered_drift) {
            const float y_curr = line_display_matrix
                                     .Transform(temp_char_list_[idx].origin())
                                     .y;
            const float y_prev =
                line_display_matrix
                    .Transform(
                        temp_char_list_[prev_non_mark_stream_idx].origin())
                    .y;
            const float dy = fabsf(y_curr - y_prev);
            const float vscale =
                DisplayAxisScale(line_display_matrix, 0.0f, 1.0f);
            isolated_drift_pair =
                dy >= kIsolatedDriftMin * vscale &&
                dy <= kIsolatedDriftMax * vscale &&
                cpdf_textpage_arabic_char::ArabicChar(prev_non_mark_ch)
                    .IsArabicWordLetter() &&
                cpdf_textpage_arabic_char::ArabicChar(curr_ch)
                    .IsArabicWordLetter();
          }
        }
        const bool insert_space =
            !isolated_drift_pair &&
            cpdf_textpage_bidi_order::ShouldInsertVisualGapSpaceForPair(
                prev_non_mark_ch, curr_ch, gap, line_height, font_size,
                stream_space);
#if PDFIUM_ARABIC_DIACRITIC_TRACE
        if (stream_space || insert_space) {
          fprintf(stdout,
                  "[SPACE_TRACE] resort prev=U+%04X curr=U+%04X gap=%.3f "
                  "line_height=%.3f font_size=%.3f gap_em=%.3f "
                  "stream_space=%d insert=%d\n",
                  static_cast<unsigned>(prev_non_mark_ch & 0xFFFF),
                  static_cast<unsigned>(curr_ch & 0xFFFF), gap, line_height,
                  font_size, font_size > 0.0f ? gap / font_size : -1.0f,
                  stream_space ? 1 : 0, insert_space ? 1 : 0);
          fflush(stdout);
        }
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
        if (insert_space) {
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

void CPDF_TextPage::CaptureTrailingOrphanMark(
    const CFX_Matrix& line_display_matrix) {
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
        line_display_matrix.Transform(last_info.origin()).y,
    };
  }
  temp_char_list_.pop_back();
  temp_text_buf_.Delete(temp_text_buf_.GetLength() - 1, 1);
}

void CPDF_TextPage::EmitTempLineByBidiOrder() {
  const size_t char_line_start = char_list_.size();
  const size_t text_line_start = text_buf_.GetLength();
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
  // LEG-002: Strip spurious stream or synthetic visual-gap spaces before
  // trailing punctuation (`.`, `،`, `:`) on the logical line just emitted,
  // preserving opening brackets and label/leader patterns while keeping
  // `char_list_` and `text_buf_` strictly 1:1 (LEG-022).
  cpdf_textpage_bidi_order::StripSpuriousSpaceBeforeTrailingPunctuation(
      char_list_, text_buf_, char_line_start, text_line_start);
  cpdf_textpage_bidi_order::ApplyExtractedLineNormalization(
      char_list_, text_buf_, char_line_start, text_line_start);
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
  // LEG-015 / LEG-023: Project rotated/vertical lines onto their baseline axis
  // so visual sorting, gap spacing, diacritic anchoring, and Lam-Alef checks
  // operate along the text's reading axis. Horizontal lines receive
  // `display_matrix_` unchanged.
  bool line_is_rotated = false;
  const CFX_Matrix line_display_matrix =
      cpdf_textpage_bidi_order::ResolveLineDisplayMatrix(
          temp_char_list_, 0, temp_char_list_.size(), display_matrix_,
          &line_is_rotated);
  SortTempLineByVisualX(line_display_matrix, &anchor_options);
  CollapseConsecutiveTempSpaces(&anchor_options);
#if PDFIUM_ARABIC_DIACRITIC_TRACE
  fprintf(stdout, "[DIACRITIC_ANCHOR] CloseTempLine: pre-anchor len=%zu\n",
          temp_text_buf_.GetLength());
  fflush(stdout);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
  cpdf_textpage_diacritic_anchor::AnchorDiacriticsOnLine(
      temp_char_list_, temp_text_buf_, line_display_matrix, anchor_options);
  // LEG-023: rejoin a word the PDF wrapped across two rows. It runs after the
  // visual sort and diacritic anchoring (so marks travel with their bases) and
  // before the ligature normalizers and the carry-out; it only fires for an
  // orphan consonant on a different row than the word fragment, and it keeps
  // temp_char_list_ and temp_text_buf_ 1:1 (LEG-022). Skip on rotated lines
  // where page-space `origin().y` advances along the baseline rather than
  // across rows.
  if (!line_is_rotated) {
    cpdf_textpage_diacritic_anchor::NormalizeRtlWrapWordFragmentOnLine(
        temp_char_list_, temp_text_buf_);
  }
  cpdf_textpage_diacritic_anchor::NormalizeLamAlefHamzaVisualOrderOnLine(
      temp_char_list_, temp_text_buf_, line_display_matrix);
  cpdf_textpage_diacritic_anchor::NormalizeLamPlainAlefLigatureOrderOnLine(
      temp_char_list_, temp_text_buf_, line_display_matrix);
  // LEG-051: other tied Arabic ligatures (لم، تر، ين، …) after lam-alef.
  cpdf_textpage_diacritic_anchor::NormalizeTiedArabicDigraphOrderOnLine(
      temp_char_list_, temp_text_buf_, line_display_matrix);
  // ── RC-2 carry-out ────────────────────────────────────────────────────────
  // A combining mark at the last position was not bound (its base is on the
  // next MuPDF line object). Save it and strip it from this line's output.
  CaptureTrailingOrphanMark(line_display_matrix);
  // LEG-023: ReorderNumericClustersOnLine is intentionally NOT run here. The
  // line was already ordered by SortTempLineByVisualX above, and
  // EmitTempLineByBidiOrder owns RTL digit/date ordering (atomic digit
  // clusters, BuildBidiProbe segmentation). Re-sorting digit runs by X after
  // the visual sort double-processes them: "15 000" became "00015" and its
  // inter-digit-space removal glued thousands groups ("250 000" -> "250000").
  // Date order is fixed where the segmentation happens (BuildBidiProbe).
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
  // LEG-020: IsSameAsPreTextObject() only looks inside one holder. A Form
  // XObject drawn again over itself is a different holder, and its glyphs
  // doubled ("BBaannkk") once the text was longer than the 7-glyph window of
  // the per-glyph duplicate check.
  if (IsRepeatedFormPlacement(new_obj)) {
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
  // LEG-052: a one-glyph Arabic letter shifted a few points off its word
  // (pdf29 noon +3.36, reh +5.76) loses the Y-queue here, because the next
  // object can be the space beside it, or the queue tail can be a bullet
  // while the real neighbor sits further back in the queue. Keep that glyph
  // with the neighbor. A multi-character object and a full row (about an em,
  // past kIsolatedDriftMax) still flush, so 1part1 pages 68-69 stay apart.
  bool isolated_arabic_drift = false;
  if (fabs(this_pos.y - prev_pos.y) > threshold * 2) {
    const float vscale = DisplayAxisScale(display_matrix_, 0.0f, 1.0f);
    const float hscale = DisplayAxisScale(display_matrix_, 1.0f, 0.0f);
    const float min_dy = kIsolatedDriftMin * vscale;
    const float max_dy = kIsolatedDriftMax * vscale;
    const float font_display = fabsf(pTextObj->GetFontSize()) * hscale;
    const float max_dx = std::max(font_display * 1.5f, 12.0f * hscale);
    const bool incoming_single = ObjectIsSingleArabicWordLetter(pTextObj);
    const bool incoming_joins = ObjectIsSpaceOrArabicLetter(pTextObj);
    if (incoming_joins) {
      for (const TransformedTextObject& queued : text_objects_) {
        const bool queued_single =
            ObjectIsSingleArabicWordLetter(queued.text_obj_);
        const bool queued_letter = ObjectHasArabicWordLetter(queued.text_obj_);
        if (!((incoming_single && queued_letter) ||
              (queued_single && incoming_joins))) {
          continue;
        }
        const CFX_PointF queued_pos = display_matrix_.Transform(
            queued.form_matrix_.Transform(queued.text_obj_->GetPos()));
        const float dx = fabsf(this_pos.x - queued_pos.x);
        const float dy = fabsf(this_pos.y - queued_pos.y);
        // dx == 0 is the next row's glyph sitting on the same margin
        // (1part1 pages 68-69, leading about 3-6pt). A drifted letter is
        // beside its neighbor, not directly above it.
        if (dx >= 0.75f && dx <= max_dx && dy >= min_dy && dy <= max_dy) {
          isolated_arabic_drift = true;
          const auto remember = [this](const CPDF_TextObject* obj) {
            if (!ObjectIsSingleArabicWordLetter(obj)) {
              return;
            }
            if (std::find(isolated_drift_glyphs_.begin(),
                          isolated_drift_glyphs_.end(),
                          obj) == isolated_drift_glyphs_.end()) {
              isolated_drift_glyphs_.push_back(obj);
            }
          };
          remember(pTextObj);
          remember(queued.text_obj_);
          break;
        }
      }
    }
  }
  if (fabs(this_pos.y - prev_pos.y) > threshold * 2 && !isolated_arabic_drift) {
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
    const CPDF_TextObject* pTextObj,
    const CFX_Matrix& form_matrix) {
  const CPDF_ContentMarks* pMarks = pTextObj->GetContentMarks();
  const size_t nContentMarks = pMarks->CountItems();
  if (nContentMarks == 0) {
    return MarkedContentState::kPass;
  }

  const OutermostActualText outermost = FindOutermostActualText(*pTextObj);
  if (!outermost.item) {
    return MarkedContentState::kPass;
  }
  const WideString& actual_text = outermost.text;

  // LEG-020: Only deduplicate consecutive text objects inside the SAME
  // marked-content placement; repeated Form XObject draws with a different
  // `form_matrix` may share an indirect /Properties dict and must not be
  // dropped as duplicates.
  // LEG-044: one /ActualText replacement for the sequence. A later glyph
  // still inside that mark (nested /ReversedChars, or the next Tj of the
  // same span) must not emit the replacement again or the raw glyphs.
  // Sibling spans that repeat a multi-character replacement on each glyph
  // clone the dict, so the mark item differs; skip those by the string.
  const bool same_form_placement =
      prev_matrix_.a == form_matrix.a && prev_matrix_.b == form_matrix.b &&
      prev_matrix_.c == form_matrix.c && prev_matrix_.d == form_matrix.d &&
      prev_matrix_.e == form_matrix.e && prev_matrix_.f == form_matrix.f;
  if (prev_text_obj_ && same_form_placement) {
    const CPDF_ContentMarks* pPrevMarks = prev_text_obj_->GetContentMarks();
    if (pPrevMarks->ContainsItem(outermost.item)) {
      return MarkedContentState::kDone;
    }
    const OutermostActualText prev_outermost =
        FindOutermostActualText(*prev_text_obj_);
    if (prev_outermost.dict && prev_outermost.dict == outermost.dict) {
      return MarkedContentState::kDone;
    }
    if (actual_text.GetLength() > 1 &&
        actual_text.GetLength() > pTextObj->CountChars() &&
        prev_outermost.text == actual_text) {
      return MarkedContentState::kDone;
    }
  }

  if (actual_text.IsEmpty()) {
    return MarkedContentState::kPass;
  }

  bool bExist = false;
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
  const WideString actual_text = GetActualTextFromContentMarks(*pTextObj);
  if (actual_text.IsEmpty()) {
    return;
  }

  std::vector<wchar_t> chars;
  chars.reserve(actual_text.GetLength());
  for (size_t k = 0; k < actual_text.GetLength(); ++k) {
    wchar_t wChar = actual_text[k];
    if (wChar <= 0x80 && !isprint(wChar)) {
      wChar = 0x20;
    }
    if (wChar >= 0xFFFD) {
      continue;
    }
    chars.push_back(wChar);
  }
  if (chars.empty()) {
    return;
  }

  // Group UTF-16 surrogate pairs (LEG-018), emoji variation selectors, and
  // combining diacritics with their preceding base character so every cluster
  // shares one visual X box and stays atomic through SortTempLineByVisualX and
  // AppendIndexAwareRtlEmitOrder (LEG-017, LEG-018).
  struct ActualTextCluster {
    size_t start;
    size_t count;
  };
  auto is_high_surrogate = [](wchar_t ch) {
    return ch >= 0xD800 && ch <= 0xDBFF;
  };
  auto is_low_surrogate = [](wchar_t ch) {
    return ch >= 0xDC00 && ch <= 0xDFFF;
  };
  auto is_emoji_vs = [](wchar_t ch) { return ch == 0xFE0E || ch == 0xFE0F; };
  std::vector<ActualTextCluster> clusters;
  std::vector<wchar_t> leaders;
  clusters.reserve(chars.size());
  leaders.reserve(chars.size());
  for (size_t i = 0; i < chars.size();) {
    const size_t start = i;
    ++i;
    if (is_high_surrogate(chars[start]) && i < chars.size() &&
        is_low_surrogate(chars[i])) {
      ++i;
    }
    if (!cpdf_textpage_diacritic_anchor::IsCombiningDiacritic(chars[start])) {
      while (i < chars.size() &&
             (cpdf_textpage_diacritic_anchor::IsCombiningDiacritic(chars[i]) ||
              is_emoji_vs(chars[i]))) {
        ++i;
      }
    }
    clusters.push_back({start, i - start});
    leaders.push_back(chars[start]);
  }

  // LEG-044: /ActualText is logical Unicode. Placing clusters in visual order
  // and letting CFX_BidiString reverse RTL-majority lines swapped bilingual
  // segments. Keep logical X order; BuildLineEmitPlan emits the line in place.
  // Surrogate pairs and diacritics still share a cluster box (LEG-017/018).
  const bool has_strong_rtl = HasStrongRtlChar(leaders);
  if (has_strong_rtl) {
    rtl_context_on_page_ = true;
  }
  const size_t cluster_count = clusters.size();

  const CFX_Matrix matrix = pTextObj->GetTextMatrix() * obj.form_matrix_;
  CFX_FloatRect full_rect =
      obj.form_matrix_.TransformRect(pTextObj->GetRect());
  const CFX_PointF origin = obj.form_matrix_.Transform(pTextObj->GetPos());
  if (fabsf(full_rect.top - full_rect.bottom) < kSizeEpsilon) {
    const float fallback_height =
        std::max(fabsf(matrix.TransformDistance(pTextObj->GetFontSize())),
                 1.0f);
    full_rect.top = full_rect.bottom + fallback_height;
  }
  const float slot_width = full_rect.Width() / cluster_count;
  CFX_FloatRect base_rect(full_rect);
  base_rect.right = base_rect.left + slot_width;

  // A one-cluster /ActualText is the logical character of a glyph that already
  // sits at its visual position (per-glyph Span inside /ReversedChars,
  // LEG-022). Keep that glyph's char code so the RTL emit restores logical
  // order. A multi-cluster /ActualText is a logical string laid out left to
  // right; it stays kInvalidCharCode so the emit does not reverse it (LEG-044).
  uint32_t single_glyph_code = CPDF_Font::kInvalidCharCode;
  if (cluster_count == 1 && pTextObj->CountItems() > 0) {
    const uint32_t glyph_code = pTextObj->GetItemInfo(0).char_code_;
    single_glyph_code = glyph_code != CPDF_Font::kInvalidCharCode
                            ? glyph_code
                            : static_cast<uint32_t>(chars[clusters[0].start]);
  }

  for (size_t c = 0; c < cluster_count; ++c) {
    CFX_FloatRect char_box(base_rect);
    char_box.Translate(static_cast<float>(c) * slot_width, 0);
    const CFX_PointF char_origin(char_box.left, origin.y);
    const ActualTextCluster& cluster = clusters[c];
    const uint32_t char_code = cluster_count == 1
                                   ? single_glyph_code
                                   : CPDF_Font::kInvalidCharCode;
    for (size_t j = 0; j < cluster.count; ++j) {
      const wchar_t wChar = chars[cluster.start + j];
      CharInfo info(CharType::kPiece, char_code, wChar, char_origin, char_box,
                    matrix, pTextObj);
      // /ActualText brackets are already logical Unicode; prevent
      // AddCharInfoByRLDirection from mirroring them again (LEG-009).
      if (has_strong_rtl) {
        info.set_pre_mirrored(true);
      }
      temp_text_buf_.AppendChar(wChar);
      temp_char_list_.push_back(std::move(info));
    }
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
  const CFX_Matrix line_display_matrix =
      cpdf_textpage_bidi_order::ResolveLineDisplayMatrix(
          temp_char_list_, iCharListStartAppend, temp_char_list_.size(),
          display_matrix_);
  cpdf_textpage_bidi_order::FixMirroredTextSegmentOrder(
      temp_char_list_, temp_text_buf_, iCharListStartAppend,
      temp_char_list_.size(), line_display_matrix,
      rtl_ || rtl_context_on_page_);
}

cpdf_textpage_columns::GlyphDisplaySpanX GlyphDisplaySpan(CPDF_TextObject* text_object,
                                   const CPDF_TextObject::Item& item,
                                   const CFX_Matrix& matrix,
                                   const CFX_Matrix& display_matrix) {
  RetainPtr<CPDF_Font> const font = text_object->GetFont();
  const FX_RECT rect = font->GetCharBBox(item.char_code_);
  const float font_size = text_object->GetFontSize() / 1000.0f;
  CFX_FloatRect char_box(rect.left * font_size + item.origin_.x,
                         rect.bottom * font_size + item.origin_.y,
                         rect.right * font_size + item.origin_.x,
                         rect.top * font_size + item.origin_.y);
  if (fabsf(char_box.top - char_box.bottom) < kSizeEpsilon) {
    char_box.top = char_box.bottom + font_size;
  }
  if (fabsf(char_box.right - char_box.left) < kSizeEpsilon) {
    char_box.right = char_box.left + text_object->GetCharWidth(item.char_code_);
  }
  char_box = display_matrix.TransformRect(matrix.TransformRect(char_box));
  return {char_box.left, char_box.right,
          fabsf(char_box.top - char_box.bottom)};
}
float GlyphDisplayCenterX(CPDF_TextObject* text_object,
                           const CPDF_TextObject::Item& item,
                           const CFX_Matrix& matrix,
                           const CFX_Matrix& display_matrix) {
  RetainPtr<CPDF_Font> const font = text_object->GetFont();
  const FX_RECT rect = font->GetCharBBox(item.char_code_);
  const float font_size = text_object->GetFontSize() / 1000;
  CFX_FloatRect char_box(rect.left * font_size + item.origin_.x,
                         rect.bottom * font_size + item.origin_.y,
                         rect.right * font_size + item.origin_.x,
                         rect.top * font_size + item.origin_.y);
  if (fabsf(char_box.top - char_box.bottom) < kSizeEpsilon) {
    char_box.top = char_box.bottom + font_size;
  }
  if (fabsf(char_box.right - char_box.left) < kSizeEpsilon) {
    char_box.right = char_box.left + text_object->GetCharWidth(item.char_code_);
  }
  char_box = display_matrix.TransformRect(matrix.TransformRect(char_box));
  return (char_box.left + char_box.right) * 0.5f;
}

// Cells of a gutter comb, rightmost cell first. One group of every item when
// the object is not a comb.
std::vector<std::vector<size_t>> CombEmissionGroups(
    CPDF_TextObject* text_object,
    const CFX_Matrix& matrix,
    const CFX_Matrix& display_matrix) {
  const size_t n_items = text_object->CountItems();
  std::vector<size_t> all(n_items);
  std::iota(all.begin(), all.end(), 0);
  if (n_items == 0) {
    return {};
  }
  const size_t kNotChar = n_items;
  std::vector<float> centers;
  std::vector<cpdf_textpage_columns::GlyphDisplaySpanX> spans;
  std::vector<size_t> char_of_item(n_items, kNotChar);

  centers.reserve(n_items);
  spans.reserve(n_items);
  for (size_t i = 0; i < n_items; ++i) {
    const CPDF_TextObject::Item item = text_object->GetItemInfo(i);
    if (item.char_code_ == static_cast<uint32_t>(-1)) {
      continue;
    }
    char_of_item[i] = centers.size();
    centers.push_back(
        GlyphDisplayCenterX(text_object, item, matrix, display_matrix));
    spans.push_back(GlyphDisplaySpan(text_object, item, matrix, display_matrix));
  }
  const std::vector<size_t> starts =
      CombCellSpanStarts(spans);
  if (starts.size() < 2) {
    return {std::move(all)};
  }
  std::vector<size_t> visual(centers.size());
  std::iota(visual.begin(), visual.end(), 0);
  std::sort(visual.begin(), visual.end(), [&centers](size_t a, size_t b) {
    return centers[a] < centers[b];
  });
  std::vector<bool> is_start(centers.size(), false);
  for (size_t start : starts) {
    if (start < is_start.size()) {
      is_start[start] = true;
    }
  }
  std::vector<int> cell_of(centers.size(), 0);
  int cell = 0;
  for (size_t place = 0; place < visual.size(); ++place) {
    if (place > 0 && is_start[visual[place]]) {
      ++cell;
    }
    cell_of[visual[place]] = cell;
  }
  const int n_cells = cell + 1;
  std::vector<std::vector<size_t>> left_to_right(n_cells);
  int previous = -1;
  for (size_t i = 0; i < n_items; ++i) {
    if (char_of_item[i] == kNotChar) {
      int next = -1;
      for (size_t j = i + 1; j < n_items; ++j) {
        if (char_of_item[j] != kNotChar) {
          next = cell_of[char_of_item[j]];
          break;
        }
      }
      if (previous >= 0 && next == previous) {
        left_to_right[previous].push_back(i);
      }
      continue;
    }
    const int current = cell_of[char_of_item[i]];
    left_to_right[current].push_back(i);
    previous = current;
  }
  std::vector<std::vector<size_t>> right_to_left;
  for (int index = n_cells - 1; index >= 0; --index) {
    if (!left_to_right[index].empty()) {
      right_to_left.push_back(std::move(left_to_right[index]));
    }
  }
  if (right_to_left.size() < 2) {
    return {std::move(all)};
  }
  return right_to_left;
}

void CPDF_TextPage::ProcessTextObject(const TransformedTextObject& obj) {
  CPDF_TextObject* const pTextObj = obj.text_obj_;
  if (fabs(pTextObj->GetRect().Width()) < kSizeEpsilon) {
    return;
  }

  const CFX_Matrix form_matrix = obj.form_matrix_;
  const MarkedContentState ePreMKC = PreMarkedContent(pTextObj, form_matrix);
  if (ePreMKC == MarkedContentState::kDone) {
    prev_text_obj_ = pTextObj;
    prev_matrix_ = form_matrix;
    return;
  }

  // LEG-020: Maintain `curline_rect_` in page space so repeated Form XObject
  // placements compare and union page-space bounds consistently.
  const CFX_FloatRect obj_page_rect =
      form_matrix.TransformRect(pTextObj->GetRect());
  if (prev_text_obj_) {
    GenerateCharacter type = ProcessInsertObject(pTextObj, form_matrix);
    if (type == GenerateCharacter::kLineBreak) {
      curline_rect_ = obj_page_rect;
    } else {
      curline_rect_.Union(obj_page_rect);
    }

    if (!ProcessGenerateCharacter(type, pTextObj, form_matrix)) {
      return;
    }
  } else {
    curline_rect_ = obj_page_rect;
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
  std::vector<std::vector<size_t>> cells =
      CombEmissionGroups(pTextObj, matrix, display_matrix_);
  if (cells.empty()) {
    cells.push_back({});
  }
  const bool split_cells = cells.size() > 1;
  for (size_t cell = 0; cell < cells.size(); ++cell) {
    if (split_cells && cell > 0) {
      FinishCellLine();
    }
    const size_t iBufStartAppend = temp_text_buf_.GetLength();
    const size_t iCharListStartAppend = temp_char_list_.size();

    ProcessTextObjectItems(pTextObj, form_matrix, matrix, cells[cell]);
    for (size_t i = iCharListStartAppend; i < temp_char_list_.size(); ++i) {
      FX_BIDICLASS bidi_class =
          pdfium::unicode::GetBidiClass(temp_char_list_[i].unicode());
      if (bidi_class == FX_BIDICLASS::kAL || bidi_class == FX_BIDICLASS::kR) {
        rtl_context_on_page_ = true;
        break;
      }
    }
    bool split_from_prev_object = false;
    if (iCharListStartAppend > 0 &&
        iCharListStartAppend <= temp_text_buf_.GetLength()) {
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

bool CPDF_TextPage::ShouldSuppressArabicLineBreak(
    wchar_t curChar,
    const CPDF_TextObject* pObj,
    const CFX_Matrix& form_matrix,
    const CFX_PointF& pos,
    const CFX_PointF& incoming_display_origin,
    const CharInfo* last_temp_char,
    bool table_boundary) {
  const wchar_t last_temp_char_code =
      last_temp_char ? last_temp_char->unicode() : 0;
  return cpdf_textpage_diacritic_anchor::
      ShouldSuppressLineBreakForArabicLineBreak(
          cpdf_textpage_diacritic_anchor::ArabicLayoutContext(
              curChar, pObj, prev_text_obj_, pos, incoming_display_origin,
              last_temp_char, last_temp_char_code, temp_text_buf_.GetWideSpan(),
              temp_char_list_, display_matrix_, table_boundary, prev_matrix_,
              form_matrix));
}

bool CPDF_TextPage::IsHorizontalBaselineBreak(
    const CPDF_TextObject* pObj,
    const CPDF_TextObject::Item& prev_item,
    size_t prev_item_count,
    const CFX_PointF& pos,
    float last_width,
    float this_width,
    const CFX_Matrix& prev_reverse,
    const CFX_Matrix& form_matrix) const {
  float threshold = std::max(last_width, this_width) / 4;
  if (last_width < this_width) {
    threshold = prev_reverse.TransformDistance(threshold);
  }

  // LEG-020: Evaluate object rects and baseline positions in page space via
  // `prev_matrix_` and `form_matrix`. Comparing raw form-local coordinates
  // caused repeated draws of the same Form XObject at different vertical
  // offsets to match their own local band, suppressing the line break and
  // interleaving/doubling their glyphs on one line.
  CFX_FloatRect prev_page_rect =
      prev_matrix_.TransformRect(prev_text_obj_->GetRect());
  const float rect_height = prev_page_rect.Height();
  prev_page_rect.Normalize();
  const bool y_drift = (pos.y > threshold * 2 || pos.y < threshold * -3) &&
                       (fabs(pos.y) >= 1 || fabs(pos.y) > fabs(pos.x));
  if (!(prev_page_rect.IsEmpty() && rect_height > 5) && !y_drift) {
    return false;
  }
  if (prev_item_count <= 1) {
    return true;
  }

  const CPDF_TextObject::Item temp_item = prev_text_obj_->GetItemInfo(0);
  const CFX_Matrix m = prev_text_obj_->GetTextMatrix() * prev_matrix_;
  const bool is_standard_ltr_band =
      prev_item.origin_.x > temp_item.origin_.x && display_matrix_.a > 0.9 &&
      display_matrix_.b < 0.1 && display_matrix_.c < 0.1 &&
      display_matrix_.d < -0.9 && m.b < 0.1 && m.c < 0.1;
  if (!is_standard_ltr_band) {
    return true;
  }

  const CFX_PointF curr_page_pos = form_matrix.Transform(pObj->GetPos());
  const CFX_FloatRect prev_band(0, prev_page_rect.bottom, 1000,
                                prev_page_rect.top);
  if (prev_band.Contains(curr_page_pos)) {
    return false;
  }
  CFX_FloatRect curr_page_rect = form_matrix.TransformRect(pObj->GetRect());
  curr_page_rect.Normalize();
  const CFX_PointF prev_page_pos =
      prev_matrix_.Transform(prev_text_obj_->GetPos());
  const CFX_FloatRect curr_band(0, curr_page_rect.bottom, 1000,
                                curr_page_rect.top);
  return !curr_band.Contains(prev_page_pos);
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
  // LEG-020: Transform both bounding rects into page space via their
  // respective form matrices so EndHorizontalLine, EndVerticalLine, and
  // TableBoundaryBetween see actual page placement for Form XObjects.
  const CFX_FloatRect this_rect = form_matrix.TransformRect(GetRect(pObj));
  const CFX_FloatRect prev_rect =
      prev_matrix_.TransformRect(GetPrevRect(prev_text_obj_));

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
  // LEG-015 / LEG-023: Never merge a rotated text object onto a horizontal
  // line (or vice versa, or opposite +/-90 rotations), since their baselines
  // do not align and a wide horizontal object would poison `curline_rect_` for
  // subsequent vertical/rotated lines.
  auto orientation_bucket = [&](const CFX_Matrix& m) {
    const CFX_Matrix disp = m * display_matrix_;
    if (fabsf(disp.b) <= fabsf(disp.a)) {
      return 0;
    }
    return disp.b > 0.0f ? 1 : -1;
  };
  if (orientation_bucket(prev_matrix) !=
      orientation_bucket(incoming_matrix)) {
    return GenerateCharacter::kLineBreak;
  }

  // LEG-004: both rects are in page space.
  const bool table_boundary = TableBoundaryBetween(prev_rect, this_rect);

  bool should_break_line = false;
  if (WritingMode == TextOrientation::kHorizontal) {
    const bool candidate_break =
        EndHorizontalLine(this_rect, prev_rect) ||
        IsHorizontalBaselineBreak(pObj, PrevItem, nItem, pos, last_width,
                                  this_width, prev_reverse, form_matrix);
    if (candidate_break) {
      if (ShouldSuppressArabicLineBreak(curChar, pObj, form_matrix, pos,
                                        incoming_display_origin, last_temp_char,
                                        table_boundary)) {
#if PDFIUM_ARABIC_DIACRITIC_TRACE
        fprintf(stdout,
                "[DIACRITIC_ANCHOR] ProcessInsertObject: suppressed line break "
                "for Arabic continuation U+%04X\n",
                static_cast<unsigned>(curChar & 0xFFFF));
        fflush(stdout);
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
      } else {
        should_break_line = true;
      }
    }
  } else if (WritingMode == TextOrientation::kVertical) {
    should_break_line = EndVerticalLine(
        this_rect, prev_rect, curline_rect_,
        fabsf(form_matrix.TransformXDistance(pObj->GetFontSize())),
        fabsf(prev_matrix_.TransformXDistance(prev_text_obj_->GetFontSize())));
  }

  if (should_break_line) {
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
  const bool generated_space =
      GenerateSpace(pos, last_pos, this_width, last_width, threshold2);
#if PDFIUM_ARABIC_DIACRITIC_TRACE
  if (generated_space) {
    fprintf(stdout,
            "[SPACE_TRACE] object-gap space prev=U+%04X curr=U+%04X "
            "pos_x=%.3f last_pos=%.3f last_width=%.3f this_width=%.3f "
            "threshold2=%.4f\n",
            static_cast<unsigned>(preChar & 0xFFFF),
            static_cast<unsigned>(curChar & 0xFFFF), pos.x, last_pos,
            last_width, this_width, threshold2);
    fflush(stdout);
  }
#endif  // PDFIUM_ARABIC_DIACRITIC_TRACE
  return generated_space ? GenerateCharacter::kSpace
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

void CPDF_TextPage::MergeOmittedGlyphIntoPrevious(
    const CFX_FloatRect& char_box,
    float display_font_size) {
  if (temp_char_list_.empty()) {
    return;
  }
  // LEG-030: a generated space separates the omitted fragment from the glyph it
  // continues when the fragment sits in its own text object (kashida runs,
  // empty-ToUnicode cluster parts). Drop it when the fragment touches that
  // glyph, so the word stays whole and later spacing passes see no boundary.
  // A fragment is narrower than 0.3 em, like the LEG-016 kashida filter; a
  // wider omitted glyph is a real letter that starts the next word.
  constexpr float kContiguousGapEm = 0.15f;
  constexpr float kMaxFragmentWidthEm = 0.3f;  if (temp_char_list_.back().char_type() == CharType::kGenerated) {
    const size_t count = temp_char_list_.size();
    if (count < 2 || temp_text_buf_.GetLength() != count ||
        temp_text_buf_.AsStringView().Back() != L' ') {
      return;
    }
    const CharInfo& prev_glyph = temp_char_list_[count - 2];
    if (prev_glyph.char_type() == CharType::kGenerated) {
      return;
    }
    // Only a fragment that continues an Arabic word qualifies; after a quote
    // or other punctuation the space is a real boundary.
    const FX_BIDICLASS prev_class =
        pdfium::unicode::GetBidiClass(prev_glyph.unicode());
    if (prev_class != FX_BIDICLASS::kAL && prev_class != FX_BIDICLASS::kR) {
      return;
    }
    const CFX_FloatRect& prev_box = prev_glyph.char_box();
    const float gap = std::max({char_box.left - prev_box.right,
                                prev_box.left - char_box.right, 0.0f});
    if (display_font_size <= 0.0f ||
        gap > kContiguousGapEm * display_font_size ||
        char_box.Width() >= kMaxFragmentWidthEm * display_font_size) {
      return;
    }
    temp_text_buf_.Delete(temp_text_buf_.GetLength() - 1, 1);
    temp_char_list_.pop_back();
  }
  CFX_FloatRect box = temp_char_list_.back().char_box();
  box.Union(char_box);
  temp_char_list_.back().set_char_box(box);
}

void CPDF_TextPage::ProcessTextObjectItems(
    CPDF_TextObject* text_object,
    const CFX_Matrix& form_matrix,
    const CFX_Matrix& matrix,
    const std::vector<size_t>& item_indexes) {
  const float base_space = CalculateBaseSpace(text_object, matrix) +
                           CalculateBaseSpaceAdjustment(text_object, matrix);
  RetainPtr<CPDF_Font> const font = text_object->GetFont();

  float spacing = 0;
  const size_t nItems = text_object->CountItems();
  for (size_t pos = 0; pos < item_indexes.size(); ++pos) {
    const size_t i = item_indexes[pos];
    if (i >= nItems) {
      continue;
    }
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
    const float display_font_size =
        fabsf(matrix.TransformXDistance(text_object->GetFontSize()));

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
        // A kashida fragment is an intentional omit, not a decode failure.
        if (!font_decoder_->IsKashidaDrop(font.Get(), item.char_code_,
                                          tounicode_char)) {
          ++dropped_glyph_count_;
        }
        MergeOmittedGlyphIntoPrevious(char_box, display_font_size);
        continue;
      }
      if (chosen != unicode) {
        unicode = std::move(chosen);
      }
      chosen_char = unicode[0];
    }

    if (unicode.IsEmpty() && item.char_code_ &&
        font->HasExplicitlyEmptyUnicode(item.char_code_)) {
      // LEG-016: /ToUnicode lists this code with an empty destination, so the
      // glyph continues a cluster whose text sits on an earlier glyph. It is
      // not an unmapped glyph: skip it instead of emitting a Tier-4
      // placeholder, and extend the previous box across its advance.
      MergeOmittedGlyphIntoPrevious(char_box, display_font_size);
      continue;
    }

    if (unicode.IsEmpty() && item.char_code_ && font_decoder_) {
      pdfium_font_decoder::DecodeResult decoded = font_decoder_->Decode(
          font.Get(), item.char_code_, char_box, char_origin);
      if (!decoded.text.IsEmpty()) {
        // LEG-037: Tier-4 keeps `[UNRESOLVED:obj=…]` on DecodeResult for OCR
        // scheduling. That token is not prose, so it is not written into the
        // line. The advance is kept so the next glyph does not close up.
        if (decoded.tier == pdfium_font_decoder::DecodeTier::kOcrPlaceholder) {
          ++dropped_glyph_count_;
          MergeOmittedGlyphIntoPrevious(char_box, display_font_size);
          continue;
        }
        unicode = decoded.text;
        chosen_char = unicode[0];
      }
    }
    if (unicode.IsEmpty() && item.char_code_) {
      unicode += static_cast<wchar_t>(item.char_code_);
      chosen_char = unicode[0];
      char_type = CharType::kNotUnicode;
    }

    // Never inject U+FFFD mid-word (CBUAE justified stretchers and other
    // unresolved placeholders). Omit the glyph and extend the previous box.
    if (unicode.GetLength() == 1 && unicode[0] == 0xfffd) {
      ++dropped_glyph_count_;
      MergeOmittedGlyphIntoPrevious(char_box, display_font_size);
      continue;
    }

    // LEG-030: skip a space glyph that the content stream backs the pen over
    // (`[<space> 259 <glyph>] TJ`): it does not separate words.
    if (char_type == CharType::kNormal && unicode.GetLength() == 1 &&
        unicode[0] == L' ' && !font->IsVertWriting() &&
        IsPhantomSpaceItem(text_object, item_indexes, pos)) {
      continue;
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

bool CPDF_TextPage::IsRepeatedFormPlacement(
    const TransformedTextObject& incoming) const {
  constexpr size_t kLookback = 5;
  constexpr float kMatrixEpsilon = 1e-3f;
  // A real repeat of a word is at least one glyph advance (about 0.2 em) away,
  // so only a placement within a tenth of an em is an overprint. Single glyph
  // objects ("l" next to "l") are never compared: their neighbours are
  // identical objects one advance apart, and the per-glyph check covers them.
  constexpr float kXToleranceEm = 0.1f;
  constexpr float kYToleranceEm = 0.1f;
  constexpr size_t kMinItems = 2;

  const CPDF_TextObject* cur = incoming.text_obj_;
  const size_t item_count = cur->CountItems();
  if (item_count < kMinItems || !cur->GetFont()) {
    return false;
  }
  const CFX_Matrix cur_matrix = cur->GetTextMatrix() * incoming.form_matrix_;
  const CFX_PointF cur_pos = incoming.form_matrix_.Transform(cur->GetPos());
  const float em = cur->GetFontSize() * hypotf(cur_matrix.a, cur_matrix.b);
  if (em <= 0.0f) {
    return false;
  }

  const size_t queued = text_objects_.size();
  for (size_t n = 0; n < kLookback && n < queued; ++n) {
    const TransformedTextObject& prev = text_objects_[queued - 1 - n];
    const CPDF_TextObject* other = prev.text_obj_;
    if (other == cur || other->CountItems() != item_count ||
        other->GetFont() != cur->GetFont() ||
        other->GetFontSize() != cur->GetFontSize()) {
      continue;
    }
    const CFX_Matrix other_matrix =
        other->GetTextMatrix() * prev.form_matrix_;
    if (fabsf(other_matrix.a - cur_matrix.a) > kMatrixEpsilon ||
        fabsf(other_matrix.b - cur_matrix.b) > kMatrixEpsilon ||
        fabsf(other_matrix.c - cur_matrix.c) > kMatrixEpsilon ||
        fabsf(other_matrix.d - cur_matrix.d) > kMatrixEpsilon) {
      continue;
    }
    const CFX_PointF other_pos = prev.form_matrix_.Transform(other->GetPos());
    if (fabsf(other_pos.x - cur_pos.x) > kXToleranceEm * em ||
        fabsf(other_pos.y - cur_pos.y) > kYToleranceEm * em) {
      continue;
    }
    bool same_codes = true;
    for (size_t i = 0; i < item_count && same_codes; ++i) {
      same_codes = other->GetItemInfo(i).char_code_ ==
                   cur->GetItemInfo(i).char_code_;
    }
    if (same_codes) {
      return true;
    }
  }
  return false;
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
