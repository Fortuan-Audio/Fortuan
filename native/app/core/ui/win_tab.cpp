// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task WCN): a window's title (see win_tab.h).
#include "core/ui/win_tab.h"
#include "core/ui/glass_windows.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/safe_text.h"
#include "core/ui/gear_sign.h"
#include "core/ui/label_text.h"
#include "core/ui/materials.h"
#include "core/ui/menu_icons.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "yoga/Yoga.h"

namespace fn::ui {

namespace {
constexpr SkColor kRed = 0xffff6a6a;
constexpr float kBox = 18, kGlyph = 23, kPad = 4, kFont = 10, kName = 12, kPill = 11, kNameL = 3, kNameR = 6, kArrow = 9;
constexpr float kSign = 22;  // the gear, the full size sign and the X: a place this wide, as high as the title

SkPaint solid(SkColor c) { SkPaint p; p.setAntiAlias(true); p.setColor(c); return p; }
SkPaint line(SkColor c, float w) { SkPaint p = solid(c); p.setStroke(true); p.setStrokeWidth(w); p.setStrokeCap(SkPaint::kRound_Cap); return p; }

// a small patch with the theme's corners
void patch(SkCanvas* c, const SkRect& r, SkColor col) { const float k = ctlCorner(3); c->drawRRect(SkRRect::MakeRectXY(r, k, k), solid(col)); }

class Piece : public Button {  // the gear, the full size sign, the X or a window's own button: only its sign, the ground is drawn by the tab
 public:
  enum Kind { Gear, Full, Shut, Tool };
  Piece(Kind k, TabTool t, const WinTab* tab = nullptr) : Button("", std::move(t.run)), fKind(k), fT(std::move(t)), fTab(tab) {
    fLabel->setHidden(true);
    glows = false;
    outset = 1;  // the line under a word that is on
    padding(0);
    tip = fT.tip;
    if (fT.menu) { onRightClick = fT.menu; menuMark = false; }
    YGNodeStyleSetMinHeight(node(), 0);
    float w = fT.square ? 18 : kGlyph;
    if (fKind == Tool && !fT.icon && !fT.square) w = fT.wide > 0 ? fT.wide : 10 + .62f * kFont * (float)fT.name.size() + (fT.arrow ? kArrow : 0);
    if (fKind == Tool) { width(fT.half ? 21 : w).height(fT.half ? kBox + 3 : kBox); return; }
    width(kSign).height(WinTab::kH);
    hitPad = 3;  // easy to hit
  }
  void setBrief(bool on) { if (on != fBrief) { fBrief = on; width(on ? fT.brief : fT.wide); invalidate(); } }
  std::string describe() const override { return fKind == Gear ? "Window menu" : fKind == Full ? "Full size" : fKind == Shut ? "Close" : fT.name; }
  std::string hintAt(SkPoint p) const override { return fT.hint ? fT.hint() : Button::hintAt(p); }
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRect b = bounds();
    const Theme& th = x.th;
    if (fT.draw) {
      if (hovered()) patch(c, b, withAlpha(th.light ? th.ink : SK_ColorWHITE, .1f));
      fT.draw(c, b, x, hovered());
      return;
    }
    const SkColor bright = th.light ? th.ink : SK_ColorWHITE;
    if (fT.lit) fOn = fT.lit();
    SkColor ink = hovered() ? bright : th.lab;
    const bool word = fKind == Tool && fT.tab;  // while on, a place has a line under it, everything else a filled box
    if (fOn) ink = word ? bright : th.onAccent;
    const SkRect h = b.makeInset(1.5f, 0);
    const SkColor face = fT.lamp && !th.flat ? fT.lamp : th.accentFill;
    Lit lit(this, c, x);
    if (fOn && !word) lit.lamp(h, face);
    lit.ready();
    if (fOn && !word) { patch(c, h, face); lit.edge(h, ctlCorner(3), true); }  // off it is a sign without a box: nothing to catch light
    if (fKind == Tool && !fT.tab && !fT.square && !(fOn && !word)) patch(c, h, withAlpha(bright, .1f));  // its box
    if (hovered()) patch(c, h, withAlpha(fKind == Shut ? kRed : bright, fKind == Shut ? .28f : .1f));
    const float mx = b.centerX(), my = b.centerY();
    if (fT.half) {  // the frame that makes the two one switch, and the line between them
      const float k = ctlCorner(3);
      c->save();
      c->clipRect(b);
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(b.left() + (fT.half == 2 ? -9 : .5f), b.top() + .5f, b.right() + (fT.half == 1 ? 9 : -.5f), b.bottom() - .5f), k, k), line(th.line, 1));
      if (fT.half == 2) c->drawLine(b.left(), b.top(), b.left(), b.bottom(), line(th.line, 1));
      c->restore();
    }
    if (fKind == Tool && fT.square) {  // only an arrow: down = it opens something under the title, up = it is open
      const bool open = fT.square();
      const float d = open ? -1.f : 1.f;
      const SkRect q = SkRect::MakeXYWH(mx - 6.5f, my - 6.5f, 13, 13);  // its square
      const float k = ctlCorner(3);
      c->drawRRect(SkRRect::MakeRectXY(q, k, k), solid(withAlpha(bright, open ? .2f : .1f)));
      SkPathBuilder a;
      a.moveTo(mx - 3.2f, my - 1.6f * d).lineTo(mx, my + 1.6f * d).lineTo(mx + 3.2f, my - 1.6f * d);
      c->drawPath(a.detach(), line(open ? bright : ink, 1.4f));
      return;
    }
    if (fKind == Tool) {
      if (fT.icon) { const float q = std::min(16.f, b.height()); fT.icon(c, SkRect::MakeXYWH(mx - q / 2, my - q / 2, q, q), ink); return; }
      const SkFont f = x.text.inter(600, kFont);
      std::string s = fBrief && fT.briefLive ? fT.briefLive() : fT.live ? fT.live() : fT.name;
      const int dot = fT.dot ? fT.dot() : 0;
      const float lead = dot ? 10.f : 0.f, room = b.width() - 6 - (fT.arrow ? kArrow : 0) - lead;
      if (utf8::width(f, s) > room) {
        while (!s.empty() && utf8::width(f, s + "…") > room) utf8::pop(s);
        s += "…";
      }
      const float w = utf8::width(f, s), x0 = mx - (w + lead + (fT.arrow ? kArrow : 0)) / 2 + lead;
      if (dot) c->drawCircle(x0 - 6.5f, my, dot == 2 ? 3.2f : 2.7f, dot == 2 ? solid(calmC(th.rec)) : line(calmC(th.rec), 1.1f));
      if (fOn && word) c->drawRect(SkRect::MakeLTRB(std::floor(x0), b.bottom() - 1, std::ceil(x0 + w), b.bottom() + 1), solid(th.accent));
      utf8::draw(c, s, x0, my + kFont * .36f, f, solid(ink));
      if (fT.arrow) {  // drawn: the fonts of the three systems draw ▾ in different widths
        const float ax = x0 + w + kArrow / 2 + 1;
        SkPathBuilder a;
        a.moveTo(ax - 2.6f, my - 1.2f).lineTo(ax, my + 1.5f).lineTo(ax + 2.6f, my - 1.2f);
        c->drawPath(a.detach(), line(ink, 1.3f));
      }
      return;
    }
    if (fKind == Full) {
      SkPaint p = line(ink, 1.3f);
      p.setStrokeJoin(SkPaint::kRound_Join);
      SkPathBuilder a;
      if (fTab->folded()) a.moveTo(mx - 4, my - 2).lineTo(mx, my + 2).lineTo(mx + 4, my - 2);  // it opens downwards again
      else if (fTab->full()) {  // a small window before a large one
        c->drawRect(SkRect::MakeLTRB(mx - 4, my - 1.5f, mx + 1.5f, my + 4), p);
        a.moveTo(mx - 1.5f, my - 4).lineTo(mx + 4, my - 4).lineTo(mx + 4, my + 1.5f);
      } else c->drawRect(SkRect::MakeLTRB(mx - 4, my - 4, mx + 4, my + 4), p);
      c->drawPath(a.detach(), p);
      return;
    }
    if (fKind == Shut) {
      const float r = 4;
      const SkPaint p = line(ink, 1.4f);
      c->drawLine(mx - r, my - r, mx + r, my + r, p);
      c->drawLine(mx + r, my - r, mx - r, my + r, p);
      return;
    }
    c->drawPath(gearSign(mx, my, 5.4f, hovered() ? 22.5f : 0), solid(ink));
  }

 private:
  Kind fKind;
  TabTool fT;
  const WinTab* fTab;
  bool fBrief = false;  // the title is short of room (WinTab::fit)
};

