// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/cpdf_markdown_table.h"

#include "core/fpdftext/cpdf_textpage_bidi_order.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

namespace cpdf_markdown {

namespace {

constexpr float kCellInsetTol = 0.5f;
// LEG-059: break stacked header bands on glyph height, not full cell height.
constexpr float kStackedBandJumpRatio = 0.5f;
constexpr float kMinBandJump = 4.0f;
// LEG-063: a vertical cut this close, with no glyph of its own, is a double
// rule or a header stub — not a column. Wider empty bands stay (blank fields).
constexpr float kSpacerColumnMaxWidth = 4.0f;
// LEG-061: the next glyph of a rotated word sits under the previous one.
constexpr float kVerticalWordXTol = 8.0f;
// LEG-066/067: letters of one rotated word step by about 2pt. A run of marks
// can sit in the 4.5pt gap before the next word, so the column split has to
// be under that gap. A body-text wrap is farther than kStackedWordGap.
constexpr float kStackedColumnPitch = 4.0f;
constexpr float kStackedLetterGap = 1.5f;
constexpr float kStackedWordGap = 6.0f;
// Rotated header letters can sit a few points apart (page 41 measures up to
// 3.3 pt). A body-text wrap is farther than kStackedWordGap.
constexpr float kStackedLooseGap = 4.0f;
// LEG-050: a wrap whose Y gap is under a full band break still needs a space.
constexpr float kSmallWrapDrop = 2.5f;
// Bilingual TOC script rebuild is only safe for narrow grids (LEG-045/CBUAE).
constexpr size_t kMaxMixedScriptRebuildCols = 3;

CFX_FloatRect NormalizeRect(CFX_FloatRect r) {
  r.Normalize();
  return r;
}

bool IsSkippableChar(const MarkdownChar& ch) {
  // LEG-045: keep generated U+0020/tab — PDFium synthesizes word spaces from
  // gaps; dropping them glues "التالية:-قائم". Other generated markers stay out.
  if (ch.char_type == CPDF_TextPage::CharType::kGenerated) {
    return ch.unicode != L' ' && ch.unicode != L'\t';
  }
  if (ch.char_type == CPDF_TextPage::CharType::kHyphen) {
    return true;
  }
  if (ch.unicode == 0 || ch.unicode == 0xfffe || ch.unicode == 0xfeff) {
    return true;
  }
  return false;
}

bool IsArabicLetter(wchar_t ch) {
  return (ch >= 0x0600 && ch <= 0x06ff) || (ch >= 0x0750 && ch <= 0x077f) ||
         (ch >= 0x08a0 && ch <= 0x08ff) || (ch >= 0xfb50 && ch <= 0xfdff) ||
         (ch >= 0xfe70 && ch <= 0xfeff);
}

bool IsLatinLetter(wchar_t ch) {
  return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
}

bool IsDigitOrNeutral(wchar_t ch) {
  if ((ch >= L'0' && ch <= L'9') || (ch >= 0x0660 && ch <= 0x0669) ||
      (ch >= 0x06f0 && ch <= 0x06f9)) {
    return true;
  }
  // Spaces, punctuation, tatweel, common symbols — keep in any column.
  if (ch == L' ' || ch == L'\t' || ch == 0x0640 || ch == L'%' || ch == L'(' ||
      ch == L')' || ch == L'[' || ch == L']' || ch == L'/' || ch == L'-' ||
      ch == L'.' || ch == L',' || ch == L':' || ch == L';' || ch == L'\'' ||
      ch == 0x2019 || ch == 0x2018 || ch == 0x060c || ch == 0x061b ||
      ch == 0x061f) {
    return true;
  }
  return false;
}

bool CellHasArabic(const WideString& text) {
  for (size_t i = 0; i < text.GetLength(); ++i) {
    if (IsArabicLetter(text[i])) {
      return true;
    }
  }
  return false;
}

bool CellHasLatin(const WideString& text) {
  for (size_t i = 0; i < text.GetLength(); ++i) {
    if (IsLatinLetter(text[i])) {
      return true;
    }
  }
  return false;
}

bool CellIsMixedScript(const WideString& text) {
  return CellHasArabic(text) && CellHasLatin(text);
}

CFX_PointF CharCenterPageSpace(const MarkdownChar& ch) {
  const CFX_FloatRect box = NormalizeRect(ch.char_box);
  return CFX_PointF((box.left + box.right) * 0.5f,
                    (box.bottom + box.top) * 0.5f);
}

WideString EscapeCellText(const WideString& text) {
  WideString out;
  out.Reserve(text.GetLength() + 4);
  for (size_t i = 0; i < text.GetLength(); ++i) {
    const wchar_t ch = text[i];
    if (ch == L'|') {
      out += L'\\';
      out += L'|';
    } else if (ch == L'\n') {
      // GFM tables are single-line rows; keep PDF wraps via HTML breaks.
      out += L"<br>";
    } else if (ch == L'\r') {
      continue;
    } else if (ch == 0xfffe || ch == 0xfeff) {
      continue;
    } else {
      out += ch;
    }
  }
  WideString collapsed;
  collapsed.Reserve(out.GetLength());
  bool prev_space = false;
  for (size_t i = 0; i < out.GetLength(); ++i) {
    const wchar_t ch = out[i];
    const bool space = ch == L' ' || ch == L'\t';
    if (space && prev_space) {
      continue;
    }
    collapsed += ch;
    prev_space = space;
  }
  collapsed.TrimWhitespace();
  return collapsed;
}

WideString EscapeHtmlCellText(const WideString& text) {
  WideString out;
  out.Reserve(text.GetLength() + 8);
  for (size_t i = 0; i < text.GetLength(); ++i) {
    const wchar_t ch = text[i];
    if (ch == L'&') {
      out += L"&amp;";
    } else if (ch == L'<') {
      out += L"&lt;";
    } else if (ch == L'>') {
      out += L"&gt;";
    } else if (ch == L'\n') {
      out += L"<br>";
    } else if (ch == 0xfffe || ch == 0xfeff) {
      continue;
    } else {
      out += ch;
    }
  }
  out.TrimWhitespace();
  return out;
}

bool GridHasSpans(const cpdf_textpage_table_frame::RuledCellGrid& topology) {
  for (const auto& cell : topology.cells) {
    if (cell.rowspan > 1 || cell.colspan > 1) {
      return true;
    }
  }
  return false;
}

WideString EmitHtmlTable(
    const cpdf_textpage_table_frame::RuledCellGrid& topology,
    const std::vector<WideString>& texts,
    bool rtl) {
  if (topology.h_levels.size() < 2 || topology.v_levels.size() < 2) {
    return WideString();
  }
  const size_t rows = topology.h_levels.size() - 1;
  const size_t cols = topology.v_levels.size() - 1;
  std::vector<std::vector<int>> owner(rows, std::vector<int>(cols, -1));
  for (size_t i = 0; i < topology.cells.size(); ++i) {
    const auto& cell = topology.cells[i];
    for (size_t dr = 0; dr < cell.rowspan; ++dr) {
      for (size_t dc = 0; dc < cell.colspan; ++dc) {
        const size_t rr = cell.row + dr;
        const size_t cc = cell.col + dc;
        if (rr < rows && cc < cols) {
          owner[rr][cc] = static_cast<int>(i);
        }
      }
    }
  }

  WideString md;
  md += L"<table>\n";
  for (size_t r = 0; r < rows; ++r) {
    md += L"<tr>";
    for (size_t step = 0; step < cols; ++step) {
      // Arabic tables read from the rightmost column. A span is emitted at
      // its right edge so colspan still covers the same page rectangle.
      const size_t c = rtl ? cols - 1 - step : step;
      const int index = owner[r][c];
      if (index < 0) {
        md += L"<td></td>";
        continue;
      }
      const auto& cell = topology.cells[static_cast<size_t>(index)];
      const size_t origin_col =
          rtl && cell.colspan > 0 ? cell.col + cell.colspan - 1 : cell.col;
      if (cell.row != r || origin_col != c) {
        continue;
      }
      md += L"<td";
      if (cell.colspan > 1) {
        md += L" colspan=\"";
        md += WideString::Format(L"%u", static_cast<unsigned>(cell.colspan));
        md += L"\"";
      }
      if (cell.rowspan > 1) {
        md += L" rowspan=\"";
        md += WideString::Format(L"%u", static_cast<unsigned>(cell.rowspan));
        md += L"\"";
      }
      md += L">";
      if (static_cast<size_t>(index) < texts.size() &&
          !texts[static_cast<size_t>(index)].IsEmpty()) {
        md += EscapeHtmlCellText(texts[static_cast<size_t>(index)]);
      }
      md += L"</td>";
    }
    md += L"</tr>\n";
  }
  md += L"</table>\n";
  return md;
}

WideString EmitGfmTable(const std::vector<std::vector<WideString>>& grid) {
  if (grid.empty() || grid[0].empty()) {
    return WideString();
  }
  const size_t cols = grid[0].size();
  WideString md;
  auto emit_row = [&](const std::vector<WideString>& row) {
    md += L'|';
    for (size_t c = 0; c < cols; ++c) {
      md += L' ';
      if (c < row.size() && !row[c].IsEmpty()) {
        md += EscapeCellText(row[c]);
      }
      md += L" |";
    }
    md += L'\n';
  };

  emit_row(grid[0]);
  md += L'|';
  for (size_t c = 0; c < cols; ++c) {
    md += L" --- |";
  }
  md += L'\n';
  for (size_t r = 1; r < grid.size(); ++r) {
    emit_row(grid[r]);
  }
  return md;
}
// LEG-061: several rotated words share one cell. Their glyphs alternate in
// index order, so a baseline break slices every word. Each word is its own
// narrow stack; read a stack upward and, for Arabic, the stacks right to left.
std::optional<WideString> ReadSideBySideVerticalWords(
    const std::vector<MarkdownChar>& glyphs,
    float median_h) {
  struct Item {
    wchar_t unicode;
    float x;
    float bottom;
    float top;
    size_t index;
  };
  std::vector<Item> items;
  std::vector<Item> spaces;
  int arabic = 0;
  int latin = 0;
  items.reserve(glyphs.size());
  for (const MarkdownChar& ch : glyphs) {
    const CFX_FloatRect box = NormalizeRect(ch.char_box);
    Item item{ch.unicode, (box.left + box.right) * 0.5f, box.bottom, box.top,
              ch.index};
    if (ch.unicode == L' ' || ch.unicode == L'\t') {
      spaces.push_back(item);
      continue;
    }
    items.push_back(item);
    if (IsArabicLetter(ch.unicode)) {
      ++arabic;
    } else if (IsLatinLetter(ch.unicode)) {
      ++latin;
    }
  }
  if (items.size() < 6) {
    return std::nullopt;
  }
  std::sort(items.begin(), items.end(),
            [](const Item& a, const Item& b) { return a.x < b.x; });

  struct Column {
    std::vector<Item> items;
    float x_lo = std::numeric_limits<float>::max();
    float x_hi = std::numeric_limits<float>::lowest();
    float y_lo = std::numeric_limits<float>::max();
    float y_hi = std::numeric_limits<float>::lowest();
  };
  std::vector<Column> columns;
  for (const Item& item : items) {
    if (columns.empty() ||
        item.x > columns.back().items.back().x + kStackedColumnPitch) {
      columns.push_back(Column());
    }
    Column& column = columns.back();
    column.x_lo = std::min(column.x_lo, item.x);
    column.x_hi = std::max(column.x_hi, item.x);
    column.y_lo = std::min(column.y_lo, item.bottom);
    column.y_hi = std::max(column.y_hi, item.top);
    column.items.push_back(item);
  }
  // A stream space between two letters of the same stack must survive. Its
  // box is often the next glyph, so X is not a reliable column key.
  struct Owner {
    size_t index;
    Column* column;
  };
  std::vector<Owner> owners;
  for (Column& column : columns) {
    for (const Item& item : column.items) {
      owners.push_back({item.index, &column});
    }
  }
  std::sort(owners.begin(), owners.end(),
            [](const Owner& a, const Owner& b) { return a.index < b.index; });
  for (const Item& space : spaces) {
    auto next = std::lower_bound(
        owners.begin(), owners.end(), space.index,
        [](const Owner& owner, size_t index) { return owner.index < index; });
    if (next == owners.begin() || next == owners.end()) {
      continue;
    }
    const Owner& prev = *std::prev(next);
    if (prev.column != next->column) {
      continue;
    }
    // Index order interleaves the stacks, so a word space from the next
    // column can land between two touching letters (المديونية). A space
    // belongs here only when those letters have a word gap.
    const Item* prev_letter = nullptr;
    const Item* next_letter = nullptr;
    for (const Item& item : prev.column->items) {
      if (item.index == prev.index) {
        prev_letter = &item;
      }
      if (item.index == next->index) {
        next_letter = &item;
      }
    }
    if (!prev_letter || !next_letter) {
      continue;
    }
    const Item& lower =
        prev_letter->bottom <= next_letter->bottom ? *prev_letter : *next_letter;
    const Item& upper =
        prev_letter->bottom <= next_letter->bottom ? *next_letter : *prev_letter;
    if (upper.bottom - lower.top <= kStackedLetterGap) {
      continue;
    }
    prev.column->items.push_back(space);
  }
  const float max_width = std::max(18.f, median_h * 2.5f);
  bool word_gap = false;
  std::vector<WideString> column_text;
  column_text.reserve(columns.size());
  auto is_digit = [](wchar_t ch) {
    return (ch >= L'0' && ch <= L'9') || (ch >= 0x0660 && ch <= 0x0669) ||
           (ch >= 0x06F0 && ch <= 0x06F9);
  };
  auto is_letter = [&](wchar_t ch) {
    return !is_digit(ch) && (IsArabicLetter(ch) || IsLatinLetter(ch));
  };
  for (Column& column : columns) {
    const float width = std::max(1.f, column.x_hi - column.x_lo);
    const float height = column.y_hi - column.y_lo;
    size_t letter_count = 0;
    for (const Item& item : column.items) {
      if (item.unicode != L' ' && item.unicode != L'\t') {
        ++letter_count;
      }
    }
    if (letter_count < 3 || width > max_width || height < 2.5f * width) {
      return std::nullopt;
    }
    // Letters of one rotated word touch. A few points is the next short word
    // or a run of marks. A full line of body text is farther and stays a wrap.
    // Spell the word in stream order: overlapping boxes make a Y sort swap
    // neighbors (صلات → صالت).
    std::vector<Item> stacked;
    stacked.reserve(column.items.size());
    for (const Item& item : column.items) {
      if (item.unicode != L' ' && item.unicode != L'\t') {
        stacked.push_back(item);
      }
    }
    std::sort(stacked.begin(), stacked.end(),
              [](const Item& a, const Item& b) { return a.bottom < b.bottom; });
    std::vector<size_t> break_before;
    float prev_top = stacked.front().top;
    for (size_t i = 1; i < stacked.size(); ++i) {
      const float gap = stacked[i].bottom - prev_top;
      if (gap > kStackedWordGap) {
        return std::nullopt;
      }
      const bool both_letters =
          is_letter(stacked[i].unicode) && is_letter(stacked[i - 1].unicode);
      const bool both_digits =
          is_digit(stacked[i].unicode) && is_digit(stacked[i - 1].unicode);
      // Wrapped prose leaves a couple of points between lines. A rotated
      // word's letters touch, so that gap is not a header and stays a wrap.
      // A mark run (****) sits just above the word and does take a space.
      auto is_mark = [](wchar_t ch) {
        return ch == L'*' || ch == 0x066D || ch == 0x2217;
      };
      // Page 21: ٥ and ٠ sit 1.9 pt apart. Eastern digits fall inside the
      // Arabic letter range, and that gap is not a word boundary.
      if (both_digits) {
        if (gap > kStackedLooseGap) {
          return std::nullopt;
        }
        prev_top = std::max(prev_top, stacked[i].top);
        continue;
      }
      if (both_letters && gap > kStackedLetterGap) {
        // Several tall stacks are a rotated header. Each column already had
        // to be a narrow stack, so a loose letter gap is not a prose wrap.
        const bool stacked_header =
            columns.size() >= 2 && gap <= kStackedLooseGap;
        if (!stacked_header) {
          return std::nullopt;
        }
        // The word space is often a hairline that misses the cell. The gap
        // itself is the boundary: جزئية / مقابل, ضمانات / أو.
        word_gap = true;
        break_before.push_back(stacked[i].index);
      }
      if (!both_letters && gap > kStackedLetterGap &&
          (is_mark(stacked[i].unicode) || is_mark(stacked[i - 1].unicode))) {
        word_gap = true;
        break_before.push_back(stacked[i].index);
      } else if (!both_letters && gap > kStackedLetterGap) {
        return std::nullopt;
      }
      prev_top = std::max(prev_top, stacked[i].top);
    }
    std::sort(column.items.begin(), column.items.end(),
              [](const Item& a, const Item& b) { return a.index < b.index; });
    WideString word;
    for (const Item& item : column.items) {
      if (item.unicode == L' ' || item.unicode == L'\t') {
        if (!word.IsEmpty() && word.Back() != L' ') {
          word += L' ';
        }
        continue;
      }
      if (std::find(break_before.begin(), break_before.end(), item.index) !=
              break_before.end() &&
          !word.IsEmpty() && word.Back() != L' ') {
        word += L' ';
      }
      word += item.unicode;
    }
    column_text.push_back(word);
  }
  // One touching stack is a single word and stays on the index-order path.
  if (columns.size() < 2 && !word_gap) {
    return std::nullopt;
  }
  const bool rtl = arabic > latin;
  std::vector<size_t> order(columns.size());
  std::iota(order.begin(), order.end(), 0);
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    const float ax = (columns[a].x_lo + columns[a].x_hi) * 0.5f;
    const float bx = (columns[b].x_lo + columns[b].x_hi) * 0.5f;
    return rtl ? ax > bx : ax < bx;
  });
  WideString text;
  for (size_t index : order) {
    if (!text.IsEmpty()) {
      text += L' ';
    }
    text += column_text[index];
  }
  text.TrimWhitespace();
  return text;
}

