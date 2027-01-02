// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the box, the ring, the green result and the hand of a tutorial (guide.h).
#include "lessons/guide.h"

#include "lessons/habits.h"

#include <cmath>

#include "core/safe_text.h"
#include "core/ui/anim.h"
#include "core/ui/face_button.h"
#include "core/ui/menu_icons.h"
#include "include/core/SkPathBuilder.h"
#include "lessons/help_ways.h"
#include "lessons/path.h"
#include "lessons/report.h"
#include "lessons/pics.h"
#include "tips/stage.h"
#include "yoga/Yoga.h"

namespace fn::lessons {

using namespace fn::ui;

namespace {
constexpr float kBox = 490, kMap = 148, kGap = 32;  // the gap holds the arrow
constexpr float kLine = 1.9f, kRing = 4, kShort = 6;  // the line around box and arrow, the ring's distance, where the arrow stops before it
constexpr double kPoint = 2.4;         // the pointing hand moves twice
constexpr double kSlide = .4;           // seconds; a long way takes up to half as long again, and the arrow going first a quarter

float ease(float p) { p = std::clamp(p, 0.f, 1.f); return p < .5f ? 4 * p * p * p : 1 - std::pow(2 - 2 * p, 3.f) / 2; }
float mix(float a, float b, float t) { return a + (b - a) * t; }
SkPoint mix(SkPoint a, SkPoint b, float t) { return {mix(a.x(), b.x(), t), mix(a.y(), b.y(), t)}; }

// The arrow: it grows out of the side of the box and ends in a round point at `t`. It starts at the nearest place inside the
// box, so while the box slides it wanders around the corners by itself. Empty when the point is inside the box.
SkPath arrowOf(const SkRect& b, SkPoint t) {
  if (b.contains(t.x(), t.y())) return SkPath();
  const float ix = std::min(34.f, b.width() / 2), iy = std::min(34.f, b.height() / 2);
  const SkPoint r{std::clamp(t.x(), b.left() + ix, b.right() - ix), std::clamp(t.y(), b.top() + iy, b.bottom() - iy)};
  SkPoint d = t - r;
  const float all = d.length();
  if (all < 3) return SkPath();
  float u = 1;  // how far along the way the box ends
  if (d.x() > 0) u = std::min(u, (b.right() - r.x()) / d.x());
  if (d.x() < 0) u = std::min(u, (b.left() - r.x()) / d.x());
  if (d.y() > 0) u = std::min(u, (b.bottom() - r.y()) / d.y());
  if (d.y() < 0) u = std::min(u, (b.top() - r.y()) / d.y());
  const SkPoint e{r.x() + d.x() * u, r.y() + d.y() * u};
  const float len = all * (1 - u);
  if (len < 2) return SkPath();
  d.scale(1 / all);
  const SkPoint n{-d.y(), d.x()};
  const float wide = std::min(30.f, .4f * (std::fabs(n.x()) * b.width() + std::fabs(n.y()) * b.height()));
  auto at = [&](float along, float side) { return SkPoint{e.x() + d.x() * along + n.x() * side, e.y() + d.y() * along + n.y() * side}; };
  const float back = -std::min(1.f, 2 * std::fabs(d.x() * d.y())) * wide - 1, point = std::min(4.5f, len / 2);
  auto foot = [&](float side) {  // never beside the box
    SkPoint q = at(back, side);
    if (std::fabs(d.y()) <= .9f) q.fY = std::clamp(q.y(), b.top() + 7, b.bottom() - 7);
    if (std::fabs(d.x()) <= .9f) q.fX = std::clamp(q.x(), b.left() + 7, b.right() - 7);
    return q;
  };
  SkPathBuilder p;
  p.moveTo(foot(-wide)).quadTo(at(len * .2f, -wide * .66f), at(len - point, -3.4f)).quadTo(at(len + 1, 0), at(len - point, 3.4f)).quadTo(at(len * .2f, wide * .66f), foot(wide)).close();
  return p.detach();
}

// the box has its place, its clicks and its corner, and nothing to paint: Guide::paint draws box and arrow as one shape
class Body : public Box {
 public:
  Body() : Box(Box::Panel2, kWindowCorner, false) {}
  void paint(SkCanvas*, const Ctx&) override {}
};

SkPaint fillOf(SkColor c) { SkPaint p; p.setAntiAlias(true); p.setColor(c); return p; }
SkPaint lineOf(SkColor c, float w) { SkPaint p = fillOf(c); p.setStyle(SkPaint::kStroke_Style); p.setStrokeWidth(w); p.setStrokeCap(SkPaint::kRound_Cap); p.setStrokeJoin(SkPaint::kRound_Join); return p; }
void tickIn(SkCanvas* c, const SkRect& r, SkColor col, float w = 1.6f) {
  SkPathBuilder b;
  b.moveTo(r.left() + r.width() * .27f, r.top() + r.height() * .53f).lineTo(r.left() + r.width() * .44f, r.top() + r.height() * .69f).lineTo(r.left() + r.width() * .74f, r.top() + r.height() * .33f);
  c->drawPath(b.detach(), lineOf(col, w));
}

}  // namespace

// one step in the list at the side: its picture (a green tick when it is done) and its name; the one now stands in the accent
class StepRow : public View {
 public:
  StepRow(Guide* g, int at, const PartDef& d) : fG(g), fAt(at), fIcon(glyphNamed(d.icon)) {
    row().alignItems(1).height(30);
    YGNodeStyleSetPadding(node(), YGEdgeLeft, 31);
    YGNodeStyleSetPadding(node(), YGEdgeRight, 5);
    cursor = Cursor::Point;
    fL = add<Label>(d.title, 2, Label::Custom);
    fL->snug();
    fL->shrink(1);
    fL->colorFn = [this](const Theme& t) { return fNow ? inkOn(t.accent) : hovered() ? t.ink : t.lab; };
  }
  void set(bool done, bool now) {
    if (done == fDone && now == fNow) return;
    fDone = done;
    fNow = now;
    fL->setWeight(now ? 600 : 400);
    fL->refresh();
    invalidate();
  }
  void hoverChanged() override { fL->refresh(); invalidate(); }
  void paint(SkCanvas* c, const Ctx& x) override {
    if (fNow) c->drawRRect(SkRRect::MakeRectXY(bounds(), ctlCorner(4), ctlCorner(4)), fillOf(x.th.accent));
    const SkPoint m{16, bounds().height() / 2};
    const SkColor col = fNow ? inkOn(x.th.accent) : fDone ? x.th.ok : hovered() ? x.th.ink : x.th.lab;
    if (fDone) tickIn(c, SkRect::MakeXYWH(m.x() - 9, m.y() - 9, 18, 18), col, 2);
    else drawGlyph(c, fIcon, m, col, 15);
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down && e.button == 0) return true;
    if (e.kind == PointerEvent::Up && bounds().contains(p.x(), p.y())) { fG->goTo(fAt); return true; }
    return e.kind == PointerEvent::Up;
  }
  std::string describe() const override { return fL->text(); }

 private:
  Guide* fG;
  int fAt;
  Glyph fIcon;
  Label* fL;
  bool fDone = false, fNow = false;
};

