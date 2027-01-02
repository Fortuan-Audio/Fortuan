// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the pictures of the tutorials (pics.h). Each action is one line in table(): which scene, with which words and
// values. A new action takes a scene that is there, or a new one beside them.
#include "lessons/pics.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <vector>

#include "core/safe_text.h"
#include "include/core/SkPathBuilder.h"
#include "tips/stage.h"

namespace fn::lessons {

using namespace fn::ui;

namespace {
constexpr float kPi = 3.14159265f;

struct Pen {
  SkCanvas* c;
  const Theme& t;
  const TextKit& tx;
  float p;       // 0..1
  SkPoint hand{-1, -1};
  bool down = false;
  double hit = -1;  // when it pressed last, for the ripple
  // tracks in these pictures
  SkColor kick = 0xffc2573f, bass = 0xff6a70d6, lead = 0xff3f9a78, voice = 0xffc09a3c;  // colour: the small song of the pictures, the same in every theme

  static float ease(float a, float b, float p) { const float u = std::clamp((p - a) / (b - a), 0.f, 1.f); return u * u * (3 - 2 * u); }
  float go(float a, float b) const { return ease(a, b, p); }
  static float mix(float a, float b, float k) { return a + (b - a) * k; }
  SkPaint fill(SkColor col, float a = 1) const { SkPaint q; q.setAntiAlias(true); q.setColor(a < 1 ? withAlpha(col, a) : col); return q; }
  SkPaint pen(SkColor col, float w = 1.5f, float a = 1) const { SkPaint q = fill(col, a); q.setStyle(SkPaint::kStroke_Style); q.setStrokeWidth(w); q.setStrokeCap(SkPaint::kRound_Cap); q.setStrokeJoin(SkPaint::kRound_Join); return q; }
  void box(float x, float y, float w, float h, SkColor col, float a = 1, float r = 2) const { if (w > 0 && h > 0 && a > 0) c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(x, y, w, h), r, r), fill(col, a)); }
  void edge(float x, float y, float w, float h, SkColor col, float lw = 1.5f, float a = 1, float r = 2) const { if (a > 0) c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(x, y, w, h), r, r), pen(col, lw, a)); }
  void line(float x0, float y0, float x1, float y1, SkColor col, float w = 1.5f, float a = 1) const { c->drawLine(x0, y0, x1, y1, pen(col, w, a)); }
  void poly(std::initializer_list<SkPoint> L, SkColor col, float lw = 0, float a = 1) const {
    SkPathBuilder b;
    bool first = true;
    for (auto& q : L) { if (first) b.moveTo(q); else b.lineTo(q); first = false; }
    if (lw <= 0) b.close();
    c->drawPath(b.detach(), lw > 0 ? pen(col, lw, a) : fill(col, a));
  }
  void curve(float x, float w, const std::function<float(float)>& y, SkColor col, float floor = -1) const {  // y at 0..1; with a floor it is filled
    SkPathBuilder b;
    for (int k = 0; k <= 60; ++k) { const float u = k / 60.f; if (k) b.lineTo(x + w * u, y(u)); else b.moveTo(x, y(0)); }
    const SkPath line = b.detach();
    if (floor >= 0) { SkPathBuilder f(line); f.lineTo(x + w, floor).lineTo(x, floor).close(); c->drawPath(f.detach(), fill(col, .3f)); }
    c->drawPath(line, pen(col, 2));
  }
  void say(const std::string& s, float x, float y, float size, SkColor col, int weight = 600, bool mid = false, float a = 1) const {
    const SkFont f = tx.inter(weight, size);
    utf8::draw(c, s, mid ? x - utf8::width(f, s) / 2 : x, y, f, fill(col, a));
  }
  // the hand: a click (twice = a double-click), then how much of the result is there; or a drag, then how far it is
  float click(float x, float y, bool twice = false, float at = .32f) {
    const float k = ease(at - .3f, at - .03f, p);
    hand = {mix(x + 46, x, k), mix(std::min(y + 34, 104.f), y, k)};
    const float again = twice ? at + .11f : at;
    down = (p > at && p < at + .07f) || (twice && p > again && p < again + .07f);
    hit = p >= again ? again : at;
    return ease(again + .04f, again + .2f, p);
  }
  float drag(float x0, float y0, float x1, float y1, float a = .3f, float b = .74f) {
    const float k = ease(0, a - .04f, p), m = ease(a, b, p);
    hand = p < a ? SkPoint{mix(x0 + 40, x0, k), mix(std::min(y0 + 30, 104.f), y0, k)} : SkPoint{mix(x0, x1, m), mix(y0, y1, m)};
    down = p > a - .03f && p < b + .03f;
    hit = a - .03f;
    return m;
  }
  void notes(float x, float y, float w, float h, SkColor col, float a = 1) const {  // the small notes on a clip
    static const float L[][2] = {{.05f, .6f}, {.18f, .3f}, {.32f, .75f}, {.5f, .5f}, {.64f, .2f}, {.8f, .6f}};
    for (auto& q : L) box(x + q[0] * w, y + q[1] * h, w * .1f, 2.5f, col, a, 1);
  }
  void clip(float x, float y, float w, float h, SkColor col, float a = 1, bool pick = false) const {
    box(x, y, w, h, col, .55f * a);
    box(x, y, w, std::min(6.f, h * .3f), col, a);
    notes(x, y + h * .28f, w, h * .6f, t.ink, .8f * a);
    if (pick) edge(x, y, w, h, t.ink, 1.5f);
  }
  void head(float y, const std::string& name, SkColor col, float a = 1, float h = 22) const {
    box(4, y, 62, h, t.panel2, a);
    box(4, y, 4, h, col, a, 1);
    say(name, 12, y + h / 2 + 3.5f, 9.5f, t.ink, 600, false, a);
  }
  void lane(float y, SkColor col, float a = 1, float h = 22) const { box(70, y, 112, h, t.panel2, .45f * a); clip(70, y, 112, h, col, a); }
  void dial(float x, float y, float r, float v, float za = -1, float zb = -1, SkColor lit = 0) const {
    auto arc = [&](float k, float a, float b, SkColor col, float w) { c->drawArc(SkRect::MakeLTRB(x - k, y - k, x + k, y + k), 135 + 270 * a, 270 * (b - a), false, pen(col, w)); };
    arc(r, 0, 1, t.line, 4);
    if (v > .01f) arc(r, 0, v, lit ? lit : t.lab, 4);
    if (zb > za) arc(r + 6, za, zb, t.ok, 3.5f);
    c->drawCircle(x, y, r - 7, fill(t.panel2));
    const float a = (135 + 270 * v) * kPi / 180;
    line(x, y, x + (r - 9) * std::cos(a), y + (r - 9) * std::sin(a), t.ink, 2.5f);
  }
  void playMark(float x, float y, float s, SkColor col) const { poly({{x - s * .8f, y - s}, {x + s, y}, {x - s * .8f, y + s}}, col); }
  void done(float x, float y, float a) const {  // a green tick
    if (a <= 0) return;
    c->drawCircle(x, y, 9 * a, fill(t.ok));
    poly({{x - 4 * a, y}, {x - 1 * a, y + 3 * a}, {x + 4 * a, y - 3 * a}}, inkOn(t.ok), 2);
  }
};
using Scene = std::function<void(Pen&)>;

