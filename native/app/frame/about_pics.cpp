// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The About window's eight pictures (Ilja, 31 Dec 2026: "a picture each", floating, without a ground, "stylized and matched with how
// the axolotl looks"): small wire models in the axolotl's manner, turned and seen a little from above, the far lines fainter. The room
// goes all the way round. Each moves in three different ways, as the map does (about_map.cpp):
// - the window opens: every picture does once what it is about;
// - the pointer on it: it leans towards the pointer and comes nearer;
// - now and then, one after the other and much slower: it turns once by itself.
// In between it stands still and costs nothing: only the picture that moves is painted, and only in its own rectangle.
#include <algorithm>
#include <cmath>
#include <vector>

#include "core/safe_text.h"
#include "core/ui/theme.h"
#include "frame/about_parts.h"
#include "frame/axolotl.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"

namespace fn::frame {
using namespace ui;

namespace {

constexpr float kPi = (float)M_PI;
constexpr double kOpen = 2.2, kTurn = 10, kRest = 6;  // seconds: the first move, the slow turn, between two slow turns

struct P3 { float x, y, z; };  // right, away from us, up

float part(float t, float a, float b) { return std::clamp((t - a) / (b - a), 0.f, 1.f); }
float bump(float t, float at, float w) { const float k = std::fabs(t - at) / w; return k >= 1 ? 0 : (1 - k * k) * (1 - k * k); }
SkColor mixed(SkColor a, SkColor b, float t) {
  const auto m = [t](int p, int q) { return (int)std::lround(p + (q - p) * t); };
  return SkColorSetRGB(m(SkColorGetR(a), SkColorGetR(b)), m(SkColorGetG(a), SkColorGetG(b)), m(SkColorGetB(a), SkColorGetB(b)));
}

// what every picture draws with: a turned, tilted space of about -1 .. 1
struct Pen {
  SkCanvas* c;
  SkColor teal, violet, blue, pink, amber, ground;
  float yaw, tilt, k;  // k = points per unit

