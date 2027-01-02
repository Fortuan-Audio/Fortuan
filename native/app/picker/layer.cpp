// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "picker/layer.h"

#include <algorithm>
#include <cmath>

#include "arrange/draw_util.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"

namespace fn::picker {
using ui::Ctx;
using ui::fillP;
using ui::lineP;
using ui::mix;
using ui::textAt;
using ui::withAlpha;

const Style& style() { static const Style s; return s; }

static SkFont fontOf(const TextKit& t, float size) { SkFont f = t.ui(); f.setSize(size); return f; }
float widthOf(const TextKit& t, const std::string& s, float size) { return utf8::width(fontOf(t, size), s); }
std::string fitted(const TextKit& t, const std::string& s, float size, float room) {
  const SkFont f = fontOf(t, size);
  if (utf8::width(f, s) <= room) return s;
  std::string k = s;
  while (!k.empty() && utf8::width(f, k + "…") > room) utf8::pop(k);
  while (!k.empty() && k.back() == ' ') k.pop_back();
  return k + "…";
}

namespace {
// there after about `response` seconds; damping 1 = never past it
ui::Spring spring(float response, float damping = 1) {
  ui::Spring s;
  const float w = 6.2831853f / response;
  s.stiff = w * w;
  s.damp = 2 * damping * w;
  return s;
}
SkRRect box(const SkRect& r, float corner) { return SkRRect::MakeRectXY(r, corner, corner); }
void line(SkCanvas* c, const SkRRect& r, SkColor col, float w = 1) {
  SkPaint p = lineP(col, w);
  p.setAntiAlias(true);
  SkRRect q = r;
  q.inset(w / 2, w / 2);
  c->drawRRect(q, p);
}
void tri(SkCanvas* c, SkPoint a, SkPoint b, SkPoint d, SkColor col) {
  const SkPoint v[3] = {a, b, d};
  c->drawPath(SkPath::Polygon({v, 3}, true), fillP(col));
}
void panel(SkCanvas* c, const Ctx& x, const SkRect& r, float corner) {
  c->drawRRect(box(r, corner), fillP(x.th.panel | 0xff000000));
  line(c, box(r, corner), x.th.tipEdge);
}
SkColor blend(SkColor from, SkColor to, float t) { return ui::mix(to, from, t); }
SkColor lampOf(const ui::Theme& th, SkColor own) { return own ? ui::litColor(th, own) : th.accent; }
// a wedge's box moves with its middle; what is drawn is cut out of a ring
SkPath wedgePath(SkPoint mid, float in, float out, float a0, float a1) {
  const float cut = 0.75f;  // half of the gap to the next one, the same at both ends
  const float ci = std::asin(std::min(1.f, cut / std::max(1.f, in))) * 57.29578f, co = std::asin(std::min(1.f, cut / std::max(1.f, out))) * 57.29578f;
  SkPathBuilder b;
  b.arcTo(SkRect::MakeXYWH(mid.x() - out, mid.y() - out, out * 2, out * 2), a0 + co - 90, a1 - a0 - 2 * co, true);
  b.arcTo(SkRect::MakeXYWH(mid.x() - in, mid.y() - in, in * 2, in * 2), a1 - ci - 90, a0 - a1 + 2 * ci, false);
  b.close();
  return b.detach();
}
SkPath hexPath(SkPoint c, float r) {
  SkPoint v[6];
  for (int i = 0; i < 6; ++i) v[i] = along(c, 30.f + 60.f * (float)i, r);
  return SkPath::Polygon({v, 6}, true);
}
}  // namespace

// ============================================================================================ the first picker

bool Board::named(int i) const {
  const Face& f = faces[(size_t)i];
  if (p.slots[(size_t)i].empty() || (p.shape == Shape::Compass && i < 8 && i % 2)) return false;  // between the four main ones: pictures
  // a column is read: its names stand under each other
  return p.labels == Labels::Text || p.labels == Labels::Both || !f.icon || (p.labels == Labels::Mix && (!f.clear || p.shape == Shape::Column));
}

Board::Board(const Picker& pick, Actions& a, const ui::Theme&, const TextKit& text, SkPoint at, SkSize room, const Feel& how) : p(pick), feel(how), fRoom(room) {
  const Style& S = style();
  for (const Slot& s : p.slots) { faces.push_back(a.face(s)); kinds.push_back(a.kind(s)); }
  const bool joined = wedged(), column = p.shape == Shape::Column;
  const bool cells = column || p.shape == Shape::Grid || p.shape == Shape::Row || p.shape == Shape::Honey;
  std::vector<SkSize> sizes;
  for (int i = 0; i < (int)p.slots.size(); ++i) {
    const Face& f = faces[(size_t)i];
    const bool pic = f.icon && p.labels != Labels::Text, least = p.shape == Shape::Compass && i < 8 && i % 2;
    const float w = named(i) ? std::min(S.mostText, std::ceil(widthOf(text, f.text, S.text))) : 0;
    SkSize z{S.side, S.side};
    if (column) z = {named(i) ? std::max(S.side, (pic ? S.icon + 16 : 10) + w + 14) : S.side, S.low};
    else if (least) z = joined ? SkSize{S.icon + 10, S.icon + 10} : SkSize{S.side * S.compass, S.side * S.compass};
    else if (named(i) && !pic) z = {std::max(S.side, w + 14), S.low};
    else if (named(i)) z = {std::max(S.side, w + 8), S.side};
    // a wedge holds what stands on it, not a box
    if (joined && !cells && !least) z = !named(i) ? SkSize{S.icon + 14, S.icon + 14} : pic ? SkSize{w + 4, S.icon + S.text + 10} : SkSize{w + 10, S.low - 4};
    sizes.push_back(z);
  }
  Metrics m = S.place;
  m.joined = joined;
  L = layOut(p.shape, sizes, at, room, p.size, m);
  refresh(a, text);
}

void Board::refresh(Actions& a, const TextKit& text) {
  const Style& S = style();
  faces.clear();
  kinds.clear();
  tags.clear();
  for (const Slot& s : p.slots) { faces.push_back(a.face(s)); kinds.push_back(a.kind(s)); }
  fHub = {};
  if (feel.middle == Middle::Tool) {
    const Slot was = feel.last ? a.lastTool() : Slot{}, now = was.empty() ? a.handTool() : was;  // what a click there brings
    if (!now.empty()) fHub = a.face(now).icon;
  }
  fRest = rest.empty() ? SkRect::MakeEmpty() : middleTag(-1, {std::ceil(widthOf(text, rest, S.tagText)) + 2 * S.tagPad, S.tagH});
  for (int i = 0; i < (int)L.spots.size(); ++i) {
    const Face& f = faces[(size_t)i];
    if (feel.middle != Middle::Name && named(i) && f.value.empty() && widthOf(text, f.text, S.text) <= S.mostText) { tags.push_back(SkRect::MakeEmpty()); continue; }  // it says it itself
    float w = widthOf(text, p.slots[(size_t)i].empty() ? "Empty" : f.text, S.tagText);
    if (!f.value.empty()) w += 7 + widthOf(text, f.value, S.tagText);
    if (!f.key.empty()) w += 9 + widthOf(text, f.key, S.tagText);
    const SkSize z{std::ceil(std::min(w, 240.f)) + 2 * S.tagPad, S.tagH};
    tags.push_back(feel.middle == Middle::Name ? middleTag(i, z) : beside(i, z, S.tagGap));
  }
}

SkRect Board::area(int i) const {
  SkRect r = L.area(i);
  r.outset(3, 3);
  if (feel.pointing == Pointing::Lift) { const float o = (style().lift + style().band) * L.scale + r.width() * style().bigger / 2; r.outset(o, o); }
  if (feel.pointing == Pointing::Line) r.join(SkRect::MakeXYWH(L.mid.x() - 2, L.mid.y() - 2, 4, 4));
  return r;
}

SkRect Board::kept(SkRect r) const {
  r.offset(std::max(0.f, 4 - r.left()) + std::min(0.f, fRoom.width() - 4 - r.right()), std::max(0.f, 4 - r.top()) + std::min(0.f, fRoom.height() - 4 - r.bottom()));
  return r;
}

bool Board::covers(const SkRect& r, float gap) const {
  const SkRect wide = r.makeOutset(gap, gap);
  for (int k = 0; k < (int)L.spots.size(); ++k) {
    const Spot& s = L.spots[(size_t)k];
    if (SkRect::Intersects(wide, L.wedges ? s.r : L.area(k))) return true;
    if (!L.wedges) continue;
    const int down = r.height() > 30 ? 3 : 1;  // points of the box that are looked at, from the middle to its edge
    for (int u = -4; u <= 4; ++u)
      for (int v = -down; v <= down; ++v) {
        const SkPoint q{r.centerX() + (float)u * r.width() / 8, r.centerY() + (float)v * r.height() / (2.f * (float)down)};
        const float d = SkPoint::Distance(q, L.mid);
        if (d > s.r0 - gap && d < s.r1 + gap && std::fabs(turned(bearing(L.mid, q) - s.a)) <= (s.a1 - s.a0) / 2 + 3) return true;
      }
  }
  return false;
}

// The name in the middle: under it where the picker is open there; in a ring on the side the hand is not, where it has room;
// else as near as it is free. i = -1: nothing is pointed at
SkRect Board::middleTag(int i, SkSize z) const {
  const Style& S = style();
  auto at = [&](SkPoint c) { return SkRect::MakeXYWH(std::round(c.x() - z.width() / 2), std::round(c.y() - z.height() / 2), z.width(), z.height()); };
  if (L.spots.empty()) return SkRect::MakeEmpty();
  if (L.open) {
    for (float t = S.below; t < 90; t += 2)
      if (const SkRect r = at(along(L.mid, L.turn + 180, t)); kept(r) == r && !covers(r, 3)) return r;
  } else if (L.rings) {
    SkPoint way{0, -1};
    if (i >= 0) { way = L.spots[(size_t)i].c() - L.mid; way.normalize(); }
    for (const float t : {16.f, 12.f, 8.f, 0.f})
      if (const SkRect r = at(L.mid - way * t); !covers(r, 2)) return r;
  }
  if (i >= 0) return beside(i, z, S.tagGap);
  const SkRect b = L.bounds();
  for (const float y : {b.bottom() + S.tagGap + z.height() / 2, b.top() - S.tagGap - z.height() / 2})
    if (const SkRect r = at({L.mid.x(), y}); kept(r).top() == r.top()) return kept(r);
  return beside(0, z, S.tagGap);
}

SkRect Board::beside(int i, SkSize z, float gap, const SkRect& without) const {
  const float w = z.width(), h = z.height();
  const SkPoint from = L.spots[(size_t)i].c();
  SkPoint way = from - L.mid;
  if (p.shape == Shape::Column) way = {1, 0};
  if (p.shape == Shape::Row) way = {0, -1};
  if (!way.normalize()) way = {0, -1};
  auto at = [&](SkPoint c) { return SkRect::MakeXYWH(std::round(c.x() - w / 2), std::round(c.y() - h / 2), w, h); };
  auto over = [&](const SkRect& r) { return SkRect::Intersects(r.makeOutset(gap, gap), without) || covers(r, gap); };
  SkRect r = at(from);
  for (float t = 0; t < 700 && over(r); t += 3) {
    r = at(from + way * t);
    if (SkRect::Intersects(r.makeOutset(gap, gap), without)) break;  // never on the far side of it
  }
  r = kept(r);
  if (!over(r)) return r;
  const SkRect b = L.bounds();
  const float dy = h / 2 + gap + 1, dx = w / 2 + gap + 1;
  float best = 1e9f;  // the free place beside the picker that is closest to the slot
  for (const SkPoint& q : {SkPoint{from.x(), b.top() - dy}, SkPoint{from.x(), b.bottom() + dy}, SkPoint{b.right() + dx, from.y()}, SkPoint{b.left() - dx, from.y()}, SkPoint{L.mid.x(), b.top() - dy}, SkPoint{L.mid.x(), b.bottom() + dy}})
    if (const SkRect k = kept(at(q)); !over(k))
      if (const float d = SkPoint::Distance({k.centerX(), k.centerY()}, from); d < best) { best = d; r = k; }
  return r;
}

// Along the outer edge of a slot, `at` from 0 to 1, `length` points long: its steps, or how far its dial is turned
void Board::rim(SkCanvas* c, const Ctx& x, int which, const Pose& pose, const std::function<SkPoint(float)>& at, float length) const {
  const Style& S = style();
  const ui::Theme& th = x.th;
  const Face& f = faces[(size_t)which];
  const float k = L.scale;
  auto run = [&](float a, float b, float w, SkColor col) {
    SkPathBuilder p;
    p.moveTo(at(a));
    for (int i = 1; i <= 12; ++i) p.lineTo(at(a + (b - a) * (float)i / 12));
    SkPaint q = lineP(col, w * k);
    q.setAntiAlias(true);
    c->drawPath(p.detach(), q);
  };
  auto mark = [&](int i) { return pose.ran != which || i >= pose.lit ? th.lab : pose.done && i < (int)pose.done->size() && !(*pose.done)[(size_t)i] ? ui::kindColor(th, ui::ValueKind::Level) : th.accent; };
  if (f.steps > 0) {
    const int n = std::min(f.steps, S.mostDots);
    const float step = S.dots * k / length, from = 0.5f - step * (float)(n - 1) / 2;
    for (int i = 0; i < n; ++i) {
      const SkPoint p = at(from + step * (float)i);
      c->drawRect(SkRect::MakeXYWH(p.x() - S.dot * k / 2, p.y() - S.dot * k / 2, S.dot * k, S.dot * k), fillP(mark(i)));
    }
    if (f.steps > n) run(from + step * ((float)n - 0.4f), from + step * ((float)n + 0.6f), 1, mark(n));
  }
  if (!f.bar || f.level < 0) return;
  const float lo = 0.1f, hi = 0.9f, v = lo + (hi - lo) * f.level, from = f.middle ? 0.5f : lo;
  run(lo, hi, S.bar, th.well);
  if (std::fabs(v - from) > 0.004f) run(from, v, S.bar, f.of == ui::ValueKind::None ? th.accent : ui::kindColor(th, f.of));
  if (pose.held != which) return;
  auto across = [&](float t, float in, float out, SkColor col) {  // a short line over the bar
    const SkPoint a = at(t), b = at(t + 0.01f);
    SkPoint n{b.y() - a.y(), a.x() - b.x()};
    if (!n.normalize()) return;
    SkPaint q = lineP(col, std::max(1.f, k));
    q.setAntiAlias(true);
    c->drawLine(a + n * (in * k), a + n * (out * k), q);
  };
  for (int i = 0; i < f.ticks; ++i) across(lo + (hi - lo) * (float)i / (float)std::max(1, f.ticks - 1), -5, -2.5f, th.lab);
  across(v, -4, 4, 0xffffffff);
}

void Board::slot(SkCanvas* c, const Ctx& x, int i, const Pose& pose, float heat) const {
  const Style& S = style();
  const ui::Theme& th = x.th;
  const Face& f = faces[(size_t)i];
  const Spot& s = L.spots[(size_t)i];
  const bool empty = p.slots[(size_t)i].empty(), column = p.shape == Shape::Column;
  const bool tool = p.slots[(size_t)i].id.rfind("tool:", 0) == 0, mine = f.on && tool;  // the tool in the hand; a switch has a lamp
  const Pointing how = pose.picked ? Pointing::Fill : feel.pointing;
  const float o = pose.each ? (*pose.each)[(size_t)i] : pose.open, k = L.scale;
  const float up = how == Pointing::Lift ? S.lift * k * heat : 0;
  float way = 1, z = 1, dir = s.a, half = (s.a1 - s.a0) / 2;  // on its way in
  if (o != 1) {
    if (feel.motion == Motion::Pop) way = z = 0.88f + 0.12f * o;
    else if (feel.motion == Motion::Unfold && L.rings) { dir = L.turn + turned(s.a - L.turn) * o; half *= 0.3f + 0.7f * o; }
    else if (feel.motion == Motion::Unfold) { way = 0.25f + 0.75f * o; z = 0.9f + 0.1f * o; }
    else if (feel.motion != Motion::None) { way = S.from + (1 - S.from) * o; z = S.scaleFrom + (1 - S.scaleFrom) * o; }
  }
  if (how == Pointing::Lift) z *= 1 + S.bigger * heat;
  SkPoint out = s.c() - L.mid;
  const float far_ = out.length();
  if (dir != s.a) out = along({0, 0}, dir, far_);
  SkPoint unit = out;
  if (!unit.normalize()) unit = {0, -1};
  const SkPoint at = L.mid + out * way + unit * up;
  SkAutoCanvasRestore back(c, true);
  const SkRect r = SkRect::MakeXYWH(-s.r.width() / 2 / k, -s.r.height() / 2 / k, s.r.width() / k, s.r.height() / k);
  const bool worked = pose.sel == i, own_ = grounds();
  const SkColor strip = th.strip | 0xff000000, plain = blend(strip, th.ink, mine ? S.held : 0.f), edge = th.btnEdge;
  const SkColor hot = how == Pointing::Fill ? th.accentFill : blend(strip, th.ink, how == Pointing::Lift ? 0.15f : 0.07f);
  SkColor ground = empty ? withAlpha(blend(plain, hot, heat * 0.5f), 0.5f + 0.4f * heat) : blend(plain, hot, heat);
  if (!own_) ground = withAlpha(ground, std::max(heat * (empty ? 0.6f : 1.f), mine ? 1.f : 0.f));  // only the pointed one, and the tool in the hand
  const float lined = how == Pointing::Line ? heat : 0;
  auto shape = [&](const SkPath& path) {
    if (!empty && own_) {
      SkPaint e = lineP(edge, 2);
      e.setAntiAlias(true);
      c->drawPath(path, e);
    }
    c->drawPath(path, fillP(ground));
    if (!worked && lined <= 0) return;
    SkAutoCanvasRestore in(c, true);
    c->clipPath(path, true);
    SkPaint e = lineP(withAlpha(th.accent, worked ? 1.f : lined), worked ? 4.f : 3.f);  // its inner half is seen
    e.setAntiAlias(true);
    c->drawPath(path, e);
  };
  const float band = how == Pointing::Edge && !empty ? heat : 0;
  if (L.wedges) {
    const float r0 = std::max(4.f, s.r0 * way + up), r1 = s.r1 * way + up + (how == Pointing::Lift ? S.band * k * heat : 0);
    shape(wedgePath(L.mid, r0, r1, dir - half, dir + half));
    if (band > 0) c->drawPath(wedgePath(L.mid, r1 - S.band, r1, dir - half, dir + half), fillP(withAlpha(th.accent, band)));
    if (f.steps > 0 || f.bar) {
      const float R = r1 - S.inside * k;
      rim(c, x, i, pose, [&](float t) { return along(L.mid, dir - half + 2 * half * t, R); }, R * 2 * half / 57.29578f);
    }
  } else if (L.hex > 0) {
    const SkPath cell = hexPath(at, (L.hex - (wedged() ? 0.f : 1.5f)) * z);
    shape(cell);
    if (band > 0) {  // along its outer side
      SkAutoCanvasRestore in(c, true);
      c->clipPath(cell, true);
      const SkRect b = cell.getBounds();
      c->drawRect(unit.y() < 0 ? SkRect::MakeLTRB(b.left(), b.top(), b.right(), b.top() + S.band) : SkRect::MakeLTRB(b.left(), b.bottom() - S.band, b.right(), b.bottom()), fillP(withAlpha(th.accent, band)));
    }
  }
  c->translate(at.x(), at.y());
  c->scale(k * z, k * z);
  if (!L.wedges && L.hex <= 0) {
    const float corner = ui::ctlCorner(wedged() ? 1.f : S.corner);
    if (!empty && own_) c->drawRRect(box(r.makeOutset(1, 1), corner > 0 ? corner + 1 : 0), fillP(edge));
    c->drawRRect(box(r, corner), fillP(ground));
    if (worked || lined > 0) line(c, box(r, corner), withAlpha(th.accent, worked ? 1.f : lined), worked ? 2.f : 1.5f);
    if (band > 0) {
      const bool side = column || std::fabs(unit.x()) > std::fabs(unit.y());
      const float w = S.band;
      c->drawRect(side ? (unit.x() > 0 && !column ? SkRect::MakeLTRB(r.right() - w, r.top(), r.right(), r.bottom()) : SkRect::MakeLTRB(r.left(), r.top(), r.left() + w, r.bottom()))
                       : (unit.y() > 0 ? SkRect::MakeLTRB(r.left(), r.bottom() - w, r.right(), r.bottom()) : SkRect::MakeLTRB(r.left(), r.top(), r.right(), r.top() + w)),
                  fillP(withAlpha(th.accent, band)));
    }
  }
  if (!L.wedges && (f.steps > 0 || f.bar)) {  // along its foot
    SkAutoCanvasRestore in(c, true);
    c->scale(1 / L.scale, 1 / L.scale);
    const float w = r.width() * L.scale * (L.hex > 0 ? 0.6f : 1.f), y = (r.bottom() - S.inside * 0.7f) * L.scale;
    rim(c, x, i, pose, [&](float t) { return SkPoint{-w / 2 + w * t, y}; }, w);
  }
  // on a solid blue slot everything is white; on a lighter one it stays what it is
  const SkColor over = how == Pointing::Fill ? th.onAccent : th.ink;
  if (empty) {
    SkPaint q = lineP(blend(th.mut, over, heat), 1.4f);
    q.setAntiAlias(true);
    c->drawLine(-5, 0, 5, 0, q);
    c->drawLine(0, -5, 0, 5, q);
    return;
  }
  const SkColor lamp = lampOf(th, f.lit);
  const SkColor own = f.dim ? th.dis : f.on && !tool ? lamp : f.family == ui::Family::Plain ? th.ink : ui::familyColor(th, f.family);
  const SkColor lit = how != Pointing::Fill ? (f.dim ? th.dis : th.ink) : f.dim ? withAlpha(th.onAccent, 0.55f) : th.onAccent;
  const SkColor pic = how == Pointing::Fill ? blend(own, lit, heat) : own, ink = blend(f.dim ? th.dis : mine ? th.ink : th.lab, lit, heat);
  const bool words = named(i), picture = f.icon && p.labels != Labels::Text;
  // without a ground it stands on the song itself: a dark or light rim keeps it readable
  const bool rimmed = p.look == Look::Bare && heat < 0.99f && !mine;
  auto stand = [&](SkColor col, const std::function<void(SkColor)>& draw) {
    if (rimmed)
      for (const SkPoint& d : {SkPoint{-1.2f, 0}, SkPoint{1.2f, 0}, SkPoint{0, -1.2f}, SkPoint{0, 1.2f}, SkPoint{-0.9f, -0.9f}, SkPoint{0.9f, -0.9f}, SkPoint{-0.9f, 0.9f}, SkPoint{0.9f, 0.9f}}) {
        SkAutoCanvasRestore in(c, true);
        c->translate(d.x(), d.y());
        draw(strip);
      }
    draw(col);
  };
  auto icon = [&](const SkRect& q) { stand(pic, [&](SkColor col) { f.icon(c, q, col); }); };
  auto name = [&](const std::string& t, float l, float y, SkColor col) { stand(col, [&](SkColor q) { textAt(c, x, t, l, y, S.text, q); }); };
  if (column) {
    float tx = r.left() + 10;
    if (picture) {
      const float l = words ? r.left() + 9 : -S.icon / 2;
      icon(SkRect::MakeXYWH(l, -S.icon / 2, S.icon, S.icon));
      tx = r.left() + S.icon + 16;
    }
    if (words) name(fitted(x.text, f.text, S.text, S.mostText), tx, S.text * 0.36f, blend(f.dim ? th.dis : th.ink, lit, heat));
  } else {
    const float w = p.shape == Shape::Compass && i < 8 && i % 2 ? std::round(S.icon * 0.86f) : S.icon;
    const float top = -(S.icon + 2 + S.text) / 2 - 1;
    if (picture) icon(SkRect::MakeXYWH(-w / 2, words ? top : -w / 2, w, w));
    if (words) {
      const std::string t = fitted(x.text, f.text, S.text, S.mostText);
      name(t, -widthOf(x.text, t, S.text) / 2, picture ? top + S.icon + 2 + S.text * 0.9f : S.text * 0.36f, picture ? ink : blend(f.dim ? th.dis : th.ink, lit, heat));
    }
  }
  if (f.automated) c->drawCircle(words || picture ? r.left() + 4 : 0, r.top() + 4, 2.2f, fillP(ui::familyColor(th, ui::Family::Danger)));
  if (!pose.marks) return;
  // the marks: a lamp = on, a corner = opens more, two arrows = pulled up and down. In a wedge they stand at its content
  const SkRect m = L.wedges ? r.makeOutset(3, 3) : L.hex > 0 ? r.makeOutset(0, 1) : r;
  if (f.on && !tool) c->drawRect(column ? SkRect::MakeXYWH(m.right() - 9, -5, 2, 10) : SkRect::MakeXYWH(-5, m.bottom() - 5, 10, 2), fillP(how == Pointing::Fill ? blend(lamp, lit, heat) : lamp));
  const SkColor sign = blend(th.mut, lit, heat);
  const float e = S.mark, cx = m.right() - 4, cy = m.bottom() - 4;
  if (kinds[(size_t)i] == Kind::More || kinds[(size_t)i] == Kind::Other) tri(c, {cx, cy - e}, {cx, cy}, {cx - e, cy}, sign);
  if (kinds[(size_t)i] == Kind::Slide && !f.bar) {
    const float mx = cx - 2.5f, my = column ? 0 : m.top() + 10;
    tri(c, {mx - 3, my - 1}, {mx, my - 4.5f}, {mx + 3, my - 1}, sign);
    tri(c, {mx - 3, my + 1}, {mx, my + 4.5f}, {mx + 3, my + 1}, sign);
  }
}

// one plate under all slots
void Board::plate(SkCanvas* c, const Ctx& x, float open) const {
  const float k = feel.motion == Motion::None ? 1.f : 0.9f + 0.1f * open, pad = 4 * L.scale;
  SkPaint edge = lineP(x.th.btnEdge, 2);
  edge.setAntiAlias(true);
  const SkPaint ground = fillP(x.th.strip | 0xff000000);
  std::vector<SkPath> parts;
  if (L.rings) {
    for (int ring = 0; ring < 2; ++ring) {
      float r0 = 1e9f, r1 = 0, lo = 1e9f, hi = -1e9f;
      for (const Spot& s : L.spots) {
        if (s.ring != ring) continue;
        r0 = std::min(r0, s.r0); r1 = std::max(r1, s.r1);
        const float a = turned(s.a - L.turn), half = (s.a1 - s.a0) / 2;
        lo = std::min(lo, a - half); hi = std::max(hi, a + half);
      }
      if (r1 <= 0) continue;
      if (L.open) { parts.push_back(wedgePath(L.mid, std::max(4.f, r0 * k), r1 * k, L.turn + lo - 2, L.turn + hi + 2)); continue; }
      SkPathBuilder b;
      b.addCircle(L.mid.x(), L.mid.y(), r1 * k);
      b.addCircle(L.mid.x(), L.mid.y(), r0 * k);
      b.setFillType(SkPathFillType::kEvenOdd);
      parts.push_back(b.detach());
    }
  } else if (L.hex > 0) {
    for (const Spot& s : L.spots) parts.push_back(hexPath(L.mid + (s.c() - L.mid) * k, L.hex + 3));
  } else {  // a column and a row have the hand between their two halves
    SkRect half[2] = {SkRect::MakeEmpty(), SkRect::MakeEmpty()};
    for (const Spot& s : L.spots) half[(p.shape == Shape::Column && s.c().y() > L.mid.y()) || (p.shape == Shape::Row && s.c().x() > L.mid.x())].join(s.r);
    for (const SkRect& h : half)
      if (!h.isEmpty()) {
        const SkRect q = h.makeOutset(pad, pad);
        parts.push_back(SkPath::RRect(box(SkRect::MakeLTRB(L.mid.x() + (q.left() - L.mid.x()) * k, L.mid.y() + (q.top() - L.mid.y()) * k, L.mid.x() + (q.right() - L.mid.x()) * k, L.mid.y() + (q.bottom() - L.mid.y()) * k), ui::ctlCorner(4))));
      }
  }
  for (const SkPath& q : parts) c->drawPath(q, edge);
  for (const SkPath& q : parts) c->drawPath(q, ground);
}

// what stands in the middle. The name is a tag of the pointed slot (tag())
void Board::hub(SkCanvas* c, const Ctx& x, float open) const {
  const float a = std::clamp((open - 0.3f) * 2, 0.f, 1.f);
  if (a <= 0 || feel.middle == Middle::Name) return;
  if (feel.middle == Middle::Dot) { c->drawCircle(L.mid, 2, fillP(withAlpha(x.th.lab, a))); return; }
  if (feel.middle == Middle::Tool && !fHub) return;
  const float r = style().disc;
  c->drawCircle(L.mid, r + 1, fillP(withAlpha(x.th.btnEdge, a)));
  c->drawCircle(L.mid, r, fillP(withAlpha(x.th.panel | 0xff000000, a)));
  if (feel.middle == Middle::Tool) { fHub(c, SkRect::MakeXYWH(L.mid.x() - 7, L.mid.y() - 7, 14, 14), withAlpha(x.th.ink, a)); return; }
  SkPaint q = lineP(withAlpha(x.th.lab, a), 1.4f);
  q.setAntiAlias(true);
  c->drawLine(L.mid.x() - 4, L.mid.y() - 4, L.mid.x() + 4, L.mid.y() + 4, q);
  c->drawLine(L.mid.x() - 4, L.mid.y() + 4, L.mid.x() + 4, L.mid.y() - 4, q);
}

void Board::ground(SkCanvas* c, const Ctx& x, float open) const {
  if (!L.wedges || L.open || std::none_of(faces.begin(), faces.end(), [](const Face& f) { return f.bar; })) return;
  float r = 0;
  for (const Spot& s : L.spots) r = std::max(r, s.r1);
  c->drawCircle(L.mid, r * (0.6f + 0.4f * std::min(1.f, open)) + 3, fillP(withAlpha(x.th.well, 0.94f)));
}

void Board::paint(SkCanvas* c, const Ctx& x, const Pose& pose) const {
  const auto heat = [&](int i) { return pose.heat ? (*pose.heat)[(size_t)i] : i == pose.hover ? 1.f : 0.f; };
  if (p.look == Look::Plate && pose.only < 0) plate(c, x, pose.open);
  for (int turn = 0; turn < 2; ++turn)  // the pointed one last: its edge is whole
    for (int i = 0; i < (int)L.spots.size(); ++i) {
      const float h = heat(i);
      if ((h > 0.01f) != (turn == 1) || (pose.only >= 0 && pose.only != i) || pose.but == i) continue;
      if (h > 0.01f && feel.pointing == Pointing::Line && !pose.picked) {  // from the middle to it
        const Spot& s = L.spots[(size_t)i];
        SkPoint u = s.c() - L.mid;
        const float d = u.length(), end = L.wedges ? s.r0 : d - std::min(s.r.width(), s.r.height()) / 2;
        SkPaint q = lineP(withAlpha(x.th.accent, h), 1.5f);
        q.setAntiAlias(true);
        if (u.normalize() && end > L.dead) c->drawLine(L.mid + u * L.dead, L.mid + u * end, q);
      }
      const float a = pose.each ? std::clamp((*pose.each)[(size_t)i] * style().bright, 0.f, 1.f) : 1.f;
      if (a <= 0.004f) continue;
      if (a >= 0.996f) { slot(c, x, i, pose, h); continue; }
      const SkRect b = L.bounds().makeOutset(4, 4);
      c->saveLayerAlphaf(&b, a);
      slot(c, x, i, pose, h);
      c->restore();
    }
  if (pose.hub && pose.only < 0) hub(c, x, pose.open);
}

void Board::paintRest(SkCanvas* c, const Ctx& x) const {
  if (fRest.isEmpty()) return;
  const Style& S = style();
  c->drawRRect(box(fRest, ui::ctlCorner(2)), fillP(x.th.tip | 0xff000000));
  line(c, box(fRest, ui::ctlCorner(2)), x.th.tipEdge);
  textAt(c, x, rest, fRest.left() + S.tagPad, fRest.centerY() + S.tagText * 0.36f, S.tagText, x.th.tipInk);
}

void Board::tag(SkCanvas* c, const Ctx& x, int i) const {
  const SkRect r = tagRect(i);
  if (r.isEmpty()) return;
  const Style& S = style();
  const Face& f = faces[(size_t)i];
  const bool empty = p.slots[(size_t)i].empty();
  c->drawRRect(box(r, ui::ctlCorner(2)), fillP(x.th.tip | 0xff000000));
  line(c, box(r, ui::ctlCorner(2)), x.th.tipEdge);
  const float y = r.centerY() + S.tagText * 0.36f;
  float at = r.left() + S.tagPad;
  const float most = r.width() - 2 * S.tagPad - (f.value.empty() ? 0 : 7 + widthOf(x.text, f.value, S.tagText)) - (f.key.empty() ? 0 : 9 + widthOf(x.text, f.key, S.tagText));
  const std::string name = fitted(x.text, empty ? "Empty" : f.text, S.tagText, std::max(20.f, most + 1));
  textAt(c, x, name, at, y, S.tagText, f.dim || empty ? withAlpha(x.th.tipInk, 0.55f) : x.th.tipInk);
  at += widthOf(x.text, name, S.tagText);
  if (!f.value.empty()) { textAt(c, x, f.value, at + 7, y, S.tagText, withAlpha(x.th.tipInk, 0.66f)); at += 7 + widthOf(x.text, f.value, S.tagText); }
  if (!f.key.empty()) textAt(c, x, f.key, at + 9, y, S.tagText, withAlpha(x.th.tipInk, 0.5f));
}

Draw stepsPicture(std::vector<Draw> pics) {
  return [pics = std::move(pics)](SkCanvas* c, const SkRect& r, SkColor col) {
    const float k = pics.size() > 1 ? r.width() * 0.6f : r.width();
    pics[0](c, SkRect::MakeXYWH(r.left(), r.top(), k, k), col);
    if (pics.size() > 1) pics[1](c, SkRect::MakeXYWH(r.right() - k, r.bottom() - k, k, k), col);
  };
}

Draw dialPicture(float level) {
  return [level](SkCanvas* c, const SkRect& r, SkColor col) {
    const float w = r.width() * 0.14f;
    const SkRect o = r.makeInset(w / 2 + 1, w / 2 + 1);
    SkPaint p = lineP(withAlpha(col, 0.3f), w);
    p.setAntiAlias(true);
    c->drawArc(o, 135, 270, false, p);
    if (level < 0) return;
    p.setColor(col);
    if (level > 0.002f) c->drawArc(o, 135, 270 * level, false, p);
    const SkPoint mid{r.centerX(), r.centerY()};
    c->drawLine(along(mid, -135 + 270 * level, o.width() * 0.12f), along(mid, -135 + 270 * level, o.width() * 0.36f), p);
  };
}

void drawShape(SkCanvas* c, const SkRect& r, Shape s, bool joined, SkColor col) {
  const int n = std::max(shapeInfo(s).usual, s == Shape::Fan ? 9 : 0);
  Metrics m;
  m.joined = joined;
  const bool rows = s == Shape::Column, line_ = s == Shape::Row;
  const Layout L = layOut(s, std::vector<SkSize>((size_t)std::min(n, 12), rows ? SkSize{104, 28} : line_ ? SkSize{40, 60} : SkSize{38, 38}), {1000, 1000}, {2000, 2000}, 1, m);
  const SkRect b = L.bounds();
  const float k = std::min(r.width() / b.width(), r.height() / b.height());
  SkAutoCanvasRestore back(c, true);
  c->translate(r.centerX() - b.centerX() * k, r.centerY() - b.centerY() * k);
  c->scale(k, k);
  const float thin = joined ? 1.1f / k : 0;  // the cuts must be seen when it is this small
  for (const Spot& q : L.spots) {
    if (L.wedges) {
      const float cut = std::min(4.f, thin / std::max(1.f, q.r0) * 57.3f / 2);
      c->drawPath(wedgePath(L.mid, q.r0 + thin / 2, q.r1 - thin / 2, q.a0 + cut, q.a1 - cut), fillP(col));
    } else if (L.hex > 0) c->drawPath(hexPath(q.c(), L.hex - thin / 2 - (joined ? 0 : 1.5f)), fillP(col));
    else c->drawRRect(box(q.r.makeInset(thin / 2, thin / 2), 2), fillP(col));
  }
}

// ============================================================================================ the second picker

// Boxes in an arch around the picker, from top to bottom (or from left to right, above and below it). false = no room
bool ListBox::buildFan(const TextKit& text, SkSize room, const Layout& L) {
  const Style& S = style();
  const int extra = list.toggles ? 1 : 0, n = (int)list.rows.size() + extra;
  if (!L.rings || list.rows.empty() || n > 16) return false;
  float w = S.fanW;
  for (const Row& q : list.rows) w = std::max(w, widthOf(text, q.text, 12) + (q.icon ? 24 : 0) + S.listBar + (list.sign ? 50 : 30));
  w = std::ceil(std::min(w, S.fanMost));
  const float h = S.fanH;
  mid = L.mid;
  rim = 0;
  for (const Spot& s : L.spots) rim = std::max({rim, s.r1, SkPoint::Distance(s.c(), mid)});
  auto places = [&](float middle, float step) {
    std::vector<SkRect> v;
    for (int k = 0; k < n; ++k) {
      const float a = middle + ((float)k - (float)(n - 1) / 2) * step, u = std::sin(a / 57.29578f), t = std::cos(a / 57.29578f);
      const float d = rim + 12 + std::fabs(u) * (w / 2) + std::fabs(t) * (h / 2);
      const SkPoint p = along(mid, a, d);
      v.push_back(SkRect::MakeXYWH(std::round(p.x() - w / 2), std::round(p.y() - h / 2), w, h));
    }
    return v;
  };
  auto good = [&](const std::vector<SkRect>& v) {
    for (size_t a = 0; a < v.size(); ++a) {
      if (v[a].left() < 6 || v[a].top() < 6 || v[a].right() > room.width() - 6 || v[a].bottom() > room.height() - 6) return false;
      for (size_t b = a + 1; b < v.size(); ++b) if (SkRect::Intersects(v[a].makeOutset(1, 1), v[b])) return false;
    }
    return true;
  };
  const float own = bearing(mid, {from.centerX(), from.centerY()});
  for (int away = 0; away <= 180; away += 10)
    for (const int way : {away, -away})
      for (float step = 8; step * (float)n < 350; step += 1) {
        fan = places(own + (float)way, step);
        if (!good(fan)) continue;
        const bool upright = std::fabs(std::sin((own + (float)way) / 57.29578f)) > 0.6f;
        std::stable_sort(fan.begin(), fan.end(), [&](const SkRect& a, const SkRect& b) { return upright ? a.top() < b.top() : a.left() < b.left(); });
        r = fan[0];
        for (const SkRect& q : fan) r.join(q);
        most = scroll = 0;
        left = r.centerX() < mid.x();
        return true;
      }
  fan.clear();
  return false;
}

void ListBox::build(List l, int i, SkRect near_, bool leftward, const ui::Theme&, const TextKit& text, SkSize room, Tracks want, const Layout& L) {
  const Style& S = style();
  list = std::move(l);
  slot = i;
  from = near_;
  fan.clear();
  form = list.tracks && !list.rows.empty() ? want : Tracks::List;
  if (form == Tracks::Fan) { if (buildFan(text, room, L)) return; form = Tracks::List; }
  if (form == Tracks::Columns) {
    const float all = (float)list.rows.size() * (S.colW + 2) + 14, high = S.listHead + S.colH + 8, edge = 8;
    const float w = std::min(std::max(all, S.listMin), room.width() - 2 * edge);
    most = std::max(0.f, all - w);
    scroll = 0;
    if (most > 0) for (size_t q = 0; q < list.rows.size(); ++q) if (list.rows[q].on) { scroll = std::clamp(8 + ((float)q + 0.5f) * (S.colW + 2) - w / 2, 0.f, most); break; }
    // beside its slot; as wide as many tracks are, above the whole picker or below it
    left = from.centerX() < L.mid.x();
    const SkRect b = L.bounds();
    float x = left ? from.left() - S.listGap - w : from.right() + S.listGap, y = from.centerY() - high / 2;
    if (x < edge || x + w > room.width() - edge) {
      const bool above = b.top() - S.listGap - high >= edge;
      x = from.centerX() - w / 2;
      y = above ? b.top() - S.listGap - high : b.bottom() + S.listGap;
    }
    r = SkRect::MakeXYWH(std::round(std::clamp(x, edge, std::max(edge, room.width() - edge - w))), std::round(std::clamp(y, edge, std::max(edge, room.height() - edge - high))), w, high);
    return;
  }
  float w = 0, h = 0;
  const int n = (int)list.rows.size();
  if (list.swatches) {
    w = 6 * (S.swatch + 4) + 12;
    h = S.listHead + (float)((n + 5) / 6) * (S.swatch + 4) + 8;
  } else {
    for (const Row& q : list.rows) w = std::max(w, widthOf(text, q.text, 12) + (float)std::min(q.depth, 6) * 12 + (q.icon ? 24 : 0) + (list.sign ? 34 : 14) + S.listBar + 16);
    w = std::ceil(std::clamp(w, S.listMin, S.listMost));
    h = S.listHead + (float)std::max(n, 1) * S.listRow + 4;
  }
  const float edge = 8, high = std::min(h, room.height() - 2 * edge);
  most = h - high;
  // away from the other slots, so that the way back to them is free; the other side where that has no room
  const bool fitsLeft = from.left() - S.listGap - w >= edge, fitsRight = from.right() + S.listGap + w <= room.width() - edge;
  left = leftward ? fitsLeft || !fitsRight : !fitsRight && fitsLeft;
  const float lx = left ? from.left() - S.listGap - w : std::max(edge, std::min(from.right() + S.listGap, room.width() - edge - w));
  // the row that counts now (the selected track, this part) beside the hand
  int on = -1;
  if (!list.toggles && !list.swatches) for (int q = 0; q < n && on < 0; ++q) if (list.rows[(size_t)q].on) on = q;
  float ty = from.centerY() - (on < 0 ? high / 2 : S.listHead + ((float)on + 0.5f) * S.listRow);
  scroll = 0;
  if (most > 0 && on >= 0) { scroll = std::clamp(((float)on + 0.5f) * S.listRow - (high - S.listHead) / 2, 0.f, most); ty = edge; }
  ty = std::round(std::clamp(ty, edge, std::max(edge, room.height() - edge - high)));
  r = SkRect::MakeXYWH(std::round(lx), ty, w, high);
}

SkRect ListBox::rows() const { return SkRect::MakeLTRB(r.left(), r.top() + style().listHead, r.right(), r.bottom() - 2); }
SkRect ListBox::row(int i) const {
  const Style& S = style();
  if (form == Tracks::Fan) return fan[(size_t)i + (list.toggles ? 1 : 0)];
  if (form == Tracks::Columns) return SkRect::MakeXYWH(r.left() + 8 + (float)i * (S.colW + 2) - scroll, r.top() + S.listHead, S.colW, S.colH);
  if (list.swatches) return SkRect::MakeXYWH(r.left() + 8 + (float)(i % 6) * (S.swatch + 4), r.top() + S.listHead + (float)(i / 6) * (S.swatch + 4) - scroll, S.swatch, S.swatch);
  return SkRect::MakeXYWH(r.left(), r.top() + S.listHead + (float)i * S.listRow - scroll, r.width(), S.listRow);
}
SkRect ListBox::clear() const { return form == Tracks::Fan ? (list.any ? fan[0] : SkRect::MakeEmpty()) : list.any ? SkRect::MakeXYWH(r.right() - 60, r.top(), 60, style().listHead) : SkRect::MakeEmpty(); }
int ListBox::at(SkPoint p) const {
  if (clear().contains(p.x(), p.y())) return kClear;
  if (form == Tracks::Fan) {  // farther out than the boxes: the nearest one
    if (fan[0].contains(p.x(), p.y()) && list.toggles) return kNone;
    int best = kNone;
    float least = SkPoint::Distance(p, mid) > rim + 8 ? 60.f : 1.f;
    for (int i = 0; i < (int)list.rows.size(); ++i) {
      const SkRect q = row(i);
      const float d = std::hypot(std::max({0.f, q.left() - p.x(), p.x() - q.right()}), std::max({0.f, q.top() - p.y(), p.y() - q.bottom()}));
      if (d < least) least = d, best = i;
    }
    return best;
  }
  if (form == Tracks::Columns) {
    const SkRect a = rows();
    if (p.x() < a.left() || p.x() >= a.right() || p.y() < a.top() || p.y() >= r.bottom() + 30) return kNone;
    for (int i = 0; i < (int)list.rows.size(); ++i) if (const SkRect q = row(i); p.x() >= q.left() - 1 && p.x() < q.right() + 1) return i;
    return kNone;
  }
  // a hand that shoots past the outer edge still means the row
  const SkRect a = rows();
  if (p.y() < a.top() || p.y() >= a.bottom() || p.x() < r.left() - (left ? 40 : 0) || p.x() > r.right() + (left ? 0 : 40)) return kNone;
  for (int i = 0; i < (int)list.rows.size(); ++i)
    if (const SkRect q = row(i); p.y() >= q.top() && p.y() < q.bottom() + (list.swatches ? 4 : 0) && (!list.swatches || (p.x() >= q.left() - 2 && p.x() < q.right() + 2))) return i;
  return kNone;
}
float ListBox::pull(SkPoint p) const {
  if (most <= 0) return 0;
  const float in = style().edge;
  const SkRect v = rows();
  if (form == Tracks::Columns) return p.y() < r.top() || p.y() > r.bottom() + 30 ? 0.f : p.x() > v.right() - in ? 1.f : p.x() < v.left() + in ? -1.f : 0.f;
  if (p.x() < r.left() || p.x() >= r.right()) return 0;
  return p.y() > v.bottom() - in ? 1.f : p.y() < v.top() + in && p.y() > r.top() ? -1.f : 0.f;
}
bool ListBox::holds(SkPoint p) const {
  if (form == Tracks::Fan) return at(p) != kNone || SkPoint::Distance(p, mid) > rim || from.makeOutset(4, 4).contains(p.x(), p.y());
  SkRect wide = r.makeOutset(10, 14);
  if (left) wide.fLeft -= 32; else wide.fRight += 32;
  return wide.contains(p.x(), p.y()) || from.makeOutset(4, 4).contains(p.x(), p.y());
}

// a row in a box of its own size: the track's colour, picture, name, and the lamp of a switch
void ListBox::drawRow(SkCanvas* c, const Ctx& x, int i, const SkRect& b, bool lit) const {
  const Style& S = style();
  const ui::Theme& th = x.th;
  const Row& q = list.rows[(size_t)i];
  const SkColor own = q.color ? th.clipCol(q.color) : 0;
  if (lit) c->drawRect(b.makeInset(1, 0), fillP(th.accentFill));
  else if (q.on && !list.toggles) c->drawRect(b.makeInset(1, 0), fillP(withAlpha(th.accent, 0.2f)));  // the one it is now, of a list where one counts
  float l = b.left() + 8 + (form == Tracks::Fan ? 0.f : (float)std::min(q.depth, 6) * 12);
  if (own) c->drawRect(SkRect::MakeXYWH(l, b.top() + 4, S.listBar, b.height() - 8), fillP(own));
  if (own) l += S.listBar + 8; else l += 4;
  if (q.icon) { q.icon(c, SkRect::MakeXYWH(l, b.centerY() - 7.5f, 15, 15), lit ? th.onAccent : own ? own : th.lab); l += 23; }
  const float end = b.right() - (list.sign ? 32 : 12);
  textAt(c, x, fitted(x.text, q.text, 12, end - l), l, b.centerY() + 4.3f, 12, lit ? th.onAccent : th.ink);
  if (list.sign) lamp(c, x, SkRect::MakeXYWH(b.right() - 27, b.centerY() - 8, 18, 16), q.on, lit);
}

// the same lamp as in the track's header
void ListBox::lamp(SkCanvas* c, const Ctx& x, const SkRect& k, bool on, bool lit) const {
  const ui::Theme& th = x.th;
  const std::string s(1, list.sign);
  const SkColor face = ui::litColor(th, list.lit);
  if (on) c->drawRRect(box(k, ui::ctlCorner(3)), fillP(face));
  else line(c, box(k, ui::ctlCorner(3)), lit ? withAlpha(th.onAccent, 0.6f) : th.tipEdge);
  if (on && lit) line(c, box(k, ui::ctlCorner(3)), th.onAccent);
  textAt(c, x, s, k.centerX() - widthOf(x.text, s, 10.5f) / 2, k.centerY() + 3.8f, 10.5f, on ? ui::inkOn(face) : lit ? th.onAccent : th.mut, false, true);
}

// a track as a channel of the Mixer: its name runs up
void ListBox::drawColumn(SkCanvas* c, const Ctx& x, int i, const SkRect& b, bool lit) const {
  const ui::Theme& th = x.th;
  const Row& q = list.rows[(size_t)i];
  const SkColor own = q.color ? th.clipCol(q.color) : 0;
  c->drawRect(b, fillP(lit ? th.accentFill : blend(th.strip | 0xff000000, th.accent, q.on && !list.toggles ? 0.25f : 0.f)));
  if (own) c->drawRect(SkRect::MakeXYWH(b.left(), b.top(), b.width(), style().listBar), fillP(own));
  const float foot = list.sign ? 22 : 4;
  if (q.icon) q.icon(c, SkRect::MakeXYWH(b.centerX() - 7.5f, b.top() + 8, 15, 15), lit ? th.onAccent : own ? own : th.lab);
  {
    SkAutoCanvasRestore back(c, true);
    c->translate(b.centerX(), b.bottom() - foot - 2);
    c->rotate(-90);
    textAt(c, x, fitted(x.text, q.text, 11.5f, b.height() - foot - 34), 0, 4, 11.5f, lit ? th.onAccent : th.ink);
  }
  if (list.sign) lamp(c, x, SkRect::MakeXYWH(b.centerX() - 9, b.bottom() - 20, 18, 16), q.on, lit);
}

void ListBox::paint(SkCanvas* c, const Ctx& x, int hover) const {
  const Style& S = style();
  const ui::Theme& th = x.th;
  if (form == Tracks::Fan) {
    for (size_t k = 0; k < fan.size(); ++k) panel(c, x, fan[k], ui::ctlCorner(3));
    if (list.toggles) {  // always at its place, so that no track moves
      const bool on = hover == kClear;
      if (on) c->drawRRect(box(fan[0].makeInset(1, 1), ui::ctlCorner(2)), fillP(th.accentFill));
      textAt(c, x, "Clear", fan[0].centerX() - widthOf(x.text, "Clear", 12) / 2, fan[0].centerY() + 4.3f, 12, !list.any ? th.dis : on ? th.onAccent : th.ink);
    }
    for (int i = 0; i < (int)list.rows.size(); ++i) drawRow(c, x, i, row(i).makeInset(0, 1), i == hover);
    return;
  }
  panel(c, x, r, ui::cardCorner(6));
  const float base = r.top() + S.listHead / 2 + 4.3f;
  textAt(c, x, list.title, r.left() + 12, base, 12, th.lab, false, true);
  if (list.any) {
    const bool on = hover == kClear;
    const SkRect q = SkRect::MakeXYWH(r.right() - 54, r.top() + 5, 48, 20);
    c->drawRRect(box(q, ui::ctlCorner(4)), fillP(on ? th.accentFill : th.strip));
    textAt(c, x, "Clear", q.centerX() - widthOf(x.text, "Clear", 12) / 2, q.centerY() + 4.3f, 12, on ? th.onAccent : th.ink);
  }
  if (list.rows.empty()) { textAt(c, x, "Nothing here yet", r.left() + 12, r.top() + S.listHead + 17, 12, th.mut); return; }
  SkAutoCanvasRestore back(c, true);
  const SkRect view = rows();
  c->clipRect(view.makeInset(form == Tracks::Columns ? 6 : 1, 0));
  for (int i = 0; i < (int)list.rows.size(); ++i) {
    const Row& q = list.rows[(size_t)i];
    const SkRect b = row(i);
    if (!SkRect::Intersects(b, view)) continue;
    if (form == Tracks::Columns) { drawColumn(c, x, i, b, i == hover); continue; }
    if (!list.swatches) { drawRow(c, x, i, b, i == hover); continue; }
    c->drawRRect(box(b, ui::ctlCorner(4)), fillP(q.color ? th.clipCol(q.color) : 0));
    if (i == hover || q.on) line(c, box(b.makeOutset(i == hover ? 2.f : 0.f, i == hover ? 2.f : 0.f), ui::ctlCorner(5)), i == hover ? th.accent : th.ink, 2);
  }
  if (most <= 0) return;
  if (form == Tracks::Columns) {
    const float w = view.width() * view.width() / (view.width() + most);
    c->drawRect(SkRect::MakeXYWH(view.left() + (view.width() - w) * scroll / most, r.bottom() - 4, w, 2), fillP(withAlpha(th.ink, 0.35f)));
    return;
  }
  const float h = view.height() * view.height() / (view.height() + most);
  c->drawRect(SkRect::MakeXYWH(r.right() - 4, view.top() + (view.height() - h) * scroll / most, 2, h), fillP(withAlpha(th.ink, 0.35f)));
}

// ============================================================================================ the layer

Layer::Layer(const Picker& p, Actions& a, ui::Window& w, SkPoint at, std::shared_ptr<Layer*> cell, const Feel& feel)
    : A(a), fB(p, a, w.theme(), w.text(), at, w.size(), feel), fCell(std::move(cell)), fRoom(w.size()) {
  ownSize = wholeWindow = true;
  movable = false;
  onTop = true;
  dimsUnder = false;
  outset = 0;
  stays = true;  // its keys go through the gesture
  const Style& S = style();
  fOpen = feel.motion == Motion::Pop ? spring(S.pop) : spring(S.open, S.openDamp);
  if (feel.motion == Motion::Each) { fEach.assign(p.slots.size(), spring(S.open, S.openDamp)); fEachNow.assign(p.slots.size(), 0.f); }
  fSecond = spring(S.second);
  fHeat.assign(p.slots.size(), spring(S.light));
  fHeatNow.assign(p.slots.size(), 0.f);
  fOpen.aim(1);
  if (feel.motion == Motion::None) fOpen.end();
}
Layer::~Layer() { if (*fCell == this) *fCell = nullptr; }

void Layer::fitTo(SkSize s) {
  if (s == fFit) return;  // setting a size asks for a layout: said again in every layout, the window would draw for ever
  fFit = s;
  width(s.width());
  height(s.height());
}

void Layer::over(const SkRect& row, SkColor col, const std::string& name) {
  const Style& S = style();
  fOverRow = row;
  fOverCol = col;
  // in the middle where it is too long: both ends of a name tell it apart
  const TextKit& T = window()->text();
  const float room = S.underMost - 18;
  fOverName = name;
  for (size_t cut = name.size() / 2, l = cut, r = cut; widthOf(T, fOverName, S.tagText) > room && l > 1;) {
    if (l > name.size() - r) --l; else ++r;
    while (l > 1 && ((unsigned char)name[l] & 0xc0) == 0x80) --l;
    while (r < name.size() && ((unsigned char)name[r] & 0xc0) == 0x80) ++r;
    fOverName = name.substr(0, l) + "…" + name.substr(r);
  }
  const float w = std::ceil(widthOf(T, fOverName, S.tagText)) + 18;
  const SkRect b = fB.L.bounds();
  fUnder = SkRect::MakeEmpty();
  // under the picker, under the name of the pointed slot; over it at the foot of the window
  for (const float y : {fB.L.open ? std::max(b.bottom(), fB.L.mid.y() + S.below + S.tagH / 2) + S.tagGap : b.bottom() + S.tagGap, b.top() - S.tagGap - S.under}) {
    const SkRect r = SkRect::MakeXYWH(std::round(std::clamp(fB.L.mid.x() - w / 2, 4.f, std::max(4.f, fRoom.width() - 4 - w))), std::round(y), w, S.under);
    if (r.top() >= 4 && r.bottom() <= fRoom.height() - 4) { fUnder = r; break; }
  }
  invalidate(all());
}
void Layer::paintOver(SkCanvas* c, const Ctx& x) const {
  const Style& S = style();
  const SkColor col = x.th.clipCol(fOverCol);
  if (!fOverRow.isEmpty()) line(c, box(fOverRow, 0), col);
  if (fUnder.isEmpty()) return;
  c->drawRRect(box(fUnder, ui::ctlCorner(1)), fillP(x.th.panel | 0xff000000));
  line(c, box(fUnder, ui::ctlCorner(1)), x.th.tipEdge);
  c->drawRect(SkRect::MakeXYWH(fUnder.left(), fUnder.top(), S.mark3, fUnder.height()), fillP(col));
  textAt(c, x, fOverName, fUnder.left() + 10, fUnder.centerY() + S.tagText * 0.36f, S.tagText, x.th.ink);
}
void Layer::ran(std::vector<bool> done, const std::string& failed) {
  if (!fLeaving || fChosen < 0 || done.empty() || ui::standing() || ui::Tween::instant) return;
  fRan = std::move(done);
  fFailed = failed;
  fRanAt = -1;
  fLit = 0;
  invalidate(all());
  wakeUp();
}

void Layer::wakeUp() { fMoves = true; animate(); }

SkRect Layer::all() const {
  SkRect r = fB.L.bounds().makeOutset(16, 16);
  r.join(SkRect::MakeXYWH(fB.L.mid.x() - 15, fB.L.mid.y() - 15, 30, 30));
  if (!fB.restRect().isEmpty()) r.join(fB.restRect().makeOutset(2, 2));
  if (fHover >= 0) r.join(fB.tagRect(fHover).makeOutset(2, 2));
  if (fListOn) r.join(fBox.r.makeOutset(18, 6));
  if (fSlide >= 0) r.join(slideArea());
  if (!fUnder.isEmpty()) r.join(fUnder.makeOutset(2, 2));
  if (!fOverRow.isEmpty()) r.join(fOverRow.makeOutset(1, 1));
  if (!fFailed.empty()) r.join(SkRect::MakeXYWH(fB.L.mid.x() - 90, fB.L.mid.y() - 20, 180, 60));
  if (fLeaving && fChosen >= 0) r.join(SkRect::MakeXYWH(fTo.x() - 60, fTo.y() - 40, 120, 80));
  return r;
}

void Layer::rest(const std::string& says) {
  if (says == fB.rest) return;
  invalidate(all());
  fB.rest = says;
  fB.refresh(A, window()->text());
  invalidate(all());
}

void Layer::point(int slot) {
  if (slot == fHover) return;
  if (!fB.restRect().isEmpty()) invalidate(fB.restRect().makeOutset(2, 2));
  for (int i : {fHover, slot})
    if (i >= 0) {
      fHeat[(size_t)i].aim(i == slot ? 1.f : 0.f);
      invalidate(fB.area(i));
      if (!fB.tagRect(i).isEmpty()) invalidate(fB.tagRect(i).makeOutset(2, 2));
    }
  fHover = slot;
  wakeUp();
}

void Layer::openList(int slot, List l, SkPoint pointer) {
  point(slot);
  // beside the slot; a hand that is far out on the slot's direction gets it where it is
  SkRect from = fB.L.area(slot);
  if (!from.makeOutset(40, 40).contains(pointer.x(), pointer.y())) from = SkRect::MakeXYWH(pointer.x() - 10, pointer.y() - 10, 20, 20);
  fBox.build(std::move(l), slot, from, from.centerX() < fB.L.mid.x() - 12, window()->theme(), window()->text(), fRoom, fB.feel.tracks, fB.L);
  fListOn = true;
  fRow = ListBox::kNone;
  fSecond = spring(style().second);
  fSecond.aim(1);
  invalidate(all());
  wakeUp();
}
void Layer::closeList() {
  if (!fListOn) return;
  invalidate(all());
  fListOn = false;
  fRow = ListBox::kNone;
  fRun = 0;
}
void Layer::pointRow(int row) {
  if (!fListOn || row == fRow) return;
  for (int i : {fRow, row}) {
    if (i >= 0) invalidate(fBox.row(i).makeOutset(4, 4));
    if (i == ListBox::kClear) invalidate(fBox.clear());
  }
  fRow = row;
}
void Layer::renewList(List l) {
  if (!fListOn) return;
  fBox.list = std::move(l);  // the same rows, others lit: nothing moves under the hand
  invalidate(fBox.r.makeOutset(2, 2));
  renew();
}
bool Layer::wheel(float dy) {
  if (!fListOn || fBox.most <= 0) return false;
  const float to = std::clamp(fBox.scroll - dy, 0.f, fBox.most);
  if (to == fBox.scroll) return true;
  fBox.scroll = to;
  invalidate(fBox.r);
  return true;
}
void Layer::edgeRun(float speed) {
  if (!fListOn || (speed < 0 ? fBox.scroll <= 0 : fBox.scroll >= fBox.most)) speed = 0;
  if (speed == fRun) return;
  if (fRun == 0) fRunAt = -1;
  fRun = speed;
  if (speed != 0) wakeUp();
}

void Layer::renew() {
  if (fHover >= 0) invalidate(fB.tagRect(fHover).makeOutset(2, 2));
  fB.refresh(A, window()->text());
  for (int i = 0; i < (int)fB.L.spots.size(); ++i) invalidate(fB.area(i));
  if (fHover >= 0) invalidate(fB.tagRect(fHover).makeOutset(2, 2));
  if (fSlide >= 0) invalidate(slideArea());
  if (fSlide >= 0 && fB.faces[(size_t)fSlide].bar) invalidate(SkRect::MakeXYWH(fB.L.mid.x() - 50, fB.L.mid.y() - 14, 100, 28));  // its number
}

SkRect Layer::slideArea() const {
  const Style& S = style();
  const SkRect from = fB.L.area(std::max(0, fSlide));
  const bool l = from.right() + S.listGap + S.slideW > fRoom.width() - 8;
  const float y = std::clamp(from.centerY() - S.slideH / 2, 8.f, std::max(8.f, fRoom.height() - 8 - S.slideH));
  return SkRect::MakeXYWH(l ? from.left() - S.listGap - S.slideW : from.right() + S.listGap, y, S.slideW, S.slideH);
}
void Layer::slide(int slot, bool on) {
  if (fSlide >= 0) invalidate(fB.faces[(size_t)fSlide].bar ? all() : slideArea());
  fSlide = on ? slot : -1;
  if (fSlide < 0) return;
  point(slot);
  if (fB.faces[(size_t)slot].bar) { fSecond = spring(style().second); fSecond.aim(1); invalidate(all()); wakeUp(); }
  invalidate(slideArea());
}
void Layer::paintSlide(SkCanvas* c, const Ctx& x) const {
  const ui::Theme& th = x.th;
  const Face& f = fB.faces[(size_t)fSlide];
  const SkRect r = slideArea();
  panel(c, x, r, ui::cardCorner(6));
  const SkRect w = SkRect::MakeLTRB(r.centerX() - 5, r.top() + 12, r.centerX() + 5, r.bottom() - 28);
  c->drawRRect(box(w, ui::markCorner(2)), fillP(th.well));
  if (f.level >= 0) {
    const float y = w.bottom() - w.height() * f.level;
    c->drawRect(SkRect::MakeLTRB(w.left(), y, w.right(), w.bottom()), fillP(th.accentFill));
    c->drawRect(SkRect::MakeLTRB(w.left() - 6, y - 1.5f, w.right() + 6, y + 1.5f), fillP(th.ink));
  } else {
    tri(c, {r.centerX() - 6, w.top() + 10}, {r.centerX(), w.top() + 2}, {r.centerX() + 6, w.top() + 10}, th.ink);
    tri(c, {r.centerX() - 6, w.bottom() - 10}, {r.centerX(), w.bottom() - 2}, {r.centerX() + 6, w.bottom() - 10}, th.ink);
  }
  const std::string v = fitted(x.text, f.value, 11, r.width() - 6);
  textAt(c, x, v, r.centerX() - widthOf(x.text, v, 11) / 2, r.bottom() - 11, 11, th.ink);
}

void Layer::leave(int chosen, SkPoint pointer) {
  if (fLeaving) return;
  invalidate(all());
  fLeaving = true;
  fListOn = false;
  fSlide = -1;
  fRun = 0;
  fChosen = chosen;
  fTo = pointer;
  fGone.aim(1, chosen >= 0 ? style().pick : style().gone);
  invalidate(all());
  wakeUp();
}

bool Layer::tick(double now) {
  if (ui::standing()) {  // no motion: everything is where it goes
    fOpen.end(); fSecond.end();
    for (auto& h : fHeat) h.end();
    for (size_t i = 0; i < fEach.size(); ++i) { fEach[i].aim(1); fEach[i].end(); fEachNow[i] = 1; }
  }
  bool on = false;
  const bool o = fOpen.step(now), s = (fListOn || fSlide >= 0) && fSecond.step(now);
  on = o || s;
  if (!fEach.empty() && fBegan < 0) fBegan = now;
  for (size_t i = 0; i < fEach.size(); ++i) {
    if (now - fBegan >= style().after * (double)i) fEach[i].aim(1); else on = true;
    on |= fEach[i].step(now);
    fEachNow[i] = fEach[i].at;
  }
  if (on) invalidate(all());
  for (size_t i = 0; i < fHeat.size(); ++i) {
    const bool m = fHeat[i].step(now);
    on |= m;
    if (fHeatNow[i] == fHeat[i].at) continue;
    fHeatNow[i] = fHeat[i].at;
    invalidate(fB.area((int)i));
  }
  if (fRun != 0 && fListOn) {
    if (fRunAt >= 0) {
      const float to = std::clamp(fBox.scroll + fRun * (float)std::min(0.05, now - fRunAt), 0.f, fBox.most);
      if (to == fBox.scroll) fRun = 0;
      fBox.scroll = to;
      invalidate(fBox.r);
    }
    fRunAt = now;
    on |= fRun != 0;
  }
  if (fLeaving && !fRan.empty()) {  // first its steps, one mark after the other
    if (fRanAt < 0) fRanAt = now;
    const int lit = std::min((int)fRan.size(), 1 + (int)((now - fRanAt) / style().each));
    if (lit != fLit) { fLit = lit; invalidate(all()); }
    if (now - fRanAt < style().each * (double)fRan.size() + (fFailed.empty() ? 0 : style().missed)) return fMoves = true;
    invalidate(all());
    fRan.clear();
    fFailed.clear();
    fGone = {};
    fGone.aim(1, style().pick);
  }
  if (fLeaving) {
    const bool g = !ui::Tween::instant && !ui::standing() && fGone.step(now);
    invalidate(all());
    if (!g) { window()->closeLayer(this); return false; }
    on = true;
  }
  if (!on && fMoves) invalidate(all());  // the last picture: everything at rest
  fMoves = on;
  return on;
}

void Layer::paint(SkCanvas* c, const Ctx& x) {
  if (fB.L.spots.empty()) return;
  const Style& S = style();
  fDrawn = true;
  const float open = std::clamp(fOpen.at, 0.f, 1.1f), shown = !fEach.empty() ? 1.f : std::clamp(open * (fB.feel.motion == Motion::Pop ? 1.4f : S.bright), 0.f, 1.f);
  auto faded = [&](float a, const SkRect& area, const std::function<void()>& draw) {
    if (a <= 0.004f) return;
    if (a >= 0.996f) { draw(); return; }
    c->saveLayerAlphaf(&area, a);
    draw();
    c->restore();
  };
  const SkRect b = all();
  Board::Pose pose;
  pose.open = open;
  pose.hover = fHover;
  pose.heat = &fHeatNow;
  if (!fEach.empty()) pose.each = &fEachNow;
  if (fLeaving && !fRan.empty()) {
    pose.ran = fChosen;
    pose.lit = fLit;
    pose.done = &fRan;
    fB.paint(c, x, pose);
    if (!fFailed.empty()) {
      const std::string s = fitted(x.text, fFailed, S.tagText, 160);
      const float w = std::ceil(widthOf(x.text, s, S.tagText)) + 2 * S.tagPad;
      const SkRect r = SkRect::MakeXYWH(std::round(fB.L.mid.x() - w / 2), std::round(fB.L.mid.y() + (fB.L.open ? S.below : 0) - S.tagH / 2), w, S.tagH);
      c->drawRRect(box(r, ui::ctlCorner(2)), fillP(x.th.tip | 0xff000000));
      textAt(c, x, s, r.left() + S.tagPad, r.centerY() + S.tagText * 0.36f, S.tagText, ui::kindColor(x.th, ui::ValueKind::Level));
    }
    return;
  }
  if (fLeaving) {
    const float g = std::clamp(fGone.at(x.now), 0.f, 1.f), rest = std::clamp(1 - g * (float)(S.pick / S.others), 0.f, 1.f);
    pose.but = fChosen;
    pose.hub = false;
    faded((fChosen < 0 ? 1 - g : rest) * shown, b, [&] { fB.paint(c, x, pose); });
    if (fChosen < 0) return;
    pose.but = -1;
    pose.only = fChosen;
    pose.picked = true;
    faded(1 - g * g, b, [&] {
      SkAutoCanvasRestore back(c, true);
      const SkPoint from = fB.L.spots[(size_t)fChosen].c();
      c->translate((fTo.x() - from.x()) * g, (fTo.y() - from.y()) * g);
      c->translate(from.x(), from.y());
      c->scale(1 - g * (1 - S.shrink), 1 - g * (1 - S.shrink));
      c->translate(-from.x(), -from.y());
      fB.paint(c, x, pose);
    });
    return;
  }
  if (fOverCol && !fOverName.empty()) faded(shown, b, [&] { paintOver(c, x); });
  faded(shown, b, [&] { fB.ground(c, x, open); });
  const float second = fListOn || fSlide >= 0 ? std::clamp(fSecond.at, 0.f, 1.f) : 0;
  if (fListOn || fSlide >= 0) {
    const int mine = fListOn ? fBox.slot : fSlide;
    const bool dial = !fListOn && fB.faces[(size_t)mine].bar;
    pose.but = mine;
    if (dial) pose.held = mine;
    faded(shown * (1 - (1 - (dial ? S.faded : S.aside)) * (fListOn || dial ? second : 1)), b, [&] { fB.paint(c, x, pose); });
    pose.but = -1;
    pose.only = mine;
    faded(shown, b, [&] { fB.paint(c, x, pose); });
  } else {
    faded(shown, b, [&] { fB.paint(c, x, pose); if (fHover >= 0) fB.tag(c, x, fHover); else fB.paintRest(c, x); });
  }
  if (fSlide >= 0 && !fB.faces[(size_t)fSlide].bar) paintSlide(c, x);
  else if (fSlide >= 0) {  // its number in the middle
    const Face& f = fB.faces[(size_t)fSlide];
    const std::string s = fitted(x.text, f.value, S.numberText, 90);
    const float w = widthOf(x.text, s, S.numberText);
    textAt(c, x, s, std::round(fB.L.mid.x() - w / 2), fB.L.mid.y() + S.numberText * 0.36f, S.numberText, f.of == ui::ValueKind::None ? x.th.ink : ui::kindColor(x.th, f.of), false, true);
  }
  if (fListOn)
    faded(second, fBox.r.makeOutset(18, 4), [&] {
      SkAutoCanvasRestore back(c, true);
      c->translate((1 - second) * (fBox.left ? 14.f : -14.f), 0);
      fBox.paint(c, x, fRow);
    });
}

}  // namespace fn::picker
