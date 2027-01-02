// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the player's window (see shapeshift_view.h).
#include "ctl/shapeshift_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/safe_text.h"
#include "core/ui/win_tab.h"
#include "ctl/controllers.h"
#include "ctl/hub.h"
#include "ctl/push1.h"
#include "ctl/push_map.h"
#include "ctl/push_song_light.h"
#include "ctl/push_view.h"
#include "ctl/shapeshift_sign.h"
#include "ctl/song_pads.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPath.h"
#include "include/core/SkRRect.h"
#include "samples/library.h"

namespace fn::ctl {
namespace {

constexpr float kRise = 5, kPadH = 2.6f, kBtnH = 1.3f, kKnobH = 16, kDrawLine = .55, kRiseTime = .25;  // mm, seconds
constexpr ShapeshiftCamera kLooks[4] = {{0, 0}, {34, 0}, {30, -28}, {55, 0}};  // from above, as on the desk, from the side, from the chair
constexpr float kDegPerPt = .12f;  // calm (Ilja: low sensitivity, the turn is rarely needed)

SkColor rgbColor(uint32_t rgb) { return SkColorSetRGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255); }
SkColor darker(SkColor c, float k) { return SkColorSetARGB(SkColorGetA(c), SkColorGetR(c) * k, SkColorGetG(c) * k, SkColorGetB(c) * k); }  // colour: a side of the same thing
SkPaint fillOf(SkColor c) {
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(c);
  return p;
}
SkRect rectOf(const PushControl& k) { return SkRect::MakeXYWH(k.x, k.y, k.w, k.h); }
bool isPad(const PushControl& k) { return k.kind == PushControl::Pad; }

}  // namespace

ShapeshiftScene::ShapeshiftScene(Controllers& c, float scale) : fC(c), fK(scale) {
  width(kPushW * scale).height(kPushH * scale);
  hub().pushPaint[this] = [this] { invalidate(); };
}
ShapeshiftScene::~ShapeshiftScene() { hub().pushPaint.erase(this); }
Hub& ShapeshiftScene::hub() const { return fC.hub(); }

// the plate turns about its middle and leans; the side you hold follows your hand. From above nothing leans at all
SkM44 ShapeshiftScene::matrix(ShapeshiftCamera cam) const {
  constexpr float rad = 3.14159265f / 180, eyeAt = 900;  // mm from the eye to the middle
  SkM44 eye;
  eye.setRC(3, 2, -1 / eyeAt);
  const float a = cam.tilt * rad, b = cam.turn * rad;
  const float fit = fK * (1 - .1f * std::sin(a) - .1f * std::fabs(std::sin(b)));  // turned corners stay in the picture
  return SkM44::Translate(kPushW * fK / 2, kPushH * fK / 2) * SkM44::Scale(fit, fit) * eye
       * SkM44::Rotate({1, 0, 0}, a) * SkM44::Rotate({0, 0, 1}, b) * SkM44::Translate(-kPushW / 2, -kPushH / 2);
}
SkPoint ShapeshiftScene::where(float x, float y, float z) const {
  const SkV4 v = matrix(fCam).map(x, y, z, 1);
  return {v.x / v.w, v.y / v.w};
}
SkRect ShapeshiftScene::presetRect(int i) const {
  const float w = 58, h = 44;
  return SkRect::MakeXYWH(kPushW * fK - 4 * (w + 6) + i * (w + 6), kPushH * fK - h - 2, w, h);
}

void ShapeshiftScene::look(int i) {
  fGoal = kLooks[std::clamp(i, 0, 3)];
  fGlide = true;
  fLast = 0;
  animate();
}
bool ShapeshiftScene::tick(double now) {
  const double dt = fLast > 0 ? std::min(.1, now - fLast) : 1. / 60;
  fLast = fNow = now;
  if (fGlide) {
    const float k = 1 - std::exp((float)-dt * 9);
    fCam.tilt += (fGoal.tilt - fCam.tilt) * k;
    fCam.turn += (fGoal.turn - fCam.turn) * k;
    if (std::fabs(fGoal.tilt - fCam.tilt) + std::fabs(fGoal.turn - fCam.turn) < .05f) fCam = fGoal, fGlide = false;
  }
  invalidate();
  fMoving = false;
  for (auto& [id, s] : fSeen) fMoving |= now - s.since < kDrawLine + kRiseTime;
  return fGlide || fMoving;
}

// one flat piece of the Push at its height: `z` of the plane the drawing lands on
static void atHeight(SkCanvas* c, const SkM44& m, float z, const std::function<void()>& draw) {
  c->save();
  c->concat(m * SkM44::Translate(0, 0, z));
  draw();
  c->restore();
}

