// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "arrange/slide_pic.h"

#include <algorithm>
#include <cmath>

#include "core/ui/relief.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"

namespace fn::ui {

namespace {
constexpr size_t kMost = 80u << 20;  // the kept picture is never bigger than this (a 4K window takes 30 MB)
int around(int a, int n) { const int r = a % n; return r < 0 ? r + n : r; }
double areaOf(const SkIRect& r) { return double(r.width()) * r.height(); }
}  // namespace

bool SlidePic::whole(double x, double y, SkIPoint& at) {
  if (std::fabs(x) > 1e9 || std::fabs(y) > 1e9 || std::fabs(x - std::round(x)) > 0.02 || std::fabs(y - std::round(y)) > 0.02) return false;
  at = {(int)std::lround(x), (int)std::lround(y)};
  return true;
}

// each area has a fixed cost of its own
void SlidePic::put(std::vector<SkIRect>& list, SkIRect r) {
  if (r.isEmpty()) return;
  for (size_t i = 0; i < list.size();) {
    SkIRect j = r;
    j.join(list[i]);
    if (areaOf(j) > 1.3 * (areaOf(r) + areaOf(list[i]))) { ++i; continue; }
    r = j;
    list.erase(list.begin() + (long)i);
    i = 0;
  }
  list.push_back(r);
}

void SlidePic::mark(const SkRect& r, float k1, SkIPoint to) {
  if (!s || guard || all) return;
  put(stale, SkRect::MakeLTRB(r.left() * k1, r.top() * k1, r.right() * k1, r.bottom() * k1).roundOut().makeOffset(to.x(), to.y()));
  if (stale.size() > 24) all = true;
}

void SlidePic::drop() {
  s.reset();
  stale.clear();
  all = true;
  shown = moved = false;
  n.bytes = 0;
}

bool SlidePic::draw(SkCanvas* c, const SkRect& a, float k1, SkIPoint to, bool clear, const std::function<void(int, std::vector<SkIRect>&)>& more, const std::function<void(SkCanvas*)>& paint) {
  const SkMatrix m = c->getLocalToDeviceAs3x3();
  const SkISize want{(int)std::lround(a.width() * k1), (int)std::lround(a.height() * k1)};
  const float ox = a.left() * k1 + m.getTranslateX(), oy = a.top() * k1 + m.getTranslateY();
  const size_t bytes = (size_t)std::max(0, want.width()) * (size_t)std::max(0, want.height()) * (size_t)std::max(4, c->imageInfo().bytesPerPixel());
  // its upper left corner on a whole pixel; its clip rounds the other two sides as `want` does
  if (!surfaceOf(c) || want.isEmpty() || bytes > kMost || std::fabs(ox - std::round(ox)) > 0.02f || std::fabs(oy - std::round(oy)) > 0.02f || !m.isScaleTranslate() || m.getScaleX() != k1 || m.getScaleY() != k1) {
    all = true;
    return false;
  }
  if (!s || size != want || s->imageInfo().colorType() != c->imageInfo().colorType()) {
    SkImageInfo ii = c->imageInfo().makeDimensions(want);
    if (clear) ii = ii.makeAlphaType(kPremul_SkAlphaType);
    s = c->makeSurface(ii);
    all = true;
    if (!s) return false;
    size = want;
    n.bytes = bytes;
  }
  const SkIRect view = SkIRect::MakeSize(size);
  std::vector<SkIRect> draw;  // pixels of the view
  const int dx = to.x() - at.x(), dy = to.y() - at.y();
  all |= k != k1 || std::abs(dx) >= size.width() || std::abs(dy) >= size.height();
  if (!all) {
    for (const SkIRect& r : stale) put(draw, r.makeOffset(-to.x(), -to.y()));
    if (dx) put(draw, dx > 0 ? SkIRect::MakeLTRB(size.width() - dx, 0, size.width(), size.height()) : SkIRect::MakeLTRB(0, 0, -dx, size.height()));
    if (dy) put(draw, dy > 0 ? SkIRect::MakeLTRB(0, size.height() - dy, size.width(), size.height()) : SkIRect::MakeLTRB(0, 0, size.width(), -dy));
    std::vector<SkIRect> names;
    if (more) more(dx, names);
    for (const SkIRect& r : names) put(draw, r);
    double sum = 0;
    for (SkIRect& r : draw) if (r.intersect(view)) sum += areaOf(r); else r.setEmpty();
    all = sum > 0.7 * areaOf(view);
  }
  if (all) draw = {view};
  n.share = 0;
  for (const SkIRect& r : draw) n.share += areaOf(r) / areaOf(view);
  ++(all ? n.whole : n.kept);
  at = to;
  k = k1;
  stale.clear();
  all = false;
  shown = true;
  // the picture goes round: an area over its seam is drawn in pieces. then(view area, where it lies in the kept picture)
  auto pieces = [&](const SkIRect& r, auto&& then) {
    for (int y = r.top(); y < r.bottom();) {
      const int ky = around(y + at.y(), size.height()), h = std::min(r.bottom() - y, size.height() - ky);
      for (int px = r.left(); px < r.right();) {
        const int kx = around(px + at.x(), size.width()), w = std::min(r.right() - px, size.width() - kx);
        then(SkIRect::MakeXYWH(px, y, w, h), SkIPoint{kx, ky});
        px += w;
      }
      y += h;
    }
  };
  const Depth q(s->getCanvas(), k1);  // with the 3D look what is drawn into the picture has its depth too
  for (const SkIRect& r : draw) {
    if (r.isEmpty()) continue;
    pieces(r, [&](const SkIRect& v, SkIPoint in) {
      q->save();
      q->clipIRect(SkIRect::MakeXYWH(in.x(), in.y(), v.width(), v.height()));
      if (clear) q->clear(SK_ColorTRANSPARENT);
      q->translate(std::round(in.x() - v.left() - a.left() * k1), std::round(in.y() - v.top() - a.top() * k1));
      q->scale(k1, k1);
      paint(q);
      q->restore();
    });
  }
  // onto the screen, pixel on pixel
  const int left = (int)std::lround(ox), top = (int)std::lround(oy);
  SkIRect seen = c->getDeviceClipBounds().makeOffset(-left, -top);
  if (!seen.intersect(view)) return true;
  SkPaint copy;
  if (!clear) copy.setBlendMode(SkBlendMode::kSrc);
  SkPixmap pm, part;
  const bool raster = s->peekPixels(&pm);
  pieces(seen, [&](const SkIRect& v, SkIPoint in) {
    c->save();
    c->resetMatrix();
    const SkIRect d = v.makeOffset(left, top);
    c->clipIRect(d);
    if (!raster) s->draw(c, float(d.left() - in.x()), float(d.top() - in.y()), SkSamplingOptions(), &copy);
    else if (pm.extractSubset(&part, SkIRect::MakeXYWH(in.x(), in.y(), v.width(), v.height())))  // a draw of the whole surface would copy all of it first
      if (sk_sp<SkImage> img = SkImages::RasterFromPixmap(part, nullptr, nullptr)) c->drawImage(img, (float)d.left(), (float)d.top(), SkSamplingOptions(), &copy);
    c->restore();
  });
  return true;
}

}  // namespace fn::ui