// under the step it is at: one of its actions
class ActRow : public View {
 public:
  ActRow(Guide* g, int at, const char* title) : fG(g), fAt(at) {
    row().alignItems(1).height(21);
    YGNodeStyleSetPadding(node(), YGEdgeLeft, 31);
    YGNodeStyleSetPadding(node(), YGEdgeRight, 3);
    cursor = Cursor::Point;
    fL = add<Label>(title, 1, Label::Custom);
    fL->snug();
    fL->shrink(1);
    fL->colorFn = [this](const Theme& t) { return fNow || hovered() ? t.ink : t.lab; };
  }
  void set(bool done, bool now) {
    if (done == fDone && now == fNow) return;
    fDone = done;
    fNow = now;
    fL->refresh();
    invalidate();
  }
  void hoverChanged() override { fL->refresh(); invalidate(); }
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkPoint m{20, bounds().height() / 2};
    if (fDone) tickIn(c, SkRect::MakeXYWH(m.x() - 7, m.y() - 7, 14, 14), x.th.ok, 1.8f);
    else if (fNow) c->drawCircle(m, 3.5f, fillOf(x.th.accent));
    else c->drawCircle(m, 3, lineOf(x.th.mut, 1.2f));
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down && e.button == 0) return true;
    if (e.kind == PointerEvent::Up && bounds().contains(p.x(), p.y())) { fG->jumpTo(fAt); return true; }
    return e.kind == PointerEvent::Up;
  }
  std::string describe() const override { return fL->text(); }

 private:
  Guide* fG;
  int fAt;
  Label* fL;
  bool fDone = false, fNow = false;
};

// what an action does, as a small film: twice when its turn comes, again when the pointer comes to it, else it stands
class Card : public View {
  class Pic : public View {
   public:
    explicit Pic(const char* check) : fCheck(check) { screen = true; }
    bool hitSelf(SkPoint) const override { return false; }
    void run(int times) {
      if (standing() || !window()) return;
      fTimes = times;
      fT0 = -1;
      fOn = true;
      animate();
    }
    void rest() { if (fOn) { fOn = false; invalidate(); } }
    bool runs() const { return fOn; }
    void dim(bool d) { if (d != fDim) { fDim = d; invalidate(); } }
    bool tick(double now) override {
      if (!fOn) return false;
      if (fT0 < 0) fT0 = now;
      const double t = (now - fT0) / kRound;
      fP = std::min(1., (t - std::floor(t)) * kRound / kFilm);
      if (t >= fTimes) fOn = false;
      invalidate();
      return fOn;
    }
    void stilled() override { fOn = false; }
    void paint(SkCanvas* c, const Ctx& x) override {
      const SkRect b = bounds();
      const float q = std::max(0.f, ctlCorner(5) - 1);
      const SkVector r[4] = {{q, q}, {q, q}, {0, 0}, {0, 0}};
      SkRRect g;
      g.setRectRadii(b, r);
      c->drawRRect(g, fillOf(x.th.well));
      const float k = std::min((b.width() - 6) / kPicW, (b.height() - 6) / kPicH);
      const SkRect in = SkRect::MakeXYWH((b.width() - kPicW * k) / 2, (b.height() - kPicH * k) / 2, kPicW * k, kPicH * k);
      if (fDim) c->saveLayerAlphaf(&b, .5f); else c->save();
      c->clipRect(b);
      c->translate(in.left(), in.top());
      c->scale(k, k);
      drawPic(c, x, fCheck, fOn ? fP : kPicRest, pixelScale() * k);
      c->restore();
    }

   private:
    static constexpr double kFilm = 2.6, kRound = 3.2;  // seconds: how long it moves, and with the pause after it
    std::string fCheck;
    int fTimes = 0;
    double fT0 = -1, fP = kPicRest;
    bool fOn = false, fDim = true;
  };

 public:
  Card(Guide* g, int at, int no, const StepDef& d, int of) : fG(g), fAt(at), fNo(no) {
    const float w = of == 1 ? 316.f : 153.5f;
    width(w).height((of == 1 ? 100.f : of == 2 ? 88.f : 62.f) + 27).padding(1);
    cursor = Cursor::Point;
    outset = 3;
    fPic = add<Pic>(d.check);
    fPic->grow();
    View* foot = add<View>();
    foot->row().alignItems(1).height(25);
    YGNodeStyleSetPadding(foot->node(), YGEdgeLeft, of == 1 ? 9 : 28);
    YGNodeStyleSetPadding(foot->node(), YGEdgeRight, 5);
    fNumber = of > 1;
    fL = foot->add<Label>(d.title, 2, Label::Custom, 600);
    fL->snug();
    fL->shrink(1);
    fL->colorFn = [this](const Theme& t) { return fNow || hovered() ? t.ink : t.lab; };
  }
  void set(bool done, bool now) {
    if (done == fDone && now == fNow) return;
    fDone = done;
    fNow = now;
    fPic->dim(!now);
    if (!now) fPic->rest();
    fL->refresh();
    invalidate();
  }
  void run() { fPic->run(2); }
  void rest() { fPic->rest(); }
  bool runs() const { return fPic->runs(); }
  void hoverWithin(bool in) override { if (in && !fPic->runs()) fPic->run(1); }
  void hoverChanged() override { fL->refresh(); invalidate(); }
  void paint(SkCanvas* c, const Ctx& x) override {
    const float q = ctlCorner(5);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), q, q), fillOf(x.th.flat ? x.th.panel2 : x.th.panel));
  }
  void paintOver(SkCanvas* c, const Ctx& x) override {
    const float q = ctlCorner(5);
    if (fNow) c->drawRRect(SkRRect::MakeRectXY(bounds().makeOutset(.5f, .5f), q, q), lineOf(fDone ? x.th.ok : x.th.accent, 2));
    else c->drawRRect(SkRRect::MakeRectXY(bounds().makeInset(.5f, .5f), q, q), lineOf(x.th.line, 1));
    if (!fNumber) return;
    const SkPoint m{15, bounds().height() - 13.5f};
    const SkColor col = fDone ? x.th.ok : fNow ? x.th.accent : x.th.mut;
    c->drawCircle(m, 8, fillOf(col));
    if (fDone) { tickIn(c, SkRect::MakeXYWH(m.x() - 8, m.y() - 8, 16, 16), inkOn(col), 1.8f); return; }
    const SkFont f = x.text.inter(700, 10.5f);
    const std::string n = std::to_string(fNo);
    utf8::draw(c, n, m.x() - utf8::width(f, n) / 2, m.y() + 3.8f, f, fillOf(inkOn(col)));
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down && e.button == 0) return true;
    if (e.kind == PointerEvent::Up && bounds().contains(p.x(), p.y())) { fG->jumpTo(fAt); return true; }
    return e.kind == PointerEvent::Up;
  }
  std::string describe() const override { return "Picture: " + fL->text(); }

 private:
  Guide* fG;
  Pic* fPic;
  Label* fL;
  int fAt, fNo;
  bool fDone = false, fNow = false, fNumber = false;
};

// how much of it is there: fields that fill, or the green part to reach and the value
class Bar : public View {
 public:
  Bar() { height(14); }
  void set(const Meter& m, bool ok) { if (m == fM && ok == fOk) return; fM = m; fOk = ok; invalidate(); }
  bool hitSelf(SkPoint) const override { return false; }
  void paint(SkCanvas* c, const Ctx& x) override {
    const Theme& t = x.th;
    const float w = bounds().width(), y = 3, h = 8;
    const SkColor rest = withAlpha(t.ink, .16f);
    auto part = [&](float a, float b, SkColor col) { c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(a, y, b, y + h), 2, 2), fillOf(col)); };
    if (fM.n > 0) {
      const float one = (w + 3) / (float)fM.n;
      for (int k = 0; k < fM.n; ++k) part(one * (float)k, one * (float)(k + 1) - 3, k < fM.at ? (fOk ? t.ok : t.accent) : rest);
      return;
    }
    part(0, w, rest);
    part(w * std::clamp(fM.a, 0.f, 1.f), w * std::clamp(fM.b, 0.f, 1.f), t.ok);
    const float at = 2 + (w - 4) * fM.v;
    const SkRRect mark = SkRRect::MakeRectXY(SkRect::MakeLTRB(at - 2, 0, at + 2, 14), 2, 2);
    c->drawRRect(mark, lineOf(t.flat ? t.panel : t.panel2, 3));
    c->drawRRect(mark, fillOf(t.ink));
  }

 private:
  Meter fM;
  bool fOk = false;
};

