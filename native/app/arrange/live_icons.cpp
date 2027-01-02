// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "arrange/live_icons.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "arrange/draw_util.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "include/utils/SkParsePath.h"

namespace fn::ui {

namespace {
constexpr float kPi = 3.14159265f;
float soft(float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3 - 2 * x); }
float way(float a, float b, float k) { return a + (b - a) * k; }

SkPaint round(SkColor col, float w) {
  SkPaint p = lineP(col, w);
  p.setAntiAlias(true);
  p.setStrokeCap(SkPaint::kRound_Cap);
  p.setStrokeJoin(SkPaint::kRound_Join);
  return p;
}

const SkPath& svg(const char* d) {
  static std::unordered_map<const char*, SkPath> cache;
  auto it = cache.find(d);
  if (it != cache.end()) return it->second;
  return cache.emplace(d, SkParsePath::FromSVGString(d).value_or(SkPath())).first->second;
}

// the designs are drawn on a field 24 high: it stands on the middle of the icon's place, a little taller than that
struct Field {
  Field(SkCanvas* c, const SkRect& r, float wide, float more = 2) : fC(c) {
    const float k = (r.height() + more) / 24;
    c->save();
    c->translate(r.centerX() - wide * k / 2, r.centerY() - 12 * k);
    c->scale(k, k);
  }
  ~Field() { fC->restore(); }
  SkCanvas* fC;
};
}  // namespace

// ============================================================================================ a move

bool MovingButton::run(double len, bool always) {
  if (Tween::instant || ((calm || stillNow) && !always) || !window()) return false;
  fLen = len;
  fStart = fDrawn = -1;
  fT = 0;
  animate();
  return true;
}

bool MovingButton::tick(double now) {
  if (fLen <= 0) return false;
  if (fStart < 0) fStart = now;  // the first frame: at rest the window's clock stood
  const double t = now - fStart;
  if (t >= fLen) {
    fLen = 0;
    fT = -1;
    ended();
    invalidate();
    return false;
  }
  if (fDrawn >= 0 && now - fDrawn < fStep) return true;
  fDrawn = now;
  fT = (float)t;
  invalidate();
  return true;
}

// ============================================================================================ Browser

ShelfButton::ShelfButton(std::string text, std::function<void()> click) : WebButton(std::move(text), nullptr, std::move(click)) { pictured = true; }

void ShelfButton::sync() {
  const bool open = isOpen && isOpen();
  bool go = fOut.aim(open ? 1.f : 0.f);
  go |= fAbove.aim(hovered() ? 1.f : 0.f);
  if (!open && fHeard) { fHeard = false; go |= fWave.aim(0, 0.12); }
  if (open && !fHeard && heard && heard()) { sounds(); go = true; }
  if (go) animate();
}

void ShelfButton::sounds() {
  if (!isOpen || !isOpen() || !window()) return;
  fAsked = -1;  // it is asked again from the next frame on: the sound itself starts after this call
  if (fHeard) return;
  fHeard = true;
  fRun.rest();
  animate();
}

bool ShelfButton::pointer(const PointerEvent& e, SkPoint p) {
  if (e.kind == PointerEvent::Move && !Tween::instant && bounds().height() > 0) {
    const float up = std::clamp((bounds().centerY() - p.y()) / (bounds().height() / 2), -1.f, 1.f);
    const float to = kEye - kEyeRange * up;
    if (std::fabs(to - fEyeTo) > 0.05f) { fEyeTo = to; animate(); }
  }
  return WebButton::pointer(e, p);
}

void ShelfButton::stilled() {
  fOut.end();
  fAbove.end();
  fHeard = false;
  fWave.aim(0, 0);
  fWave.end();
  fEye = fEyeTo;
  fRun.rest();
  fLast = -1;
}

bool ShelfButton::tick(double now) {
  fNow = now;
  bool draw = false;
  if (fHeard) {
    if (fAsked < 0) fAsked = now;
    const bool on = heard && heard();
    if (on && fWave.aim(1, 0.12)) draw = true;
    if (!on && now - fAsked > 0.25) { fHeard = false; if (fWave.aim(0, 0.2)) draw = true; }
    if (on && fRun.step(now) && !Tween::instant) draw = true;
  }
  bool more = false;
  for (Spring* g : {&fOut, &fAbove}) {
    const float was = g->at;
    more |= g->step(now);
    if (g->at != was) draw = true;
  }
  const float was = fWave.at(now);
  const bool runs = fWave.step(now);
  if (runs || fWave.at(now) != was) draw = true;
  more |= runs;
  // the eye follows the pointer softly
  const float left = fEyeTo - fEye;
  if (left != 0) {
    const double dt = fLast < 0 ? 0.016 : std::min(0.05, now - fLast);
    fEye = std::fabs(left) < 0.05f || Tween::instant ? fEyeTo : fEye + left * (float)(1 - std::exp(-dt / 0.06));
    draw = true;
    more |= fEye != fEyeTo;
  }
  more |= fHeard;
  fLast = more ? now : -1;
  if (draw || !more) invalidate();
  return more;
}

