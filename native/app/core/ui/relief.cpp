// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the 3D look (relief.h).
#include "core/ui/relief.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/ui/theme.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkImage.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradientShader.h"

namespace fn::ui {

namespace {
thread_local ReliefCanvas* gLive = nullptr;
ReliefCanvas::Count gCount;

int light(SkColor c) { return std::max({SkColorGetR(c), SkColorGetG(c), SkColorGetB(c)}); }

// Saved shadows. The soft shadow of a rounded button is the same picture at every width and height, only its middle is longer:
// each corner size is blurred once, kept, and stretched in its middle. Small shapes, dials and hands are kept whole. So nothing
// is blurred while drawing. At most kMost of them, the one not used for longest goes first; a whole window needs about ten.
struct Shade {
  struct Key { int rad, blur, w, h; uint32_t path; bool operator==(const Key&) const = default; };
  struct One { Key key; sk_sp<SkImage> pic; int edge, mid; unsigned used; };
};
constexpr size_t kMost = 128;
std::vector<Shade::One> gShades;
unsigned gClock = 0;

// at = whole pixels; rad and blur in quarter pixels. path = a shape of its own, as it lies in `at`
void shadow(SkCanvas* c, const SkIRect& at, float rad, float blur, SkColor color, const SkPath* path) {
  const int b4 = std::max(1, (int)std::lround(blur * 4)), r4 = (int)std::lround(rad * 4);
  const float B = b4 / 4.f, R = r4 / 4.f;
  const int out = (int)std::ceil(B * 3) + 1, in = (int)std::ceil(R + B * 3) + 1;
  const bool nine = !path && at.width() > 2 * in && at.height() > 2 * in;
  Shade::Key key{r4, b4, nine ? 0 : at.width(), nine ? 0 : at.height(), 0};
  if (path) {
    key.path = 2166136261u;
    for (int i = 0; i < path->countPoints(); ++i) for (float v : {path->getPoint(i).x(), path->getPoint(i).y()}) key.path = (key.path ^ (uint32_t)std::lround(v * 4)) * 16777619u;
  }
  Shade::One* one = nullptr;
  for (Shade::One& o : gShades) if (o.key == key) { one = &o; break; }
  if (!one) {
    const int w = nine ? 2 * in + 1 : at.width(), h = nine ? 2 * in + 1 : at.height();
    sk_sp<SkSurface> s = SkSurfaces::Raster(SkImageInfo::MakeA8(w + 2 * out, h + 2 * out));
    if (!s) return;
    if (gShades.size() >= kMost) gShades.erase(std::min_element(gShades.begin(), gShades.end(), [](const auto& a, const auto& o) { return a.used < o.used; }));
    SkPaint q;
    q.setAntiAlias(true);
    q.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, B));  // no glow: a dark shadow
    const auto o = (float)out;
    if (path) s->getCanvas()->drawPath(path->makeTransform(SkMatrix::Translate(o, o)), q);
    else s->getCanvas()->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(o, o, (float)w, (float)h), R, R), q);
    gShades.push_back({key, s->makeImageSnapshot(), out, nine ? out + in : 0, 0});
    one = &gShades.back();
    ++gCount.blurs;
  }
  one->used = ++gClock;
  SkPaint q;
  q.setColor(color);
  const SkRect to = SkRect::Make(at.makeOutset(one->edge, one->edge));
  if (nine) c->drawImageNine(one->pic.get(), SkIRect::MakeXYWH(one->mid, one->mid, 1, 1), to, SkFilterMode::kNearest, &q);
  else c->drawImage(one->pic, to.left(), to.top(), SkSamplingOptions(), &q);
}

enum What { None, Button, Dial, Hand, Well };
float height(What t) { return t == Button ? 0.8f : t == Well ? -0.8f : t == Dial ? 3.2f : 2.6f; }  // points over the panel