float pt(YGValue v) { return v.unit == YGUnitPoint ? v.value : 0; }
float padOf(YGNodeRef n, std::initializer_list<YGEdge> edges) {  // the first of these that is set
  for (YGEdge e : edges) {
    const YGValue v = YGNodeStyleGetPadding(n, e);
    if (v.unit == YGUnitPoint) return v.value;
  }
  return 0;
}

// the name as the first thing in a window's row. A press on it is the window's (it moves), a right-click opens the menu
class Lead : public View {
 public:
  explicit Lead(WinTab* t) : fTab(t) { setMeasured(); shrink(1); minWidth(24); YGNodeStyleSetMargin(node(), YGEdgeRight, 4); cursor = Cursor::Move; tip = t->tip; }
  SkSize measure(float w, bool, float, bool) override {
    const float n = fTab->leadWidth();
    return {w > 0 ? std::min(n, w) : n, WinTab::kH};
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkFont f = x.text.inter(600, kName);
    std::string s = labelCase(fTab->name());
    const float room = std::min(bounds().width() - WinTab::kPicture, WinTab::kMaxName) + .5f;
    fTab->drawPicture(c, 0, bounds().centerY(), x.th.accent);
    if (utf8::width(f, s) > room) {
      while (!s.empty() && utf8::width(f, s + "…") > room) utf8::pop(s);
      s += "…";
    }
    utf8::draw(c, s, WinTab::kPicture, bounds().centerY() + kName * .363f, f, solid(x.th.ink));
  }
  bool pointer(const PointerEvent& e, SkPoint p) override { return View::alive(fTab) && fTab->pointer(e, p); }

 private:
  WinTab* fTab;
};

class Quiet : public View {  // takes no press: the tab under it does
 public:
  bool hitSelf(SkPoint) const override { return false; }
};

// the lighter ground of the top: the window's first child, so everything stands on it
class Band : public Quiet {
 public:
  Band() {
    outset = 0;
    YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
    YGNodeStyleSetPosition(node(), YGEdgeLeft, 0);
    YGNodeStyleSetPosition(node(), YGEdgeRight, 0);
    YGNodeStyleSetPosition(node(), YGEdgeTop, 0);
    height(WinTab::kBar);
  }
  void covers(std::vector<SkRRect>&) const override {}  // see-through
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRect b = bounds();
    const float k = std::min(parent() ? parent()->cornerRadius() : 0.f, b.height() / 2);
    const SkVector r[4] = {{k, k}, {k, k}, {0, 0}, {0, 0}};
    SkRRect rr;
    rr.setRectRadii(b, r);
    c->drawRRect(rr, solid(x.th.light ? withAlpha(x.th.ink, .05f) : withAlpha(SK_ColorWHITE, .045f)));
  }
};

