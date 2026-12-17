// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Minimal sample: extract text from an Arabic (or any) PDF and print UTF-8 to
// stdout. Useful for verifying digit order in RTL documents.
//
// Usage:
//   extract_arabic_text <file.pdf> [page_index] [--format text|md]
//                       [--lines <from>-<to>] [--numbered]
//                       [--no-page-heading]
//
// If page_index is omitted, all pages are printed. Page indices are 0-based.
// --lines selects a 1-based inclusive line range on a single page.
// --format md emits reconstructed Markdown; default text is unchanged.
// --no-page-heading skips the "## Page N" banner (Markdown only).
//
// Build (from build directory):
//   cmake --build . --target extract_arabic_text
//
// Examples:
//   ./extract_arabic_text circular.pdf
//   ./extract_arabic_text circular.pdf 0
//   ./extract_arabic_text circular.pdf 0 --format md
//   ./extract_arabic_text circular.pdf 0 --format md --no-page-heading
//   ./extract_arabic_text circular.pdf 0 --lines 3-10
//   ./extract_arabic_text circular.pdf 0 --numbered
//   ./extract_arabic_text circular.pdf 0 --lines 3-10 --numbered

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "core/fpdftext/cpdf_markdown_builder.h"
#include "core/fpdftext/cpdf_textpage.h"
#include "fpdfsdk/cpdfsdk_helpers.h"
#include "public/fpdf_text.h"
#include "public/fpdfview.h"

namespace {

struct LineSpan {
  int start;
  int end;
};

enum class OutputFormat { kText, kMarkdown };

struct Options {
  const char* pdf_path = nullptr;
  int page_index = -1;  // -1 = all pages
  int line_from = 0;    // 0 = no line filter (1-based when set)
  int line_to = 0;
  bool numbered = false;
  bool page_heading = true;
  OutputFormat format = OutputFormat::kText;
};

void PrintUsage(const char* program) {
  fprintf(stderr,
          "Usage: %s <file.pdf> [page_index] [--format text|md] "
          "[--lines <from>-<to>] [--numbered] [--no-page-heading]\n"
          "\n"
          "Extracts text via FPDFText_LoadPage / FPDFText_GetText and prints\n"
          "UTF-8 to stdout. Omit page_index to dump every page.\n"
          "\n"
          "  --format    output mode: text (default) or md (Markdown)\n"
          "  --lines     1-based inclusive line range on a single page\n"
          "              (requires page_index; text mode only)\n"
          "  --numbered  prefix each line with its 1-based line number\n"
          "              (e.g. \"3: ...\"; text mode only)\n"
          "  --no-page-heading\n"
          "              omit the \"## Page N\" banner (Markdown only)\n"
          "\n"
          "Examples:\n"
          "  %s doc.pdf\n"
          "  %s doc.pdf 0\n"
          "  %s doc.pdf 0 --format md\n"
          "  %s doc.pdf 0 --format md --no-page-heading\n"
          "  %s doc.pdf 0 --lines 3-10\n"
          "  %s doc.pdf 0 --numbered\n",
          program, program, program, program, program, program, program);
}

bool ParseLineRange(const char* arg, int* from_line, int* to_line) {
  if (sscanf(arg, "%d-%d", from_line, to_line) != 2) {
    return false;
  }
  return *from_line >= 1 && *to_line >= 1 && *from_line <= *to_line;
}

bool ParseOptions(int argc, char* argv[], Options* options) {
  if (argc < 2) {
    return false;
  }
  options->pdf_path = argv[1];

  for (int i = 2; i < argc; ++i) {
    if (strcmp(argv[i], "--lines") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "Missing argument for --lines\n");
        return false;
      }
      if (!ParseLineRange(argv[i + 1], &options->line_from, &options->line_to)) {
        fprintf(stderr, "Invalid line range: %s (expected e.g. 3-10)\n",
                argv[i + 1]);
        return false;
      }
      ++i;
      continue;
    }
    if (strcmp(argv[i], "--numbered") == 0) {
      options->numbered = true;
      continue;
    }
    if (strcmp(argv[i], "--no-page-heading") == 0) {
      options->page_heading = false;
      continue;
    }
    if (strcmp(argv[i], "--format") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "Missing argument for --format\n");
        return false;
      }
      if (strcmp(argv[i + 1], "md") == 0 ||
          strcmp(argv[i + 1], "markdown") == 0) {
        options->format = OutputFormat::kMarkdown;
      } else if (strcmp(argv[i + 1], "text") == 0) {
        options->format = OutputFormat::kText;
      } else {
        fprintf(stderr, "Invalid --format value: %s (expected text|md)\n",
                argv[i + 1]);
        return false;
      }
      ++i;
      continue;
    }
    if (options->page_index >= 0) {
      fprintf(stderr, "Unexpected argument: %s\n", argv[i]);
      return false;
    }
    char* end = nullptr;
    const long page = strtol(argv[i], &end, 10);
    if (*end != '\0' || page < 0) {
      fprintf(stderr, "Invalid page index: %s\n", argv[i]);
      return false;
    }
    options->page_index = static_cast<int>(page);
  }

  if (options->line_from > 0 && options->page_index < 0) {
    fprintf(stderr, "--lines requires a page_index\n");
    return false;
  }
  if (options->format == OutputFormat::kMarkdown &&
      (options->numbered || options->line_from > 0)) {
    fprintf(stderr, "--format md cannot be combined with --numbered or --lines\n");
    return false;
  }
  if (!options->page_heading && options->format != OutputFormat::kMarkdown) {
    fprintf(stderr, "--no-page-heading requires --format md\n");
    return false;
  }
  return true;
}

