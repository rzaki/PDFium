// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/outline_signature.h"

#include <algorithm>
#include <bit>
#include <cstdlib>

#include "core/fxcrt/fx_coordinates.h"
#include "core/fxge/cfx_path.h"

namespace pdfium_font_decoder {
namespace {

constexpr int kGrid = 32;
constexpr int kMaxRasterDistance = 64;
constexpr int kRasterMargin = 20;
constexpr uint64_t kFnvOffset = 14695981039346656037ull;
constexpr uint64_t kFnvPrime = 1099511628211ull;

struct FormSpan {
  uint16_t first;
  uint16_t last;
  wchar_t base;
};

// Arabic Presentation Forms-B letters. Each span decomposes to one base
// letter. Lam-alef ligatures (U+FEF5..U+FEFC) map to their isolated form.
constexpr FormSpan kArabicPresentationForms[] = {
    {0xFE80, 0xFE80, 0x0621}, {0xFE81, 0xFE82, 0x0622},
    {0xFE83, 0xFE84, 0x0623}, {0xFE85, 0xFE86, 0x0624},
    {0xFE87, 0xFE88, 0x0625}, {0xFE89, 0xFE8C, 0x0626},
    {0xFE8D, 0xFE8E, 0x0627}, {0xFE8F, 0xFE92, 0x0628},
    {0xFE93, 0xFE94, 0x0629}, {0xFE95, 0xFE98, 0x062A},
    {0xFE99, 0xFE9C, 0x062B}, {0xFE9D, 0xFEA0, 0x062C},
    {0xFEA1, 0xFEA4, 0x062D}, {0xFEA5, 0xFEA8, 0x062E},
    {0xFEA9, 0xFEAA, 0x062F}, {0xFEAB, 0xFEAC, 0x0630},
    {0xFEAD, 0xFEAE, 0x0631}, {0xFEAF, 0xFEB0, 0x0632},
    {0xFEB1, 0xFEB4, 0x0633}, {0xFEB5, 0xFEB8, 0x0634},
    {0xFEB9, 0xFEBC, 0x0635}, {0xFEBD, 0xFEC0, 0x0636},
    {0xFEC1, 0xFEC4, 0x0637}, {0xFEC5, 0xFEC8, 0x0638},
    {0xFEC9, 0xFECC, 0x0639}, {0xFECD, 0xFED0, 0x063A},
    {0xFED1, 0xFED4, 0x0641}, {0xFED5, 0xFED8, 0x0642},
    {0xFED9, 0xFEDC, 0x0643}, {0xFEDD, 0xFEE0, 0x0644},
    {0xFEE1, 0xFEE4, 0x0645}, {0xFEE5, 0xFEE8, 0x0646},
    {0xFEE9, 0xFEEC, 0x0647}, {0xFEED, 0xFEEE, 0x0648},
    {0xFEEF, 0xFEF0, 0x0649}, {0xFEF1, 0xFEF4, 0x064A},
    {0xFEF5, 0xFEF6, 0xFEF5},  // lam + alef-madda
    {0xFEF7, 0xFEF8, 0xFEF7},  // lam + alef-hamza-above
    {0xFEF9, 0xFEFA, 0xFEF9},  // lam + alef-hamza-below
    {0xFEFB, 0xFEFC, 0xFEFB},  // lam + alef
};

CFX_FloatRect OnCurveBounds(const CFX_Path& path) {
  const std::vector<CFX_Path::Point>& points = path.GetPoints();
  bool any = false;
  CFX_FloatRect box;
  const auto include = [&](const CFX_PointF& point) {
    if (!any) {
      box = CFX_FloatRect(point.x, point.y, point.x, point.y);
      any = true;
      return;
    }
    box.UpdateRect(point);
  };
  for (size_t i = 0; i < points.size();) {
    if (points[i].type_ == CFX_Path::Point::Type::kBezier &&
        i + 2 < points.size()) {
      include(points[i + 2].point_);
      i += 3;
      continue;
    }
    include(points[i].point_);
    ++i;
  }
  return any ? box : path.GetBoundingBox();
}

int Quantize(float delta, float size) {
  float norm = delta / size;
  if (norm < 0.f) {
    norm = 0.f;
  } else if (norm > 1.f) {
    norm = 1.f;
  }
  int quantized = static_cast<int>(norm * static_cast<float>(kGrid - 1) + 0.5f);
  return std::clamp(quantized, 0, kGrid - 1);
}

void Mix(uint64_t& hash, uint64_t value) {
  hash ^= value;
  hash *= kFnvPrime;
}

}  // namespace

uint64_t OutlineSignature(const CFX_Path& path) {
  const std::vector<CFX_Path::Point>& points = path.GetPoints();
  if (points.empty()) {
    return 0;
  }

  const CFX_FloatRect box = OnCurveBounds(path);
  const float size = std::max(box.Width(), box.Height());
  if (size < 0.001f) {
    return 0;
  }

  uint64_t hash = kFnvOffset;
  Mix(hash, points.size());
  for (const CFX_Path::Point& point : points) {
    const int qx = Quantize(point.point_.x - box.left, size);
    const int qy = Quantize(point.point_.y - box.bottom, size);
    Mix(hash, static_cast<uint64_t>(point.type_));
    Mix(hash, static_cast<uint64_t>(qx));
    Mix(hash, static_cast<uint64_t>(qy));
    Mix(hash, point.close_figure_ ? 1u : 0u);
  }
  return hash == 0 ? 1 : hash;
}

bool IsAsciiDigit(wchar_t ch) {
  return ch >= L'0' && ch <= L'9';
}

bool IsArabicLetterCodepoint(wchar_t ch) {
  return ch >= 0x0621 && ch <= 0x064A;
}

std::optional<WideString> DecomposeLamAlef(wchar_t ligature) {
  wchar_t alef = 0;
  switch (ligature) {
    case 0xFEF5:
    case 0xFEF6:
      alef = 0x0622;
      break;
    case 0xFEF7:
    case 0xFEF8:
      alef = 0x0623;
      break;
    case 0xFEF9:
    case 0xFEFA:
      alef = 0x0625;
      break;
    case 0xFEFB:
    case 0xFEFC:
      alef = 0x0627;
      break;
    default:
      return std::nullopt;
  }
  WideString result;
  result += static_cast<wchar_t>(0x0644);
  result += alef;
  return result;
}

std::optional<wchar_t> IndexedCharacterForCodepoint(uint32_t codepoint) {
  if (codepoint <= 0xFFFF) {
    const wchar_t ch = static_cast<wchar_t>(codepoint);
    if (IsAsciiDigit(ch) || IsArabicLetterCodepoint(ch)) {
      return ch;
    }
  }
  for (const FormSpan& span : kArabicPresentationForms) {
    if (codepoint >= span.first && codepoint <= span.last) {
      return span.base;
    }
  }
  return std::nullopt;
}

void OutlineSignatureIndex::Add(uint64_t signature, wchar_t character) {
  if (signature == 0 || character == 0) {
    return;
  }
  Slot& slot = slots_[signature];
  if (slot.character == 0) {
    slot.character = character;
    return;
  }
  if (slot.character != character) {
    slot.tie = true;
  }
}

void GlyphRaster::Set(int x, int y) {
  if (x < 0 || y < 0 || x >= kSize || y >= kSize) {
    return;
  }
  const int bit = y * kSize + x;
  words[bit >> 6] |= 1ull << (bit & 63);
}

int GlyphRaster::Hamming(const GlyphRaster& other) const {
  int distance = 0;
  for (int i = 0; i < kWordCount; ++i) {
    distance += std::popcount(words[i] ^ other.words[i]);
  }
  return distance;
}

bool GlyphRaster::IsEmpty() const {
  for (uint64_t word : words) {
    if (word != 0) {
      return false;
    }
  }
  return true;
}

namespace {

int QuantizeToGrid(float delta, float size) {
  return Quantize(delta, size);
}

void DrawLine(GlyphRaster* raster, int x0, int y0, int x1, int y1) {
  const int dx = std::abs(x1 - x0);
  const int dy = std::abs(y1 - y0);
  const int sx = x0 < x1 ? 1 : -1;
  const int sy = y0 < y1 ? 1 : -1;
  int err = dx - dy;
  while (true) {
    raster->Set(x0, y0);
    if (x0 == x1 && y0 == y1) {
      break;
    }
    const int e2 = 2 * err;
    if (e2 > -dy) {
      err -= dy;
      x0 += sx;
    }
    if (e2 < dx) {
      err += dx;
      y0 += sy;
    }
  }
}

CFX_PointF Lerp(const CFX_PointF& a, const CFX_PointF& b, float t) {
  return CFX_PointF(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
}

}  // namespace

GlyphRaster RasterizeOutline(const CFX_Path& path) {
  GlyphRaster raster;
  const std::vector<CFX_Path::Point>& points = path.GetPoints();
  if (points.empty()) {
    return raster;
  }
  const CFX_FloatRect box = OnCurveBounds(path);
  const float size = std::max(box.Width(), box.Height());
  if (size < 0.001f) {
    return raster;
  }
  const auto grid_x = [&](float x) {
    return QuantizeToGrid(x - box.left, size);
  };
  const auto grid_y = [&](float y) {
    return QuantizeToGrid(y - box.bottom, size);
  };

  CFX_PointF current = points[0].point_;
  for (size_t i = 0; i < points.size();) {
    const CFX_Path::Point& point = points[i];
    if (point.type_ == CFX_Path::Point::Type::kMove) {
      current = point.point_;
      raster.Set(grid_x(current.x), grid_y(current.y));
      ++i;
      continue;
    }
    if (point.type_ == CFX_Path::Point::Type::kLine) {
      DrawLine(&raster, grid_x(current.x), grid_y(current.y),
               grid_x(point.point_.x), grid_y(point.point_.y));
      current = point.point_;
      ++i;
      continue;
    }
    if (point.type_ == CFX_Path::Point::Type::kBezier && i + 2 < points.size()) {
      const CFX_PointF& c1 = point.point_;
      const CFX_PointF& c2 = points[i + 1].point_;
      const CFX_PointF& end = points[i + 2].point_;
      CFX_PointF prev = current;
      constexpr int kSteps = 8;
      for (int step = 1; step <= kSteps; ++step) {
        const float t = static_cast<float>(step) / static_cast<float>(kSteps);
        const CFX_PointF ab = Lerp(current, c1, t);
        const CFX_PointF bc = Lerp(c1, c2, t);
        const CFX_PointF cd = Lerp(c2, end, t);
        const CFX_PointF abbc = Lerp(ab, bc, t);
        const CFX_PointF bccd = Lerp(bc, cd, t);
        const CFX_PointF next = Lerp(abbc, bccd, t);
        DrawLine(&raster, grid_x(prev.x), grid_y(prev.y), grid_x(next.x),
                 grid_y(next.y));
        prev = next;
      }
      current = end;
      i += 3;
      continue;
    }
    ++i;
  }
  return raster;
}

std::optional<wchar_t> OutlineSignatureIndex::Lookup(uint64_t signature) const {
  if (signature == 0) {
    return std::nullopt;
  }
  const auto it = slots_.find(signature);
  if (it == slots_.end() || it->second.tie || it->second.character == 0) {
    return std::nullopt;
  }
  return it->second.character;
}

void OutlineSignatureIndex::AddRaster(const GlyphRaster& raster,
                                      wchar_t character) {
  if (character == 0 || raster.IsEmpty()) {
    return;
  }
  rasters_.push_back(RasterEntry{raster, character});
}

std::optional<wchar_t> OutlineSignatureIndex::LookupNearest(
    const GlyphRaster& raster) const {
  if (raster.IsEmpty() || rasters_.empty()) {
    return std::nullopt;
  }

  int best_distance = kMaxRasterDistance + 1;
  int second_distance = kMaxRasterDistance + 1;
  wchar_t best_character = 0;
  wchar_t second_character = 0;
  for (const RasterEntry& entry : rasters_) {
    const int distance = raster.Hamming(entry.raster);
    if (distance < best_distance) {
      second_distance = best_distance;
      second_character = best_character;
      best_distance = distance;
      best_character = entry.character;
    } else if (distance < second_distance) {
      second_distance = distance;
      second_character = entry.character;
    }
  }

  if (best_character == 0 || best_distance > kMaxRasterDistance) {
    return std::nullopt;
  }
  if (second_character != 0 && second_character != best_character &&
      second_distance < best_distance + kRasterMargin) {
    return std::nullopt;
  }
  return best_character;
}

BracketShape ClassifyBracketShape(const CFX_Path& path) {
  // Flatten every contour into closed polygon edges (curves are subdivided).
  struct Edge {
    CFX_PointF from;
    CFX_PointF to;
  };
  std::vector<Edge> edges;
  const std::vector<CFX_Path::Point>& points = path.GetPoints();
  CFX_PointF start;
  CFX_PointF current;
  bool open_contour = false;
  const auto add_edge = [&](const CFX_PointF& to) {
    edges.push_back({current, to});
    current = to;
  };
  const auto close_contour = [&]() {
    if (open_contour) {
      add_edge(start);
    }
    open_contour = false;
  };
  for (size_t i = 0; i < points.size();) {
    const CFX_Path::Point& point = points[i];
    if (point.type_ == CFX_Path::Point::Type::kMove) {
      close_contour();
      start = point.point_;
      current = start;
      open_contour = true;
      ++i;
      continue;
    }
    if (!open_contour) {
      start = point.point_;
      current = start;
      open_contour = true;
    }
    if (point.type_ == CFX_Path::Point::Type::kBezier && i + 2 < points.size()) {
      const CFX_PointF p0 = current;
      const CFX_PointF& p1 = point.point_;
      const CFX_PointF& p2 = points[i + 1].point_;
      const CFX_PointF& p3 = points[i + 2].point_;
      constexpr int kSteps = 8;
      for (int step = 1; step <= kSteps; ++step) {
        const float t = static_cast<float>(step) / kSteps;
        const float u = 1.f - t;
        add_edge(CFX_PointF(
            u * u * u * p0.x + 3 * u * u * t * p1.x + 3 * u * t * t * p2.x +
                t * t * t * p3.x,
            u * u * u * p0.y + 3 * u * u * t * p1.y + 3 * u * t * t * p2.y +
                t * t * t * p3.y));
      }
      i += 3;
      continue;
    }
    add_edge(point.point_);
    ++i;
  }
  close_contour();
  if (edges.empty()) {
    return BracketShape::kUnknown;
  }

  float min_x = edges[0].from.x;
  float max_x = min_x;
  float min_y = edges[0].from.y;
  float max_y = min_y;
  for (const Edge& edge : edges) {
    for (const CFX_PointF& point : {edge.from, edge.to}) {
      min_x = std::min(min_x, point.x);
      max_x = std::max(max_x, point.x);
      min_y = std::min(min_y, point.y);
      max_y = std::max(max_y, point.y);
    }
  }
  const float width = max_x - min_x;
  const float height = max_y - min_y;
  if (width <= 0.f || height <= 0.f) {
    return BracketShape::kUnknown;
  }

  // Horizontal centre of the ink where the outline crosses `y`.
  const auto ink_center = [&](float y) -> std::optional<float> {
    float lo = 0.f;
    float hi = 0.f;
    bool any = false;
    for (const Edge& edge : edges) {
      const float y0 = edge.from.y;
      const float y1 = edge.to.y;
      if ((y < std::min(y0, y1)) || (y > std::max(y0, y1))) {
        continue;
      }
      const float x = y1 == y0 ? edge.from.x
                               : edge.from.x + (edge.to.x - edge.from.x) *
                                                   (y - y0) / (y1 - y0);
      const float xs[2] = {x, y1 == y0 ? edge.to.x : x};
      for (float value : xs) {
        lo = any ? std::min(lo, value) : value;
        hi = any ? std::max(hi, value) : value;
        any = true;
      }
    }
    if (!any) {
      return std::nullopt;
    }
    return (lo + hi) / 2;
  };

  constexpr float kTipRow = 0.02f;
  constexpr float kMinSkew = 0.1f;
  const std::optional<float> bottom = ink_center(min_y + height * kTipRow);
  const std::optional<float> top = ink_center(max_y - height * kTipRow);
  const std::optional<float> middle = ink_center(min_y + height * 0.5f);
  if (!bottom.has_value() || !top.has_value() || !middle.has_value()) {
    return BracketShape::kUnknown;
  }

  const float skew = ((*bottom + *top) / 2 - *middle) / width;
  if (skew >= kMinSkew) {
    return BracketShape::kOpening;
  }
  if (skew <= -kMinSkew) {
    return BracketShape::kClosing;
  }
  return BracketShape::kUnknown;
}

std::optional<BracketShape> StandardBracketShape(wchar_t ch) {
  switch (ch) {
    case L'(':
    case L'[':
    case L'{':
    case L'<':
    case 0x00AB:  // «
    case 0x2039:  // ‹
      return BracketShape::kOpening;
    case L')':
    case L']':
    case L'}':
    case L'>':
    case 0x00BB:  // »
    case 0x203A:  // ›
      return BracketShape::kClosing;
    default:
      return std::nullopt;
  }
}

bool IsPreMirroredBracket(wchar_t ch, BracketShape drawn, bool x_flipped) {
  const std::optional<BracketShape> standard = StandardBracketShape(ch);
  if (!standard.has_value() || drawn == BracketShape::kUnknown) {
    return false;
  }
  if (x_flipped) {
    drawn = drawn == BracketShape::kOpening ? BracketShape::kClosing
                                            : BracketShape::kOpening;
  }
  return drawn != *standard;
}

}  // namespace pdfium_font_decoder