void ShelfButton::picture(SkCanvas* c, const Ctx&, const SkRect& r, SkColor ink) const {
  Field f(c, r, 28);
  const float p = fOut.at, above = fAbove.at, wave = fWave.at(fNow);
  // a small view in depth: x to the right, y down, z towards the eye; the front of the shelf is z = 0
  constexpr float kX = 13.5f, kFar = 30, kDeep = 11, kThick = 1.5f, kHinge = 18.6f, kTop = 4, kFoot = 21;
  const float eye = way(12, fEye, above);
  auto at = [&](float x, float y, float z) {
    const float s = kFar / (kFar - z);
    return SkPoint{kX + (x - kX) * s, eye + (y - eye) * s};
  };
  auto tone = [&](float k) { SkPaint q = fillP(SkColorSetA(ink, (U8CPU)std::lround(SkColorGetA(ink) * std::clamp(k, 0.f, 1.f)))); q.setAntiAlias(true); return q; };
  auto quad = [&](SkPoint a, SkPoint b, SkPoint d, SkPoint e, float k) {
    c->drawPath(SkPathBuilder().moveTo(a).lineTo(b).lineTo(d).lineTo(e).close().detach(), tone(k));
  };
  auto front = [&](float x0, float x1, float y0, float y1, float z) {
    const SkPoint a = at(x0, y0, z), b = at(x1, y1, z);
    return SkRect::MakeLTRB(a.x(), a.y(), b.x(), b.y());
  };
  const float topTone = 0.55f;
  auto top = [&](float x0, float x1, float y, float z) {  // seen only from above
    if (eye < y - 0.5f) quad(at(x0, y, z), at(x1, y, z), at(x1, y, z - kDeep), at(x0, y, z - kDeep), topTone);
  };
  c->drawLine(1.5f, 22.5f, 26.5f, 22.5f, round(ink, 2.2f));
  const SkPaint solid = tone(1);
  top(3, 7.3f, 5, 0);
  c->drawRect(SkRect::MakeXYWH(3, 5, 4.3f, 16), solid);
  top(9, 13.3f, 3, 0);
  c->drawRect(SkRect::MakeXYWH(9, 3, 4.3f, 18), solid);
  // the last book: out of the row first (less from above, it would step over the shelf's edge), then its front swings aside
  const float z = way(4, 1, above) * (p < 0 ? 2 * p : soft(p / 0.45f)), q = p > 1 ? p : soft((p - 0.35f) / 0.65f);  // the spring: past open, or a little into the row
  const float back = z - kDeep, turn = q * 42 * kPi / 180, s = std::sin(turn), k = std::cos(turn);
  const float nx = kHinge + kDeep * s, nz = back + kDeep * k;                  // the front's free edge
  const float ox = kThick * k, oz = -kThick * s;                               // its thickness, outwards
  const SkRect pages = front(16.6f, kHinge, kTop + 0.9f * q * std::clamp(1 - above, 0.f, 1.f), kFoot - 0.9f * q, z), rear = front(15.5f, 16.6f, kTop, kFoot, z);
  if (q <= 0) c->drawRect(front(15.5f, kHinge + kThick, kTop, kFoot, z), solid);
  else {
    SkAutoCanvasRestore keep(c, true);
    c->clipRect(SkRect::MakeLTRB(rear.left(), rear.top(), pages.right(), rear.bottom()), SkClipOp::kDifference, true);  // the pages stand before it
    quad(at(kHinge, kTop, back), at(nx, kTop, nz), at(nx, kFoot, nz), at(kHinge, kFoot, back), way(way(1, 0.44f, q), 0.24f, wave * std::min(q, 1.f)));
    quad(at(nx, kTop, nz), at(nx + ox, kTop, nz + oz), at(nx + ox, kFoot, nz + oz), at(nx, kFoot, nz), 1);
    if (wave > 0.02f && q > 0.2f) {
      SkPathBuilder w;
      const float run = (float)fRun.turned() * 9;
      for (int i = 0; i <= 20; ++i) {
        const float u = i / 20.f, d = 0.24f + 0.66f * u;
        const float y = 12.5f + 5.2f * wave * std::sin(u * kPi) * std::sin(u * 10 - run);
        const SkPoint o = at(kHinge + kDeep * d * s, y, back + kDeep * d * k);
        if (i) w.lineTo(o); else w.moveTo(o);
      }
      c->drawPath(w.detach(), round(SkColorSetA(ink, (U8CPU)std::lround(SkColorGetA(ink) * wave)), 1.4f));
    }
  }
  if (eye < kTop - 0.5f) {
    top(15.5f, q > 0 ? kHinge : kHinge + kThick, kTop, z);
    if (q > 0) quad(at(kHinge, kTop, back), at(nx, kTop, nz), at(nx + ox, kTop, nz + oz), at(kHinge + ox, kTop, back + oz), topTone);
  }
  if (q > 0) {
    c->drawRect(rear, solid);
    c->drawRect(pages, tone(way(1, 0.76f, q)));
  }
}