bool IsLatinWordChar(wchar_t ch) {
  return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z') ||
         ch == L'-' || ch == L'\'' || ch == 0x2019;
}

// LEG-068: a kGenerated space whose ink sits on the next condensed Latin
// glyph is kerning, not a word boundary. Real word spaces are wider than
// about a third of the letter height, and stream spaces are not kGenerated.
std::vector<MarkdownChar> DropCondensedGeneratedSpaces(
    std::vector<MarkdownChar> glyphs) {
  std::vector<MarkdownChar> kept;
  kept.reserve(glyphs.size());
  for (size_t i = 0; i < glyphs.size(); ++i) {
    const MarkdownChar& ch = glyphs[i];
    if (ch.unicode == L' ' &&
        ch.char_type == CPDF_TextPage::CharType::kGenerated) {
      const MarkdownChar* prev = nullptr;
      const MarkdownChar* next = nullptr;
      for (size_t j = kept.size(); j > 0; --j) {
        if (kept[j - 1].unicode != L' ' && kept[j - 1].unicode != L'\t') {
          prev = &kept[j - 1];
          break;
        }
      }
      for (size_t j = i + 1; j < glyphs.size(); ++j) {
        if (glyphs[j].unicode != L' ' && glyphs[j].unicode != L'\t') {
          next = &glyphs[j];
          break;
        }
      }
      const bool prev_letter = (prev && ((prev->unicode >= L'A' &&
                                        prev->unicode <= L'Z') ||
                                       (prev->unicode >= L'a' &&
                                        prev->unicode <= L'z')));
      const bool next_letter = (next && ((next->unicode >= L'A' &&
                                        next->unicode <= L'Z') ||
                                       (next->unicode >= L'a' &&
                                        next->unicode <= L'z')));
      if (prev && next && IsLatinWordChar(prev->unicode) &&
          IsLatinWordChar(next->unicode) && (prev_letter || next_letter)) {
        const CFX_FloatRect prev_box = NormalizeRect(prev->char_box);
        const CFX_FloatRect next_box = NormalizeRect(next->char_box);
        const float gap = next_box.left > prev_box.right
                              ? next_box.left - prev_box.right
                              : 0.f;
        const float height = std::max(prev_box.Height(), next_box.Height());
        if (height > 0.f && gap < height * 0.35f) {
          continue;
        }
      }
    }
    kept.push_back(ch);
  }
  return kept;
}

