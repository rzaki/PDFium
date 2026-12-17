// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_markdown_builder.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "core/fpdfapi/font/cpdf_font.h"
#include "core/fpdfapi/page/cpdf_textobject.h"
#include "core/fpdftext/cpdf_markdown_prose.h"
#include "core/fpdftext/cpdf_markdown_table.h"
#include "core/fxcrt/fx_string.h"
#include "core/fxge/fx_font.h"

namespace cpdf_markdown {

namespace {

MarkdownChar MakeChar(const CPDF_TextPage& page, size_t index) {
  const CPDF_TextPage::CharInfo& info = page.GetCharInfo(index);
  MarkdownChar ch;
  ch.index = index;
  ch.unicode = info.unicode();
  ch.char_type = info.char_type();
  ch.char_box = info.char_box();
  ch.matrix = info.matrix();
  return ch;
}

struct LineSpan {
  size_t start = 0;
  size_t end = 0;  // exclusive
};

std::vector<LineSpan> BuildLineSpans(const CPDF_TextPage& page) {
  const int count = page.CountChars();
  std::vector<LineSpan> lines;
  size_t line_start = 0;
  for (int i = 0; i < count; ++i) {
    const wchar_t ch = page.GetCharInfo(static_cast<size_t>(i)).unicode();
    if (ch == L'\r' && i + 1 < count &&
        page.GetCharInfo(static_cast<size_t>(i + 1)).unicode() == L'\n') {
      lines.push_back({line_start, static_cast<size_t>(i)});
      line_start = static_cast<size_t>(i + 2);
      ++i;
      continue;
    }
    if (ch == L'\n') {
      lines.push_back({line_start, static_cast<size_t>(i)});
      line_start = static_cast<size_t>(i + 1);
    }
  }
  if (static_cast<int>(line_start) < count) {
    lines.push_back({line_start, static_cast<size_t>(count)});
  }
  return lines;
}

enum class InkScript { kNeutral, kArabic, kLatin };

InkScript ScriptOf(wchar_t ch) {
  if ((ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z')) {
    return InkScript::kLatin;
  }
  if ((ch >= 0x0600 && ch <= 0x06ff) || (ch >= 0x0750 && ch <= 0x077f) ||
      (ch >= 0xfb50 && ch <= 0xfdff) || (ch >= 0xfe70 && ch <= 0xfeff)) {
    // Tatweel / diacritics stay neutral so they don't force a split alone.
    if (ch == 0x0640 || (ch >= 0x064b && ch <= 0x065f)) {
      return InkScript::kNeutral;
    }
    return InkScript::kArabic;
  }
  return InkScript::kNeutral;
}

struct InkGlyph {
  size_t index = 0;
  wchar_t unicode = 0;
  CFX_FloatRect box;
  float font_size = 0.f;
  // 0 for a generated space, which does not count toward the line weight.
  int weight = 400;
};

bool ContainsFold(const ByteString& name, const char* token) {
  const size_t n = name.GetLength();
  size_t m = 0;
  while (token[m] != '\0') {
    ++m;
  }
  if (m == 0 || m > n) {
    return false;
  }
  for (size_t i = 0; i + m <= n; ++i) {
    bool match = true;
    for (size_t j = 0; j < m; ++j) {
      unsigned char a = static_cast<unsigned char>(name[i + j]);
      unsigned char b = static_cast<unsigned char>(token[j]);
      if (a >= 'A' && a <= 'Z') {
        a = static_cast<unsigned char>(a - 'A' + 'a');
      }
      if (b >= 'A' && b <= 'Z') {
        b = static_cast<unsigned char>(b - 'A' + 'a');
      }
      if (a != b) {
        match = false;
        break;
      }
    }
    if (match) {
      return true;
    }
  }
  return false;
}

// Bold is a face name or the force-bold flag. StemV is not a weight: many
// bold faces leave it unset.
int FontWeightClass(const CPDF_Font* font) {
  if (!font) {
    return 400;
  }
  if (FontStyleIsForceBold(static_cast<uint32_t>(font->GetFontFlags()))) {
    return 700;
  }
  const ByteString name = font->GetBaseFontName();
  static const char* kHeavy[] = {"semibold", "demibold", "bold", "black",
                                 "heavy"};
  for (const char* token : kHeavy) {
    if (ContainsFold(name, token)) {
      return 700;
    }
  }
  return 400;
}

int GlyphWeight(const CPDF_TextPage::CharInfo& info) {
  if (info.char_type() == CPDF_TextPage::CharType::kGenerated) {
    return 0;
  }
  const CPDF_TextObject* object = info.text_object();
  if (!object) {
    return 400;
  }
  return FontWeightClass(object->GetFont().Get());
}

// Split a generated line into AR/EN segments when script changes across a
// clear horizontal gap (side-by-side bilingual titles like الھدفObjective).
std::vector<ProseLine> SpanToProseLines(const CPDF_TextPage& page,
                                        const LineSpan& span,
                                        const std::vector<bool>& consumed) {
  std::vector<InkGlyph> glyphs;
  glyphs.reserve(span.end - span.start);
  for (size_t i = span.start; i < span.end; ++i) {
    if (i < consumed.size() && consumed[i]) {
      continue;
    }
    const CPDF_TextPage::CharInfo& info = page.GetCharInfo(i);
    if (info.char_type() == CPDF_TextPage::CharType::kGenerated) {
      // The generated space copies the next glyph's box. The word gap is the
      // advance from the previous letter to the next one. Word spaces on the
      // glued Latin pages are about 0.28–0.6 em between letters of one size
      // ("Estimated cumulative", "Why do"). Narrower gaps are the splits
      // inside "print" and "digital", which break heading text. A wider gap
      // is a list indent, and a size change is a title over a smaller line.
      if (info.unicode() != L' ' || glyphs.empty() ||
          ScriptOf(glyphs.back().unicode) != InkScript::kLatin) {
        continue;
      }
      size_t next = i + 1;
      while (next < span.end) {
        const CPDF_TextPage::CharInfo& ahead = page.GetCharInfo(next);
        if (ahead.char_type() == CPDF_TextPage::CharType::kGenerated ||
            ahead.unicode() == 0 || ahead.unicode() == 0xfffe) {
          ++next;
          continue;
        }
        break;
      }
      if (next >= span.end ||
          ScriptOf(page.GetCharInfo(next).unicode()) != InkScript::kLatin) {
        continue;
      }
      const CPDF_TextPage::CharInfo& ahead = page.GetCharInfo(next);
      const float prev_fs = glyphs.back().font_size;
      const float next_fs = page.GetCharFontSize(next);
      const float bigger = std::max(prev_fs, next_fs);
      if (bigger > 0.f && std::fabs(prev_fs - next_fs) > bigger * 0.15f) {
        continue;
      }
      const float gap = ahead.char_box().left - glyphs.back().box.right;
      const float em = std::max(prev_fs, 8.f);
      if (gap < em * 0.25f || gap >= em * 0.65f) {
        continue;
      }
    }
    if (info.char_type() == CPDF_TextPage::CharType::kHyphen ||
        info.unicode() == 0xfffe || info.unicode() == 0) {
      continue;
    }
    InkGlyph g;
    g.index = i;
    g.unicode = info.unicode();
    g.box = info.char_box();
    g.font_size = page.GetCharFontSize(i);
    g.weight = GlyphWeight(info);
    glyphs.push_back(g);
  }
  if (glyphs.empty()) {
    return {};
  }

  std::vector<size_t> cuts;
  std::vector<bool> gutter_cut;
  cuts.push_back(0);
  gutter_cut.push_back(false);
  for (size_t i = 1; i < glyphs.size(); ++i) {
    const InkScript prev = ScriptOf(glyphs[i - 1].unicode);
    const InkScript cur = ScriptOf(glyphs[i].unicode);
    if (prev != InkScript::kNeutral && cur != InkScript::kNeutral &&
        prev != cur) {
      const float em = std::max(
          {glyphs[i].font_size, glyphs[i - 1].font_size, 8.f});
      const float gap = glyphs[i].box.left - glyphs[i - 1].box.right;
      const float gap_alt = glyphs[i - 1].box.left - glyphs[i].box.right;
      if (std::max(gap, gap_alt) >= em * 0.5f) {
        cuts.push_back(i);
        gutter_cut.push_back(false);
        continue;
      }
    }
    if (cur == InkScript::kNeutral) {
      continue;
    }
    size_t prev_ink = i;
    while (prev_ink > 0) {
      --prev_ink;
      if (ScriptOf(glyphs[prev_ink].unicode) != InkScript::kNeutral) {
        break;
      }
    }
    if (ScriptOf(glyphs[prev_ink].unicode) != cur) {
      continue;
    }
    const float em = std::max(
        {glyphs[i].font_size, glyphs[prev_ink].font_size, 8.f});
    const float gap = glyphs[i].box.left - glyphs[prev_ink].box.right;
    const float gap_alt = glyphs[prev_ink].box.left - glyphs[i].box.right;
    if (std::max(gap, gap_alt) >= em * 1.5f) {
      cuts.push_back(i);
      gutter_cut.push_back(true);
    }
  }
  cuts.push_back(glyphs.size());
  gutter_cut.push_back(false);

  std::vector<ProseLine> lines;
  std::vector<bool> continues_gutter;
  lines.reserve(cuts.size() - 1);
  for (size_t c = 0; c + 1 < cuts.size(); ++c) {
    const size_t from = cuts[c];
    const size_t to = cuts[c + 1];
    if (from >= to) {
      continue;
    }
    ProseLine line;
    line.stream_index = glyphs[from].index;
    float y_sum = 0.f;
    float size_sum = 0.f;
    int ink = 0;
    float x_min = 0.f;
    float x_max = 0.f;
    bool have_x = false;
    bool have_weight = false;
    for (size_t i = from; i < to; ++i) {
      line.text += glyphs[i].unicode;
      const CFX_FloatRect& box = glyphs[i].box;
      y_sum += (box.bottom + box.top) * 0.5f;
      if (glyphs[i].font_size > 0.f) {
        size_sum += glyphs[i].font_size;
      }
      if (glyphs[i].weight > 0) {
        if (!have_weight) {
          line.weight_min = glyphs[i].weight;
          line.weight_max = glyphs[i].weight;
          have_weight = true;
        } else {
          line.weight_min = std::min(line.weight_min, glyphs[i].weight);
          line.weight_max = std::max(line.weight_max, glyphs[i].weight);
        }
      }
      ++ink;
      if (!have_x) {
        x_min = box.left;
        x_max = box.right;
        have_x = true;
      } else {
        x_min = std::min(x_min, box.left);
        x_max = std::max(x_max, box.right);
      }
    }
    if (ink > 0) {
      line.baseline_y = y_sum / static_cast<float>(ink);
      line.font_size = size_sum / static_cast<float>(ink);
    }
    line.fragment_ink = ink;
    line.fragment_y_sum = y_sum;
    line.fragment_size_sum = size_sum;
    line.x_left = x_min;
    line.x_right = x_max;
    // Column gutter inside one visual line. On 01030000000165 the space
    // before "Relative" leaves a 5.57 pt gap at 8.1 pt (0.69 em). Word gaps
    // on that line are under 0.1 em, so 0.5 em stays clear of them. The
    // 1.5 em same-script gutter above is unchanged.
    float best_gap = 0.f;
    size_t best_index = from;
    for (size_t g = from + 1; g < to; ++g) {
      const float gap = glyphs[g].box.left - glyphs[g - 1].box.right;
      if (gap > best_gap) {
        best_gap = gap;
        best_index = g;
      }
    }
    const float slot_em = line.font_size > 0.f ? line.font_size : 8.f;
    for (size_t g = from + 1; g < to; ++g) {
      const float gap = glyphs[g].box.left - glyphs[g - 1].box.right;
      if (gap >= slot_em * 0.5f) {
        line.cluster_splits.push_back(static_cast<int>(g - from));
        line.cluster_xs.push_back(glyphs[g].box.left);
      }
    }
    if (best_gap >= slot_em * 0.5f && best_index > from && best_index < to) {
      line.slot_split = static_cast<int>(best_index - from);
      line.slot_x = glyphs[best_index].box.left;
    }
    // A column edge on 01030000000116 is 35 pt or more. The space inside
    // "8 ml" is about 3.5 pt, and the median letter gap is under 1.5 pt.
    // Eight times that median keeps the column and leaves the word space.
    std::vector<float> positive_gaps;
    positive_gaps.reserve(to - from);
    for (size_t g = from + 1; g < to; ++g) {
      const float gap = glyphs[g].box.left - glyphs[g - 1].box.right;
      if (gap > 0.f) {
        positive_gaps.push_back(gap);
      }
    }
    if (!positive_gaps.empty()) {
      std::sort(positive_gaps.begin(), positive_gaps.end());
      const float median = positive_gaps[positive_gaps.size() / 2];
      const float column_cut = median * 8.f;
      if (column_cut > 0.f) {
        for (size_t g = from + 1; g < to; ++g) {
          const float gap = glyphs[g].box.left - glyphs[g - 1].box.right;
          if (gap > column_cut) {
            line.column_splits.push_back(static_cast<int>(g - from));
            line.column_xs.push_back(glyphs[g].box.left);
          }
        }
      }
    }
    if (!line.text.IsEmpty()) {
      continues_gutter.push_back(c > 0 && gutter_cut[c]);
      lines.push_back(std::move(line));
    }
  }
  static int next_fragment_group = 1;
  for (size_t i = 0; i < lines.size();) {
    const bool left = continues_gutter[i];
    const bool right =
        i + 1 < lines.size() && continues_gutter[i + 1];
    if (!left && !right) {
      ++i;
      continue;
    }
    size_t j = i;
    while (j + 1 < lines.size() && continues_gutter[j + 1]) {
      ++j;
    }
    const int count = static_cast<int>(j - i + 1);
    const int group = next_fragment_group++;
    for (size_t k = i; k <= j; ++k) {
      lines[k].fragment_group = group;
      lines[k].fragment_count = count;
    }
    i = j + 1;
  }
  return lines;
}

struct StreamItem {
  size_t stream_index = 0;
  bool is_table = false;
  size_t index = 0;  // into tables or prose_lines
};

}  // namespace

ByteString BuildPageMarkdown(const CPDF_TextPage& page) {
  const int char_count = page.CountChars();
  std::vector<MarkdownChar> chars;
  chars.reserve(static_cast<size_t>(std::max(char_count, 0)));
  for (int i = 0; i < char_count; ++i) {
    chars.push_back(MakeChar(page, static_cast<size_t>(i)));
  }

  std::vector<bool> consumed(static_cast<size_t>(std::max(char_count, 0)),
                             false);

  struct TableBlock {
    size_t stream_index = 0;
    WideString content;
  };
  std::vector<TableBlock> tables;
  for (const cpdf_textpage_table_frame::TableFrame& frame :
       page.table_frame_grids()) {
    size_t first = std::numeric_limits<size_t>::max();
    WideString table_md =
        BuildRuledTableMarkdown(frame, chars, &consumed, &first);
    if (table_md.IsEmpty()) {
      continue;
    }
    TableBlock block;
    block.stream_index = first;
    block.content = std::move(table_md);
    tables.push_back(std::move(block));
  }

  const std::vector<LineSpan> spans = BuildLineSpans(page);
  std::vector<ProseLine> prose_lines;
  prose_lines.reserve(spans.size());
  for (const LineSpan& span : spans) {
    std::vector<ProseLine> parts = SpanToProseLines(page, span, consumed);
    for (ProseLine& line : parts) {
      prose_lines.push_back(std::move(line));
    }
  }
  const SideBySideFold folded = FoldSideBySideTables(prose_lines);
  prose_lines = folded.prose;
  for (const auto& table : folded.tables) {
    TableBlock block;
    block.stream_index = table.first;
    block.content = table.second;
    tables.push_back(std::move(block));
  }
  const SideBySideFold slotted = FoldRepeatedSlotTables(prose_lines);
  prose_lines = slotted.prose;
  for (const auto& table : slotted.tables) {
    TableBlock block;
    block.stream_index = table.first;
    block.content = table.second;
    tables.push_back(std::move(block));
  }

  std::vector<StreamItem> items;
  items.reserve(tables.size() + prose_lines.size());
  for (size_t i = 0; i < tables.size(); ++i) {
    items.push_back({tables[i].stream_index, true, i});
  }
  for (size_t i = 0; i < prose_lines.size(); ++i) {
    items.push_back({prose_lines[i].stream_index, false, i});
  }
  std::stable_sort(items.begin(), items.end(),
                   [](const StreamItem& a, const StreamItem& b) {
                     if (a.stream_index != b.stream_index) {
                       return a.stream_index < b.stream_index;
                     }
                     // Tables before prose at the same index.
                     return a.is_table && !b.is_table;
                   });

  WideString md;
  std::vector<ProseLine> run;
  auto flush_run = [&]() {
    if (run.empty()) {
      return;
    }
    WideString formatted = FormatProseMarkdown(run);
    if (!formatted.IsEmpty()) {
      if (!md.IsEmpty() && md[md.GetLength() - 1] != L'\n') {
        md += L'\n';
      }
      md += formatted;
      if (!md.IsEmpty() && md[md.GetLength() - 1] != L'\n') {
        md += L'\n';
      }
    }
    run.clear();
  };

  for (const StreamItem& item : items) {
    if (item.is_table) {
      flush_run();
      if (!md.IsEmpty() && md[md.GetLength() - 1] != L'\n') {
        md += L'\n';
      }
      md += tables[item.index].content;
      if (!md.IsEmpty() && md[md.GetLength() - 1] != L'\n') {
        md += L'\n';
      }
      md += L'\n';
    } else {
      run.push_back(prose_lines[item.index]);
    }
  }
  flush_run();
  return FX_UTF8Encode(md.AsStringView());
}

}  // namespace cpdf_markdown