// What a shape is, by the language the whole app is drawn in (docs/native-ui/design-language.md): a button has the theme's
// control grey or an accent, a sunk box the theme's well. s = points for each of the view's own units
What what(const SkRRect& rr, const SkPath* path, const SkPaint& p, float s) {
  if (p.getStyle() != SkPaint::kFill_Style || p.getShader() || p.getMaskFilter() || p.getColorFilter()) return None;
  const float w = rr.width() * s, h = rr.height() * s, lim = std::min(w, h);
  if (lim < 8 || w > 1200) return None;
  const SkColor c = p.getColor();
  const int l = light(c), sat = l - (int)std::min({SkColorGetR(c), SkColorGetG(c), SkColorGetB(c)});
  if (SkColorGetA(c) < 200) return None;
  if (path) return w >= 9 && w <= 13 && h >= 9.5f && h <= 14 && path->countPoints() <= 24 && (l > 200 && (sat < 30 || sat > 100)) ? Hand : None;
  const Theme& t = pageTheme();
  const int well = light(t.well), panel = light(t.panel), control = light(t.strip), tint = std::max(14, 2 + light(t.strip) - (int)std::min({SkColorGetR(t.strip), SkColorGetG(t.strip), SkColorGetB(t.strip)}));
  const float r = rr.radii(SkRRect::kUpperLeft_Corner).x() * s;
  if (std::fabs(w - h) < 0.6f && std::fabs(r * 2 - w) < 0.8f)
    return w >= 11 && w <= 60 && sat < tint + 10 && (t.light ? l >= control - 40 : l >= (well + panel) / 2 && l <= control + 60) ? Dial : None;
  if (l > 150 && sat < 30 && r >= 1 && w >= 8 && w <= 16 && h >= 10 && h <= 24) return Hand;
  const bool pale = sat < tint;
  const bool grey = pale && (t.light ? l > (well + control) / 2 && l <= (control + panel) / 2 : l > (panel + control) / 2 && l <= control + 34);
  if (r >= 0.9f && lim >= 13 && h <= 70 && w <= 290 && (grey || (sat >= 40 && l >= 0x60))) return Button;
  // on paper a channel's small buttons stand on grey and are as dark as a field: their size tells them apart
  if (t.light && pale && r >= 0.9f && w >= 18 && w <= 40 && h >= 16 && h <= 26 && l >= well - 12 && l <= (control + panel) / 2) return Button;
  if (l <= (well + panel) / 2 && l >= (t.light ? well - 12 : 0) && sat < tint && lim >= 9 && w < 420 && h < 400) return Well;
  return None;
}
}  // namespace

ReliefCanvas::ReliefCanvas(SkCanvas* c, float k) : SkPaintFilterCanvas(c), fC(c), fK(k), fOuter(gLive) { gLive = this; }
ReliefCanvas::~ReliefCanvas() { gLive = fOuter; }

SkSurface* ReliefCanvas::under(const SkCanvas* c) {
  for (const ReliefCanvas* r = gLive; r; r = r->fOuter) if (r == c) return r->fC->getSurface();
  return nullptr;
}

ReliefCanvas::Count ReliefCanvas::count() {
  Count n = gCount;
  for (const Shade::One& o : gShades) n.bytes += (size_t)o.pic->width() * (size_t)o.pic->height();
  return n;
}

void ReliefCanvas::onDrawRect(const SkRect& r, const SkPaint& p) { shape(SkRRect::MakeRect(r), nullptr, p, [&] { SkPaintFilterCanvas::onDrawRect(r, p); }); }
void ReliefCanvas::onDrawRRect(const SkRRect& r, const SkPaint& p) { shape(r, nullptr, p, [&] { SkPaintFilterCanvas::onDrawRRect(r, p); }); }
void ReliefCanvas::onDrawOval(const SkRect& r, const SkPaint& p) { shape(SkRRect::MakeOval(r), nullptr, p, [&] { SkPaintFilterCanvas::onDrawOval(r, p); }); }
void ReliefCanvas::onDrawPath(const SkPath& a, const SkPaint& p) {
  SkRRect rr;
  SkRect r;
  auto go = [&] { SkPaintFilterCanvas::onDrawPath(a, p); };
  if (p.getStyle() != SkPaint::kFill_Style || a.countPoints() > 40) return go();
  if (a.isRRect(&rr)) shape(rr, nullptr, p, go);
  else if (a.isOval(&r)) shape(SkRRect::MakeOval(r), nullptr, p, go);
  else if (a.isRect(&r)) shape(SkRRect::MakeRect(r), nullptr, p, go);
  else shape(SkRRect::MakeRect(a.getBounds()), &a, p, go);
}

