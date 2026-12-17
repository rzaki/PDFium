// Copyright 2026 The PDFium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "core/fpdftext/font_decoder/outline_signature.h"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <queue>
#include <utility>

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

bool IsEasternArabicIndicDigit(wchar_t ch) {
  return ch >= 0x0660 && ch <= 0x0669;
}

bool IsArabicLetterCodepoint(wchar_t ch) {
  return ch >= 0x0621 && ch <= 0x064A;
}

wchar_t DotlessLetterFamily(wchar_t ch) {
  switch (ch) {
    // Tooth shapes: ba, ta, tha, nun, ya, alef maksura, ya with hamza.
    case 0x0628:
    case 0x062A:
    case 0x062B:
    case 0x0646:
    case 0x064A:
    case 0x0649:
      return 0x0628;
    // Jim, ha, kha.
    case 0x062C:
    case 0x062D:
    case 0x062E:
      return 0x062D;
    case 0x062F:
    case 0x0630:
      return 0x062F;
    case 0x0631:
    case 0x0632:
      return 0x0631;
    case 0x0633:
    case 0x0634:
      return 0x0633;
    case 0x0635:
    case 0x0636:
      return 0x0635;
    case 0x0637:
    case 0x0638:
      return 0x0637;
    case 0x0639:
    case 0x063A:
      return 0x0639;
    case 0x0641:
    case 0x0642:
      return 0x0641;
    case 0x0647:
    case 0x0629:
      return 0x0647;
    // Alef and waw with hamza are left out: a hamza is large enough for the
    // raster to see.
    default:
      return 0;
  }
}

std::optional<OutlineDots> ExpectedLetterDots(wchar_t letter) {
  switch (letter) {
    case 0x0628:  // ba
    case 0x062C:  // jim
      return OutlineDots{0, 1};
    case 0x062A:  // ta
    case 0x0642:  // qaf
    case 0x0629:  // ta marbuta
      return OutlineDots{2, 0};
    case 0x062B:  // tha
    case 0x0634:  // shin
      return OutlineDots{3, 0};
    case 0x0646:  // nun
    case 0x062E:  // kha
    case 0x0630:  // dhal
    case 0x0632:  // zay
    case 0x0636:  // dad
    case 0x0638:  // zah
    case 0x063A:  // ghayn
    case 0x0641:  // fa
      return OutlineDots{1, 0};
    case 0x064A:  // ya
      return OutlineDots{0, 2};
    case 0x0649:  // alef maksura
    case 0x062D:  // ha
    case 0x062F:  // dal
    case 0x0631:  // ra
    case 0x0633:  // sin
    case 0x0635:  // sad
    case 0x0637:  // tah
    case 0x0639:  // ain
    case 0x0647:  // heh
      return OutlineDots{0, 0};
    default:
      return std::nullopt;
  }
}

std::optional<wchar_t> LetterInFamilyWithDots(wchar_t member,
                                              const OutlineDots& dots) {
  const wchar_t family = DotlessLetterFamily(member);
  if (family == 0) {
    return std::nullopt;
  }
  std::optional<wchar_t> found;
  for (wchar_t letter = 0x0621; letter <= 0x064A; ++letter) {
    if (DotlessLetterFamily(letter) != family) {
      continue;
    }
    const std::optional<OutlineDots> expected = ExpectedLetterDots(letter);
    if (!expected || expected->above != dots.above ||
        expected->below != dots.below) {
      continue;
    }
    if (found) {
      return std::nullopt;  // Ambiguous.
    }
    found = letter;
  }
  return found;
}