  P3 turned(P3 p) const {
    const float ca = std::cos(yaw), sa = std::sin(yaw), ct = std::cos(tilt), st = std::sin(tilt);
    const float x = ca * p.x - sa * p.y, y = sa * p.x + ca * p.y;
    return {x, ct * y - st * p.z, st * y + ct * p.z};
  }
  SkPoint at(P3 p) const { const P3 q = turned(p); const float f = 6 / (6 + q.y) * k; return {q.x * f, -q.z * f}; }
  float near(P3 p) const { return std::clamp(0.72f - 0.38f * turned(p).y, 0.28f, 1.f); }  // lines at the back are fainter
  void line(P3 a, P3 b, SkColor col, float w = 1.1f, float a01 = 1) const {
    const float n = near({(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2});
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeCap(SkPaint::kRound_Cap);
    p.setStrokeWidth(w);
    p.setColor(withAlpha(col, n * a01));
    c->drawLine(at(a), at(b), p);
  }
  void shape(const std::vector<P3>& v, SkColor col, float fillA, float lineA, float w = 1.1f) const {
    SkPathBuilder b;
    P3 m{0, 0, 0};
    for (size_t i = 0; i < v.size(); ++i) {
      i ? b.lineTo(at(v[i])) : b.moveTo(at(v[i]));
      m.x += v[i].x / v.size(); m.y += v[i].y / v.size(); m.z += v[i].z / v.size();
    }
    b.close();
    const SkPath path = b.detach();
    SkPaint p;
    p.setAntiAlias(true);
    if (fillA > 0) { p.setColor(withAlpha(col, fillA)); c->drawPath(path, p); }
    if (lineA <= 0) return;
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeJoin(SkPaint::kRound_Join);
    p.setStrokeWidth(w);
    p.setColor(withAlpha(col, lineA * near(m)));
    c->drawPath(path, p);
  }
  void flat(float x0, float y0, float x1, float y1, float z, SkColor col, float fillA, float lineA, float w = 1.1f) const {
    shape({{x0, y0, z}, {x1, y0, z}, {x1, y1, z}, {x0, y1, z}}, col, fillA, lineA, w);
  }
  void wall(float x0, float z0, float x1, float z1, float y, SkColor col, float fillA, float lineA, float w = 1.1f) const {
    shape({{x0, y, z0}, {x1, y, z0}, {x1, y, z1}, {x0, y, z1}}, col, fillA, lineA, w);
  }
  void dot(P3 m, float r, SkColor col, float a = 1) const {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(withAlpha(col, a));
    c->drawCircle(at(m), r * k * 6 / (6 + turned(m).y), p);
  }
};

// t: 0..1 through the first move; at rest it is 1

// the way through the layers: the key's plate, the engine's, the speaker's, and the screen's beside them
void path(const Pen& p, float t) {
  const float z[3] = {0.78f, 0, -0.78f};
  const SkColor col[3] = {p.violet, p.teal, p.teal};
  const float fall = 1 - 2 * part(t, 0.1f, 0.62f);  // the sound goes straight down, the picture later
  for (int i = 2; i >= 0; --i) {
    const float hit = bump(t, i == 0 ? 0.1f : i == 1 ? 0.36f : 0.62f, 0.2f);
    p.flat(-0.95f, -0.62f, 0.95f, 0.62f, z[i], col[i], 0.10f + 0.25f * hit, 1);
    if (i == 0) for (int n = 1; n < 6; ++n) p.line({-0.95f + 0.317f * n, -0.62f, z[0]}, {-0.95f + 0.317f * n, 0.62f, z[0]}, p.violet, 0.8f, 0.6f);
    if (i == 1) for (int n = 0; n < 24; ++n) {
      const auto w = [](int j) { return 0.34f * std::sin(j * 0.785f) * std::sin(kPi * j / 24); };
      p.line({-0.8f + n / 15.f, w(n), 0}, {-0.8f + (n + 1) / 15.f, w(n + 1), 0}, p.teal, 1, 0.8f);
    }
    if (i == 2) for (float r : {0.2f, 0.36f, 0.5f}) for (int n = 0; n < 24; ++n) {
      const float a = n * kPi / 12, b = a + kPi / 12;
      p.line({-0.3f + r * std::cos(a), r * std::sin(a), z[2]}, {-0.3f + r * std::cos(b), r * std::sin(b), z[2]}, p.teal, 1, 0.8f);
    }
    if (i > 0) p.line({-0.3f, 0, z[i]}, {-0.3f, 0, z[i - 1]}, p.teal, 1.8f);
  }
  for (int n = 0; n < 8; ++n) p.line({0.6f, 0, 0.78f - n * 0.195f}, {0.6f, 0, 0.78f - n * 0.195f - 0.1f}, p.pink, 1.2f, 0.9f);
  if (t < 1 && t > 0.1f) {
    p.dot({-0.3f, 0, 0.78f * fall}, 0.10f, p.teal);
    p.dot({0.6f, 0, 0.78f * (1 - 2 * part(t, 0.3f, 0.95f))}, 0.07f, p.pink);
  }
}

// a pad controller lying before us
void push(const Pen& p, float t) {
  p.flat(-1, -1, 1, 1, -0.13f, p.blue, 0, 0.55f);
  for (float x : {-1.f, 1.f}) for (float y : {-1.f, 1.f}) p.line({x, y, -0.13f}, {x, y, 0}, p.blue, 1, 0.7f);
  p.flat(-1, -1, 1, 1, 0, p.blue, 0.08f, 1);
  p.flat(-0.62f, 0.74f, 0.62f, 0.92f, 0, p.amber, 0.25f, 0.9f, 0.9f);  // its display
  static const int kLit[64] = {1, 0, 0, 2, 0, 0, 3, 0, 0, 1, 0, 0, 2, 0, 0, 0, 0, 0, 1, 0, 0, 2, 0, 4, 3, 0, 0, 1, 0, 0, 2, 0, 0, 3, 0, 0, 1, 0, 0, 0, 0, 0, 4, 0, 0, 1, 0, 2, 2, 0, 0, 0, 4, 0, 0, 0, 0, 2, 0, 3, 0, 0, 1, 0};
  const SkColor cols[5] = {p.blue, p.teal, p.violet, p.pink, p.amber};
  for (int j = 7; j >= 0; --j)
    for (int i = 0; i < 8; ++i) {
      const float x = -0.8f + i * 0.2f, y = -0.9f + j * 0.19f, d = std::hypot(i - 3.5f, j - 3.5f) / 5;
      const int l = kLit[j * 8 + i];
      const float wave = t >= 1 ? 0 : bump(t, 0.15f + 0.6f * d, 0.16f);
      p.flat(x + 0.02f, y + 0.02f, x + 0.18f, y + 0.17f, 0.02f + 0.12f * wave, l ? cols[l] : wave > 0 ? p.teal : p.blue, std::min(0.9f, (l ? 0.55f : 0.04f) + 0.6f * wave), l ? 0.9f : 0.4f, 0.7f);
    }
}

// the grid goes to the hits that were played
void follow(const Pen& p, float t) {
  static const float kHit[7] = {-1, -0.60f, -0.36f, 0.06f, 0.30f, 0.74f, 1};
  const float k = easeInOut(part(t, 0.15f, 0.8f));
  for (int n = 0; n < 60; ++n) {  // the recording along the floor
    const float x = -1 + n / 30.f;
    float a = 0.05f;
    for (float h : kHit) if (x >= h - 0.01f) a = std::max(a, 0.36f * std::exp(-(x - h) * 7));
    p.line({x, -0.1f - a, -0.45f}, {x, -0.1f + a, -0.45f}, p.teal, 1, 0.9f);
  }
  for (int i = 6; i >= 0; --i) {
    const float even = -1 + i / 3.f, x = even + (kHit[i] - even) * k;
    p.shape({{x, -0.5f, -0.45f}, {x, 0.3f, -0.45f}, {x, 0.3f, 0.6f}, {x, -0.5f, 0.6f}}, p.blue, 0.09f, 0.95f);
    p.dot({kHit[i], -0.1f, -0.45f}, 0.055f, p.amber);
  }
  for (int i = 0; i < 6; ++i) {
    const auto at = [&](int j) { const float even = -1 + j / 3.f; return P3{even + (kHit[j] - even) * k, 0.3f, 0.6f}; };
    p.line(at(i), at(i + 1), p.violet, 1.4f);
  }
}

// clips standing in their tracks, one of each is playing
void live(const Pen& p, float t) {
  static const int kPlays[5] = {1, 0, 2, 1, 0};
  const SkColor cols[5] = {p.amber, p.teal, p.violet, p.blue, p.pink};
  for (int i = 0; i < 5; ++i) {
    const float x = -1 + i * 0.41f, on = t >= 1 ? 1 : part(t, 0.12f + i * 0.13f, 0.3f + i * 0.13f);
    for (int j = 2; j >= 0; --j) {
      const bool plays = kPlays[i] == j;
      const float z = 0.32f - j * 0.5f, up = plays ? 0.22f * on : 0;
      p.wall(x, z, x + 0.33f, z + 0.38f, -up, cols[i], plays ? 0.12f + 0.55f * on : 0.07f, plays ? 1 : 0.6f);
      if (plays && t < 1 && on >= 1) {
        const float q = x + 0.33f * part(t, 0.3f + i * 0.13f, 1);
        p.line({q, -up - 0.01f, z}, {q, -up - 0.01f, z + 0.38f}, p.ground, 1.4f);
      }
    }
  }
}

// a still surface that one sound runs over
void sound(const Pen& p, float t) {
  constexpr int kRings = 7, kPts = 40;
  const auto h = [&](float r) { return 0.30f * std::cos(r * 9 - (t >= 1 ? 0 : t * 4 * kPi)) * std::exp(-r * 1.7f); };
  for (int i = kRings; i >= 1; --i) {
    const float r = i / float(kRings) * 0.98f;
    const SkColor col = mixed(p.teal, p.violet, (i - 1) / float(kRings - 1));
    for (int n = 0; n < kPts; ++n) {
      const float a = n * 2 * kPi / kPts, b = a + 2 * kPi / kPts;
      p.line({r * std::cos(a), r * std::sin(a), h(r)}, {r * std::cos(b), r * std::sin(b), h(r)}, col, 1.1f);
    }
  }
  for (int n = 0; n < 12; ++n)
    for (int i = 0; i < kRings; ++i) {
      const float a = n * kPi / 6, r = (i + 0.15f) / kRings * 0.98f, q = (i + 1) / float(kRings) * 0.98f;
      p.line({r * std::cos(a), r * std::sin(a), h(r)}, {q * std::cos(a), q * std::sin(a), h(q)}, p.blue, 0.8f, 0.45f);
    }
}

// the room with its sounds round the listener
void room(const Pen& p, float) {
  for (float z : {-0.6f, 0.6f}) p.flat(-0.85f, -0.85f, 0.85f, 0.85f, z, p.blue, z < 0 ? 0.08f : 0, z < 0 ? 1 : 0.6f);
  for (float x : {-0.85f, 0.85f}) for (float y : {-0.85f, 0.85f}) p.line({x, y, -0.6f}, {x, y, 0.6f}, p.blue, 1, 0.7f);
  for (int i = -1; i <= 1; ++i) {
    p.line({i * 0.425f, -0.85f, -0.6f}, {i * 0.425f, 0.85f, -0.6f}, p.blue, 0.7f, 0.35f);
    p.line({-0.85f, i * 0.425f, -0.6f}, {0.85f, i * 0.425f, -0.6f}, p.blue, 0.7f, 0.35f);
  }
  const struct { P3 at; SkColor col; float r; } s[] = {{{-0.55f, 0.45f, 0.25f}, p.pink, 0.11f}, {{0.6f, 0.3f, -0.2f}, p.amber, 0.12f}, {{0.1f, 0.65f, 0.42f}, p.violet, 0.1f}, {{0.45f, -0.6f, 0.15f}, p.teal, 0.11f}, {{-0.6f, -0.4f, -0.3f}, p.violet, 0.09f}};
  for (auto& q : s) {
    p.line(q.at, {q.at.x, q.at.y, -0.6f}, q.col, 0.9f, 0.6f);
    p.dot(q.at, q.r * 1.9f, q.col, 0.16f);
    p.dot(q.at, q.r, q.col);
  }
  p.line({0, 0, -0.6f}, {0, 0, -0.28f}, p.teal, 2);
  p.dot({0, 0, -0.2f}, 0.1f, p.teal);
}

// the sound goes through the plug-ins, each in a place of its own: one fails, the sound goes over it
void steady(const Pen& p, float t) {
  constexpr int kBad = 2;
  const float off = t >= 1 ? 1 : easeOut(part(t, 0.25f, 0.45f));  // it drops, and stays dropped in the still picture
  const SkColor cols[5] = {p.blue, p.violet, p.amber, p.blue, p.violet};
  const auto x = [](int i) { return -0.9f + 0.45f * i; };
  const auto over = [&](float at) { return 0.78f * off * bump(at, x(kBad), 0.45f); };  // how high the way is here
  for (int i = 4; i >= 0; --i) {
    const bool bad = i == kBad;
    const float drop = bad ? -0.34f * off : 0, a = bad ? 1 - 0.55f * off : 1;
    p.shape({{x(i), -0.5f, drop - 0.5f}, {x(i), 0.5f, drop - 0.5f}, {x(i), 0.5f, drop + 0.5f}, {x(i), -0.5f, drop + 0.5f}}, cols[i], (bad ? 0.05f : 0.13f) * a, a);
    if (bad && off > 0.5f) {  // a cross on it
      p.line({x(i), -0.2f, drop - 0.2f}, {x(i), 0.2f, drop + 0.2f}, p.pink, 1.5f);
      p.line({x(i), 0.2f, drop - 0.2f}, {x(i), -0.2f, drop + 0.2f}, p.pink, 1.5f);
    }
  }
  for (int n = 0; n < 48; ++n) {
    const float a = -1.2f + n * 0.05f, b = a + 0.05f;
    p.line({a, 0, over(a)}, {b, 0, over(b)}, p.teal, 1.9f);
  }
  if (t < 1) { const float a = -1.2f + 2.4f * part(t, 0.4f, 0.95f); p.dot({a, 0, over(a)}, 0.09f, p.teal); }
}

// a wave, and a piece of it up close: it stands on whole pixels
void sharp(const Pen& p, float t) {
  const auto wave = [](float x) { return 0.5f * std::sin(x * 7 + 0.6f) * (0.55f + 0.45f * std::cos(x * 2.3f)); };
  constexpr float yb = 0.55f, wz = 0.55f, cx = -0.42f, half = 0.15f;  // the plate with the wave, how large it is, and the piece
  p.wall(-1, -0.12f, 1, 0.98f, yb, p.blue, 0.07f, 0.8f);
  for (int n = 0; n < 48; ++n) {
    const float a = -0.96f + n * 0.04f, b = a + 0.04f;
    p.line({a, yb, 0.43f + wz * wave(a)}, {b, yb, 0.43f + wz * wave(b)}, p.teal, 1.4f);
  }
  const float cz = 0.43f + wz * wave(cx), in = t >= 1 ? 1 : easeInOut(part(t, 0.1f, 0.6f));
  p.wall(cx - half, cz - half, cx + half, cz + half, yb - 0.01f, p.amber, 0, 1, 1.2f);
  // the piece comes to us and grows
  const auto mix = [in](float a, float b) { return a + (b - a) * in; };
  const float h = mix(half, 0.62f), x0 = mix(cx, 0.28f), z0 = mix(cz, -0.32f), y = mix(yb, -0.6f);
  for (float a : {-1.f, 1.f}) for (float b : {-1.f, 1.f}) p.line({cx + a * half, yb, cz + b * half}, {x0 + a * h, y, z0 + b * h}, p.amber, 0.8f, 0.5f);
  p.wall(x0 - h, z0 - h, x0 + h, z0 + h, y, p.ground, 0.85f, 0);
  constexpr int n = 7;
  const float s = 2 * h / n;
  for (int i = 0; i < n; ++i) {
    const float top = (wz * (wave(cx + half * (2 * (i + 0.5f) / n - 1)) - wave(cx)) / half + 1) / 2 * n;
    for (int j = 0; j < n; ++j)
      p.wall(x0 - h + i * s + 0.01f, z0 - h + j * s + 0.01f, x0 - h + (i + 1) * s - 0.01f, z0 - h + (j + 1) * s - 0.01f, y - 0.01f, p.teal, j < std::lround(top) ? 0.8f : 0.05f, 0.35f, 0.6f);
  }
  p.wall(x0 - h, z0 - h, x0 + h, z0 + h, y - 0.02f, p.amber, 0, 1, 1.4f);
}

struct Kind { const char* id; void (*draw)(const Pen&, float); float yaw, tilt, size, turn; };  // turn = how far the slow one goes round
const Kind kKinds[] = {{"path", path, -0.5f, 0.42f, 0.80f, 0.8f}, {"push", push, 0, 0.72f, 0.92f, 0.7f}, {"follow", follow, -0.45f, 0.38f, 0.92f, 0.7f}, {"live", live, -0.42f, 0.30f, 0.92f, 0.7f},
                       {"sound", sound, 0.2f, 0.62f, 0.86f, 2 * kPi}, {"room", room, 0.55f, 0.42f, 0.88f, 2 * kPi}, {"steady", steady, -0.55f, 0.22f, 0.86f, 0.6f}, {"sharp", sharp, -0.38f, 0.16f, 0.86f, 0.7f}};

class Pic : public PicView, NowAndThen {
 public:
  Pic(int order, const std::string& id, std::string name, std::string what, std::function<void()> press)
      : fOrder(order), fName(std::move(name)), fWhat(std::move(what)), fPress(std::move(press)) {
    for (const Kind& k : kKinds) if (id == k.id) fKind = &k;
    if (fPress) cursor = Cursor::Point;
  }
  std::string describe() const override { return fName; }
  void open() override {
    stilled();
    fLean.jump(0);
    if (standing()) return;
    fOpen = true;
    animate();
  }
  void stilled() override { fOpen = fSlow = false; fT0 = -1; never(); }
  bool tick(double now) override {
    bool more = false;
    if (fOpen) {
      if (fT0 < 0) fT0 = now + 0.1 * fOrder;
      more = fOpen = now < fT0 + kOpen;
      if (!fOpen) after(kRest + (kTurn + kRest) * fOrder);  // the slow ones come one after the other
    }
    if (fAim) { fLean.start(fLean.at(now), hovered() ? 1 : 0, now, 0.3); fAim = false; }
    fNow = now;
    picChanged();
    return more | fLean.running(now);
  }
  void slowTick(double now) override {
    for (const View* v = this; v; v = v->parent()) if (v->hidden()) return;  // it opens anew when its side comes
    if (fOpen) return;
    if (!NowAndThen::may() || (!fSlow && hovered())) { fSlow = false; picChanged(); after(kRest); return; }
    if (!fSlow) fSlowAt = now;
    fSlowK = float((now - fSlowAt) / kTurn);
    fSlow = fSlowK < 1;
    picChanged();
    after(fSlow ? 0.05 : kRest + (kTurn + kRest) * 7);  // 20 pictures a second while it turns
  }
  void hoverChanged() override {
    fAim = true;
    invalidate();
    animate();
  }
  bool pointer(const PointerEvent& e, SkPoint at) override {
    if (e.kind == PointerEvent::Move) {
      const SkSize s{bounds().width(), bounds().height()};
      fPx = std::clamp(at.x() / s.width() * 2 - 1, -1.f, 1.f);
      fPy = std::clamp(at.y() / s.height() * 2 - 1, -1.f, 1.f);
      if (hovered() && !standing()) picChanged();
      return false;
    }
    if (!fPress || e.button != 0) return false;
    if (e.kind == PointerEvent::Down) return true;
    if (e.kind == PointerEvent::Up && hovered()) { fPress(); return true; }
    return false;
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    const float u = this->u, lean = standing() ? 0 : fLean.at(fNow);
    if (fKind) {
      Pen p{c, mapInk(x.th, "sound"), mapInk(x.th, "notes"), mapInk(x.th, "song"), mapInk(x.th, "screen"), mapInk(x.th, "work"), x.th.panel, fKind->yaw, fKind->tilt, 0};
      const float t = fOpen ? fT0 < 0 ? 0 : std::clamp(float((fNow - fT0) / kOpen), 0.f, 0.999f) : 1;
      if (fOpen && fKind->turn > 6) p.yaw += fKind->draw == room ? 2 * kPi * easeInOut(t) : 0;  // the room's own move is to go round
      if (fSlow) {
        const float s = fSlowK, e = s * s * (3 - 2 * s);
        p.yaw += fKind->turn > 6 ? 2 * kPi * e : fKind->turn * std::sin(2 * kPi * s) * std::sin(kPi * s);
      }
      p.yaw += 0.45f * lean * fPx;
      p.tilt = std::max(0.05f, p.tilt + 0.25f * lean * fPy);
      p.k = kPicH / 2 * u * fKind->size * (1 + 0.09f * lean);
      c->save();
      c->translate(kPicW / 2 * u, kPicH / 2 * u);
      fKind->draw(p, t);
      c->restore();
    }
    const SkFont name = x.text.inter(600, 14 * u), what = x.text.inter(400, 12 * u);
    const float tx = (kPicW + 14) * u, room = bounds().width() - tx;
    std::vector<std::string> rows{""};
    for (size_t at = 0; at < fWhat.size();) {
      const size_t end = std::min(fWhat.find(' ', at), fWhat.size());
      const std::string word = fWhat.substr(at, end - at), more = rows.back().empty() ? word : rows.back() + " " + word;
      if (rows.back().empty() || utf8::width(what, more) <= room) rows.back() = more; else rows.push_back(word);
      at = end + 1;
    }
    SkPaint ink;
    ink.setAntiAlias(true);
    ink.setColor(fPress && hovered() ? x.th.accent : x.th.ink);
    float y = kPicH / 2 * u - (rows.size() * 16.f + 4) / 2 * u + 3 * u;
    utf8::draw(c, fName, tx, y, name, ink);
    ink.setColor(x.th.lab);
    y += 19 * u;
    for (const std::string& r : rows) { utf8::draw(c, r, tx, y, what, ink); y += 16 * u; }
  }

 private:
  void picChanged() { invalidate(SkRect::MakeWH((kPicW + 8) * u, bounds().height())); }
  int fOrder;
  std::string fName, fWhat;
  std::function<void()> fPress;
  const Kind* fKind = nullptr;
  bool fOpen = false, fSlow = false, fAim = false;
  double fT0 = -1, fNow = 0, fSlowAt = 0;
  float fSlowK = 0;
  float fPx = 0, fPy = 0;
  Tween fLean;
};

}  // namespace

PicView* addAboutPic(View& parent, int order, const std::string& id, std::string name, std::string what, std::function<void()> press) {
  return parent.add<Pic>(order, id, std::move(name), std::move(what), std::move(press));
}

}  // namespace fn::frame