// ---- the transport: a button is pressed under three playing tracks
enum Btn { Stop, Go, Rec, Loop };
Scene bar(Btn b, bool was, bool is, bool auxPlay = false) {  // was, is: does the song play before and after
  return [=](Pen& d) {
    const float k = d.click(28.f + 37 * (float)b + 12, 88);
    const bool on = k > 0 ? is : was, rec = b == Rec && on;
    const float run = was && is ? d.mix(.1f, .95f, d.p) : is ? k * .001f + .8f * d.go(.42f, 1) : was ? (k > 0 ? .5f * (1 - k) : d.mix(.25f, .5f, d.p / .36f)) : 0;
    const SkColor L[3] = {d.kick, d.bass, d.lead};
    for (int i = 0; i < 3; ++i) {
      d.box(8, 6 + i * 19.f, 170, 16, d.t.panel2, .6f);
      if (i < 2 || b != Rec) d.clip(8 + i * 18.f, 6 + i * 19.f, 170 - i * 18.f, 16, L[i], on ? 1 : .5f);
      else if (rec || was) d.clip(8, 44, 170 * (was && k > 0 ? .35f : std::max(run, k > 0 ? .02f : 0.f)), 16, d.t.rec);
    }
    d.line(8 + 170 * run, 3, 8 + 170 * run, 63, d.t.ink, 1.8f);
    for (int i = 0; i < 4; ++i) {
      const float x = 28 + i * 37.f, y = 72;
      const bool lit = (i == Go && (on || auxPlay)) || (i == Rec && rec) || (i == Loop && b == Loop && k <= 0);
      d.box(x - 5, y, 34, 28, lit ? (i == Rec ? d.t.rec : i == Loop ? d.t.accent : d.t.ok) : d.t.panel2, 1, 4);
      const SkColor ink = lit ? inkOn(i == Rec ? d.t.rec : i == Loop ? d.t.accent : d.t.ok) : d.t.lab;
      if (i == Stop) d.box(x + 7, y + 9, 10, 10, ink, 1, 1);
      if (i == Go) d.playMark(x + 12, y + 14, 6.5f, lit ? ink : d.t.ok);
      if (i == Rec) d.c->drawCircle(x + 12, y + 14, 5.5f, d.fill(lit ? ink : d.t.rec));
      if (i == Loop) { d.edge(x + 3, y + 9, 18, 10, ink, 1.8f, 1, 5); }
    }
  };
}
// ---- a dial and what it does to the sound
enum Sound { Decay, Filter, Peak, Pluck, Pad, Mix, Duck, Back };
Scene knob(const char* name, float from, float to, float za, float zb, Sound s) {
  return [=](Pen& d) {
    const float k = d.drag(40, from > to ? 34 : 60, 40, from > to ? 66 : 28), v = d.mix(from, to, k);
    d.dial(40, 44, 24, v, za, zb, d.t.accent);
    d.say(name, 40, 92, 11, d.t.ink, 600, true);
    const float X = 82, W = 98, top = 14, foot = 92, H = foot - top;
    d.box(X - 3, 8, W + 6, 90, d.t.well, 1, 3);
    const SkColor col = d.bass;
    auto fall = [&](float x, float len) { return std::exp(-x / std::max(.02f, len)); };
    switch (s) {
      case Decay:
        d.box(X, 8, W * .34f, 90, d.t.ok, .18f, 0);
        d.line(X + W * .34f, 10, X + W * .34f, 96, d.t.ok, 1.5f);
        d.curve(X, W, [&](float u) { return foot - H * .95f * std::max(0.f, 1 - u / d.mix(.15f, 1, v)) * fall(u, .3f + v); }, col, foot);
        break;
      case Filter: d.curve(X, W, [&](float u) { return foot - H * .7f / (1 + std::pow(u / std::max(.05f, v), 7.f)); }, col, foot); break;
      case Peak: d.curve(X, W, [&](float u) { return foot - H * .5f / (1 + std::pow(u / .6f, 8.f)) - H * .45f * v * std::exp(-std::pow((u - .56f) / .07f, 2.f)); }, col, foot); break;
      case Pluck: case Pad: {
        const float a = s == Pad ? d.mix(.03f, .4f, k) : .03f, hold = s == Pad ? d.mix(.05f, .75f, k) : d.mix(.6f, 0, k), rel = s == Pad ? d.mix(.05f, .3f, k) : .06f;
        d.curve(X, W, [&](float u) { return foot - H * .92f * (u < a ? u / a : u < .7f ? hold + (1 - hold) * fall(u - a, .09f) : (hold + (1 - hold) * fall(.7f - a, .09f)) * std::max(0.f, 1 - (u - .7f) / rel)); }, col, foot);
        break;
      }
      case Mix:
        for (int i = 0; i < 6; ++i) { const float h = i ? H * .85f * std::pow(.72f, (float)i) * v * 1.6f : H * .9f; d.box(X + 5 + i * 16.f, foot - std::min(h, H), 7, std::min(h, H), i ? d.t.accent : d.t.ink, i ? 1 : .8f, 1); }
        break;
      case Duck: case Back: {
        const float dep = s == Duck ? v : .75f, len = s == Back ? d.mix(.1f, 1, v) : .45f;
        d.curve(X, W, [&](float u) { const float q = std::fmod(u * 2, 1.f); return foot - H * .85f * (1 - dep * std::max(0.f, 1 - q / len)); }, col, foot);
        for (float q : {0.f, .5f}) d.box(X + W * q, 10, 4, 86, d.kick, .9f, 1);
        break;
      }
    }
  };
}
// ---- faders of two channels
Scene fader(int which, float from, float to, float za, float zb, const char* a, const char* b) {
  return [=](Pen& d) {
    const float x0 = 34 + which * 62.f, y = 84 - from * 62;
    const float k = d.drag(x0 + 14, y, x0 + 14, 84 - to * 62);
    const char* name[2] = {a, b};
    for (int i = 0; i < 2; ++i) {
      const float x = 34 + i * 62.f, v = i == which ? d.mix(from, to, k) : .7f;
      d.box(x - 14, 4, 56, 98, d.t.panel2, 1, 3);
      d.box(x + 12, 16, 4, 68, d.t.well);
      d.box(x + 26, 16, 7, 68, d.t.well);
      d.box(x + 26, 16 + 68 * (1 - v), 7, 68 * v, v > .86f ? d.t.warn : d.t.ok, 1, 1);
      if (i == which && zb > za) d.box(x + 7, 84 - zb * 62, 3, (zb - za) * 62, d.t.ok);
      d.box(x + 3, 80 - v * 62, 22, 8, d.t.ink, 1, 2);
      d.say(name[i], x + 14, 98, 9.5f, d.t.ink, 600, true);
    }
  };
}
Scene pan() {
  return [](Pen& d) {
    const float k = d.drag(93, 62, 134, 62);
    d.box(18, 50, 150, 24, d.t.well, 1, 3);
    d.line(93, 46, 93, 78, d.t.mut);
    d.box(93, 53, 41 * k, 18, d.t.accent, .8f, 1);
    d.box(90 + 41 * k, 48, 6, 28, d.t.ink);
    d.say("L", 24, 92, 11, d.t.lab);
    d.say("R", 155, 92, 11, d.t.lab);
    for (int s : {0, 1}) { const float h = s ? 1 : 1 - .75f * k; d.poly({{s ? 118.f : 68.f, 20}, {s ? 128.f : 58.f, 12}, {s ? 128.f : 58.f, 36}, {s ? 118.f : 68.f, 28}}, d.t.lab); for (int i = 0; i < 3; ++i) d.line(s ? 134 + i * 7.f : 52 - i * 7.f, 24 - 4 - i * 3.f, s ? 134 + i * 7.f : 52 - i * 7.f, 24 + 4 + i * 3.f, d.t.accent, 2, i < 3 * h ? 1 : .15f); }
  };
}
Scene send() {
  return [](Pen& d) {
    const float k = d.drag(36, 62, 36, 32), v = .7f * k;
    const char* n[2] = {"Bass", "Lead"};
    for (int i = 0; i < 2; ++i) { const float x = 12 + i * 52.f; d.box(x, 6, 46, 94, d.t.panel2, 1, 3); d.dial(x + 23, 42, 15, i ? .6f : v, -1, -1, d.t.accent); d.say(n[i], x + 23, 88, 9.5f, d.t.ink, 600, true); }
    d.box(122, 6, 56, 94, d.t.panel2, 1, 3);
    for (int i = 0; i < 5; ++i) d.box(131 + i * 8.f, 56 - 34 * std::pow(.72f, (float)i) * (.5f + .5f * k), 5, 34 * std::pow(.72f, (float)i) * (.5f + .5f * k), d.t.accent, 1, 1);
    d.say("Reverb", 150, 88, 9.5f, d.t.ink, 600, true);
    d.line(35, 70, 35, 76, d.t.ok, 2, k); d.line(35, 76, 118, 76, d.t.ok, 2, k); d.line(87, 70, 87, 76, d.t.ok, 2);
    d.poly({{116, 72}, {122, 76}, {116, 80}}, d.t.ok, 0, std::max(.3f, k));
  };
}
// ---- notes: rows of a grid, with places to fill
struct Cell { int row, col; };
Scene grid(std::vector<const char*> rows, int cols, std::vector<Cell> there, std::vector<Cell> fill, int lit = -1) {
  return [=](Pen& d) {
    const float X = 40, W = 142 / (float)cols, H = 94 / (float)rows.size();
    const int n = (int)fill.size();
    const float at = std::clamp((d.p - .2f) / .62f, 0.f, 1.f) * (float)n;
    for (size_t r = 0; r < rows.size(); ++r) {
      d.say(rows[r], 4, 6 + H * ((float)r + .5f) + 3.5f, 9, (int)r == lit ? d.t.ink : d.t.lab, (int)r == lit ? 600 : 400);
      for (int q = 0; q < cols; ++q) d.box(X + (float)q * W, 6 + (float)r * H, W - 1.5f, H - 1.5f, d.t.panel2, q % 4 < 2 || cols < 9 ? .75f : .45f, 1);
    }
    auto cell = [&](const Cell& e, SkColor col, float a) { d.box(X + (float)e.col * W + 1, 6 + (float)e.row * H + H * .15f, W - 3.5f, H * .65f, col, a); };
    for (auto& e : there) cell(e, d.kick, .9f);
    for (int k = 0; k < n; ++k) {
      if ((float)k + .5f < at) cell(fill[(size_t)k], d.bass, 1);
      else d.edge(X + (float)fill[(size_t)k].col * W + 1, 6 + (float)fill[(size_t)k].row * H + H * .15f, W - 3.5f, H * .65f, d.t.ok, 1.3f);
    }
    auto mid = [&](int k) { const Cell& e = fill[(size_t)std::clamp(k, 0, n - 1)]; return SkPoint{X + ((float)e.col + .5f) * W, 6 + ((float)e.row + .55f) * H}; };
    const int k = std::min(n - 1, (int)at);
    const SkPoint a = k ? mid(k - 1) : mid(0) + SkPoint{30, 34}, b = mid(k);
    const float m = Pen::ease(0, .45f, at - (float)k);
    d.hand = d.p < .2f ? SkPoint{a.x(), std::min(a.y(), 100.f)} : SkPoint{d.mix(a.x(), b.x(), m), std::min(100.f, d.mix(a.y(), b.y(), m))};
    const float f = at - (float)k;
    d.down = at < (float)n && f > .45f && f < .7f;
  };
}
// ---- a double-click opens a clip's notes; or makes a clip
Scene openNotes() {
  return [](Pen& d) {
    const float k = d.click(96, 20, true);
    d.head(6, "Bass", d.bass, 1, 26);
    d.lane(6, d.bass, 1, 26);
    if (k < 1 && d.p > .3f) d.edge(70, 6, 112, 26, d.t.ink);
    if (k <= 0) return;
    const float y = 40 + 14 * (1 - k);
    d.box(4, y, 178, 62, d.t.panel2, k, 3);
    for (int i = 0; i < 5; ++i) d.box(7, y + 4 + i * 11.f, i % 2 ? 9 : 14, 9, i % 2 ? d.t.bg : d.t.ink, k * .8f, 1);
    static const float L[][2] = {{.02f, 3}, {.16f, 1}, {.3f, 4}, {.48f, 2}, {.62f, 0}, {.8f, 3}};
    for (auto& q : L) d.box(26 + q[0] * 150, y + 5 + q[1] * 11, 18, 8, d.bass, k);
  };
}
Scene newClip(const char* name, bool drums) {
  return [=](Pen& d) {
    const SkColor col = drums ? d.kick : d.lead;
    const float k = d.click(104, 54, true);
    d.head(8, drums ? "Bass" : "Kick", drums ? d.bass : d.kick, .5f, 26);
    d.box(70, 8, 112, 26, d.t.panel2, .35f);
    d.clip(70, 8, 80, 26, drums ? d.bass : d.kick, .45f);
    d.head(40, name, col, 1, 26);
    d.box(70, 40, 112, 26, d.t.panel2, .6f);
    if (k <= 0) d.edge(84, 41, 56, 24, d.t.ok, 1.3f);
    d.box(84, 40, 56 * k, 26, col, .5f);
    d.box(84, 40, 56 * k, 7, col);
    for (int i = 0; i < 4; ++i) d.line(70 + i * 28.f, 74, 70 + i * 28.f, 80, d.t.mut);
    for (int i = 0; i < 4; ++i) d.say(std::to_string(i + 1), 73 + i * 28.f, 88, 9, d.t.mut, 400);
  };
}
// ---- + Instrument, + Audio: a track is there
Scene addTrack(const char* plus, const char* name, bool audio) {
  return [=](Pen& d) {
    const float k = d.click(36, 67);
    const SkColor col = audio ? d.voice : d.kick;
    d.head(6, "Lead", d.lead, .6f);
    d.lane(6, d.lead, .5f);
    d.head(32, "Bass", d.bass, .6f);
    d.lane(32, d.bass, .5f);
    if (k > 0) {
      d.head(58, name, col, k, 24);
      d.box(70, 58, 112, 24, d.t.panel2, .7f * k);
      if (audio) d.line(76, 70, 176, 70, col, 1.5f, k);  // still silent
      else for (int i = 0; i < 8; ++i) d.box(75 + i * 13.5f, 65, 10, 10, i % 2 ? d.t.line : col, k);
      d.edge(4, 58, 178, 24, d.t.ok, 1.5f, k);
    }
    const float y = 58 + 28 * k;
    d.box(4, y, 74, 16, d.t.panel2, 1, 3);
    d.say(plus, 10, y + 11.5f, 9.5f, k > 0 ? d.t.lab : d.t.ink);
  };
}
// ---- a small button of a track: record arm, Solo
Scene trackKey(char what, bool was, bool is) {
  return [=](Pen& d) {
    const float k = d.click(56, 53);
    const bool on = k > 0 ? is : was;
    const char* n[3] = {"Lead", what == 'R' ? "Voice" : "Kick", "Bass"};
    const SkColor col[3] = {d.lead, what == 'R' ? d.voice : d.kick, d.bass};
    const float shade = what == 'S' ? (is ? 1 - .72f * k : .28f + .72f * k) : .7f;
    for (int i = 0; i < 3; ++i) {
      const float y = 6 + i * 33.f, a = i == 1 ? 1 : shade;
      d.head(y, n[i], col[i], a, 28);
      const bool lit = i == 1 && on;
      const SkColor c = what == 'R' ? d.t.rec : d.t.accent;
      d.box(46, y + 5, 17, 18, lit ? c : d.t.line, a, 3);
      if (what == 'R') d.c->drawCircle(54.5f, y + 14, 4.5f, d.fill(lit ? inkOn(c) : d.t.rec, a));
      else d.say("S", 54.5f, y + 18, 11, lit ? inkOn(c) : d.t.ink, 700, true, a);
      if (what == 'R' && i == 1) { d.box(70, y, 112, 28, d.t.panel2, .6f); for (int q = 0; q < 14; ++q) d.box(76 + q * 7.3f, y + 14 - 9 * k * std::fabs(std::sin(q * 1.7f + d.p * 12)), 4, 1.5f + 18 * k * std::fabs(std::sin(q * 1.7f + d.p * 12)), d.t.ok, k, 1); }
      else d.lane(y, col[i], a, 28);
    }
  };
}
// ---- a part of the window opens
enum Pane { Devices, Browser, Mixer, Export };
Scene opens(Pane what, const char* key = nullptr) {
  return [=](Pen& d) {
    float k;
    if (key) k = d.go(.4f, .56f);
    else k = what == Mixer ? d.click(150, 97) : what == Browser ? d.click(11, 9) : d.click(32, 30);
    d.box(2, 2, 182, 102, d.t.panel2, .35f, 4);
    d.box(2, 2, 182, 13, d.t.panel2, 1, 4);
    d.box(2, 91, 182, 13, d.t.panel2, 1, 4);
    d.playMark(93, 97.5f, 4, d.t.ok);
    d.box(5, 5, 12, 8, what == Browser ? d.t.accent : d.t.line);
    d.box(141, 93.5f, 18, 8, what == Mixer ? d.t.accent : d.t.line);
    const SkColor L[3] = {d.kick, d.bass, d.lead};
    for (int i = 0; i < 3; ++i) { d.box(4, 19 + i * 14.f, 34, 12, d.t.panel2); d.box(4, 19 + i * 14.f, 3, 12, L[i], 1, 1); d.clip(42 + i * 8.f, 19 + i * 14.f, 130 - i * 8.f, 12, L[i], .8f); }
    if (what == Devices) d.box(26, 26, 9, 8, d.t.accent);
    if (key) {
      const bool press = d.p > .3f && d.p < .5f;
      d.box(40, 66 + (press ? 2 : 0), 106, 24, press ? d.t.accent : d.t.panel, 1, 4);
      d.edge(40, 66 + (press ? 2 : 0), 106, 24, d.t.mut, 1, 1, 4);
      d.say(key, 93, 82 + (press ? 2 : 0), 11, press ? inkOn(d.t.accent) : d.t.ink, 600, true);
    }
    if (k <= 0) return;
    if (what == Devices) {
      const float y = 62 + 28 * (1 - k);
      d.box(4, y, 178, 88 - y, d.t.panel, 1, 3);
      d.edge(4, y, 178, 88 - y, d.t.accent, 1.3f, k, 3);
      if (k > .9f) for (int i = 0; i < 6; ++i) d.dial(24 + i * 27.f, 76, 8, .2f + .12f * (float)i);
    } else if (what == Browser) {
      const float w = 66 * k;
      d.box(3, 17, w, 72, d.t.panel, 1, 3);
      d.edge(3, 17, w, 72, d.t.accent, 1.3f, k, 3);
      const char* n[4] = {"Instruments", "Effects", "Sounds", "Files"};
      if (k > .7f) for (int i = 0; i < 4; ++i) d.say(n[i], 9, 32 + i * 16.f, 9, d.t.ink, 400, false, (k - .7f) / .3f);
    } else if (what == Mixer) {
      const float y = 24 + 60 * (1 - k);
      d.box(44, y, 136, 88 - y, d.t.panel, 1, 3);
      d.edge(44, y, 136, 88 - y, d.t.accent, 1.3f, k, 3);
      if (k > .85f) for (int i = 0; i < 6; ++i) { const float x = 54 + i * 21.f, v = .8f - .1f * (float)((i * 3) % 5); d.box(x + 4, 32, 3, 48, d.t.well); d.box(x, 80 - 46 * v, 11, 5, i == 5 ? d.t.accent : d.t.ink, 1, 1); }
    } else {
      d.box(30, 22, 126, 64, d.t.panel, k, 4);
      d.edge(30, 22, 126, 64, d.t.accent, 1.3f, k, 4);
      const char* n[3] = {"Streaming", "Club", "Archive"};
      for (int i = 0; i < 3; ++i) { d.box(35 + i * 39.f, 28, 37, 18, i ? d.t.panel2 : d.t.accent, k); d.say(n[i], 53.5f + i * 39.f, 40, 7, i ? d.t.lab : inkOn(d.t.accent), 600, true, k); }
      d.box(35, 52, 74, 5, d.t.line, k); d.box(35, 62, 56, 5, d.t.line, k); d.box(118, 68, 33, 13, d.t.accent, k);
    }
  };
}
Scene picks(const char* first, const char* second, const char* third) {  // a choice of three
  return [=](Pen& d) {
    const float k = d.click(34, 36);
    const char* n[3] = {first, second, third};
    for (int i = 0; i < 3; ++i) { const bool on = !i && k > 0; d.box(4 + i * 60.f, 18, 57, 34, on ? d.t.accent : d.t.panel2, 1, 3); d.say(n[i], 32.5f + i * 60.f, 39, 9.5f, on ? inkOn(d.t.accent) : d.t.ink, 600, true); }
    d.say("Loudness", 10, 76, 9.5f, d.t.lab, 400);
    d.box(66, 69, 112, 8, d.t.line);
    d.box(66, 69, 112 * d.mix(.9f, .66f, k), 8, d.t.ok);
    d.say("Format", 10, 94, 9.5f, d.t.lab, 400);
    d.box(66, 87, 112, 8, d.t.line);
    d.box(66, 87, 112 * d.mix(.3f, .5f, k), 8, d.t.accent);
  };
}
Scene toFile(bool film) {  // the song goes into a file
  return [=](Pen& d) {
    const float k = d.click(48, 86), run = d.go(.44f, .8f);
    const SkColor L[3] = {d.kick, d.bass, d.lead};
    if (film) { d.box(8, 14, 80, 40, d.t.panel2); for (int i = 0; i < 6; ++i) { d.box(12 + i * 13.f, 17, 7, 5, d.t.bg); d.box(12 + i * 13.f, 46, 7, 5, d.t.bg); } d.box(12, 25, 72, 18, d.voice, .6f); }
    else for (int i = 0; i < 3; ++i) d.clip(8, 12 + i * 16.f, 80, 14, L[i]);
    d.box(18, 74, 60, 22, k > 0 ? d.t.ok : d.t.accent, 1, 3);
    d.say("Export", 48, 89, 10.5f, inkOn(k > 0 ? d.t.ok : d.t.accent), 600, true);
    d.line(98, 38, 98 + 14 * std::max(.2f, run), 38, d.t.ok, 2.5f);
    d.poly({{110, 32}, {118, 38}, {110, 44}}, d.t.ok);
    d.poly({{126, 10}, {160, 10}, {176, 26}, {176, 72}, {126, 72}}, d.t.panel2);
    d.poly({{160, 10}, {160, 26}, {176, 26}}, d.t.mut, 1.5f);
    d.box(132, 60, 38, 6, d.t.line);
    d.box(132, 60, 38 * run, 6, d.t.ok);
    if (film) d.playMark(151, 42, 9, d.t.ink);
    else for (int i = 0; i < 8; ++i) d.box(133 + i * 5.f, 42 - 10 * std::fabs(std::sin(i * 1.3f + .5f)), 3, 20 * std::fabs(std::sin(i * 1.3f + .5f)), d.t.ink, .4f + .6f * run, 1);
    d.done(151, 88, d.go(.8f, .88f));
  };
}
// ---- keys, and what they do
void cap(Pen& d, const char* s, float x, float y, float w, bool on) {
  d.box(x, y + (on ? 2 : 0), w, 22, on ? d.t.accent : d.t.panel2, 1, 4);
  d.edge(x, y + (on ? 2 : 0), w, 22, d.t.mut, 1, 1, 4);
  d.say(s, x + w / 2, y + 15 + (on ? 2 : 0), 11, on ? inkOn(d.t.accent) : d.t.ink, 600, true);
}
constexpr const char* kCmd =
#ifdef __APPLE__
    "\xE2\x8C\x98";