// "Map": the window in small, with a mark where the thing is
class MapView : public View {
 public:
  MapView() { height(124); }
  // `land`: what is known to the eye (the bar with Play, the track headers)
  void set(const SkRect& at, SkSize window, std::vector<SkRect> land) { if (at == fAt && window == fWin && land == fLand) return; fAt = at; fWin = window; fLand = std::move(land); invalidate(); }
  SkRect at() const { return fAt; }
  bool hitSelf(SkPoint) const override { return false; }
  void paint(SkCanvas* c, const Ctx& x) override {
    const Theme& t = x.th;
    if (fWin.width() < 1 || fWin.height() < 1) return;
    const float k = std::min(bounds().width() / fWin.width(), bounds().height() / fWin.height());
    const SkRect w = SkRect::MakeXYWH((bounds().width() - fWin.width() * k) / 2, (bounds().height() - fWin.height() * k) / 2, fWin.width() * k, fWin.height() * k);
    c->drawRRect(SkRRect::MakeRectXY(w, 4, 4), fillOf(t.well));
    auto small = [&](const SkRect& r) { return SkRect::MakeXYWH(w.left() + r.left() * k, w.top() + r.top() * k, std::max(2.f, r.width() * k), std::max(2.f, r.height() * k)); };
    for (auto& r : fLand) c->drawRRect(SkRRect::MakeRectXY(small(r), 1.5f, 1.5f), fillOf(withAlpha(t.ink, .2f)));
    c->drawRRect(SkRRect::MakeRectXY(w, 4, 4), lineOf(t.line, 1));
    if (fAt.isEmpty()) return;
    SkRect m = small(fAt);
    m = SkRect::MakeXYWH(m.left(), m.top(), std::max(6.f, m.width()), std::max(6.f, m.height()));
    c->drawRRect(SkRRect::MakeRectXY(m.makeOutset(4, 4), 5, 5), lineOf(withAlpha(t.accent, .3f), 6));
    c->drawRRect(SkRRect::MakeRectXY(m, 2, 2), fillOf(t.accent));
  }
  std::string describe() const override { return "Map of window"; }

 private:
  SkRect fAt = SkRect::MakeEmpty();
  SkSize fWin{0, 0};
  std::vector<SkRect> fLand;
};

// step before, next step: the right one lights up when everything here is done
class Arrow : public Button {
 public:
  Arrow(bool on, std::function<void()> go) : Button("", std::move(go)), fOnward(on) {
    width(32).height(30);
    menuMark = glows = false;
    label()->setHidden(true);
  }
  void set(const std::string& says, bool lit) { if (says != fSays || lit != fLit) { fSays = says; tip = says; fLit = lit; invalidate(); } }
  bool lit() const { return fLit; }
  void paint(SkCanvas* c, const Ctx& x) override {
    const Theme& t = x.th;
    const float q = ctlCorner(4), k = fOnward ? 1 : -1;
    const SkColor back = fLit ? t.ok : t.flat ? t.panel2 : t.panel;
    c->drawRRect(SkRRect::MakeRectXY(bounds(), q, q), fillOf(back));
    if (hovered() && enabled()) c->drawRRect(SkRRect::MakeRectXY(bounds(), q, q), fillOf(withAlpha(t.ink, .12f)));
    const SkPoint m{bounds().centerX(), bounds().centerY()};
    SkPathBuilder b;
    b.moveTo(m.x() - 3 * k, m.y() - 6).lineTo(m.x() + 3 * k, m.y()).lineTo(m.x() - 3 * k, m.y() + 6);
    c->drawPath(b.detach(), lineOf(fLit ? inkOn(t.ok) : enabled() ? t.ink : t.dis, 2.2f));
  }
  std::string describe() const override { return fSays; }

 private:
  bool fOnward, fLit = false;
  std::string fSays;
};

namespace {
// "Show me": the pointer that will do it
class HandButton : public FaceButton {
 public:
  using FaceButton::FaceButton;
 protected:
  void picture(SkCanvas* c, SkPoint centre, SkColor) override { tips::drawHand(c, Cursor::Arrow, {centre.x() - 4, centre.y() - 7}, .8f, pixelScale()); }
};

class Shut : public Button {
 public:
  explicit Shut(std::function<void()> go) : Button("", std::move(go)) { width(24).height(22); tip = "Close"; menuMark = false; label()->setHidden(true); YGNodeStyleSetMinHeight(node(), 22); }
  void paint(SkCanvas* c, const Ctx& x) override {
    if (hovered()) c->drawRRect(SkRRect::MakeRectXY(bounds(), ctlCorner(5), ctlCorner(5)), fillOf(withAlpha(x.th.ink, .1f)));
    const SkPoint m{bounds().centerX(), bounds().centerY()};
    const SkPaint p = lineOf(hovered() ? x.th.ink : x.th.lab, 1.4f);
    c->drawLine(m.x() - 4, m.y() - 4, m.x() + 4, m.y() + 4, p);
    c->drawLine(m.x() + 4, m.y() - 4, m.x() - 4, m.y() + 4, p);
  }
  std::string describe() const override { return "Close tutorial"; }
};
}  // namespace