// what stands before a window's name
const char* pictureOf(const std::string& name) {
  static const std::pair<const char*, const char*> kBy[] = {  // by how the name begins; the first that fits
      {"mixer", "sliders"}, {"mix snapshots", "save"}, {"time machine", "clock"}, {"undo", "back"}, {"redo", "back"}, {"history", "clock"}, {"browser", "folder"},
      {"plug-ins", "plug"}, {"settings", "sliders"}, {"export", "export"}, {"capture", "record"}, {"chord", "keys"}, {"follow chord", "keys"}, {"quantize", "grid"},
      {"generate", "wand"}, {"build designer", "wand"}, {"axolotl", "wand"}, {"ai voices", "speaker"}, {"cortex", "wand"}, {"controllers", "keys"}, {"push", "tiles"},
      {"osc", "plug"}, {"midi", "note"}, {"note", "note"}, {"sing", "note"}, {"stage", "play"}, {"mapping", "target"}, {"track controls", "rows"}, {"tutorials", "info"},
      {"tips", "info"}, {"feedback", "pencil"}, {"updates", "down"}, {"what is new", "star"}, {"fortuan", "star"}, {"new project", "plus"}, {"song info", "info"},
      {"unsaved", "save"}, {"save", "save"}, {"open", "folder"}, {"choose", "folder"}, {"sample", "wave"}, {"split into", "split"}, {"remove silence", "scissors"},
      {"pitch editor", "curve"}, {"spectrum", "wave"}, {"visualizer", "wave"}, {"master loudness", "level"}, {"level", "level"}, {"gain", "level"}, {"fit to", "level"},
      {"cpu", "bars"}, {"performance", "bars"}, {"frequency", "bars"}, {"check my", "target"}, {"clashes", "swap"}, {"mono", "speaker"}, {"reference", "phones"},
      {"routing", "split"}, {"vca", "sliders"}, {"rack", "rows"}, {"grid", "grid"}, {"dice", "tiles"}, {"sidechain", "level"}, {"workshop", "knob"}, {"kick", "level"},
      {"where it", "find"}, {"why is", "find"}, {"high-pass", "curve"}, {"draw your", "pencil"}, {"phrases", "loop"}, {"bundle", "all"}, {"mastering", "level"}};
  std::string low;
  for (unsigned char ch : name) low += (char)std::tolower(ch);
  for (const auto& [start, pic] : kBy) if (low.rfind(start, 0) == 0 && glyphNamed(pic).path) return pic;
  return "window";
}

// the name's place in its piece: as wide as the name
class NameRoom : public View {
 public:
  explicit NameRoom(WinTab* t) : fTab(t) { setMeasured(); shrink(0); }
  bool hitSelf(SkPoint) const override { return false; }
  SkSize measure(float, bool, float, bool) override { return {fTab->nameWidth(), kBox}; }

 private:
  WinTab* fTab;
};

// stands at the right end of the window's first row, as wide as what an inside title has at the right end
class TabRoom : public View {
 public:
  TabRoom(WinTab* t, View* win) : fTab(t), fTop(win) { setMeasured(); shrink(0); YGNodeStyleSetMarginAuto(node(), YGEdgeLeft); }
  bool hitSelf(SkPoint) const override { return false; }
  SkSize measure(float, bool, float, bool) override {
    float right = 0, top = 0;
    for (View* v = parent(); v; v = v->parent()) {
      right += padOf(v->node(), {YGEdgeRight, YGEdgeHorizontal, YGEdgeAll});
      top += padOf(v->node(), {YGEdgeTop, YGEdgeVertical, YGEdgeAll});
      if (v == fTop) break;
    }
    return {std::max(0.f, fTab->fullWidth() + WinTab::kInset - right), std::max(0.f, WinTab::kH - top)};
  }

 private:
  WinTab* fTab;
  View* fTop;
};
}  // namespace

// ---- a window's own buttons: small signs on a 16 point square
void tabIconMeters(SkCanvas* c, SkRect r, SkColor ink) {
  const float k = r.width() / 16;
  const float h[3] = {6, 10.5f, 8};
  for (int i = 0; i < 3; ++i) {
    const SkRect b = SkRect::MakeLTRB(r.left() + (3.2f + i * 3.6f) * k, r.top() + (13.2f - h[i]) * k, r.left() + (5.6f + i * 3.6f) * k, r.top() + 13.2f * k);
    c->drawRRect(SkRRect::MakeRectXY(b, .7f * k, .7f * k), solid(ink));
  }
}
void tabIconCables(SkCanvas* c, SkRect r, SkColor ink) {
  const float k = r.width() / 16;
  auto P = [&](float x, float y) { return SkPoint{r.left() + x * k, r.top() + y * k}; };
  SkPathBuilder p;
  p.moveTo(P(3.4f, 11.6f)).cubicTo(P(8.4f, 11.6f), P(7.6f, 4.4f), P(12.6f, 4.4f));
  c->drawPath(p.detach(), line(ink, 1.4f * k));
  c->drawCircle(P(3.4f, 11.6f), 1.7f * k, solid(ink));
  c->drawCircle(P(12.6f, 4.4f), 1.7f * k, solid(ink));
}
void tabIconSpeaker(SkCanvas* c, SkRect r, SkColor ink) {
  const float k = r.width() / 16;
  auto P = [&](float x, float y) { return SkPoint{r.left() + x * k, r.top() + y * k}; };
  SkPathBuilder p;
  p.moveTo(P(2.6f, 6.2f)).lineTo(P(5, 6.2f)).lineTo(P(8.2f, 3.4f)).lineTo(P(8.2f, 12.6f)).lineTo(P(5, 9.8f)).lineTo(P(2.6f, 9.8f)).close();
  c->drawPath(p.detach(), solid(ink));
  SkPaint w = line(ink, 1.25f * k);
  const SkPoint m = P(8.4f, 8);
  for (float q : {2.5f, 4.9f}) c->drawArc(SkRect::MakeLTRB(m.x() - q * k, m.y() - q * k, m.x() + q * k, m.y() + q * k), -48, 96, false, w);
}