#else
    "Ctrl";
#endif
Scene save() {
  return [](Pen& d) {
    const bool on = d.p > .25f && d.p < .42f;
    cap(d, kCmd, 14, 42, 40, d.p > .18f && d.p < .42f);
    cap(d, "S", 60, 42, 26, on);
    const float k = d.go(.44f, .6f);
    d.poly({{112, 18}, {154, 18}, {166, 30}, {166, 78}, {112, 78}}, k > 0 ? d.t.accent : d.t.panel2);
    d.box(122, 18, 28, 18, d.t.well);
    d.box(120, 48, 38, 30, d.t.ink, .9f);
    d.say("My song", 139, 66, 8.5f, d.t.bg, 600, true, k);
    d.done(166, 80, k);
  };
}
Scene repeats() {
  return [](Pen& d) {
    int n = 0;
    for (float a : {.3f, .5f, .68f}) n += d.p > a;
    bool on = false;
    for (float a : {.24f, .44f, .62f}) on = on || (d.p > a && d.p < a + .1f);
    for (int i = 0; i < 3; ++i) { const SkColor L[3] = {d.kick, d.bass, d.lead}; d.box(8, 8 + i * 18.f, 172, 16, d.t.panel2, .5f); for (int k = 0; k <= n; ++k) d.clip(8 + k * 43.f, 8 + i * 18.f, 41, 16, L[i], 1, !k); }
    cap(d, kCmd, 54, 76, 40, on);
    cap(d, "D", 100, 76, 26, on);
  };
}
Scene groups() {
  return [](Pen& d) {
    const float k = d.go(.56f, .72f);
    const bool two = d.p > .34f;
    const float at = Pen::ease(0, .14f, d.p), next = Pen::ease(.2f, .32f, d.p);
    d.hand = {d.mix(60, 36, at), d.mix(80, d.mix(20, 48, next), at)};
    d.down = (d.p > .15f && d.p < .2f) || (d.p > .33f && d.p < .39f);
    const float in = 10 * k;
    const char* n[3] = {"Kick", "Snare", "Bass"};
    const SkColor L[3] = {d.kick, d.voice, d.bass};
    if (k > 0) { d.box(4, 6, 92, 18, d.t.accent, .8f * k, 3); d.say("Group", 14, 18.5f, 9.5f, inkOn(d.t.accent), 600, false, k); d.line(7, 24, 7, 76, d.t.accent, 2, k); }
    for (int i = 0; i < 3; ++i) {
      const float x = 4 + (i < 2 ? in : 0), y = 8 + i * 28.f + 18 * k * (i == 2 ? 1 : 1);
      if (y > 90) continue;
      d.box(x, y, 92 - (i < 2 ? in : 0), 23, d.t.panel2);
      d.box(x, y, 4, 23, L[i], 1, 1);
      d.say(n[i], x + 10, y + 15, 10, d.t.ink);
      if ((i == 0 && d.p > .16f) || (i == 1 && two)) if (k < 1) d.edge(x, y, 92, 23, d.t.accent, 1.8f, 1 - k);
    }
    cap(d, kCmd, 106, 40, 40, d.p > .44f && d.p < .6f);
    cap(d, "G", 152, 40, 26, d.p > .48f && d.p < .6f);
  };
}
// ---- a right-click and its menu
Scene menu(std::vector<const char*> rows, int pick, std::function<void(Pen&, float)> under) {
  return [=](Pen& d) {
    const float open = d.go(.26f, .32f), H = 17, w = 88;
    const bool second = d.p > .34f;
    under(d, d.go(.66f, .8f));
    const float x = 78, y = std::min(26.f, 102 - H * (float)rows.size() - 4);
    const float shut = 1 - d.go(.64f, .7f);
    const SkPoint a{70, 20}, b{x + 30, y + 4 + H * ((float)pick + .6f)};
    if (open > 0 && shut > 0) {
      const float o = std::min(open, shut);
      d.box(x, y, w, H * (float)rows.size() + 6, d.t.panel, o, 4);
      d.edge(x, y, w, H * (float)rows.size() + 6, d.t.mut, 1, o, 4);
      for (size_t i = 0; i < rows.size(); ++i) {
        const bool on = (int)i == pick && d.p > .5f;
        if (on) d.box(x + 3, y + 3 + H * (float)i, w - 6, H, d.t.accent, o);
        d.say(rows[i], x + 9, y + 3 + H * (float)i + 12, 9.5f, on ? inkOn(d.t.accent) : d.t.ink, 400, false, o);
      }
    }
    const float k = Pen::ease(0, .2f, d.p), m = Pen::ease(.36f, .52f, d.p);
    d.hand = second ? SkPoint{d.mix(a.x(), b.x(), m), d.mix(a.y(), b.y(), m)} : SkPoint{d.mix(100, a.x(), k), d.mix(90, a.y(), k)};
    d.down = (d.p > .22f && d.p < .28f) || (d.p > .57f && d.p < .63f);
  };
}
void chordRow(Pen& d, float y, float k, float a = 1) {
  const char* n[4] = {"Am", "F", "C", "G"};
  const SkColor L[4] = {d.bass, d.lead, d.voice, d.kick};
  d.box(8, y, 172, 20, d.t.panel2, .7f * a);
  for (int i = 0; i < 4; ++i) { const float q = std::clamp(k * 4 - (float)i, 0.f, 1.f); d.box(8 + i * 43.f, y, 41, 20, L[i], .85f * q * a); d.say(n[i], 28 + i * 43.f, y + 14, 11, d.t.ink, 700, true, q * a); }
}
void chordNotes(Pen& d, float y, float k) {
  d.box(8, y, 172, 40, d.t.panel2, .7f);
  static const int R[4][3] = {{0, 3, 6}, {1, 3, 5}, {0, 2, 5}, {1, 4, 6}};
  for (int i = 0; i < 4; ++i) for (int q : R[i]) d.box(9 + i * 43.f, y + 3 + q * 5.f, 39, 4, d.bass, std::clamp(k * 4 - (float)i, 0.f, 1.f), 1);
}
Scene chordLane() {
  return [](Pen& d) {
    d.click(168, 11);
    d.box(2, 2, 182, 16, d.t.panel2, 1, 3);
    d.c->drawCircle(168, 10, 6, d.pen(d.t.lab, 1.3f));
    d.say("?", 168, 13.5f, 9, d.t.ink, 700, true);
    if (d.p > .38f && d.p < .66f) { d.box(92, 20, 90, 34, d.t.panel, 1, 3); d.edge(92, 20, 90, 34, d.t.mut, 1, 1, 3); d.say(std::string("chord lane").substr(0, (size_t)(10 * d.go(.4f, .56f))), 98, 33, 9.5f, d.t.ink, 400); d.say("Chord Lane", 98, 48, 9.5f, d.t.accent, 600, false, d.go(.54f, .58f)); }
    const float q = d.go(.66f, .8f);
    const float y = 24 + 24 * q;
    if (q > 0) { d.box(8, 24, 172, 20 * q, d.t.panel2); d.edge(8, 24, 172, 20 * q, d.t.ok, 1.5f, q); d.say("Chords", 14, 38, 9.5f, d.t.lab, 400, false, q); }
    if (d.p > .38f && d.p < .66f) {  // it types
      d.hand = {-1, -1};
      d.clip(8, 60, 172, 20, d.kick, .5f);
      d.clip(8, 84, 172, 18, d.bass, .5f);
    } else {
      d.clip(8, y + 6, 172, 20, d.kick, .8f);
      d.clip(8, y + 30, 172, 20, d.bass, .8f);
    }
  };
}
// ---- an effect is typed and stands in the chain
Scene addFx(const char* typed, const char* name, int look) {
  return [=](Pen& d) {
    const std::string s = typed;
    const float k = d.go(.66f, .8f);
    d.box(4, 8, 56, 90, d.t.panel2, 1, 3);
    d.say("Synth", 32, 22, 9.5f, d.t.lab, 600, true);
    d.dial(32, 46, 12, .6f);
    d.dial(32, 78, 12, .35f);
    d.line(60, 53, 68, 53, d.t.mut);
    if (k <= 0) {
      const float c = d.click(82, 58, false, .24f);
      d.box(68, 8, 26, 90, d.t.panel2, .6f, 3);
      d.edge(68, 8, 26, 90, d.t.accent, 1.5f, c > 0 ? 1 : .4f, 3);
      d.say("+", 81, 60, 18, d.t.ink, 600, true);
      if (c > 0) {
        d.box(100, 30, 80, 24, d.t.well, 1, 3);
        d.edge(100, 30, 80, 24, d.t.accent, 1.3f, 1, 3);
        d.say(s.substr(0, (size_t)std::lround((float)s.size() * d.go(.36f, .56f))), 107, 46, 11, d.t.ink, 400);
        d.say(name, 107, 70, 10, d.t.accent, 600, false, d.go(.56f, .6f));
        d.hand = {-1, -1};
      }
      return;
    }
    d.box(68, 8, 112, 90, d.t.panel2, k, 3);
    d.edge(68, 8, 112, 90, d.t.ok, 1.6f, k, 3);
    d.say(name, 76, 22, 10, d.t.ink, 600, false, k);
    d.box(74, 28, 100, 64, d.t.well, k);
    if (look == 0) for (int i = 0; i < 6; ++i) d.box(80 + i * 16.f, 88 - 54 * std::pow(.7f, (float)i) * k, 7, 54 * std::pow(.7f, (float)i) * k, i ? d.t.accent : d.t.ink, 1, 1);
    if (look == 1) d.curve(76, 96, [&](float u) { return 90 - 56 * k * std::exp(-u * 3.2f) * (.82f + .18f * std::sin(u * 70)); }, d.t.accent, 90);
    if (look == 2) { d.curve(76, 96, [&](float u) { const float q = std::fmod(u * 2, 1.f); return 90 - 52 * k * (1 - .75f * std::max(0.f, 1 - q / .5f)); }, d.bass, 90); for (float q : {0.f, .5f}) d.box(76 + 96 * q, 32, 4, 58, d.kick, k, 1); }
  };
}
Scene cutLows() {
  return [](Pen& d) {
    const float k = d.drag(26, 60, 74, 60);
    d.box(4, 6, 178, 94, d.t.well, 1, 3);
    for (int i = 1; i < 6; ++i) d.line(4 + i * 30.f, 8, 4 + i * 30.f, 98, d.t.line, 1, .7f);
    d.line(4, 53, 182, 53, d.t.line);
    const float f = d.mix(26, 74, k);
    d.box(5, 7, f - 14, 92, d.kick, .18f * k, 0);
    d.curve(5, 176, [&](float u) { const float x = 5 + 176 * u; return 38 + 60 / (1 + std::exp((x - f + 8) / 5)) * d.go(.24f, .32f); }, d.t.accent);
    d.c->drawCircle(f, 60, 6, d.fill(d.t.accent));
    d.c->drawCircle(f, 60, 6, d.pen(d.t.ink, 1.5f));
    d.say(std::to_string((int)std::lround(d.mix(30, 150, k))) + " Hz", 128, 90, 11, d.t.ink);
  };
}
// ---- a switch and the curve that comes and goes
Scene offOn() {
  return [](Pen& d) {
    const bool on = d.p < .3f || d.p > .62f;
    const float at = Pen::ease(0, .24f, d.p);
    d.hand = {d.mix(70, 28, at), d.mix(96, 54, at)};
    d.down = (d.p > .28f && d.p < .34f) || (d.p > .6f && d.p < .66f);
    d.box(8, 28, 40, 48, d.t.panel2, 1, 4);
    d.c->drawArc(SkRect::MakeXYWH(17, 41, 22, 22), -60, 300, false, d.pen(on ? d.t.ok : d.t.mut, 3));
    d.line(28, 38, 28, 50, on ? d.t.ok : d.t.mut, 3);
    d.box(58, 8, 122, 90, d.t.well, 1, 3);
    const float dep = d.p < .5f ? 1 - d.go(.32f, .4f) : d.go(.64f, .72f);
    d.curve(60, 118, [&](float u) { const float q = std::fmod(u * 2, 1.f); return 94 - 70 * (1 - .75f * dep * std::max(0.f, 1 - q / .5f)); }, on ? d.bass : d.t.mut, 94);
    for (float q : {0.f, .5f}) d.box(60 + 118 * q, 12, 4, 82, d.kick, .9f, 1);
  };
}
Scene differs() {  // only what the reverb adds
  return [](Pen& d) {
    const float k = d.click(24, 52);
    d.box(6, 34, 36, 36, k > 0 ? d.t.accent : d.t.panel2, 1, 4);
    d.poly({{24, 42}, {34, 62}, {14, 62}, {24, 42}}, k > 0 ? inkOn(d.t.accent) : d.t.ink, 2);
    d.box(54, 8, 126, 90, d.t.well, 1, 3);
    d.curve(68, 110, [&](float u) { return 92 - 58 * std::exp(-u * 3) * (.85f + .15f * std::sin(u * 80)); }, d.t.accent, 92);
    d.box(60, 18, 9, 74, d.t.ink, 1 - .88f * k);
    d.say(k > .5f ? "only reverb" : "sound + reverb", 172 - 74, 24, 9.5f, d.t.lab, 400);
  };
}
// ---- the strip of sections
void sections(Pen& d, float y, float k, float dim = 1) {
  const char* n[3] = {"Intro", "Main", "End"};
  const float X[4] = {8, 52, 134, 180};
  const SkColor L[3] = {d.lead, d.bass, d.voice};
  for (int i = 0; i < 3; ++i) { const float q = std::clamp(k * 3 - (float)i, 0.f, 1.f); d.box(X[i], y, (X[i + 1] - X[i] - 2) * q, 16, L[i], dim); if (q > .8f) d.say(n[i], X[i] + 5, y + 12, 9.5f, d.t.ink); }
}
Scene mark() {
  return [](Pen& d) {
    const float k = d.go(.2f, .8f);
    d.box(8, 10, 172, 16, d.t.panel2);
    sections(d, 10, k);
    for (int i = 0; i < 3; ++i) { const SkColor L[3] = {d.kick, d.bass, d.lead}; for (int q = 0; q < 4; ++q) d.clip(8 + q * 43.f, 34 + i * 22.f, 41, 18, L[i], .7f); }
    const float q = std::min(k * 3, 2.999f), f = q - std::floor(q), X[4] = {8, 52, 134, 180};
    const int i = (int)q;
    d.hand = {d.mix(X[i] + 2, X[i + 1] - 4, f), 18};
    d.down = d.p > .2f && d.p < .82f && f > .06f;
  };
}
Scene loops(const char* name, bool play) {
  return [=](Pen& d) {
    const float k = d.click(108, 17, true, .24f);
    d.box(8, 8, 56, 16, d.lead, .5f); d.say("Intro", 14, 20, 9.5f, d.t.ink);
    d.box(66, 8, 66, 16, d.bass, k > 0 ? 1 : .8f); d.say(name, 72, 20, 9.5f, d.t.ink, 700);
    d.box(134, 8, 46, 16, d.voice, .5f); d.say(play ? "End" : "Drop", 140, 20, 9.5f, d.t.ink);
    d.box(66, 28, 66 * k, 5, d.t.warn, 1, 1);
    for (int i = 0; i < 3; ++i) { const SkColor L[3] = {d.kick, d.bass, d.lead}; for (int q = 0; q < 4; ++q) { const float x = q == 0 ? 8.f : q == 1 ? 66.f : q == 2 ? 99.f : 134.f, w = q == 0 ? 56.f : q == 3 ? 46.f : 32.f; d.clip(x, 38 + i * 15.f, w, 13, L[i], q == 1 || q == 2 ? 1 : 1 - .6f * k); } }
    const float r = std::fmod(d.go(.5f, .99f) * 1.6f, 1.f);
    if (k > 0) { d.line(66, 28, 66, 84, d.t.warn, 1.5f); d.line(132, 28, 132, 84, d.t.warn, 1.5f); }
    if (play) {
      const bool on = d.p > .56f;
      if (d.p > .42f) { const float m = Pen::ease(.42f, .53f, d.p); d.hand = {d.mix(108, 94, m), d.mix(17, 96, m)}; d.down = d.p > .54f && d.p < .6f; }
      d.box(80, 86, 28, 18, on ? d.t.ok : d.t.panel2, 1, 3);
      d.playMark(94, 95, 5, on ? inkOn(d.t.ok) : d.t.ok);
      if (on) d.line(66 + 66 * r, 30, 66 + 66 * r, 84, d.t.ink, 1.8f);
    } else d.say("loops", 99, 98, 10, d.t.warn, 600, true, k);
  };
}
Scene thin(bool start) {  // clips of the first or last part go quiet
  return [=](Pen& d) {
    const float X = start ? 8.f : 137.f, k = d.drag(X + 4, 54, X + 38, 100, .22f, .46f), out = d.go(.6f, .72f);
    sections(d, 6, 1, .7f);
    for (int i = 0; i < 3; ++i) { const SkColor L[3] = {d.kick, d.bass, d.lead}; for (int q = 0; q < 4; ++q) d.clip(8 + q * 43.f, 28 + i * 25.f, 41, 21, L[i], i && q == (start ? 0 : 3) ? 1 - .8f * out : 1); }
    if (d.p > .22f && out < 1) d.edge(X, 51, 40 * k + 2, 50 * k, d.t.ok, 1.6f, 1 - out);
    if (d.p > .5f && d.p < .7f) { const float x = start ? 60.f : 66.f; d.box(x, 58, 62, 22, d.t.panel, 1, 3); d.edge(x, 58, 62, 22, d.t.mut, 1, 1, 3); d.box(x + 3, 61, 56, 16, d.t.accent); d.say("Mute", x + 10, 73, 10, inkOn(d.t.accent)); d.hand = {x + 38, 72}; d.down = d.p > .58f && d.p < .64f; }
  };
}
// ---- under the notes
Scene softer() {
  return [](Pen& d) {
    const float x = 18 + 2 * 21.f, k = d.drag(x + 4, 62, x + 88, 80, .28f, .8f);
    static const float V[8] = {.9f, .85f, .9f, .85f, .9f, .9f, .85f, .9f}, W[8] = {.9f, .85f, .4f, .6f, .35f, .55f, .4f, .9f};
    d.box(4, 4, 178, 44, d.t.well, 1, 3);
    d.box(4, 52, 178, 50, d.t.well, 1, 3);
    for (int i = 0; i < 8; ++i) {
      const float at = std::clamp((k * 5 - (float)(i - 2)) * 1.5f, 0.f, 1.f), v = i < 2 || i > 6 ? V[i] : d.mix(V[i], W[i], at), X = 16 + i * 21.f;
      d.box(X, 10 + (float)((i * 3) % 5) * 7, 17, 6, d.lead, .3f + .7f * v);
      d.line(X + 4, 99, X + 4, 99 - 42 * v, d.lead, 3, .4f + .6f * v);
      d.c->drawCircle(X + 4, 99 - 42 * v, 3.5f, d.fill(d.t.ink));
    }
  };
}
Scene snaps() {
  return [](Pen& d) {
    const float k = d.click(36, 16);
    d.box(6, 6, 66, 20, k > 0 ? d.t.accent : d.t.panel2, 1, 3);
    d.say("Quantize", 39, 20, 10.5f, k > 0 ? inkOn(d.t.accent) : d.t.ink, 600, true);
    d.box(4, 32, 178, 70, d.t.well, 1, 3);
    for (int i = 0; i < 8; ++i) d.line(12 + i * 21.f, 34, 12 + i * 21.f, 100, i % 4 ? d.t.line : d.t.mut, 1);
    static const float off[8] = {4, -5, 6, -4, 5, 7, -6, 4};
    for (int i = 0; i < 8; ++i) d.box(13 + i * 21.f + off[i] * (1 - k), 40 + (float)((i * 3) % 5) * 12, 16, 9, k >= 1 ? d.t.ok : d.lead);
  };
}
Scene tempo() {
  return [](Pen& d) {
    const float k = d.drag(128, 46, 128, 14);
    const int v = (int)std::lround(d.mix(120, 145, k));
    const bool ok = v >= 143;
    d.box(40, 8, 106, 44, d.t.well, 1, 4);
    d.edge(40, 8, 106, 44, ok ? d.t.ok : d.t.line, ok ? 2 : 1, 1, 4);
    d.say(std::to_string(v), 84, 40, 26, ok ? d.t.ok : d.t.ink, 700, true);
    d.say("BPM", 116, 40, 9.5f, d.t.lab, 400);
    const float g = d.mix(25, 16.5f, k);
    for (int i = 0; i * g < 172; ++i) d.box(8 + (float)i * g, i % 4 ? 76 : 68, 4, i % 4 ? 16 : 24, i % 4 ? d.t.mut : d.t.ok);
  };
}
Scene write(bool on) {  // Automation write goes on, or off
  return [=](Pen& d) {
    const float k = d.click(93, 84);
    const bool lit = on == (k > 0);
    d.box(4, 6, 178, 50, d.t.well, 1, 3);
    d.curve(8, 170, [&](float u) { return on ? 48.f : 50 - 38 * u * u; }, on ? d.t.mut : d.bass, on ? -1 : 54);
    if (!on) { const float r = d.go(.45f, .98f); if (k > 0) { d.line(8 + 170 * r, 8, 8 + 170 * r, 54, d.t.ink, 1.8f); d.c->drawCircle(8 + 170 * r, 50 - 38 * r * r, 4, d.fill(d.t.ok)); } }
    d.box(60, 66, 66, 34, lit ? d.t.rec : d.t.panel2, 1, 4);
    const SkColor ink = lit ? inkOn(d.t.rec) : d.t.lab;
    d.poly({{74, 82}, {84, 74}, {96, 82}, {112, 72}}, ink, 2);
    d.say("Auto", 93, 95, 9, ink, 600, true);
  };
}
Scene sweep() {
  return [](Pen& d) {
    const float k = d.drag(30, 74, 30, 26, .2f, .88f);
    d.dial(30, 48, 20, d.mix(.1f, .9f, k), .7f, 1, d.t.accent);
    d.say("Cutoff", 30, 90, 10, d.t.ink, 600, true);
    d.box(64, 8, 118, 90, d.t.well, 1, 3);
    const float r = std::clamp((d.p - .2f) / .68f, 0.f, 1.f);
    if (r > 0) d.curve(66, 114 * r, [&](float u) { return 94 - 80 * Pen::ease(.2f, .88f, .2f + .68f * r * u); }, d.t.rec, 96);
    d.line(66 + 114 * r, 10, 66 + 114 * r, 96, d.t.ink, 1.8f);
    if (r > 0 && r < 1) d.c->drawCircle(174, 18, 4, d.fill(d.t.rec));
  };
}
Scene loopOff() { return [](Pen& d) { bar(Loop, true, true, true)(d); }; }
Scene playSynth() {
  return [](Pen& d) {
    const float k = d.click(24, 92), r = d.go(.42f, 1);
    d.box(4, 6, 178, 32, d.t.well, 1, 3);
    d.curve(8, 170, [&](float u) { return 22 + 12 * k * std::sin(u * 40 + d.p * 20) * std::sin(u * kPi); }, d.t.accent);
    d.box(4, 44, 178, 34, d.t.panel2, .6f);
    static const float L[][2] = {{0, 2}, {.13f, 0}, {.26f, 3}, {.4f, 1}, {.54f, 2}, {.68f, 0}, {.83f, 1}};
    for (auto& q : L) d.box(8 + q[0] * 170, 48 + q[1] * 7, 20, 6, d.lead, k > 0 && std::fabs(r - q[0] - .06f) < .07f ? 1 : .6f);
    if (k > 0) d.line(8 + 170 * r, 44, 8 + 170 * r, 78, d.t.ink, 1.8f);
    d.box(8, 82, 34, 20, k > 0 ? d.t.ok : d.t.panel2, 1, 3);
    d.playMark(25, 92, 5, k > 0 ? inkOn(d.t.ok) : d.t.ok);
  };
}
// the smart loop over eight bars: 0 the key loops here, 1 a click outside, 2 the key again further on, 3 the next best one,
// 4 a loop drawn by hand with the best length starred
Scene smart(int what) {
  return [=](Pen& d) {
    auto x = [](float bar) { return 8 + 21.5f * bar; };
    float a = 1, b = 5, shown = 1, head = 0;
    if (what == 0) { shown = d.go(.3f, .38f); head = d.mix(2.2f, 4.9f, d.go(.1f, .75f)); if (d.p > .75f) head = d.mix(1, 2.5f, d.go(.75f, 1)); }
    if (what == 1) { const float k = d.click(x(6.6f), 20, false, .45f); shown = 1 - k; head = k > 0 ? 6.6f + d.go(.5f, 1) : d.mix(2, 4, d.p / .45f); }
    if (what == 2) { a = 4; b = 8; shown = d.go(.35f, .43f); head = d.mix(5, 7.6f, d.go(0, 1)); }
    if (what == 3) { const float m = d.go(.35f, .55f); a = d.mix(1, 3, m); b = d.mix(5, 7, m); head = d.mix(3.2f, 4.6f, d.p); }
    if (what == 4) { const float m = d.go(.2f, .6f); a = 1; b = d.mix(1, 5, m); shown = m > 0 ? 1 : 0; d.hand = {x(b), 20}; d.down = d.p > .18f && d.p < .65f; head = .3f; }
    d.box(8, 14, 172, 12, d.t.panel2);
    d.box(x(a), 14, x(b) - x(a), 12, d.t.warn, shown, 2);
    for (int i = 0; i < 8; ++i) { d.box(x((float)i) + 1, 30, 19.5f, 16, d.bass, i >= a && i < b && shown > .5f ? 1 : .45f); d.line(x((float)i), 26, x((float)i), 29, d.t.lab, 1); }
    d.line(x(head), 10, x(head), 50, d.t.ink, 1.8f);
    if (what == 4) { if (d.p > .6f) { d.box(x(5) - 26, 56, 52, 18, d.t.ok, 1, 9); d.say("\xE2\x98\x85 4 bars", x(5), 69, 10, inkOn(d.t.ok), 700, true); } return; }
    if (what == 1) return;
    const bool down = d.p > .24f && d.p < .38f;
    if (what == 3) { cap(d, "Alt", 40, 72, 30, down); cap(d, "Shift", 76, 72, 42, down); cap(d, "L", 124, 72, 24, down); }
    else cap(d, "L", 82, 72, 24, down);
  };
}
Scene loopPlay() {
  return [](Pen& d) {
    const float a = Pen::ease(0, .14f, d.p), m = Pen::ease(.44f, .56f, d.p);
    d.hand = {d.mix(70, d.mix(40, 128, m), a), d.mix(80, d.mix(24, 88, m), a)};
    d.down = (d.p > .15f && d.p < .2f) || (d.p > .57f && d.p < .63f);
    const float k = d.go(.34f, .42f);
    d.box(8, 10, 172 * (k > 0 ? 1.f : 1.f), 4, d.t.panel2);
    d.box(8, 10, 60 * k, 4, d.t.warn);
    d.box(8, 18, 172, 26, d.t.panel2, .6f);
    d.clip(8, 18, 60, 26, d.kick, 1, d.p > .16f);
    cap(d, kCmd, 14, 78, 38, d.p > .24f && d.p < .36f);
    cap(d, "L", 56, 78, 24, d.p > .26f && d.p < .36f);
    const bool on = d.p > .6f;
    d.box(112, 76, 34, 24, on ? d.t.ok : d.t.panel2, 1, 3);
    d.playMark(129, 88, 6, on ? inkOn(d.t.ok) : d.t.ok);
    if (on) { const float r = std::fmod((d.p - .6f) * 4, 1.f); d.line(8 + 60 * r, 10, 8 + 60 * r, 48, d.t.ink, 1.8f); }
  };
}
// ---- film
void strip(Pen& d, float y, float a = 1) {
  d.box(8, y, 172, 30, d.t.panel2, a);
  for (int i = 0; i < 13; ++i) { d.box(12 + i * 13.f, y + 2, 7, 4, d.t.bg, a, 1); d.box(12 + i * 13.f, y + 24, 7, 4, d.t.bg, a, 1); }
  const SkColor L[4] = {d.voice, d.lead, d.bass, d.kick};
  for (int i = 0; i < 4; ++i) d.box(10 + i * 42.5f, y + 8, 40, 14, L[i], .55f * a, 1);
}
void flag(Pen& d, float x, float y, float k, SkColor col) { if (k > 0) { d.line(x, y, x, y + 38 * k, col, 2); d.poly({{x, y}, {x + 16 * k, y + 5}, {x, y + 11}}, col); } }
Scene film(int what) {
  return [=](Pen& d) {
    if (what == 0) {  // a film comes over the tracks
      const float k = d.click(93, 90);
      d.edge(8, 8, 172, 30, d.t.mut, 1, 1 - k);
      strip(d, 8 - 10 * (1 - k), k);
      d.clip(8, 44, 172, 14, d.bass, .7f);
      d.clip(8, 61, 172, 14, d.lead, .7f);
      d.box(52, 80, 82, 20, d.t.accent, 1, 3);
      d.say("Practice film", 93, 94, 10, inkOn(d.t.accent), 600, true);
    } else if (what == 1 || what == 2) {
      const float k = d.click(what == 1 ? 40 : 56, 86);
      strip(d, 22);
      const bool must = what == 2 && k > 0;
      flag(d, 112, 14, what == 2 ? 1 : k, must ? d.t.rec : d.t.warn);
      if (what == 1) { d.line(112, 18, 112, 56, d.t.ink, 1.8f); d.box(12, 74, 56, 22, d.t.accent, 1, 3); d.say("Action", 40, 89, 10.5f, inkOn(d.t.accent), 600, true); }
      else { d.edge(50, 78, 14, 14, must ? d.t.ok : d.t.lab, 1.6f); if (must) d.poly({{53, 85}, {56, 89}, {62, 81}}, d.t.ok, 2); d.say("Must land", 72, 89, 11, d.t.ink); }
    } else if (what == 3) {  // the beats move until one stands on the flag
      const float k = d.click(40, 88);
      strip(d, 16);
      flag(d, 112, 8, 1, d.t.rec);
      const float g = d.mix(23, 26, k);
      for (int i = 0; i * g < 172; ++i) { const bool on = k >= 1 && i == 4; d.box(8 + (float)i * g - 1, 52, on ? 4 : 2.5f, 18, on ? d.t.ok : i % 4 ? d.t.mut : d.t.lab, 1, 1); }
      d.box(12, 78, 58, 20, k > 0 ? d.t.ok : d.t.panel2, 1, 3);
      d.say("118 BPM", 41, 92, 10.5f, k > 0 ? inkOn(d.t.ok) : d.t.ink, 600, true);
    } else if (what == 4) {  // a ring fills until the hit
      d.box(33, 6, 120, 72, d.voice, .4f, 3);
      const float r = std::clamp(d.p / .75f, 0.f, 1.f);
      d.poly({{33, 78}, {70, 42}, {96, 78}}, d.lead, 0, .7f);
      const SkRect o = SkRect::MakeXYWH(75, 24, 36, 36);
      d.c->drawArc(o, 0, 360, false, d.pen(d.t.bg, 6, .6f));
      d.c->drawArc(o, -90, 360 * r, false, d.pen(r >= 1 ? d.t.ok : d.t.warn, 5));
      if (r >= 1) d.done(93, 42, 1);
      d.box(8, 88, 170, 8, d.t.panel2);
      d.box(8, 88, 170 * .75f * r, 8, d.t.accent);
      flag(d, 8 + 170 * .75f, 80, .5f, d.t.rec);
    } else if (what == 5) {  // music goes down under the speech
      const float k = d.click(30, 16);
      d.box(6, 6, 52, 20, k > 0 ? d.t.accent : d.t.panel2, 1, 3);
      d.say("Speech", 32, 20, 10.5f, k > 0 ? inkOn(d.t.accent) : d.t.ink, 600, true);
      d.box(66, 34, 66, 20, d.voice, .3f + .5f * k, 3);
      for (int i = 0; i < 12; ++i) d.box(70 + i * 5.f, 44 - 7 * std::fabs(std::sin(i * 2.1f)), 3, 14 * std::fabs(std::sin(i * 2.1f)) + 1, d.t.ink, 1, 1);
      for (int i = 0; i < 28; ++i) { const float x = 8 + i * 6.2f, h = (12 + 8 * std::fabs(std::sin(i * 1.4f))) * (x > 60 && x < 134 ? 1 - .6f * k : 1); d.box(x, 80 - h, 4, 2 * h, d.bass, 1, 1); }
    } else if (what == 6) {  // take B
      const float k = d.click(151, 24);
      d.box(8, 8, 166, 44, d.voice, .35f, 3);
      for (int i = 0; i < 2; ++i) { const bool on = i == (k > 0 ? 1 : 0); d.box(116 + i * 28.f, 14, 24, 22, on ? d.t.accent : d.t.panel2, 1, 3); d.say(i ? "B" : "A", 128 + i * 28.f, 30, 12, on ? inkOn(d.t.accent) : d.t.ink, 700, true); }
      d.clip(8, 60, 166, 18, k > 0 ? d.lead : d.bass);
      d.clip(8, 82, 166, 18, k > 0 ? d.voice : d.kick);
    } else {  // how loud it comes out
      const float k = d.click(44, 32);
      const char* n[2] = {"TV", "Web"};
      for (int i = 0; i < 2; ++i) { const bool on = !i && k > 0; d.box(8, 18 + i * 32.f, 64, 26, on ? d.t.accent : d.t.panel2, 1, 3); d.say(n[i], 40, 35 + i * 32.f, 11, on ? inkOn(d.t.accent) : d.t.ink, 600, true); }
      const float v = d.mix(.86f, .52f, k);
      d.box(100, 8, 30, 92, d.t.well);
      d.box(100, 8 + 92 * (1 - v), 30, 92 * v, d.t.ok, 1, 1);
      d.line(94, 8 + 92 * .48f, 136, 8 + 92 * .48f, d.t.warn, 2);
      d.say("-23", 142, 56, 11, d.t.warn);
    }
  };
}