Guide::Guide(Runner& r) : R(r) {
  ownSize = wholeWindow = true;
  movable = false;
  onTop = stays = true;
  dimsUnder = false;
  outset = 0;
  winId = "tutorial";
  fBox = add<Body>();
  fBox->width(kBox).row().alignItems(3);
  YGNodeStyleSetPositionType(fBox->node(), YGPositionTypeAbsolute);
  fBox->alpha = 0;  // until it has its place
  // at the side: the steps, and the arrows at their foot
  fMap = fBox->add<View>();
  fMap->width(kMap).padding(10, 8);
  fMap->shrink(0);
  fName = fMap->add<Label>("", 1, Label::Mut, 600);
  fName->snug();
  YGNodeStyleSetMargin(fName->node(), YGEdgeLeft, 4);
  YGNodeStyleSetMargin(fName->node(), YGEdgeBottom, 6);
  fSteps = fMap->add<View>();
  fSteps->gap(2);
  fMap->add<View>()->grow();
  fArrows = fMap->add<View>();
  fArrows->row().justify(3);
  YGNodeStyleSetMargin(fArrows->node(), YGEdgeTop, 9);
  fBack = fArrows->add<Arrow>(false, [this] { act(Back); });
  fNext = fArrows->add<Arrow>(true, [this] { act(Next); });
  // beside it: the pictures, the words, the buttons
  View* m = fBox->add<View>();
  m->grow();
  m->shrink(1);
  m->padding(11, 13).gap(6);
  View* t = m->add<View>();
  t->row().alignItems(1).gap(6);
  fTick = t->add<Label>("✓", 4, Label::Custom, 700);
  fTick->colorFn = [](const Theme& th) { return th.ok; };
  fTitle = t->add<Label>("", 4, Label::Ink, 600);
  fTitle->grow();
  fTitle->oneLine();
  fWays = t->add<View>();  // the arrows between explanations: the same step, said another way. They never move it on
  fWays->row().alignItems(1).gap(2);
  fWays->shrink(0);
  auto small = [&](bool on, Do a) {
    Arrow* q = fWays->add<Arrow>(on, [this, a] { act(a); });
    q->width(22).height(22);
    YGNodeStyleSetMinHeight(q->node(), 22);
    q->set(on ? "Explain another way" : "Way before", false);
  };
  small(false, WayBack);
  fWay = fWays->add<Label>("", 1, Label::Mut, 600);
  fWay->snug();
  small(true, WayOn);
  fLike = fWays->add<Button>("Like", [this] { act(Prefer); });  // teach mode: "explain it like this"
  fLike->glows = false;
  fLike->menuMark = false;
  t->add<Shut>([this] { act(Close); });
  fCards = m->add<View>();
  fCards->row().wrap().gap(9);
  YGNodeStyleSetMargin(fCards->node(), YGEdgeBottom, 2);
  fHow = m->add<Label>("", 2, Label::Lab);
  fHow->lines(3);
  fBridge = m->add<Label>("", 2, Label::Mut);  // the term tied to what they know (path.h)
  fBridge->lines(6);
  fPoints = m->add<View>();
  fPoints->gap(5);
  for (int k = 0; k < 3; ++k) fPoint[k] = fPoints->add<Label>("", 2, Label::Ink);
  fMapView = m->add<MapView>();
  fWhere = m->add<Label>("", 2, Label::Lab);
  fAsk = m->add<View>();  // "Still lost": the four ways to be lost, or the answer
  fAsk->gap(5);
  fSays = fAsk->add<Label>("", 2, Label::Ink);
  fSays->lines(4);
  fSay = m->add<TextField>("", "Say it in your own words", 320);  // teach mode, at the end
  fSay->onChange = [this](const std::string& s) { sayBack(R, s); };
  fBar = m->add<Bar>();
  fLive = m->add<Label>("", 2, Label::Custom);
  fLive->colorFn = [this](const Theme& th) { return R.ok ? th.ok : th.accent; };
  fLive->lines(2);
  m->add<View>()->grow();
  fRow = m->add<View>();
  fRow->row().gap(6).alignItems(1);
  YGNodeStyleSetMinHeight(fRow->node(), 28);
  YGNodeStyleSetMargin(fRow->node(), YGEdgeTop, 4);
  auto as = [&](Button* q, bool lit = false) {
    q->glows = false;
    q->menuMark = false;
    q->setOn(lit);
    return q;
  };
  auto b = [&](const char* text, Do a, bool lit = false) { return as(fRow->add<Button>(text, [this, a] { act(a); }), lit); };
  fShow = as(fRow->add<HandButton>(FaceButton::Key, "select", "Show me", [this] { act(Show); }));
  fDoIt = as(fRow->add<FaceButton>(FaceButton::Key, "wand", "Do it for me", [this] { act(DoIt); }));
  fLost = b("Still lost?", AskLost);
  fHelp = b("Help", Help);
  fStop = b("Stop", Stop);
  fGoOn = b("Go on", GoOn, true);  // "Pause after" was reached: this, or the X
  fThen = fRow->add<Label>("", 2, Label::Custom);
  fThen->oneLine();
  fThen->colorFn = [](const Theme& th) { return th.ok; };
  fList = b("Tutorials", List);
  fAlone = b("Try alone", Alone);
  fTake = b("Take away", Take);
  fKeep = b("Keep", Keep, true);
  fMore = b("", More, true);
  auto q = [&](const char* text, Do a) { return as(fAsk->add<Button>(text, [this, a] { act(a); })); };
  fAskFor[0] = q("Can't find it", AskFind);
  fAskFor[1] = q("Can't hear it", AskHear);
  fAskFor[2] = q("What's that word?", AskWord);
  fAskFor[3] = q("Mine looks different", AskView);
  fAskChat = q("Ask a question", AskChat);
  fFix = q("", AskFix);
  fFix->setOn(true);
  fAskBack = q("Back to step", AskOff);
}
Guide::~Guide() {
  if (R.guide != this) return;
  R.guide = nullptr;  // closed with all windows: the tutorial is over
  R.les = nullptr;
  R.ended = false;
  R.hand.on = false;
}

void Guide::open(Runner& r) {
  ui::Window& W = r.app.ui();
  Guide* was = r.guide;
  auto g = std::make_unique<Guide>(r);
  Guide* p = g.get();
  r.guide = p;
  if (was) {  // it goes on from where the one before stands
    p->fAt = p->fTo = was->fAt;
    p->fSeen = was->fSeen;
    p->fSide = was->fSide;
    p->fWas = was->fWas;
    W.closeLayer(was);
  }
  W.openLayer(std::move(g), {0, 0}, false, false);
  p->refresh();
  p->wakeAt(W.now());
  if (r.hand.on) p->animate();
}

// ---- keys: the window under it has them, as if it were not here
ui::View* Guide::below() const {
  bool past = false;
  const std::vector<View*> L = window()->layers();
  for (auto it = L.rbegin(); it != L.rend(); ++it) {
    if (*it == this) { past = true; continue; }
    if (!past || window()->isNotice(*it) || *it == window()->tooltip()) continue;
    return window()->behindOver(*it) ? nullptr : *it;
  }
  return nullptr;
}
bool Guide::key(const KeyEvent& e) {
  if (e.key == Key::Escape && R.hand.on) { act(Stop); return true; }
  View* b = below();
  if (!b) return false;
  if (b->key(e)) return true;
  if (e.key == Key::Escape && !b->stays) { window()->closeLayer(b); return true; }
  return false;
}
bool Guide::text(const TextEvent& e) { View* b = below(); return b && b->text(e); }
bool Guide::ownsSpace() const { View* b = below(); return b && b->ownsSpace(); }

// ---- the words
namespace {
std::string withKeys(AppCore& app, std::string s) {  // {file.export} = its key now
  for (size_t a; (a = s.find('{')) != std::string::npos;) {
    const size_t b = s.find('}', a);
    if (b == std::string::npos) break;
    const std::string id = s.substr(a + 1, b - a - 1), key = app.frame().cmds.keyText(id);
    const frame::CommandDef* d = app.frame().cmds.find(id);
    s.replace(a, b - a + 1, !key.empty() ? key : d ? "\"" + d->title + "\"" : id);
  }
  return s;
}
std::string wayOf(Runner& R, const Place& p) {
  if (!p.way.empty()) return p.way;
  if (!p.type.empty()) return "Type " + p.type;
  switch (p.act) {
    case Place::Twice: case Place::Draw: return "Double-click";
    case Place::Right: return "Right-click";
    case Place::Sweep: return "Right-drag";
    case Place::Keys: {
      std::string s;
      for (auto& id : p.keys) if (const std::string k = R.app.frame().cmds.keyText(id); !k.empty()) s += (s.empty() ? "" : ", then ") + k;
      return s;
    }
    default: return "";
  }
}
}  // namespace

