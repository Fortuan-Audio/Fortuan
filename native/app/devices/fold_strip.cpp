// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// See fold_strip.h.
#include "devices/fold_strip.h"

#include <algorithm>
#include <cmath>

#include "core/safe_text.h"
#include "core/ui/theme.h"
#include "devices/corner.h"
#include "devices/emblems.h"
#include "devices/fx_cards.h"
#include "devices/pictures.h"
#include "devices/plug_pics.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "yoga/Yoga.h"

namespace fn::dev {
using namespace ui;
namespace {
SkPaint solid(SkColor c) { SkPaint p; p.setAntiAlias(true); p.setColor(c); return p; }
SkPaint line(SkColor c, float w = 1.5f) {
  SkPaint p = solid(c);
  p.setStyle(SkPaint::kStroke_Style);
  p.setStrokeWidth(w);
  p.setStrokeCap(SkPaint::kRound_Cap);
  p.setStrokeJoin(SkPaint::kRound_Join);
  return p;
}
constexpr float kPad = 5, kTilePad = 5, kPower = 20, kAdd = 28, kGap = 8, kFlow = 22, kPicW = 76;
float tileH(int look) { return look == FoldStrip::Pictures ? 56 : look == FoldStrip::Details ? 36 : 28; }
float logoOf(int look) { return look == FoldStrip::Details ? 28 : look == FoldStrip::Names ? 20 : 22; }

// what flows from here on: a note before the instrument, a wave after it
void drawFlow(SkCanvas* c, SkPoint m, bool notes, SkColor col) {
  if (notes) {
    c->drawOval(SkRect::MakeXYWH(m.x() - 4.5f, m.y() + 1.5f, 5.5f, 4), solid(col));
    c->drawPath(SkPathBuilder().moveTo(m.x() + .6f, m.y() + 3).lineTo(m.x() + .6f, m.y() - 5.5f).quadTo(m.x() + 1.5f, m.y() - 3.5f, m.x() + 4, m.y() - 2.5f).detach(), line(col, 1.3f));
    return;
  }
  SkPathBuilder w;
  w.moveTo(m.x() - 6, m.y()).cubicTo(m.x() - 4, m.y() - 7, m.x() - 2, m.y() - 7, m.x(), m.y()).cubicTo(m.x() + 2, m.y() + 7, m.x() + 4, m.y() + 7, m.x() + 6, m.y());
  c->drawPath(w.detach(), line(col, 1.3f));
}
void drawPower(SkCanvas* c, SkPoint m, SkColor col) {
  c->drawArc(SkRect::MakeXYWH(m.x() - 4, m.y() - 3.5f, 8, 8), -55, 290, false, line(col, 1.4f));
  c->drawLine(m.x(), m.y() - 5, m.x(), m.y() - .5f, line(col, 1.4f));
}
}  // namespace

const char* FoldStrip::lookName(int i) {
  static const char* const n[] = {"Arrow Only", "Icons", "Names", "Details", "Pictures"};
  return n[std::clamp(i, 0, kLooks - 1)];
}
const char* FoldStrip::openName(int i) {
  static const char* const n[] = {"Arrow", "Panel", "Expand", "Grip"};
  return n[std::clamp(i, 0, kOpens - 1)];
}

// ------------------------------------------------------------------------------------------------- the button that opens the panel
class FoldStrip::Opener : public Button {
 public:
  explicit Opener(std::function<void()> go) : Button("", std::move(go)) {
    fLabel->setHidden(true);
    glows = false;
    shrink(0);
    alignSelf(3);
    tip = "Open devices";
  }
  int style = Arrow;
  void shape(int s) {
    style = s;
    width(s == Grip ? 16 : 30).padding(0);
    cursor = s == Grip ? Cursor::SizeV : Cursor::Point;
    tip = s == Grip ? "Drag up or click to open devices" : "Open devices";
    invalidate();
  }
  std::string describe() const override { return "Open devices"; }
  void speak(Spoken& s) const override { s.role = Role::Button; s.name = "Open devices"; }
  void paintOver(SkCanvas*, const Ctx&) override {}
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRect b = bounds();
    const SkColor col = hovered() || focused() ? x.th.ink : x.th.lab;
    const float mx = b.centerX(), my = b.centerY();
    if (hovered()) c->drawRRect(SkRRect::MakeRectXY(b.makeInset(2, 4), 4, 4), solid(withAlpha(x.th.ink, .1f)));
    if (style == Arrow) {
      c->drawPath(SkPathBuilder().moveTo(mx - 6, my + 3).lineTo(mx, my - 3).lineTo(mx + 6, my + 3).detach(), line(col, 2));
    } else if (style == Panel) {  // the window, and the panel that comes up in it
      const SkRect w = SkRect::MakeXYWH(std::round(mx - 9) + .5f, std::round(my - 7) + .5f, 18, 14);
      c->drawRRect(SkRRect::MakeRectXY(w, 2.5f, 2.5f), line(col, 1.3f));
      c->drawRect(SkRect::MakeLTRB(w.left() + 2.5f, w.bottom() - 5.5f, w.right() - 2.5f, w.bottom() - 2.5f), solid(x.th.accent));
      c->drawPath(SkPathBuilder().moveTo(mx - 2.5f, w.top() + 5.5f).lineTo(mx, w.top() + 3).lineTo(mx + 2.5f, w.top() + 5.5f).detach(), line(col, 1.3f));
    } else if (style == Expand) {  // two arrows apart
      for (float s : {-1.f, 1.f}) {
        const SkPoint tipAt{mx - s * 6, my + s * 6};
        c->drawLine(mx - s * 1.5f, my + s * 1.5f, tipAt.x(), tipAt.y(), line(col, 1.6f));
        c->drawPath(SkPathBuilder().moveTo(tipAt.x() + s * 4.5f, tipAt.y()).lineTo(tipAt).lineTo(tipAt.x(), tipAt.y() - s * 4.5f).detach(), line(col, 1.6f));
      }
    } else {
      for (int i = 0; i < 3; ++i) for (float s : {-2.5f, 2.5f}) c->drawCircle(mx + s, my + (i - 1) * 6, 1.3f, solid(col));
    }
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (style == Grip && e.kind == PointerEvent::Down && e.button == 0) fFrom = p.y(), fDrag = true;
    if (fDrag && e.kind == PointerEvent::Move && fFrom - p.y() > 12) { fDrag = false; if (auto go = onClick) go(); return true; }
    if (e.kind == PointerEvent::Up && e.button == 0) { const bool had = fDrag; fDrag = false; if (style == Grip && !had) return true; }
    return Button::pointer(e, p);
  }