std::optional<OutlineDots> CountOutlineDots(const CFX_Path& path) {
  // A dot is a solid contour much smaller than the letter body. Two dots are
  // often drawn as one contour about twice as wide as it is tall. A counter
  // (the hole of fa, qaf or heh) is also small, but it winds against the body.
  constexpr float kMaxDotSide = 0.16f;
  constexpr float kMaxDotGroupSide = 0.34f;
  constexpr float kMaxDotAreaRatio = 0.5f;
  constexpr float kPairAspect = 1.5f;
  constexpr float kTripleAspect = 2.5f;

  struct Contour {
    CFX_FloatRect box;
    float signed_area = 0.0f;
  };
  const std::vector<CFX_Path::Point>& points = path.GetPoints();
  std::vector<Contour> contours;
  std::vector<CFX_PointF> current;
  const auto finish = [&]() {
    if (current.empty()) {
      return;
    }
    Contour contour;
    contour.box = CFX_FloatRect(current[0].x, current[0].y, current[0].x,
                                current[0].y);
    float twice_area = 0.0f;
    for (size_t i = 0; i < current.size(); ++i) {
      const CFX_PointF& a = current[i];
      const CFX_PointF& b = current[(i + 1) % current.size()];
      contour.box.UpdateRect(a);
      twice_area += a.x * b.y - b.x * a.y;
    }
    contour.signed_area = twice_area / 2.0f;
    contours.push_back(contour);
    current.clear();
  };
  for (const CFX_Path::Point& point : points) {
    if (point.type_ == CFX_Path::Point::Type::kMove) {
      finish();
    }
    current.push_back(point.point_);
  }
  finish();
  if (contours.empty()) {
    return std::nullopt;
  }

  size_t body = 0;
  float body_area = 0.0f;
  for (size_t i = 0; i < contours.size(); ++i) {
    const float area = contours[i].box.Width() * contours[i].box.Height();
    if (area > body_area) {
      body_area = area;
      body = i;
    }
  }
  if (body_area <= 0.0f) {
    return std::nullopt;
  }

  OutlineDots dots;
  const float body_center_y =
      (contours[body].box.bottom + contours[body].box.top) / 2.0f;
  const bool body_positive = contours[body].signed_area >= 0.0f;
  for (size_t i = 0; i < contours.size(); ++i) {
    if (i == body) {
      continue;
    }
    const Contour& contour = contours[i];
    if ((contour.signed_area >= 0.0f) != body_positive) {
      continue;  // A counter, not a dot.
    }
    const float width = contour.box.Width();
    const float height = contour.box.Height();
    const float small_side = std::min(width, height);
    const float large_side = std::max(width, height);
    if (small_side <= 0.0f || small_side > kMaxDotSide ||
        large_side > kMaxDotGroupSide ||
        width * height > kMaxDotAreaRatio * body_area) {
      continue;
    }
    const float aspect = large_side / small_side;
    const int count = aspect >= kTripleAspect ? 3 : aspect >= kPairAspect ? 2 : 1;
    if ((contour.box.bottom + contour.box.top) / 2.0f > body_center_y) {
      dots.above += count;
    } else {
      dots.below += count;
    }
  }
  return dots;
}

