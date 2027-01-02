// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "arrange/bar_parts.h"

#include "arrange/animals.h"
#include "arrange/live_icons.h"
#include "include/core/SkPathUtils.h"

#include <algorithm>
#include <cmath>

#include "arrange/arrange.h"
#include "arrange/draw_util.h"
#include "arrange/float_glass.h"
#include "core/ui/materials.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkContourMeasure.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "yoga/Yoga.h"

namespace fn::ui {

namespace {
constexpr float kRowGap = 4;  // between two parts of the bar
float smooth(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * (3 - 2 * t); }
SkColor blend(SkColor a, SkColor b, float t) {
  auto m = [t](int x, int y) { return (int)std::lround(x + (y - x) * t); };
  return SkColorSetARGB(m(SkColorGetA(a), SkColorGetA(b)), m(SkColorGetR(a), SkColorGetR(b)), m(SkColorGetG(a), SkColorGetG(b)), m(SkColorGetB(a), SkColorGetB(b)));
}
// a chevron that points up (dir -1) or down (dir 1), its middle at (cx, cy)
void angle(SkCanvas* c, float cx, float cy, float half, float tall, int dir, SkColor col, float width = 1.5f) {
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(col);
  p.setStroke(true);
  p.setStrokeWidth(width);
  p.setStrokeCap(SkPaint::kRound_Cap);
  p.setStrokeJoin(SkPaint::kRound_Join);
  const SkPoint pts[3] = {{cx - half, cy - dir * tall / 2}, {cx, cy + dir * tall / 2}, {cx + half, cy - dir * tall / 2}};
  c->drawPath(SkPath::Polygon({pts, 3}, false), p);
}
}  // namespace

// ============================================================================================ the bar: three islands

BottomBar::BottomBar() {
  row();
  fit(1);
  alignItems(1);
  gap(kRowGap);
  height(kH);
  YGNodeStyleSetPadding(node(), YGEdgeLeft, kPad);
  YGNodeStyleSetPadding(node(), YGEdgeRight, kPad);
}

std::vector<SkRect> BottomBar::isles() const {
  if (!islands) return {SkRect::MakeWH(bounds().width(), bounds().height())};
  SkRect r[3] = {SkRect::MakeEmpty(), SkRect::MakeEmpty(), SkRect::MakeEmpty()};
  int at = 0;
  for (auto& k : children()) {
    if (k.get() == gapL || k.get() == gapR) { at = std::min(at + 1, 2); continue; }
    if (k->hidden() || k->frame().width() < 0.5f) continue;
    if (r[at].isEmpty()) r[at] = k->frame(); else r[at].join(k->frame());
  }
  std::vector<SkRect> out;
  for (const SkRect& q : r) if (!q.isEmpty()) out.push_back(SkRect::MakeLTRB(q.left() - kPad, 0, q.right() + kPad, bounds().height()));
  return out;
}

int BottomBar::isleOf(const View* part) const {
  int at = 0;
  for (auto& k : children()) {
    if (k.get() == part) return at;
    if (k.get() == gapL || k.get() == gapR) at = std::min(at + 1, 2);
  }
  return -1;
}

int BottomBar::groupOf(const View* part) const {
  for (size_t i = 0; i < groups.size(); ++i) if (std::find(groups[i].begin(), groups[i].end(), part) != groups[i].end()) return (int)i;
  return -1;  // one the user made or took out of its group: those stand together
}

std::vector<const View*> BottomBar::starts() const {
  std::vector<const View*> out;
  const View* last = nullptr;
  for (auto& k : children()) {
    if (k.get() == gapL || k.get() == gapR) { last = nullptr; continue; }
    if (k->hidden()) continue;
    if (last && groupOf(last) != groupOf(k.get())) out.push_back(k.get());
    last = k.get();
  }
  return out;
}

std::vector<float> BottomBar::lines() const {
  std::vector<float> out;
  const View* last = nullptr;
  bool gap = false;
  for (auto& k : children()) {
    if (k.get() == gapL || k.get() == gapR) { gap = true; continue; }
    if (k->hidden() || k->frame().width() < 0.5f) continue;
    if (last && (gap ? !islands : groupOf(last) != groupOf(k.get()))) out.push_back(k->frame().left() - 9);
    last = k.get();
    gap = false;
  }
  return out;
}

float BottomBar::need(const std::vector<View*>& without) const {
  float w = 2 * kPad;
  int n = 0;
  const View* last = nullptr;
  for (auto& k : children()) {
    if (k->hidden() || std::find(without.begin(), without.end(), k.get()) != without.end()) continue;
    ++n;
    if (k.get() == gapL || k.get() == gapR) { w += join(); last = nullptr; continue; }
    if (last && groupOf(last) != groupOf(k.get())) w += kApart;
    w += k->frame().width();
    last = k.get();
  }
  return w + kRowGap * std::max(0, n - 1);
}

int BottomBar::wanted() const {
  if (!mayFold) return 0;
  float room = need();
  for (auto& f : folds) if (f.on) room += f.saves;
  std::vector<View*> gone;
  float was = need();
  int c = 0;
  for (; c < (int)folds.size() && room > frame().width() + 0.5f; ++c) {
    const Fold& f = folds[(size_t)c];
    if (f.on || f.parts.empty()) { room -= f.saves; continue; }
    gone.insert(gone.end(), f.parts.begin(), f.parts.end());
    const float now = need(gone);
    room -= was - now;
    was = now;
  }
  return c;
}

// The middle island stands in the middle of the window while there is room for that: the left gap is given its width, the
// right one takes the rest.
float BottomBar::wantRoom() const {
  float w[3] = {0, 0, 0};
  int at = 0;
  const View* last = nullptr;
  for (auto& k : children()) {
    if (k.get() == gapL || k.get() == gapR) { at = std::min(at + 1, 2); last = nullptr; continue; }
    if (k->hidden()) continue;
    if (last) w[at] += kRowGap + (groupOf(last) != groupOf(k.get()) ? kApart : 0);
    w[at] += k->frame().width();
    last = k.get();
  }
  // the room it has, not the wider one it is laid out in while it is drawn smaller as a whole: with that one the gap kept the
  // width that made it too wide, and the bar stayed small after the window was wide enough again
  const float W = frame().width(), free = W - 2 * kPad - w[0] - w[1] - w[2] - 4 * kRowGap;
  if (free <= 2 * join()) return join();
  return std::clamp((W - w[1]) / 2 - kPad - w[0] - 2 * kRowGap, join(), free - join());
}

// The gap moves only when it is off by more than a pixel's rounding can make it. At an interface size that is no whole
// number of pixels (185 %) the islands' widths change by a pixel with the gap, the wish with them, and a gap that followed
// every half point went back and forth for ever: a window layout and a redraw of the bar in every frame (24 Dec 2026).
bool BottomBar::leftOff() const { return std::fabs(wantRoom() - fRoom) > 1.5f; }

bool BottomBar::tick(double) {
  const int n = wanted();
  bool changed = false;
  for (int i = (int)folds.size() - 1; i >= n; --i) if (folds[(size_t)i].on) { folds[(size_t)i].on = false; folds[(size_t)i].set(false); changed = true; }
  for (int i = 0; i < n; ++i) {
    Fold& f = folds[(size_t)i];
    if (f.on) continue;
    if (!f.parts.empty()) f.saves = need() - need(f.parts);
    f.on = true;
    f.set(true);
    changed = true;
  }
  if (std::vector<const View*> s = starts(); s != fStarts) {
    fStarts = std::move(s);
    for (auto& k : children()) YGNodeStyleSetMargin(k->node(), YGEdgeLeft, std::find(fStarts.begin(), fStarts.end(), k.get()) != fStarts.end() ? kApart : 0);
    changed = true;
  }
  if (gapL && leftOff()) {
    fRoom = std::round(wantRoom());
    gapL->width(fRoom);
    gapR->minWidth(join());
    changed = true;
  }
  if (changed) relayout();
  return false;
}

void BottomBar::paint(SkCanvas* c, const Ctx& x) {
  // sizes change on the next frame, never while drawing
  if (wanted() != folded() || (gapL && leftOff()) || starts() != fStarts) animate();
  if (glassBody || !FloatHolder::behind(this)) {  // else the holder paints the pane
    // not floating (under the Map, or the lightest look's plain bar): solid islands, still no outline; in the flat look the
    // same pane the holder paints, the theme's panel grey with one thin line
    const float rad = cardCorner(kRadius);
    for (const SkRect& r : isles()) {
      c->drawRRect(SkRRect::MakeRectXY(r, rad, rad), fillP(glassBody ? SK_ColorTRANSPARENT : flatLook() ? apartBody(x.th) : cardBody(pageC(0xff1b1c20))));  // on glass the body is there already
      if (!flatLook()) continue;
      SkPaint edge = lineP(apartEdge(x.th), 1);
      edge.setAntiAlias(true);
      c->drawRRect(SkRRect::MakeRectXY(r.makeInset(0.5f, 0.5f), rad, rad), edge);
    }
  }
  const float cy = std::round(bounds().centerY());
  const SkPaint line = fillP(x.th.flat ? shaded(x.th.line) : pageC(SkColorSetARGB(38, 255, 255, 255)));
  for (float at : lines()) c->drawRect(SkRect::MakeXYWH(at, cy - 10, 1, 20), line);
  if (!linkA || !linkB || linkA->hidden() || linkB->hidden() || linkA->parent() != this || linkB->parent() != this) return;
  if (const float a = linkA->frame().right(), b = linkB->frame().left(); b > a && b - a < 8) c->drawRect(SkRect::MakeLTRB(a, cy, b, cy + 1), line);
}

void BottomBar::glassPanes(std::vector<SkRRect>& out) const {
  const SkRect w = winRect();
  const float s = winScale(), rad = cardCorner(kRadius) * s;
  for (const SkRect& r : isles()) out.push_back(SkRRect::MakeRectXY(SkRect::MakeXYWH(w.left() + r.left() * s, w.top() + r.top() * s, r.width() * s, r.height() * s), rad, rad));
}

bool BottomBar::hitSelf(SkPoint p) const {
  if (!islands) return true;
  for (const SkRect& r : isles()) if (r.contains(p.x(), p.y())) return true;
  return false;  // between the islands the arrangement takes the pointer
}

bool BottomBar::pointer(const PointerEvent& e, SkPoint) {
  if (e.button != 1 || !onEmptyRight) return false;
  if (e.kind == PointerEvent::Down) onEmptyRight();
  return true;
}

// ============================================================================================ the keyboard piano

KeysPart::KeysPart() : WebGroup(false) {
  padding(0);
  play = add<KeysButton>(nullptr);
  play->first = true;
  play->width(kMain);
  play->outset = 1;
  win = add<ArrowButton>();
  win->width(kArrow);
  win->outset = 1;
  for (WebButton* b : {(WebButton*)play, win}) b->partOn = [this] { return play->onFn && play->onFn(); };
}

void KeysPart::paint(SkCanvas* c, const Ctx& x) {
  WebGroup::paint(c, x);
  if (x.th.flat && play->onFn && play->onFn()) openFace(c, x.th, face(), true, false, false);
}

ArrowButton::ArrowButton(std::function<void()> click) : WebButton("", nullptr, std::move(click)) {
  pictured = true;
  menuMark = false;
}

void ArrowButton::picture(SkCanvas* c, const Ctx& x, const SkRect&, SkColor ink) const {
  const SkRect b = bounds();
  const bool on = onFn && onFn();
  angle(c, b.centerX(), b.centerY(), 3, 3, window() && winRect().centerY() < window()->size().height() / 2 ? 1 : -1, on || hovered() || !x.th.flat ? ink : x.th.mut);
}

// ============================================================================================ Play and Stop in one

void TransportButton::paint(SkCanvas* c, const Ctx& x) {
  const bool on = onFn ? onFn() : fOn;
  if (on != fWasLit) {
    fWasLit = on;
    if (fLit.aim(on ? 1.f : 0.f, kFade)) animate();
  }
  if (!x.th.flat) {
    WebButton::paint(c, x);
    return over(c, x, on);
  }
  const float k = std::clamp(fLit.at(x.now), 0.f, 1.f);  // until its first tick the old look still stands
  if (k < 1) {
    drawFlat(c, x, false);
    over(c, x, false);
  }
  if (k <= 0) return;
  SkAutoCanvasRestore ar(c, true);
  if (k < 1) {  // a layer only on the way
    const SkRect r = bounds().makeOutset(1, 1);
    c->saveLayerAlphaf(&r, k);
  }
  drawFlat(c, x, true);
  over(c, x, true);
}

bool TransportButton::tick(double now) {
  const bool run = fLit.step(now);
  invalidate();
  return run;
}

void TransportButton::settle() {
  fWasLit = onFn ? onFn() : fOn;
  fLit.aim(fWasLit ? 1.f : 0.f, 0);
  fLit.end();
  invalidate();
}

void TransportButton::strip(SkCanvas* c, const Ctx& x, float from, float to, bool strong) const {
  strip(c, x, from, to, withAlpha(SK_ColorBLACK, strong ? 0.5f : 0.16f));
}

void TransportButton::strip(SkCanvas* c, const Ctx& x, float from, float to, SkColor col) const {
  SkRect f = bounds();
  if (x.th.flat) { f = flatCell(); f.fLeft += 1; } else f.inset(0.5f, 0.5f);
  const float q = x.th.flat ? ctlCorner(4) : 4, w = f.width();
  SkAutoCanvasRestore ar(c, true);
  c->clipRRect(SkRRect::MakeRectXY(f, q, q), true);
  c->drawRect(SkRect::MakeLTRB(f.left() + w * from, f.bottom() - 4, f.left() + w * to, f.bottom()), fillP(col));
}

PlayStop::PlayStop(std::function<void()> click) : TransportButton("", nullptr, std::move(click)) { showText = false; }

void PlayStop::beatAt(int beat, int of) {
  if (beat == fBeat && of == fOf) return;
  fBeat = beat;
  fOf = of;
  invalidate();
}

bool PlayStop::tick(double now) {
  const bool run = fAt.step(now);
  return TransportButton::tick(now) || run;
}

void PlayStop::settle() {
  TransportButton::settle();
  fWas = onFn ? onFn() : fOn;
  fAt.aim(fWas ? 1.f : 0.f, 0);
  fAt.end();
}

void PlayStop::paint(SkCanvas* c, const Ctx& x) {
  const bool on = onFn ? onFn() : fOn;
  if (on != fWas) {
    fWas = on;
    if (fAt.aim(on ? 1.f : 0.f, 0.2)) animate();
  }
  TransportButton::paint(c, x);
}

void PlayStop::over(SkCanvas* c, const Ctx& x, bool on) {
  if (on && fOf > 0) {  // the beats of the bar, filled as far as it has come
    const float gap = 1 / std::max(bounds().width(), 1.f);
    for (int i = 0; i < fOf; ++i) strip(c, x, (float)i / fOf + (i ? gap / 2 : 0), float(i + 1) / fOf - (i < fOf - 1 ? gap / 2 : 0), i < fBeat);
  }
  const float t = smooth(fAt.at(x.now));  // until its first tick the old shape still stands
  // the triangle's three corners (its tip counted twice) go to the square's four
  static constexpr float tri[4][2] = {{5.2f, 3}, {13.2f, 8}, {13.2f, 8}, {5.2f, 13}}, sq[4][2] = {{4.3f, 4.3f}, {11.7f, 4.3f}, {11.7f, 11.7f}, {4.3f, 11.7f}};
  const SkRect b = bounds();
  const float k = 17 / 16.f, ox = std::round(b.centerX() - 8.5f), oy = b.centerY() - 8.5f;
  SkPoint pts[4];
  for (int i = 0; i < 4; ++i) pts[i] = {ox + (tri[i][0] + (sq[i][0] - tri[i][0]) * t) * k, oy + (tri[i][1] + (sq[i][1] - tri[i][1]) * t) * k};
  const SkColor onCol = x.th.flat ? inkOn(litTop) : onInk ? onInk : pageC(ink);
  SkColor col = blend(calmC(pageC(ink)), onCol, t);
  if (!enabled()) col = withAlpha(col, 0.4f);
  SkPaint p = fillP(col);
  p.setStyle(SkPaint::kStrokeAndFill_Style);
  p.setStrokeWidth(1.3f);
  p.setStrokeJoin(SkPaint::kRound_Join);
  c->drawPath(SkPath::Polygon({pts, 4}, true), p);
}

// ============================================================================================ record

void RecordButton::levelAt(float v) {
  v = std::clamp(v, 0.f, 1.f);
  if (v == fLevel) return;
  fLevel = v;
  invalidate();
}

void RecordButton::heardAt(float v) {
  v = v < 0 ? -1 : std::min(v, 1.f);
  if (v == fHeard) return;
  fHeard = v;
  invalidate();
}

void RecordButton::paint(SkCanvas* c, const Ctx& x) {
  if (x.th.flat) {  // the theme's own record red; for colour-blind eyes the magenta that every Record has (litColor)
    litTop = x.th.safe ? 0xffd8404a : x.th.rec;  // colour: the name litColor knows Record by
    signOn = x.th.safe ? 0 : 0xff0b0c0f;         // colour: dark on red in every theme, as on Play
  } else {
    litTop = SkColorSetARGB(120, 216, 64, 74);  // colour: the lamp of the older look
  }
  TransportButton::paint(c, x);
}

void RecordButton::over(SkCanvas* c, const Ctx& x, bool on) {  // how loud it is what comes in
  if (!on) {  // the microphone is on: very faint, the grey face stays what it is
    if (fHeard < 0) return;
    const SkColor red = x.th.safe ? 0xffd8404a : x.th.rec;  // colour: as in paint()
    strip(c, x, fHeard, 1, withAlpha(red, 0.1f));
    return strip(c, x, 0, fHeard, withAlpha(red, 0.36f));
  }
  strip(c, x, fLevel, 1, false);
  strip(c, x, 0, fLevel, true);
}

// ============================================================================================ Live

LiveButton::LiveButton(std::function<void()> click) : TransportButton("Live", nullptr, std::move(click)) {
  showText = menuMark = false;
  outset = 1;  // its face is a point bigger than its place, as its neighbours'
}

void LiveButton::paint(SkCanvas* c, const Ctx& x) {
  litTop = x.th.flat ? (x.th.safe ? 0xffd8404a : x.th.rec) : 0xffd8404a;  // colour: as Record
  TransportButton::paint(c, x);
}

void LiveButton::over(SkCanvas* c, const Ctx& x, bool on) {
  const SkFont f = x.text.inter(700, 11);
  const SkColor dark = 0xff0b0c0f;  // colour: dark on red in every theme, as on Play
  const SkColor ink = on ? dark : x.th.flat ? x.th.ink : pageC(0xffdcdee6);
  const bool bolt = quick && quick();
  const float space = 0.9f, bw = bolt ? 10 : 0, w = utf8::width(f, "LIVE") + 3 * space;
  const SkRect b = bounds();
  float at = std::round(b.centerX() - (w + bw) / 2);
  if (bolt) {
    const SkPoint z[6] = {{at + 4.4f, b.centerY() - 5}, {at + 0.4f, b.centerY() + 0.8f}, {at + 3.1f, b.centerY() + 0.8f}, {at + 2.5f, b.centerY() + 5}, {at + 6.6f, b.centerY() - 1.1f}, {at + 3.9f, b.centerY() - 1.1f}};
    c->drawPath(SkPath::Polygon({z, 6}, true), fillP(on ? dark : x.th.accent));
    at += bw;
  }
  for (const char* ch : {"L", "I", "V", "E"}) {
    utf8::draw(c, ch, at, b.centerY() + 4, f, fillP(ink));
    at += utf8::width(f, ch) + space;
  }
}

// ============================================================================================ the loop

namespace {
// the way round, in the sign's 16 points, clockwise from where the arrow rests: the top, right of the middle
SkPath loopTrack() {
  SkPathBuilder p;
  p.moveTo(9, 4.3f);
  p.lineTo(10.9f, 4.3f);
  p.arcTo(SkRect::MakeLTRB(7.2f, 4.3f, 14.6f, 11.7f), -90, 180, false);
  p.lineTo(5.1f, 11.7f);
  p.arcTo(SkRect::MakeLTRB(1.4f, 4.3f, 8.8f, 11.7f), 90, 180, false);
  p.close();
  return p.detach();
}
constexpr float kLoopGap = 1.9f;  // the free piece in front of the arrow

// device pixels a point here; 0 where the canvas is turned or mirrored, and nothing is moved then
float pixelsIn(const SkCanvas* c) {
  const SkMatrix m = c->getLocalToDeviceAs3x3();
  return m.isScaleTranslate() && m.getScaleX() > 0 && m.getScaleY() > 0 ? m.getScaleX() : 0;
}
// where the middle of a straight line of width w must lie (points on the screen) so that both its edges are pixel edges
float onPixels(float at, float w, float s) { return s > 0 ? (std::round((at - w / 2) * s) + w * s / 2) / s : at; }
}  // namespace

LoopButton::LoopButton(std::function<void()> click) : TransportButton("", nullptr, std::move(click)) {
  showText = false;
  tinted = true;
  litTop = loopCol();
  onInk = loopInk();
}

void LoopButton::passAt(double pass, int turns) {
  float fill = 0, turn = 0;
  if (pass >= 0) {
    fill = std::round((float)std::min(pass, 1.0) * bounds().width() * 2) / 2;
    if (!standing()) { const double t = pass * std::max(1, turns); turn = (float)(t - std::floor(t)); }
  }
  // a step that nobody can see is not drawn: the way round is 30 points long
  const float d = std::fabs(turn - fTurn);
  if (fill == fFill && (turn == fTurn || (turn != 0 && std::min(d, 1 - d) < 0.012f))) return;
  fFill = fill;
  fTurn = turn;
  invalidate();
}

void LoopButton::paint(SkCanvas* c, const Ctx& x) {
  litTop = loopCol();  // Settings may have changed it
  onInk = loopInk();
  TransportButton::paint(c, x);
}

void LoopButton::over(SkCanvas* c, const Ctx& x, bool on) {
  const bool flat = x.th.flat;
  const SkRect b = bounds();
  if (on && fFill > 0) {  // the part of the loop that has been played
    SkRect f = flat ? b.makeOutset(0, 1) : b.makeInset(0.5f, 0.5f);
    const float q = flat ? ctlCorner(4) : 4;
    if (flat) f.fLeft += 1;
    SkAutoCanvasRestore ar(c, true);
    c->clipRect(SkRect::MakeLTRB(b.left(), b.top() - 1, b.left() + fFill, b.bottom() + 1));
    c->drawRRect(SkRRect::MakeRectXY(f, q, q), fillP(flat ? withAlpha(litTop, 0.24f) : withAlpha(onInk, 0.3f)));
  }
  SkColor col = on ? flat ? litTop : onInk : calmC(flat ? x.th.ink : pageC(ink));
  if (!enabled()) col = withAlpha(col, 0.4f);
  static const sk_sp<SkContourMeasure> way = SkContourMeasureIter(loopTrack(), false).next();
  const float len = way->length(), tip = fTurn * len;
  SkPathBuilder p;
  // the line starts behind the free piece and ends in the arrow's point
  const float from = tip + kLoopGap;
  if (from < len) way->getSegment(from, len, &p, true);
  if (from < len) { if (tip > 0) way->getSegment(0, tip, &p, false); }
  else way->getSegment(from - len, tip, &p, true);
  // the arrow lies along the last piece of the line, not along the way in its point: in the bends it would stand crooked
  SkPoint at, tail;
  SkVector to;
  if (way->getPosTan(tip, &at, &to) && way->getPosTan(tip < 2.6f ? tip + len - 2.6f : tip - 2.6f, &tail, &to)) {
    to = at - tail;
    to.normalize();
    const float s = 2.25f;
    const SkVector back{-to.fX * s, -to.fY * s}, side{-to.fY * s, to.fX * s};
    p.moveTo(at + back + side);
    p.lineTo(at);
    p.lineTo(at + back - side);
  }
  // Ilja, 2 Jan 2027 (jagged ends): the stroke is a whole number of pixels, and the straight top and bottom and the far ends
  // of the two half circles stop on pixel edges, so the round ends leave the straight pieces evenly
  const float k = 17 / 16.f, s = pixelsIn(c);
  float w = 1.6f * k, kx = k, ky = k, tx = std::round(b.centerX() - 8.5f), ty = b.centerY() - 8.5f;
  if (s > 0) {
    const SkMatrix m = c->getTotalMatrix();
    const float ax = m.getTranslateX() / s, ay = m.getTranslateY() / s;  // this view's corner on the screen, points
    w = std::max(1.f, std::round(w * s)) / s;
    kx = std::round(13.2f * k * s) / (13.2f * s);  // 1.4 to 14.6 across
    ky = std::round(7.4f * k * s) / (7.4f * s);    // 4.3 to 11.7 down
    tx = onPixels(ax + tx + 1.4f * kx, w, s) - 1.4f * kx - ax;
    ty = onPixels(ay + ty + 4.3f * ky, w, s) - 4.3f * ky - ay;
  }
  SkPaint line = lineP(col, w / k);
  line.setAntiAlias(true);
  line.setStrokeCap(SkPaint::kRound_Cap);
  line.setStrokeJoin(SkPaint::kRound_Join);
  SkAutoCanvasRestore ar(c, true);
  c->translate(tx, ty);
  c->scale(kx, ky);
  c->drawPath(p.detach(), line);
}

// ============================================================================================ the metronome in the tempo box

MetroButton::MetroButton(std::function<void()> click) : WebButton("", nullptr, std::move(click)) {
  showText = false;
  width(26);
}

void MetroButton::to(float a) {
  if (std::fabs(a - fArm) < 1 && a != kRest) return;
  if (a == fArm) return;
  fArm = a;
  invalidate();
}

void MetroButton::beatAt(double beat, bool swing) {
  if (!swing && !fSwing) return;  // it stands, or it swings once under the pointer
  fSwing = swing;
  if (swing) fHover = false;
  to(swing && !standing() ? kWide * (float)std::cos(beat * 3.14159265358979) : kRest);  // at each beat it is at one end, as a real one
}

void MetroButton::hoverChanged() {
  WebButton::hoverChanged();
  if (!hovered() || fSwing || fHover || Tween::instant || !window()) return;
  fHover = true;
  fFrom = -1;
  animate();
}

bool MetroButton::tick(double now) {
  if (!fHover) return false;
  if (fFrom < 0) fFrom = now;
  const double u = (now - fFrom) / kOnce;
  if (u >= 1) { fHover = false; to(kRest); return false; }
  to(kRest * (float)std::cos(u * 2 * 3.14159265358979));
  return true;
}

void MetroButton::paint(SkCanvas* c, const Ctx& x) {
  const SkRect b = bounds();
  const bool on = onFn ? onFn() : fOn, hot = hovered() && enabled();
  const bool flat = x.th.flat;
  if (flat && (on || hot)) {  // no face of its own at rest; on, a solid block in the box
    const float q = ctlCorner(4);
    const SkVector rad[4] = {{q, q}, {0, 0}, {0, 0}, {q, q}};
    SkRRect face;
    face.setRectRadii(b, rad);
    c->drawRRect(face, fillP(on ? x.th.accentFill : shaded(x.th.strip)));
  }
  // its face is the left end of the box
  SkRRect rr;
  const SkVector rad[4] = {{9, 9}, {0, 0}, {0, 0}, {9, 9}};
  rr.setRectRadii(b, rad);
  if (!flat) c->drawRRect(rr, fillP(pageC(on ? SkColorSetARGB(hot ? 48 : 36, 245, 200, 76) : SkColorSetARGB(hot ? 26 : 12, 255, 255, 255))));
  if (!flat) c->drawRect(SkRect::MakeXYWH(b.right() - 1, 3, 1, b.height() - 6), fillP(SkColorSetARGB(110, 0, 0, 0)));
  SkPaint p = lineP(flat ? (on ? x.th.onAccent : hot ? x.th.ink : x.th.lab) : calmC(pageC(on ? 0xfff5c84c : hot ? 0xffb4b9c6 : 0xff7d818d)), 1.5f);
  p.setAntiAlias(true);
  p.setStrokeCap(SkPaint::kRound_Cap);
  p.setStrokeJoin(SkPaint::kRound_Join);
  if (drawWorn(c, worn, SkRect::MakeXYWH(b.centerX() - 10, b.centerY() - 8.5f, 20, 17), p.getColor())) return;
  float ox = std::round(b.centerX() - 8), oy = std::round(b.centerY() - 8);
  if (const float s = pixelsIn(c); s > 0) {  // the case's flat top on whole pixels (Ilja, 2 Jan 2027: jagged)
    const float w = std::max(1.f, std::round(1.5f * s)) / s, ay = c->getTotalMatrix().getTranslateY() / s;
    p.setStrokeWidth(w);
    oy = onPixels(ay + oy + 1.6f, w, s) - 1.6f - ay;
  }
  // a case with a solid foot; the arm carries a weight and swings out over both sides of it (Ilja's pick C1, 25 Dec 2026)
  const float a = fArm * 3.14159265f / 180, len = 10.2f;
  const SkPoint foot{ox + 8, oy + 11}, dir{std::sin(a), -std::cos(a)}, tip = foot + dir * len;
  const SkPoint body[4] = {{ox + 5.7f, oy + 1.6f}, {ox + 10.3f, oy + 1.6f}, {ox + 13.4f, oy + 14.2f}, {ox + 2.6f, oy + 14.2f}};
  {
    SkAutoCanvasRestore ar(c, true);  // the case leaves room for the arm, so the two lines stay apart
    SkPaint gap = p;
    gap.setStrokeWidth(4.2f);
    SkPathBuilder line;
    line.moveTo(foot);
    line.lineTo(tip);
    c->clipPath(skpathutils::FillPathWithPaint(line.detach(), gap), SkClipOp::kDifference, true);
    c->drawPath(SkPath::Polygon({body, 4}, true), p);
  }
  const SkPoint solid[4] = {{ox + 3.6f, oy + 10.4f}, {ox + 12.4f, oy + 10.4f}, {ox + 13.4f, oy + 14.2f}, {ox + 2.6f, oy + 14.2f}};
  SkPaint fill = p;
  fill.setStyle(SkPaint::kFill_Style);
  c->drawPath(SkPath::Polygon({solid, 4}, true), fill);
  c->drawLine(foot, tip, p);
  c->drawCircle(foot + dir * 6.6f, 1.95f, fill);
}

TempoBox::TempoBox() {
  screen = true;
  row();
  height(kBarTall);
  card = 9;
  outset = 0;
}

void TempoBox::paint(SkCanvas* c, const Ctx&) { drawLcd(c, bounds()); }

// ============================================================================================ the assistant's speech bubble

AskButton::AskButton(std::function<void()> click) : WebButton("Ask", nullptr, std::move(click)) {
  showText = false;
  width(kW);
}

void AskButton::hoverChanged() {
  if (fHover.aim(hovered() ? 1.f : 0.f, 0.12)) animate();
  invalidate();
}

void AskButton::think(bool on) {
  on = on && !standing() && !Tween::instant && window();
  if (on == fMoves) return;
  fMoves = on;
  fMove = fDrawn = -1;
  if (on) animate();
  invalidate();
}

bool AskButton::tick(double now) {
  fNow = now;
  const bool fades = fHover.pend || fHover.w.dur > 0, run = fHover.step(now);
  if (!run) fHover.w.dur = 0;
  if (fMoves) {
    if (fMove < 0) fMove = now;
    if (fDrawn < 0 || now - fDrawn >= 0.030) { fDrawn = now; invalidate(); }
  }
  if (fades) invalidate();
  return run || fMoves;
}

// One speech bubble, mirrored since it stands at the right (Ilja's pick, 28 Dec 2026): three round corners, a square one and the
// tail under it. A solid shape, so nothing shows through where the two meet.
void AskButton::paint(SkCanvas* c, const Ctx& x) {
  const float t = smooth(fHover.at(fNow)), bottom = words ? 15 : 23, top = words ? 0 : 3, r = words ? 7 : 9;
  const bool down = fPressed && hovered(), on = onFn && onFn();
  SkPathBuilder p;
  p.moveTo(r, top);
  p.lineTo(kW - r, top);
  p.arcTo(SkRect::MakeLTRB(kW - 2 * r, top, kW, top + 2 * r), -90, 90, false);
  p.lineTo(kW, bottom - 2.5f);
  p.arcTo(SkRect::MakeLTRB(kW - 5, bottom - 5, kW, bottom), 0, 90, false);
  p.lineTo(kW - 2.5f, bottom + 5);
  p.lineTo(kW - 9.5f, bottom);
  p.lineTo(r, bottom);
  p.arcTo(SkRect::MakeLTRB(0, bottom - 2 * r, 2 * r, bottom), 90, 90, false);
  p.lineTo(0, top + r);
  p.arcTo(SkRect::MakeLTRB(0, top, 2 * r, top + 2 * r), 180, 90, false);
  p.close();
  SkAutoCanvasRestore low(c, true);
  c->translate(0, 2);
  SkColor face = x.th.flat ? shaded(down ? x.th.panel2 : blend(x.th.strip, mix(x.th.strip, SK_ColorWHITE, 0.92f), t)) : pageC(down ? 0xff24262c : blend(0xff2a2c33, 0xff363944, t));
  if (on) face = mix(x.th.accent, face, down ? 0.24f : 0.34f);  // its window is open: a press closes it
  c->drawPath(p.detach(), fillP(face));
  SkColor ink = x.th.flat ? x.th.ink : calmC(pageC(blend(0xffaab0c0, 0xfff4f6ff, t)));  // white (Ilja, 24 Dec 2026), the theme's writing colour: dark on a light theme
  if (on) ink = mix(x.th.accent, ink, 0.3f);
  if (!enabled()) ink = withAlpha(ink, 0.4f);
  const float cy = (top + bottom) / 2;
  const float size = words ? 17 : 22;
  if (words) {
    const SkFont f = x.text.inter(600, kWordSize);
    utf8::draw(c, "Ask", std::round(kW / 2 - utf8::width(f, "Ask") / 2) - 3, 27, f, fillP(x.th.flat ? x.th.lab : calmC(pageC(tinyInk))));
  }
  if (!drawWorn(c, worn, SkRect::MakeXYWH((kW - 28) / 2, cy - 9, 28, 18), ink))  // its drawing sits a little low in its box
    drawAnimal(c, Animal::Axolotl, SkRect::MakeXYWH((kW - size) / 2, cy - size * 0.52f, size, size), {ink}, fMoves && fMove >= 0 ? (float)(fNow - fMove) : -1);
}

// ============================================================================================ the automation pill

AutoPill::AutoPill() : WebGroup(false) { height(kBarTall); }

void AutoPill::sync(bool force) {
  const int off = lanesOff ? lanesOff() : 0;
  auto hid = [&](const char* id) { return userHides && userHides(id); };
  const bool b = off > 0 && !hid("top.backToAutomation"), a = !hid("track.recordAutomation");
  if (back) back->setText(off > 1 ? "Back " + std::to_string(off) : "Back");
  float w = 0;
  bool first = true;
  auto part = [&](WebButton* p, bool show, float pw) {
    if (!p) return;
    p->setHidden(!show);
    if (!show) return;
    p->width(pw);
    p->first = first;
    first = false;
    w += pw;
  };
  part(back, b, WebButton::words ? 42 : kBack);
  part(arm, a, kArm);
  part(mode, a, kArrow);
  if (w != fW || force) {
    fW = w;
    setHidden(w <= 0);
    if (w > 0) width(w + 2);
    if (resized) resized();
  }
  invalidate();
}

// ============================================================================================ the second row

namespace {
class ShelfTray : public View {
 public:
  ShelfTray() {
    row().wrap().alignItems(1);
    YGNodeStyleSetAlignContent(node(), YGAlignCenter);
    YGNodeStyleSetJustifyContent(node(), YGJustifyCenter);
    gap(5);
    YGNodeStyleSetMinHeight(node(), BarShelf::kH);
    padding(5, 6);
    shrink(1);
    coversMeters = true;
    card = 10;
  }
  void paint(SkCanvas* c, const Ctx&) override {
    const float r = cardCorner(10);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), r, r), fillP(cardBody(pageC(0xff17181c))));
    SkPaint e = lineP(cardEdge(SkColorSetARGB(150, 0, 0, 0)), 1);
    e.setAntiAlias(true);
    c->drawRRect(SkRRect::MakeRectXY(bounds().makeInset(0.5f, 0.5f), r - 0.5f, r - 0.5f), e);
  }
  bool hitSelf(SkPoint) const override { return true; }
};
}  // namespace