 private:
  float fFrom = 0;
  bool fDrag = false;
};

// ------------------------------------------------------------------------------------------------- the track and its devices
class FoldStrip::Tiles : public View {
 public:
  explicit Tiles(FoldStrip* o) : fO(o) { shrink(1); minWidth(40); clips = true; cursor = Cursor::Point; }

  struct Cell { SkRect r; float natural = 0; int dev = 0; bool flow = false, notes = false; };  // dev: -1 the track, -2 Add

  void renew() {
    fLevel.resize(fO->fItems.size(), 0);
    fLoad.resize(fO->fItems.size());
    fNeeds = -1;
    if (window()) measure();
    invalidate();
  }
  void fresh() { fLevel.clear(); fLoad.clear(); fScroll = 0; }

  void paint(SkCanvas* c, const Ctx& x) override {
    if (fNeeds < 0) { animate(); return; }  // not measured yet: it had no window
    place();
    for (auto& k : fCells) {
      const SkRect r = k.r.makeOffset(-fScroll, 0);
      if (k.flow && !c->quickReject(SkRect::MakeXYWH(r.left() - kFlow, 0, kFlow, bounds().height()))) drawFlow(c, {r.left() - kFlow / 2, r.centerY()}, k.notes, x.th.lab);
      if (c->quickReject(r.makeOutset(2, 2))) continue;
      if (k.dev == -1) paintTrack(c, x, r);
      else if (k.dev == -2) paintAdd(c, x, r);
      else paintDevice(c, x, r, (size_t)k.dev);
    }
  }

