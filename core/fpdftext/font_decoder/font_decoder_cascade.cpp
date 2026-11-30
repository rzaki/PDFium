// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/font_decoder_cascade.h"

#include "core/fpdftext/font_decoder/font_decoder_default_patterns.h"
#include "core/fpdftext/font_decoder/font_store.h"
#include "core/fpdftext/font_decoder/tier1_glyph_name_resolver.h"
#include "core/fpdftext/font_decoder/tier2_freetype_cmap_resolver.h"
#include "core/fpdftext/font_decoder/tier3_pattern_registry.h"
#include "core/fpdftext/font_decoder/tier4_ocr_placeholder.h"

namespace pdfium_font_decoder {

FontDecoderCascade::FontDecoderCascade(Dependencies deps)
    : font_store_(std::move(deps.font_store)),
      tier1_(std::move(deps.tier1)),
      tier2_(std::move(deps.tier2)),
      tier3_(std::move(deps.tier3)),
      tier4_(std::move(deps.tier4)) {}

FontDecoderCascade::~FontDecoderCascade() = default;

void FontDecoderCascade::BindFace(uint32_t font_obj_num,
                                  RetainPtr<CFX_Face> face) {
  font_store_->BindFace(font_obj_num, std::move(face));
}

std::unique_ptr<FontDecoderCascade> FontDecoderCascade::CreateDefault() {
  auto pattern_registry = std::make_unique<PatternRegistry>();
  RegisterDefaultPatterns(*pattern_registry);

  Dependencies deps;
  deps.font_store = std::make_unique<FontStore>();
  deps.tier1 = std::make_unique<Tier1GlyphNameResolver>();
  deps.tier2 = std::make_unique<Tier2FreetypeCmapResolver>();
  deps.tier3 = std::move(pattern_registry);
  deps.tier4 = std::make_unique<Tier4OcrPlaceholderEmitter>();
  return std::make_unique<FontDecoderCascade>(std::move(deps));
}

DecodeResult FontDecoderCascade::Decode(const DecodeRequest& request) {
  FontContext* context = font_store_->GetOrCreate(request.font_obj_num);
  context->EnsureLookupBuilt();

  std::vector<DecodeTier> tier_trace;

  if (auto unicode = tier1_->Resolve(*context, request.char_code,
                                     request.glyph_index)) {
    context->CacheResult(request.char_code, *unicode);
    DecodeResult result;
    result.text = WideString(*unicode);
    result.tier = DecodeTier::kGlyphName;
    return result;
  }
  tier_trace.push_back(DecodeTier::kGlyphName);

  if (auto unicode = tier2_->Resolve(*context, request.char_code,
                                     request.glyph_index)) {
    context->CacheResult(request.char_code, *unicode);
    DecodeResult result;
    result.text = WideString(*unicode);
    result.tier = DecodeTier::kFreetypeCmap;
    return result;
  }
  tier_trace.push_back(DecodeTier::kFreetypeCmap);

  if (auto unicode = tier3_->Lookup(request.font_obj_num, request.char_code)) {
    context->CacheResult(request.char_code, *unicode);
    DecodeResult result;
    result.text = WideString(*unicode);
    result.tier = DecodeTier::kPatternRegistry;
    return result;
  }
  if (request.font_obj_num != 0) {
    if (auto unicode = tier3_->Lookup(0, request.char_code)) {
      context->CacheResult(request.char_code, *unicode);
      DecodeResult result;
      result.text = WideString(*unicode);
      result.tier = DecodeTier::kPatternRegistry;
      return result;
    }
  }
  tier_trace.push_back(DecodeTier::kPatternRegistry);

  return tier4_->Emit(request, std::move(tier_trace));
}

std::optional<wchar_t> FontDecoderCascade::ResolveFromFontProgram(
    const DecodeRequest& request) {
  FontContext* context = font_store_->GetOrCreate(request.font_obj_num);
  context->EnsureLookupBuilt();

  if (auto unicode = tier1_->Resolve(*context, request.char_code,
                                     request.glyph_index)) {
    context->CacheResult(request.char_code, *unicode);
    return unicode;
  }

  if (auto unicode = tier2_->Resolve(*context, request.char_code,
                                     request.glyph_index)) {
    context->CacheResult(request.char_code, *unicode);
    return unicode;
  }

  return std::nullopt;
}

WesternDigitTraceResult FontDecoderCascade::TraceWesternDigit(
    const DecodeRequest& request) {
  WesternDigitTraceResult trace;
  FontContext* context = font_store_->GetOrCreate(request.font_obj_num);
  context->EnsureLookupBuilt();

  if (context->face && request.glyph_index > 0 &&
      context->face->HasGlyphNames()) {
    trace.tier1_glyph_name = context->face->GetGlyphName(
        static_cast<uint32_t>(request.glyph_index));
  }

  trace.tier1_unicode =
      tier1_->Resolve(*context, request.char_code, request.glyph_index);
  trace.tier2b_unicode =
      tier2_->Resolve(*context, request.char_code, request.glyph_index);
  return trace;
}

}  // namespace pdfium_font_decoder
