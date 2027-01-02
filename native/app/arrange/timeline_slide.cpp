// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: while the song scrolls, or runs under the playhead, its picture is kept and slides; only the strip that comes
// into view is drawn, and what stands still on the screen (a clip's name at the left edge). Before (2 Jan 2027) every frame of a
// scroll drew every clip again.
// - One picture as big as the view, used round: the song's pixel (x, y) lies at (x mod width, y mod height), so a scroll copies
//   nothing. It is there only while something scrolls, and never over kMost.
// - Once the scroll rests the song is drawn as always, straight into the window: what stands still is the same picture, pixel
//   for pixel, as without all this.
// - Anything out of the ordinary (a clip in the hand, the stage, an editor in a clip) draws as always: canSlide().
#include <algorithm>
#include <cmath>
#include <utility>

#include "arrange/arrange.h"
#include "arrange/clip_info.h"
#include "arrange/draw_util.h"
#include "arrange/measure.h"
#include "core/ui/relief.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"
#include "video/film_row.h"

namespace fn::ui {

bool ArrTimeline::slides = true;

namespace {
constexpr double kRest = 0.12, kRestPlaying = 0.5;  // seconds without a move: the scroll is over
constexpr size_t kMost = 80u << 20;                 // the kept picture is never bigger than this (a 4K window takes 30 MB)
constexpr float kNames = 240, kNamesMost = 480;     // points at the left edge that are drawn anew: names and read-outs stand there
int around(int a, int n) { const int r = a % n; return r < 0 ? r + n : r; }
double areaOf(const SkIRect& r) { return double(r.width()) * r.height(); }
// two areas become one when that draws little more than they do: each has a fixed cost of its own
void put(std::vector<SkIRect>& list, SkIRect r) {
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
}  // namespace

bool ArrTimeline::slidePlace(SkIPoint& at) const {
  const double k = pixelScale(), x = fS->fV.x0 * fS->fV.ppb * k, y = double(fS->fV.y0) * k;
  if (std::fabs(x) > 1e9 || std::fabs(y) > 1e9 || std::fabs(x - std::round(x)) > 0.02 || std::fabs(y - std::round(y)) > 0.02) return false;
  at = {(int)std::lround(x), (int)std::lround(y)};
  return true;
}

bool ArrTimeline::canSlide() const {
  const song::Song* S = fS->fSong.get();
  if (!slides || !S || S->liveOn || !window() || winScale() != 1) return false;
  if (fG != G::None && fG != G::Hand && fG != G::Pan && fG != G::Scrub) return false;
  if (fS->heldRow >= 0 || fS->laneSlide || fS->picOn() || fS->picShade() > 0 || fS->clipWork || !fS->autoSlot().isEmpty() || fS->recordingAudio) return false;
  if (stageLook.clips || stageLook.tracks || stageLook.lines || measureLook.waves || edge.gridR == "hatch" || fS->tool == ArrangeScreen::Tool::Warp) return false;
  if (fS->filmRow && !fS->filmRow->hidden()) return false;
  // an empty song says in the middle of the window what to do first
  return std::any_of(S->tracks.begin(), S->tracks.end(), [](const song::Track& t) { return !t.clips.empty(); });
}

void ArrTimeline::slid() {
  if (!canSlide()) { keptEnd(); invalidate(); return; }
  const double t = now(), rest = fS->playing() ? kRestPlaying : kRest;
  if (t != fKept.last) fKept.run = fKept.last >= 0 && t > fKept.last && t - fKept.last <= rest ? fKept.run + 1 : 1;
  fKept.last = t;
  fKept.moved = true;
  fKept.guard = true;  // all of it goes on the screen, none of it has to be drawn
  invalidate();
  fKept.guard = false;
  wakeAt(t + rest);
}

void ArrTimeline::keptEnd() {
  const bool shown = fKept.shown;
  fKept.s.reset();
  fKept.stale.clear();
  fKept.all = true;
  fKept.shown = false;
  fKept.run = 0;
  fKept.moved = false;
  fKept.n.bytes = 0;
  if (shown) invalidate();
}

void ArrTimeline::wake(double t) {
  if (fKept.last < 0) return;
  const double due = fKept.last + (fS->playing() ? kRestPlaying : kRest);
  if (t + 1e-6 < due) { wakeAt(due); return; }
  fKept.last = -1;
  keptEnd();
}

void ArrTimeline::changed(const SkRect& win) {
  if (!fKept.s || fKept.guard || fKept.all) return;
  const float k = pixelScale();
  const SkRect a = winArea();
  SkRect r = win;
  SkIPoint at;
  if (!slidePlace(at)) { fKept.all = true; return; }
  if (!r.intersect(a)) return;
  put(fKept.stale, SkRect::MakeLTRB((r.left() - a.left()) * k, (r.top() - a.top()) * k, (r.right() - a.left()) * k, (r.bottom() - a.top()) * k).roundOut().makeOffset(at.x(), at.y()));
  if (fKept.stale.size() > 24) fKept.all = true;
}

// What a sideways scroll does not carry along: the name and the read-outs of a clip that begins left of the view stand at its left
// edge, and the facts at the clip's other end have less and less room. Pixels of the view.
void ArrTimeline::slideNames(int dx, std::vector<SkIRect>& out) const {
  const song::Song* S = fS->fSong.get();
  const float k = pixelScale(), move = std::abs(dx) / k, H = area().bottom(), W = bounds().width(), left = area().left(), top = area().top();
  auto px = [&](float l, float t, float r, float b) { return SkRect::MakeLTRB((l - left) * k, (t - top) * k, (r - left) * k, (b - top) * k).roundOut(); };
  float column = kNames;
  for (size_t i = 0; i < S->tracks.size(); ++i) {
    const float y = fS->fRowY[i] - fS->fV.y0, h = fS->rowHeight((int)i);
    if (!fS->rowShown((int)i) || y > H || y + h < 0) continue;
    const song::Track& t = S->tracks[i];
    for (size_t j = 0; j < t.clips.size(); ++j) {
      const song::Clip& c = t.clips[j];
      if (c.chain >= 0 && c.repI > 0) continue;
      if (xOf(c.start) > move + 8) continue;
      const SkRect whole = c.chain >= 0 && c.repN > 1 ? wholeRect((int)i, (int)j) : clipRect((int)i, (int)j);
      if (whole.right() < -move) continue;
      const float name = 110 + 8.f * std::max<size_t>(c.name.size() + 8, 12), end = whole.right() + move;  // never shorter than it is drawn
      const bool covered = nameLeft((int)i, (int)j, whole) > std::max(whole.left(), 0.f) + 6;            // it begins behind a clip that lies over it
      if (covered || name > kNamesMost || (end > kNames && end - name < 340 && whole.right() - move < W + 20)) out.push_back(px(left, y, std::min(end, W), y + std::min(h, 26.f)));
      else column = std::max(column, std::min(name, end));
    }
  }
  out.push_back(px(left, top, column + move, H));
}

bool ArrTimeline::paintKept(SkCanvas* c, const Ctx& x) {
  Kept& s = fKept;
  const bool moved = std::exchange(s.moved, false);
  if (!s.shown && (s.run < 2 || !moved)) return false;  // a single step of a wheel draws as always
  SkIPoint at;
  const SkMatrix m = c->getLocalToDeviceAs3x3();
  const float k = pixelScale();
  const SkRect a = area();
  const SkSize dev{a.width() * k, a.height() * k};
  const SkISize size{(int)std::lround(dev.width()), (int)std::lround(dev.height())};
  const float ox = a.left() * k + m.getTranslateX(), oy = a.top() * k + m.getTranslateY();
  // its upper left corner on a whole pixel; its clip rounds the other two sides as `size` does
  const bool whole = std::fabs(ox - std::round(ox)) < 0.02f && std::fabs(oy - std::round(oy)) < 0.02f;
  const size_t bytes = (size_t)std::max(0, size.width()) * (size_t)std::max(0, size.height()) * (size_t)std::max(4, c->imageInfo().bytesPerPixel());
  if (window()->drawingAll() || window()->probe || window()->paintingAside() || !surfaceOf(c) || !canSlide() || !slidePlace(at) || !whole || size.isEmpty() ||
      bytes > kMost || !m.isScaleTranslate() || m.getScaleX() != k || m.getScaleY() != k) {
    s.all = true;
    return false;
  }
  if (!s.s || s.size != size || s.s->imageInfo().colorType() != c->imageInfo().colorType()) {
    s.s = c->makeSurface(c->imageInfo().makeDimensions(size));
    s.all = true;
    if (!s.s) return false;
    s.size = size;
    s.n.bytes = bytes;
  }
  const SkIRect view = SkIRect::MakeSize(size);
  std::vector<SkIRect> draw;  // pixels of the view
  const int dx = at.x() - s.at.x(), dy = at.y() - s.at.y();
  s.all |= s.ppb != fS->fV.ppb || s.scale != fS->fV.scale || s.k != k || std::abs(dx) >= size.width() || std::abs(dy) >= size.height();
  if (!s.all) {
    for (const SkIRect& r : s.stale) put(draw, r.makeOffset(-at.x(), -at.y()));
    if (dx) put(draw, dx > 0 ? SkIRect::MakeLTRB(size.width() - dx, 0, size.width(), size.height()) : SkIRect::MakeLTRB(0, 0, -dx, size.height()));
    if (dy) put(draw, dy > 0 ? SkIRect::MakeLTRB(0, size.height() - dy, size.width(), size.height()) : SkIRect::MakeLTRB(0, 0, size.width(), -dy));
    std::vector<SkIRect> names;
    if (dx) slideNames(dx, names);
    for (const SkIRect& r : names) put(draw, r);
    double sum = 0;
    for (SkIRect& r : draw) if (r.intersect(view)) sum += areaOf(r); else r.setEmpty();
    s.all = sum > 0.7 * areaOf(view);
  }
  if (s.all) draw = {view};
  s.n.share = 0;
  for (const SkIRect& r : draw) s.n.share += areaOf(r) / areaOf(view);
  ++(s.all ? s.n.whole : s.n.kept);
  s.at = at;
  s.ppb = fS->fV.ppb;
  s.scale = fS->fV.scale;
  s.k = k;
  s.stale.clear();
  s.all = false;
  s.shown = true;
  // the picture goes round: an area over its seam is drawn in pieces. to(view area, where it lies in the kept picture)
  auto pieces = [&](const SkIRect& r, auto&& to) {
    for (int y = r.top(); y < r.bottom();) {
      const int ky = around(y + at.y(), size.height()), h = std::min(r.bottom() - y, size.height() - ky);
      for (int px = r.left(); px < r.right();) {
        const int kx = around(px + at.x(), size.width()), w = std::min(r.right() - px, size.width() - kx);
        to(SkIRect::MakeXYWH(px, y, w, h), SkIPoint{kx, ky});
        px += w;
      }
      y += h;
    }
  };
  const Depth q(s.s->getCanvas(), k);
  for (const SkIRect& r : draw) {
    if (r.isEmpty()) continue;
    pieces(r, [&](const SkIRect& v, SkIPoint in) {
      q->save();
      q->clipIRect(SkIRect::MakeXYWH(in.x(), in.y(), v.width(), v.height()));
      q->translate(std::round(in.x() - v.left() - a.left() * k), std::round(in.y() - v.top() - a.top() * k));
      q->scale(k, k);
      paintSong(q, x);
      q->restore();
    });
  }
  // onto the screen, pixel on pixel
  const int left = (int)std::lround(ox), top = (int)std::lround(oy);
  SkIRect seen = c->getDeviceClipBounds().makeOffset(-left, -top);
  if (!seen.intersect(view)) return true;
  SkPaint copy;
  copy.setBlendMode(SkBlendMode::kSrc);
  SkPixmap all, part;
  const bool raster = s.s->peekPixels(&all);
  pieces(seen, [&](const SkIRect& v, SkIPoint in) {
    c->save();
    c->resetMatrix();
    const SkIRect d = v.makeOffset(left, top);
    c->clipIRect(d);
    if (!raster) s.s->draw(c, float(d.left() - in.x()), float(d.top() - in.y()), SkSamplingOptions(), &copy);
    else if (all.extractSubset(&part, SkIRect::MakeXYWH(in.x(), in.y(), v.width(), v.height())))  // a draw of the whole surface would copy all of it first
      if (sk_sp<SkImage> img = SkImages::RasterFromPixmap(part, nullptr, nullptr)) c->drawImage(img, (float)d.left(), (float)d.top(), SkSamplingOptions(), &copy);
    c->restore();
  });
  return true;
}

}  // namespace fn::ui
