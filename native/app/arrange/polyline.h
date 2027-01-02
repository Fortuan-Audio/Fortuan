// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// A smooth line through many points, cheap for the GPU (24 Dec 2026, benchmark B1 on the Mac mini).
// SkCanvas::drawPath with an antialiased stroke through hundreds of points is the costliest way to draw a curve on Skia's
// GPU backend: every frame the stroke is turned into an outline and the outline into a mask. The spectrum's two curves
// took more of the UI thread than the rest of the bottom strip together. Here the line is a band of triangles with soft
// edges, one draw, nothing to work out but the points: the edge fades over one device pixel, as antialiasing does.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "include/core/SkBlendMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPoint.h"
#include "include/core/SkVertices.h"

namespace fn::ui {

// The triangles of one or many lines of one width, drawn together by flush() (also by the destructor): a draw call for each
// short piece costs more than the stroked paths it replaces (the pitch of a voice, vocal/roll.cpp, 2 Jan 2027: 3.7 ms as
// paths, 7.8 as a call for each piece).
class LineMesh {
 public:
  // `width` in the canvas's own points
  LineMesh(SkCanvas* c, float width) : fC(c) {
    const float scale = std::max(0.01f, c->getLocalToDeviceAs3x3().getMinScale());
    const float px = 1 / scale;                 // one device pixel in points
    fOut = width / 2 + px / 2;                  // where the line has faded away
    fIn = std::max(0.f, width / 2 - px / 2);    // where it is still whole
    fFull = std::min(1.f, width * scale);       // a line thinner than a pixel: as wide as a pixel, as much lighter
  }
  ~LineMesh() { flush(); }
  LineMesh(const LineMesh&) = delete;
  LineMesh& operator=(const LineMesh&) = delete;

  void flush() {
    if (!fIdx.empty())
      fC->drawVertices(SkVertices::MakeCopy(SkVertices::kTriangles_VertexMode, (int)fPos.size(), fPos.data(), nullptr, fCol.data(), (int)fIdx.size(), fIdx.data()),
                       SkBlendMode::kDst, SkPaint());
    fPos.clear(); fCol.clear(); fIdx.clear();
  }

  // joins are mitred (limited), ends are cut straight. colorAt(i) = the colour at point i; between two points the GPU goes
  // from one to the other
  template <class ColorAt>
  void line(const SkPoint* pts, size_t n, ColorAt colorAt) {
    if (n < 2) return;
    fPos.reserve(fPos.size() + std::min<size_t>(n, 16000) * 4);
    fCol.reserve(fPos.capacity());
    fIdx.reserve(fIdx.size() + std::min<size_t>(n, 16000) * 18);
    auto unit = [](SkPoint a, SkPoint b) {
      SkPoint d{b.x() - a.x(), b.y() - a.y()};
      const float l = std::sqrt(d.x() * d.x() + d.y() * d.y());
      return l > 1e-6f ? SkPoint{d.x() / l, d.y() / l} : SkPoint{0, 0};
    };
    bool have = false;  // the band's four points of the point before are in `fPos`
    for (size_t i = 0; i < n; ++i) {
      const SkPoint a = i > 0 ? unit(pts[i - 1], pts[i]) : SkPoint{0, 0}, b = i + 1 < n ? unit(pts[i], pts[i + 1]) : SkPoint{0, 0};
      const SkPoint d0 = a.isZero() ? b : a, d1 = b.isZero() ? a : b;
      if (d0.isZero() && d1.isZero()) continue;  // a point on top of its neighbours
      // the join's direction: across the line, half way between the two pieces, longer where they meet at an angle
      SkPoint m{-(d0.y() + d1.y()), d0.x() + d1.x()};
      const float ml = std::sqrt(m.x() * m.x() + m.y() * m.y());
      if (ml < 1e-4f) m = {-d0.y(), d0.x()}; else m = {m.x() / ml, m.y() / ml};
      const float cosHalf = std::fabs(m.x() * -d0.y() + m.y() * d0.x());
      const float k = 1 / std::max(cosHalf, 0.4f);  // the limit: a needle's tip stays short
      if (fPos.size() + 4 > kMost) {  // 16 bit indices: the next band starts with the point before
        const size_t keep = have ? 4 : 0;
        const std::vector<SkPoint> p4(fPos.end() - keep, fPos.end());
        const std::vector<SkColor> c4(fCol.end() - keep, fCol.end());
        flush();
        fPos = p4;
        fCol = c4;
      }
      const uint16_t at = (uint16_t)fPos.size();
      for (float side : {fOut * k, fIn * k, -fIn * k, -fOut * k}) fPos.push_back({pts[i].x() + m.x() * side, pts[i].y() + m.y() * side});
      const SkColor own = colorAt(i), core = whole(own), none = SkColorSetA(own, 0);
      fCol.insert(fCol.end(), {none, core, core, none});
      if (have)
        for (uint16_t s = 0; s < 3; ++s) quad((uint16_t)(at - 4 + s), (uint16_t)(at + s));
      have = true;
    }
  }

