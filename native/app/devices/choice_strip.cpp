// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: ChoiceStrip (choice_strip.h).
#include "devices/choice_strip.h"
#include "core/ui/flat.h"

#include <algorithm>
#include <cmath>

#include "core/text.h"
#include "core/ui/materials.h"
#include "core/ui/theme.h"
#include "core/ui/widgets.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "modules/skparagraph/include/Paragraph.h"

namespace fn::dev {
using ui::cornered;

namespace {
constexpr float kTitle = 13, kH = 24, kPad = 2;

// 0 none, else which wave to draw
int waveOf(const std::string& v) {
  if (v == "sine" || v == "sin") return 1;
  if (v == "triangle" || v == "tri") return 2;
  if (v == "sawtooth" || v == "saw") return 3;
  if (v == "square" || v == "pulse") return 4;
  return 0;
}

void drawWave(SkCanvas* c, int wave, const SkRect& r, const SkPaint& p) {
  const float x0 = r.left(), w = r.width(), mid = r.centerY(), a = r.height() / 2;
  SkPathBuilder b;
  if (wave == 1) {
    for (int i = 0; i <= 24; ++i) {
      const float t = i / 24.f, y = mid - a * std::sin(t * 6.2831853f);
      if (i) b.lineTo(x0 + w * t, y); else b.moveTo(x0, y);
    }
  } else if (wave == 2) {
    b.moveTo(x0, mid).lineTo(x0 + w * .25f, mid - a).lineTo(x0 + w * .75f, mid + a).lineTo(x0 + w, mid);
  } else if (wave == 3) {
    b.moveTo(x0, mid + a).lineTo(x0 + w * .5f, mid - a).lineTo(x0 + w * .5f, mid + a).lineTo(x0 + w, mid - a).lineTo(x0 + w, mid + a);
  } else {
    b.moveTo(x0, mid + a).lineTo(x0, mid - a).lineTo(x0 + w * .5f, mid - a).lineTo(x0 + w * .5f, mid + a).lineTo(x0 + w, mid + a).lineTo(x0 + w, mid - a);
  }
  c->drawPath(b.detach(), p);
}

// Echo Tape's ways of working: when the echoes come, how loud, and on which side (over the line left, under it right)
bool echoed(const std::vector<std::pair<std::string, std::string>>& o) { return o.size() == 5 && o[0].first == "One" && o[4].first == "Heads"; }
void drawEchoes(SkCanvas* c, int way, SkPoint mid, SkPaint p) {
  const float l = std::round(mid.x()) - 11.5f, y = std::round(mid.y()) + .5f;
  p.setStrokeWidth(2);
  auto bar = [&](float x, float up, float down) { c->drawLine(l + x, y - up, l + x, y + down, p); };
  if (way == 0) for (int i = 0; i < 4; ++i) bar(1.5f + 7 * (float)i, 5 - 1.3f * (float)i, 5 - 1.3f * (float)i);  // one row on both sides
  if (way == 1) { for (int i = 0; i < 3; ++i) bar(1.5f + 7 * (float)i, 6 - 1.3f * (float)i, -1); for (int i = 0; i < 2; ++i) bar(5 + 11 * (float)i, -1, 6 - 1.6f * (float)i); }  // two rows, each with its own time
  if (way == 2) for (int i = 0; i < 4; ++i) i % 2 ? bar(1.5f + 7 * (float)i, -1, 6 - (float)i) : bar(1.5f + 7 * (float)i, 6 - (float)i, -1);  // from side to side
  if (way == 3) { const float x[] = {1.5f, 5.5f, 13.5f, 17.5f, 22}, h[] = {5, 2.5f, 4, 1.5f, 3}; for (int i = 0; i < 5; ++i) bar(x[i], h[i], h[i]); }  // drawn by hand
  if (way == 4) {  // heads over a tape
    p.setStrokeWidth(1);
    c->drawLine(l, y + 4, l + 23, y + 4, p);
    p.setStrokeWidth(1.6f);
    for (int i = 0; i < 8; ++i) bar(1 + 3 * (float)i, 4, 2);
  }
}

// The Limiter's characters: one button with the picture of the sound and its name, which opens the list with a picture
// before every name (Ilja, 28 Dec 2026). Blue blocks are the body, the yellow bars before them the snaps. What comes
// after the five in the list are limiters made by others: no picture, under a heading
constexpr int kPics = 5;
constexpr float kPicW = 126;
bool pictured(const std::vector<std::pair<std::string, std::string>>& o) { return o.size() > kPics && o[1].first == "velvet"; }
void drawCharacter(SkCanvas* c, int i, SkPoint mid) {
  struct Look { float body, snap; };  // how high the two stand, of 14
  static const Look k[kPics] = {{6, 9}, {8.5f, 11}, {6, 9}, {9, 10}, {2.8f, 13}};
  const Look& q = k[i];
  SkPaint f, line;
  f.setAntiAlias(true);
  f.setColor(0xff2f8cc4);  // colour: the picture is dark in every theme
  line = f;
  line.setStyle(SkPaint::kStroke_Style);
  line.setStrokeWidth(1);
  line.setColor(0xff58ade0);  // colour: as above
  const float x0 = mid.x() - 13, base = mid.y() + 7;
  for (int n = 0; n < (i == 1 ? 1 : 2); ++n) {
    const float x = x0 + 14 * (float)n;
    if (i == 1) {  // Velvet: one round body
      SkPathBuilder b;
      b.moveTo(x, base).cubicTo(x + 3, base - q.body * 1.1f, x + 9, base - q.body, x + 13, base - q.body).cubicTo(x + 17, base - q.body, x + 23, base - q.body * 1.1f, x + 26, base).close();
      c->drawPath(b.detach(), f);
    } else if (i == 2) c->drawRect(SkRect::MakeLTRB(x + .5f, base - q.body, x + 11.5f, base - .5f), line);  // Glass: only its outline
    else c->drawRect(SkRect::MakeLTRB(x, base - q.body, x + 12, base), f);
  }
  f.setColor(0xffffe26b);  // colour: as above
  for (int n = 0; n < 2; ++n) c->drawRect(SkRect::MakeXYWH(x0 + 14 * (float)n, base - q.snap, 2, q.snap), f);
}
}  // namespace

bool ChoiceStrip::fits(const std::vector<std::pair<std::string, std::string>>& opts) {
  if (pictured(opts) || echoed(opts)) return true;
  if (opts.size() < 2 || opts.size() > 5) return false;
  bool waves = true;
  size_t chars = 0;
  for (auto& [v, l] : opts) {
    waves = waves && waveOf(v);
    chars += l.size();
    if (l.size() > 9) return waves && opts.size() <= 5;
  }
  return waves || chars <= 26;
}

ChoiceStrip::ChoiceStrip(std::string name, std::vector<std::pair<std::string, std::string>> opts, SkColor color)
    : fName(std::move(name)), fOpts(std::move(opts)), fColor(color) {
  cursor = Cursor::Point;
  fWaves = true;
  for (auto& [v, l] : fOpts) fWaves = fWaves && waveOf(v);
  fEchoes = echoed(fOpts);
  float w = 2 * kPad;
  if (pictured(fOpts)) {
    fPics = true;
    fW.assign(1, kPicW - 2 * kPad);
    width(kPicW).height(kTitle + kH).shrink(0);
    tip = fName;
    return;
  }
  for (auto& [v, l] : fOpts) {
    fW.push_back(fWaves ? 30 : fEchoes ? 34 : std::max(26.f, 6.4f * (float)l.size() + 12));
    w += fW.back();
  }
  width(std::max(w, 6.2f * (float)fName.size())).height(kTitle + kH).shrink(0);
  tip = fName;
}

void ChoiceStrip::setValue(const std::string& v) {
  if (v != fValue) choose(v, false);
}

void ChoiceStrip::choose(const std::string& v, bool byHand) {
  fFrom = -1;
  for (int i = 0; i < (int)fOpts.size(); ++i) if (fOpts[(size_t)i].first == fValue) fFrom = std::min(i, (int)fW.size() - 1);
  fValue = v;
  for (int i = 0; i < (int)fOpts.size(); ++i) if (fOpts[(size_t)i].first == v && std::min(i, (int)fW.size() - 1) == fFrom) fFrom = -1;  // both behind the last tile
  fGo = {};
  fGo.w.jump(1);
  fGo.to = 1;
  if (byHand && fFrom >= 0 && window() && !ui::standing() && ui::LightEngine::power > 0) {
    fGo.w.jump(0);
    fGo.to = 0;
    fGo.aim(1, kFade);
    animate();
  } else {
    fFrom = -1;
  }
  invalidate();
}

// one step of the fade: the block that goes out, the one that lights up and the edges they reach
bool ChoiceStrip::tick(double now) {
  const bool more = fGo.step(now);
  if (!more) fFrom = -1;
  invalidate();
  return more;
}

void ChoiceStrip::bare() {
  fBare = true;
  height(kH);
}

float ChoiceStrip::title() const { return fBare ? 0 : kTitle; }

SkRect ChoiceStrip::cell(int i) const {
  float x = kPad;
  for (int k = 0; k < i; ++k) x += fW[(size_t)k];
  return SkRect::MakeXYWH(x, title() + kPad, fW[(size_t)i], kH - 2 * kPad);
}

void ChoiceStrip::spokenParts(std::vector<ui::SpokenPart>& out) const {
  for (int i = 0; i < (int)fW.size() && i < (int)fOpts.size(); ++i) {
    ui::SpokenPart p{fOpts[(size_t)i].first, {}, cell(i)};
    p.say.role = ui::Role::Button;
    p.say.name = fName + ": " + fOpts[(size_t)i].second;
    p.say.chosen = fOpts[(size_t)i].first == fValue;
    out.push_back(std::move(p));
  }
}

int ChoiceStrip::at(SkPoint p) const {
  if (p.y() < title()) return -1;
  for (int i = 0; i < (int)fW.size(); ++i) if (p.x() >= cell(i).left() && p.x() < cell(i).right()) return i;
  return -1;
}

std::string ChoiceStrip::hintAt(SkPoint p) const {
  const int i = at(p);
  if (fPics) return fName;
  return i < 0 ? fName : fName + ": " + fOpts[(size_t)i].second;
}

void ChoiceStrip::paint(SkCanvas* c, const ui::Ctx& x) {
  if (!fBare) {
    auto t = x.text.paragraph(fName, 10, x.th.lab, 400);
    t->paint(c, 1, -1);
    if (fEchoes) x.text.paragraph(fOpts[(size_t)chosen()].second, 10, x.th.ink, 400, true)->paint(c, 7 + t->getMaxIntrinsicWidth(), -1);
  }
  float w = 2 * kPad;
  for (float v : fW) w += v;
  // one well with a mark under each option, the chosen one tinted in the device's colour (ui::drawChoiceCell)
  const SkColor wellC = x.th.light ? ui::shade(x.th.line, -0.06f) : x.th.display;
  SkPaint f;
  f.setAntiAlias(true);
  f.setColor(wellC);
  c->drawRRect(cornered(SkRect::MakeXYWH(0, title(), w, kH), 2), f);
  const SkColor col = fColor ? fColor : x.th.accent;
  if (fPics) {
    const int now = chosen();
    const SkRect r = cell(0);
    if (hovered()) {
      f.setColor(ui::withAlpha(x.th.ink, 0.07f));
      c->drawRRect(cornered(r, 1.5f), f);
    }
    if (now < kPics) drawCharacter(c, now, {r.left() + 20, r.centerY()});
    auto t = x.text.paragraph(fOpts[(size_t)now].second, 11, x.th.ink, 400, true);
    t->paint(c, r.left() + (now < kPics ? 41 : 9), r.centerY() - t->getHeight() / 2);
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(1.3f);
    p.setStrokeCap(SkPaint::kRound_Cap);
    p.setColor(x.th.lab);
    SkPathBuilder b;
    b.moveTo(r.right() - 14, r.centerY() - 2).lineTo(r.right() - 10, r.centerY() + 2).lineTo(r.right() - 6, r.centerY() - 2);
    c->drawPath(b.detach(), p);
    return;
  }
  // the light of the chosen block. Eight steps on the way over: the light engine keeps each as a small picture and draws it again next time
  const float go = fFrom < 0 ? 1.f : std::round(std::clamp(fGo.at(x.now), 0.f, 1.f) * 8) / 8;
  auto isOn = [&](int i) { return fOpts[(size_t)i].first == fValue; };
  auto lamp = [&](int i) { return isOn(i) ? go : i == fFrom ? 1 - go : 0.f; };
  ui::Lit lit(this, c, x);
  for (int i = 0; i < (int)fW.size() && alpha >= 1; ++i) lit.lamp(cell(i), col, ui::Lit::choice * lamp(i), ui::Lit::kChoiceReach);  // pale: the choice does nothing now, so it does not shine
  lit.ready();
  lit.well(SkRect::MakeXYWH(0, title(), w, kH), ui::flatCorner(2));
  for (int i = 0; i < (int)fW.size(); ++i) {
    const SkRect r = cell(i);
    const bool on = isOn(i), hot = i == fHot && hovered();
    const float k = lamp(i);  // the filled block fades over with its light
    if (k < 1) ui::drawChoiceCell(c, x.th, r, col, false, hot);
    if (k > 0) {
      if (k < 1) c->saveLayerAlphaf(&r, k);
      ui::drawChoiceCell(c, x.th, r, col, true, hot);
      if (k < 1) c->restore();
    }
    const SkColor ink = on || hot ? x.th.ink : x.th.lab;
    if (fWaves || fEchoes) {
      SkPaint p;
      p.setAntiAlias(true);
      p.setStyle(SkPaint::kStroke_Style);
      p.setStrokeWidth(on ? 1.7f : 1.3f);
      p.setStrokeJoin(SkPaint::kRound_Join);
      p.setStrokeCap(SkPaint::kRound_Cap);
      p.setColor(on && !x.th.light ? ui::mix(col, SK_ColorWHITE, 0.45f) : ink);  // on a light ground the chosen one is dark, white would vanish
      if (fEchoes) drawEchoes(c, i, {r.centerX(), r.centerY() - ui::kChoiceLift}, p);
      else drawWave(c, waveOf(fOpts[(size_t)i].first), SkRect::MakeXYWH(r.centerX() - 8, r.centerY() - 5 - ui::kChoiceLift, 16, 9), p);
    } else {
      auto t = x.text.paragraph(fOpts[(size_t)i].second, 10.5f, ink, 400, on);
      t->paint(c, r.centerX() - t->getMaxIntrinsicWidth() / 2, r.centerY() - ui::kChoiceLift - t->getHeight() / 2);
    }
  }
}

bool ChoiceStrip::pointer(const PointerEvent& e, SkPoint p) {
  if (e.kind == PointerEvent::Move) {
    const int i = at(p);
    if (i != fHot) { fHot = i; invalidate(); }
    return false;
  }
  if (e.kind != PointerEvent::Down) return false;
  if (e.button == 1) { if (onMenu) onMenu({e.x, e.y}); return onMenu != nullptr; }
  if (e.button != 0) return false;
  const int i = at(p);
  if (i < 0) return false;
  if (fPics) { openPics(); return true; }
  if (fOpts[(size_t)i].first != fValue) {
    choose(fOpts[(size_t)i].first, true);
    if (onPick) onPick(fValue);
  }
  return true;
}

int ChoiceStrip::chosen() const {
  for (size_t k = 0; k < fOpts.size(); ++k) if (fOpts[k].first == fValue) return (int)k;
  return 0;
}

void ChoiceStrip::openPics() {
  if (!window()) return;
  static const char* const kSays[kPics] = {"Adds nothing", "Smooth, sharp snaps", "Open and pure", "Warm and full", "Dry, with hard snaps"};
  std::vector<ui::MenuItem> items;
  for (int k = 0; k < (int)fOpts.size(); ++k) {
    if (k == kPics) {
      ui::MenuItem h;
      h.label = "By others";
      h.head = true;
      items.push_back(std::move(h));
    }
    ui::MenuItem m{fOpts[(size_t)k].second, [this, v = fOpts[(size_t)k].first] {
      if (v == fValue) return;
      setValue(v);
      if (onPick) onPick(v);
    }};
    m.check = true;
    m.checked = k == chosen();
    if (k < kPics) {
      m.sub = kSays[k];
      m.icon = [k](SkCanvas* c, SkPoint at, SkColor) { drawCharacter(c, k, at); };
    }
    items.push_back(std::move(m));
  }
  const SkRect w = winRect();
  openMenu(*window(), std::move(items), {w.left(), w.top() + title() + kH + 2});
}

bool ChoiceStrip::scroll(const ScrollEvent& e, SkPoint) {
  if (e.dy == 0 || std::abs(e.dx) > std::abs(e.dy)) return false;  // sideways moves the chain
  fAcc += e.dy;
  if (std::abs(fAcc) < (e.precise ? 30.f : 1.f)) return true;
  int i = 0;
  for (int k = 0; k < (int)fOpts.size(); ++k) if (fOpts[(size_t)k].first == fValue) i = k;
  const int to = std::clamp(i + (fAcc > 0 ? -1 : 1), 0, (int)fOpts.size() - 1);
  fAcc = 0;
  if (to != i) {
    choose(fOpts[(size_t)to].first, true);
    if (onPick) onPick(fValue);
  }
  return true;
}

SkPoint ChoiceStrip::placeOf(const std::string& v) const {
  const SkRect w = winRect();
  for (size_t i = 0; i < fOpts.size(); ++i) if (fOpts[i].first == v) { const SkRect r = cell(std::min((int)i, (int)fW.size() - 1)); return {w.left() + r.centerX(), w.top() + r.centerY()}; }
  return w.center();
}

}  // namespace fn::dev