void ShapeshiftScene::drawPush(SkCanvas* c, const ui::Ctx& x, ShapeshiftCamera cam, bool thumb) {
  const SkM44 m = matrix(cam);
  Push1* ps = hub().push();
  const bool song = ps && ps->songOn();
  // ---- the body: its thickness shows when it leans
  for (int i = thumb ? 1 : 6; i >= 0; i--)
    atHeight(c, m, -i * 4.f, [&] { c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeWH(kPushW, kPushH), 7, 7), fillOf(i ? SkColorSetRGB(26, 26, 30) : SkColorSetRGB(17, 17, 19))); });  // colour: the Push itself, black in every theme

  // ---- the shapes: which pads are raised, and how far
  std::array<float, 64> rise{};
  std::array<int, 64> of{};
  of.fill(-1);
  struct Slab { const perform::Shape* s; uint32_t rgb; float line, up; };
  std::vector<Slab> slabs;
  if (song) {
    SongPads& s = hub().songPads();
    const auto& loop = s.deck().loop();
    for (const auto& sh : s.deck().learned().shapes) {
      if (sh.pads.empty()) continue;
      auto at = fSeen.find(sh.id);
      if (at == fSeen.end() && !thumb) {
        at = fSeen.emplace(sh.id, Seen{window() ? now() : 0}).first;
        fLast = 0;
        animate();
      }
      const double age = at == fSeen.end() ? 10 : (window() ? now() : 0) - at->second.since;
      const float line = (float)std::clamp(age / kDrawLine, 0., 1.), up = (float)std::clamp((age - kDrawLine) / kRiseTime, 0., 1.);
      const int stem = s.pad(sh.pads[0], 100).look;
      slabs.push_back({&sh, songColour(loop && stem >= 0 ? loop->stemNames[(size_t)stem] : "", stem), line, up});
      for (int i : sh.pads) rise[(size_t)i] = up * kRise, of[(size_t)i] = (int)slabs.size() - 1;
    }
  }
  const PushControl* pad0 = nullptr;
  std::array<SkRect, 64> pads{};
  for (const PushControl& k : pushControls())
    if (isPad(k) && k.num >= 36 && k.num < 100) pads[(size_t)(k.num - 36)] = rectOf(k), pad0 = &k;
  const float gx = pad0 ? (pads[1].left() - pads[0].right()) : 0, gy = pad0 ? (pads[0].top() - pads[8].bottom()) : 0;

  if (!thumb) fRise = rise;

  // the gaps of a shape fill up: a slab under its pads, joining neighbours
  for (const Slab& sl : slabs) {
    if (sl.up <= 0) continue;
    SkPath body;
    for (int i : sl.s->pads) {
      const SkRect r = pads[(size_t)i];
      body.addRect(r.makeOutset(.6f, .6f));
      auto has = [&](int j) { return of[(size_t)j] >= 0 && &slabs[(size_t)of[(size_t)j]] == &sl; };
      const bool right = i % 8 < 7 && has(i + 1), above = i < 56 && has(i + 8);
      if (right) body.addRect(SkRect::MakeLTRB(r.right(), r.top(), r.right() + gx, r.bottom()));
      if (above) body.addRect(SkRect::MakeLTRB(r.left(), r.top() - gy, r.right(), r.top()));
      if (right && above && has(i + 9)) body.addRect(SkRect::MakeLTRB(r.right(), r.top() - gy, r.right() + gx, r.top()));
    }
    const int steps = thumb ? 1 : 4;
    for (int i = 0; i <= steps; i++)
      atHeight(c, m, sl.up * kRise * i / steps, [&] { c->drawPath(body, fillOf(ui::withAlpha(darker(rgbColor(sl.rgb), i == steps ? .55f : .3f), sl.up))); });
  }

  // ---- everything on the plate, from the back to the front, so that nearer things cover farther ones
  std::vector<const PushControl*> order;
  for (const PushControl& k : pushControls()) order.push_back(&k);
  const float sb = std::sin(cam.turn * 3.14159265f / 180), cb = std::cos(cam.turn * 3.14159265f / 180);
  auto depth = [&](const PushControl* k) { const SkRect r = rectOf(*k); return r.centerX() * sb + r.centerY() * cb; };
  std::stable_sort(order.begin(), order.end(), [&](auto* a, auto* b) { return depth(a) < depth(b); });
  SkFont f = x.text.ui();
  f.setSize(4.4f);
  for (const PushControl* kp : order) {
    const PushControl& k = *kp;
    const SkRect r = rectOf(k);
    if (k.kind == PushControl::Screen) {  // sunk into the plate
      atHeight(c, m, 0, [&] { c->drawRRect(SkRRect::MakeRectXY(r.makeOutset(5, 4), 2.5f, 2.5f), fillOf(SkColorSetRGB(6, 6, 8))); });  // colour: the Push itself
      atHeight(c, m, -2, [&] {
        if (!thumb) paintPushScreen(c, r, ps, x);
        else c->drawRect(r, fillOf(SkColorSetRGB(150, 110, 40)));  // colour: the display's amber
      });
    } else if (k.kind == PushControl::Knob) {
      const int steps = thumb ? 1 : 7;
      for (int i = 0; i <= steps; i++)
        atHeight(c, m, kKnobH * i / steps, [&] { c->drawOval(r, fillOf(i == steps ? SkColorSetRGB(62, 62, 68) : SkColorSetRGB(34, 34, 38))); });  // colour: the Push itself
    } else if (k.kind == PushControl::Strip) {
      atHeight(c, m, 0, [&] {
        c->drawRRect(SkRRect::MakeRectXY(r, 3, 3), fillOf(SkColorSetRGB(30, 30, 34)));  // colour: the Push itself
        const float h = (r.height() - 8) / 24;
        for (int i = 0; ps && i < 24; i++)
          if (const int v = ps->strip(i))
            c->drawRect(SkRect::MakeXYWH(r.centerX() - 2.5f, r.bottom() - 4 - (i + 1) * h + 1, 5, h - 2), fillOf(ui::withAlpha(SkColorSetRGB(255, 176, 64), v >= 3 ? 1.f : .45f)));  // colour: the strip's own lamps
      });
    } else {
      const bool pad = isPad(k);
      const int i = k.num - 36;
      const bool grid = pad && i >= 0 && i < 64;
      uint8_t v = ps ? (pad ? ps->pad(i) : ps->button(k.num)) : 0;
      if (v == 255) v = 0;
      SkColor lit = SkColorSetRGB(92, 92, 98);  // colour: unlit lettering on the Push
      if (grid && ps) {
        const uint32_t rgb = ps->padColor(i);
        v = rgb ? 1 : 0;
        lit = rgbColor(rgb);
      } else if (v) {
        lit = k.led == PushControl::Two ? pushButtonColor(k.num, v) : rgbColor(k.led == PushControl::Colour ? p1::rgbOf(v) : k.tint);
        if (k.led == PushControl::Single && v < 4) lit = darker(lit, .4f);
      }
      const bool named = !pad && k.column < 0;
      const float z0 = grid ? rise[(size_t)i] : 0, h = pad ? kPadH : kBtnH;
      const float q = pad ? 2.f : 1.2f;
      const SkColor face = v && !named ? lit : SkColorSetRGB(40, 40, 44);  // colour: the Push itself
      atHeight(c, m, z0 + h / 2, [&] { c->drawRRect(SkRRect::MakeRectXY(r, q, q), fillOf(darker(face, .45f))); });
      atHeight(c, m, z0 + h, [&] {
        c->drawRRect(SkRRect::MakeRectXY(r, q, q), fillOf(face));
        if (grid && ps) paintPadFrame(c, r, q, ps->padFrame(i));
        if (named && !thumb) {  // the lettering lights, as on the real one
          const size_t sp = k.label.find(' ');
          const std::string a = k.label.substr(0, sp), b = sp == std::string::npos ? "" : k.label.substr(sp + 1);
          SkFont g = f;
          const float wide = std::max(utf8::width(g, a), utf8::width(g, b));
          if (wide > r.width() - 2) g.setSize(g.getSize() * (r.width() - 2) / wide);
          auto line = [&](const std::string& t, float y) { utf8::draw(c, t, r.centerX() - utf8::width(g, t) / 2, y, g, fillOf(lit)); };
          if (b.empty()) line(a, r.centerY() + g.getSize() * .36f);
          else line(a, r.centerY() - g.getSize() * .22f), line(b, r.centerY() + g.getSize() * 1.0f);
        }
      });
    }
  }

  // ---- a found shape draws its line round itself: along the outer edges of its pads, a white point leading. Once it is up the line is
  // gone: the only frame that stays is the one that says what comes next
  for (const Slab& sl : slabs) {
    if (sl.up >= 1) continue;
    std::map<std::pair<int, int>, std::vector<std::pair<int, int>>> edges;  // corners in (column, row from the top), clockwise
    for (int i : sl.s->pads) {
      const int col = i % 8, row = 7 - i / 8;
      auto has = [&](int cc, int rr) { return cc >= 0 && cc < 8 && rr >= 0 && rr < 8 && of[(size_t)((7 - rr) * 8 + cc)] >= 0 && &slabs[(size_t)of[(size_t)((7 - rr) * 8 + cc)]] == &sl; };
      if (!has(col, row - 1)) edges[{col, row}].push_back({col + 1, row});
      if (!has(col + 1, row)) edges[{col + 1, row}].push_back({col + 1, row + 1});
      if (!has(col, row + 1)) edges[{col + 1, row + 1}].push_back({col, row + 1});
      if (!has(col - 1, row)) edges[{col, row + 1}].push_back({col, row});
    }
    const float left = pads[56].left() - gx / 2, top = pads[56].top() - gy / 2, sx = pads[0].width() + gx, sy = pads[0].height() + gy;
    auto at = [&](std::pair<int, int> p) { return SkPoint{left + p.first * sx, top + p.second * sy}; };
    std::vector<std::vector<SkPoint>> loops;
    size_t total = 0;
    while (!edges.empty()) {
      auto from = edges.begin()->first;
      std::vector<SkPoint> pts{at(from)};
      for (auto it = edges.find(from); it != edges.end(); it = edges.find(from)) {
        from = it->second.back();
        it->second.pop_back();
        if (it->second.empty()) edges.erase(it);
        pts.push_back(at(from));
      }
      total += pts.size() - 1;
      loops.push_back(std::move(pts));
    }
    float left_ = sl.line * (float)total;
    atHeight(c, m, sl.up * kRise + kPadH + .3f, [&] {
      SkPaint p = fillOf(ui::withAlpha(rgbColor(sl.rgb), 1 - sl.up));
      p.setStyle(SkPaint::kStroke_Style);
      p.setStrokeWidth(1.6f);
      p.setStrokeCap(SkPaint::kRound_Cap);
      for (const auto& pts : loops)
        for (size_t i = 1; i < pts.size() && left_ > 0; i++, left_ -= 1) {
          const float u = std::min(1.f, left_);
          const SkPoint a = pts[i - 1], b{a.x() + (pts[i].x() - a.x()) * u, a.y() + (pts[i].y() - a.y()) * u};
          c->drawLine(a, b, p);
          if (left_ <= 1 && sl.line < 1) c->drawCircle(b, 2.2f, fillOf(SK_ColorWHITE));
        }
    });
  }

  // ---- the player's own name and sign (Ilja: not Ableton's)
  atHeight(c, m, .1f, [&] {
    drawPlayerSign(c, SkRect::MakeXYWH(8, 7, 11, 11), SkColorSetRGB(236, 238, 244));  // colour: print on the Push
    if (!thumb) {
      SkFont g = x.text.ui();
      g.setSize(8);
      utf8::draw(c, kSongPadsName, 22, 15.5f, g, fillOf(SkColorSetRGB(236, 238, 244)));  // colour: print on the Push
    }
  });
}