BarShelf::BarShelf() {
  row();
  justify(1);
  YGNodeStyleSetPadding(node(), YGEdgeLeft, 10);
  YGNodeStyleSetPadding(node(), YGEdgeRight, 10);
  YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
  YGNodeStyleSetPosition(node(), YGEdgeLeft, 0);
  YGNodeStyleSetPosition(node(), YGEdgeRight, 0);
  fTray = add<ShelfTray>();
  alpha = 0;
  setHidden(true);
}

void BarShelf::covers(std::vector<SkRRect>& out) const {
  if (!hidden() && alpha > 0.5f) out.push_back(SkRRect::MakeRectXY(fTray->winRect(), cardCorner(10), cardCorner(10)));
}

void BarShelf::open(bool on) {
  if (on == fOpen) return;
  fOpen = on;
  if (on) setHidden(false);
  fFade.aim(on ? 1.f : 0.f, on ? 0.14 : 0.18);
  if (Tween::instant) { stilled(); invalidate(); return; }
  animate();
}

bool BarShelf::tick(double now) {
  const bool run = fFade.step(now);
  alpha = smooth(fFade.at(now));
  invalidate();
  if (!run && !fOpen) setHidden(true);
  return run;
}

ShelfGrip::ShelfGrip() {
  cursor = Cursor::Point;
  hitPad = 2;
  outset = 0;
  // no tip: the row itself comes up where a tip would stand
}

