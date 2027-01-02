// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Mixer button's standard look (Ilja's pick, 27 Dec 2026; bar_buttons.h says what it shows). It joins the
// meters' own pass: ArrangeScreen brings the levels, and the part of the button that moved by half a point is painted again.
// At rest it asks for no frame.
#include <yoga/Yoga.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include "arrange/arrange.h"
#include "arrange/bar_buttons.h"
#include "arrange/draw_util.h"
#include "core/safe_text.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "include/core/SkVertices.h"
#include "mixer/mixer.h"

namespace fn::ui {

namespace {
constexpr float kPad = 3, kMasterW = 7, kFoot = 0.8f;  // the drawing's measures: the tracks begin at 3, the master's 7 end at 3
constexpr float kLeast = 2;                                        // a column is no narrower
constexpr int kMost = 64;                                          // and there are never more
constexpr int kReds = 20;                                          // the red fades in this many steps
constexpr float kNear = 0.708f;                                    // -6 dB as a height: yellow from here
constexpr float kTagH = 18;

int stepOf(float peak) { return (int)std::lround(std::clamp(std::sqrt(std::max(0.f, peak)), 0.f, 1.f) * MixerButton::kSteps); }  // the faders' own scale, 0 dB at the top

SkColor heatAt(float h) {
  struct Stop { float at; SkColor k; };
  static constexpr Stop stops[] = {
      {0, 0xff3f4a66},      // colour: a scale of heat, the same on the dark screen of every theme
      {0.35f, 0xff8f97a8},  // colour: as above
      {0.6f, 0xfff1ead8},   // colour: as above
      {0.85f, 0xffff9f3f},  // colour: as above
      {0.98f, 0xffff4d4d}}; // colour: as above
  for (size_t i = 1; i < std::size(stops); ++i)
    if (h <= stops[i].at) return mix(stops[i].k, stops[i - 1].k, (h - stops[i - 1].at) / (stops[i].at - stops[i - 1].at));
  return stops[4].k;
}

std::string tagDb(double g) {
  if (g < 0.001) return "-\u221e dB";
  char t[24];
  const double db = 20 * std::log10(g);
  std::snprintf(t, sizeof t, "%s%.1f dB", db > 0.04 ? "+" : "", std::fabs(db) < 0.05 ? 0.0 : db);
  return t;
}

// the tracks' part of the button, and column i of n in it
struct Field {
  float x0, w;
  int n;
  Field(const SkRect& b, int cols) : x0(b.left() + kPad), w(b.width() - 2 * kPad - kMasterW - 2), n(std::max(1, cols)) {}
  float left(int i) const { return x0 + w * i / n; }
  float mid(int i) const { return x0 + w * (i + 0.5f) / n; }
  static int fits(const SkRect& b, int tracks) { return std::clamp(tracks, 1, std::clamp((int)((b.width() - 2 * kPad - kMasterW - 2) / kLeast), 1, kMost)); }
};
}  // namespace

// ============================================================================================ what it shows

MixerButton::Colours MixerButton::coloursOf(const std::string& id) {
  return id == "yellow" ? Colours::Yellow : id == "green" ? Colours::Green : id == "heat" ? Colours::Heat : Colours::Red;
}

void MixerButton::setColours(Colours k) {
  if (k == fColours) return;
  fColours = k;
  invalidate();
}

SkRect MixerButton::cell() const { return bounds().makeOutset(1, 1); }

void MixerButton::marks(std::vector<Mark> m, float master) {
  bool same = m.size() == fMarks.size() && std::fabs(master - fMasterMark) < 0.01f;
  for (size_t i = 0; same && i < m.size(); ++i) same = m[i].col == fMarks[i].col && std::fabs(m[i].pos - fMarks[i].pos) < 0.01f;
  if (same) return;
  fMarks = std::move(m);
  fMasterMark = master;
  if (shown() == Look::Skyline) invalidate();
}

// With more tracks than columns each column shows the loudest of its tracks.
void MixerButton::sky(const std::vector<song::Meter>& t, float l, float r) {
  const bool blind = fS->mixer() && fS->mixer()->blind();  // a Blind test: the tracks' levels would tell which mix is on
  const int tracks = (int)t.size(), n = tracks ? Field::fits(cell(), tracks) : 0;
  const double now = this->now();
  if ((int)fSky.size() != n) { fSky.assign((size_t)n, {}); invalidate(); }
  std::vector<float> pk((size_t)n, 0.f);
  float most = std::max(l, r);
  for (int i = 0; i < tracks && !blind; ++i) {
    float& p = pk[(size_t)i * (size_t)n / (size_t)tracks];
    p = std::max({p, t[(size_t)i].l, t[(size_t)i].r});
    most = std::max(most, p);
  }
  const Field f(cell(), n);
  float from = 1e9f, to = -1e9f;
  auto bar = [&](Bar& b, float peak, float x0, float x1) {
    if (peak > kHot) b.hot = now;
    const int h = most <= 0 ? 0 : std::max(stepOf(peak), b.h - 3);  // up at once, down in steps
    if (h == b.h) return;
    b.h = h;
    from = std::min(from, x0);
    to = std::max(to, x1);
  };
  for (int i = 0; i < n; ++i) bar(fSky[(size_t)i], pk[(size_t)i], f.left(std::max(0, i - 1)), f.left(std::min(n, i + 2)));  // its slopes reach into its neighbours
  const float m = cell().right() - kPad - kMasterW;
  bar(fLrBar[0], l, m, m + kMasterW);
  bar(fLrBar[1], r, m, m + kMasterW);
  if (to > from) invalidate(SkRect::MakeLTRB(from - 2, cell().top(), to + 2, cell().bottom() + kPress));
  if (redden(now)) wakeAt(now + 0.07);
}

bool MixerButton::redden(double now) {
  bool any = false, moved = false;
  auto one = [&](Bar& b) {
    const double left = 1 - (now - b.hot) / kFade;
    const int q = left <= 0 ? 0 : Tween::instant ? kReds : std::min(kReds, (int)std::ceil(left * kReds));
    any = any || q > 0;
    moved = moved || q != b.red;
    b.red = q;
  };
  for (Bar& b : fSky) one(b);
  for (Bar& b : fLrBar) one(b);
  if (moved) invalidate();
  return any;
}

void MixerButton::wake(double now) {
  fS->settleMaster();
  if (shown() != Look::Skyline) { invalidate(); return; }
  if (redden(now)) wakeAt(now + 0.07);
}

// ============================================================================================ the pointer

bool MixerButton::points() const {
  const song::Song* S = fS->song();
  return shown() == Look::Skyline && S && !S->tracks.empty() && window() && fS->mixer()->hidden() && !fS->mixer()->blind() && !window()->menuOpen(this);
}

int MixerButton::trackAt(SkPoint p) const {
  const song::Song* S = fS->song();
  if (!S || S->tracks.empty()) return kNone;
  const SkRect b = cell();
  if (p.x() >= b.right() - kPad - kMasterW - 1.6f) return kMaster;
  const Field f(b, 1);
  const int n = (int)S->tracks.size();
  return std::clamp((int)std::floor((p.x() - f.x0) / f.w * n), 0, n - 1);
}

SkPoint MixerButton::spot(int track) const {
  const SkRect b = cell();
  const int n = fS->song() ? std::max(1, (int)fS->song()->tracks.size()) : 1;
  return {track == kMaster ? b.right() - kPad - kMasterW / 2 : Field(b, n).mid(track), b.centerY()};
}

std::string MixerButton::pid(int track) const {
  const song::Song* S = fS->song();
  if (track == kMaster) return "ms";
  return S && track >= 0 && track < (int)S->tracks.size() ? "t:" + S->tracks[(size_t)track].id + ":vol" : std::string();
}

float MixerButton::faderAt(int track) const {
  const std::string p = pid(track);
  const double n = p.empty() ? 0 : fS->knobNow(p);  // automation and a move that is not in the song yet count
  return n <= 0.001 ? 0 : faderPos(std::pow(10, song::taperDb(n) / 20));
}

void MixerButton::turn(int track, float pos) {
  const std::string p = pid(track);
  if (p.empty()) return;
  const double g = faderGain(std::clamp(pos, 0.f, 1.f));
  fS->turnKnob(p, g < 0.001 ? 0 : song::taperPos(20 * std::log10(g)));
  aim(track);
}

// this track is lit, with its name and volume over the button
void MixerButton::aim(int track) {
  const song::Song* S = fS->song();
  if (!S || !window() || track == kNone || pid(track).empty()) return;
  fOver = track;
  fCap = faderAt(track);
  if (!fTag) fTag = window()->root()->add<MixerTag>();  // the window's last part: over the devices
  if (!fTipAway) { fTip = std::exchange(tip, std::string()); fTipAway = true; }
  const song::Track* k = track == kMaster ? nullptr : &S->tracks[(size_t)track];
  fTag->show(winRect(), (k ? k->name : std::string("Master")) + "  " + tagDb(faderGain(fCap)), k ? pageTheme().trackCol(k->color) : 0);
  invalidate();
}

void MixerButton::letGo() {
  if (fGo) fS->holdKnob(fHeldPid, false);
  fHeld = kNone;
  fGo = false;
  fHeldPid.clear();
}

void MixerButton::leave() {
  letGo();
  if (fTipAway) { tip = std::move(fTip); fTipAway = false; }
  if (fTag) fTag->setHidden(true);
  if (fOver == kNone) return;
  fOver = kNone;
  invalidate();
}

void MixerButton::hoverChanged() {
  WebButton::hoverChanged();
  if (shown() != Look::Skyline) return;
  if (!hovered() && !fGo) leave();
  else if (hovered() && fHeld == kNone && points()) aim(trackAt(toLocal(window()->pointerPos())));  // before a tooltip is thought of
  if (!fGlow.aim(hovered() ? 1.f : 0.f, hovered() ? 0.07 : 0.09)) return;
  if (Tween::instant) fGlow.end(); else animate();
}

bool MixerButton::tick(double now) {
  fNow = now;
  const bool glows = fGlow.step(now);
  if (shown() == Look::Skyline) { invalidate(); return glows; }
  return stepSliders(now) || glows;
}

void MixerButton::stilled() {
  fMove = SlidersMove::None;
  fGlow.end();
}

bool MixerButton::pointer(const PointerEvent& e, SkPoint p) {
  if (e.kind == PointerEvent::Down) {
    if (e.button != 0) leave();  // its window opens: the tag would lie under it
    else if (points()) {
      aim(trackAt(p));
      fHeld = fOver;
      fHeldPid = pid(fHeld);
      fY0 = p.y();
      fPos0 = fCap;
    }
  } else if (e.kind == PointerEvent::Move) {
    if (fHeld != kNone) {
      if (pid(fHeld) != fHeldPid) { leave(); return true; }  // the song changed under it
      if (!fGo && std::fabs(p.y() - fY0) > 1.5f) {  // a drag is no click
        fGo = true;
        fPressed = false;
        fS->holdKnob(fHeldPid, true);
        window()->pointerShape();
      }
      if (fGo) { turn(fHeld, fPos0 + (fY0 - p.y()) / kWay * ((e.mods & kShift) ? 0.1f : 1.f)); return true; }
    } else if (hovered() && points()) {
      if (const int t = trackAt(p); t != fOver) aim(t);
    }
  } else if (e.kind == PointerEvent::Up && fHeld != kNone) {
    const bool moved = fGo;
    letGo();
    if (moved) {
      if (!hovered()) { leave(); if (fGlow.aim(0, 0.09)) { if (Tween::instant) fGlow.end(); else animate(); } }
      invalidate();
      return true;
    }
  }
  return WebButton::pointer(e, p);
}

bool MixerButton::scroll(const ScrollEvent& e, SkPoint p) {
  const int t = points() && fHeld == kNone ? trackAt(p) : kMaster;
  if (fHeld != kNone) return true;
  if (t == kMaster) {
    fS->nudgeMaster(e.dy);
    if (points()) aim(kMaster);
    invalidate();
  } else {
    turn(t, faderAt(t) + e.dy * 0.002f);  // one undo step for a turn of the wheel
  }
  return true;
}

std::string MixerButton::hintAt(SkPoint) const {
  if (over() == kNone) return {};
  return "Click: open Mixer · Drag or scroll: volume of this track · Shift: in small steps";
}

// ============================================================================================ the picture

void MixerButton::skyline(SkCanvas* c, const Ctx& x) {
  const Theme& th = x.th;
  const SkRect b = cell();
  const bool on = onFn ? onFn() : fOn, down = fPressed && hovered();
  const float g = on ? 0 : std::clamp(fGlow.at(fNow), 0.f, 1.f);
  const int lit = on ? kNone : over();
  // the same gray as its four neighbours, the levels float on it and the word stands under them (Ilja's pick, 30 Dec 2026)
  const SkColor rest = th.flat ? shaded(th.strip) : pageC(0xff30313a);
  SkColor ground = on ? mix(th.accent, rest, 0.42f) : mix(th.light ? SK_ColorBLACK : SK_ColorWHITE, rest, 0.06f * g);
  if (down) ground = mix(ground, SK_ColorBLACK, 0.86f);
  const float rad = ctlCorner(4);
  openFace(c, th, b, false, false, false);
  if (ground != rest) c->drawRRect(SkRRect::MakeRectXY(b, rad, rad), fillP(ground));
  const float back = lit != kNone ? 1 - 0.45f * g : 1;  // the others step back
  auto col = [&](SkColor k, float a = 1) { return mix(k, ground, a * back); };
  const SkColor grey = mix(th.lab, th.mut, 0.4f), red = th.meter[3];
  auto base = [&](float h) {
    if (fColours == Colours::Heat) return heatAt(h);
    if (fColours != Colours::Red && h > kNear) return th.meter[2];
    return fColours == Colours::Green ? th.meter[1] : grey;
  };
  auto redOf = [&](const Bar& k) { return fColours == Colours::Heat ? 0.f : k.red / (float)kReds; };  // the scale ends in red itself
  const int n = (int)fSky.size();
  const bool word = worded();
  const float line = wordLine(bounds()), foot = word ? line - kWordCap - 2 : b.bottom() - kFoot, high1 = foot - b.top() - (word ? 4 : 2);
  auto high = [](const Bar& k) { return k.h / (float)kSteps; };
  auto yAt = [&](float h) { return foot - high1 * h; };
  {
    SkAutoCanvasRestore ar(c, true);
    if (word) c->clipRect(SkRect::MakeLTRB(b.left(), b.top(), b.right(), foot));
    c->clipRRect(SkRRect::MakeRectXY(b.makeInset(0.9f, 0.9f), std::max(0.f, rad - 0.9f), std::max(0.f, rad - 0.9f)), true);
    const Field f(b, n);
    if (n > 0) {
      // the colours as upright pieces, and over them the ground down to the skyline: one path, whatever the colours are
      const float x0 = f.x0 - 2, x1 = f.x0 + f.w, top = b.top();
      if (fColours == Colours::Red) c->drawRect(SkRect::MakeLTRB(x0, yAt(1), x1, b.bottom()), fillP(col(grey)));
      else {  // each track's colour in its middle, blending into its neighbours'
        SkPoint at[2 * kMost + 4];
        SkColor ks[2 * kMost + 4];
        int v = 0;
        auto put = [&](float px, SkColor k) { for (float py : {yAt(1), b.bottom()}) { at[v] = {px, py}; ks[v++] = k; } };
        put(x0, col(base(high(fSky[0]))));
        for (int i = 0; i < n; ++i) put(f.mid(i), col(base(high(fSky[(size_t)i]))));
        put(x1, col(base(high(fSky[(size_t)n - 1]))));
        c->drawVertices(SkVertices::MakeCopy(SkVertices::kTriangleStrip_VertexMode, v, at, nullptr, ks), SkBlendMode::kDst, SkPaint());
      }
      for (int i = 0; i < n; ++i)
        if (const float a = redOf(fSky[(size_t)i]); a > 0)
          c->drawRect(SkRect::MakeLTRB(i ? f.left(i) : x0, yAt(1), f.left(i + 1), b.bottom()), fillP(col(mix(red, base(high(fSky[(size_t)i])), a))));
      const float flat = std::min(0.9f, f.w / n * 0.25f);
      SkPathBuilder p;
      p.moveTo(x0 - 1, top);
      p.lineTo(x0 - 1, yAt(high(fSky[0])));
      for (int i = 0; i < n; ++i) {
        const float y = yAt(high(fSky[(size_t)i]));
        p.lineTo(f.mid(i) - flat, y);
        p.lineTo(f.mid(i) + flat, y);
      }
      p.lineTo(x1 + 1, yAt(high(fSky[(size_t)n - 1])));
      p.lineTo(x1 + 1, top);
      p.close();
      SkPaint q = fillP(ground);
      q.setAntiAlias(true);
      c->drawPath(p.detach(), q);
    }
    const float m = b.right() - kPad - kMasterW, bw = (kMasterW - 0.8f) / 2;
    // the faders, quiet: a mixer at rest is not an empty box. Not in a Blind test, they would tell which mix is on
    if (!(fS->mixer() && fS->mixer()->blind())) {
      auto fader = [&](float left, float right, float pos, SkColor k) {
        const float mid = (left + right) / 2, half = std::clamp((right - left) / 2 - 0.6f, 1.f, 4.f), y = std::round(yAt(pos) * 2) / 2;
        c->drawRect(SkRect::MakeLTRB(mid - 0.5f, y, mid + 0.5f, foot), fillP(col(k, 0.28f)));
        c->drawRect(SkRect::MakeLTRB(mid - half, y - 1, mid + half, y + 1), fillP(col(k, 0.62f)));
      };
      const int all = (int)fMarks.size(), shows = all ? Field::fits(b, all) : 0;
      const Field own(b, shows);
      for (int i = 0; i < shows; ++i) {
        const Mark& k = fMarks[(size_t)((i * all + shows - 1) / shows)];
        fader(own.left(i), own.left(i + 1), k.pos, th.trackCol(k.col));
      }
      if (fMasterMark >= 0) fader(m, m + kMasterW, fMasterMark, grey);
    }
    for (int k = 0; k < 2; ++k) {
      const float h = high(fLrBar[k]);
      if (h > 0) c->drawRect(SkRect::MakeLTRB(m + k * (bw + 0.8f), yAt(h), m + k * (bw + 0.8f) + bw, b.bottom()), fillP(col(mix(red, base(h), redOf(fLrBar[k])))));
    }
    if (const int tracks = fS->song() ? (int)fS->song()->tracks.size() : 0; lit != kNone && g > 0.01f && lit < tracks) {
      float a = m, z = m + kMasterW, h = std::max(high(fLrBar[0]), high(fLrBar[1])), r = std::max(redOf(fLrBar[0]), redOf(fLrBar[1]));
      if (lit != kMaster) {
        a = z = 0; h = r = 0;
        const Field own(b, tracks);
        a = own.left(lit);
        z = own.left(lit + 1);
        if (z - a < kLeast) { const float mid = own.mid(lit); a = mid - kLeast / 2; z = mid + kLeast / 2; }
        if (n > 0) { const Bar& k = fSky[(size_t)std::min(n - 1, lit * n / tracks)]; h = high(k); r = redOf(k); }
      }
      c->drawRect(SkRect::MakeLTRB(a, b.top(), z, b.bottom()), fillP(withAlpha(th.light ? SK_ColorBLACK : SK_ColorWHITE, 0.13f * g)));
      if (h > 0) c->drawRect(SkRect::MakeLTRB(a, yAt(h), z, b.bottom()), fillP(withAlpha(r > 0.5f ? red : th.ink, g)));
      const float y = yAt(fCap);
      SkPaint cap = fillP(withAlpha(th.ink, g));
      cap.setAntiAlias(true);
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(a - 0.4f, y - 1.1f, z + 0.4f, y + 1.1f), 0.7f, 0.7f), cap);
    }
  }
  if (word) {
    const std::string& name = fLabel->text();
    const SkFont wf = x.text.inter(600, kWordSize);
    utf8::draw(c, name, std::round(b.centerX() - utf8::width(wf, name) / 2), line, wf, fillP(wordInk(x)));
  }
  if (!on) return;
  SkPaint edge = fillP(th.accent);
  edge.setAntiAlias(true);
  edge.setStyle(SkPaint::kStroke_Style);
  edge.setStrokeWidth(1);
  c->drawRRect(SkRRect::MakeRectXY(b.makeInset(0.5f, 0.5f), std::max(0.f, rad - 0.5f), std::max(0.f, rad - 0.5f)), edge);
}