// ============================================================================================ Archive

BoxButton::BoxButton(std::function<void()> click) : MovingButton("", nullptr, std::move(click)) { pictured = true; }

void BoxButton::holds(size_t n) {
  if (n == fN) return;
  const bool more = fN != SIZE_MAX && n > fN;
  fN = n;
  if (more) fIn = run(0.95);
}

void BoxButton::hoverChanged() {
  WebButton::hoverChanged();
  if (hovered() && !running()) run(0.7);
}

void BoxButton::picture(SkCanvas* c, const Ctx&, const SkRect& r, SkColor ink) const {
  Field f(c, r, 26, 1);
  const float len = fIn ? 0.95f : 0.7f, u = ran() < 0 ? 0 : ran() / len, up = soft(std::min(u, 1 - u) * 5);
  // the box, with its handle left open
  SkPathBuilder box;
  box.setFillType(SkPathFillType::kEvenOdd);
  box.addRect(SkRect::MakeLTRB(3.5f, 10.5f, 22.5f, 22));
  box.addRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(9, 13.5f, 17, 15.7f), 1, 1));
  c->drawPath(box.detach(), fillP(ink));
  if (fIn && up > 0.6f && u < 0.6f) {
    const float y = way(0, 9, soft((u - 0.12f) * 2.6f));
    c->drawLine(10.5f, y, 18.5f, y, round(ink, 2.4f));
  }
  c->translate(1.5f, 9.2f);
  c->rotate(-17 * up);
  c->drawRect(SkRect::MakeLTRB(0, -5, 23, 0), fillP(ink));
}

// ============================================================================================ Snap

MagnetButton::MagnetButton(std::string text) : MovingButton(std::move(text), nullptr) { pictured = true; fStep = 0; }

void MagnetButton::snapped(double at) {
  if (std::fabs(at - fAt) < 1e-6) return;
  const bool first = fAt < -1e17;  // the place it was taken from is no snap
  fAt = at;
  if (!first && !(running() && ran() < kJump / 2)) run(kJump);
}

void MagnetButton::picture(SkCanvas* c, const Ctx&, const SkRect& r, SkColor ink) const {
  Field f(c, r, 26, 1);
  SkPaint line = round(ink, 4.6f);
  line.setStrokeCap(SkPaint::kButt_Cap);
  c->save();
  c->translate(26, 22);
  c->rotate(180);  // its poles look down, where the pieces come from
  c->drawPath(svg("M6.5 8V10.5a6.5 6.5 0 0 0 13 0V8M6.5 2V6M19.5 2V6"), line);
  c->restore();
  if (ran() < 0) return;
  const float u = std::clamp(ran() / (float)kJump, 0.f, 1.f), k = u * u;  // faster and faster, then it is there
  for (float s : {-1.f, 1.f}) c->drawCircle(13 + s * way(14, 6.5f, k), way(24.6f, 22.3f, k), 2.1f, fillP(ink));
}

// ============================================================================================ Time Machine

HistoryButton::HistoryButton(std::function<void()> click) : WebButton("", nullptr, std::move(click)) { pictured = true; }