void Guide::build() {
  fFor = R.les;
  fCardsOf = fRan = -1;
  fSteps->clearChildren();
  fRows.clear();
  fActs.clear();
  for (size_t k = 0; k < R.les->parts.size(); ++k) {
    const PartDef& p = R.les->parts[k];
    fRows.push_back(fSteps->add<StepRow>(this, (int)k, p));
    for (int i = p.from; i < p.end; ++i) fActs.push_back(fSteps->add<ActRow>(this, i, R.les->steps[(size_t)i].title));
  }
}
void Guide::words() {
  if (fFor != R.les) build();
  auto role = [this](Label::Role r) { if (r != fRole) { fRole = r; fHow->setRole(r); } };  // only what changed is drawn again: this runs seven times a second
  const bool busy = R.hand.on, end = R.ended, film = R.filmAdded(), ask = end && !R.answered && (film || !R.added().empty());
  const std::vector<PartDef>& parts = R.les->parts;
  const int at = R.les->partAt(R.i), last = (int)parts.size() - 1;
  const PartDef& part = parts[(size_t)at];
  const bool through = R.partDone(at);
  const int round = roundOf(R.les->id);
  fName->setText(round ? std::to_string(round) + " · " + R.les->title : std::string(R.les->title));
  for (int k = 0; k <= last; ++k) {
    const PartDef& p = parts[(size_t)k];
    const bool open = !end && k == at;
    fRows[(size_t)k]->set(R.partDone(k), open);
    for (int i = p.from; i < p.end; ++i) {
      fActs[(size_t)i]->setHidden(!open || p.acts.size() < 2);
      fActs[(size_t)i]->set(R.did.count(i) > 0, open && i == R.i);
    }
  }
  fArrows->setHidden(end);
  fBack->setEnabled(at > 0);
  fBack->set("Step before", false);
  fNext->set(at == last ? "Finish" : "Next step", through && !busy);
  fCards->setHidden(end);
  if (!end) {
    if (fCardsOf != at) {
      fCardsOf = at;
      fRan = -1;
      fCards->clearChildren();
      fPics.clear();
      for (int i = part.from; i < part.end; ++i) fPics.push_back(fCards->add<Card>(this, i, i - part.from + 1, R.les->steps[(size_t)i], part.end - part.from));
    }
    for (int i = part.from; i < part.end; ++i) fPics[(size_t)(i - part.from)]->set(R.did.count(i) > 0, i == R.i);
    Card* c = fPics[(size_t)(R.i - part.from)];
    if (busy) c->rest();  // the hand does the real thing: one thing moves at a time
    else if (fRan != R.i && !fSlides && fSeen) { fRan = R.i; if (!R.ok) c->run(); }
  }
  const StepDef& st = R.step();
  fTick->setHidden(end ? !R.finished : !through);
  if (end) {
    const size_t n = R.added().size();
    fTitle->setText(R.finished ? "Done" : "Tutorial closed");
    fHow->setText(ask ? (film ? std::string("It added practice film") + (n ? " and " + std::to_string(n) + (n == 1 ? " track" : " tracks") : "") + " to your song. Keep " + (n ? "them?" : "it?") : n == 1 ? "It added one track to your song. Keep it?" : "It added " + std::to_string(n) + " tracks to your song. Keep them?")
                  : R.answered ? (R.kept ? "What it added stays in your song." : "What it added is gone. Undo brings it back.") : "Every step stays in your song.");
    role(Label::Lab);
    fLive->setHidden(true);
    fBar->setHidden(true);
  } else {
    fTitle->setText(part.title);
    const bool first = !fPlace.first.empty() && !R.ok;
    fHow->setText(first ? fPlace.first : withKeys(R.app, st.body));
    role(first ? Label::Ink : Label::Lab);
    const std::string l = R.live(st.check);
    const Meter m = R.meter(fPlace, l);
    fBar->set(m, R.ok);
    fBar->setHidden(!m);
    fLive->setText(R.shows() ? "Watch the hand. It is put back after this" : (R.turn && !R.ok ? "Your turn · " : "") + l);
    fLive->setHidden(fLive->text().empty());
    if (R.ok != fLiveOk) { fLiveOk = R.ok; fLive->refresh(); }
  }
  const LessonDef* more = end && !ask && R.finished ? nextOf(R.les->id) : nullptr;
  fShow->setHidden(end || R.ok || busy || !st.fix);
  fDoIt->setHidden(end || R.ok || busy || !st.fix);
  fStop->setHidden(end || !busy);
  fThen->setHidden(end || busy || !through || !R.ok);
  fThen->setText(at == last ? "All steps done" : std::string("Done. Then: ") + parts[(size_t)at + 1].title);
  fKeep->setHidden(!ask);
  fTake->setHidden(!ask);
  fList->setHidden(!end || ask);
  fMore->setHidden(!more);
  if (more) fMore->setText(std::string("Next: ") + more->title);
  this->more();
}
void Guide::more() {
  const bool end = R.ended, ask = end && !R.answered && (R.filmAdded() || !R.added().empty());
  const Explain* e = end ? nullptr : explainOf(R);
  const bool quiet = e && R.alone, asks = e && !quiet && R.lost != LostNone;
  const int w = e && !quiet && !asks ? R.way : (int)Picture;
  fWays->setHidden(!e || quiet || asks);
  fWay->setText(wayName(w));
  fPoints->setHidden(w != Steps);
  fMapView->setHidden(w != Map && !(asks && R.lost == LostFind));
  const bool map = !fMapView->hidden();
  fWhere->setHidden(!map);
  if (map) {
    const SkSize W = window()->size();
    std::vector<SkRect> land;
    if (const SkRect p = barPlace(R, "transport.play").r; !p.isEmpty()) land.push_back(SkRect::MakeLTRB(6, p.top(), W.width() - 6, p.bottom()));
    for (size_t k = 0; R.S() && k < R.S()->tracks.size(); ++k)
      if (const SkRect h = headPlace(R, (int)k, -1).r; !h.isEmpty()) land.push_back(h);
    fMapView->set(fPlace.r, W, land);
    const SkRect& r = fPlace.r;
    const char* v = r.centerY() < W.height() / 3 ? "top" : r.centerY() > W.height() * 2 / 3 ? "bottom" : "middle";
    const char* h = r.centerX() < W.width() / 3 ? "left" : r.centerX() > W.width() * 2 / 3 ? "right" : "centre";
    fWhere->setText(r.isEmpty() ? "" : std::string("Look: ") + v + " of window, " + h);
    if (std::string(v) == "middle" && std::string(h) == "centre") fWhere->setText("Look: middle of window");
  }
  fAsk->setHidden(!asks);
  fLost->setHidden(!e || quiet || asks || R.ok || R.hand.on);
  const bool dim = !end && !asks && R.faded();
  fHelp->setHidden(!(quiet && !R.ok) && !dim);
  const int round = roundOf(R.les->id);
  const bool teach = teaching(R);
  fLike->setHidden(!teach);
  fLike->setOn(teach && preferred(R));
  fSay->setHidden(!(teach && end && R.finished && !ask));
  fAlone->setHidden(!(end && R.finished && !ask && round >= 1 && std::string(R.les->goal) != "Mixing" && std::string(R.les->goal) != "Arranging" && std::string(R.les->id) != "lm.saveExport"));
  std::string bridge = end || quiet || asks ? "" : bridgeFor(R.step().check, R.app.frame().prefs.text("you.knows"));
  // a beginner's own sentence, kept as a card (report.h), at the start of its tutorial
  if (!end && !quiet && !asks && R.les && R.i == 0)
    if (const std::string card = cardOf(R.app, R.les->id); !card.empty()) bridge = "A beginner said: \u201c" + card + "\u201d";
  fBridge->setText(bridge);
  fBridge->setHidden(bridge.empty());
  if (e && w == Steps) {
    const char* lines[3] = {e->find, e->act, e->hear};
    for (int k = 0; k < 3; ++k) fPoint[k]->setText(std::to_string(k + 1) + (k == 0 ? "  Find: " : k == 1 ? "  Do: " : "  Hear: ") + lines[k]);
  }
  if (e && w != Picture) { fCards->setHidden(true); fHow->setHidden(true); }
  else fHow->setHidden(false);
  if (e && w == Hand) {
    fHow->setHidden(false);
    fHow->setText(R.hand.on ? "Watch the hand. Then your turn." : "Hand showed it. Now you.");
  }
  if (asks) {
    for (auto* l : {static_cast<View*>(fCards), static_cast<View*>(fHow), static_cast<View*>(fPoints), static_cast<View*>(fBar), static_cast<View*>(fLive)}) l->setHidden(true);
    fShow->setHidden(true);
    fDoIt->setHidden(true);
    fTick->setHidden(true);
    const bool which = R.lost == LostAsk;
    fTitle->setText(which ? "What is wrong?" : "Still lost");
    fWhere->setHidden(R.lost != LostFind);
    for (auto* b : fAskFor) b->setHidden(!which);
    fAskChat->setHidden(!which || !R.app.ai());
    fSays->setHidden(which);
    fSays->setText(R.lostSays);
    fFix->setHidden(which || R.lostButton.empty());
    fFix->setText(R.lostButton);
  }
  if (quiet) {  // only what to do, and whether it is done
    fTitle->setText(e->goal);
    fCards->setHidden(true);
    fHow->setText(R.ok ? "You did it." : "Help is hidden. Do it on your own.");
    fShow->setHidden(true);
    fDoIt->setHidden(true);
    fBar->setHidden(true);
    fLive->setHidden(true);
  }
  if (dim) {  // they did it twice before: the words stay, the pictures and marks wait
    fCards->setHidden(true);
    fLost->setHidden(true);
  }
  const bool rest = !end && R.resting;
  fGoOn->setHidden(!rest);
  if (rest) {  // one line and two ways out: Go on, or the X
    for (auto* v : {static_cast<View*>(fCards), static_cast<View*>(fPoints), static_cast<View*>(fMapView), static_cast<View*>(fWhere), static_cast<View*>(fAsk), static_cast<View*>(fBar), static_cast<View*>(fLive), static_cast<View*>(fBridge), static_cast<View*>(fWays), static_cast<View*>(fThen)}) v->setHidden(true);
    for (auto* b : {fShow, fDoIt, fStop, fLost, fHelp}) b->setHidden(true);
    fTitle->setText(std::to_string(R.sitting) + " done");
    fHow->setHidden(false);
    fHow->setText("Go on, or close with X. Your place is kept.");
  }
  if (end && R.tried && R.finished && !ask) fHow->setText(R.helped ? "Done. Help was used " + std::to_string(R.helped) + (R.helped == 1 ? " time." : " times.") : "You did it all without help.");
}