const std::map<std::string, Scene>& table() {
  static const std::map<std::string, Scene> T = [] {
    const std::vector<const char*> drums = {"Hat", "Snare", "Kick"};
    const std::vector<Cell> kicks = {{2, 0}, {2, 2}, {2, 4}, {2, 6}}, snares = {{1, 2}, {1, 6}}, hats = {{0, 1}, {0, 3}, {0, 5}, {0, 7}};
    std::vector<Cell> both = kicks;
    both.insert(both.end(), snares.begin(), snares.end());
    std::vector<Cell> on16, off16;
    for (int i = 0; i < 8; ++i) (i % 4 ? off16 : on16).push_back({i % 4 ? 1 : 0, i});
    auto count = [](Pen& d, float k) {
      d.box(30, 8, 60, 26, k > 0 ? d.t.accent : d.t.panel2, 1, 3);
      d.poly({{52, 28}, {56, 13}, {64, 13}, {68, 28}}, d.t.ink, 1.6f);
      d.line(60, 26, 67, 14, d.t.ink, 1.6f);
      const char* n[4] = {"1", "2", "3", "4"};
      for (int i = 0; i < 4; ++i) { d.box(12 + i * 41.f, 62, 37, 32, d.t.panel2, k, 3); d.say(n[i], 30.5f + i * 41.f, 84, 16, i == 3 ? d.t.rec : d.t.ink, 700, true, k); }
    };
    std::map<std::string, Scene> m = {
        {"playing", bar(Go, false, true)}, {"la.play", bar(Go, false, true)}, {"la.stop", bar(Stop, true, false)},
        {"rv.record", bar(Rec, false, true)}, {"rv.take", bar(Rec, true, false)}, {"ls.play", loopOff()},
        {"fs.keys", playSynth()}, {"fs.mute", trackKey('M', false, true)}, {"fs.unmute", trackKey('M', true, false)},
        {"tempo", tempo()}, {"rt.fast", tempo()}, {"rt.slow", tempo()}, {"rt.click", menu({"Click: off", "Click: on"}, 1, count)},
        {"rb.track", addTrack("+ Instrument", "Bass", false)}, {"rb.notes", grid({"C", "A"}, 8, {}, {{1, 1}, {1, 3}, {1, 5}, {0, 7}})},
        {"rb.octave", grid({"High", "Low"}, 8, {{0, 1}, {0, 3}, {0, 5}, {0, 7}}, {{1, 1}, {1, 3}, {1, 5}, {1, 7}})},
        {"os.attack", knob("Attack", .05f, .6f, .4f, .9f, Pad)}, {"os.decay", knob("Decay", .75f, .2f, 0, .3f, Pluck)},
        {"roll", grid({"Kick", "Bass"}, 8, on16, off16, 1)},
        {"decay", knob("Decay", .7f, .22f, 0, .32f, Decay)}, {"cutoff", knob("Cutoff", .3f, .62f, .5f, .8f, Filter)},
        {"pumpOn", addFx("sidechain", "Sidechain", 2)}, {"depth", knob("Depth", .15f, .65f, .5f, .8f, Duck)},
        {"release", knob("Shape", .9f, .35f, .2f, .5f, Back)}, {"compare", offOn()},
        {"loopBuild", loops("Build", false)}, {"loopDrop", loops("Drop", true)}, {"dark", knob("Cutoff", .75f, .2f, 0, .3f, Filter)},
        {"writeOn", write(true)}, {"writeOff", write(false)}, {"sweep", sweep()},
        {"soloKick", trackKey('S', false, true)}, {"unsolo", trackKey('S', true, false)},
        {"kickLevel", fader(0, .92f, .72f, .66f, .8f, "Kick", "Bass")}, {"bassFit", fader(1, .82f, .52f, .2f, .58f, "Kick", "Bass")},
        {"pumpCheck", knob("Depth", .1f, .5f, .3f, 1, Duck)},
        {"la.devices", opens(Devices)}, {"la.notes", openNotes()}, {"la.browser", opens(Browser)}, {"la.mixer", opens(Mixer)}, {"lv.open", opens(Mixer)},
        {"fb.track", addTrack("+ Instrument", "Drums", false)}, {"fb.clip", newClip("Drums", true)},
        {"fb.kick", grid(drums, 8, {}, kicks, 2)}, {"fb.snare", grid(drums, 8, kicks, snares, 1)}, {"fb.hats", grid(drums, 8, both, hats, 0)}, {"fb.loop", loopPlay()},
        {"lo.play", bar(Go, false, true)}, {"lo.on", smart(0)}, {"lo.out", smart(1)}, {"lo.again", smart(2)}, {"lo.next", smart(3)},
        {"lo.two", menu({"Best Fit", "2 Bars", "4 Bars"}, 1, [](Pen& d, float k) { d.box(8, 10, 172, 8, d.t.panel2); d.box(8, 10, k > 0 ? 43 : 86, 8, d.t.warn); })},
        {"lo.half", menu({"Next Best Loop", "Half as Long", "Twice as Long"}, 1, [](Pen& d, float k) { d.box(8, 10, 172, 8, d.t.panel2); d.box(8, 10, k > 0 ? 22 : 43, 8, d.t.warn); })},
        {"lo.draw", smart(4)}, {"lo.clip", loopPlay()}, {"lo.stop", loopOff()},
        {"rv.track", addTrack("+ Audio", "Voice", true)}, {"rv.arm", trackKey('R', false, true)}, {"rv.count", menu({"Count-in: off", "1 bar", "2 bars"}, 1, count)},
        {"se.save", save()}, {"se.open", opens(Export, "Export")}, {"se.preset", picks("Streaming", "Club", "Archive")}, {"se.write", toFile(false)}, {"se.stems", toFile(false)},
        {"ch.row", chordLane()},
        {"ch.four", menu({"Add chord", "Fill"}, 1, [](Pen& d, float k) { chordRow(d, 10, k); chordNotes(d, 52, 0); })},
        {"ch.track", menu({"Bass", "Chords", "Lead"}, 1, [](Pen& d, float k) { chordRow(d, 10, 1); chordNotes(d, 56, k); })},
        {"me.clip", newClip("Lead", false)}, {"me.notes", grid({"G", "E", "D", "C"}, 8, {}, {{3, 0}, {1, 1}, {0, 3}, {2, 5}, {3, 6}})},
        {"me.velocity", softer()}, {"me.quantize", snaps()},
        {"sy.play", playSynth()}, {"sy.cutoff", knob("Cutoff", .85f, .3f, -1, -1, Filter)}, {"sy.res", knob("Resonance", .1f, .7f, .4f, 1, Peak)},
        {"sy.pluck", knob("Decay", .75f, .2f, 0, .3f, Pluck)}, {"sy.pad", knob("Attack", .05f, .5f, .3f, .8f, Pad)},
        {"ef.delay", addFx("delay", "Echo", 0)}, {"ef.mix", knob("Mix", .1f, .5f, .35f, .7f, Mix)}, {"ef.reverb", addFx("reverb", "Reverb", 1)}, {"ef.hear", differs()}, {"ef.eq", cutLows()},
        {"ls.repeat", repeats()}, {"ls.sections", mark()}, {"ls.intro", thin(true)}, {"ls.end", thin(false)},
        {"lv.level", fader(0, .8f, .55f, .3f, .6f, "Lead", "Bass")}, {"lv.pan", pan()}, {"lv.send", send()}, {"lv.group", groups()},
        {"fm.film", film(0)}, {"fm.mark", film(1)}, {"fm.must", film(2)}, {"fm.tempo", film(3)}, {"fm.watch", film(4)},
        {"fm.speech", film(5)}, {"fm.take", film(6)}, {"fm.level", film(7)}, {"fm.export", toFile(true)},
    };
    return m;
  }();
  return T;
}
}  // namespace

bool hasPic(const std::string& check) { return table().count(check) > 0; }
void drawPic(SkCanvas* c, const Ctx& x, const std::string& check, double p, float pixels) {
  const auto it = table().find(check);
  if (it == table().end()) return;
  Pen d{c, x.th, x.text, (float)std::clamp(p, 0.0, 1.0)};
  it->second(d);
  if (d.hand.x() < 0 && d.hand.y() < 0) return;
  if (d.down) c->drawCircle(d.hand, 9, d.fill(x.th.accent, .35f));
  tips::drawHand(c, Cursor::Arrow, d.hand, 1.1f, pixels);
}

}  // namespace fn::lessons
