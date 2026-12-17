// Copyright 2016 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Original code copyright 2014 Foxit Software Inc. http://www.foxitsoftware.com

#ifndef CORE_FPDFTEXT_CPDF_TEXTPAGE_H_
#define CORE_FPDFTEXT_CPDF_TEXTPAGE_H_

#include <stdint.h>

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <vector>
#include "core/fpdftext/cpdf_decode_quality.h"
#include "core/fpdftext/cpdf_textpage_columns.h"
#include "core/fpdftext/cpdf_textpage_table_frame.h"

#include "core/fpdfapi/page/cpdf_pageobjectholder.h"
#include "core/fxcrt/data_vector.h"
#include "core/fxcrt/fx_coordinates.h"
#include "core/fxcrt/fx_memory_wrappers.h"
#include "core/fxcrt/unowned_ptr.h"
#include "core/fxcrt/widestring.h"
#include "core/fxcrt/widetext_buffer.h"
#include "core/fpdfapi/page/cpdf_textobject.h"

namespace pdfium_font_decoder {
class CPDF_FontDecoderAdapter;
}

namespace cpdf_textpage_diacritic_anchor {
struct DiacriticAnchorOptions;
}

class CPDF_FormObject;
class CPDF_Page;
class CPDF_TextObject;

struct TextPageCharSegment {
  int index;
  int count;
};

FX_DATA_PARTITION_EXCEPTION(TextPageCharSegment);

class CPDF_TextPage {
 public:
  enum class CharType : uint8_t {
    kNormal,
    kGenerated,
    kNotUnicode,
    kHyphen,
    kPiece,
    kOcrPending,
  };

  class CharInfo {
   public:
    CharInfo();
    CharInfo(CharType char_type,
             uint32_t char_code,
             wchar_t unicode,
             CFX_PointF origin,
             CFX_FloatRect char_box,
             CFX_Matrix matrix,
             CPDF_TextObject* text_object);
    CharInfo(const CharInfo&);
    ~CharInfo();

    CharType char_type() const { return char_type_; }
    void set_char_type(CharType char_type) { char_type_ = char_type; }

    uint32_t char_code() const { return char_code_; }

    wchar_t unicode() const { return unicode_; }
    void set_unicode(wchar_t unicode) { unicode_ = unicode; }

    // True for a bracket whose glyph the font already draws mirrored, so
    // `unicode()` is the logical character and RTL emission must not mirror it
    // again.
    bool pre_mirrored() const { return pre_mirrored_; }
    void set_pre_mirrored(bool pre_mirrored) { pre_mirrored_ = pre_mirrored; }

    const CFX_PointF& origin() const { return origin_; }

    const CFX_FloatRect& char_box() const { return char_box_; }
    void set_char_box(const CFX_FloatRect& char_box) { char_box_ = char_box; }
    const CFX_FloatRect& loose_char_box() const { return loose_char_box_; }

    const CFX_Matrix& matrix() const { return matrix_; }

    const CPDF_TextObject* text_object() const { return text_object_; }
    CPDF_TextObject* text_object() { return text_object_; }

   private:
    CharType char_type_ = CharType::kNormal;
    bool pre_mirrored_ = false;
    wchar_t unicode_ = 0;  // Above `char_code_` to potentially pack tighter.
    uint32_t char_code_ = 0;
    CFX_PointF origin_;
    CFX_FloatRect char_box_;
    CFX_FloatRect loose_char_box_;
    CFX_Matrix matrix_;
    UnownedPtr<CPDF_TextObject> text_object_;
    
  };

  CPDF_TextPage(const CPDF_Page* pPage, bool rtl);
  ~CPDF_TextPage();

  int CharIndexFromTextIndex(int text_index) const;
  int TextIndexFromCharIndex(int char_index) const;
  size_t size() const { return char_list_.size(); }
  int CountChars() const;

  // These methods CHECK() to make sure |index| is within bounds.
  const CharInfo& GetCharInfo(size_t index) const;
  CharInfo& GetCharInfo(size_t index);
  float GetCharFontSize(size_t index) const;
  CFX_FloatRect GetCharLooseBounds(size_t index) const;