  // as a round pen draws it, in a solid colour: round ends, a round corner where the line turns sharply, a dot for one point alone
  void pen(const SkPoint* pts, size_t n, SkColor ink) {
    if (!n) return;
    size_t from = 0;
    dot(pts[0], ink);
    for (size_t i = 1; i < n; ++i) {
      if (i + 1 < n) {
        const SkPoint a = pts[i] - pts[i - 1], b = pts[i + 1] - pts[i];
        if (a.x() * b.x() + a.y() * b.y() > 0) continue;  // less than a right angle: the mitre is a fraction of a pixel
      }
      line(pts + from, i + 1 - from, [ink](size_t) { return ink; });
      dot(pts[i], ink);
      from = i;
    }
  }

 private:
  static constexpr size_t kMost = 65000;
  SkColor whole(SkColor own) const { return SkColorSetA(own, (U8CPU)std::lround(SkColorGetA(own) * fFull)); }
  void quad(uint16_t p, uint16_t q) { fIdx.insert(fIdx.end(), {p, (uint16_t)(p + 1), q, (uint16_t)(p + 1), (uint16_t)(q + 1), q}); }
  void dot(SkPoint at, SkColor ink) {
    constexpr int kSides = 8;  // lines are a few pixels wide
    constexpr float h = .70710678f;
    static constexpr SkPoint kRound[kSides] = {{1, 0}, {h, h}, {0, 1}, {-h, h}, {-1, 0}, {-h, -h}, {0, -1}, {h, -h}};
    if (fPos.size() + 2 * kSides + 1 > kMost) flush();
    const SkColor core = whole(ink), none = SkColorSetA(ink, 0);
    const uint16_t mid = (uint16_t)fPos.size();
    fPos.push_back(at);
    fCol.push_back(core);
    for (const SkPoint& d : kRound) {
      fPos.push_back({at.x() + d.x() * fIn, at.y() + d.y() * fIn});
      fPos.push_back({at.x() + d.x() * fOut, at.y() + d.y() * fOut});
      fCol.push_back(core);
      fCol.push_back(none);
    }
    for (int i = 0; i < kSides; ++i) {
      const uint16_t p = (uint16_t)(mid + 1 + 2 * i), q = (uint16_t)(mid + 1 + 2 * ((i + 1) % kSides));
      fIdx.insert(fIdx.end(), {mid, p, q});
      quad(p, q);
    }
  }
  SkCanvas* fC;
  float fOut, fIn, fFull;
  std::vector<SkPoint> fPos;
  std::vector<SkColor> fCol;
  std::vector<uint16_t> fIdx;
};

template <class ColorAt>
inline void polylineOf(SkCanvas* c, const SkPoint* pts, size_t n, float width, ColorAt colorAt) {
  if (c && n > 1) LineMesh(c, width).line(pts, n, colorAt);
}
inline void polyline(SkCanvas* c, const SkPoint* pts, size_t n, float width, SkColor color) {
  polylineOf(c, pts, n, width, [color](size_t) { return color; });
}
inline void polyline(SkCanvas* c, const std::vector<SkPoint>& pts, float width, SkColor color) { polyline(c, pts.data(), pts.size(), width, color); }

// The shape between two lines with the same number of points, each point of both in its own colour (no soft edge: it lies
// under a line or is see-through).
template <class ColorAt>
inline void bandBetween(SkCanvas* c, const SkPoint* a, const SkPoint* b, size_t n, ColorAt colorAt) {
  if (!c || n < 2 || n > 32000) return;
  std::vector<SkPoint> pos(n * 2);
  std::vector<SkColor> col(n * 2);
  for (size_t i = 0; i < n; ++i) {
    pos[2 * i] = a[i];
    pos[2 * i + 1] = b[i];
    col[2 * i] = col[2 * i + 1] = colorAt(i);
  }
  c->drawVertices(SkVertices::MakeCopy(SkVertices::kTriangleStrip_VertexMode, (int)pos.size(), pos.data(), nullptr, col.data()), SkBlendMode::kDst, SkPaint());
}

// The shape between a line through many points and a level line at `base`, filled: the cheap stand-in for a closed path
// with a fill or an up-down gradient. `colorAt(y)` gives the colour at a height; between the line and the level the GPU
// goes straight from one to the other, which is exactly an up-down gradient that has no stop in between. The line's edge
// fades over one device pixel.
template <class ColorAt>
inline void areaUnder(SkCanvas* c, const SkPoint* pts, size_t n, float base, ColorAt colorAt) {
  if (!c || n < 2) return;
  const float px = 1 / std::max(0.01f, c->getLocalToDeviceAs3x3().getMinScale());
  std::vector<SkPoint> pos;
  std::vector<SkColor> col;
  std::vector<uint16_t> idx;
  auto flush = [&] {
    if (!idx.empty())
      c->drawVertices(SkVertices::MakeCopy(SkVertices::kTriangles_VertexMode, (int)pos.size(), pos.data(), nullptr, col.data(), (int)idx.size(), idx.data()),
                      SkBlendMode::kDst, SkPaint());
    pos.clear(); col.clear(); idx.clear();
  };
  pos.reserve(std::min<size_t>(n, 21000) * 3);
  col.reserve(pos.capacity());
  idx.reserve(std::min<size_t>(n, 21000) * 12);
  const SkColor low = colorAt(base);
  for (size_t i = 0; i < n; ++i) {
    // away from the level line, across the line
    const SkPoint a = pts[i > 0 ? i - 1 : i], b = pts[i + 1 < n ? i + 1 : i];
    SkPoint m{-(b.y() - a.y()), b.x() - a.x()};
    const float ml = std::sqrt(m.x() * m.x() + m.y() * m.y());
    const float side = pts[i].y() <= base ? -1.f : 1.f;
    if (ml < 1e-6f) m = {0, side}; else { m = {m.x() / ml, m.y() / ml}; if (m.y() * side < 0) m = {-m.x(), -m.y()}; }
    if (pos.size() + 3 > 65000) {
      const std::vector<SkPoint> p3(pos.end() - 3, pos.end());
      const std::vector<SkColor> c3(col.end() - 3, col.end());
      flush();
      pos = p3;
      col = c3;
    }
    const uint16_t at = (uint16_t)pos.size();
    const SkColor here = colorAt(pts[i].y());
    // the edge fades from half a pixel inside the line to half a pixel outside it, as an antialiased edge does
    pos.push_back({pts[i].x() + m.x() * px / 2, pts[i].y() + m.y() * px / 2});
    pos.push_back({pts[i].x() - m.x() * px / 2, pts[i].y() - m.y() * px / 2});
    pos.push_back({pts[i].x(), base});
    col.insert(col.end(), {SkColorSetA(here, 0), here, low});
    if (at >= 3)
      for (uint16_t s = 0; s < 2; ++s) {
        const uint16_t p0 = (uint16_t)(at - 3 + s), q0 = (uint16_t)(at + s);
        idx.insert(idx.end(), {p0, (uint16_t)(p0 + 1), q0, (uint16_t)(p0 + 1), (uint16_t)(q0 + 1), q0});
      }
  }
  flush();
}

}  // namespace fn::ui