// LEG-067: a rotated "9 = (1 8+6+5+3+)" keeps stream order, which strands the
// bottom digit next to the parenthesis. The terms inside the parentheses are
// one vertical column; reading that column from the top puts them back.
std::optional<WideString> ReadVerticalFormula(
    const std::vector<MarkdownChar>& glyphs) {
  struct Tok {
    wchar_t unicode;
    float x;
    float y;
    size_t index;
  };
  std::vector<Tok> toks;
  int pluses = 0;
  int digits = 0;
  bool has_eq = false;
  bool has_open = false;
  bool has_close = false;
  for (const MarkdownChar& ch : glyphs) {
    if (ch.unicode == L' ' || ch.unicode == L'\t') {
      continue;
    }
    const CFX_FloatRect box = NormalizeRect(ch.char_box);
    toks.push_back({ch.unicode, (box.left + box.right) * 0.5f,
                    (box.bottom + box.top) * 0.5f, ch.index});
    if (ch.unicode == L'+') {
      ++pluses;
    } else if (ch.unicode >= L'0' && ch.unicode <= L'9') {
      ++digits;
    } else if (ch.unicode == L'=') {
      has_eq = true;
    } else if (ch.unicode == L'(') {
      has_open = true;
    } else if (ch.unicode == L')') {
      has_close = true;
    }
  }
  if (!has_eq || !has_open || !has_close || pluses < 1 || digits < 2 ||
      toks.size() < 6) {
    return std::nullopt;
  }
  float x_lo = toks.front().x;
  float x_hi = toks.front().x;
  size_t open_at = 0;
  size_t close_at = 0;
  for (size_t i = 0; i < toks.size(); ++i) {
    x_lo = std::min(x_lo, toks[i].x);
    x_hi = std::max(x_hi, toks[i].x);
    if (toks[i].unicode == L'(') {
      open_at = i;
    } else if (toks[i].unicode == L')') {
      close_at = i;
    }
  }
  if (x_hi - x_lo > kVerticalWordXTol || toks[open_at].index >= toks[close_at].index) {
    return std::nullopt;
  }
  std::vector<Tok> prefix;
  std::vector<Tok> interior;
  for (const Tok& tok : toks) {
    if (tok.index < toks[open_at].index) {
      prefix.push_back(tok);
    } else if (tok.index > toks[open_at].index &&
               tok.index < toks[close_at].index) {
      interior.push_back(tok);
    }
  }
  if (prefix.empty() || interior.empty()) {
    return std::nullopt;
  }
  std::sort(prefix.begin(), prefix.end(),
            [](const Tok& a, const Tok& b) { return a.index < b.index; });
  std::sort(interior.begin(), interior.end(),
            [](const Tok& a, const Tok& b) { return a.y > b.y; });
  WideString text;
  for (const Tok& tok : prefix) {
    if (tok.unicode == L'=' && !text.IsEmpty() && text.Back() != L' ') {
      text += L' ';
    }
    text += tok.unicode;
    if (tok.unicode == L'=') {
      text += L' ';
    }
  }
  text += L'(';
  for (const Tok& tok : interior) {
    text += tok.unicode;
  }
  text += L')';
  return text;
}