// ============================================================================================ the tag

MixerTag::MixerTag() {
  YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
  coversMeters = true;
  outset = 0;
  setHidden(true);
}

void MixerTag::show(const SkRect& button, const std::string& text, SkColor colour) {
  const float w = std::ceil(utf8::width(window()->text().inter(500, 10), text)) + (colour ? 24 : 14);
  const SkRect room = parent()->winRect();
  const float x = std::clamp(std::round(button.centerX() - w / 2), room.left() + 4, std::max(room.left() + 4, room.right() - w - 4));
  const float y = button.top() - 6 - kTagH >= room.top() ? button.top() - 6 - kTagH : button.bottom() + 6;
  const SkPoint at = parent()->toLocal({x, y});
  setHidden(false);
  placeNow(SkRect::MakeXYWH(at.x(), at.y(), w, kTagH));
  if (text == fText && colour == fCol) return;
  fText = text;
  fCol = colour;
  invalidate();
}

void MixerTag::paint(SkCanvas* c, const Ctx& x) {
  const SkRect b = bounds();
  const float q = ctlCorner(4);
  c->drawRRect(SkRRect::MakeRectXY(b, q, q), fillP(x.th.tipEdge));
  c->drawRRect(SkRRect::MakeRectXY(b.makeInset(1, 1), q, q), fillP(x.th.tip));
  if (fCol) c->drawRect(SkRect::MakeXYWH(7, b.centerY() - 2.5f, 5, 5), fillP(fCol));
  utf8::draw(c, fText, fCol ? 17.f : 7.f, b.centerY() + 3.6f, x.text.inter(500, 10), fillP(x.th.tipInk));
}

}  // namespace fn::ui