// ---- where everything stands
SkRect Guide::chipRect() const {
  if (fChip.empty() || fPlace.r.isEmpty() || R.ok || R.alone || R.faded()) return SkRect::MakeEmpty();
  const float w = 6.6f * (float)fChip.size() + 16;
  const SkSize s = window()->size();
  float x = fPlace.r.right() + 9, y = fPlace.r.centerY() - 10;
  if (!fPlace.around.isEmpty()) x = fPlace.around.right() + 6;  // beside the menu, not over it
  if (x + w > s.width() - 6) x = std::min(fPlace.r.left(), fPlace.around.isEmpty() ? 1e9f : fPlace.around.left()) - 9 - w;
  return SkRect::MakeXYWH(std::max(4.f, x), std::clamp(y, 4.f, std::max(4.f, s.height() - 24)), w, 20);
}
SkRect Guide::reach() const {
  SkRect r = fPlace.r;
  for (auto& g : fPlace.ghost) r.join(g);
  r.join(chipRect());
  r.join(fPlace.around);
  return r;
}
SkRect Guide::handRect() const { return R.hand.on ? SkRect::MakeXYWH(R.hand.at.x() - 24, R.hand.at.y() - 24, 56, 60) : SkRect::MakeEmpty(); }

void Guide::stand() {
  const SkRect f = fBox->frame();
  const float w = f.width(), h = f.height();
  if (w < 10 || h < 10) { fFresh = window()->now(); return; }
  const SkSize W = window()->size();
  const SkRect keep = reach(), screen = SkRect::MakeLTRB(7, 7, W.width() - 7, W.height() - 7);
  struct Spot { SkRect r; char side; };
  std::vector<Spot> L;
  auto put = [&](float x, float y, char s) { L.push_back({SkRect::MakeXYWH(std::round(x), std::round(y), w, h), s}); };
  if (!fPlace.r.isEmpty() && !R.alone) {
    const SkRect t = keep;
    const SkPoint grip = this->grip();
    const float ax = std::clamp(grip.x() - w / 2, 8.f, std::max(8.f, W.width() - w - 8)), ay = std::clamp(grip.y() - h / 2, 8.f, std::max(8.f, W.height() - h - 8));
    std::string order = "brla";
    if (t.top() > W.height() * .55f) order = "arlb";                                       // the bars and devices at the foot: above them
    else if (t.width() < 260 && t.left() < W.width() * .35f && t.top() > 90) order = "rbal";  // the headers: beside them
    if (fSide) order.insert(order.begin(), fSide);                                         // where it stands, as long as it can
    for (float gap : {kGap, kGap * .6f}) for (char s : order) {  // closer rather than away from it
      if (s == 'b') put(ax, t.bottom() + gap, s);
      if (s == 'a') put(ax, t.top() - gap - h, s);
      if (s == 'r') put(t.right() + gap, ay, s);
      if (s == 'l') put(t.left() - gap - w, ay, s);
    }
  } else if (!fStands.isEmpty() && !R.alone) {
    put(fStands.left(), std::min(fStands.top(), W.height() - h - 8), 0);
  }
  put(W.width() - w - 14, W.height() - h - 60, 0);
  put(14, W.height() - h - 60, 0);
  put(W.width() - w - 14, 50, 0);
  put(14, 50, 0);
  const Spot* best = nullptr;
  for (auto& s : L)
    if (screen.contains(s.r) && !(s.r.makeOutset(4, 4)).intersects(keep.isEmpty() ? SkRect::MakeXYWH(-9, -9, 1, 1) : keep)) { best = &s; break; }
  if (!best) {  // it is everywhere: the corner that hides least of it
    float least = 1e9f;
    for (size_t k = L.size() - 4; k < L.size(); ++k) {
      SkRect over = L[k].r.makeOutset(4, 4), on = over;
      const float a = (over.intersect(keep) ? over.width() * over.height() : 0) + (on.intersect(fPlace.r) ? 1e6f : 0);
      if (a < least) { least = a; best = &L[k]; }
    }
  }
  const bool shown = fBox->alpha > 0, moved = best->r != fStands || !shown, other = W != fWas;
  fSide = R.alone ? 0 : best->side;
  fWas = W;
  if (moved) {
    fStands = best->r;
    YGNodeStyleSetPosition(fBox->node(), YGEdgeLeft, fStands.left());
    YGNodeStyleSetPosition(fBox->node(), YGEdgeTop, fStands.top());
    fBox->alpha = 1;
    fBox->relayout();
  }
  aim(other && fSeen);
}