// Converts PDFium's UTF-16LE buffer (FPDF_WCHAR) to UTF-8 for terminal output.
void AppendUtf8FromUtf16(unsigned short code_unit, char** out, size_t* out_len,
                         size_t* out_cap) {
  auto append_byte = [&](unsigned char b) {
    if (*out_len + 1 >= *out_cap) {
      *out_cap = (*out_cap == 0) ? 256 : *out_cap * 2;
      *out = static_cast<char*>(realloc(*out, *out_cap));
    }
    (*out)[(*out_len)++] = static_cast<char>(b);
  };

  if (code_unit <= 0x7f) {
    append_byte(static_cast<unsigned char>(code_unit));
  } else if (code_unit <= 0x7ff) {
    append_byte(static_cast<unsigned char>(0xc0 | (code_unit >> 6)));
    append_byte(static_cast<unsigned char>(0x80 | (code_unit & 0x3f)));
  } else {
    append_byte(static_cast<unsigned char>(0xe0 | (code_unit >> 12)));
    append_byte(static_cast<unsigned char>(0x80 | ((code_unit >> 6) & 0x3f)));
    append_byte(static_cast<unsigned char>(0x80 | (code_unit & 0x3f)));
  }
}

char* Utf16BufferToUtf8(const unsigned short* utf16, int char_count) {
  char* utf8 = nullptr;
  size_t len = 0;
  size_t cap = 0;

  // char_count includes the terminating NUL from FPDFText_GetText.
  for (int i = 0; i < char_count - 1; ++i) {
    unsigned short unit = utf16[i];
    if (unit == 0) {
      break;
    }
    AppendUtf8FromUtf16(unit, &utf8, &len, &cap);
  }

  if (!utf8) {
    utf8 = static_cast<char*>(malloc(1));
    len = 0;
  }
  utf8[len] = '\0';
  return utf8;
}

std::vector<LineSpan> BuildLineSpans(FPDF_TEXTPAGE text_page, int char_count) {
  std::vector<LineSpan> lines;
  int line_start = 0;
  for (int i = 0; i < char_count; ++i) {
    const unsigned int ch = FPDFText_GetUnicode(text_page, i);
    if (ch == '\r' && i + 1 < char_count &&
        FPDFText_GetUnicode(text_page, i + 1) == '\n') {
      lines.push_back({line_start, i});
      line_start = i + 2;
      ++i;
      continue;
    }
    if (ch == '\n') {
      lines.push_back({line_start, i});
      line_start = i + 1;
    }
  }
  if (line_start < char_count) {
    lines.push_back({line_start, char_count});
  }
  return lines;
}