void ShapeshiftScene::paint(SkCanvas* c, const ui::Ctx& x) {
  drawPush(c, x, fCam, false);
  for (int i = 0; i < 4; i++) {  // the four tilts, dimmed; the one it stands in is clear
    const SkRect r = presetRect(i);
    const bool on = std::fabs(fCam.tilt - kLooks[i].tilt) < 1 && std::fabs(fCam.turn - kLooks[i].turn) < 1;
    const float k = r.width() / (kPushW * fK);
    c->saveLayerAlphaf(nullptr, on ? 1.f : .6f);
    c->translate(r.left(), r.centerY() - kPushH * fK * k / 2);
    c->scale(k, k);
    drawPush(c, x, kLooks[i], true);
    c->restore();
  }
}

const PushControl* ShapeshiftScene::hit(SkPoint p) const {
  const SkM44 m = matrix(fCam);
  const PushControl* found = nullptr;
  for (const PushControl& k : pushControls()) {  // the last one drawn there wins: nearer ones come later in a column
    float z = k.kind == PushControl::Knob ? kKnobH : k.kind == PushControl::Pad ? kPadH : kBtnH;
    if (k.kind == PushControl::Pad && k.num >= 36 && k.num < 100) z += fRise[(size_t)(k.num - 36)];
    const SkRect r = rectOf(k);
    SkPoint q[4];
    const SkPoint at[4] = {{r.left(), r.top()}, {r.right(), r.top()}, {r.right(), r.bottom()}, {r.left(), r.bottom()}};
    for (int i = 0; i < 4; i++) {
      const SkV4 v = m.map(at[i].x(), at[i].y(), z, 1);
      q[i] = {v.x / v.w, v.y / v.w};
    }
    bool in = true;
    for (int i = 0; i < 4; i++) {
      const SkPoint e = q[(i + 1) % 4] - q[i], d = p - q[i];
      in &= e.x() * d.y() - e.y() * d.x() >= 0;
    }
    if (in && k.kind != PushControl::Screen) found = &k;
  }
  return found;
}