bool AreDotVariants(wchar_t a, wchar_t b) {
  const wchar_t family = DotlessLetterFamily(a);
  return a != b && family != 0 && family == DotlessLetterFamily(b);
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
    if (IsAsciiDigit(ch) || IsEasternArabicIndicDigit(ch) ||
        IsArabicLetterCodepoint(ch)) {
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
    const GlyphRaster& raster,
    int* distance_out) const {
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
  if (distance_out) {
    *distance_out = best_distance;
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

namespace {

std::optional<uint16_t> ReadBeU16(pdfium::span<const uint8_t> data,
                                  size_t offset) {
  if (offset + 2 > data.size()) {
    return std::nullopt;
  }
  return static_cast<uint16_t>((static_cast<uint16_t>(data[offset]) << 8) |
                               data[offset + 1]);
}

std::optional<int16_t> ReadBeS16(pdfium::span<const uint8_t> data,
                                 size_t offset) {
  const std::optional<uint16_t> raw = ReadBeU16(data, offset);
  if (!raw.has_value()) {
    return std::nullopt;
  }
  return static_cast<int16_t>(*raw);
}

std::optional<uint32_t> ReadBeU32(pdfium::span<const uint8_t> data,
                                  size_t offset) {
  if (offset + 4 > data.size()) {
    return std::nullopt;
  }
  return (static_cast<uint32_t>(data[offset]) << 24) |
         (static_cast<uint32_t>(data[offset + 1]) << 16) |
         (static_cast<uint32_t>(data[offset + 2]) << 8) |
         static_cast<uint32_t>(data[offset + 3]);
}

std::vector<uint16_t> ReadGsubCoverage(pdfium::span<const uint8_t> data,
                                       size_t offset) {
  constexpr size_t kMaxCoverageGlyphs = 65536;
  std::vector<uint16_t> glyphs;
  const std::optional<uint16_t> format = ReadBeU16(data, offset);
  const std::optional<uint16_t> count = ReadBeU16(data, offset + 2);
  if (!format.has_value() || !count.has_value()) {
    return glyphs;
  }
  if (*format == 1) {
    glyphs.reserve(*count);
    for (uint16_t i = 0; i < *count; ++i) {
      const std::optional<uint16_t> gid =
          ReadBeU16(data, offset + 4 + static_cast<size_t>(i) * 2);
      if (!gid.has_value()) {
        return {};
      }
      glyphs.push_back(*gid);
    }
    return glyphs;
  }
  if (*format == 2) {
    for (uint16_t i = 0; i < *count; ++i) {
      const size_t rec = offset + 4 + static_cast<size_t>(i) * 6;
      const std::optional<uint16_t> start = ReadBeU16(data, rec);
      const std::optional<uint16_t> end = ReadBeU16(data, rec + 2);
      if (!start.has_value() || !end.has_value() || *start > *end) {
        return {};
      }
      const size_t span_len = static_cast<size_t>(*end - *start) + 1;
      if (glyphs.size() + span_len > kMaxCoverageGlyphs) {
        return {};
      }
      for (uint32_t g = *start; g <= *end; ++g) {
        glyphs.push_back(static_cast<uint16_t>(g));
      }
    }
    return glyphs;
  }
  return glyphs;
}

}  // namespace

std::unordered_map<uint16_t, wchar_t> DeriveGsubSingleLetterGids(
    pdfium::span<const uint8_t> gsub_data,
    const std::unordered_map<uint16_t, wchar_t>& seed_gids) {
  if (gsub_data.size() < 10 || seed_gids.empty()) {
    return seed_gids;
  }

  const std::optional<uint16_t> lookup_list_off = ReadBeU16(gsub_data, 8);
  if (!lookup_list_off.has_value()) {
    return seed_gids;
  }
  const size_t ll = *lookup_list_off;
  const std::optional<uint16_t> lookup_count = ReadBeU16(gsub_data, ll);
  if (!lookup_count.has_value()) {
    return seed_gids;
  }

  std::unordered_map<uint16_t, std::vector<uint16_t>> edges;
  for (uint16_t li = 0; li < *lookup_count; ++li) {
    const std::optional<uint16_t> rel_lo =
        ReadBeU16(gsub_data, ll + 2 + static_cast<size_t>(li) * 2);
    if (!rel_lo.has_value()) {
      continue;
    }
    const size_t lo = ll + *rel_lo;
    const std::optional<uint16_t> lookup_type = ReadBeU16(gsub_data, lo);
    const std::optional<uint16_t> subtable_count = ReadBeU16(gsub_data, lo + 4);
    if (!lookup_type.has_value() || !subtable_count.has_value()) {
      continue;
    }

    for (uint16_t si = 0; si < *subtable_count; ++si) {
      const std::optional<uint16_t> rel_so =
          ReadBeU16(gsub_data, lo + 6 + static_cast<size_t>(si) * 2);
      if (!rel_so.has_value()) {
        continue;
      }
      size_t so = lo + *rel_so;
      uint16_t lt = *lookup_type;
      if (lt == 7) {  // ExtensionSubst
        const std::optional<uint16_t> ext_fmt = ReadBeU16(gsub_data, so);
        const std::optional<uint16_t> ext_type = ReadBeU16(gsub_data, so + 2);
        const std::optional<uint32_t> ext_off = ReadBeU32(gsub_data, so + 4);
        if (!ext_fmt.has_value() || *ext_fmt != 1 || !ext_type.has_value() ||
            !ext_off.has_value() || *ext_off > gsub_data.size() - so) {
          continue;
        }
        lt = *ext_type;
        so += *ext_off;
      }

      if (lt == 1) {  // SingleSubst
        const std::optional<uint16_t> fmt = ReadBeU16(gsub_data, so);
        const std::optional<uint16_t> cov_off = ReadBeU16(gsub_data, so + 2);
        if (!fmt.has_value() || !cov_off.has_value()) {
          continue;
        }
        const std::vector<uint16_t> cov =
            ReadGsubCoverage(gsub_data, so + *cov_off);
        if (*fmt == 1) {
          const std::optional<int16_t> delta = ReadBeS16(gsub_data, so + 4);
          if (!delta.has_value()) {
            continue;
          }
          for (uint16_t g : cov) {
            edges[g].push_back(static_cast<uint16_t>(g + *delta));
          }
        } else if (*fmt == 2) {
          const std::optional<uint16_t> glyph_count =
              ReadBeU16(gsub_data, so + 4);
          if (!glyph_count.has_value()) {
            continue;
          }
          const size_t n =
              std::min(cov.size(), static_cast<size_t>(*glyph_count));
          for (size_t i = 0; i < n; ++i) {
            const std::optional<uint16_t> dst =
                ReadBeU16(gsub_data, so + 6 + i * 2);
            if (dst.has_value()) {
              edges[cov[i]].push_back(*dst);
            }
          }
        }
      } else if (lt == 3) {  // AlternateSubst
        const std::optional<uint16_t> fmt = ReadBeU16(gsub_data, so);
        const std::optional<uint16_t> cov_off = ReadBeU16(gsub_data, so + 2);
        const std::optional<uint16_t> alt_count = ReadBeU16(gsub_data, so + 4);
        if (!fmt.has_value() || *fmt != 1 || !cov_off.has_value() ||
            !alt_count.has_value()) {
          continue;
        }
        const std::vector<uint16_t> cov =
            ReadGsubCoverage(gsub_data, so + *cov_off);
        const size_t n = std::min(cov.size(), static_cast<size_t>(*alt_count));
        for (size_t i = 0; i < n; ++i) {
          const std::optional<uint16_t> rel_ao =
              ReadBeU16(gsub_data, so + 6 + i * 2);
          if (!rel_ao.has_value()) {
            continue;
          }
          const size_t ao = so + *rel_ao;
          const std::optional<uint16_t> gcnt = ReadBeU16(gsub_data, ao);
          if (!gcnt.has_value()) {
            continue;
          }
          for (uint16_t j = 0; j < *gcnt; ++j) {
            const std::optional<uint16_t> alt =
                ReadBeU16(gsub_data, ao + 2 + static_cast<size_t>(j) * 2);
            if (alt.has_value()) {
              edges[cov[i]].push_back(*alt);
            }
          }
        }
      }
    }
  }

  constexpr wchar_t kAmbiguous = 0xFFFF;
  std::unordered_map<uint16_t, wchar_t> resolved;
  std::queue<std::pair<uint16_t, wchar_t>> queue;
  for (const auto& entry : seed_gids) {
    if (entry.first == 0 || entry.second == 0) {
      continue;
    }
    resolved[entry.first] = entry.second;
    queue.push(entry);
  }
  while (!queue.empty()) {
    const auto [gid, ch] = queue.front();
    queue.pop();
    const auto it = edges.find(gid);
    if (it == edges.end()) {
      continue;
    }
    for (uint16_t next : it->second) {
      if (next == 0) {
        continue;
      }
      const auto rit = resolved.find(next);
      if (rit == resolved.end()) {
        resolved[next] = ch;
        queue.emplace(next, ch);
      } else if (rit->second != ch && rit->second != kAmbiguous) {
        rit->second = kAmbiguous;
        queue.emplace(next, kAmbiguous);
      }
    }
  }

  std::unordered_map<uint16_t, wchar_t> unique;
  for (const auto& entry : resolved) {
    if (entry.second != 0 && entry.second != kAmbiguous) {
      unique.emplace(entry.first, entry.second);
    }
  }
  return unique;
}

}  // namespace pdfium_font_decoder