  std::vector<CFX_FloatRect> GetRectArray(int start, int count) const;
  int GetIndexAtPos(const CFX_PointF& point, const CFX_SizeF& tolerance) const;
  WideString GetTextByRect(const CFX_FloatRect& rect) const;
  WideString GetTextByObject(const CPDF_TextObject* pTextObj) const;

  // Returns string with the text from |text_buf_| that are covered by the input
  // range. |start| and |count| are in terms of the |char_indices_|, so the
  // range will be converted into appropriate indices.
  WideString GetPageText(int start, int count) const;
  WideString GetAllPageText() const { return GetPageText(0, CountChars()); }

  int CountRects(int start, int nCount);
  bool GetRect(int rectIndex, CFX_FloatRect* pRect) const;
  int GetPrevCountItems() const { return prev_text_obj_->CountItems(); }
  CPDF_TextObject::Item PrevItemInfo(size_t index) const { return prev_text_obj_->GetItemInfo(index); }
  CPDF_TextObject::Item ItemInfo(const CPDF_TextObject* pObj, size_t index) const { return pObj->GetItemInfo(index); }
  CFX_FloatRect GetRect(const CPDF_TextObject* pObj) const { return pObj->GetRect(); }
  CFX_FloatRect GetPrevRect(const CPDF_TextObject* pObj) const { return prev_text_obj_->GetRect(); }
  CFX_Matrix GetPrevMatrix() const { return prev_text_obj_->GetTextMatrix() * prev_matrix_; }
  CFX_Matrix GetPrevReverseMatrix() const { return GetPrevMatrix().GetInverse(); }

  // LEG-004: bounding boxes (page space) of table frames built from thin
  // vector rules. Empty when the page has no bordered table.
  const std::vector<CFX_FloatRect>& table_frames() const {
    return table_frames_;
  }
  // Full ruled grids (bounds + merged H/V rules) parallel to |table_frames_|.
  // Read-only for Markdown / layout post-passes; does not affect emission.
  const std::vector<cpdf_textpage_table_frame::TableFrame>& table_frame_grids()
      const {
    return table_frame_grids_;
  }
  // True when |prev| and |incoming| (page space) are separated by a table-frame
  // boundary: their centers fall in different frames, or only one is inside a
  // frame.
  bool TableBoundaryBetween(const CFX_FloatRect& prev,
                            const CFX_FloatRect& incoming) const;

  // LEG-043: a scanned page has no native text. The Markdown/text body stays
  // empty; callers read this flag and escalate to OCR instead of treating the
  // empty extract as a parser failure.
  enum class TextLayerKind : uint8_t {
    kHasNativeText,
    kImageOnly,
    kEmpty,
  };
  TextLayerKind text_layer_kind() const { return text_layer_kind_; }

  // LEG-053: line-sized soft-mask labels and diagram images that carry visible
  // text as pixels. Not written into the extracted line.
  const std::vector<CFX_FloatRect>& graphic_label_bounds() const {
    return graphic_label_bounds_;
  }

  // Per-page decode quality. `dropped_glyphs` counts glyphs omitted because
  // they could not be decoded. `foreign_share` is the share of Arabic tokens
  // that contain a non-Arabic, non-Latin glyph. The extracted text is unchanged.
  const cpdf_decode_quality::DecodeQuality& decode_quality() const {
    return decode_quality_;
  }

 private:
  struct OrphanMark {
    CharInfo char_info;
    float display_origin_y = 0.f;
  };
  std::optional<OrphanMark> pending_orphan_mark_;

  enum class TextOrientation {
    kUnknown,
    kHorizontal,
    kVertical,
  };

  enum class GenerateCharacter {
    kNone,
    kSpace,
    kLineBreak,
    kHyphen,
  };

  enum class MarkedContentState { kPass = 0, kDone, kDelay };

  struct TransformedTextObject {
    TransformedTextObject();
    TransformedTextObject(const TransformedTextObject& that);
    ~TransformedTextObject();