void ShelfGrip::paint(SkCanvas* c, const Ctx&) {
  // a long, faint line in the row's free edge; under the pointer it shows clearly, and blue while the row is up
  const SkRect b = bounds();
  const float w = kLine, h = 3;
  c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(std::round(b.centerX() - w / 2), below ? b.bottom() - h - 0.5f : 0.5f, w, h), h / 2, h / 2),
               fillP(pageC(lit ? SkColorSetARGB(hovered() ? 255 : 190, 76, 141, 255) : SkColorSetARGB(hovered() ? 150 : 34, 255, 255, 255))));
}

bool ShelfGrip::pointer(const PointerEvent& e, SkPoint p) {
  if (e.button != 0) return false;
  if (e.kind == PointerEvent::Up && bounds().makeOutset(hitPad, hitPad).contains(p.x(), p.y()) && onClick) onClick();
  return e.kind == PointerEvent::Down || e.kind == PointerEvent::Up;
}

// ============================================================================================ the Map's handle

MapHandle::MapHandle() {
  cursor = Cursor::Point;
  hitPad = 6;  // small to look at, easy to hit
  outset = 1;
  coversMeters = true;
  YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
  width(kW);
  height(kTall);
}

void MapHandle::hoverChanged() {
  invalidate();
  fRested = false;
  if (hovered() && !Tween::instant) { fT0 = -1; animate(); }
}