  bool tick(double) override { if (fNeeds < 0) { measure(); invalidate(); } return false; }

  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Move) { aim(p); return false; }
    if (e.button != 0 && e.button != 1) return false;
    place();
    const int at = cellAt(p);
    if (e.kind == PointerEvent::Down) {
      fDown = at, fDownPower = at >= 0 && power(fCells[(size_t)at]).contains(p.x(), p.y());
      if (e.button == 1) { const SkRect w = winRect(); const float s = winScale(); if (fO->onMenu) fO->onMenu(at >= 0 && fCells[(size_t)at].dev >= 0 ? fO->fItems[(size_t)fCells[(size_t)at].dev].st.id : "", {w.left() + p.x() * s, w.top() + p.y() * s}); }
      return true;
    }
    if (e.kind != PointerEvent::Up || e.button != 0 || at < 0 || at != fDown) return true;
    const Cell k = fCells[(size_t)at];
    if (k.dev == -2) { const SkRect w = winRect(); const float s = winScale(); if (fO->onAdd) fO->onAdd({w.left() + (k.r.left() - fScroll) * s, w.top()}); return true; }
    const std::string id = k.dev < 0 ? "" : fO->fItems[(size_t)k.dev].st.id;
    const bool pow = fDownPower && power(k).contains(p.x(), p.y());
    if (auto go = pow ? fO->onPower : fO->onDevice) go(id);
    return true;
  }
  bool scroll(const ScrollEvent& e, SkPoint) override {
    place();
    const float most = std::max(0.f, fWide - bounds().width()), was = fScroll;
    if (most <= 0) return false;
    fScroll = std::clamp(fScroll - (std::fabs(e.dx) > std::fabs(e.dy) ? e.dx : e.dy), 0.f, most);
    if (was != fScroll) invalidate();
    return true;
  }
  void hoverChanged() override { if (!hovered()) aim({-1, -1}); }

  std::string hintAt(SkPoint p) const override {
    const int at = cellAt(p);
    if (at < 0) return "";
    const Cell& k = fCells[(size_t)at];
    if (k.dev == -1) return fO->fTrack.name + ". Click: open its devices. Right-click: looks of this strip, other tracks";
    if (k.dev == -2) return fO->fItems.empty() && fO->fTrack.plays ? "Add an instrument or effect" : "Add effect";
    const Item& it = fO->fItems[(size_t)k.dev];
    if (power(k).contains(p.x(), p.y())) return it.st.on ? "Bypass " + it.def->name : "Switch on " + it.def->name;
    std::string s = it.def->name + (it.st.inst ? ", instrument" : it.def->midi ? ", note effect" : it.def->group.empty() ? "" : ", " + it.def->group);
    if (!it.sub.empty()) s += ". " + it.sub;
    if (!it.on) s += it.st.on ? ". The track's effects are off" : ". Bypassed";
    const DeviceLoad& l = fLoad[(size_t)k.dev];
    if (l.warns()) s += ". " + l.sentence();
    return s + ". Click: open it. Right-click: its menu";
  }

  void level(size_t i, float peak) {
    if (i >= fLevel.size() || !window()) return;
    const float w = lineW(i);
    if (w <= 0) return;
    const float v = std::round(levelPlace(peak) * w) / w;
    const bool over = peak > 1;
    if (v == std::fabs(fLevel[i]) && over == (fLevel[i] < 0)) return;  // what looks the same draws nothing
    fLevel[i] = over ? -v : v;
    invalidate(levelRect(cellOf((int)i)->r.makeOffset(-fScroll, 0)).makeOutset(1, 1));
  }
  void load(size_t i, const DeviceLoad& l) {
    if (i >= fLoad.size()) return;
    const bool same = fLoad[i].warns() == l.warns() && (!l.warns() || fLoad[i].looks(l));
    fLoad[i] = l;
    if (!same) invalidate();
  }
  const Cell* cellOf(int dev) const { for (auto& k : fCells) if (k.dev == dev) return &k; return nullptr; }
  SkRect spotOf(int dev) { if (fNeeds < 0 && window()) measure(); place(); const Cell* k = cellOf(dev); return k ? k->r.makeOffset(-fScroll, 0) : SkRect::MakeEmpty(); }

 private:
  bool details() const { return fO->fLook == Details; }
  bool pictures() const { return fO->fLook == Pictures; }
  float nameRoom(size_t) const { return details() ? kPower : 0; }

  // how wide each would like to be: its whole name, and its second line up to a point
  void measure() {
    const TextKit& T = window()->text();
    const SkFont f = T.inter(600, 12), g = T.inter(400, 11);
    fCells.clear();
    const auto& I = fO->fItems;
    auto nameW = [&](const std::string& s, float most) { return std::min(most, std::ceil(utf8::width(f, s)) + 1); };
    Cell t;
    t.dev = -1;
    t.natural = pictures() ? 64 : 30 + nameW(fO->fTrack.name, 130) + 8;
    fCells.push_back(t);
    bool was = false;
    for (size_t i = 0; i < I.size(); ++i) {
      Cell k;
      k.dev = (int)i;
      const bool notes = !I[i].st.inst && I[i].def->midi;
      k.flow = i == 0 ? notes || I[i].st.inst : was != notes || I[i - 1].st.inst;
      k.notes = i == 0 ? true : was;
      was = notes;
      const float logo = logoOf(fO->fLook) + 2 * kTilePad - 2;
      if (pictures()) k.natural = kPicW + 6;
      else if (fO->fLook == Icons) k.natural = logo;
      else k.natural = logo + 4 + std::max(nameW(I[i].def->name, 150), details() ? std::min(120.f, std::ceil(utf8::width(g, I[i].sub)) + 1) : 0) + 4 + nameRoom(i);
      fCells.push_back(k);
    }
    Cell a;
    a.dev = -2;
    a.natural = kAdd;
    fCells.push_back(a);
    float w = 0;
    for (auto& k : fCells) w += k.natural + (k.flow ? kFlow : k.dev == -1 ? 0 : kGap / 2);
    fNeeds = w;
    fPlaced = -1;
    width(w);
    height(tileH(fO->fLook));
    relayout();
  }

  // too many for the room: the names give way, the longest first, down to the pictures alone; after that the row scrolls
  void place() {
    const float W = bounds().width();
    if (fCells.empty() || W == fPlaced) return;
    fPlaced = W;
    const float least = pictures() ? kPicW + 6 : logoOf(fO->fLook) + 2 * kTilePad - 2;
    float gaps = 0, lo = least, hi = 400;
    for (auto& k : fCells) gaps += k.flow ? kFlow : k.dev == -1 ? 0 : kGap / 2;
    auto wide = [&](float most) { float w = gaps; for (auto& k : fCells) w += k.dev == -2 ? k.natural : std::min(k.natural, std::max(most, least)); return w; };
    if (wide(hi) > W + .5f) { for (int i = 0; i < 14; ++i) { const float m = (lo + hi) / 2; (wide(m) > W ? hi : lo) = m; } hi = std::floor(lo); }
    float x = 0;
    const float h = tileH(fO->fLook);
    for (auto& k : fCells) {
      x += k.flow ? kFlow : k.dev == -1 ? 0 : kGap / 2;
      const float w = k.dev == -2 ? k.natural : std::min(k.natural, std::max(hi, least));
      k.r = SkRect::MakeXYWH(std::round(x), 0, std::round(w), h);
      x += w;
    }
    fWide = x;
    fScroll = std::clamp(fScroll, 0.f, std::max(0.f, fWide - W));
  }
  int cellAt(SkPoint p) const {
    for (size_t i = 0; i < fCells.size(); ++i) if (fCells[i].r.makeOffset(-fScroll, 0).contains(p.x(), p.y())) return (int)i;
    return -1;
  }
  SkRect power(const Cell& k) const {  // in view points; only where its name has room too
    if (k.dev < 0 || !details() || k.r.width() < 80) return SkRect::MakeEmpty();
    return SkRect::MakeXYWH(k.r.right() - fScroll - kPower, 0, kPower, k.r.height());
  }
  SkRect levelRect(const SkRect& r) const { return SkRect::MakeLTRB(r.left() + 3, r.bottom() - 2.5f, r.right() - 3, r.bottom() - .5f); }
  float lineW(size_t i) { if (fNeeds < 0) measure(); place(); const Cell* k = cellOf((int)i); return k ? levelRect(k->r).width() : 0; }
  void aim(SkPoint p) {
    const int at = p.x() < 0 ? -1 : cellAt(p);
    const bool pw = at >= 0 && power(fCells[(size_t)at]).contains(p.x(), p.y());
    if (at == fHot && pw == fHotPower) return;
    fHot = at, fHotPower = pw;
    invalidate();
  }
  bool hot(int dev) const { return fHot >= 0 && (size_t)fHot < fCells.size() && fCells[(size_t)fHot].dev == dev; }

  void words(SkCanvas* c, const Ctx& x, const std::string& s, float l, float r, float mid, float size, SkColor col, bool bold) {
    if (r - l < 12 || s.empty()) return;
    fn::TextStyle st;
    st.size = size, st.color = col, st.weight = bold ? 600 : 400, st.maxLines = 1;
    auto t = x.text.layout(s, st, r - l);
    t->paint(c, l, mid - t->getHeight() / 2);
  }

  void paintTrack(SkCanvas* c, const Ctx& x, const SkRect& r) {
    const SkColor col = x.th.trackCol(fO->fTrack.color), ink = inkOn(col);
    c->drawRRect(SkRRect::MakeRectXY(r, 5, 5), solid(hot(-1) ? mix(col, SK_ColorWHITE, .88f) : col));
    if (pictures()) {
      if (fO->trackPicture) fO->trackPicture(c, SkRect::MakeXYWH(r.centerX() - 11, r.top() + 8, 22, 22), ink);
      words(c, x, fO->fTrack.name, r.left() + 5, r.right() - 3, r.bottom() - 11, 11, ink, true);
      return;
    }
    const float s = 18;
    if (fO->trackPicture) fO->trackPicture(c, SkRect::MakeXYWH(r.left() + 6, r.centerY() - s / 2, s, s), ink);
    words(c, x, fO->fTrack.name, r.left() + 30, r.right() - 4, r.centerY(), 12, ink, true);
  }

  void paintAdd(SkCanvas* c, const Ctx& x, const SkRect& r) {
    const SkColor col = hot(-2) ? x.th.ink : x.th.lab;
    if (hot(-2)) c->drawRRect(SkRRect::MakeRectXY(r, 5, 5), solid(withAlpha(x.th.ink, .1f)));
    const float mx = std::round(r.centerX()), my = std::round(r.centerY());
    c->drawLine(mx - 5, my, mx + 5, my, line(col, 1.6f));
    c->drawLine(mx, my - 5, mx, my + 5, line(col, 1.6f));
  }

  void picture(SkCanvas* c, const Ctx& x, const SkRect& r, const Item& it, bool wide) {
    const DeviceDef& d = *it.def;
    c->save();
    c->clipRRect(SkRRect::MakeRectXY(r, 4, 4), true);
    if (wide && !d.plug()) {
      PicArgs a{d, it.st, d.color, x.th};
      a.thumb = true;
      a.sign = d.inst || d.midi;  // an effect of the sound: its own curve, as it is set
      drawPicture(c, r, a);
    } else if (d.plug()) {
      drawPlugPic(c, r, d, 4, wide ? PlugTile::Window : PlugTile::Logo);
    } else if (!(d.inst ? drawEmblem(c, r, d.type, 4) : drawFxLogo(c, r, d.type, d.color)) && !drawEmblem(c, r, d.type, 4)) {
      PicArgs a{d, it.st, d.color, x.th};
      a.thumb = true;
      drawPicture(c, r, a);
    }
    c->restore();
  }

  void paintDevice(SkCanvas* c, const Ctx& x, const SkRect& r, size_t i) {
    const Item& it = fO->fItems[i];
    const Theme& th = x.th;
    const bool on = it.on, h = hot((int)i);
    const SkColor body = mix(it.def->color, th.panel, on ? (h ? .34f : .2f) : (h ? .14f : .06f));
    c->drawRRect(SkRRect::MakeRectXY(r, 5, 5), solid(body));
    const SkRect lv = levelRect(r);
    const bool few = !pictures() && r.width() < logoOf(fO->fLook) + 62 && r.width() < cellOf((int)i)->natural - 1;  // no room for a name: its picture alone
    SkRect pic;
    if (pictures()) pic = SkRect::MakeXYWH(r.left() + 3, r.top() + 3, r.width() - 6, 34);
    else { const float s = logoOf(fO->fLook); pic = SkRect::MakeXYWH(few ? std::round(r.centerX() - s / 2) : r.left() + kTilePad - 1, std::round(r.centerY() - s / 2 - 1), s, s); }
    if (!c->quickReject(pic)) {
      if (!on) c->saveLayerAlphaf(&pic, .35f);
      picture(c, x, pic, it, pictures());
      if (!on) c->restore();
    }
    if (!on) c->drawLine(pic.left() + 3, pic.bottom() - 3, pic.right() - 3, pic.top() + 3, line(th.lab, 1.6f));  // bypassed
    const SkColor ink = on ? th.ink : th.lab;
    const SkRect pw = power(*cellOf((int)i));
    if (pictures()) words(c, x, it.def->name, r.left() + 4, r.right() - 3, r.bottom() - 11, 11, ink, true);
    else if (fO->fLook != Icons && !few) {
      const float l = pic.right() + 6, e = pw.isEmpty() ? r.right() - 4 : pw.left();
      const bool two = details() && !it.sub.empty();
      words(c, x, it.def->name, l, e, two ? r.top() + 10.5f : r.centerY() - 1, 12, ink, true);
      if (two) words(c, x, it.sub, l, e, r.top() + 24.5f, 11, th.lab, false);
    }
    if (!pw.isEmpty()) drawPower(c, {pw.centerX() - 1, r.centerY() - 1}, h && fHotPower ? th.ink : it.st.on ? th.ok : th.lab);
    c->drawRRect(SkRRect::MakeRectXY(lv, 1, 1), solid(withAlpha(th.ink, .1f)));
    if (i < fLevel.size() && fLevel[i] != 0 && on) {
      const float v = std::fabs(fLevel[i]);
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(lv.left(), lv.top(), v * lv.width(), lv.height()), 1, 1), solid(fLevel[i] < 0 ? th.over : th.meter[1]));
    }
    if (i < fLoad.size() && fLoad[i].warns()) {
      const SkPoint m{pic.right() - 2, pic.top() + 3};
      c->drawCircle(m, 8, solid(th.panel));
      drawLoadSign(c, m, fLoad[i].state, fLoad[i].colour(th), th.panel);
    }
  }

  FoldStrip* fO;
  std::vector<Cell> fCells;
  std::vector<float> fLevel;  // a place on the line; below 0 = over full scale
  std::vector<DeviceLoad> fLoad;
  float fNeeds = -1, fPlaced = -1, fWide = 0, fScroll = 0;
  int fHot = -1, fDown = -1;
  bool fHotPower = false, fDownPower = false;
};