void tabIconPower(SkCanvas* c, SkRect r, SkColor ink) {
  const float k = r.width() / 16;
  const SkPaint w = line(ink, 1.3f * k);
  c->drawLine(r.centerX(), r.top() + 3.4f * k, r.centerX(), r.top() + 8 * k, w);
  c->drawArc(SkRect::MakeXYWH(r.centerX() - 4.3f * k, r.top() + 4.1f * k, 8.6f * k, 8.6f * k), -52, 284, false, w);
}

static void tabIconMore(SkCanvas* c, SkRect r, SkColor ink) {
  for (int i = -1; i <= 1; ++i) c->drawCircle(r.centerX() + i * 4.f * r.width() / 16, r.centerY(), 1.25f * r.width() / 16, solid(ink));
}

static void chevron(SkCanvas* c, SkRect r, SkColor ink, float d) {
  const float k = r.width() / 16;
  SkPathBuilder p;
  p.moveTo(r.centerX() - 1.6f * k * d, r.centerY() - 3.4f * k).lineTo(r.centerX() + 1.8f * k * d, r.centerY()).lineTo(r.centerX() - 1.6f * k * d, r.centerY() + 3.4f * k);
  SkPaint w = line(ink, 1.4f * k);
  w.setStrokeJoin(SkPaint::kRound_Join);
  c->drawPath(p.detach(), w);
}
void tabIconPrev(SkCanvas* c, SkRect r, SkColor ink) { chevron(c, r, ink, -1); }
void tabIconNext(SkCanvas* c, SkRect r, SkColor ink) { chevron(c, r, ink, 1); }

WinTab::WinTab(std::string name, std::function<void()> close, std::function<std::vector<MenuItem>()> own, bool inside)
    : fName(std::move(name)), fClose(std::move(close)), fOwn(std::move(own)), fInside(inside) {
  YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
  row().alignItems(1).gap(kSplit);
  if (inside) {
    YGNodeStyleSetPosition(node(), YGEdgeRight, kInset);
    YGNodeStyleSetPosition(node(), YGEdgeTop, kInset);
    gap(kInset);
    height(kH);
  } else {  // a bar of its own
    YGNodeStyleSetPosition(node(), YGEdgeTop, 0);
    YGNodeStyleSetPosition(node(), YGEdgeLeft, kEnds);
    YGNodeStyleSetPosition(node(), YGEdgeRight, kEnds);
    height(kBar);
  }
  outset = 0;
  coversMeters = true;
  cursor = Cursor::Move;
  tip = "Drag to move \u00B7 double-click: full size or folded \u00B7 right-click: menu";
  auto seg = [this] {
    View* s = add<Quiet>();
    s->row().alignItems(1).gap(0).height(kH);
    return s;
  };
  TabTool g, f, s;
  g.run = [this] { const SkRect r = gear->winRect(); settings({r.left(), r.bottom() + 6}); };
  g.tip = "Settings of this window";
  f.run = [this] { if (folded()) putAway(); else fill(); };
  f.tip = "Full size, and back to its own";
  s.run = [this] { this->close(); };
  s.tip = "Close";
  // in a first row: [its own buttons] [gear, full size, X], the name is in the row (leadIn).
  // A bar: [NAME] [on/off, presets] ......... [its own buttons] [A, B] [gear, full size, X]
  if (inside) { fTools = seg(); fNameSeg = seg(); fBtnSeg = fEndSeg = fNameSeg; }
  else {
    fNameSeg = seg();
    fSide = seg();
    fSide->setHidden(true);
    View* gap = add<Quiet>();
    gap->grow();
    YGNodeStyleSetMargin(gap->node(), YGEdgeLeft, -kSplit);  // the two ends stand kSplit apart, like the groups beside each other
    fTools = seg();
    fBtnSeg = seg();
    fEndSeg = seg();
    fBtnSeg->setHidden(true);  // until it has something (addEndTool)
  }
  fTools->setHidden(true);
  fNameRoom = fNameSeg->add<NameRoom>(this);
  gear = fEndSeg->add<Piece>(Piece::Gear, std::move(g));
  sizer = fEndSeg->add<Piece>(Piece::Full, std::move(f), this);
  sizer->setHidden(true);
  shut = fEndSeg->add<Piece>(Piece::Shut, std::move(s));
}

void WinTab::setPicture(const std::string& glyph) { fPicture = glyph; invalidate(); if (View::alive(lead)) lead->invalidate(); }

void WinTab::drawPicture(SkCanvas* c, float left, float midY, SkColor ink) const {
  drawGlyph(c, glyphNamed(fPicture.empty() ? pictureOf(fName) : fPicture), {left + 7, midY}, ink, 14);
}

void WinTab::lay(View* win) {
  band = win->add<Band>();
  std::vector<View*> order{band};
  for (const auto& k : win->children()) if (k.get() != band) order.push_back(k.get());
  win->orderChildren(order);
}