    UnownedPtr<CPDF_TextObject> text_obj_;
    CFX_Matrix form_matrix_;
  };

  // A text object with the context ProcessTextObject needs (LEG-014).
  struct PendingTextObject {
    CPDF_TextObject* text_obj = nullptr;
    CFX_Matrix form_matrix;
    const CPDF_PageObjectHolder* holder = nullptr;
    CPDF_PageObjectHolder::const_iterator pos;
  };

  void Init();
  bool IsHyphen(wchar_t curChar) const;
  void ProcessObject();
  // Processes the page one column at a time when its text objects form
  // columns (LEG-014). Returns false, having done nothing, otherwise.
  bool ProcessObjectsInColumnOrder();
  void CollectPendingTextObjects(const CPDF_PageObjectHolder* holder,
                                 const CFX_Matrix& form_matrix,
                                 std::vector<PendingTextObject>* out) const;
  void BreakLineAtColumnBoundary();
  // Closes the temp line and appends a generated newline. Does not flush
  // text_objects_. Comb cells and column breaks both use this.
  void FinishCellLine();
  void CollectTableFrames();
  void CollectRuleCandidates(const CPDF_PageObjectHolder* holder,
                             const CFX_Matrix& form_matrix,
                             std::vector<CFX_FloatRect>* candidates) const;
  void CollectGraphicLabels();
  void ProcessFormObject(CPDF_FormObject* pFormObj,
                         const CFX_Matrix& form_matrix);
  void ProcessTextObject(const TransformedTextObject& obj);
  void ProcessTextObject(CPDF_TextObject* pTextObj,
                         const CFX_Matrix& form_matrix,
                         const CPDF_PageObjectHolder* pObjList,
                         CPDF_PageObjectHolder::const_iterator ObjPos);
  GenerateCharacter ProcessInsertObject(const CPDF_TextObject* pObj,
                                        const CFX_Matrix& form_matrix);
  // True when a line break before `pObj` must be suppressed because the
  // incoming glyph continues an Arabic word on the current temp line.
  bool ShouldSuppressArabicLineBreak(wchar_t curChar,
                                     const CPDF_TextObject* pObj,
                                     const CFX_Matrix& form_matrix,
                                     const CFX_PointF& pos,
                                     const CFX_PointF& incoming_display_origin,
                                     const CharInfo* last_temp_char,
                                     bool table_boundary);
  bool IsHorizontalBaselineBreak(const CPDF_TextObject* pObj,
                                 const CPDF_TextObject::Item& prev_item,
                                 size_t prev_item_count,
                                 const CFX_PointF& pos,
                                 float last_width,
                                 float this_width,
                                 const CFX_Matrix& prev_reverse,
                                 const CFX_Matrix& form_matrix) const;
  // Returns whether to continue or not.
  bool ProcessGenerateCharacter(GenerateCharacter type,
                                const CPDF_TextObject* text_object,
                                const CFX_Matrix& form_matrix);
  // Extends the last non-generated temp glyph over an omitted glyph's box and,
  // when a generated space sits between them and they touch, drops that space.
  void MergeOmittedGlyphIntoPrevious(const CFX_FloatRect& char_box,
                                     float display_font_size);
  void ProcessTextObjectItems(CPDF_TextObject* text_object,
                              const CFX_Matrix& form_matrix,
                              const CFX_Matrix& matrix,
                              const std::vector<size_t>& item_indexes);
  const CharInfo* GetPrevCharInfo() const;
  std::optional<CharInfo> GenerateCharInfo(wchar_t unicode,
                                           const CFX_Matrix& form_matrix);
  bool IsSameAsPreTextObject(CPDF_TextObject* pTextObj,
                             const CPDF_PageObjectHolder* pObjList,
                             CPDF_PageObjectHolder::const_iterator iter) const;
  // LEG-020: True when `incoming` repeats a recently queued text object that
  // came from another placement of the same Form XObject, drawn at (nearly)
  // the same page position.
  bool IsRepeatedFormPlacement(const TransformedTextObject& incoming) const;
  bool IsSameTextObject(CPDF_TextObject* pTextObj1,
                        CPDF_TextObject* pTextObj2) const;
  void CloseTempLine();
  cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions
  ConsumePendingOrphanMark();
  void SortTempLineByVisualX(
      const CFX_Matrix& line_display_matrix,
      cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions* anchor_options);
  void CollapseConsecutiveTempSpaces(
      cpdf_textpage_diacritic_anchor::DiacriticAnchorOptions* anchor_options);
  void CaptureTrailingOrphanMark(const CFX_Matrix& line_display_matrix);
  void EmitTempLineByBidiOrder();
  MarkedContentState PreMarkedContent(const CPDF_TextObject* pTextObj,
                                      const CFX_Matrix& form_matrix);
  void ProcessMarkedContent(const TransformedTextObject& obj);
  void FindPreviousTextObject();
  void AddCharInfoByLRDirection(wchar_t wChar, const CharInfo& info);
  void AddCharInfoByRLDirection(wchar_t wChar, const CharInfo& info);
  TextOrientation GetTextObjectWritingMode(
      const CPDF_TextObject* pTextObj) const;
  TextOrientation FindTextlineFlowOrientation() const;
  void AppendGeneratedCharacter(wchar_t unicode,
                                const CFX_Matrix& form_matrix,
                                bool use_temp_buffer);
  void FixMirroredTextObjectOrder(size_t iCharListStartAppend,
                                  size_t iBufStartAppend);
  WideString GetTextByPredicate(
      const std::function<bool(const CharInfo&)>& predicate) const;