bool ShapeshiftScene::pointer(const PointerEvent& e, SkPoint p) {
  Push1* ps = hub().push();
  if (e.kind == PointerEvent::Down && e.button == 1) {  // a free pad keeps its variation
    const PushControl* k = hit(p);
    if (!k || !isPad(*k) || !ps || !ps->songOn()) return false;
    hub().songPads().hold(k->num - 36);
    ps->refresh(), hub().rewake();
    return true;
  }
  if (e.kind == PointerEvent::Down && e.button == 0) {
    for (int i = 0; i < 4; i++)
      if (presetRect(i).contains(p.x(), p.y())) { look(i); return true; }
    fAt = p;
    fDown = hit(p);
    if (!fDown) { fTurning = true, fGlide = false; return true; }
    if (!ps) return true;
    if (fDown->kind == PushControl::Pad) ps->mirrorPad(fDown->num - 36, true, 100);
    else if (fDown->kind == PushControl::Button) ps->mirrorButton(fDown->num, true);
    else if (fDown->kind == PushControl::Knob && fDown->num >= p1::Enc0) ps->mirrorTouch(fDown->num - p1::Enc0, true);
    return true;
  }
  if (e.kind == PointerEvent::Move && fTurning) {  // the near side goes the way the hand goes: right is right, down is down
    fCam.turn = std::clamp(fCam.turn - (p.x() - fAt.x()) * kDegPerPt, -45.f, 45.f);
    fCam.tilt = std::clamp(fCam.tilt - (p.y() - fAt.y()) * kDegPerPt, 0.f, 62.f);
    fAt = p;
    invalidate();
    return true;
  }
  if (e.kind == PointerEvent::Move && fDown && ps && fDown->kind == PushControl::Knob) {  // up or to the right = more
    if (const int n = (int)((p.x() - fAt.x() - (p.y() - fAt.y())) / (fDown->num == p1::Tempo ? 8 : 3))) fAt = p, ps->mirrorDial(fDown->num, n);
    return true;
  }
  if (e.kind == PointerEvent::Up && (fDown || fTurning)) {
    if (fDown && ps) {
      if (fDown->kind == PushControl::Pad) ps->mirrorPad(fDown->num - 36, false, 100);
      else if (fDown->kind == PushControl::Button) ps->mirrorButton(fDown->num, false);
      else if (fDown->kind == PushControl::Knob && fDown->num >= p1::Enc0) ps->mirrorTouch(fDown->num - p1::Enc0, false);
    }
    fDown = nullptr;
    fTurning = false;
    return true;
  }
  return fDown || fTurning;
}