// The first row, kBar high at the window's upper edge, whatever room the window keeps free around its content; what stands
// in it is no higher than a small button. A row that has something over it stays as it is.
void WinTab::thin() {
  if (!firstRow || !View::alive(firstRow) || fPlain || !parent()) return;
  float over = 0;
  for (View* v = firstRow; v != parent(); v = v->parent()) {
    if (!v->parent()) return;
    for (const auto& k : v->parent()->children()) {
      if (k.get() == v) break;
      if (!k->hidden() && YGNodeStyleGetPositionType(k->node()) != YGPositionTypeAbsolute) return;
    }
    over += padOf(v->parent()->node(), {YGEdgeTop, YGEdgeVertical, YGEdgeAll});
  }
  YGNodeRef n = firstRow->node();
  bool moved = false;
  if (std::fabs(pt(YGNodeStyleGetMargin(n, YGEdgeTop)) + over) > .1f) { YGNodeStyleSetMargin(n, YGEdgeTop, -over); moved = true; }
  if (std::fabs(pt(YGNodeStyleGetMinHeight(n)) - kBar) > .1f) {  // at least that: a row of two lines stays two
    YGNodeStyleSetMinHeight(n, kBar);
    firstRow->alignItems(1);
    YGNodeStyleSetHeightAuto(n);
    YGNodeStyleSetPadding(n, YGEdgeTop, 0);
    YGNodeStyleSetPadding(n, YGEdgeBottom, 0);
    YGNodeStyleSetFlexShrink(n, 0);
    moved = true;
  }
  for (const auto& k : firstRow->children()) {
    constexpr float most = 20;
    if (k.get() == band) continue;  // (a window that is one row)
    if (pt(YGNodeStyleGetMinHeight(k->node())) > most) { YGNodeStyleSetMinHeight(k->node(), 0); YGNodeStyleSetMaxHeight(k->node(), most); moved = true; }
    if (pt(YGNodeStyleGetHeight(k->node())) > most) { k->height(most); moved = true; }
  }
  if (moved) firstRow->relayout();
}

void WinTab::bandToRow() {  // the lighter ground is as high as the row the name is in the middle of
  if (!View::alive(band) || !parent()) return;
  const View* at = lead->hidden() && View::alive(rowRoom) ? rowRoom : lead;
  const float h = std::max(kBar, std::round(2 * (at->winRect().centerY() - parent()->winRect().top()) / std::max(.01f, parent()->winScale())));
  if (h == fBandH) return;
  fBandH = h;
  band->height(h);
  band->relayout();
}

void WinTab::leadIn(View* row) {
  lead = row->add<Lead>(this);
  fNameRoom->setHidden(true);
}

// ---- full size and folded
WinTab* WinTab::canFill() {
  fCanFill = true;
  signs();
  return this;
}

void WinTab::signs() {
  sizer->invalidate();
  const bool on = !fPlain && (fCanFill || folded());
  if (sizer->hidden() != on) return;
  sizer->setHidden(!on);
  relayout();
  refit();
  if (View::alive(rowRoom)) rowRoom->relayout();
}

bool WinTab::folded() const { if (isAway) return isAway(); const View* l = layer(); return l && l->foldTo > 0; }
bool WinTab::full() const {
  if (isFull) return isFull();
  const View* l = layer();
  return l && l->filled;
}

void WinTab::putAway() {
  if (onAway) { onAway(); signs(); return; }
  View* l = layer();
  if (!l) return;
  Window* w = window();
  if (l->foldTo > 0) { w->foldLayer(l, 0); signs(); return; }
  if (full()) fill();
  float to = kBar;
  if (fInside && View::alive(lead)) {  // the first row, with as much under it as over it
    const float k = std::max(.01f, l->winScale());
    const float top = l->winRect().top(), foot = lead->winRect().bottom();
    float at = 2 * (lead->winRect().centerY() - top);
    for (const auto& v : l->children())  // nothing of what comes next looks out under it
      if (!v->hidden() && v->winRect().height() > 0 && v->winRect().top() >= foot) at = std::min(at, v->winRect().top() - top - 1);
    to = std::max(to, std::floor(at / k));
  }
  w->foldLayer(l, to);
  signs();
}

void WinTab::fill() {
  if (!fCanFill) return;
  if (onFull) { if (folded()) window()->foldLayer(layer(), 0); onFull(!full()); }
  else if (View* l = layer()) window()->fillLayer(l, !l->filled);
  signs();
}

float WinTab::leadWidth() const {
  const std::string s = labelCase(fName);
  return kPicture + std::ceil(std::min(kMaxName, window() ? utf8::width(window()->text().inter(600, kName), s) : .62f * kName * (float)s.size()));
}

void WinTab::plain() {
  fPlain = true;
  gear->setHidden(true);
  if (View::alive(band)) band->setHidden(true);
  cursor = Cursor::Arrow;
  tip.clear();
}

void WinTab::noGear() {
  gear->setHidden(true);
  if (View::alive(rowRoom)) rowRoom->relayout();
}

Button* WinTab::addSideTool(TabTool t) {
  if (!fSide) return addTool(std::move(t));  // inside a window there is one row
  Button* b = fSide->add<Piece>(Piece::Tool, t);
  hold(b, fSide, std::move(t));
  fSide->setHidden(false);
  relayout();
  return b;
}

Button* WinTab::addEndTool(TabTool t) {
  Button* b = fBtnSeg->add<Piece>(Piece::Tool, t);
  hold(b, fBtnSeg, std::move(t));
  if (fEndSeg == fBtnSeg) {  // full size and the X stay the last ones
    std::vector<View*> order;
    for (const auto& k : fBtnSeg->children()) if (k.get() != gear && k.get() != sizer && k.get() != shut) order.push_back(k.get());
    order.push_back(gear);
    order.push_back(sizer);
    order.push_back(shut);
    fBtnSeg->orderChildren(order);
  } else {
    fBtnSeg->setHidden(false);
  }
  relayout();
  if (View::alive(rowRoom)) rowRoom->relayout();
  return b;
}

Button* WinTab::addGearTool(TabTool t) {
  Button* b = fEndSeg->add<Piece>(Piece::Tool, t);  // the gear stands in fEndSeg
  hold(b, fEndSeg, std::move(t));
  std::vector<View*> order;
  for (const auto& k : fEndSeg->children()) {
    if (k.get() == gear) order.push_back(b);
    if (k.get() != b) order.push_back(k.get());
  }
  fEndSeg->orderChildren(order);
  relayout();
  return b;
}

Button* WinTab::addTool(TabTool t) {
  Button* b = fTools->add<Piece>(Piece::Tool, t);
  hold(b, fTools, std::move(t));
  fTools->setHidden(false);
  relayout();
  if (View::alive(rowRoom)) rowRoom->relayout();
  return b;
}