// ---- the slide
SkPoint Guide::grip() const {
  const SkRect& r = fPlace.r;
  if (fPlace.hold.x() >= 0) return fPlace.hold;
  return {fPlace.act != Place::Drag && r.width() > 140 ? r.left() + 60 : r.centerX(), r.centerY()};
}
// just before the ring, and before a green result or a menu that lies between
SkPoint Guide::tipAt(const SkRect& b) const {
  if (!fSide || fPlace.r.isEmpty()) return {b.centerX(), b.centerY()};
  const SkPoint g = grip();
  SkRect r = fPlace.r.makeOutset(kRing, kRing);
  const bool upright = fSide == 'a' || fSide == 'b';
  auto past = [&](const SkRect& o) {
    if (o.isEmpty() || (upright ? g.x() < o.left() - 8 || g.x() > o.right() + 8 : g.y() < o.top() - 8 || g.y() > o.bottom() + 8)) return;
    r.join(o);
  };
  for (auto& o : fPlace.ghost) past(o);
  past(chipRect());
  past(fPlace.around);
  if (fSide == 'b') return {g.x(), std::min(r.bottom() + kShort, b.top() - 3)};
  if (fSide == 'a') return {g.x(), std::max(r.top() - kShort, b.bottom() + 3)};
  if (fSide == 'r') return {std::min(r.right() + kShort, b.left() - 3), g.y()};
  return {std::max(r.left() - kShort, b.right() + 3), g.y()};
}
void Guide::aim(bool jump) {
  Look to;
  to.box = fStands;
  to.ring = R.alone || R.faded() ? SkRect::MakeEmpty() : fPlace.r;
  to.tip = R.faded() ? SkPoint{fStands.centerX(), fStands.centerY()} : tipAt(fStands);  // inside the box = no arrow
  if (fSeen && to == fTo) return;
  auto way = [](SkPoint a, SkPoint b) { return SkPoint::Distance(a, b); };
  const float d = std::max(way({to.box.centerX(), to.box.centerY()}, {fTo.box.centerX(), fTo.box.centerY()}), way(to.tip, fTo.tip));
  if (!fSeen || jump || Tween::instant || (!fSlides && d < (fStep == R.i ? 30 : 2))) {  // the thing itself moved a little (the song scrolls): it stays at it
    fStep = R.i;
    fSeen = true;
    fSlides = false;
    fTo = to;
    show(to);
  } else if (d < 30) {
    fTo = to;  // on its way already
    show(fAt);  // fStands is new: it stays where it is seen
  } else {
    fStep = R.i;
    fFrom = fAt;
    if (fSlides) fFrom.ring = slid() < .5f ? fFrom.ring : fTo.ring;
    fTo = to;
    fSlides = true;
    fGo = -1;
    fSecs = kSlide * (.8 + .5 * std::min(1.f, d / 700)) * 1.25;
    show(fFrom);
    animate();
  }
}
float Guide::slid() const { return !fSlides ? 1.f : fGo < 0 ? 0.f : (float)std::clamp((fNow - fGo) / fSecs, 0., 1.); }
bool Guide::glide(double now) {
  if (!fSlides) return false;
  for (const View* v = window()->captured(); v; v = v->parent())
    if (v == fBox) {  // the mouse is down on one of its buttons: it waits, so the click counts
      if (fGo >= 0) fGo += now - fNow;
      fNow = now;
      return true;
    }
  if (fGo < 0) fGo = now;  // the first picture after a rest starts the clock
  fNow = now;
  const float p = slid();
  if (p >= 1 || Tween::instant) { fSlides = false; show(fTo); return false; }
  const float e = ease((p - .3f) / .7f), first = ease(p / .55f);
  Look l = fTo;
  const SkPoint q = mix({fFrom.box.left(), fFrom.box.top()}, {fTo.box.left(), fTo.box.top()}, e);
  l.box.offsetTo(q.x(), q.y());
  l.tip = mix(fFrom.tip, fTo.tip, first);
  show(l);
  return true;
}
void Guide::show(const Look& l) {
  if (quietView(R.app) && !(l == fAt)) invalidate();  // the dim has its holes elsewhere now
  fAt = l;
  const float k = std::max(1.f, pixelScale());
  const SkPoint off{std::round((l.box.left() - fStands.left()) * k) / k, std::round((l.box.top() - fStands.top()) * k) / k};
  invalidate(fDrew);
  if (off != scrollOff) { scrollOff = off; relayout(); }  // the box moves as it is: nothing is measured again
  fDrew = shape();
  invalidate(fDrew);
  if (!fFrom.ring.isEmpty()) invalidate(fFrom.ring.makeOutset(12, 12));
  if (!fPlace.r.isEmpty()) invalidate(reach().makeOutset(16, 16));
}
SkRect Guide::shape() const {
  SkRect r = SkRect::MakeXYWH(fAt.box.left(), fAt.box.top(), fStands.width(), fStands.height());
  r.join(SkRect::MakeXYWH(fAt.tip.x() - 1, fAt.tip.y() - 1, 2, 2));
  return r.makeOutset(14, 14);
}

void Guide::refresh() {
  if (!R.les || !window()) return;
  Place p = R.ended ? Place{} : R.place();
  // nothing to point at behind a dialog, and nothing to open first for a step that is right already
  if (!p.r.isEmpty() && window()->dialogOpen() && !window()->viewUnder({p.r.centerX(), p.r.centerY()}, this)) p = Place{};
  if (R.ok && !p.first.empty()) p = Place{};
  if (!(p == fPlace)) {
    invalidate(reach().makeOutset(16, 16));
    fPlace = p;
    fChip = p.goal.empty() ? wayOf(R, p) : p.goal;
    if (quietView(R.app)) invalidate();
    invalidate(reach().makeOutset(16, 16));
    fFresh = window()->now();
  }
  words();
  const SkSize s{fBox->frame().width(), fBox->frame().height()};
  if (s != fSized) { fSized = s; fFresh = window()->now(); }
  stand();
  if (window()->now() - fFresh < .3) animate();
}

bool Guide::tick(double now) {
  if (!R.les) return false;
  const bool more = glide(now);
  if (R.hand.on) {
    const SkRect was = fHandWas;
    R.handStep(now);
    if (!R.les || R.guide != this) return false;
    fHandWas = handRect();
    if (!was.isEmpty()) invalidate(was);
    if (!fHandWas.isEmpty()) invalidate(fHandWas);
    if (!R.hand.on) refresh();
    return true;
  }
  if (!fHandWas.isEmpty()) { invalidate(fHandWas); fHandWas = SkRect::MakeEmpty(); }
  const bool shows = points() && now - R.since < .6 + kPoint;
  const bool dim = R.faded();
  if (shows || (fHandWas.isEmpty() && points())) invalidate(reach().makeOutset(48, 48));
  if (dim != fDim) { fDim = dim; invalidate(); fFresh = now; }
  if (now - fFresh >= .3) return more || shows;
  refresh();
  return true;
}

void Guide::wake(double now) {
  const Do a = fDo;
  const int j = fJump, to = fPart;
  fDo = None;
  fJump = fPart = -1;
  Runner& r = R;
  if (!r.les || r.guide != this) return;
  AppCore& app = r.app;
  switch (a) {  // some of them close this: only r and app from there on
    case Close: lessons::close(); break;
    case Back: lessons::backPart(); break;
    case Next: lessons::nextPart(); break;
    case Show: lessons::showMe(); break;
    case DoIt: lessons::doIt(); break;
    case Stop: r.stopHand(); break;
    case Keep: case Take: lessons::keep(a == Keep); break;
    case List: lessons::end(); openList(app); return;
    case More:
      if (const LessonDef* l = nextOf(r.les->id)) { const std::string id = l->id; lessons::start(id, resumeAt(id)); return; }
      break;
    case WayBack: lessons::setWay(lessons::way() - 1); break;
    case WayOn: lessons::setWay(lessons::way() + 1); break;
    case AskLost: lessons::lost(LostAsk); break;
    case AskOff: lessons::lost(LostNone); break;
    case AskFind: lessons::lost(LostFind); break;
    case AskHear: lessons::lost(LostHear); break;
    case AskWord: lessons::lost(LostWord); break;
    case AskView: lessons::lost(LostView); break;
    case AskFix: lessons::lostFix(); break;
    case Alone: lessons::tryAlone(); return;
    case Help: lessons::wantHelp(); break;
    case Prefer: preferWay(r); break;
    case AskChat: lessons::lost(LostChat); break;
    case GoOn:
      r.resting = false;
      r.sitting = 0;
      if (const int k = r.nextHere(); k >= 0) lessons::jump(k); else lessons::nextPart();
      break;
    case None: break;
  }
  if (!r.les || r.guide != this) return;
  if (j >= 0) lessons::lookAt(j);
  if (to >= 0) lessons::toPart(to);
  r.pass();
  if (!r.les || r.guide != this) return;
  // a window that was opened over it: in front of that one again. A menu closes by itself
  ui::Window* W = window();
  bool above = false, past = false;
  for (View* l : W->layers()) {
    if (past && !W->isNotice(l) && l != W->tooltip()) above = true;
    if (l == this) past = true;
  }
  if (above && (!W->menuOpen(this) || !fPlace.around.isEmpty())) { open(r); return; }  // the row of a menu it shows: in front of that
  wakeAt(now + .15);
}