template <class F> void ReliefCanvas::shape(const SkRRect& rr, const SkPath* path, const SkPaint& p, F&& draw) {
  const SkMatrix m = getTotalMatrix();
  const float sx = m.getScaleX(), s = sx / fK;
  const What t = m.isScaleTranslate() && s > 0.2f && m.getScaleY() == sx ? what(rr, path, p, s) : None;
  if (t == None || quickReject(rr.getBounds().makeOutset(10 / s, 12 / s))) return draw();
  ++gCount.shapes;
  const SkRect b = rr.getBounds();
  const float up = height(t), rad = rr.radii(SkRRect::kUpperLeft_Corner).x();
  // all that is added lies on whole pixels, at every interface size and on every screen: where the shape's own edges are, rounded
  const SkIRect d = m.mapRect(b).round();
  auto back = [&](float l, float y, float r, float e) {  // device pixels in the shape's own units
    return SkRect::MakeLTRB((l - m.getTranslateX()) / sx, (y - m.getTranslateY()) / sx, (r - m.getTranslateX()) / sx, (e - m.getTranslateY()) / sx);
  };
  const bool paper = pageTheme().light;  // on a light ground a dark line weighs more and a light one less
  if (up > 0) {  // what it stands on: a soft shadow, a little below
    const SkIRect at = d.makeOffset(0, std::max(1, (int)std::lround(up * 0.6f * fK)));
    SkPath own;
    if (path) own = path->makeTransform(SkMatrix(m).postTranslate((float)-d.left(), (float)-d.top()));
    fC->save();
    fC->resetMatrix();
    shadow(fC, at, std::min(rad * sx, (float)std::min(at.width(), at.height()) / 2), std::max(0.3f, up * 0.45f) * fK, SkColorSetARGB(paper ? 72 : 128, 0, 0, 0), path ? &own : nullptr);
    fC->restore();
  }
  draw();
  const float e = std::min(1.f, std::fabs(up) / 3);
  const auto R = (float)std::lround(rad * sx);
  auto line = [&](int y, SkColor k) {
    SkPaint q;
    q.setColor(k);
    fC->drawRect(back((float)d.left() + R, (float)y, (float)d.right() - R, (float)y + 1), q);
  };
  const SkColor lit = SkColorSetARGB(int(255 * (paper ? 0.5f : 0.08f + 0.1f * e)), 255, 255, 255), dark = SkColorSetARGB(int(255 * (0.16f + 0.16f * e) * (paper ? 0.6f : 1)), 0, 0, 0);
  if (t == Button) {
    line(d.top(), lit);
    line(d.bottom() - 1, dark);
  } else if (t == Well) {  // its upper wall throws a short shadow on the ground, the lower lip takes the light
    const float deep = std::max(1.f, std::round(2.4f * fK)), in = std::round(rad * sx * 0.3f);
    const SkRect to = back((float)d.left() + in, (float)d.top(), (float)d.right() - in, (float)d.top() + deep);
    const SkColor k[2] = {paper ? 0x30000000 : 0x80000000, 0};
    const SkPoint at[2] = {{0, to.top()}, {0, to.bottom()}};
    SkPaint q;
    q.setShader(SkGradientShader::MakeLinear(at, k, nullptr, 2, SkTileMode::kClamp));
    fC->drawRect(to, q);
    line(d.bottom() - 1, SkColorSetARGB(paper ? 90 : 18, 255, 255, 255));
  } else {  // round or free outlines: one line that goes from light above to dark below
    const float px = 1 / sx;
    SkPaint q;
    q.setAntiAlias(true);
    q.setStyle(SkPaint::kStroke_Style);
    q.setStrokeWidth(px * 1.2f);
    const SkColor k[3] = {SkColorSetARGB(t == Hand ? 0 : 76, 255, 255, 255), 0, 0x6b000000};
    const SkPoint at[2] = {{b.left(), b.top()}, {b.left() + b.width() * 0.2f, b.bottom()}};
    q.setShader(SkGradientShader::MakeLinear(at, k, nullptr, 3, SkTileMode::kClamp));
    if (path) fC->drawPath(*path, q);
    else { SkRRect in = rr; in.inset(px * 0.6f, px * 0.6f); fC->drawRRect(in, q); }
  }
}

}  // namespace fn::ui