std::string WinTab::shown(float* w) const {
  std::string s = labelCase(fName);
  if (!window()) { if (w) *w = .62f * kName * (float)s.size(); return s; }
  const SkFont f = window()->text().inter(600, kName);
  float n = utf8::width(f, s);
  if (n > fNameMost) {
    while (!s.empty() && n > fNameMost) { utf8::pop(s); n = utf8::width(f, s + "…"); }
    s += "…";
  }
  if (w) *w = n;
  return s;
}

float WinTab::nameWidth() const {
  float w = 0;
  shown(&w);
  return std::ceil(kNameL + (fPlain ? 0 : kPicture) + w + kNameR);
}

// ---- a window too narrow for all of its buttons
void WinTab::hold(Button* b, View* seg, TabTool t) {
  if (t.comes || t.there) b->setHidden(true);  // fit() shows it
  if (t.goes && !t.folds && !more) {
    TabTool m{"More", tabIconMore, [this] {
                if (!window() || !more) return;
                const SkRect r = more->winRect();
                openMenu(*window(), moreItems(), {r.left(), r.bottom() + 6}, layer());
              }, "What this window has no room for"};
    m.lit = [this] {  // something in there is switched on
      for (const Held& h : fHeld) if (h.t.goes && !h.t.folds && h.t.lit && !out(h, fStep) && (!h.t.there || h.t.there()) && h.t.lit()) return true;
      return false;
    };
    more = fTools->add<Piece>(Piece::Tool, std::move(m));
    more->setHidden(true);
  }
  fHeld.push_back({b, seg, std::move(t)});
  if (more) {  // it stands at the end of the window's own buttons
    std::vector<View*> order;
    for (const auto& k : fTools->children()) if (k.get() != more) order.push_back(k.get());
    order.push_back(more);
    fTools->orderChildren(order);
  }
}

bool WinTab::out(const Held& h, int step) const {
  return (!h.t.there || h.t.there()) && step >= h.t.comes && !(h.t.goes && step >= h.t.goes);
}

int WinTab::lastStep() const {
  int n = nameGoes;
  for (const Held& h : fHeld) n = std::max({n, h.t.goes, h.t.briefAt, h.t.comes});
  return n;
}

float WinTab::needAt(int step, float name) const {
  float tools = 0, side = 0, ends = 0;
  const float last = kSign * (1 + !sizer->hidden() + !gear->hidden());  // the gear, full size and the X
  bool gone = false;
  for (const Held& h : fHeld) {
    if (!out(h, step)) { gone = gone || (h.t.goes && !h.t.folds && (!h.t.there || h.t.there())); continue; }
    const float v = h.t.briefAt ? (step >= h.t.briefAt ? h.t.brief : h.t.wide) : pt(YGNodeStyleGetWidth(h.b->node()));
    (h.seg == fTools ? tools : h.seg == fSide ? side : ends) += v;
  }
  if (gone) tools += kGlyph;
  if (fInside) {  // the name is in the window's row
    ends += last;
    if (!lead) ends += name;
    return std::ceil(ends + (tools > 0 ? tools + (ends > 0 ? kInset : 0) : 0));
  }
  float w = last;
  for (float v : {nameGoes && step >= nameGoes ? 0 : name, side, tools, ends}) if (v > 0) w += kSplit + v;
  return std::ceil(w);
}

float WinTab::fullWidth() const {
  const float most = std::exchange(const_cast<WinTab*>(this)->fNameMost, kMaxName);  // not the name as it is shortened now
  const float w = needAt(0, nameWidth());
  const_cast<WinTab*>(this)->fNameMost = most;
  return w;
}

float WinTab::leastWidth() const { return needAt(lastStep(), std::min(nameWidth(), kNameL + kPicture + 24 + kNameR)); }

void WinTab::fit(float room) {
  if (fInside || room <= 0) return;
  fRoom = room;
  fNameMost = kMaxName;
  const float name = nameWidth();
  const int last = lastStep();
  int n = 0;
  while (n < last && needAt(n, name) > room) ++n;
  if (const float over = needAt(n, name) - room; over > 0) fNameMost = std::max(24.f, name - kNameL - kPicture - kNameR - over);
  fStep = n;
  auto show = [](View* v, bool on) { if (v->hidden() == on) v->setHidden(!on); };
  bool gone = false;
  for (Held& h : fHeld) {
    const TabTool& t = h.t;
    if (t.briefAt) static_cast<Piece*>(h.b)->setBrief(n >= t.briefAt);
    if (t.goes || t.comes || t.there) show(h.b, out(h, n));
    gone = gone || (t.goes && !t.folds && !out(h, n) && (!t.there || t.there()));
  }
  if (more) show(more, gone);
  if (last > 0)
    for (View* s : {fTools, fSide}) {
      bool any = false;
      for (const auto& k : s->children()) any = any || !k->hidden();
      show(s, any);
    }
  if (nameGoes) show(fNameSeg, n < nameGoes);
  if (const float w = nameWidth(); w != fNameWas) { fNameWas = w; fNameRoom->relayout(); invalidate(); }
}

void WinTab::laidOut() {  // what changes here is laid out on the same or the next frame
  if (!fInside) { fit(bounds().width()); return; }
  thin();
  if (!lead || !View::alive(lead) || !parent()) return;  // in line with the name, wherever the window's row has it
  const float k = parent()->winScale(), top = std::round(((lead->hidden() && View::alive(rowRoom) ? rowRoom : lead)->winRect().centerY() - parent()->winRect().top()) / std::max(.01f, k) - kH / 2);
  if (std::fabs(top - pt(YGNodeStyleGetPosition(node(), YGEdgeTop))) < .5f) { bandToRow(); return; }
  YGNodeStyleSetPosition(node(), YGEdgeTop, top);
  bandToRow();
  relayout();
}

