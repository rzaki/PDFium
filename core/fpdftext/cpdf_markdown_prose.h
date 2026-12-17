// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_CPDF_MARKDOWN_PROSE_H_
#define CORE_FPDFTEXT_CPDF_MARKDOWN_PROSE_H_

#include <stddef.h>

#include <utility>
#include <vector>

#include "core/fxcrt/widestring.h"

namespace cpdf_markdown {

// One visual line of prose (already excluding table-consumed characters).
struct ProseLine {
  WideString text;
  float baseline_y = 0.f;
  float font_size = 0.f;
  float x_left = 0.f;
  float x_right = 0.f;
  // First source char index (stream order). Used to interleave with tables.
  size_t stream_index = 0;
  // Pieces of one span split on a column gutter. -1 when the line is whole.
  // Unused pieces are joined back so a gap that is not a table stays one line.
  int fragment_group = -1;
  int fragment_count = 0;
  int fragment_ink = 0;
  float fragment_y_sum = 0.f;
  float fragment_size_sum = 0.f;
  // Index of the right-hand column inside |text|, or -1. Set when one visual
  // line has an internal gap wider than a word space. |slot_x| is that
  // column's left edge, so later rows can leave it empty. |slot_split| is the
  // widest such gap. |cluster_splits| / |cluster_xs| list every gap at least
  // 0.5 em wide, so a filled row can emit one cell per column.
  // |column_splits| / |column_xs| are the wider gaps only: each one is more
  // than eight times that line's median letter gap, which is a column edge
  // on the lab sheets and not the space inside "8 ml".
  int slot_split = -1;
  float slot_x = 0.f;
  std::vector<int> cluster_splits;
  std::vector<float> cluster_xs;
  std::vector<int> column_splits;
  std::vector<float> column_xs;
  // 700 when every counted glyph is a bold face, 400 when the face is regular.
  // A generated space does not count. A line that only starts with one bold
  // word keeps 400 as |weight_min|.
  int weight_min = 400;
  int weight_max = 400;
  // Set when this line was kept off the lighter line below it. The following
  // paragraph's baseline later moves to its last wrap, so the gap is measured
  // at the moment the join is refused.
  bool bold_heading = false;
};

// True when |line| should be emitted as a Markdown heading given the page
// median font and the previous line's baseline (0 if none). |next_text| is
// the following line, used when a trailing-colon title introduces a list.
bool LooksLikeHeader(const ProseLine& line,
                     float median_font,
                     float prev_baseline_y,
                     const WideString* next_text = nullptr);

// Formats prose lines as Markdown: soft-wrap merge, headers, metadata
// key-values, lettered/numbered clauses, bullets, and footnotes. Emits
// logical UTF-16 text only (no BiDi controls).
WideString FormatProseMarkdown(const std::vector<ProseLine>& lines);

// Two-column headed blocks become pipe tables. A single side-by-side row
// and a grid of short labels stay prose.
struct SideBySideFold {
  std::vector<ProseLine> prose;
  // stream_index of the first consumed line, and the pipe table.
  std::vector<std::pair<size_t, WideString>> tables;
};

SideBySideFold FoldSideBySideTables(const std::vector<ProseLine>& lines);

// A header line with an internal column gap, followed by rows that occupy
// only the left column, becomes a <td> table. Empty right-hand cells stay
// empty. Three or more consecutive lines that repeat two or more of those
// x-clusters become a <td> row for every cluster. Short of three rows, the
// lines stay prose.
SideBySideFold FoldRepeatedSlotTables(const std::vector<ProseLine>& lines);

}  // namespace cpdf_markdown

#endif  // CORE_FPDFTEXT_CPDF_MARKDOWN_PROSE_H_