// ---- the marks
void Guide::paint(SkCanvas* c, const Ctx& x) {
  const Theme& t = x.th;
  const float at = slid(), old = std::clamp(1 - at / .4f, 0.f, 1.f), in = fSlides ? std::clamp((at - .6f) / .4f, 0.f, 1.f) : 1;
  const float q = ctlCorner(7);
  auto ringAt = [&](const SkRect& r, SkColor col) {
    c->drawRRect(SkRRect::MakeRectXY(r.makeOutset(kRing, kRing), q, q), lineOf(withAlpha(col, .22f), 7));
    c->drawRRect(SkRRect::MakeRectXY(r.makeOutset(kRing, kRing), q, q), lineOf(col, 2));
  };
  // "Quiet view": everything but the thing and the box is dimmed. Only a picture: every press still goes through
  if (quietView(R.app) && !R.ended && !R.resting && !R.alone && !R.faded() && !fPlace.r.isEmpty() && fBox->alpha > 0 && !window()->menuOpen(this)) {
    c->save();
    auto hole = [&](const SkRect& r) { if (!r.isEmpty()) c->clipRRect(SkRRect::MakeRectXY(r.makeOutset(kRing + 5, kRing + 5), q, q), SkClipOp::kDifference, true); };
    hole(fPlace.r);
    for (auto& g : fPlace.ghost) hole(g);
    hole(chipRect());
    hole(fPlace.around);
    const float k = fBox->cornerRadius();
    c->clipRRect(SkRRect::MakeRectXY(fBox->winRect(), k, k), SkClipOp::kDifference, true);
    c->drawRect(bounds(), fillOf(SkColorSetARGB(t.light ? 70 : 120, 0, 0, 0)));
    c->restore();
  }
  // the ring fades over: out at the thing before, in at the next one
  auto faded = [&](const SkRect& around, float a) { const SkRect all = around.makeOutset(16, 16); c->saveLayerAlphaf(&all, a); };
  if (fSlides && old > 0 && !fFrom.ring.isEmpty()) { faded(fFrom.ring, old); ringAt(fFrom.ring, t.accent); c->restore(); }
  if (!fPlace.r.isEmpty() && in > 0 && !R.alone && !R.faded()) {
    if (in < 1) faded(reach(), in);
    const SkColor col = R.ok ? t.ok : t.accent;
    for (auto& g : fPlace.ghost) {
      const float r = std::min(3.f, g.height() / 3);
      c->drawRRect(SkRRect::MakeRectXY(g, r, r), fillOf(withAlpha(t.ok, .3f)));
      c->drawRRect(SkRRect::MakeRectXY(g.makeInset(.75f, .75f), r, r), lineOf(t.ok, 1.5f));
    }
    if (fPlace.zoneA >= 0 && fPlace.zoneB > fPlace.zoneA && !R.ok) {
      const SkRect& r = fPlace.dial.isEmpty() ? fPlace.r : fPlace.dial;
      const float a = std::clamp(fPlace.zoneA, 0.f, 1.f), b = std::clamp(fPlace.zoneB, 0.f, 1.f);
      const SkPaint p = lineOf(t.ok, 3);
      if (r.width() > 2.2f * r.height()) c->drawLine(r.left() + r.width() * a, r.bottom() + 1, r.left() + r.width() * b, r.bottom() + 1, p);
      else if (r.height() > 2.2f * r.width()) c->drawLine(r.right() + 1, r.bottom() - r.height() * a, r.right() + 1, r.bottom() - r.height() * b, p);
      else {
        const float k = std::min(r.width(), r.height()) / 2 + 2.5f;
        c->drawArc(SkRect::MakeLTRB(r.centerX() - k, r.centerY() - k, r.centerX() + k, r.centerY() + k), 135 + 270 * a, 270 * (b - a), false, p);
      }
    }
    ringAt(fPlace.r, col);
    if (const SkRect k = chipRect(); !k.isEmpty()) {
      const SkColor back = fPlace.goal.empty() ? t.accent : t.ok;  // how to press it, or the number it should reach
      c->drawRRect(SkRRect::MakeRectXY(k, 5, 5), fillOf(back));
      const SkFont f = x.text.inter(600, 11.5f);
      utf8::draw(c, fChip, k.centerX() - utf8::width(f, fChip) / 2, k.centerY() + 4, f, fillOf(inkOn(back)));
    }
    if (in < 1) c->restore();
  }
  // box and arrow, one shape: a fat line around both, then both filled over it, so no line is left between them
  if (fBox->alpha <= 0 || !fSeen) return;
  const float k = fBox->cornerRadius();
  const SkRect b = fBox->winRect();
  const SkRRect box = SkRRect::MakeRectXY(b, k, k);
  const SkPath arrow = arrowOf(b, fAt.tip);
  auto both = [&](const SkPaint& p) { c->drawRRect(box, p); if (!arrow.isEmpty()) c->drawPath(arrow, p); };
  both(lineOf(SkColorSetARGB(t.light ? 36 : 72, 0, 0, 0), 13));
  both(lineOf(R.ok || (R.ended && R.finished) ? t.ok : t.accent, 2 * kLine));
  both(fillOf(t.flat ? t.panel : t.panel2));
  // the steps stand on a darker ground, with the round corners of the box on their side
  const SkRect side = SkRect::MakeXYWH(b.left(), b.top(), kMap, b.height());
  const SkVector r[4] = {{k, k}, {0, 0}, {0, 0}, {k, k}};
  SkRRect map;
  map.setRectRadii(side, r);
  c->drawRRect(map, fillOf(t.light ? t.chrome : t.well));
  c->drawRect(SkRect::MakeXYWH(side.right() - 1, side.top(), 1, side.height()), fillOf(t.line));
}
// the first time somebody meets an action, a hand stands at the thing and shows the move (it does nothing)
bool Guide::points() const {
  return R.les && !R.ended && R.fade == 0 && !R.ok && !R.alone && !R.hand.on && !fSlides && !fPlace.r.isEmpty() && fPlace.first.empty() && roundOf(R.les->id);
}
void Guide::paintOver(SkCanvas* c, const Ctx& x) {
  if (points()) {
    const double t = std::max(0.0, x.now - R.since - .6);
    const float k = t < kPoint ? (float)std::fabs(std::sin(t * 3.14159265 / 1.2)) : 0.f;
    const SkPoint g = grip();
    SkPoint at = g + SkPoint{6, 8} * (1 - k);
    if (fPlace.act == Place::Drag && t < kPoint) at = g + SkPoint{fPlace.by.x() * k, fPlace.by.y() * k};
    else if (k > .85f) c->drawCircle(g, 9, lineOf(withAlpha(x.th.accent, .8f), 2));
    tips::drawHand(c, Cursor::Arrow, at, 1.2f, pixelScale());
  }
  if (!R.hand.on) return;
  const Runner::Hand& h = R.hand;
  const double dt = x.now - h.downAt;
  if (dt >= 0 && dt < .45) c->drawCircle(h.at, 6 + 14 * (float)(dt / .45), lineOf(withAlpha(x.th.accent, 1 - (float)(dt / .45)), 2.5f));
  if (h.down) c->drawCircle(h.at, 7, fillOf(withAlpha(x.th.accent, .4f)));
  tips::drawHand(c, Cursor::Arrow, h.at, 1.35f, pixelScale());
}

}  // namespace fn::lessons