std::vector<MenuItem> WinTab::moreItems() const {
  std::vector<MenuItem> m;
  for (const Held& h : fHeld) {
    const TabTool& t = h.t;
    if (!t.goes || t.folds || out(h, fStep) || (t.there && !t.there())) continue;
    MenuItem i{t.say.empty() ? t.name : t.say, t.run};
    i.tip = t.tip;
    i.check = t.lit || t.square;
    i.checked = t.lit ? t.lit() : t.square ? t.square() : false;
    if (t.icon) i.icon = [f = t.icon](SkCanvas* c, SkPoint at, SkColor ink) { f(c, SkRect::MakeXYWH(at.x() - 8, at.y() - 8, 16, 16), ink); };
    m.push_back(std::move(i));
    if (t.also) for (MenuItem& k : t.also()) m.push_back(std::move(k));
  }
  return m;
}

void WinTab::setName(const std::string& n) {
  if (n == fName) return;
  fName = n;
  refit();
  fNameRoom->relayout();
  if (View::alive(rowRoom)) rowRoom->relayout();  // the room in the first row follows
  if (lead && View::alive(lead)) { lead->relayout(); lead->invalidate(); }
  invalidate();
}

void WinTab::paint(SkCanvas* c, const Ctx& x) {
  const Theme& th = x.th;
  if (fPlain) {  // over a clip: its pieces on a ground of their own
    const float k = ctlCorner(3);
    const SkColor g = ground ? ground() : th.flat ? th.panel : th.panel2;
    for (const View* s : {fTools, fNameSeg}) {
      if (s->hidden()) continue;
      const SkRect r = s->frame().makeOutset(kPad, 0);
      c->drawRect(r.makeInset(k, 0), solid(g));  // a box first: the layout check takes it as covering what lies under it
      c->drawRRect(SkRRect::MakeRectXY(r, k, k), solid(g));
    }
  }
  if (lead || fNameSeg->hidden()) return;
  const SkRect N = fNameRoom->frame().makeOffset(fNameSeg->frame().left(), fNameSeg->frame().top());
  if (!fPlain) drawPicture(c, N.left() + kNameL, N.centerY(), th.accent);
  utf8::draw(c, shown(nullptr), N.left() + kNameL + (fPlain ? 0 : kPicture), N.centerY() + kName * .363f, x.text.inter(600, kName), solid(fPlain ? th.lab : th.ink));
}

void WinTab::settings(SkPoint at) {
  if (onGear) onGear(at);
  else openMenuAt(at);
}

bool WinTab::pointer(const PointerEvent& e, SkPoint) { return !fPlain && titlePress(e); }

bool WinTab::titlePress(const PointerEvent& e) {
  if (e.kind == PointerEvent::Down && e.button == 0 && e.clicks == 2) {  // one click is the window's: it moves
    if (fCanFill && !folded()) fill(); else putAway();
    return true;
  }
  if (e.button != 1 || (e.kind != PointerEvent::Down && e.kind != PointerEvent::Up)) return false;
  if (e.kind == PointerEvent::Up) settings({e.x, e.y});
  return true;
}

View* WinTab::layer() const {
  View* v = parent();
  while (v && v->parent()) v = v->parent();
  return v && window() && window()->hasLayer(v) ? v : nullptr;
}

std::vector<MenuItem> WinTab::menu() {
  std::vector<MenuItem> m;
  if (fOwn) m = fOwn();
  if (!m.empty()) m.push_back({"-"});
  Window* w = window();
  View* top = layer();
  if (fCanFill && !folded()) m.push_back({full() ? "Own size" : "Full size", [this] { if (View::alive(this)) fill(); }});
  if (onAway || top) m.push_back({folded() ? "Unfold" : "Fold to title", [this] { if (View::alive(this)) putAway(); }});
  if (w && top) {
    MenuItem back{"Back to its first place", [w, top] { w->homeLayer(top); }};
    back.disabled = !w->layerMoved(top);
    m.push_back(std::move(back));
    std::vector<View*> rest;
    for (View* l : w->layers()) if (l != top && (winTabOf(l) || l->describe() == "Analyser")) rest.push_back(l);  // the analyser has no title
    MenuItem others{"Close the other windows", [w, rest] {
      for (View* l : rest) if (w->hasLayer(l)) w->shut(l);  // each by its own way out
    }};
    others.disabled = rest.empty();
    m.push_back(std::move(others));
  }
  m.push_back({"Close", [this] { if (View::alive(this)) this->close(); }});
  return m;
}

void WinTab::openMenuAt(SkPoint at) { if (window()) openMenu(*window(), menu(), at, layer()); }  // from its window: a pop-up stays open under its own menu

namespace {
WinTab* put(View* win, View* row, bool inside, const std::string& name, std::function<void()> close, std::function<std::vector<MenuItem>()> own) {
  if (!close) close = [win] { if (win->window()) win->window()->closeLayer(win); };
  WinTab* t = win->add<WinTab>(name, std::move(close), std::move(own), inside);
  if (const std::string g = glassIdOf(name); !g.empty()) win->setGlass(g);
  if (win->winId.empty() && win->describe().empty()) win->winId = name;  // its remembered place keeps the name it had
  win->setCornerRadius(kWindowCorner);  // every window has the theme's window corner on all four corners
  t->lay(win);
  if (inside) {
    t->leadIn(row ? row : win);
    if (row) {
      t->firstRow = row;
      std::vector<View*> order{t->lead};
      for (const auto& k : row->children()) if (k.get() != t->lead) order.push_back(k.get());
      row->orderChildren(order);
      t->rowRoom = row->add<TabRoom>(t, win);
      t->thin();
    } else {
      YGNodeStyleSetPositionType(t->lead->node(), YGPositionTypeAbsolute);
      YGNodeStyleSetPosition(t->lead->node(), YGEdgeLeft, WinTab::kEnds + kNameL);
      YGNodeStyleSetPosition(t->lead->node(), YGEdgeTop, (WinTab::kBar - WinTab::kH) / 2);
    }
  } else {
    const float top = padOf(win->node(), {YGEdgeTop, YGEdgeVertical, YGEdgeAll}), side = padOf(win->node(), {YGEdgeLeft, YGEdgeHorizontal, YGEdgeAll});
    if (side > WinTab::kEnds + kNameL) {  // the name and the X in line with what is under them
      YGNodeStyleSetPosition(t->node(), YGEdgeLeft, side - kNameL);
      YGNodeStyleSetPosition(t->node(), YGEdgeRight, side - (kSign - 8) / 2);
    }
    YGNodeStyleSetPadding(win->node(), YGEdgeTop, WinTab::kBar + std::min(top, 4.f));  // the content begins under the bar
  }
  return t;
}
}  // namespace