bool ShapeshiftScene::scroll(const ScrollEvent& e, SkPoint p) {
  const PushControl* k = hit(p);
  Push1* ps = hub().push();
  if (!k || !ps || k->kind != PushControl::Knob) return false;
  fWheel += e.precise ? e.dy / 4 : e.dy / 8;
  if (const int n = (int)fWheel) fWheel -= n, ps->mirrorDial(k->num, n);
  return true;
}

// ---------------------------------------------------------------- the song
static std::string clock(double s) { char b[24]; std::snprintf(b, sizeof b, "%d:%02d", (int)s / 60, (int)s % 60); return b; }

ShapeshiftSong::ShapeshiftSong(Controllers& c) : fC(c) {
  height(46).row().alignItems(1);
  fChoose = add<ui::Button>("Choose Song…", [this] {
    if (pads().making()) { pads().stopMaking(); return; }
    if (!fC.openFiles) return;
    fC.openFiles([c = &fC](std::vector<std::string> f) {  // the file window can outlive this one
      if (f.empty()) return;
      c->hub().songPads().make(f[0]);
      if (auto* v = openShapeshift(*c)->song()) v->sync();
    });
  });
  fWhole = add<ui::Button>("Whole Song", [this] { pads().own(true); sync(); });
  fWhole->tip = "Open song, track by track: every section in turn";
  fOwn = add<ui::Button>("This Part", [this] { pads().own(); sync(); });
  fOwn->tip = "Open song, track by track: loop, or section at playhead";
  fPic = add<ui::View>();  // the picture is painted here
  fPic->grow(1);
  fBpm = add<ui::Label>("", 2, ui::Label::Ink);
  fBpm->oneLine();
  auto recut = [this](int what) {
    SongPads& p = pads();
    if (what == 2) p.length(p.source().bars > 4 ? 4 : 8);
    else p.scaleSpeed(what ? 2 : .5);
    sync();
  };
  fHalf = add<ui::Button>("Half", [recut] { recut(0); });
  fHalf->tip = "Speed found twice too fast";
  fTwice = add<ui::Button>("Double", [recut] { recut(1); });
  fTwice->tip = "Speed found twice too slow";
  fBars = add<ui::Button>("8 Bars", [recut] { recut(2); });
  fBars->tip = "Loop length, 4 or 8 bars";
  fStay = add<ui::Button>("Repeat Part", [this] { pads().stay(!pads().stays()); sync(); });
  fStay->tip = "This part goes round until switched off";
  gap(6);
  sync();
}
SkRect ShapeshiftSong::partRect(int k) const {
  const auto& all = pads().parts();
  double sum = 0, at = 0;
  for (int i = 0; i < (int)all.size(); ++i) { if (i < k) at += all[(size_t)i].beats; sum += all[(size_t)i].beats; }
  const float w = songRight() - songLeft();
  return SkRect::MakeLTRB(songLeft() + w * (float)(at / sum) + .5f, 2, songLeft() + w * (float)((at + all[(size_t)k].beats) / sum) - .5f, bounds().height() - 2);
}
float ShapeshiftSong::songLeft() const { return fPic->frame().left() + 4; }
float ShapeshiftSong::songRight() const { return !fBpm->hidden() ? fBpm->frame().left() - 8 : !fStay->hidden() ? fStay->frame().left() - 8 : bounds().width(); }
SongPads& ShapeshiftSong::pads() const { return fC.hub().songPads(); }
void ShapeshiftSong::sync() {
  fChoose->setText(pads().making() ? "Stop" : "Choose Song…");
  fOwn->setHidden(pads().making());
  fWhole->setHidden(pads().making());
  fStay->setHidden(pads().making() || pads().parts().empty());
  fStay->setOn(pads().stays());
  if (pads().making()) animate();
  const SongPads& p = pads();
  const auto& src = p.source();
  const bool have = !src.peaks.empty() && !p.making();
  for (ui::View* v : {(ui::View*)fBpm, (ui::View*)fHalf, (ui::View*)fTwice, (ui::View*)fBars}) v->setHidden(!have);
  if (have) {
    fBpm->setText(std::to_string((int)std::lround(src.bpm)) + " BPM");
    fHalf->setEnabled(p.canScale(.5));
    fTwice->setEnabled(p.canScale(2));
    fBars->setText(std::to_string(src.bars) + " Bars");
  }
  invalidate();
}
bool ShapeshiftSong::tick(double) {
  SongPads& s = pads();
  s.tick();
  const int now = (s.making() ? 1000 * (int)s.step() + (int)(s.done() * 100) : 0) + (s.loading() ? 50000 : 0) + (s.parts().empty() ? 0 : 100000 + 2000 * s.part() + 40 * (s.next() + 2) + 2 * s.jumps() + s.stays());
  if (!s.parts().empty() && s.deck().playing()) invalidate();  // where it is
  if (now != fWas) { fWas = now; sync(); }
  if (Push1* q = fC.hub().push(); q && !s.making() && !s.loading()) q->refresh(), fC.hub().rewake();  // another song: its pads and its screen
  return s.making() || s.loading() || (!s.parts().empty() && s.deck().playing());
}
void ShapeshiftSong::paint(SkCanvas* c, const ui::Ctx& x) {
  SongPads& s = pads();
  const auto& src = s.source();
  const SkRect r = SkRect::MakeLTRB(songLeft(), 2, songRight(), bounds().height() - 2);
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(ui::withAlpha(x.th.ink, .06f));
  c->drawRect(r, p);
  SkFont f = x.text.ui();
  f.setSize(11);
  auto say = [&](const std::string& t) { p.setColor(x.th.ink); utf8::draw(c, t, r.left() + 10, r.centerY() + 4, f, p); };
  if (s.making()) {
    using S = SongPads::Step;
    const S st = s.step();
    const char* what = st == S::Recording ? "Rendering your tracks" : st == S::Reading ? "Reading" : st == S::Loading ? "Getting stem model, once" : st == S::Splitting ? "Splitting into stems" : "Cutting parts and variations";
    p.setColor(ui::withAlpha(x.th.accent, .3f));
    c->drawRect(SkRect::MakeXYWH(r.left(), r.top(), r.width() * (float)std::clamp(s.done(), 0., 1.), r.height()), p);
    say(std::string(what) + (s.done() > 0 ? " " + std::to_string((int)(s.done() * 100)) + "%" : ""));
    return;
  }
  if (!s.error().empty()) { say(s.error()); return; }
  if (!s.parts().empty()) {  // each part of the song; the one that plays is filled as far as it is
    for (int i = 0; i < (int)s.parts().size(); ++i) {
      const SkRect q = partRect(i);
      const bool now = i == s.part(), next = i == s.next() && s.jumps();
      p.setColor(now ? ui::withAlpha(x.th.accent, .3f) : ui::withAlpha(x.th.ink, i == fHotPart ? .16f : .08f));
      c->drawRect(q, p);
      if (now) {
        const double len = s.deck().loop() ? s.deck().loop()->song.len : 0, at = s.deck().playing() && len > 0 ? std::fmod(s.deck().beat(), len) / len : 0;
        p.setColor(ui::withAlpha(x.th.accent, .6f));
        c->drawRect(SkRect::MakeXYWH(q.left(), q.top(), q.width() * (float)at, q.height()), p);
      }
      if (next) { p.setColor(x.th.accent); c->drawRect(SkRect::MakeXYWH(q.left(), q.bottom() - 3, q.width(), 3), p); }
      p.setColor(x.th.ink);
      c->save();
      c->clipRect(q);
      if (q.width() > 14) utf8::draw(c, s.parts()[(size_t)i].name, q.left() + 5, q.centerY() + 4, f, p);
      c->restore();
    }
    return;
  }
  if (const auto l = s.ready() && src.peaks.empty() ? s.deck().loop() : nullptr) {
    say(l->name + ", " + std::to_string((int)std::lround(l->song.len)) + " beats, " + std::to_string((int)std::lround(l->song.bpm)) + " BPM");
    return;
  }
  if (src.peaks.empty()) { say("Drop a song here: its loudest 8 bars become the loop"); return; }
  const float mid = r.centerY(), k = r.width() / (float)src.peaks.size();
  const float a = r.left() + r.width() * (float)(src.from / src.secs), b = r.left() + r.width() * (float)(src.to / src.secs);
  p.setColor(ui::withAlpha(x.th.accent, .3f));
  c->drawRect(SkRect::MakeLTRB(a, r.top(), std::max(b, a + 2), r.bottom()), p);
  for (size_t i = 0; i < src.peaks.size(); ++i) {
    const float X = r.left() + (float)i * k, h = src.peaks[i] * (r.height() / 2 - 2);
    p.setColor(ui::withAlpha(x.th.ink, X >= a && X <= b ? .95f : .45f));
    c->drawRect(SkRect::MakeLTRB(X, mid - h, X + std::max(k * .7f, .6f), mid + h + .5f), p);
  }
  if (fHot >= 0) {
    p.setColor(x.th.ink);
    c->drawRect(SkRect::MakeXYWH(fHot, r.top(), 1, r.height()), p);
    const std::string t = "Loop from " + clock((fHot - r.left()) / r.width() * src.secs);
    const float w = utf8::width(f, t), X = std::min(fHot + 6, r.right() - w - 8);
    p.setColor(x.th.panel);
    c->drawRect(SkRect::MakeXYWH(X - 3, r.top() + 1, w + 6, 14), p);
    p.setColor(x.th.ink);
    utf8::draw(c, t, X, r.top() + 12, f, p);
  }
}
bool ShapeshiftSong::pointer(const PointerEvent& e, SkPoint p) {
  if (const int n = (int)pads().parts().size(); n && !pads().making()) {
    int hot = -1;
    if (e.kind != PointerEvent::Leave) for (int i = 0; i < n; ++i) if (partRect(i).contains(p.x(), p.y())) hot = i;
    if (hot != fHotPart) fHotPart = hot, invalidate();
    if (hot >= 0 && e.kind == PointerEvent::Down && e.button == 0) { pads().go(hot); sync(); animate(); }
    return hot >= 0 && (e.kind == PointerEvent::Down || e.kind == PointerEvent::Up);
  }
  const auto& src = pads().source();
  const bool on = !pads().making() && !src.peaks.empty() && pads().error().empty() && p.x() >= songLeft() && p.x() < songRight() && bounds().contains(p.x(), p.y()) && e.kind != PointerEvent::Leave;
  if (const float h = on ? p.x() : -1; h != fHot) fHot = h, invalidate();
  if (on && e.kind == PointerEvent::Down && e.button == 0) {
    pads().again((p.x() - songLeft()) / (songRight() - songLeft()) * src.secs);
    sync();
  }
  return on && (e.kind == PointerEvent::Down || e.kind == PointerEvent::Up);
}