// LEG-059: assemble one cell from its glyphs in text-page order. Do not
// reorder by ink-box center: caps and ascenders sit higher than x-height
// letters on the same baseline (Secret → Stecre).
// LEG-061: one glyph per baseline at the same X is a vertical word — no break.
// LEG-050: two or more glyphs, then a lower baseline, is a wrap. A full band
// jump becomes a newline (AB<br>CD). A smaller drop that returns to the left
// margin gains a space so "dinar" and "nettes" do not glue.
WideString AssembleCellFromGlyphs(std::vector<MarkdownChar> glyphs) {
  if (glyphs.empty()) {
    return WideString();
  }
  glyphs = DropCondensedGeneratedSpaces(std::move(glyphs));
  if (std::optional<WideString> formula = ReadVerticalFormula(glyphs)) {
    return *formula;
  }

  std::vector<float> heights;
  heights.reserve(glyphs.size());
  for (const MarkdownChar& ch : glyphs) {
    if (ch.unicode == L' ' || ch.unicode == L'\t') {
      continue;
    }
    const CFX_FloatRect box = NormalizeRect(ch.char_box);
    heights.push_back(std::max(0.1f, box.Height()));
  }
  float median_h = kMinBandJump;
  if (!heights.empty()) {
    std::nth_element(
        heights.begin(),
        heights.begin() + static_cast<std::ptrdiff_t>(heights.size() / 2),
        heights.end());
    median_h = heights[heights.size() / 2];
  }
  const float band_jump =
      std::max(kMinBandJump, median_h * kStackedBandJumpRatio);
  // A horizontal wrap is about a full glyph. A smaller jump is the same
  // baseline (ascenders) unless the next glyph returns to the line start.
  const float wrap_jump = std::max(band_jump, median_h * 0.75f);

  // LEG-061: a cell whose ink is a narrow vertical stack is one word. Line
  // breaks belong to a wide cell, where a lower baseline is a real wrap.
  float min_x = std::numeric_limits<float>::max();
  float max_x = std::numeric_limits<float>::lowest();
  float min_y = std::numeric_limits<float>::max();
  float max_y = std::numeric_limits<float>::lowest();
  for (const MarkdownChar& ch : glyphs) {
    if (ch.unicode == L' ' || ch.unicode == L'\t') {
      continue;
    }
    const CFX_FloatRect box = NormalizeRect(ch.char_box);
    min_x = std::min(min_x, box.left);
    max_x = std::max(max_x, box.right);
    min_y = std::min(min_y, box.bottom);
    max_y = std::max(max_y, box.top);
  }
  const float x_span = max_x - min_x;
  const float y_span = max_y - min_y;
  // One glyph wide. Two letters side by side (AB over CD) are wider than this
  // and keep their line break.
  const bool vertical_word =
      y_span > 3.f * std::max(x_span, 1.f) &&
      x_span <= std::max(20.f, median_h * 1.6f);
  // Two rotated words can still fit inside the single-stack width. Split
  // those before the index-order concatenation glues them.
  if (std::optional<WideString> columns =
          ReadSideBySideVerticalWords(glyphs, median_h)) {
    return *columns;
  }
  if (vertical_word) {
    WideString stacked;
    for (const MarkdownChar& ch : glyphs) {
      if (ch.unicode == L' ' || ch.unicode == L'\t') {
        if (!stacked.IsEmpty() && stacked.Back() != L' ') {
          stacked += L' ';
        }
        continue;
      }
      stacked += ch.unicode;
    }
    stacked.TrimWhitespace();
    return stacked;
  }

  WideString cell;
  float run_y = 0.f;
  float run_x = 0.f;
  float last_x = 0.f;
  size_t run_count = 0;
  bool has_run = false;
  for (const MarkdownChar& ch : glyphs) {
    if (ch.unicode == L' ' || ch.unicode == L'\t') {
      if (!cell.IsEmpty() && cell.Back() != L' ' && cell.Back() != L'\n') {
        cell += L' ';
      }
      continue;
    }
    const CFX_FloatRect box = NormalizeRect(ch.char_box);
    const float x = (box.left + box.right) * 0.5f;
    const float y = (box.bottom + box.top) * 0.5f;
    if (!has_run) {
      has_run = true;
      run_y = y;
      run_x = x;
      last_x = x;
      run_count = 1;
      cell += ch.unicode;
      continue;
    }
    const float dy = fabsf(y - run_y);
    // A vertical word stays in one column. A horizontal line spreads in X,
    // so last_x leaves run_x and the next baseline is a real wrap.
    const bool column_aligned = fabsf(last_x - run_x) <= kVerticalWordXTol &&
                                fabsf(x - run_x) <= kVerticalWordXTol;
    const bool returned_to_start = fabsf(x - run_x) <= kVerticalWordXTol &&
                                   last_x > run_x + kVerticalWordXTol;
    if (column_aligned && dy > band_jump) {
      cell += ch.unicode;
      run_y = y;
      last_x = x;
      run_count = 1;
      continue;
    }
    if (dy <= band_jump) {
      // Same baseline, including a cap or ascender. A small drop that returns
      // to this run's starting X is a wrap the band threshold would otherwise
      // glue (LEG-050). Stepping left one letter, as Arabic does, is not.
      const bool small_wrap =
          run_count >= 2 && (run_y - y) > kSmallWrapDrop && returned_to_start;
      if (small_wrap) {
        if (!cell.IsEmpty() && cell.Back() != L' ' && cell.Back() != L'\n') {
          cell += L' ';
        }
        if (!cell.IsEmpty() && cell.Back() != L'\n') {
          cell += L'\n';
        }
        run_y = y;
        run_x = x;
        run_count = 1;
      } else {
        ++run_count;
      }
      cell += ch.unicode;
      last_x = x;
      continue;
    }
    // Below the baseline band. Break only for a full line wrap, or for a
    // smaller drop that has returned to the start of the line.
    const bool full_wrap = dy > wrap_jump;
    const bool short_wrap =
        returned_to_start && (run_y - y) > kSmallWrapDrop;
    if (full_wrap || short_wrap) {
      while (!cell.IsEmpty() && cell.Back() == L' ') {
        cell = cell.Substr(0, cell.GetLength() - 1);
      }
      if (short_wrap && !full_wrap && !cell.IsEmpty() && cell.Back() != L' ' &&
          cell.Back() != L'\n') {
        cell += L' ';
      }
      if (!cell.IsEmpty() && cell.Back() != L'\n') {
        cell += L'\n';
      }
      run_y = y;
      run_x = x;
      run_count = 1;
    } else {
      ++run_count;
    }
    cell += ch.unicode;
    last_x = x;
  }
  cell.TrimWhitespace();
  return cell;
}

// When a table mixes Arabic and Latin in the same cells (bilingual TOC
// headers), rebuild each row by script: Latin → leftmost Latin-role column,
// Arabic → rightmost Arabic-role column, digits → middle/neutral.
// LEG-059: only for narrow grids (cols <= 3); wide form tables keep geometry.
void RebuildMixedScriptRows(
    std::vector<std::vector<WideString>>* grid,
    const std::vector<std::vector<MarkdownChar>>& row_chars) {
  if (!grid || grid->empty() || (*grid)[0].empty()) {
    return;
  }
  const size_t cols = (*grid)[0].size();
  if (cols > kMaxMixedScriptRebuildCols) {
    return;
  }
  bool any_mixed = false;
  for (const auto& row : *grid) {
    for (const WideString& cell : row) {
      if (CellIsMixedScript(cell)) {
        any_mixed = true;
        break;
      }
    }
    if (any_mixed) {
      break;
    }
  }
  if (!any_mixed) {
    return;
  }

  size_t latin_col = 0;
  size_t arabic_col = cols - 1;
  size_t digit_col = cols >= 3 ? cols / 2 : 0;
  if (cols == 3) {
    latin_col = 0;
    digit_col = 1;
    arabic_col = 2;
  }

  for (size_t r = 0; r < grid->size() && r < row_chars.size(); ++r) {
    bool row_mixed = false;
    for (const WideString& cell : (*grid)[r]) {
      if (CellIsMixedScript(cell)) {
        row_mixed = true;
        break;
      }
    }
    // Only rewrite rows that actually mix scripts; leave clean body rows.
    if (!row_mixed) {
      continue;
    }

    std::vector<WideString> rebuilt(cols);
    float last_y_lat = 0.f;
    float last_y_ar = 0.f;
    float last_y_dig = 0.f;
    bool has_lat = false;
    bool has_ar = false;
    bool has_dig = false;
    auto append = [&](size_t col, wchar_t ch, float y, float& last_y,
                      bool& has_y) {
      WideString& cell = rebuilt[col];
      // Only treat a clear baseline band change as a word break (~0.4 em of
      // a 10pt line); same-line Arabic letters must not gain spaces.
      if (has_y && fabsf(y - last_y) > 4.0f && !cell.IsEmpty() &&
          cell.Back() != L' ') {
        cell += L' ';
      }
      if ((ch == L' ' || ch == L'\t')) {
        if (!cell.IsEmpty() && cell.Back() != L' ') {
          cell += L' ';
        }
        return;
      }
      cell += ch;
      last_y = y;
      has_y = true;
    };

    for (const MarkdownChar& ch : row_chars[r]) {
      const CFX_FloatRect box = NormalizeRect(ch.char_box);
      const float y = (box.bottom + box.top) * 0.5f;
      if (IsLatinLetter(ch.unicode)) {
        append(latin_col, ch.unicode, y, last_y_lat, has_lat);
      } else if (IsArabicLetter(ch.unicode)) {
        append(arabic_col, ch.unicode, y, last_y_ar, has_ar);
      } else if ((ch.unicode >= L'0' && ch.unicode <= L'9') ||
                 (ch.unicode >= 0x0660 && ch.unicode <= 0x0669)) {
        append(digit_col, ch.unicode, y, last_y_dig, has_dig);
      } else if (IsDigitOrNeutral(ch.unicode)) {
        // Attach neutrals to the nearest active script column; prefer Arabic
        // for tatweel, else last written column by x.
        if (ch.unicode == 0x0640 || has_ar) {
          append(arabic_col, ch.unicode, y, last_y_ar, has_ar);
        } else if (has_lat) {
          append(latin_col, ch.unicode, y, last_y_lat, has_lat);
        } else {
          append(digit_col, ch.unicode, y, last_y_dig, has_dig);
        }
      }
    }
    for (size_t c = 0; c < cols; ++c) {
      rebuilt[c].TrimWhitespace();
    }
    (*grid)[r] = std::move(rebuilt);
  }
}