bool ExtractTextRange(FPDF_TEXTPAGE text_page,
                      int page_index,
                      int start_index,
                      int char_span,
                      int line_number,
                      bool numbered,
                      const char* header) {
  if (char_span <= 0) {
    if (numbered) {
      printf("%d: (empty)\n", line_number);
    } else {
      printf("%s(empty)\n", header);
    }
    return true;
  }

  const int buffer_size = char_span + 1;
  unsigned short* buffer =
      static_cast<unsigned short*>(calloc(buffer_size, sizeof(unsigned short)));
  if (!buffer) {
    fprintf(stderr, "Out of memory\n");
    return false;
  }

  // FPDFText_GetText() writes up to |char_count| characters plus a NUL, so ask
  // for |char_span| (not |buffer_size|) or it can write past the buffer and
  // pull the line terminator into the line.
  const int written =
      FPDFText_GetText(text_page, start_index, char_span, buffer);
  if (written <= 0) {
    fprintf(stderr, "FPDFText_GetText failed for page %d\n", page_index);
    free(buffer);
    return false;
  }

  char* utf8 = Utf16BufferToUtf8(buffer, written);
  if (numbered) {
    printf("%d: %zu %s\n", line_number, strlen(utf8), utf8);
  } else {
    printf("%s%s\n", header, utf8);
  }
  // Keep already-extracted text if a later line fails.
  fflush(stdout);

  free(utf8);
  free(buffer);
  return true;
}

bool ExtractNumberedLines(FPDF_TEXTPAGE text_page,
                          int page_index,
                          const std::vector<LineSpan>& lines,
                          int from_idx,
                          int to_idx) {
  bool ok = true;
  for (int line = from_idx; line <= to_idx; ++line) {
    ok = ExtractTextRange(text_page, page_index, lines[line].start,
                          lines[line].end - lines[line].start, line + 1, true,
                          nullptr);
    if (!ok) {
      break;
    }
  }
  return ok;
}

bool ExtractPageMarkdown(FPDF_PAGE page, int page_index, bool page_heading) {
  FPDF_TEXTPAGE text_page = FPDFText_LoadPage(page);
  if (!text_page) {
    fprintf(stderr, "FPDFText_LoadPage failed for page %d\n", page_index);
    return false;
  }

  CPDF_TextPage* cpdf_text = CPDFTextPageFromFPDFTextPage(text_page);
  if (!cpdf_text) {
    fprintf(stderr, "Internal text page missing for page %d\n", page_index);
    FPDFText_ClosePage(text_page);
    return false;
  }

  if (cpdf_text->text_layer_kind() ==
      CPDF_TextPage::TextLayerKind::kImageOnly) {
    fprintf(stderr, "page %d: no native text layer / image-only page\n",
            page_index);
  }
  if (page_heading) {
    printf("## Page %d\n\n", page_index);
  }
  const ByteString md = cpdf_markdown::BuildPageMarkdown(*cpdf_text);
  if (!md.IsEmpty()) {
    fwrite(md.c_str(), 1, md.GetLength(), stdout);
    if (md[md.GetLength() - 1] != '\n') {
      fputc('\n', stdout);
    }
  }
  fflush(stdout);
  FPDFText_ClosePage(text_page);
  return true;
}