void HistoryButton::turn() {
  if (standing() || MovingButton::calm || !window()) return;
  if (fLeft <= 0) { fLast = -1; fLeft = 1; animate(); }
  else if (fLeft < 0.5f) fLeft += 1;
}

bool HistoryButton::tick(double now) {
  if (fLeft <= 0) return false;
  if (fLast < 0) { fLast = now; return true; }
  if (now - fLast < 0.030) return true;
  const float dt = (float)std::min(now - fLast, 0.1);
  fLast = now;
  fLeft = std::max(0.f, fLeft - dt * std::min(1.7f, 0.12f + 4 * fLeft));  // it runs out softly
  invalidate();
  return fLeft > 0;
}

void HistoryButton::picture(SkCanvas* c, const Ctx&, const SkRect& r, SkColor ink) const {
  Field f(c, r, 25, 1);
  const SkPaint line = round(ink, 2.2f);
  c->drawPath(svg("M6.85 18.65A8.7 8.7 0 1 0 4.3 12.5M1.7 9.9L4.3 12.5L6.9 9.9"), line);
  c->translate(13, 12.5f);
  const float a = fLeft * 2 * kPi, b = 2.1f + 0.9f * std::sin(std::min(fLeft, 1.f) * kPi);  // the long hand and the short one
  c->drawLine(0, 0, 6 * std::sin(a), -6 * std::cos(a), line);
  c->drawLine(0, 0, 4.2f * std::sin(b), -4.2f * std::cos(b), line);
}

// ============================================================================================ Messages

BellButton::BellButton(std::function<void()> click) : MovingButton("", nullptr, std::move(click)) { pictured = true; }

void BellButton::picture(SkCanvas* c, const Ctx&, const SkRect& r, SkColor ink) const {
  Field f(c, r, 24, 1);
  const float t = ran(), a = t < 0 ? 0 : 22 * std::exp(-2.2f * t) * std::sin(t * 13) * std::min(1.f, ((float)kRing - t) * 4);
  c->translate(12, 2.5f);
  c->save();
  c->rotate(a * 1.5f);
  c->drawCircle(0, 17.6f, 2.5f, fillP(ink));
  c->restore();
  c->rotate(a);
  c->drawPath(svg("M-8.5 14C-6.200 11.8 -7 1 0 1S6.200 11.8 8.500 14z"), round(ink, 2));
}

// ============================================================================================ Energy saver

void LeafButton::picture(SkCanvas* c, const Ctx& x, const SkRect& r, SkColor ink) const {
  Field f(c, r, 24, 1);
  const SkColor col = fPaused ? withAlpha(ink, 0.45f) : hovered() ? ink : calmC(x.th.ok);
  // leaf and vein as one path: paused, the ink is see-through and their crossing would be brighter
  c->drawPath(svg("M20.500 3.500C11 3.500 4.500 7.500 4.500 14.500C4.500 17.500 6.500 19.500 9.500 19.500C17 19.500 20.500 13 20.500 3.500zM3.500 21C6 16 10 12 14.500 9.500"), round(col, 2));
}

// ============================================================================================ the keyboard window

KeysButton::KeysButton(std::function<void()> click) : MovingButton("", nullptr, std::move(click)) { pictured = true; }

uint32_t KeysButton::keyOf(int pitch) {
  static constexpr int key[12] = {0, 3, 1, 4, 2, 0, 3, 1, 4, 1, 4, 2};  // C C# D D# E F F# G G# A A# B
  return 1u << key[((pitch % 12) + 12) % 12];
}

void KeysButton::hold(uint32_t keys) {
  if (keys == fHeld) return;
  const uint32_t up = fHeld & ~keys;
  fHeld = keys;
  const uint32_t was = fShown;
  if (Tween::instant || !window()) fShown = keys;
  else {
    fShown |= keys;
    if (up) run(0.11, true);  // a short note can be seen too
  }
  if (fShown != was) invalidate();
}

void KeysButton::setQwerty(bool on) {
  if (on == fQwerty) return;
  fQwerty = on;
  setText(on ? "Qwerty" : "Keyboard");
  invalidate();
}