// ---------------------------------------------------------------- adapting
ShapeshiftAdapt::ShapeshiftAdapt(Controllers& c) : fC(c) {
  height(60).gap(8);
  ui::View* top = add<ui::View>();
  top->height(26).row().alignItems(1).gap(8);
  ui::View* low = add<ui::View>();  // what it says and asks: the window keeps its width
  low->height(26).row().alignItems(1).gap(8);
  static const char* tips[] = {"Goes on adapting to you in Perform", "How early or late you hit each pad", "Variations you keep come up sooner on free pads", "Offers free pads you repeat as a new shape"};
  for (int i = 0; i < 4; i++) {
    fToggle[i] = top->add<ui::Toggle>(true, [this, i](bool on) {
      auto a = fC.hub().songPads().adapting();
      (i == 0 ? a.on : i == 1 ? a.timing : i == 2 ? a.variants : a.shapes) = on;
      fC.hub().songPads().adapt(a);
      if (Push1* p = fC.hub().push()) p->refresh(), fC.hub().rewake();
    });
    fToggle[i]->tip = tips[i];
    top->add<ui::Label>(SongPads::dialName(4 + i), 2, i ? ui::Label::Lab : ui::Label::Ink)->oneLine();
    top->add<ui::View>()->width(i ? 4 : 14);
  }
  fLead = top->add<ui::Toggle>(false, [this](bool on) {
    fC.hub().songPads().lead(on);
    if (Push1* p = fC.hub().push()) p->refresh(), fC.hub().rewake();
  });
  fLead->tip = "Song keeps its own time. Off: it follows you";
  top->add<ui::Label>("Fortuan Leads", 2, ui::Label::Lab)->oneLine();
  top->add<ui::View>()->width(4);
  fBar = top->add<ui::Toggle>(false, [this](bool on) { fC.hub().songPads().atBar(on); });
  fBar->tip = "Song takes new speed at next bar line, not at once";
  top->add<ui::Label>("Speed at Bar", 2, ui::Label::Lab)->oneLine();
  top->add<ui::View>()->width(4);
  fOffer = low->add<ui::Label>("", 2, ui::Label::Ink);
  fOffer->oneLine().grow(1);
  auto answer = [this](bool yes) { fC.hub().songPads().answer(yes); if (Push1* p = fC.hub().push()) p->refresh(), fC.hub().rewake(); };
  fMap = low->add<ui::Button>("Map", [answer] { answer(true); });
  fNo = low->add<ui::Button>("Dismiss", [answer] { answer(false); });
  fTiming = low->add<ui::Button>("Keep Timing", [this] { fC.window().notify(fC.hub().songPads().keepTiming()); sync(); });
  fTiming->tip = "Moves notes in your song to where you played them";
  auto then = [this](void (SongPads::*f)()) { (fC.hub().songPads().*f)(); if (Push1* p = fC.hub().push()) p->refresh(), fC.hub().rewake(); };
  fUndo = low->add<ui::Button>("Undo", [then] { then(&SongPads::undo); });
  fUndo->tip = "Map before";
  fClear = low->add<ui::Button>("Clear Map", [then] { then(&SongPads::forget); });
  fC.hub().songPads().changed = [this] { sync(); };
  sync();
}
ShapeshiftAdapt::~ShapeshiftAdapt() { fC.hub().songPads().changed = nullptr; }
void ShapeshiftAdapt::sync() {
  const SongPads& s = fC.hub().songPads();
  const auto& a = s.adapting();
  const bool on[] = {a.on, a.timing, a.variants, a.shapes};
  for (int i = 0; i < 4; i++) {
    fToggle[i]->setOn(on[i]);
    if (const float d = a.on || !i ? 1.f : .45f; fToggle[i]->alpha != d) fToggle[i]->alpha = d, fToggle[i]->invalidate();
  }
  fLead->setOn(s.leads());
  fBar->setOn(s.atBar());
  const std::string t = s.askText();
  fOffer->setText(t.empty() ? s.roundText() : t);
  fMap->setText(s.yesText()); fNo->setText(s.noText());
  fMap->setHidden(t.empty()); fNo->setHidden(t.empty());
  fTiming->setHidden(!s.canKeepTiming());
  fUndo->setHidden(!s.canUndo()); fClear->setHidden(!const_cast<SongPads&>(s).ready() || const_cast<SongPads&>(s).deck().learned().links.empty());
}