  // Removes the stray space between an alef-family letter and a shadda,
  // editing `char_list_` and `text_buf_` together. Run before
  // `BuildCharIndices()`.
  void PurgeAlefSpaceShaddaCollisions();
  void BuildCharIndices();

  UnownedPtr<const CPDF_Page> const page_;
  DataVector<TextPageCharSegment> char_indices_;
  std::deque<CharInfo> char_list_;
  std::deque<CharInfo> temp_char_list_;
  WideTextBuffer text_buf_;
  WideTextBuffer temp_text_buf_;
  UnownedPtr<const CPDF_TextObject> prev_text_obj_;
  CFX_Matrix prev_matrix_;
  const bool rtl_;
  const CFX_Matrix display_matrix_;
  bool rtl_context_on_page_ = false;
  std::vector<CFX_FloatRect> sel_rects_;
  std::vector<TransformedTextObject> text_objects_;
  // LEG-052: one-glyph Arabic letters kept in the Y-queue despite a 3-6pt
  // baseline shift. Only those glyphs are reordered; ordinary letters that
  // sit a few points off their neighbor (LEG-022) are not.
  std::vector<const CPDF_TextObject*> isolated_drift_glyphs_;
  std::vector<CFX_FloatRect> table_frames_;
  // Per entry of |table_frames_|: number of merged horizontal rules.
  std::vector<size_t> table_frame_horizontal_rules_;
  // LEG-015: Full ruled-frame grids (bounds + merged H/V rules) for cell-scoped
  // partitioning of multi-row, multi-column ruled tables.
  std::vector<cpdf_textpage_table_frame::TableFrame> table_frame_grids_;
  TextOrientation textline_dir_ = TextOrientation::kUnknown;
  CFX_FloatRect curline_rect_;
  std::unique_ptr<pdfium_font_decoder::CPDF_FontDecoderAdapter> font_decoder_;
  //LEG-015E
  std::vector<cpdf_textpage_columns::HorizontalRuleSegment> horizontal_rule_segments_;
  // LEG-043 / LEG-053.
  TextLayerKind text_layer_kind_ = TextLayerKind::kEmpty;
  std::vector<CFX_FloatRect> graphic_label_bounds_;
  int dropped_glyph_count_ = 0;
  cpdf_decode_quality::DecodeQuality decode_quality_;
};

#endif  // CORE_FPDFTEXT_CPDF_TEXTPAGE_H_