// ------------------------------------------------------------------------------------------------- FoldStrip
FoldStrip::FoldStrip(std::function<void()> open) : fDo(std::move(open)) {
  row().alignItems(1).gap(2).padding(kPad).shrink(1).alignSelf(0);
  card = 8;
  fButton = add<Opener>([this] { if (fDo) fDo(); });
  fButton->onRightClick = [this] { const SkRect r = fButton->winRect(); if (onMenu) onMenu("", {r.left(), r.top()}); };
  fButton->menuMark = false;
  fTiles = add<Tiles>(this);
  setLook(fLook, fOpen);
}

void FoldStrip::setLook(int look, int open) {
  fLook = std::clamp(look, 0, kLooks - 1);
  fOpen = std::clamp(open, 0, kOpens - 1);
  YGNodeStyleSetFlexDirection(node(), fOpen == Expand ? YGFlexDirectionRowReverse : YGFlexDirectionRow);  // at the right end
  fButton->shape(fOpen);
  fTiles->renew();
  relayout();
}

void FoldStrip::set(Track t, std::vector<Item> items) {
  bool same = t.id == fTrack.id && items.size() == fItems.size();
  for (size_t i = 0; same && i < items.size(); ++i) same = items[i].st.id == fItems[i].st.id;
  if (!same) fTiles->fresh();
  fTrack = std::move(t);
  fItems = std::move(items);
  fTiles->renew();
}