// under the pointer the arrow nods twice the way the Map will go, then rests: nothing moves for longer than that
bool MapHandle::tick(double now) {
  fNow = now;
  const bool fades = fClear.step(now);
  invalidate();
  if (hovered() && !Tween::instant && !fRested) {
    if (fT0 < 0) fT0 = now;
    if (now - fT0 < kNods) return true;
    fRested = true;
  }
  fT0 = -1;
  return fades;
}

void MapHandle::setNear(bool on) {
  if (fClear.aim(on ? 1 : kRest, on ? 0.12 : 0.25)) animate();
}

void MapHandle::paint(SkCanvas* c, const Ctx&) {
  SkAutoCanvasRestore back(c, true);
  SkRect b = bounds();
  if (upright(side)) {  // the same tab lying on its side: down is right
    c->concat(SkMatrix::MakeAll(0, 1, 0, 1, 0, 0, 0, 0, 1));
    b = SkRect::MakeWH(b.height(), b.width());
  }
  const float s = strength();
  const bool hot = hovered() || keeps;  // on a Map that is only up it is a button: one click keeps the Map
  // it grows out of the edge it belongs to: square there, its free corners a little round
  SkRRect rr;
  const float outer = cardCorner(5), inner = flatLook() ? 0 : 1.5f;
  const SkVector soft{outer, outer}, hard{inner, inner};
  const SkVector rad[4] = {lowRound ? hard : soft, lowRound ? hard : soft, lowRound ? soft : hard, lowRound ? soft : hard};
  rr.setRectRadii(b, rad);
  // at rest: the colour of the bar it belongs to. Under the pointer: a button
  const SkColor face = flatLook() ? shaded(hot ? pageTheme().strip : pageTheme().panel) : pageC(hot ? 0xff2e3038 : 0xff17181c);
  c->drawRRect(rr, fillP(withAlpha(face, s)));
  if (flatLook() && !inBar) {
    // a hairline round its free sides, as the bar's own; none where it joins the bar
    SkPaint e = lineP(withAlpha(pageTheme().line, s), 1);
    e.setAntiAlias(true);
    c->save();
    c->clipRect(lowRound ? SkRect::MakeLTRB(b.left(), b.top() + 1, b.right(), b.bottom()) : SkRect::MakeLTRB(b.left(), b.top(), b.right(), b.bottom() - 1));
    SkRRect in = rr;
    in.inset(0.5f, 0.5f);
    c->drawRRect(in, e);
    c->restore();
  } else if (hot && !flatLook()) {
    SkPaint e = lineP(SkColorSetARGB((int)(130 * s), 0, 0, 0), 1);
    e.setAntiAlias(true);
    c->drawRRect(rr, e);
  }
  // the arrow says where the Map goes on a click; under the pointer it nods that way
  const int dir = (open && !keeps ? 1 : -1) * (leading(side) ? -1 : 1);
  const float nod = hot && fT0 >= 0 ? (float)(0.5 - 0.5 * std::cos((fNow - fT0) * 2 * 3.14159265 * 1.4)) * 1.6f : 0;
  angle(c, b.centerX(), b.centerY() + dir * (nod * 0.7f - 0.2f), 3.6f, 2.4f, dir, withAlpha(pageC(0xffffffff), s), hot ? 1.4f : 1.2f);
}

// It only clicks (pick MR1): a press that slips a little is still a click, and never changes the Map's height.
bool MapHandle::pointer(const PointerEvent& e, SkPoint p) {
  const bool in = bounds().makeOutset(hitPad, hitPad).contains(p.x(), p.y());
  if (e.button == 1) {
    if (e.kind == PointerEvent::Up && in && onMenu) onMenu({winRect().left() + p.x(), winRect().top() + p.y()});
    return true;
  }
  if (e.kind == PointerEvent::Down) { fDown = true; return true; }
  if (e.kind == PointerEvent::Move && fDown) return true;
  if (e.kind == PointerEvent::Up) {
    const bool was = fDown;
    fDown = false;
    if (was && in && onClick) onClick();
    return true;
  }
  return false;
}

}  // namespace fn::ui