// three solid white keys, the two black ones are the gaps between them (Ilja's pick, 28 Dec 2026)
void KeysButton::picture(SkCanvas* c, const Ctx& x, const SkRect& r, SkColor ink) const {
  static const char* const white[3] = {"M1 1h4.200v13h2.300v9H2.200A1.200 1.200 0 0 1 1 21.800z", "M10.300 1h3.400v13h1.800v9h-7v-9h1.800z", "M18.800 1H23v20.800a1.200 1.200 0 0 1-1.200 1.200h-5.300v-9h2.300z"};
  const bool on = onFn ? onFn() : fOn;
  const SkColor down = x.th.flat ? (on ? x.th.ink : x.th.accent) : pageC(0xff4cc9f0);
  if (fQwerty) {  // a computer keyboard: whole points, so that every key is sharp
    const float x0 = std::round(r.centerX()) - 12, y0 = std::round(r.centerY()) - 7;
    SkPaint edge = fillP(ink);
    edge.setAntiAlias(true);
    edge.setStyle(SkPaint::kStroke_Style);
    edge.setStrokeWidth(1);
    c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(x0 + 0.5f, y0 + 0.5f, 22, 13), 1.5f, 1.5f), edge);
    for (int row = 0; row < 2; ++row)
      for (int i = 0; i < 6; ++i) c->drawRect(SkRect::MakeXYWH(x0 + 3 + 3 * i, y0 + 3 + 3 * row, 2, 2), fillP(row == 1 && i < 5 && ((fShown >> i) & 1) ? down : ink));
    c->drawRect(SkRect::MakeXYWH(x0 + 3, y0 + 9, 2, 2), fillP(ink));
    c->drawRect(SkRect::MakeXYWH(x0 + 6, y0 + 9, 11, 2), fillP(ink));
    c->drawRect(SkRect::MakeXYWH(x0 + 18, y0 + 9, 2, 2), fillP(ink));
    return;
  }
  Field f(c, r, 24, 0);
  for (int i = 0; i < 3; ++i) c->drawPath(svg(white[i]), fillP((fShown >> i) & 1 ? down : ink));
  for (int i = 0; i < 2; ++i) if ((fShown >> (3 + i)) & 1) c->drawRect(SkRect::MakeXYWH(i ? 14.9f : 6.4f, 1, 2.7f, 11.8f), fillP(down));
}

// ============================================================================================ Low latency

BoltButton::BoltButton(std::string text, std::function<void()> click) : MovingButton(std::move(text), nullptr, std::move(click)) { pictured = true; }

void BoltButton::picture(SkCanvas* c, const Ctx&, const SkRect& r, SkColor ink) const {
  Field f(c, r, 24, 1);
  c->drawPath(svg("M13.6 1.5L4.6 13.4H11L9.4 22.500L19 10H12.700z"), fillP(ink));
  if (ran() < 0) return;
  const float t = ran() / (float)kPass;
  static constexpr float streak[2][4] = {{6, 0, 9, 3}, {17, 0.3f, 7, 0}};  // height, when, how long, how far from the bolt
  for (auto& s : streak) {
    const float u = std::clamp((t - s[1]) / 0.7f, 0.f, 1.f);
    if (u <= 0 || u >= 1) continue;
    const float end = way(5, -12, soft(u)) - s[3], len = s[2] * std::sin(u * kPi);
    c->drawLine(end, s[0], end + len, s[0], round(withAlpha(ink, 0.6f * std::sin(u * kPi)), 1.8f));
  }
}

// ============================================================================================ Record automation

AutoButton::AutoButton(std::string text, std::function<void()> click) : WebButton(std::move(text), nullptr, std::move(click)) { pictured = true; }

void AutoButton::picture(SkCanvas* c, const Ctx&, const SkRect& r, SkColor ink) const {
  Field f(c, r.makeOffset(0, r.height() * 0.235f), 24, r.height() * 0.41f);  // its field is 24 wide and 16 high
  c->drawPath(svg("M4.800 11.300L9.600 5.700M13.200 5.500l5 4.800"), round(ink, 1.6f));
  for (const SkPoint& p : {SkPoint{3.6f, 12.6f}, SkPoint{11.4f, 3.8f}, SkPoint{19.7f, 11.8f}}) c->drawCircle(p, 2.1f, round(ink, 1.6f));
}

// ============================================================================================ the Mixer's sliders

// Short on purpose (Ilja, 26 Dec 2026): seen, and over before anyone waits for it
double slidersLength(SlidersMove m) { return m == SlidersMove::Close ? 0.3 : m == SlidersMove::Open ? 0.26 : 0; }

