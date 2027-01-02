// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "arrange/settings_mark.h"

#include <algorithm>
#include <cmath>

#include "arrange/draw_util.h"
#include "arrange/fortuan_logo.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"

namespace fn::ui {

namespace {
constexpr float kPillTall = 390;  // in the logo's own units, like logoSize()
constexpr float kPill = 14.5f;   // points the pill is tall
constexpr float kLeft = 3.5f;    // where it begins: the rim has its room beside it
constexpr float kOff = 2.2f;     // the rim's line stands this far from the pill's edge
constexpr float kRad = kPill / 2 + kOff, kWide = 1.62f * kPill, kFlat = kWide - kPill;
constexpr float kLineHalf = 0.98f * kPill / 2, kQuarter = 1.57079633f * kRad, kRimHalf = 2 * kQuarter + kFlat;

// a point of the rim: s = 0 at the pill's right end, on to both sides along its edge as far as the left end
SkPoint rimAt(float s) {
  const float a = std::fabs(s), sg = s < 0 ? -1 : 1;
  const float right = kLeft + kWide - kPill / 2, left = kLeft + kPill / 2;
  if (a <= kQuarter) return {right + kRad * std::cos(a / kRad), sg * kRad * std::sin(a / kRad)};
  if (a <= kQuarter + kFlat) return {right - (a - kQuarter), sg * kRad};
  const float t = std::min(1.57079633f, (a - kQuarter - kFlat) / kRad);
  return {left - kRad * std::sin(t), sg * kRad * std::cos(t)};
}

SkColor blend(SkColor a, SkColor b, float t) {
  auto m = [t](int x, int y) { return (int)std::lround(x + (y - x) * t); };
  return SkColorSetARGB(m(SkColorGetA(a), SkColorGetA(b)), m(SkColorGetR(a), SkColorGetR(b)), m(SkColorGetG(a), SkColorGetG(b)), m(SkColorGetB(a), SkColorGetB(b)));
}
float ease(float t) { return t * t * (3 - 2 * t); }
}  // namespace

SettingsMark::SettingsMark(std::function<void()> onClick) : WebButton("", nullptr, std::move(onClick)) {}

bool SettingsMark::moves() const {
  if (!window() || standing() || (front && !front())) return false;
  for (const View* v = this; v; v = v->parent()) if (v->hidden()) return false;
  return true;
}

void SettingsMark::turn() {
  if (moves() || !(moving() || fWaves)) return;
  stilled();  // it may not move any more: what was moving ends where it was going
  overlayMoved();
}

// The window's clock is the time of the last frame, and at rest there was none for a long while. So what starts here starts
// at that old time (fStamp) and the first tick moves it to the real one.
void SettingsMark::go(Tween& w, float to, double d) {
  if (w.to == to) return;
  if (!fPend) { fPend = true; fStamp = now(); }
  const double t = fStamp;
  w.start(w.at(std::max(fNow, t)), to, t, moves() ? d : 0);
  if (fHover.running(t) || fRim.running(t) || fPress.running(t)) { animate(); return; }
  fPend = false;
  overlayMoved();
}

void SettingsMark::aim() {
  const bool out = hovered() || fOpen;
  go(fHover, out ? 1.f : 0.f, 0.24);
  go(fRim, fOpen ? 1.f : out ? kBend : 0.f, fOpen ? 0.26 : 0.22);
}

void SettingsMark::hoverChanged() {
  WebButton::hoverChanged();
  aim();
  overlayMoved();  // the arrow: while Settings is open nothing else changes when the pointer comes or goes
  if (hovered() ? !moves() : !fWaves) return;
  if (!fWaves) { fRun.jump(0); fPhase.rest(); fBase = 0; }
  if (!hovered()) fBase += 6.283185307 * std::round((fPhase.turned() * 8 - fBase) / 6.283185307);
  fWaves = true;
  fSoft = false;
  fRun.start(running(), hovered() ? 1.f : 0.f, -1, 0.45);  // its first tick knows the time
  animate();
}

void SettingsMark::stir() {
  if (fWaves || moving() || !moves()) return;
  fWaves = fSoft = true;
  fSoftAt = -1;
  fPhase.rest();
  animate();
}

float SettingsMark::running() const {
  if (!fWaves || !fSoft) return 0;
  return fSoftAt < 0 ? 0 : 0.6f * std::sin((float)std::clamp((fNow - fSoftAt) / kStir, 0.0, 1.0) * 3.14159265f);
}

// Opening and closing a window lays the window out again: that is when Settings may have come or gone. Nothing asks in between.
void SettingsMark::laidOut() {
  WebButton::laidOut();
  const bool open = settingsOpen && settingsOpen();
  if (open == fOpen) return;
  fOpen = open;
  aim();
}

bool SettingsMark::pointer(const PointerEvent& e, SkPoint p) {
  const bool was = fPressed;
  const bool used = WebButton::pointer(e, p);
  if (fPressed != was) go(fPress, fPressed ? 1.f : 0.f, fPressed ? 0.07 : 0.24);
  return used;
}

bool SettingsMark::tick(double t) {
  if (fPend) {
    const double late = t - fStamp;
    for (Tween* w : {&fHover, &fRim, &fPress}) if (w->t0 == fStamp && w->dur > 0) w->t0 += late;
    fPend = false;
  }
  const bool lifts = moving();
  fNow = t;
  const bool still = !fHover.running(t) && !fRim.running(t) && !fPress.running(t);
  bool step = false;
  if (fWaves) {
    if (fSoft && fSoftAt < 0) fSoftAt = t;
    if (!fSoft && fRun.t0 < 0) fRun.t0 = t;
    step = fPhase.step(t);
    if (!moves() || (fSoft ? t >= fSoftAt + kStir : fRun.to == 0 && !fRun.running(t))) { fWaves = fSoft = false; step = true; }
  }
  if (lifts || step) overlayMoved();  // the wave alone: 30 pictures a second
  return !still || fWaves;
}

void SettingsMark::stilled() {
  fPend = fWaves = fSoft = false;
  fHover.jump(fHover.to);
  fRim.jump(fRim.to);
  fPress.jump(fPress.to);
}

// no button face: the pill is the button
void SettingsMark::paint(SkCanvas*, const Ctx&) { useOverlay(); }

void SettingsMark::paintOverlay(SkCanvas* c, const Ctx& x) {
  const float h = ease(std::clamp(fHover.at(fNow), 0.f, 1.f)), press = fPress.at(fNow);
  const SkColor rest = pageC(0xffc9cfe6), bright = pageC(0xfff4f6ff), gold = pageC(0xfff4c35a);
  const SkColor under = flatLook() ? shaded(pageTheme().panel) : pageC(0xff232529);
  const LogoSize size = logoSize(kPill);
  const float cy = bounds().centerY(), unit = kPill / kPillTall, mid = kLeft + kWide / 2;
  {
    SkAutoCanvasRestore ar(c, true);
    c->translate(mid, cy);
    c->scale(1 - 0.06f * press, 1 - 0.06f * press);
    c->translate(-mid, 0);
    if (worn.picture) {
      drawWorn(c, worn, SkRect::MakeXYWH(kLeft, -kPill / 2 - 1, kWide, kPill + 2), blend(rest, bright, h));
    } else {
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(kLeft, -kPill / 2, kWide, kPill), kPill / 2, kPill / 2), fillP(blend(rest, bright, h)));
      SkAutoCanvasRestore in(c, true);
      c->translate(kLeft, 0);
      c->scale(unit, unit);
      c->translate(-size.left, -512);
      SkPaint w = fillP(under);
      w.setAntiAlias(true);
      const double at = fPhase.turned();
      c->drawPath(fSoft ? logoWave(running(), (float)std::fmod(at * 5, 6.283185307), 0) : logoWave(0, (float)(at * 8 - fBase), h), w);
    }
    // the end line: straight beside the pill, then bent to its end, then all the way round it
    const float a = std::clamp(fRim.at(fNow), 0.f, 1.f), bend = ease(std::min(1.f, a / kBend)), go = ease(std::clamp((a - 0.22f) / 0.78f, 0.f, 1.f));
    const float half = kLineHalf + (kRimHalf - kLineHalf) * go, lx = kLeft + (size.bar + size.barWide / 2 - size.left) * unit;
    const float thick = size.barWide * unit + (1.3f - size.barWide * unit) * bend;  // bent it is a fine rim
    SkPaint g = lineP(gold, thick);
    g.setAntiAlias(true);
    g.setStrokeCap(SkPaint::kRound_Cap);
    g.setStrokeJoin(SkPaint::kRound_Join);
    if (bend <= 0) {
      c->drawLine(lx, -kLineHalf + thick / 2, lx, kLineHalf - thick / 2, g);
    } else {
      const int n = 4 + (int)std::lround(half * 0.8f);
      SkPathBuilder p;
      for (int i = -n; i <= n; ++i) {
        const float s = half * i / n;
        const SkPoint r = rimAt(s), o{lx + (r.x() - lx) * bend, 0};
        const float y0 = std::clamp(s, -kLineHalf, kLineHalf), y = y0 + (r.y() - y0) * bend;
        i == -n ? p.moveTo(o.x(), y) : p.lineTo(o.x(), y);
      }
      if (go >= 1) p.close();
      c->drawPath(p.detach(), g);
    }
  }
  // the arrow that says a right-click has more, only under the pointer (Ilja, 30 Dec 2026)
  if (const float seen = fOpen && !hovered() ? 0 : h; seen > 0)
    drawRightClickArrow(c, {kWidth - 4, cy + 0.5f}, SkColorSetA(x.th.lab, (U8CPU)std::lround(SkColorGetA(x.th.lab) * seen)));
  // Low latency mode (Ilja, 23 Dec 2026): a blue dot on the pill's upper right corner. A ring: on Auto, waiting. In a dark
  // ring of its own, so it reads on the pill and beside it.
  const int low = lowLatency ? lowLatency() : 0;
  if (low == 0) return;
  const SkPoint at{kLeft + kWide - 3, cy - kPill / 2 + 1.5f};
  c->drawCircle(at.x(), at.y(), 4.2f, fillP(under));
  SkPaint dot = fillP(pageC(0xff4c8dff));
  if (low == 1) { dot.setStroke(true); dot.setStrokeWidth(1.5f); }
  c->drawCircle(at.x(), at.y(), low == 1 ? 2.2f : 2.9f, dot);
}

}  // namespace fn::ui
