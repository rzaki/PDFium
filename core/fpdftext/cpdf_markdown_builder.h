// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CORE_FPDFTEXT_CPDF_MARKDOWN_BUILDER_H_
#define CORE_FPDFTEXT_CPDF_MARKDOWN_BUILDER_H_

#include "core/fpdftext/cpdf_textpage.h"
#include "core/fxcrt/bytestring.h"

namespace cpdf_markdown {

// Read-only post-pass: reconstructs Markdown from a finished CPDF_TextPage
// (char stream + geometry + ruled table frames). Does not mutate the page.
ByteString BuildPageMarkdown(const CPDF_TextPage& page);

}  // namespace cpdf_markdown

#endif  // CORE_FPDFTEXT_CPDF_MARKDOWN_BUILDER_H_
