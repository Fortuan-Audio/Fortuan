// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "arrange/fortuan_logo.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "arrange/draw_util.h"
#include "include/core/SkBlendMode.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"

namespace fn::ui {

namespace {
// the logo's own measures in a 1024 square, as tools/native-app/make_logo.py has them (Ilja's pick, 2 Jan 2027)
constexpr float kPi = 3.14159265f;
constexpr float kPillL = 139.2f, kTall = 390, kTop = 317, kBot = 707, kMidY = 512, kWide = 1.62f * kTall, kPillR = kPillL + kWide;
constexpr float kLine = 0.0955f * kTall;   // the wave's line in its first swing, and the end line of a large logo
constexpr float kBarTall = 0.98f * kTall, kOther = 80;
// the wave: seven swings in three steps (1, 2, 4), each step lower and shorter; its line gets finer as they get lower
constexpr int kSwings = 7, kStep[kSwings] = {0, 1, 1, 2, 2, 2, 2};
constexpr float kHigh[3] = {1, 0.475f, 0.475f * 0.475f}, kLong[3] = {1, 0.55f, 0.55f * 0.55f}, kTaper = 0.31f;
constexpr float kAir = 1.25f;  // line widths between the wave and the pill's ends
constexpr float kFirst = (kWide - kLine * (1 + 2 * kAir)) / (kLong[0] + 2 * kLong[1] + 4 * kLong[2]), kPeak = 0.79f * (kTall / 2 - 1.4f * kLine);
// the dots of docs/brand/fortuan-logo-dots.svg in the same units: their line, radii, the gap in a group and between groups
constexpr float kDotY = 844, kDotR[3] = {27.7f, 40.1f, 58.1f}, kDotGap = 16.6f, kGroupGap = 44.3f, kDotMid = 474;
constexpr int kDotN[3] = {4, 2, 1};

float groupWidth(int g) { return kDotN[g] * 2 * kDotR[g] + (kDotN[g] - 1) * kDotGap; }
// the dots start so far left that the middle of the pair of dots is on kDotMid
float dotsLeft() { return kDotMid - groupWidth(1) / 2 - kGroupGap - groupWidth(0); }
float dotsRight() { return kDotMid + groupWidth(1) / 2 + kGroupGap + groupWidth(2); }

// what `each` adds up to over the swings as far as `p` (0 to 7)
float sum(const float (&each)[3], float p) {
  const int k = std::clamp((int)p, 0, kSwings - 1);
  float v = 0;
  for (int i = 0; i < k; ++i) v += each[kStep[i]];
  return v + each[kStep[k]] * (p - (float)k);
}

// the wave's outline from its left end to the part `upTo` of its length, to be filled
// `run` mixes it with a wave of one height that travels to the right
// `other` mixes it with the kept version (G1 of round 7: every swing as tall as the others), which `at` moves along
SkPath wave(float upTo, float run, float at, float other) {
  constexpr int kN = kSwings * 48;  // points: fewer show as flats when the logo is large
  const float room = kFirst * sum(kLong, kSwings), from = kPillL + kLine * (kAir + 0.5f);
  std::vector<SkPoint> mid;
  std::vector<float> half;
  for (int i = 0; i <= kN; ++i) {
    const float p = (float)(i * kSwings) / kN, high = kHigh[kStep[std::min(kSwings - 1, (int)p)]];
    const float x = kFirst * sum(kLong, p), u = x / room;
    if (i > 1 && u > upTo) break;
    const float still = high * (1 - other) * std::sin(p * kPi) + kOther / kPeak * other * std::sin(p * kPi - at * other);
    mid.push_back({from + x, kMidY - kPeak * (run > 0 ? still + (0.85f * std::sin(u * kPi) * std::sin(u * 9 - at) - still) * run : still)});
    const float a = std::max(0.f, p - 0.5f), b = std::min((float)kSwings, p + 0.5f), level = (sum(kHigh, b) - sum(kHigh, a)) / (b - a);
    half.push_back(kLine / 2 * (1 - kTaper * (1 - level) * (1 - other) * (1 - std::clamp(run, 0.f, 1.f))));
  }
  const int n = (int)mid.size();
  auto edge = [&](int i, float side) {
    const SkPoint a = mid[(size_t)std::max(0, i - 1)], b = mid[(size_t)std::min(n - 1, i + 1)], m = mid[(size_t)i];
    const float dx = b.x() - a.x(), dy = b.y() - a.y(), q = side * half[(size_t)i] / std::max(1e-4f, std::hypot(dx, dy));
    return SkPoint{m.x() + dy * q, m.y() - dx * q};
  };
  SkPathBuilder b;
  // half a circle round a point, clockwise from `p`
  auto cap = [&](SkPoint m, SkPoint p) {
    const float vx = p.x() - m.x(), vy = p.y() - m.y();
    for (int i = 1; i < 12; ++i) { const float c = std::cos(kPi * (float)i / 12), s = std::sin(kPi * (float)i / 12); b.lineTo(m.x() + vx * c - vy * s, m.y() + vx * s + vy * c); }
  };
  b.moveTo(edge(0, 1));
  for (int i = 1; i < n; ++i) b.lineTo(edge(i, 1));
  cap(mid.back(), edge(n - 1, 1));
  for (int i = n - 1; i >= 0; --i) b.lineTo(edge(i, -1));
  cap(mid.front(), edge(0, -1));
  b.close();
  return b.detach();
}
}  // namespace

SkColor logoGold(SkColor surface) {
  const int light = (SkColorGetR(surface) * 299 + SkColorGetG(surface) * 587 + SkColorGetB(surface) * 114) / 1000;
  return light > 140 ? 0xffc48a1c : 0xfff4c35a;  // colour: the logo's own gold, the same in every theme
}

LogoLook logoLook(SkColor surface, bool dots) {
  LogoLook k;
  k.pill = k.dot = pageC(0xfff4f6ff);
  k.bar = k.one = logoGold(surface);
  k.cut = surface;
  k.dots = dots;
  return k;
}

LogoSize logoSize(float pill) {
  const float t = std::clamp(std::log2(128 / std::max(1.f, pill)) / 3, 0.f, 1.f);
  const float gap = (0.3f + 2 * t) * kLine, bar = (1 + 0.8f * t) * kLine, mass = bar * kBarTall;
  LogoSize z;
  z.left = kPillL;
  z.right = kPillR;
  z.bar = kPillR + gap;
  z.barWide = bar;
  z.end = z.bar + bar;
  z.mid = kPillL + kWide / 2 + mass * (kWide / 2 + gap + bar / 2) / (kWide * kTall + mass);
  return z;
}

void drawFortuanLogo(SkCanvas* c, const SkRect& box, const LogoLook& k) {
  const float left = k.dots ? std::min(kPillL, dotsLeft()) : kPillL, bottom = k.dots ? kDotY + kDotR[2] : kBot, tall = bottom - kTop;
  if (box.isEmpty()) return;
  LogoSize z = logoSize(k.unit * k.scale * kTall);
  float u = k.unit * k.scale, mid = k.dots ? kDotMid : z.mid;
  if (k.unit <= 0) {  // as large as fits: how it is drawn depends on its size, and its size on how wide it is drawn
    z = logoSize(128);
    for (int i = 0; i < 3; ++i) {
      mid = k.dots ? kDotMid : z.mid;
      const float right = std::max(z.end + k.room, k.dots ? dotsRight() : 0.f), half = std::max(mid - left, right - mid);
      u = std::min(box.width() / (2 * half), box.height() / tall) * k.scale;
      if (i < 2) z = logoSize(u * kTall);
    }
  }

  c->save();
  c->translate(box.centerX(), box.centerY());
  c->scale(u, u);
  c->translate(-mid, -(kTop + bottom) / 2);
  const float r = (kBot - kTop) / 2;
  c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(kPillL, kTop, kPillR, kBot), r, r), fillP(k.pill));
  c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(z.bar + k.barOut, kMidY - kBarTall / 2, z.barWide, kBarTall), z.barWide / 2, z.barWide / 2), fillP(k.bar));
  const float o = std::clamp(k.other, 0.f, 1.f);
  if (o > 0) {  // the pill opens from its middle
    const float w = (kPillR - kPillL - 2 * kLine) * o, h = (kBot - kTop - 2 * kLine) * o, mx = (kPillL + kPillR) / 2;
    SkPaint hole = fillP(k.cut);
    if (k.punch) hole.setBlendMode(SkBlendMode::kClear);
    c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(mx - w / 2, kMidY - h / 2, w, h), h / 2, h / 2), hole);
  }
  auto part = [o](U8CPU a, U8CPU b) { return (U8CPU)std::lround(a + ((float)b - (float)a) * o); };
  const SkColor g = k.otherWave;
  SkPaint ink = fillP(SkColorSetARGB(part(SkColorGetA(k.cut), SkColorGetA(g)), part(SkColorGetR(k.cut), SkColorGetR(g)), part(SkColorGetG(k.cut), SkColorGetG(g)),
                                      part(SkColorGetB(k.cut), SkColorGetB(g))));
  ink.setAntiAlias(true);
  if (k.punch && o < 0.5f) ink.setBlendMode(SkBlendMode::kClear);
  c->drawPath(wave(k.drawn, k.run, k.phase, o), ink);
  if (k.dots) {
    float x = dotsLeft();
    for (int g = 0; g < 3; ++g) {
      for (int i = 0; i < kDotN[g]; ++i) { c->drawCircle(x + kDotR[g], kDotY, kDotR[g], fillP(g == 2 ? k.one : k.dot)); x += 2 * kDotR[g] + kDotGap; }
      x += kGroupGap - kDotGap;
    }
  }
  c->restore();
}

SkPath logoWave(float run, float phase, float other) { return wave(1, run, phase, other); }

}  // namespace fn::ui