bool songDropped(Controllers& c, const std::string& path, SkPoint at) {
  if (!smp::isAudioFile(path)) return false;
  for (ui::View* l : c.window().layers())
    if (l->describe() == "Shapeshift window" && l->winRect().contains(at.x(), at.y())) {
      if (!c.hub().songPads().making()) c.hub().songPads().make(path);
      static_cast<ShapeshiftView*>(l)->song()->sync();
      return true;
    }
  return false;
}

ShapeshiftView::ShapeshiftView(Controllers& c) : ui::Box(ui::Box::Panel, 10, true), fC(c) {
  padding(14).gap(8);
  View* top = add<View>();
  top->row().alignItems(1).height(ui::WinTab::kH);
  ui::addWinTab(this, top, kSongPadsName);
  fSong = add<ShapeshiftSong>(c);
  fAdapt = add<ShapeshiftAdapt>(c);
  const SkSize win = c.window().size();
  fScene = add<ShapeshiftScene>(c, std::clamp(std::min((win.width() - 60) / kPushW, (win.height() - 272) / kPushH), 1.1f, 2.4f));
  add<ui::Label>("Push is a trademark of Ableton AG", 1, ui::Label::Mut);
  if (!c.hub().push()) c.hub().practise(true), fPractised = true;
  if (Push1* p = c.hub().push(); p && !p->songOn()) p->showSong(true), fShowed = true;
}
ShapeshiftView::~ShapeshiftView() {
  if (Push1* p = fC.hub().push(); p && fShowed && p->songOn()) p->showSong(false);
  if (fPractised && fC.hub().practising()) fC.hub().practise(false);
}

ShapeshiftView* openShapeshift(Controllers& c) {
  for (ui::View* l : c.window().layers())
    if (l->describe() == "Shapeshift window") { c.window().bringBack(l); return static_cast<ShapeshiftView*>(l); }
  return static_cast<ShapeshiftView*>(c.window().openLayer(std::make_unique<ShapeshiftView>(c), {30, 56}, false, false));
}

}  // namespace fn::ctl