int FindIndex(const std::vector<float>& levels,
              float value,
              float tol,
              bool increasing) {
  for (size_t i = 0; i + 1 < levels.size(); ++i) {
    const float lo = increasing ? levels[i] : levels[i + 1];
    const float hi = increasing ? levels[i + 1] : levels[i];
    if (value >= lo - tol && value <= hi + tol) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// Column that contains the largest share of |box|. A glyph whose center falls
// in a hairline cut stays with the wider neighbor (LEG-039).
int ColumnByMaxOverlap(const CFX_FloatRect& box,
                       const std::vector<float>& v_levels) {
  const float left = std::min(box.left, box.right);
  const float right = std::max(box.left, box.right);
  int best = -1;
  float best_overlap = 0.f;
  float best_width = -1.f;
  for (size_t c = 0; c + 1 < v_levels.size(); ++c) {
    const float lo = v_levels[c];
    const float hi = v_levels[c + 1];
    const float overlap = std::min(right, hi) - std::max(left, lo);
    if (overlap <= 0.f) {
      continue;
    }
    const float width = hi - lo;
    if (overlap > best_overlap + 0.01f ||
        (fabsf(overlap - best_overlap) <= 0.01f && width > best_width)) {
      best = static_cast<int>(c);
      best_overlap = overlap;
      best_width = width;
    }
  }
  return best;
}

bool CharInsideBounds(const MarkdownChar& ch, const CFX_FloatRect& bounds) {
  const CFX_PointF c = CharCenterPageSpace(ch);
  return c.x >= bounds.left - kCellInsetTol &&
         c.x <= bounds.right + kCellInsetTol &&
         c.y >= bounds.bottom - kCellInsetTol &&
         c.y <= bounds.top + kCellInsetTol;
}

// Drop vertical bands narrower than kSpacerColumnMaxWidth when no glyph's
// majority overlap lands in them. Remap cell origins onto the surviving
// columns. A wide empty band is a blank field and is kept (LEG-063).
cpdf_textpage_table_frame::RuledCellGrid DropSpacerColumns(
    cpdf_textpage_table_frame::RuledCellGrid grid,
    const std::vector<MarkdownChar>& chars,
    const CFX_FloatRect& bounds) {
  if (grid.v_levels.size() < 3) {
    return grid;
  }
  const size_t cols = grid.v_levels.size() - 1;
  std::vector<bool> occupied(cols, false);
  for (const MarkdownChar& ch : chars) {
    if (IsSkippableChar(ch) || !CharInsideBounds(ch, bounds)) {
      continue;
    }
    const int col =
        ColumnByMaxOverlap(NormalizeRect(ch.char_box), grid.v_levels);
    if (col >= 0) {
      occupied[static_cast<size_t>(col)] = true;
    }
  }
  std::vector<bool> drop(cols, false);
  bool any = false;
  for (size_t c = 0; c < cols; ++c) {
    const float width = grid.v_levels[c + 1] - grid.v_levels[c];
    if (width < kSpacerColumnMaxWidth && !occupied[c]) {
      drop[c] = true;
      any = true;
    }
  }
  if (!any) {
    return grid;
  }

  std::vector<int> new_index(cols, -1);
  std::vector<float> new_v;
  int next = 0;
  for (size_t c = 0; c < cols; ++c) {
    if (drop[c]) {
      continue;
    }
    if (new_v.empty()) {
      new_v.push_back(grid.v_levels[c]);
    }
    new_v.push_back(grid.v_levels[c + 1]);
    new_index[c] = next++;
  }
  if (new_v.size() < 2) {
    return grid;
  }

  std::vector<cpdf_textpage_table_frame::RuledCell> new_cells;
  new_cells.reserve(grid.cells.size());
  for (const auto& cell : grid.cells) {
    const size_t span_end = std::min(cols, cell.col + cell.colspan);
    int first = -1;
    size_t count = 0;
    for (size_t c = cell.col; c < span_end; ++c) {
      if (new_index[c] < 0) {
        continue;
      }
      if (first < 0) {
        first = new_index[c];
      }
      ++count;
    }
    if (count == 0 || first < 0) {
      continue;
    }
    cpdf_textpage_table_frame::RuledCell kept = cell;
    kept.col = static_cast<size_t>(first);
    kept.colspan = count;
    new_cells.push_back(kept);
  }
  grid.v_levels = std::move(new_v);
  grid.cells = std::move(new_cells);
  return grid;
}

using CellGrid = std::vector<std::vector<WideString>>;
using CharGrid = std::vector<std::vector<MarkdownChar>>;
using GlyphGrid = std::vector<std::vector<std::vector<MarkdownChar>>>;

struct CellAssignment {
  GlyphGrid cell_glyphs;
  CharGrid row_chars;
  size_t arabic_letters = 0;
  size_t latin_letters = 0;
};

size_t FindFirstNonEmptyRow(const CellGrid& grid, size_t rows, size_t cols) {
  for (size_t r = 0; r + 1 < rows; ++r) {
    for (size_t c = 0; c < cols; ++c) {
      if (!grid[r][c].IsEmpty()) {
        return r;
      }
    }
  }
  return rows > 0 ? rows - 1 : 0;
}

void TrimLeadingEmptyRows(CellGrid& grid, CharGrid& row_chars, size_t cols) {
  const size_t rows = grid.size();
  if (rows <= 1 || cols == 0) {
    return;
  }

  const size_t header_row = FindFirstNonEmptyRow(grid, rows, cols);
  if (header_row == 0) {
    return;
  }

  CellGrid trimmed;
  CharGrid trimmed_chars;
  trimmed.reserve(rows - header_row);
  trimmed_chars.reserve(rows - header_row);

  for (size_t r = header_row; r < rows; ++r) {
    trimmed.push_back(std::move(grid[r]));
    trimmed_chars.push_back(std::move(row_chars[r]));
  }

  grid = std::move(trimmed);
  row_chars = std::move(trimmed_chars);
}

CellAssignment AssignCharsToCells(const std::vector<MarkdownChar>& chars,
                                  const CFX_FloatRect& bounds,
                                  const std::vector<float>& h_levels,
                                  const std::vector<float>& v_levels,
                                  std::vector<bool>* consumed,
                                  size_t* first_char_index) {
  const size_t rows = h_levels.size() - 1;
  const size_t cols = v_levels.size() - 1;
  CellAssignment assigned;
  assigned.cell_glyphs.assign(rows, std::vector<std::vector<MarkdownChar>>(cols));
  assigned.row_chars.resize(rows);

  for (const MarkdownChar& ch : chars) {
    if (IsSkippableChar(ch)) {
      continue;
    }
    const CFX_FloatRect box = NormalizeRect(ch.char_box);
    const CFX_PointF c = CharCenterPageSpace(ch);
    if (!CharInsideBounds(ch, bounds)) {
      continue;
    }

    // h_levels are top→bottom (descending); v_levels are left→right (ascending).
    // Columns use the band that holds most of the glyph, so a box straddling
    // a dropped hairline does not follow its center into that sliver.
    const int row = FindIndex(h_levels, c.y, kCellInsetTol, /*increasing=*/false);
    int col = ColumnByMaxOverlap(box, v_levels);
    if (col < 0) {
      col = FindIndex(v_levels, c.x, kCellInsetTol, /*increasing=*/true);
    }
    if (row < 0 || col < 0) {
      continue;
    }
    if (IsArabicLetter(ch.unicode)) {
      ++assigned.arabic_letters;
    } else if (IsLatinLetter(ch.unicode)) {
      ++assigned.latin_letters;
    }

    if (consumed) {
      if (consumed->size() <= ch.index) {
        consumed->resize(ch.index + 1, false);
      }
      (*consumed)[ch.index] = true;
    }
    if (first_char_index) {
      *first_char_index = std::min(*first_char_index, ch.index);
    }
    assigned.row_chars[static_cast<size_t>(row)].push_back(ch);
    assigned.cell_glyphs[static_cast<size_t>(row)][static_cast<size_t>(col)]
        .push_back(ch);
  }
  return assigned;
}

// LEG-039 / LEG-050: a continuous run whose boxes touch across a vertical
// rule is one phrase (a word cut by a narrow column, or a formula that
// crosses into the next amount column). Move it into the first glyph's
// column and widen that cell so the tail is not a separate <td>.
constexpr float kCrossedRunGap = 3.0f;

float BoxGapX(const CFX_FloatRect& a, const CFX_FloatRect& b) {
  if (a.right < b.left) {
    return b.left - a.right;
  }
  if (b.right < a.left) {
    return a.left - b.right;
  }
  return 0.f;
}

void AbsorbCrossedRuns(cpdf_textpage_table_frame::RuledCellGrid* topology,
                       GlyphGrid* cell_glyphs) {
  if (!topology || !cell_glyphs || cell_glyphs->empty() ||
      (*cell_glyphs)[0].empty()) {
    return;
  }
  const size_t rows = cell_glyphs->size();
  const size_t cols = (*cell_glyphs)[0].size();
  for (size_t r = 0; r < rows; ++r) {
    struct GlyphRef {
      size_t col = 0;
      size_t index = 0;
      CFX_FloatRect box;
    };
    std::vector<GlyphRef> refs;
    for (size_t c = 0; c < cols; ++c) {
      for (const MarkdownChar& ch : (*cell_glyphs)[r][c]) {
        if (ch.unicode == L' ' || ch.unicode == L'\t') {
          continue;
        }
        refs.push_back(
            GlyphRef{c, ch.index, NormalizeRect(ch.char_box)});
      }
    }
    if (refs.size() < 2) {
      continue;
    }
    std::sort(refs.begin(), refs.end(),
              [](const GlyphRef& a, const GlyphRef& b) {
                return a.index < b.index;
              });
    // Only the glyphs that touch across the rule move. The rest of each
    // column stays, so a nearby line is not pulled into the phrase.
    std::vector<size_t> dest_of(refs.size());
    for (size_t i = 0; i < refs.size(); ++i) {
      dest_of[i] = refs[i].col;
    }
    bool crossed = false;
    size_t chain_start = 0;
    auto flush_chain = [&](size_t end) {
      if (end <= chain_start) {
        return;
      }
      size_t anchor = refs[chain_start].col;
      size_t far_col = anchor;
      for (size_t k = chain_start; k < end; ++k) {
        anchor = std::min(anchor, refs[k].col);
        far_col = std::max(far_col, refs[k].col);
      }
      if (anchor == far_col) {
        return;
      }
      crossed = true;
      for (size_t k = chain_start; k < end; ++k) {
        dest_of[k] = anchor;
      }
      for (auto& cell : topology->cells) {
        if (cell.row != r || cell.rowspan != 1) {
          continue;
        }
        if (cell.col <= anchor && anchor < cell.col + cell.colspan) {
          const size_t end_col = cell.col + cell.colspan - 1;
          if (far_col > end_col) {
            cell.colspan = far_col - cell.col + 1;
          }
          break;
        }
      }
    };
    for (size_t i = 1; i <= refs.size(); ++i) {
      bool same_run = i < refs.size();
      if (same_run) {
        const CFX_FloatRect& prev = refs[i - 1].box;
        const CFX_FloatRect& next = refs[i].box;
        const float prev_y = (prev.bottom + prev.top) * 0.5f;
        const float next_y = (next.bottom + next.top) * 0.5f;
        const float band = std::max(3.f, std::min(prev.Height(), next.Height()) * 0.6f);
        same_run = refs[i].index <= refs[i - 1].index + 2 &&
                   BoxGapX(prev, next) <= kCrossedRunGap &&
                   fabsf(prev_y - next_y) <= band;
      }
      if (!same_run) {
        flush_chain(i);
        chain_start = i;
      }
    }
    if (!crossed) {
      continue;
    }
    std::vector<std::vector<MarkdownChar>> moved(cols);
    for (size_t c = 0; c < cols; ++c) {
      for (const MarkdownChar& ch : (*cell_glyphs)[r][c]) {
        size_t dest = c;
        if (ch.unicode != L' ' && ch.unicode != L'\t') {
          for (size_t i = 0; i < refs.size(); ++i) {
            if (refs[i].index == ch.index && refs[i].col == c) {
              dest = dest_of[i];
              break;
            }
          }
        }
        moved[dest].push_back(ch);
      }
    }
    for (std::vector<MarkdownChar>& col : moved) {
      std::stable_sort(col.begin(), col.end(),
                       [](const MarkdownChar& a, const MarkdownChar& b) {
                         return a.index < b.index;
                       });
    }
    (*cell_glyphs)[r] = std::move(moved);
    std::vector<cpdf_textpage_table_frame::RuledCell> kept;
    kept.reserve(topology->cells.size());
    for (const auto& cell : topology->cells) {
      if (cell.row == r && cell.rowspan == 1) {
        bool covered = false;
        for (const auto& origin : topology->cells) {
          if (&origin == &cell || origin.row != r || origin.rowspan != 1) {
            continue;
          }
          if (origin.col < cell.col &&
              origin.col + origin.colspan >= cell.col + cell.colspan) {
            covered = true;
            break;
          }
        }
        bool empty = true;
        for (size_t dc = 0; dc < cell.colspan && empty; ++dc) {
          const size_t cc = cell.col + dc;
          if (cc < cols && !(*cell_glyphs)[r][cc].empty()) {
            empty = false;
          }
        }
        if (covered && empty) {
          continue;
        }
      }
      kept.push_back(cell);
    }
    topology->cells = std::move(kept);
  }
}

size_t InkGlyphCount(const std::vector<MarkdownChar>& glyphs) {
  size_t count = 0;
  for (const MarkdownChar& ch : glyphs) {
    if (ch.unicode != L' ' && ch.unicode != L'\t') {
      ++count;
    }
  }
  return count;
}

// A slide underline set quantizes into many columns, then missing interior
// walls collapse them into one spanned cell. That cell is the whole page of
// prose, not a table. A real grid has several cells that each hold text.
bool IsSparseOneCellSlide(
    const cpdf_textpage_table_frame::RuledCellGrid& topology,
    const GlyphGrid& cell_glyphs) {
  if (cell_glyphs.empty() || cell_glyphs[0].empty()) {
    return false;
  }
  const size_t rows = cell_glyphs.size();
  const size_t cols = cell_glyphs[0].size();
  constexpr size_t kWideColumnMin = 8;
  if (cols < kWideColumnMin) {
    return false;
  }
  size_t total = 0;
  size_t max_in_cell = 0;
  size_t ink_cells = 0;
  size_t dominant_span_cols = 0;
  for (const cpdf_textpage_table_frame::RuledCell& cell : topology.cells) {
    size_t count = 0;
    for (size_t dr = 0; dr < cell.rowspan; ++dr) {
      for (size_t dc = 0; dc < cell.colspan; ++dc) {
        const size_t rr = cell.row + dr;
        const size_t cc = cell.col + dc;
        if (rr < rows && cc < cols) {
          count += InkGlyphCount(cell_glyphs[rr][cc]);
        }
      }
    }
    total += count;
    if (count > 0) {
      ++ink_cells;
    }
    if (count > max_in_cell) {
      max_in_cell = count;
      dominant_span_cols = cell.colspan;
    }
  }
  if (total == 0 || ink_cells == 0 || ink_cells > 2) {
    return false;
  }
  // The ink cell has to cover most of the width. A notes column does not.
  if (dominant_span_cols * 4 < cols * 3) {
    return false;
  }
  return max_in_cell * 5 >= total * 4;
}

}  // namespace

namespace {

bool CellLineIsDigits(WideString text) {
  text.TrimWhitespace();
  if (text.IsEmpty()) {
    return false;
  }
  for (size_t i = 0; i < text.GetLength(); ++i) {
    const wchar_t ch = text[i];
    if (!((ch >= L'0' && ch <= L'9') || (ch >= 0x0660 && ch <= 0x0669))) {
      return false;
    }
  }
  return true;
}

int UnclosedOpens(const WideString& text) {
  int balance = 0;
  for (size_t i = 0; i < text.GetLength(); ++i) {
    if (text[i] == L'(' || text[i] == L'[') {
      ++balance;
    } else if ((text[i] == L')' || text[i] == L']') && balance > 0) {
      --balance;
    }
  }
  return balance;
}

// LEG-062: a period or a parenthesis that wrapped onto its own line inside a
// cell belongs to the neighboring text. "(<br>14<br>)" is one token.
WideString JoinDetachedCellPunctuation(WideString cell) {
  std::vector<WideString> lines;
  WideString current;
  for (size_t i = 0; i < cell.GetLength(); ++i) {
    if (cell[i] == L'\n') {
      lines.push_back(current);
      current = WideString();
      continue;
    }
    current += cell[i];
  }
  lines.push_back(current);

  std::vector<WideString> joined;
  for (size_t i = 0; i < lines.size(); ++i) {
    WideString trimmed = lines[i];
    trimmed.TrimWhitespace();
    if ((trimmed == L"." || trimmed == WideString(wchar_t{0x06d4})) &&
        !joined.empty()) {
      joined.back() += trimmed;
      continue;
    }
    if (trimmed == L"(" && i + 2 < lines.size()) {
      WideString mid = lines[i + 1];
      mid.TrimWhitespace();
      WideString end = lines[i + 2];
      end.TrimWhitespace();
      if (CellLineIsDigits(mid) && end == L")") {
        WideString token = L"(";
        token += mid;
        token += L")";
        joined.push_back(token);
        i += 2;
        continue;
      }
    }
    if (trimmed == L")" && !joined.empty() &&
        UnclosedOpens(joined.back()) > 0) {
      joined.back() += L")";
      continue;
    }
    joined.push_back(lines[i]);
  }
  WideString out;
  for (size_t i = 0; i < joined.size(); ++i) {
    if (i > 0) {
      out += L'\n';
    }
    out += joined[i];
  }
  return out;
}

}  // namespace

bool BuildRuledTable(const cpdf_textpage_table_frame::TableFrame& frame,
                     const std::vector<MarkdownChar>& chars,
                     std::vector<bool>* consumed,
                     BuiltRuledTable* out) {
  if (!out) {
    return false;
  }
  *out = BuiltRuledTable();
  if (frame.horizontal_rules.size() < 2 || frame.vertical_rules.size() < 2) {
    return false;
  }

  const CFX_FloatRect bounds = NormalizeRect(frame.bounds);
  cpdf_textpage_table_frame::RuledCellGrid topology =
      cpdf_textpage_table_frame::BuildRuledCellGrid(frame);
  topology = DropSpacerColumns(std::move(topology), chars, bounds);
  if (topology.h_levels.size() < 2 || topology.v_levels.size() < 2) {
    return false;
  }

  // Probe before consuming characters. A rejected slide stays prose.
  const CellAssignment probe = AssignCharsToCells(
      chars, bounds, topology.h_levels, topology.v_levels, nullptr, nullptr);
  if (IsSparseOneCellSlide(topology, probe.cell_glyphs)) {
    return false;
  }

  const size_t rows = topology.h_levels.size() - 1;
  const size_t cols = topology.v_levels.size() - 1;
  size_t first = std::numeric_limits<size_t>::max();
  CellAssignment assigned =
      AssignCharsToCells(chars, bounds, topology.h_levels, topology.v_levels,
                         consumed, &first);
  AbsorbCrossedRuns(&topology, &assigned.cell_glyphs);
  const bool rtl = assigned.arabic_letters > assigned.latin_letters;

  if (GridHasSpans(topology)) {
    std::vector<WideString> texts(topology.cells.size());
    for (size_t i = 0; i < topology.cells.size(); ++i) {
      const auto& cell = topology.cells[i];
      std::vector<MarkdownChar> glyphs;
      for (size_t dr = 0; dr < cell.rowspan; ++dr) {
        for (size_t dc = 0; dc < cell.colspan; ++dc) {
          const size_t rr = cell.row + dr;
          const size_t cc = cell.col + dc;
          if (rr < assigned.cell_glyphs.size() &&
              cc < assigned.cell_glyphs[rr].size()) {
            glyphs.insert(glyphs.end(), assigned.cell_glyphs[rr][cc].begin(),
                          assigned.cell_glyphs[rr][cc].end());
          }
        }
      }
      std::stable_sort(glyphs.begin(), glyphs.end(),
                       [](const MarkdownChar& a, const MarkdownChar& b) {
                         return a.index < b.index;
                       });
      texts[i] = cpdf_textpage_bidi_order::RepairExtractedParentheses(
          JoinDetachedCellPunctuation(AssembleCellFromGlyphs(std::move(glyphs))));
    }
    out->bounds = bounds;
    out->topology = std::move(topology);
    out->texts = std::move(texts);
    out->first_char_index = first;
    out->rtl = rtl;
    out->html = true;
    return true;
  }

  CellGrid grid(rows, std::vector<WideString>(cols));
  for (size_t r = 0; r < rows; ++r) {
    for (size_t c = 0; c < cols; ++c) {
      grid[r][c] = cpdf_textpage_bidi_order::RepairExtractedParentheses(
          JoinDetachedCellPunctuation(
              AssembleCellFromGlyphs(std::move(assigned.cell_glyphs[r][c]))));
    }
  }

  TrimLeadingEmptyRows(grid, assigned.row_chars, cols);
  RebuildMixedScriptRows(&grid, assigned.row_chars);
  if (rtl) {
    for (std::vector<WideString>& row : grid) {
      std::reverse(row.begin(), row.end());
    }
  }
  out->bounds = bounds;
  out->gfm = EmitGfmTable(grid);
  out->first_char_index = first;
  out->rtl = rtl;
  out->html = false;
  return !out->gfm.IsEmpty();
}

WideString EmitBuiltRuledTable(const BuiltRuledTable& table) {
  if (!table.html) {
    return table.gfm;
  }
  return EmitHtmlTable(table.topology, table.texts, table.rtl);
}

WideString BuildRuledTableMarkdown(
    const cpdf_textpage_table_frame::TableFrame& frame,
    const std::vector<MarkdownChar>& chars,
    std::vector<bool>* consumed,
    size_t* first_char_index) {
  if (first_char_index) {
    *first_char_index = std::numeric_limits<size_t>::max();
  }
  BuiltRuledTable table;
  if (!BuildRuledTable(frame, chars, consumed, &table)) {
    return WideString();
  }
  if (first_char_index) {
    *first_char_index = table.first_char_index;
  }
  return EmitBuiltRuledTable(table);
}

namespace {

bool ParseColumnNumber(const WideString& text, int* value) {
  WideString trimmed = text;
  trimmed.TrimWhitespace();
  if (trimmed.IsEmpty() || !value) {
    return false;
  }
  int parsed = 0;
  for (size_t i = 0; i < trimmed.GetLength(); ++i) {
    const wchar_t ch = trimmed[i];
    int digit = -1;
    if (ch >= L'0' && ch <= L'9') {
      digit = ch - L'0';
    } else if (ch >= 0x0660 && ch <= 0x0669) {
      digit = ch - 0x0660;
    } else if (ch >= 0x06F0 && ch <= 0x06F9) {
      digit = ch - 0x06F0;
    }
    if (digit < 0) {
      return false;
    }
    parsed = parsed * 10 + digit;
  }
  *value = parsed;
  return true;
}

// Column numbers in reading order. Arabic tables read the rightmost column
// first. Returns false unless every first-row cell is one number and the
// numbers increase by one.
bool ColumnNumberRun(const BuiltRuledTable& table,
                     int* first,
                     int* last) {
  if (!table.html || table.topology.h_levels.size() < 2 ||
      table.topology.v_levels.size() < 2) {
    return false;
  }
  const size_t cols = table.topology.v_levels.size() - 1;
  std::vector<int> owner(cols, -1);
  for (size_t i = 0; i < table.topology.cells.size(); ++i) {
    const auto& cell = table.topology.cells[i];
    if (cell.row != 0 || cell.colspan != 1 || cell.rowspan != 1) {
      if (cell.row == 0) {
        return false;
      }
      continue;
    }
    if (cell.col < cols) {
      owner[cell.col] = static_cast<int>(i);
    }
  }
  int previous = 0;
  for (size_t step = 0; step < cols; ++step) {
    const size_t col = table.rtl ? cols - 1 - step : step;
    if (owner[col] < 0 ||
        static_cast<size_t>(owner[col]) >= table.texts.size()) {
      return false;
    }
    int number = 0;
    if (!ParseColumnNumber(table.texts[static_cast<size_t>(owner[col])],
                           &number)) {
      return false;
    }
    if (step == 0) {
      if (first) {
        *first = number;
      }
    } else if (number != previous + 1) {
      return false;
    }
    previous = number;
  }
  if (last) {
    *last = previous;
  }
  return cols > 0;
}

size_t TableRows(const BuiltRuledTable& table) {
  if (table.topology.h_levels.size() < 2) {
    return 0;
  }
  return table.topology.h_levels.size() - 1;
}

size_t TrailingEmptyRows(const BuiltRuledTable& table) {
  const size_t rows = TableRows(table);
  if (rows == 0 || table.topology.v_levels.size() < 2) {
    return 0;
  }
  const size_t cols = table.topology.v_levels.size() - 1;
  size_t empty = 0;
  for (size_t back = 0; back < rows; ++back) {
    const size_t row = rows - 1 - back;
    bool any = false;
    for (size_t i = 0; i < table.topology.cells.size(); ++i) {
      const auto& cell = table.topology.cells[i];
      if (row < cell.row || row >= cell.row + cell.rowspan) {
        continue;
      }
      if (i < table.texts.size() && !table.texts[i].IsEmpty()) {
        any = true;
        break;
      }
    }
    if (any) {
      break;
    }
    ++empty;
  }
  return empty;
}

// Insert one header row above the trailing empty body. A cell that ended on
// the old last header row grows by one row. A cell that started on that row
// moves down with the body.
void PadHeaderRow(BuiltRuledTable* table, size_t body_rows) {
  const size_t rows = TableRows(*table);
  if (rows <= body_rows + 1) {
    return;
  }
  const size_t last_header = rows - body_rows - 1;
  for (auto& cell : table->topology.cells) {
    if (cell.row > last_header) {
      ++cell.row;
    } else if (cell.row == last_header) {
      ++cell.row;
    } else if (cell.row + cell.rowspan - 1 >= last_header) {
      ++cell.rowspan;
    }
  }
  table->topology.h_levels.push_back(table->topology.h_levels.back());
}

bool ContinuationGeometry(const BuiltRuledTable& upper,
                          const BuiltRuledTable& lower) {
  const CFX_FloatRect& a = upper.bounds;
  const CFX_FloatRect& b = lower.bounds;
  const float gap = a.bottom - b.top;
  if (gap < 2.f || gap > 30.f) {
    return false;
  }
  const float overlap =
      std::min(a.right, b.right) - std::max(a.left, b.left);
  const float narrower = std::min(a.right - a.left, b.right - b.left);
  return narrower > 0.f && overlap * 5.f >= narrower * 4.f;
}

}  // namespace

bool MergeContinuationSlice(BuiltRuledTable* upper,
                            const BuiltRuledTable& lower) {
  if (!upper || !upper->html || !lower.html || upper->rtl != lower.rtl) {
    return false;
  }
  if (!ContinuationGeometry(*upper, lower)) {
    return false;
  }
  int upper_first = 0;
  int upper_last = 0;
  int lower_first = 0;
  int lower_last = 0;
  if (!ColumnNumberRun(*upper, &upper_first, &upper_last) ||
      !ColumnNumberRun(lower, &lower_first, &lower_last) ||
      lower_first != upper_last + 1) {
    return false;
  }
  const size_t body = TrailingEmptyRows(*upper);
  if (body == 0 || body != TrailingEmptyRows(lower)) {
    return false;
  }
  BuiltRuledTable padded_upper = *upper;
  BuiltRuledTable padded_lower = lower;
  size_t rows = std::max(TableRows(padded_upper), TableRows(padded_lower));
  while (TableRows(padded_upper) < rows) {
    const size_t before = TableRows(padded_upper);
    PadHeaderRow(&padded_upper, body);
    if (TableRows(padded_upper) == before) {
      return false;
    }
  }
  while (TableRows(padded_lower) < rows) {
    const size_t before = TableRows(padded_lower);
    PadHeaderRow(&padded_lower, body);
    if (TableRows(padded_lower) == before) {
      return false;
    }
  }

  const size_t upper_cols = padded_upper.topology.v_levels.size() - 1;
  const size_t lower_cols = padded_lower.topology.v_levels.size() - 1;
  // Arabic emission starts at the rightmost column. The upper slice is the
  // earlier column run, so it occupies the high column indices.
  const size_t upper_shift = padded_upper.rtl ? lower_cols : 0;
  const size_t lower_col_shift = padded_upper.rtl ? 0 : upper_cols;

  BuiltRuledTable merged;
  merged.bounds = CFX_FloatRect(
      std::min(padded_upper.bounds.left, padded_lower.bounds.left),
      std::min(padded_upper.bounds.bottom, padded_lower.bounds.bottom),
      std::max(padded_upper.bounds.right, padded_lower.bounds.right),
      std::max(padded_upper.bounds.top, padded_lower.bounds.top));
  merged.rtl = padded_upper.rtl;
  merged.html = true;
  merged.first_char_index =
      std::min(padded_upper.first_char_index, padded_lower.first_char_index);
  merged.topology.h_levels = padded_upper.topology.h_levels;
  merged.topology.v_levels.clear();
  const size_t cols = upper_cols + lower_cols;
  for (size_t c = 0; c <= cols; ++c) {
    merged.topology.v_levels.push_back(static_cast<float>(c));
  }
  auto append_slice = [&](const BuiltRuledTable& slice, size_t shift) {
    for (size_t i = 0; i < slice.topology.cells.size(); ++i) {
      auto cell = slice.topology.cells[i];
      cell.col += shift;
      merged.topology.cells.push_back(cell);
      merged.texts.push_back(i < slice.texts.size() ? slice.texts[i]
                                                    : WideString());
    }
  };
  append_slice(padded_upper, upper_shift);
  append_slice(padded_lower, lower_col_shift);
  *upper = std::move(merged);
  return true;
}

}  // namespace cpdf_markdown
