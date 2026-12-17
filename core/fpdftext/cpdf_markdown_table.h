// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_CPDF_MARKDOWN_TABLE_H_
#define CORE_FPDFTEXT_CPDF_MARKDOWN_TABLE_H_

#include <stddef.h>

#include <limits>
#include <vector>

#include "core/fpdftext/cpdf_textpage.h"
#include "core/fpdftext/cpdf_textpage_table_frame.h"
#include "core/fxcrt/fx_coordinates.h"
#include "core/fxcrt/widestring.h"

namespace cpdf_markdown {

// Lightweight char snapshot used by the Markdown table post-pass. Does not
// own or mutate CPDF_TextPage state.
struct MarkdownChar {
  size_t index = 0;
  wchar_t unicode = 0;
  CPDF_TextPage::CharType char_type = CPDF_TextPage::CharType::kNormal;
  CFX_FloatRect char_box;
  CFX_Matrix matrix;
};

// Builds a GitHub-Flavored Markdown table from a ruled frame and page-space
// characters. Marks consumed char indices in |consumed| (sized to the max
// index+1). When |first_char_index| is non-null it receives the minimum
// consumed char index (or size_t max when nothing was consumed).
// Columns follow page order: left→right when the letters are mostly Latin,
// right→left when they are mostly Arabic. Empty cells become "| |".
// Mixed Arabic/Latin cells trigger per-column script filtering (TOC safety).
// No BiDi control characters are inserted.
WideString BuildRuledTableMarkdown(
    const cpdf_textpage_table_frame::TableFrame& frame,
    const std::vector<MarkdownChar>& chars,
    std::vector<bool>* consumed,
    size_t* first_char_index = nullptr);

// One ruled table before emission. HTML tables keep the cell grid so
// continuation slices can be joined. GFM tables keep the emitted markdown.
struct BuiltRuledTable {
  CFX_FloatRect bounds;
  cpdf_textpage_table_frame::RuledCellGrid topology;
  std::vector<WideString> texts;
  WideString gfm;
  size_t first_char_index = std::numeric_limits<size_t>::max();
  bool rtl = false;
  bool html = false;
};

// Builds one ruled table. Returns false when the frame is not a table.
bool BuildRuledTable(const cpdf_textpage_table_frame::TableFrame& frame,
                     const std::vector<MarkdownChar>& chars,
                     std::vector<bool>* consumed,
                     BuiltRuledTable* out);

WideString EmitBuiltRuledTable(const BuiltRuledTable& table);

// Joins |lower| onto |upper| when both slices are stacked continuation grids
// whose first rows are consecutive column numbers. Returns false and leaves
// |upper| unchanged when the slices are separate tables.
bool MergeContinuationSlice(BuiltRuledTable* upper,
                            const BuiltRuledTable& lower);

}  // namespace cpdf_markdown

#endif  // CORE_FPDFTEXT_CPDF_MARKDOWN_TABLE_H_