SlidersPose slidersAt(SlidersMove m, float t, const float (&at)[3]) {
  SlidersPose p;
  for (int i = 0; i < 3; ++i) p.y[i] = at[i];
  if (m != SlidersMove::Open) return p;
  const float u = std::clamp(t / (float)slidersLength(m), 0.f, 1.f);
  static constexpr float kWay[3] = {-1, 1, -1};  // the outer two go up while the middle one goes down
  for (int i = 0; i < 3; ++i) {
    const float s = std::clamp((u - i * 0.08f) / (1 - 2 * 0.08f), 0.f, 1.f);
    p.y[i] = std::clamp(at[i] + kWay[i] * 4.5f * std::sin(s * 2 * kPi) * (1 - 0.45f * s), SlidersPose::kUp, SlidersPose::kDown);
  }
  return p;
}

void drawSliders(SkCanvas* c, const SkRect& r, const SlidersPose& p, SkColor ink) {
  constexpr float kTop = 1.5f, kEnd = 22.5f, kRing = 3;
  Field f(c, r, SlidersPose::kWide);
  for (int i = 0; i < 3; ++i) {
    const float x = 4.5f + 9.5f * i;  // the ring is hollow: its rail stops at it
    c->drawLine(x, kTop, x, p.y[i] - kRing, round(ink, 1.8f));
    c->drawLine(x, p.y[i] + kRing, x, kEnd, round(ink, 1.8f));
    c->drawCircle(x, p.y[i], kRing, round(ink, 1.8f));
  }
}

// ============================================================================================ T+ and the moon

void drawTimeSign(SkCanvas* c, const Ctx& x, const TimeSign& s, float k, float turn, SkColor amber, SkColor planet) {
  const SkFont f = x.text.inter(x.th.flat ? 600 : 700, s.size);
  const float half = s.size * 0.36f;  // from the letters' middle down to the line they stand on
  const float wT = utf8::width(f, "T");
  if (k <= 0) {
    const SkPoint t{s.plus.x() - utf8::width(f, "T+") + utf8::width(f, "+") / 2, s.plus.y() + half};
    utf8::draw(c, "T+", t.x(), t.y(), f, fillP(amber));
    return;
  }
  const float go = soft(k), a = turn * 2 * kPi + 0.6f, tilt = -18 * kPi / 180, rx = s.r * 2.25f, ry = s.r * 0.95f;
  const float ox = rx * std::cos(a), oy = ry * std::sin(a);
  const SkPoint orbit{s.at.x() + ox * std::cos(tilt) - oy * std::sin(tilt), s.at.y() + ox * std::sin(tilt) + oy * std::cos(tilt)};
  // the + takes a bow over the planet on its way to the orbit
  const SkPoint moon{way(s.plus.x(), orbit.x(), go), way(s.plus.y(), orbit.y(), go) - s.r * 1.1f * std::sin(go * kPi)};
  const bool before = k < 1 || std::sin(a) > 0;  // nearer to us than the planet
  auto drawMoon = [&] {
    const float arm = s.size * 0.27f * (1 - soft(k * 1.5f));
    if (arm > 0.2f) {
      const SkPaint p = round(amber, s.size * 0.12f);
      c->drawLine(moon.x() - arm, moon.y(), moon.x() + arm, moon.y(), p);
      c->drawLine(moon.x(), moon.y() - arm, moon.x(), moon.y() + arm, p);
    }
    c->drawCircle(moon, s.r * 0.46f * soft(k * 1.6f - 0.2f), fillP(amber));
  };
  {
    SkAutoCanvasRestore ar(c, true);
    c->rotate(-18, s.at.x(), s.at.y());
    c->drawOval(SkRect::MakeLTRB(s.at.x() - rx, s.at.y() - ry, s.at.x() + rx, s.at.y() + ry), round(withAlpha(planet, 0.42f * soft(k * 2 - 1)), 1));
  }
  if (!before) drawMoon();
  c->drawCircle(s.at, s.r * soft(k * 1.4f - 0.1f), fillP(planet));
  if (const float t = 1 - soft(k * 1.5f); t > 0.02f) {  // the T goes into the planet
    const SkPoint rest{s.plus.x() - utf8::width(f, "T+") + utf8::width(f, "+") / 2 + wT / 2, s.plus.y()};
    SkAutoCanvasRestore ar(c, true);
    c->translate(way(s.at.x(), rest.x(), t), way(s.at.y(), rest.y(), t));
    c->scale(t, t);
    utf8::draw(c, "T", -wT / 2, half, f, fillP(amber));
  }
  if (before) drawMoon();
}

}  // namespace fn::ui