bool ExtractPageText(FPDF_PAGE page,
                     int page_index,
                     int line_from,
                     int line_to,
                     bool numbered) {
  FPDF_TEXTPAGE text_page = FPDFText_LoadPage(page);
  if (!text_page) {
    fprintf(stderr, "FPDFText_LoadPage failed for page %d\n", page_index);
    return false;
  }

  const int char_count = FPDFText_CountChars(text_page);
  if (char_count <= 0) {
    CPDF_TextPage* cpdf_text = CPDFTextPageFromFPDFTextPage(text_page);
    if (cpdf_text && cpdf_text->text_layer_kind() ==
                         CPDF_TextPage::TextLayerKind::kImageOnly) {
      fprintf(stderr, "page %d: no native text layer / image-only page\n",
              page_index);
    }
    printf("--- page %d (empty) ---\n", page_index);
    FPDFText_ClosePage(text_page);
    return true;
  }

  const std::vector<LineSpan> lines = BuildLineSpans(text_page, char_count);

  if (numbered) {
    const int from_idx = line_from > 0 ? line_from - 1 : 0;
    const int to_idx =
        line_from > 0 ? line_to - 1 : static_cast<int>(lines.size()) - 1;
    const int line_count = static_cast<int>(lines.size());

    if (line_from > 0 &&
        (from_idx < 0 || to_idx >= line_count || from_idx > to_idx)) {
      fprintf(stderr,
              "Line range %d-%d out of bounds for page %d (has %d lines)\n",
              line_from, line_to, page_index, line_count);
      FPDFText_ClosePage(text_page);
      return false;
    }

    if (line_from > 0) {
      printf("--- page %d lines %d-%d ---\n", page_index, line_from, line_to);
    } else {
      printf("--- page %d ---\n", page_index);
    }

    const bool ok =
        ExtractNumberedLines(text_page, page_index, lines, from_idx, to_idx);
    FPDFText_ClosePage(text_page);
    return ok;
  }

  if (line_from <= 0) {
    char header[64];
    snprintf(header, sizeof(header), "--- page %d ---\n", page_index);
    const bool ok =
        ExtractTextRange(text_page, page_index, 0, char_count, 0, false,
                         header);
    FPDFText_ClosePage(text_page);
    return ok;
  }

  const int line_count = static_cast<int>(lines.size());
  const int from_idx = line_from - 1;
  const int to_idx = line_to - 1;
  if (from_idx < 0 || to_idx >= line_count || from_idx > to_idx) {
    fprintf(stderr,
            "Line range %d-%d out of bounds for page %d (has %d lines)\n",
            line_from, line_to, page_index, line_count);
    FPDFText_ClosePage(text_page);
    return false;
  }

  bool ok = true;
  for (int line = from_idx; line <= to_idx; ++line) {
    char header[80];
    snprintf(header, sizeof(header), "--- page %d line %d ---\n", page_index,
             line + 1);
    ok = ExtractTextRange(text_page, page_index, lines[line].start,
                          lines[line].end - lines[line].start, line + 1, false,
                          header);
    if (!ok) {
      break;
    }
  }

  FPDFText_ClosePage(text_page);
  return ok;
}

}  // namespace

int main(int argc, char* argv[]) {
  Options options;
  if (!ParseOptions(argc, argv, &options)) {
    PrintUsage(argv[0]);
    return 1;
  }

  FPDF_LIBRARY_CONFIG config;
  memset(&config, 0, sizeof(config));
  config.version = 2;
  FPDF_InitLibraryWithConfig(&config);

  FPDF_DOCUMENT document = FPDF_LoadDocument(options.pdf_path, nullptr);
  if (!document) {
    const unsigned long err = FPDF_GetLastError();
    fprintf(stderr, "Failed to open '%s' (FPDF_GetLastError=%lu)\n",
            options.pdf_path, err);
    FPDF_DestroyLibrary();
    return 1;
  }

  const int page_count = FPDF_GetPageCount(document);
  if (page_count <= 0) {
    fprintf(stderr, "Document has no pages\n");
    FPDF_CloseDocument(document);
    FPDF_DestroyLibrary();
    return 1;
  }

  if (options.page_index >= page_count) {
    fprintf(stderr, "Page index %d out of range (count=%d)\n",
            options.page_index, page_count);
    FPDF_CloseDocument(document);
    FPDF_DestroyLibrary();
    return 1;
  }

  const int first_page = options.page_index >= 0 ? options.page_index : 0;
  const int last_page =
      options.page_index >= 0 ? options.page_index : page_count - 1;

  bool ok = true;
  for (int i = first_page; i <= last_page; ++i) {
    FPDF_PAGE page = FPDF_LoadPage(document, i);
    if (!page) {
      // LEG-042: a cover or a broken page must not drop the pages after it.
      fprintf(stderr, "FPDF_LoadPage failed for page %d\n", i);
      ok = false;
      continue;
    }
    bool page_ok = false;
    if (options.format == OutputFormat::kMarkdown) {
      page_ok = ExtractPageMarkdown(page, i, options.page_heading);
    } else {
      page_ok = ExtractPageText(page, i, options.line_from, options.line_to,
                                options.numbered);
    }
    FPDF_ClosePage(page);
    if (!page_ok) {
      ok = false;
    }
  }

  FPDF_CloseDocument(document);
  FPDF_DestroyLibrary();
  return ok ? 0 : 1;
}