WinTab* addWinTab(View* win, View* row, const std::string& name, std::function<void()> close, std::function<std::vector<MenuItem>()> own) {
  return put(win, row, true, name, std::move(close), std::move(own));
}

WinTab* addFloatPill(View* win, const std::string& name, std::function<void()> close, std::function<std::vector<MenuItem>()> own) {
  return put(win, nullptr, false, name, std::move(close), std::move(own));
}

PillButton::PillButton(std::string name, std::function<void()> click, bool arrow) : Button("", std::move(click)), fName(std::move(name)), fArrow(arrow) {
  fLabel->setHidden(true);
  glows = false;
  outset = 0;
  padding(0);
  YGNodeStyleSetMinHeight(node(), 0);
  width(wide(nullptr)).height(WinTab::kH);
}

float PillButton::wide(const TextKit* text) const {
  const std::string s = labelCase(fName);
  const float w = text ? utf8::width(text->inter(600, kPill), s) : .62f * kPill * (float)s.size();
  return std::ceil(kPad + kNameL + w + (fArrow ? 15 : kNameL) + kPad);
}

void PillButton::onlyArrow(float w, float h) {
  fTab = fSized = true;
  width(w).height(h);
}

void PillButton::setOpen(bool o) {
  if (o == fOpen) return;
  fOpen = o;
  if (!hovered()) fTurn = 0;  // under the pointer it goes on showing what the next click does
  invalidate();
}

void PillButton::hoverChanged() {
  invalidate();
  if (!fArrow || fTab || !window()) return;
  fLast = now();
  animate();  // only while the arrow turns
}

bool PillButton::tick(double t) {
  const float want = hovered() ? 1.f : 0.f, step = (float)std::clamp(t - fLast, 0., .05) / .12f;
  fLast = t;
  const float was = fTurn;
  fTurn = want > fTurn ? std::min(want, fTurn + step) : std::max(want, fTurn - step);
  if (fTurn != was) invalidate();
  return fTurn != want;
}

void PillButton::paint(SkCanvas* c, const Ctx& x) {
  const Theme& th = x.th;
  if (!fSized) {  // its width from the real font, once
    fSized = true;
    if (const float w = wide(&x.text); std::fabs(w - bounds().width()) > .5f) { width(w); relayout(); }
  }
  const SkRect b = bounds();
  const SkColor bright = th.light ? th.ink : SK_ColorWHITE;
  if (fTab) {  // grown out of what stands under it: round only at the top, a thin line on three sides (Ilja's pick, 28 Dec 2026)
    const SkRect r = SkRect::MakeLTRB(.5f, .5f, b.right() - .5f, b.bottom() + 4);
    SkAutoCanvasRestore keep(c, true);
    c->clipRect(b);
    c->drawRRect(SkRRect::MakeRectXY(r, 4, 4), solid(hovered() ? th.strip : apartBody(th)));
    SkPaint edge = line(apartEdge(th), 1);
    c->drawRRect(SkRRect::MakeRectXY(r, 4, 4), edge);
    const float d = fOpen ? 1.6f : -1.6f;
    SkPathBuilder p;
    p.moveTo(b.centerX() - 3.4f, b.centerY() - d).lineTo(b.centerX(), b.centerY() + d).lineTo(b.centerX() + 3.4f, b.centerY() - d);
    SkPaint st = line(hovered() ? bright : th.ink, 1.5f);
    st.setStrokeJoin(SkPaint::kRound_Join);
    c->drawPath(p.detach(), st);
    return;
  }
  if (hovered()) patch(c, b, withAlpha(bright, fPressed ? .16f : .08f));
  const SkColor ink = hovered() ? bright : th.lab;
  utf8::draw(c, labelCase(fName), b.left() + kPad + kNameL, b.centerY() + kPill * .363f, x.text.inter(600, kPill), solid(ink));
  if (!fArrow) return;
  // down = open, right = closed. Over it the arrow shows where a click takes it: closed, it turns up (the click opens
  // it upwards); open, it stays down (the click folds it away downwards)   (Ilja, 23 Dec 2026)
  const float rest = fOpen ? 90.f : 0.f, other = fOpen ? 90.f : -90.f, e = fTurn * fTurn * (3 - 2 * fTurn);
  c->save();
  c->translate(b.right() - kPad - 4.5f, b.centerY());
  c->rotate(rest + (other - rest) * e);
  SkPathBuilder p;
  p.moveTo(-1.6f, -3.2f).lineTo(1.8f, 0).lineTo(-1.6f, 3.2f);
  SkPaint st = line(ink, 1.5f);
  st.setStrokeJoin(SkPaint::kRound_Join);
  c->drawPath(p.detach(), st);
  c->restore();
}

WinTab* winTabOf(View* win) {
  if (!win || win->hidden()) return nullptr;
  if (WinTab* t = win->asWinTab()) return t;
  for (auto& k : win->children()) if (WinTab* t = winTabOf(k.get())) return t;
  return nullptr;
}

}  // namespace fn::ui