void FoldStrip::setLevel(const std::string& id, float peak) {
  for (size_t i = 0; i < fItems.size(); ++i) if (fItems[i].st.id == id) fTiles->level(i, peak);
}
void FoldStrip::setLoads(const std::function<DeviceLoad(const std::string&)>& of) {
  for (size_t i = 0; i < fItems.size(); ++i) fTiles->load(i, of(fItems[i].st.inst ? "inst" : fItems[i].st.id));
}
size_t FoldStrip::loadsKey() const {
  size_t k = fItems.size() + 3;
  for (auto& i : fItems) k = (k * 31 + std::hash<std::string>()(i.st.id)) * 2 + (i.st.on ? 1 : 0);
  return k;
}
Button* FoldStrip::openButton() const { return fButton; }
View* FoldStrip::tiles() const { return fTiles; }
SkRect FoldStrip::spot(const std::string& id) const {
  if (id.empty() || id == "+") return fTiles->spotOf(id.empty() ? -1 : -2);
  for (size_t i = 0; i < fItems.size(); ++i) if (fItems[i].st.id == id) return fTiles->spotOf((int)i);
  return SkRect::MakeEmpty();
}

void FoldStrip::paint(SkCanvas* c, const Ctx&) {
  const SkRect b = bounds();
  const float r = cardCorner(card);
  c->drawRRect(SkRRect::MakeRectXY(b, r, r), solid(cardBody(pageC(0xff17181d))));
  c->drawRRect(SkRRect::MakeRectXY(b.makeInset(.5f, .5f), r, r), line(cardEdge(withAlpha(pageC(SK_ColorWHITE), .09f)), 1));
}

}  // namespace fn::dev
