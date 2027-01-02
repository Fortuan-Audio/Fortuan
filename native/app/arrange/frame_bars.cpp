// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task WLP stream 1): the web app's tab bar, transport bar and Map in the native app (see frame_bars.h).
// Colours and sizes are the page's (8264f85b, measured in the page with Fractals open at 1440 x 900).
#include "keyboard/genie.h"
#include "arrange/analyser.h"
#include "arrange/float_glass.h"
#include "core/live_parts.h"
#include "core/parts_live.h"
#include "arrange/live_row.h"
#include "arrange/clip_dials.h"
#include "arrange/frame_bars.h"
#include "arrange/range_box.h"
#include "arrange/live_icons.h"
#include "arrange/mouse_tools.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <unordered_map>

#include "arrange/arrange.h"
#include "scene.h"
#include "video/film_row.h"
#include "pianoroll/piano_roll.h"
#include "arrange/bar_buttons.h"
#include "arrange/bar_parts.h"
#include "arrange/draw_util.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "include/effects/SkGradientShader.h"
#include "include/utils/SkParsePath.h"
#include "core/ui/glass_windows.h"
#include "core/ui/live_sign.h"
#include "core/ui/materials.h"
#include "core/ui/anim.h"
#include "core/ui/label_text.h"
#include "arrange/loudness.h"
#include "arrange/settings_mark.h"
#include "arrange/song_overview.h"
#include "mixer/mixer.h"
#include "mixer/cables.h"
#include "yoga/Yoga.h"
#include "core/safe_text.h"

namespace fn::ui {

namespace {

// ---------------------------------------------------------------------------------------------- the page's icons
const Icon kSamples{16, {{"M2 8v0M4.4 5.5v5M6.8 3v10M9.2 6v4M11.6 4.5v7M14 7.2v1.6", 1.5f}}};
const Icon kOverlap{16, {{"M3 2.5h5a1.5 1.5 0 0 1 1.5 1.5v4a1.5 1.5 0 0 1-1.5 1.5h-5a1.5 1.5 0 0 1-1.5-1.5v-4a1.5 1.5 0 0 1 1.5-1.5z", 1.2f},
                         {"M8 6.5h5a1.5 1.5 0 0 1 1.5 1.5v4a1.5 1.5 0 0 1-1.5 1.5h-5a1.5 1.5 0 0 1-1.5-1.5v-4a1.5 1.5 0 0 1 1.5-1.5z", 1.2f}}};
const Icon kChevron{10, {{"M2.5 4l2.5 2.5L7.5 4", 1.4f}}};
const Icon kMouseL{10, {{"M5 1h0a4 4 0 0 1 4 4v4a4 4 0 0 1-4 4h0a4 4 0 0 1-4-4V5a4 4 0 0 1 4-4z", 1.1f}, {"M5 1v5H1V5a4 4 0 0 1 4-4z", 0}}};
const Icon kMouseR{10, {{"M5 1h0a4 4 0 0 1 4 4v4a4 4 0 0 1-4 4h0a4 4 0 0 1-4-4V5a4 4 0 0 1 4-4z", 1.1f}, {"M5 1v5h4V5a4 4 0 0 0-4-4z", 0}}};
const Icon kPointer{16, {{"M3.6 1.4l9.2 8-4 .5 2.3 4.5-2 1-2.3-4.6-3.2 2.7z", 0}}};  // Select: a full arrow
const Icon kScissors{16, {{"M5 4.5a1.8 1.8 0 1 1-3.6 0a1.8 1.8 0 1 1 3.6 0zM5 11.5a1.8 1.8 0 1 1-3.6 0a1.8 1.8 0 1 1 3.6 0zM4.6 5.6 14 11M4.6 10.4 14 5", 1.4f}}};
const Icon kWarpTool{16, {{"M2 13V3M14 13V3M5 8h6M7 6l-2 2 2 2M9 6l2 2-2 2", 1.4f}}};
const Icon kPitchTool{16, {{"M2 11c2 0 2-6 4-6s2 6 4 6 2-6 4-6", 1.5f}}};
const Icon kPencilTool{16, {{"M3 13l.8-3.2 7.4-7.4 2.4 2.4-7.4 7.4zM9.8 3.8l2.4 2.4", 1.4f}}};
const Icon kGlueTool{16, {{"M1.5 5h5.5v6H1.5zM9 5h5.5v6H9zM7 8h2", 1.4f}}};
const Icon kEraserTool{16, {{"M2.5 10.5l6.5-6.5 4.5 4.5-4.5 4.5H5zM7.5 13h6", 1.4f}}};
const Icon kMuteTool{16, {{"M2.5 6h3l4-3v10l-4-3h-3zM11.5 6l3.5 4M15 6l-3.5 4", 1.4f}}};
const Icon kFadeTool{16, {{"M1.5 13.5C7.5 13.5 8.5 2.5 14.5 2.5M1.5 13.5h13", 1.4f}}};
const Icon kListenTool{16, {{"M3 10V8a5 5 0 0 1 10 0v2M3 9.5h2v4H3zM11 9.5h2v4h-2z", 1.4f}}};
// Marquee: a dashed box with a plus; nothing of it looks like the arrow
const Icon kMarqueeTool{16, {{"M1.7 4.4V1.7h2.7M6.8 1.7h2.4M11.6 1.7h2.7v2.7M14.3 6.8v2.4M14.3 11.6v2.7h-2.7M9.2 14.3H6.8M4.4 14.3H1.7v-2.7M1.7 9.2V6.8M8 5.2v5.6M5.2 8h5.6", 1.5f}}};
const Icon kLassoTool{16, {{"M4.6 10.6C2.8 9.8 1.7 8.4 1.7 6.8c0-2.7 2.9-4.9 6.4-4.9s6.3 2.2 6.3 4.9-2.8 4.9-6.3 4.9c-.6 0-1.2-.1-1.8-.2", 1.4f}, {"M6.4 11.2a1.5 1.5 0 1 1-3 0a1.5 1.5 0 1 1 3 0zM4.6 12.6c0 1-.6 1.6-1.5 2", 1.3f}}};
const Icon kMenuTool{16, {{"M3 4h10M3 8h10M3 12h10", 1.4f}}};
const Icon kUndo{16, {{"M5.5 4 2.5 7l3 3", 1.7f}, {"M3 7h6.5a3.5 3.5 0 0 1 0 7H8", 1.7f}}};
const Icon kRedo{16, {{"M10.5 4 13.5 7l-3 3", 1.7f}, {"M13 7H6.5a3.5 3.5 0 0 0 0 7H8", 1.7f}}};
const Icon kWeb{16, {{"M14.2 8a6.2 6.2 0 1 1-12.4 0a6.2 6.2 0 1 1 12.4 0z", 1.4f}, {"M1.8 8h12.4M8 1.8c2.2 1.8 3.1 3.9 3.1 6.2s-.9 4.4-3.1 6.2c-2.2-1.8-3.1-3.9-3.1-6.2s.9-4.4 3.1-6.2z", 1.2f}}};
const Icon kHelp{16, {{"M14.2 8a6.2 6.2 0 1 1-12.4 0a6.2 6.2 0 1 1 12.4 0z", 1.5f}, {"M6.1 6.3a1.9 1.9 0 1 1 2.7 1.7c-.5.3-.8.6-.8 1.2v.3M8 11.6v.1", 1.6f}}};
const Icon kPerson{16, {{"M5.3 5.5a2.7 2.7 0 1 0 5.4 0a2.7 2.7 0 1 0 -5.4 0", 1.5f}, {"M3 13.5c.5-2.8 2.4-4 5-4s4.5 1.2 5 4", 1.5f}}};
const Icon kFeedback{16, {{"M3.6 2.4h8.8a1.6 1.6 0 0 1 1.6 1.6v5.4a1.6 1.6 0 0 1-1.6 1.6H8.2L5 13.8V11H3.6A1.6 1.6 0 0 1 2 9.4V4a1.6 1.6 0 0 1 1.6-1.6z", 1.5f}, {"M5.2 5.4h5.6M5.2 8h3.4", 1.4f}}};  // a speech bubble with two lines
// an automation line and an arrow back to it
const Icon kBackAuto{16, {{"M2 13l3.5-4 3 2L14 5", 1.7f}, {"M9.5 2.5H4.5a2 2 0 0 0 0 4H6", 1.5f}, {"M7.8 .8 9.8 2.5 7.8 4.2", 1.5f}}};
const Icon kAuto{16, {{"M2 12l3.5-5 3 3L14 3", 1.7f}}};
const Icon kLocL{16, {{"M3 2h2v12H3zM5 2l8 0-8 6z", 0}}};
const Icon kLocR{16, {{"M11 2h2v12h-2zM11 2H3l8 6z", 0}}};
const Icon kHome{16, {{"M3.5 3v10M12.5 3.5 6 8l6.5 4.5z", 1.6f}}};
const Icon kStop{16, {{"M5 4h6a1 1 0 0 1 1 1v6a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1z", 1.8f}}};
const Icon kPlay{16, {{"M5 3.4v9.2l7.6-4.6z", 1.6f}}};
const Icon kRec{16, {{"M12.6 8a4.6 4.6 0 1 1-9.2 0a4.6 4.6 0 1 1 9.2 0z", 1.8f}}};
const Icon kWindow{16, {{"M3.2 3h9.6a1.5 1.5 0 0 1 1.5 1.5v7a1.5 1.5 0 0 1-1.5 1.5H3.2a1.5 1.5 0 0 1-1.5-1.5v-7A1.5 1.5 0 0 1 3.2 3zM1.7 6.2h12.6", 1.4f}}};  // a window: its outline and the line under its title
const Icon kMetro{16, {{"M6 2.5h4l2.6 11H3.4z", 1.5f}, {"M8 10.5 12 3.5", 1.5f}}};
const Icon kFollow{16, {{"M2.4 2.6h5L4.9 5.8zM4.9 5.8v7.8M8.4 9h5.2M11.2 6.6l2.4 2.4-2.4 2.4", 1.6f}}};  // the playhead and where the view goes
const Icon kScope{24, {{"M5.5 4h13a3 3 0 0 1 3 3v10a3 3 0 0 1-3 3h-13a3 3 0 0 1-3-3V7a3 3 0 0 1 3-3z", 2, 0.55f}, {"M5 16c2 0 2.5-7 5-7s2.5 5 4.5 5 2-3 4.5-3", 2}}};
// the bar's switches as icons (Ilja, 24 Dec 2026)
const Icon kLiveParts{16, {{"M1.8 5.2h3v5.6h-3zM11.2 5.2h3v5.6h-3z", 1.2f}, {"M6.5 5.2h3v5.6h-3z", 0}}};                      // Live: three parts, the middle one plays
const Icon kModeWrite{16, {{"M3 13l.9-3.3 6.9-6.9 2.4 2.4-6.9 6.9z", 1.4f}, {"M9.4 4.2l2.4 2.4", 1.4f}}};  // a pen: it writes all the time
const Icon kModeTouch{16, {{"M9.6 8a1.6 1.6 0 1 1-3.2 0a1.6 1.6 0 1 1 3.2 0z", 0}, {"M4.6 11.6a5 5 0 0 1 0-7.2M11.4 4.4a5 5 0 0 1 0 7.2", 1.4f}}};  // a touch: only while held
const Icon kModeLatch{16, {{"M4.3 7.4h7.4v5.6H4.3z", 1.4f}, {"M5.9 7.4V5.5a2.1 2.1 0 0 1 4.2 0v1.9", 1.4f}}};  // a lock: it keeps the last value

const SkPath& parsed(const char* d) {
  static std::unordered_map<const char*, SkPath> cache;
  auto it = cache.find(d);
  if (it != cache.end()) return it->second;
  SkPath p = SkParsePath::FromSVGString(d).value_or(SkPath());
  return cache.emplace(d, p).first->second;
}

void vgrad(SkPaint& p, const SkRect& r, SkColor a, SkColor b) {
  SkPoint pts[2] = {{0, r.top()}, {0, r.bottom()}};
  SkColor cs[2] = {a, b};
  p.setShader(SkGradientShader::MakeLinear(pts, cs, nullptr, 2, SkTileMode::kClamp));
}

int chroma(SkColor c) {
  const int r = SkColorGetR(c), g = SkColorGetG(c), b = SkColorGetB(c);
  return std::max({r, g, b}) - std::min({r, g, b});
}
void marginTop(View* v, float t) { YGNodeStyleSetMargin(v->node(), YGEdgeTop, t); }

// bars. beats. sixteenths. ticks, the page's locator format ("  1. 1. 1.   0")
std::string barsText(double beat, const song::SigMap* sigs = nullptr) {
  beat = std::max(0.0, beat);
  if (sigs && !sigs->flat()) {  // task RST-A: the bar and the beat of its own time signature
    const song::SigMap::Pos p = sigs->pos(beat);
    const double u = 4.0 / p.sig->d, in = std::max(0.0, p.in), rest = std::fmod(in, u) * 4;
    char t[48];
    std::snprintf(t, sizeof t, "%3d. %d. %d. %3d", p.bar + 1, int(in / u) + 1, int(rest) + 1, int((rest - std::floor(rest)) * 240));
    return t;
  }
  const int bar = int(beat / 4) + 1, bt = int(std::fmod(beat, 4)) + 1;
  const double six = std::fmod(beat, 1) * 4;
  const int s = int(six) + 1, ticks = int((six - std::floor(six)) * 240);
  char t[48];
  std::snprintf(t, sizeof t, "%3d. %d. %d. %3d", bar, bt, s, ticks);
  return t;
}

SkColor kInkLcd = 0xffcfe6ff;
SkColor lcdInk(const Theme& th) { return th.flat ? th.ink : kInkLcd; }  // a read-out's numbers

}  // namespace
// a chip of the Map's toggle rows (the page's .lfwb button: a small box with a tick and a label)
namespace {

constexpr float kTabH = 27;  // the song tabs are as high as the bar
// one song tab (the page's .ptab): the song's name, a dot for unsaved changes, ✕. The strip below does the pointer work.
class SongTab : public View {
 public:
  SongTab() {
    cursor = Cursor::Point;
    row();
    alignItems(1);
    height(kTabH);
    shrink(1);
    minWidth(44);
    scrolls = 4;  // a song's name may be shortened
    YGNodeStyleSetMaxWidth(node(), 220);
    YGNodeStyleSetPadding(node(), YGEdgeLeft, 10);
    YGNodeStyleSetPadding(node(), YGEdgeRight, 24);
    name = add<Label>("", 1, Label::Custom, 400);
    name->colorFn = [this](const Theme& th) { return th.flat ? (on ? th.ink : th.lab) : on ? pageC(SK_ColorWHITE) : pageC(0xffaeb1ba); };
    name->lines(1);
    name->shrink(1);
    state = add<Label>("", 1, Label::Custom, 400);
    state->colorFn = [this](const Theme& th) { return unsaved ? th.warn : th.mut; };
    state->setHidden(true);
    YGNodeStyleSetMargin(state->node(), YGEdgeLeft, 8);
    stand();
  }
  Label* name = nullptr;
  Label* state = nullptr;  // the open song: "Saved" or "Not saved" in words (Ilja's pick SV 1, 31 Dec 2026)
  bool unsaved = false;
  bool on = false, xHover = false;
  // the open song's tab: a cartouche before the name. It turns while the song plays, and its tape is wound as far as the
  // song is; stopped it stands. Always there, so no tab moves when Play is pressed.
  static constexpr float kSignH = 12, kSignL = 10;
  static constexpr float kOnMin = 96;  // the open tab stays wide enough for the sign and a piece of the name
  bool sign = false;
  void setSign(bool s) {
    if (s == sign) return;
    sign = s;
    YGNodeStyleSetPadding(node(), YGEdgeLeft, s ? kSignL + signWidth(Sign::Cartouche, kSignH) + 6 : 10);
    relayout();
  }
  SkRect signBox() const {
    SkRect b = bounds();
    if (!flatLook()) b.fTop += kTop;
    return SkRect::MakeXYWH(kSignL, b.centerY() - kSignH / 2, signWidth(Sign::Cartouche, kSignH), kSignH);
  }
  void drawSignOn(SkCanvas* c, const Theme& th) {
    if (!sign) return;
    const SkRect s = signBox();
    drawSign(c, Sign::Cartouche, {s.left(), s.top()}, kSignH, playing ? th.accent : th.mut, turned, wound);
  }
  bool playing = false;
  double turned = 0;
  float wound = 0;
  // the song in the user's own cloud (cloud/): a small cloud before the ✕. 1 in its place, 2 on its way (an arrow up),
  // 3 waits here (a dot), 4 a newer one waits there (an arrow down)
  int cloud = 0;
  std::string cloudText;
  void setCloud(int v, const std::string& t) {
    cloudText = t;
    if (v == cloud) return;
    const bool other = !v != !cloud;
    cloud = v;
    if (other) room();
    invalidate();
  }
  // a song that is worked on together (together/): two people before the cloud. 1 all sent, 2 changes to send (a dot),
  // 3 something new waits (an arrow down)
  int mates = 0;
  std::string matesText;
  bool matesHot = false;
  void setMates(int v, const std::string& t) {
    matesText = t;
    if (v == mates) return;
    const bool other = !v != !mates;
    mates = v;
    if (other) room();
    invalidate();
  }
  void room() { YGNodeStyleSetPadding(node(), YGEdgeRight, 24.f + (cloud ? 20 : 0) + (mates ? 21 : 0)); relayout(); }
  SkRect matesRect() const {
    const SkRect x = closeRect();
    return mates ? SkRect::MakeXYWH(x.left() - 20 - (cloud ? 20 : 0), x.centerY() - 6, 18, 12) : SkRect::MakeEmpty();
  }
  void drawMates(SkCanvas* c, const Theme& th) {
    if (!mates) return;
    const SkRect r = matesRect();
    const SkColor col = mates == 1 ? th.ok : mates == 2 ? th.warn : th.accent;
    SkPaint f = fillP(matesHot ? mix(th.ink, col, 0.25f) : col);
    f.setAntiAlias(true);
    c->save();
    c->clipRect(r, true);
    for (const float cx : {r.left() + 4.f, r.left() + 10.5f}) {
      c->drawCircle(cx, r.top() + 3.4f, 2.4f, f);
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(cx - 3, r.top() + 7, cx + 3, r.bottom() + 4), 3, 3), f);
    }
    c->restore();
    if (mates == 1) return;
    const float ax = r.right() - 2.2f;
    if (mates == 2) { c->drawCircle(ax, r.top() + 2.6f, 1.8f, f); return; }
    SkPaint m = lineP(f.getColor(), 1.3f);
    m.setAntiAlias(true);
    m.setStrokeCap(SkPaint::kRound_Cap);
    c->drawLine(ax, r.top() + 1, ax, r.bottom() - 1.5f, m);
    c->drawLine(ax, r.bottom() - 1.5f, ax - 2, r.bottom() - 3.7f, m);
    c->drawLine(ax, r.bottom() - 1.5f, ax + 2, r.bottom() - 3.7f, m);
  }
  SkRect cloudRect() const {
    const SkRect x = closeRect();
    return cloud ? SkRect::MakeXYWH(x.left() - 19, x.centerY() - 6, 17, 12) : SkRect::MakeEmpty();
  }
  void drawCloud(SkCanvas* c, const Theme& th) {
    if (!cloud) return;
    const SkRect r = cloudRect();
    const SkColor col = cloud == 1 ? th.ok : cloud == 2 ? th.accent : th.warn;
    SkPath p;
    p.addCircle(r.left() + 4.5f, r.bottom() - 4, 3.6f);
    p.addCircle(r.left() + 8.5f, r.top() + 5, 4.4f);
    p.addCircle(r.right() - 4, r.bottom() - 3.8f, 3.4f);
    p.addRect(SkRect::MakeLTRB(r.left() + 4.5f, r.bottom() - 4, r.right() - 4, r.bottom() - 0.4f));
    SkPaint f = fillP(cloudHot ? mix(th.ink, col, 0.25f) : col);
    f.setAntiAlias(true);
    c->drawPath(p, f);
    if (cloud == 1) return;
    SkPaint m = lineP(inkOn(col), 1.3f);
    m.setAntiAlias(true);
    m.setStrokeCap(SkPaint::kRound_Cap);
    const float cx = r.left() + 8.5f, y0 = r.top() + 3.6f, y1 = r.bottom() - 2.2f, tip = cloud == 2 ? y0 : y1, d = cloud == 2 ? 2.2f : -2.2f;
    if (cloud == 3) { c->drawCircle(cx, r.centerY() + 0.7f, 1.6f, fillP(inkOn(col))); return; }
    c->drawLine(cx, y0, cx, y1, m);
    c->drawLine(cx, tip, cx - 2.2f, tip + d, m);
    c->drawLine(cx, tip, cx + 2.2f, tip + d, m);
  }
  bool cloudHot = false;
  void themeChanged() override {
    stand();
    name->setWeight(on && flatLook() ? 600 : 400);
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    if (x.th.flat) {
      paintFlat(c, x.th);
      drawSignOn(c, x.th);
      drawCloud(c, x.th);
      drawMates(c, x.th);
      cross(c);
      return;
    }
    SkRect b = bounds();
    b.fTop += kTop;
    SkRRect rr;
    SkVector rad[4] = {{7, 7}, {7, 7}, {0, 0}, {0, 0}};
    rr.setRectRadii(b, rad);
    c->drawRRect(rr, fillP(on ? shaded(pageC(ArrRuler::kBarTop)) : lit ? pageC(0xff202226) : pageC(0xff1b1d21)));
    if (on) {
      c->save();
      c->clipRRect(rr, true);
      c->drawRect(SkRect::MakeLTRB(b.left(), b.top(), b.right(), b.top() + 1.25f), fillP(pageC(0xff4c8dff)));
      c->restore();
    }
    drawSignOn(c, x.th);
    drawCloud(c, x.th);
    drawMates(c, x.th);
    cross(c);
  }
  bool lit = false;  // the pointer is over it
  bool hitSelf(SkPoint) const override { return false; }
  SkRect closeRect() const {
    SkRect b = bounds();
    if (!flatLook()) b.fTop += kTop;
    return SkRect::MakeXYWH(b.right() - 21, std::round(b.centerY() - 8), 16, 16);
  }
  std::string describe() const override { return "tab " + name->text(); }

 private:
  static constexpr float kTop = 3;  // room over a tab that has round corners
  void stand() { YGNodeStyleSetPadding(node(), YGEdgeTop, flatLook() ? 0 : kTop); relayout(); }
  // The flat look (docs/native-ui/design-language.md): as high as the bar, square. The song that shows is a piece of the
  // song's own ground let into the bar, between two thin lines; the others stand on the bar with one line after them.
  void paintFlat(SkCanvas* c, const Theme& th) {
    const SkRect b = bounds();
    if (on) c->drawRect(b, fillP(shaded(th.bg)));
    else if (lit) c->drawRect(SkRect::MakeLTRB(b.left(), b.top(), b.right(), b.bottom() - 1), fillP(shaded(th.strip)));
    const SkPaint line = fillP(shaded(th.line));
    if (on) c->drawRect(SkRect::MakeXYWH(b.left(), b.top(), 1, b.height()), line);
    c->drawRect(SkRect::MakeXYWH(b.right() - 1, on ? b.top() : b.top() + 7, 1, on ? b.height() : b.height() - 14), line);
  }
  void cross(SkCanvas* c) {
    SkRect xr = closeRect();
    if (xHover) c->drawRRect(SkRRect::MakeRectXY(xr, ctlCorner(4), ctlCorner(4)), fillP(pageC(SkColorSetARGB(30, 255, 255, 255))));
    SkPaint xp = lineP(xHover ? pageC(0xffdcdee6) : flatLook() ? pageTheme().mut : pageC(0xff8b8e97), 1.2f);
    xp.setAntiAlias(true);
    xp.setStrokeCap(SkPaint::kRound_Cap);
    const float cx = xr.centerX(), cy = xr.centerY();
    c->drawLine(cx - 3, cy - 3, cx + 3, cy + 3, xp);
    c->drawLine(cx + 3, cy - 3, cx - 3, cy + 3, xp);
  }
};

// the row of song tabs: click = that song, ✕ = close, double-click = rename, right-click = menu, drag = another place. The
// tab views stay the same ones while songs come and go, so a click can close or move its own tab.
class TabStrip : public View {
 public:
  explicit TabStrip(ArrangeScreen* s) : fS(s) {
    row();
    themeChanged();
    shrink(1);
    height(kTabH);
    tip = kTip;
    set({{"No song open", false}}, 0);
  }
  void themeChanged() override { gap(flatLook() ? 0 : 2); }  // flat tabs share the line between them
  Label* set(const std::vector<ArrangeScreen::TabInfo>& t, int shown) {
    if (fDrag && (int)t.size() != fN) drop();  // a tab came or went under the hand
    while (fTabs.size() < t.size()) fTabs.push_back(add<SongTab>());
    fN = (int)t.size();
    for (size_t i = 0; i < fTabs.size(); ++i) {
      SongTab* v = fTabs[i];
      v->minWidth(fN <= 2 ? 118 : 44);  // one or two songs keep their names readable; many tabs get small (task CTX)
      v->setHidden((int)i >= fN);
      if ((int)i >= fN) continue;
      v->on = (int)i == shown;
      const bool song = v->on && t[i].name != "No song open";
      if (song) v->minWidth(std::max(fN <= 2 ? 118.f : 44.f, SongTab::kOnMin));
      v->setSign(song);
      v->playing = song && fPlays;
      v->wound = fWound;
      v->turned = fRun.turned();
      v->setCloud(t[i].cloud, t[i].cloudText);
      v->setMates(t[i].mates, t[i].matesText);
      v->name->typed(t[i].name != "Untitled");  // a song's name stays as typed
      v->name->setText((!song && t[i].dirty ? "• " : "") + t[i].name);
      v->unsaved = t[i].dirty;
      v->state->setHidden(!song);
      v->state->setText(t[i].dirty ? "Not saved" : "Saved");
      v->state->refresh();
      v->name->setWeight(v->on && flatLook() ? 600 : 400);
      v->name->refresh();
      v->invalidate();
    }
    relayout();
    return fTabs[std::clamp(shown, 0, (int)fTabs.size() - 1)]->name;
  }
  void unsaved(bool dirty) {  // the open song was changed or saved
    for (SongTab* v : fTabs)
      if (v->on) {
        v->unsaved = dirty;
        v->state->setText(dirty ? "Not saved" : "Saved");
        v->state->refresh();
        v->invalidate();
      }
    relayout();
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    const int i = at(p);
    const bool x = i >= 0 && fTabs[i]->closeRect().contains(p.x() - fTabs[i]->frame().left(), p.y());
    const bool cl = i >= 0 && fTabs[i]->cloudRect().makeOutset(2, 5).contains(p.x() - fTabs[i]->frame().left(), p.y());
    const bool mt = i >= 0 && fTabs[i]->matesRect().makeOutset(1, 5).contains(p.x() - fTabs[i]->frame().left(), p.y());
    hover(i, x, cl, mt);
    auto tell = [&](int tab, ArrangeScreen::TabAct a, int to = -1) {
      const SkRect r = winRect();
      if (fS->onTab) fS->onTab(tab, a, {r.left() + p.x(), r.top() + p.y()}, to);
    };
    if (e.kind == PointerEvent::Down) {
      if (i < 0) return false;
      if (e.button == 1) { tell(i, ArrangeScreen::TabAct::Menu); return true; }
      fDown = i;
      fX = x;
      fX0 = p.x();
      fDrag = false;
      fNear = true;
      if (mt && e.button == 0) { fDown = -1; tell(i, ArrangeScreen::TabAct::Mates); return true; }
      if (cl && e.button == 0) { fDown = -1; tell(i, ArrangeScreen::TabAct::Cloud); return true; }
      if (!x && e.button == 0) tell(i, e.clicks == 2 ? ArrangeScreen::TabAct::Rename : ArrangeScreen::TabAct::Pick);
      return true;
    }
    if (e.kind == PointerEvent::Move && fDown >= 0 && !fX) {
      if (!fDrag && std::fabs(p.x() - fX0) > 6 && fN > 1) {
        fDrag = true;
        fTo = fDown;
        fTabs[fDown]->lifted = true;
        fSlides.assign(fTabs.size(), Glide());
      }
      if (fDrag) dragTo(p);
      return true;
    }
    if (e.kind == PointerEvent::Up) {
      const int d = fDown;
      if (fDrag) { drop(); return true; }
      fDown = -1;
      if (d >= 0 && fX && x && i == d) tell(i, ArrangeScreen::TabAct::Close);
      return true;
    }
    return e.kind == PointerEvent::Move;
  }
  void hoverChanged() override { if (!hovered()) hover(-1, false); }
  // the place a tab in the hand would go to, while the pointer is near the row
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRect g = ghost();
    if (g.isEmpty()) return;
    const SkRRect r = SkRRect::MakeRectXY(g.makeInset(1.5f, 3), ctlCorner(5), ctlCorner(5));
    c->drawRRect(r, fillP(withAlpha(x.th.accent, 0.16f)));
    SkPaint edge = lineP(withAlpha(x.th.accent, 0.8f), 1);
    edge.setAntiAlias(true);
    c->drawRRect(r, edge);
  }
  // the ghost's place in the row, empty while there is none (also for tests)
  SkRect ghost() const {
    if (!fDrag || !fNear) return SkRect::MakeEmpty();
    const SkRect to = slot(fTo), own = slot(fDown);
    const float left = fTo > fDown ? to.right() - own.width() : to.left();
    return SkRect::MakeXYWH(left, own.top(), own.width(), own.height());
  }
  bool tick(double now) override {
    bool more = false;
    for (size_t i = 0; i < fSlides.size() && i < fTabs.size(); ++i) {
      if ((int)i == fDown && fDrag) continue;  // that one is in the hand
      more |= fSlides[i].step(now);
      fTabs[i]->setShift(fSlides[i].at(now));
    }
    if (!more && !fDrag) for (SongTab* v : fTabs) v->lifted = false;
    return more;
  }
  // from the playhead's step, 30 a second at most: no frames of its own. part = how far the song is, 0..1
  void songAt(double part, double now, bool plays) {
    const bool turns = plays && fRun.step(now, true), other = plays != fPlays;
    if (!plays) fRun.rest();
    fPlays = plays;
    fWound = (float)part;
    if (!turns && !other) return;
    for (int i = 0; i < fN; ++i) {
      SongTab* v = fTabs[i];
      if (!v->sign) continue;
      const bool moved = other || v->turned != fRun.turned() || std::fabs(v->wound - fWound) > 0.002f;
      v->playing = plays;
      v->turned = fRun.turned();
      if (moved) { v->wound = fWound; v->invalidate(v->signBox()); }
    }
  }
  double turned() const { return fRun.turned(); }
  SkRect cloudBox(int i) const {
    if (i < 0 || i >= fN || !fTabs[i]->cloud) return SkRect::MakeEmpty();
    const SkRect w = fTabs[i]->winRect();
    return fTabs[i]->cloudRect().makeOffset(w.left(), w.top());
  }
  SkRect matesBox(int i) const {
    if (i < 0 || i >= fN || !fTabs[i]->mates) return SkRect::MakeEmpty();
    const SkRect w = fTabs[i]->winRect();
    return fTabs[i]->matesRect().makeOffset(w.left(), w.top());
  }
  SkRect signBox() const {
    for (int i = 0; i < fN; ++i)
      if (fTabs[i]->sign) { const SkRect w = fTabs[i]->winRect(); return fTabs[i]->signBox().makeOffset(w.left(), w.top()); }
    return SkRect::MakeEmpty();
  }

 private:
  SignRun fRun;
  bool fPlays = false;
  float fWound = 0;
  // where the layout put a tab, without the hand's or a slide's shift
  SkRect slot(int i) const { return fTabs[i]->frame().makeOffset(-fTabs[i]->shift(), 0); }
  // the tab in the hand follows the pointer along the row only; the others make room
  void dragTo(SkPoint p) {
    const SkRect own = slot(fDown);
    const float left = std::clamp(own.left() + (p.x() - fX0), slot(0).left(), std::max(slot(0).left(), slot(fN - 1).right() - own.width()));
    fTabs[fDown]->setShift(left - own.left());
    const bool nearRow = p.y() > -kNearY && p.y() < kTabH + kNearY;
    int to = fDown;
    if (nearRow) {  // its front edge past another's middle: that one's place
      for (int k = fDown + 1; k < fN; ++k) if (left + own.width() > slot(k).centerX()) to = k;
      for (int k = fDown - 1; k >= 0; --k) if (left < slot(k).centerX()) to = k;
    }
    if (nearRow != fNear || to != fTo) invalidate();
    fNear = nearRow;
    if (to != fTo) {
      fTo = to;
      const float room = own.width() + (flatLook() ? 0 : 2);
      for (int k = 0; k < fN; ++k)
        if (k != fDown) fSlides[k].aim(k > fDown && k <= to ? -room : k < fDown && k >= to ? room : 0, kSlide);
      animate();
    }
  }
  // let go: the song takes the ghost's place, and its tab glides there from the hand
  void drop() {
    const int from = fDown, to = fNear ? fTo : fDown;
    const float held = from >= 0 && from < (int)fTabs.size() ? fTabs[from]->frame().left() : 0;
    const float landing = from == to ? 0 : ghost().left();
    const float home = from >= 0 && from < fN ? slot(from).left() : 0;
    fDrag = false;
    fDown = -1;
    invalidate();
    for (SongTab* v : fTabs) { v->setShift(0); v->lifted = false; }
    if (from < 0 || from >= fN || to < 0 || to >= fN) { fSlides.clear(); return; }
    if (to != from) {
      const SkRect r = winRect();
      if (fS->onTab) fS->onTab(from, ArrangeScreen::TabAct::Move, {r.left(), r.top()}, to);
    }
    fSlides.assign(fTabs.size(), Glide());
    const float off = held - (to == from ? home : landing);
    fSlides[to].w.jump(off);
    fSlides[to].to = off;
    fSlides[to].aim(0, kSlide);
    fTabs[to]->setShift(off);
    fTabs[to]->lifted = true;
    animate();
  }
  int at(SkPoint p) const {
    for (int i = 0; i < fN; ++i) if (fTabs[i]->frame().contains(p.x(), std::clamp(p.y(), 1.f, kTabH - 1))) return i;
    return -1;
  }
 private:
  static constexpr const char* kTip = "Click: this song. Double-click: rename. Drag: move the tab. Right-click: save, copy, backups. ✕ closes it; unsaved work is kept";
  void hover(int i, bool x, bool cl = false, bool mt = false) {
    tip = mt ? fTabs[i]->matesText : cl ? fTabs[i]->cloudText : kTip;
    for (int k = 0; k < fN; ++k) {
      const bool l = k == i, xh = l && x;
      if (fTabs[k]->lit != l || fTabs[k]->xHover != xh || fTabs[k]->cloudHot != (l && cl) || fTabs[k]->matesHot != (l && mt)) { fTabs[k]->lit = l; fTabs[k]->xHover = xh; fTabs[k]->cloudHot = l && cl; fTabs[k]->matesHot = l && mt; fTabs[k]->invalidate(); }
    }
  }
  ArrangeScreen* fS;
  std::vector<SongTab*> fTabs;
  int fN = 0, fDown = -1, fTo = 0;
  bool fX = false, fDrag = false, fNear = true;
  float fX0 = 0;
  std::vector<Glide> fSlides;
  static constexpr float kNearY = 40;    // so far above or below the row the tab still has a place to go
  static constexpr double kSlide = 0.14;
};

const Icon& toolIcon(ArrangeScreen::Tool t) {
  using T = ArrangeScreen::Tool;
  switch (t) {
    case T::Scissors: return kScissors;
    case T::Warp: return kWarpTool;
    case T::Pitch: return kPitchTool;
    case T::Pencil: return kPencilTool;
    case T::Glue: return kGlueTool;
    case T::Eraser: return kEraserTool;
    case T::Mute: return kMuteTool;
    case T::Fade: return kFadeTool;
    case T::Marquee: return kMarqueeTool;
    case T::Lasso: return kLassoTool;
    case T::Menu: return kMenuTool;
    case T::Listen: return kListenTool;
    default: return kPointer;
  }
}

std::vector<MenuItem> menuOf(std::initializer_list<std::pair<const char*, std::function<void()>>> l) {
  std::vector<MenuItem> v;
  for (auto& [t, f] : l) { MenuItem m; m.label = t; m.run = f; v.push_back(m); }
  return v;
}

}  // namespace

// ============================================================================================ drawing helpers

const Icon& chevronIcon() { return kChevron; }
void drawToolIcon(SkCanvas* c, ArrangeScreen::Tool t, const SkRect& r, SkColor col) { drawIcon(c, toolIcon(t), r, col); }

void drawMouse(SkCanvas* c, const SkRect& r, int button, SkColor col) {
  static const Icon kPlain{10, {kMouseL.parts[0]}};
  drawIcon(c, button == 0 ? kMouseL : button == 1 ? kMouseR : kPlain, r, col);
  if (button < 2) return;
  const float k = r.width() / 10;
  auto bar = [&](float x, float y, float w, float h) { c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(r.left() + x * k, r.top() + y * k, w * k, h * k), w * k / 2, w * k / 2), fillP(col)); };
  if (button == 2) bar(3.9f, 2.4f, 2.2f, 4.2f);                    // the wheel
  else bar(-1.4f, button % 2 ? 7.6f : 4.2f, 1.7f, 2.9f);           // at its side: the lower one is the back button
}

// An icon is one shape. Its parts are painted solid and the see-through of the ink is put on all of them together, so that
// where two parts lie over each other (an arrow's head on its line) nothing is brighter than the rest (Ilja, 2 Jan 2027).
// Strokes of one width are one path, which Skia fills once: most icons need no layer for it.
namespace {
struct IconPass { SkPath path; float stroke, alpha; };
struct IconPasses { std::vector<IconPart> of; std::vector<IconPass> passes; };
// Kept by what the parts are, not by where the Icon stands: some icons are made on the stack for one picture.
const std::vector<IconPass>& passes(const Icon& ic) {
  static std::unordered_multimap<const char*, IconPasses> cache;  // UI thread only; by the first part's path
  const char* first = ic.parts.empty() ? nullptr : ic.parts[0].d;
  auto same = [](const IconPart& a, const IconPart& b) { return a.d == b.d && a.stroke == b.stroke && a.alpha == b.alpha; };
  for (auto [it, end] = cache.equal_range(first); it != end; ++it)
    if (std::equal(ic.parts.begin(), ic.parts.end(), it->second.of.begin(), it->second.of.end(), same)) return it->second.passes;
  IconPasses made{ic.parts, {}};
  for (const IconPart& part : ic.parts) {
    const SkPath& p = parsed(part.d);
    if (part.stroke > 0 && !made.passes.empty() && made.passes.back().stroke == part.stroke && made.passes.back().alpha == part.alpha) {
      SkPathBuilder b(made.passes.back().path);
      b.addPath(p);
      made.passes.back().path = b.detach();
    } else made.passes.push_back({p, part.stroke, part.alpha});
  }
  return cache.emplace(first, std::move(made))->second.passes;
}
}  // namespace

void drawIcon(SkCanvas* c, const Icon& ic, const SkRect& r, SkColor col) {
  const std::vector<IconPass>& ps = passes(ic);
  const float k = std::min(r.width(), r.height()) / ic.box;
  const bool layer = ps.size() > 1 && SkColorGetA(col) < 255;  // see-through ink over several passes: blend them as one
  const SkRect around = SkRect::MakeXYWH(r.left() - 2 * k, r.top() - 2 * k, (ic.box + 4) * k, (ic.box + 4) * k);
  if (layer) c->saveLayerAlphaf(&around, SkColorGetA(col) / 255.f);
  else c->save();
  c->translate(r.left(), r.top());
  c->scale(k, k);
  for (const IconPass& part : ps) {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(layer ? SkColorSetA(col, 255) : col);
    if (part.alpha < 1) p.setAlphaf(p.getAlphaf() * part.alpha);
    if (part.stroke > 0) {
      p.setStroke(true);
      p.setStrokeWidth(part.stroke);
      p.setStrokeCap(SkPaint::kRound_Cap);
      p.setStrokeJoin(SkPaint::kRound_Join);
    }
    c->drawPath(part.path, p);
  }
  c->restore();
}

void drawLcd(SkCanvas* c, const SkRect& r, float radius) {
  if (flatLook()) {  // sunk is one grey step darker, nothing else
    const float q = ctlCorner(radius);
    c->drawRRect(SkRRect::MakeRectXY(r, q, q), fillP(shaded(pageTheme().display)));
    return;
  }
  SkRRect rr = SkRRect::MakeRectXY(r, radius, radius);
  SkPaint p;
  p.setAntiAlias(true);
  vgrad(p, r, pageC(0xff0c0d12), pageC(0xff08090c));
  c->drawRRect(rr, p);
  // the page's inset shadow at the top and the 1 px light under the bottom edge
  c->save();
  c->clipRRect(rr, true);
  SkPaint sh;
  vgrad(sh, SkRect::MakeLTRB(r.left(), r.top(), r.right(), r.top() + 5), SkColorSetARGB(110, 0, 0, 0), SK_ColorTRANSPARENT);
  c->drawRect(SkRect::MakeLTRB(r.left(), r.top(), r.right(), r.top() + 5), sh);
  c->restore();
  SkPaint edge = lineP(pageC(SkColorSetARGB(9, 255, 255, 255)), 1);
  edge.setAntiAlias(true);
  c->drawRRect(SkRRect::MakeRectXY(r.makeOffset(0, 0.5f), radius, radius), edge);
}

// ============================================================================================ WebButton / WebGroup

bool WebButton::words = false;

WebButton::WebButton(std::string text, const Icon* icon, std::function<void()> onClick) : Button(std::move(text), std::move(onClick)), fIcon(icon) {
  fLabel->setHidden(true);
  outset = 0;
  // the bars' buttons fill their group (20 points in the top bar): Button's own 26-point minimum pushed them out of it,
  // and the top bar cut them off
  YGNodeStyleSetMinHeight(node(), 0);
  YGNodeStyleSetPadding(node(), YGEdgeVertical, 0);
  glows = false;
}

// task WLP / LGT (Ilja 22 Dec): the web app's light engine: a button that is on is a lamp in its own colour and the buttons
// nearby catch its light on the edge facing it. Only where `lit` is set: the bars' buttons are plain (Ilja, 23 Dec).
void WebButton::light(SkCanvas* c, const Ctx& x, bool on, float rad) {
  if (style == Lcd || !lit) return;
  Lit l(this, c, x);
  if (on && enabled()) l.lamp(bounds(), x.th.flat ? flatOn(x.th) : litTop ? withAlpha(mix(litTop, SK_ColorWHITE, 0.8f), 1) : SkColorSetRGB(76, 141, 255));
  l.ready();
  l.edge(bounds(), x.th.flat ? rad : std::max(rad, 4.f));
}

SkColor wordInk(const Ctx& x) { return x.th.flat ? mix(x.th.ink, shaded(x.th.strip), 0.92f) : pageC(0xffd4d5d8); }

SkRect WebButton::flatCell() const {
  SkRect b = bounds().makeOutset(0, 1);
  if (first) b.fLeft -= 1;
  if (outset >= 1 && parent() && frame().right() > parent()->bounds().right() - 1.5f) b.fRight += 1;  // where that point is redrawn too
  return b;
}

// The face of a bar's button in the flat look. At rest it is its group's control grey, on a bar or in a sunk row nothing; one
// grey lighter under the pointer; one solid colour while it is on.
void WebButton::flatPaint(SkCanvas* c, const Theme& th, bool on) {
  SkRect b = bounds();
  if (style == Lcd) { drawLcd(c, b, 6); return; }
  const bool hot = hovered() && enabled(), down = fPressed && hovered(), alone = style == Plain && ground == Own;
  if (partOn && partOn()) {  // the part's blue stands behind: only the pointer shows here
    if (hot || down) c->drawRRect(SkRRect::MakeRectXY(b, ctlCorner(4), ctlCorner(4)), fillP(SkColorSetA(th.light ? SK_ColorBLACK : SK_ColorWHITE, down ? 40 : 18)));
    return;
  }
  if (captioned) {
    if (on || hot || down) openFace(c, th, b.makeOutset(1, 1), on, hot, down);
    return;
  }
  if (signLit) on = false;
  if (style == Seg && ground == Own) b = flatCell();
  const SkColor rest = shaded(ground == Well ? th.well : th.strip);
  SkColor face = on ? flatOn(th) : ground == Ghost ? rest : hot || down ? mix(rest, th.light ? SK_ColorBLACK : SK_ColorWHITE, 0.94f) : rest;
  if (down) face = mix(face, SK_ColorBLACK, 0.86f);
  if (on || hot || down || alone) c->drawRRect(SkRRect::MakeRectXY(b, ctlCorner(4), ctlCorner(4)), fillP(face));
  if (style == Seg && !first && ground == Own) c->drawRect(SkRect::MakeXYWH(b.left(), b.top(), 1, b.height()), fillP(shaded(th.panel)));
}

// the five at the right end: their gray, a little lighter under the pointer; open: all of it blue, with a blue edge
void openFace(SkCanvas* c, const Theme& th, const SkRect& b, bool on, bool hot, bool down) {
  const SkColor rest = th.flat ? shaded(th.strip) : pageC(0xff30313a);
  SkColor face = on ? mix(th.accent, rest, 0.42f) : rest;
  if (hot || down) face = mix(face, th.light ? SK_ColorBLACK : SK_ColorWHITE, 0.94f);
  if (down) face = mix(face, SK_ColorBLACK, 0.86f);
  const float r = ctlCorner(4);
  SkPaint p = fillP(face);
  p.setAntiAlias(true);
  c->drawRRect(SkRRect::MakeRectXY(b, r, r), p);
  if (!on) return;
  SkPaint e = lineP(th.accent, 1);
  e.setAntiAlias(true);
  c->drawRRect(SkRRect::MakeRectXY(b.makeInset(0.5f, 0.5f), std::max(0.f, r - 0.5f), std::max(0.f, r - 0.5f)), e);
}

SkColor WebButton::flatOn(const Theme& th) const {
  const SkColor own = SkColorSetA(litColor(th, litTop), 255);
  return tinted ? mix(own, shaded(th.strip), 0.24f) : own;
}

void WebButton::drawFlat(SkCanvas* c, const Ctx& x, bool on) {
  flatPaint(c, x.th, on);
  light(c, x, on, ctlCorner(4));
  content(c, x, on);
}

void WebButton::picture(SkCanvas* c, const Ctx&, const SkRect& r, SkColor ink) const {
  if (fIcon) drawIcon(c, *fIcon, r, ink);
}

void WebButton::paint(SkCanvas* c, const Ctx& x) {
  SkRect b = bounds();
  if (style == Lcd && x.th.screen) {  // a read-out is a dark screen in a light theme too
    const ScreenColours dark;
    return paint(c, Ctx{*x.th.screen, x.text, x.now});
  }
  const bool on = onFn ? onFn() : fOn;
  if (x.th.flat) return drawFlat(c, x, on);
  const bool hot = hovered() && enabled(), down = fPressed && hovered();
  const float rad = style == Lcd ? 9 : style == Plain ? 4 : 0;
  if (style == Lcd) {
    drawLcd(c, b, 6);
  } else if (style == Plain) {
    flatFace(c, x.th, b, {false, hot, down, false, false, 0, rad});
  } else if (!first) {
    c->drawRect(SkRect::MakeXYWH(0, 1, 1, b.height() - 2), fillP(pageC(SkColorSetARGB(13, 255, 255, 255))));  // the page's inset hairline
  }
  if (on && litTop) {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(litBot ? mix(litTop, litBot, 0.5f) : litTop);
    c->drawRRect(SkRRect::MakeRectXY(b.makeInset(style == Seg ? 0.5f : 0, style == Seg ? 0.5f : 0), std::max(rad, 4.f), std::max(rad, 4.f)), p);
  } else if (on && style != Lcd) {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(pageC(SkColorSetARGB(56, 76, 141, 255)));
    c->drawRRect(SkRRect::MakeRectXY(b.makeInset(0.5f, 0.5f), std::max(rad, 4.f), std::max(rad, 4.f)), p);
  }
  if ((hot || down) && style == Seg) c->drawRRect(SkRRect::MakeRectXY(b.makeInset(0.5f, 0.5f), 4, 4), fillP(pageC(SkColorSetARGB(down ? 28 : 16, 255, 255, 255))));
  light(c, x, on, rad);
  content(c, x, on);
}

void AccountButton::picture(SkCanvas* c, const Ctx& x, const SkRect& r, SkColor ink) const {
  if (initial.empty()) return WebButton::picture(c, x, r, ink);
  const float rad = r.height() / 2 + 1;
  c->drawCircle(r.centerX(), r.centerY(), rad, fillP(ink));
  const SkFont f = x.text.inter(600, rad * 1.15f);
  utf8::draw(c, initial, r.centerX() - utf8::width(f, initial) / 2, r.centerY() + rad * 0.41f, f, fillP(x.th.strip));
}

// its icon and words
void WebButton::content(SkCanvas* c, const Ctx& x, bool on) {
  const SkRect b = bounds();
  const bool flat = x.th.flat, solid = flat && on && style != Lcd && !signLit, art = fIcon || pictured;
  const SkColor onCol = solid ? (signOn ? signOn : inkOn(flatOn(x.th))) : onInk && SkColorGetA(litTop) == 255 ? onInk : pageC(onInk);  // an ink on its own lamp stays
  // flat: writing on a bar is the label grey and comes up to the text's own under the pointer; a colour of its own stays
  const bool lights = flat && on && signLit && !captioned, quiet = flat && (!on || captioned) && chroma(ink) < 40;
  const SkColor quietInk = hovered() || ground == Own ? x.th.ink : x.th.lab;
  SkColor ic = calmC(lights ? x.th.accent : on && (onInk || solid) ? onCol : quiet ? quietInk : pageC(ink));
  if (!enabled()) ic = withAlpha(ic, 0.4f);
  if (stacked && art) {
    if (extra) extra(c, x, b);
    const float cx = b.centerX();
    if (!worded()) {
      if (!drawWorn(c, worn, SkRect::MakeXYWH(cx - 14, b.centerY() - 9, 28, 18), ic)) picture(c, x, SkRect::MakeXYWH(cx - signTall / 2, b.centerY() - signTall / 2, signTall, signTall), ic);
      return;
    }
    const float base = wordLine(b), room = base - kWordCap - 2 - (b.centerY() - 13);  // the picture's height over the word
    if (!drawWorn(c, worn, SkRect::MakeXYWH(cx - 13, b.centerY() - 13, 26, room), ic)) picture(c, x, SkRect::MakeXYWH(std::round(cx - room / 2), b.centerY() - 13, room, room), ic);
    if (const std::string& name = fLabel->text(); !name.empty()) {
      const SkFont tf = x.text.inter(600, kWordSize);
      SkColor tc = captioned ? wordInk(x) : on && (onInk || solid) ? onCol : flat ? x.th.lab : calmC(pageC(tinyInk));
      if (!enabled()) tc = withAlpha(tc, 0.4f);
      utf8::draw(c, name, std::round(cx - utf8::width(tf, name) / 2), base, tf, fillP(tc));
    }
    return;
  }
  std::string t = showText ? fLabel->text() : std::string();
  const SkFont f = x.text.inter(flat && !solid ? 400 : textWeight, textSize);
  float tw = t.empty() ? 0 : utf8::width(f, t);
  const float is = art ? 15.f : 0, gap = art && !t.empty() ? 5.f : 0, cw = chevron ? 13.f : 0;
  float total = is + gap + tw + cw;
  float x0 = std::round(b.centerX() - total / 2);
  if (extra) extra(c, x, b);
  if (art) {
    if (!drawWorn(c, worn, SkRect::MakeXYWH(x0 - 4.5f, b.centerY() - 8, 24, 16), ic)) picture(c, x, SkRect::MakeXYWH(x0, b.centerY() - 7.5f, 15, 15), ic);
    x0 += is + gap;
  }
  if (!t.empty()) {
    SkColor tc = art && !flat ? calmC(pageC(textInk)) : ic;
    if (!enabled()) tc = withAlpha(tc, 0.4f);
    utf8::draw(c, t, x0, b.centerY() + textSize * 0.36f, f, fillP(tc));
    x0 += tw;
  }
  if (chevron) drawIcon(c, kChevron, SkRect::MakeXYWH(x0 + 1, b.centerY() - 6, 12, 12), ic);
}

void WebGroup::paint(SkCanvas* c, const Ctx& x) {
  if (bare && !(x.th.flat && ground == WebButton::Well)) return;
  SkRect b = face();
  SkPaint p;
  p.setAntiAlias(true);
  if (x.th.flat) {
    if (ground == WebButton::Ghost) return;
    const float q = ctlCorner(4);
    p.setColor(shaded(ground == WebButton::Well ? x.th.well : x.th.strip));
    c->drawRRect(SkRRect::MakeRectXY(b, q, q), p);
    return;
  }
  if (fTop) {  // flat on the grey bar, as Logic Pro's own buttons over its ruler (Ilja, 23 Dec 2026)
    p.setColor(pageC(0xff363940));
    c->drawRRect(SkRRect::MakeRectXY(b, 5, 5), p);
    return;
  }
  const float r = 4;
  p.setColor(pageC(0xff30313a));  // solid, also on the glass bar (Ilja, 23 Dec 2026: no button or read-out is see-through)
  c->drawRRect(SkRRect::MakeRectXY(b, r, r), p);
  SkPaint hi = lineP(pageC(SkColorSetARGB(18, 255, 255, 255)), 1);
  hi.setAntiAlias(true);
  c->drawLine(b.left() + r, b.top() + 0.5f, b.right() - r, b.top() + 0.5f, hi);
  SkPaint e = lineP(SkColorSetARGB(120, 0, 0, 0), 1);
  e.setAntiAlias(true);
  c->drawRRect(SkRRect::MakeRectXY(b.makeInset(0.5f, 0.5f), r, r), e);
}

// ============================================================================================ read-outs

void LocatorLcd::speak(Spoken& s) const {
  s.role = Role::Text;
  if (const song::Song* q = fS->song()) s.value = "bar " + q->sigs.barBeat(beat());
}
double LocatorLcd::beat() const {
  song::Song* S = fS->song();
  if (!S) return 0;
  bool lOn = false; double lA = S->loopA, lB = S->loopB;
  fS->loopNow(lOn, lA, lB);  // task WLP5c: the in-clip note editor's clip loop shows here too
  const bool range = lB > lA;
  return fEnd ? (range ? lB : S->endBeat) : (range ? lA : 0);
}

// the part of the song the loop starts or ends in (an end on a border belongs to the part before it)
const song::Section* LocatorLcd::part() const {
  song::Song* S = fS->song();
  if (!S) return nullptr;
  const double b = beat() + (fEnd ? -1e-3 : 1e-3);
  for (auto& x : S->sections) if (b >= x.start && b < x.start + x.len) return &x;
  return nullptr;
}

int LocatorLcd::look = LocatorLcd::Dot;

// A quiet read-out (Ilja, 23 Dec): the box stays the dark screen of the other read-outs. The part of the song shows as its
// name in grey with one small mark in its colour; nothing else takes the colour.
void LocatorLcd::paint(SkCanvas* c, const Ctx& x) {
  if (fBoth) return paintBoth(c, x);
  if (x.th.flat) { paintFlat(c, x); return; }
  SkRect b = bounds();
  drawLcd(c, b);
  song::Song* S = fS->song();
  const song::Section* sec = part();
  const bool named = S && !S->sections.empty();  // a song with parts: one form everywhere, so a drag past the last part moves nothing
  const bool live = loopSpan(fS, 0, 1).on;
  const SkColor grey = pageC(0xff7c8190);
  float left = 7, right = b.right() - 8;
  if (sec && look == Line) {  // a short line in its colour at the outer end
    const float lx = fEnd ? b.right() - 7 : 5;
    SkPaint lp = fillP(sec->color);
    lp.setAntiAlias(true);
    c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(lx, b.centerY() - 7, 2, 14), 1, 1), lp);
    if (fEnd) right -= 5; else left += 5;
  }
  drawIcon(c, fEnd ? kLocR : kLocL, SkRect::MakeXYWH(left, b.centerY() - 6, 12, 12), sec && look == Flag ? sec->color : withAlpha(grey, live ? 1.f : 0.7f));
  const float textX = left + 18;
  std::string t = barsText(beat(), S ? &S->sigs : nullptr);
  // the text typeface, every digit in a cell of one width (Ilja, 24 Dec 2026: a normal typeface on all the read-outs)
  const float size = named ? 10.5f : 11.5f;
  SkFont f = x.text.inter(600, size);
  float w = utf8::digitsWidth(f, t);
  if (const float room = right - textX; w > room) {  // the small form in a narrow window
    f.setSize(size * room / w);
    w = room;
  }
  utf8::drawDigits(c, t, right - w, named ? b.bottom() - 4.5f : b.centerY() + 4.3f, f, fillP(withAlpha(pageC(kInkLcd), live ? 1.f : 0.8f)));
  if (!sec) return;
  float nx = textX;
  if (look == Dot) {  // one small dot in its colour before the name
    SkPaint dp = fillP(sec->color);
    dp.setAntiAlias(true);
    c->drawCircle(nx + 2.5f, b.top() + 7.5f, 2.5f, dp);
    nx += 9;
  }
  std::string n = sec->name;
  const SkFont nf = x.text.inter(600, 9.5f);
  const float room = right - nx;
  if (utf8::width(nf, n) > room) {
    while (!n.empty() && utf8::width(nf, n + "\u2026") > room) utf8::pop(n);
    n += "\u2026";
  }
  utf8::draw(c, n, nx, b.top() + 11, nf, fillP(pageC(0xffa3aab8)));
}

// The flat look (Ilja's picks of 24 and 28 Dec 2026): no box and no lines. The part of the song stands in its own colour over the
// number, as the loop's ends keep "the colors of the loop group that they're in".
void LocatorLcd::paintFlat(SkCanvas* c, const Ctx& x) {
  const SkRect b = bounds();
  const Theme& th = x.th;
  const song::Song* S = fS->song();
  const song::Section* sec = part();
  const bool live = loopSpan(fS, 0, 1).on;
  if (hovered()) c->drawRRect(SkRRect::MakeRectXY(b, ctlCorner(4), ctlCorner(4)), fillP(shaded(th.strip)));
  c->translate(0, 2);
  const float left = 4, right = b.right() - 3;
  float nx = left;
  // the sign of a start or an end stands beside the part's name, so two ends in the same part are never alike
  if (sec) { drawIcon(c, fEnd ? kLocR : kLocL, SkRect::MakeXYWH(nx - 1, 3, 10, 10), sec->color); nx += 12; }
  std::string n = sec ? sec->name : fEnd ? "Loop end" : "Loop start";
  const SkFont nf = x.text.inter(400, 10);
  if (const float room = right - nx; utf8::width(nf, n) > room) {
    while (!n.empty() && utf8::width(nf, n + "\u2026") > room) utf8::pop(n);
    n += "\u2026";
  }
  utf8::draw(c, n, nx, 11.5f, nf, fillP(sec ? sec->color : th.mut));
  std::string t = barsText(beat(), S ? &S->sigs : nullptr);
  t.erase(0, t.find_first_not_of(' '));  // it begins under its name
  SkFont f = x.text.inter(400, 11.5f);
  if (const float w = utf8::digitsWidth(f, t), room = right - left; w > room) f.setSize(11.5f * room / w);
  utf8::drawDigits(c, t, left, 24.5f, f, fillP(live ? th.ink : th.lab));
}

bool LocatorLcd::pointer(const PointerEvent& e, SkPoint p) {
  song::Song* S = fS->song();
  if (!S) return false;
  if (e.button == 1) {
    if (e.kind == PointerEvent::Up && onMenu && bounds().contains(p.x(), p.y())) onMenu({winRect().left() + p.x(), winRect().top() + p.y()});
    return true;
  }
  if (fBoth) return pointerBoth(e, p);
  if (e.kind == PointerEvent::Down) {
    fY0 = p.y();
    const LoopSpan L = loopSpan(fS, 0, 1);
    fB0 = fEnd ? (L.has ? L.b : S->sigs.barEnd(S->endBeat)) : (L.has ? L.a : 0);
    return true;
  }
  if (e.kind == PointerEvent::Move && window() && window()->captured() == this) {
    const double bars = std::round((fY0 - p.y()) / 6);
    const LoopSpan now = loopSpan(fS, 0, 1);
    double a = now.has ? now.a : 0, z = now.has ? now.b : S->sigs.barEnd(S->endBeat);
    const double L = S->sigs.at(fB0).barLen();  // a bar a step, at least one bar long
    if (fEnd) z = std::max(a + S->sigs.at(a).barLen(), fB0 + bars * L); else a = std::clamp(fB0 + bars * L, 0.0, std::max(0.0, z - L));
    if (!now.has || a != now.a || z != now.b) {
      fS->setLoopNow(now.on, a, z);
      invalidate();
    }
    return true;
  }
  if (e.kind == PointerEvent::Up) { fS->loopDone(); return true; }
  return false;
}

// The ruler glides to the tempo (Ilja, 23 Dec 2026: "the ticks should fluently move"): a click on − or +, a held key, a
// drag or a typed number only set where it goes; each display frame it covers a part of what is left, so quick presses
// run into one another instead of jumping. Only the box itself is painted, and no frame is asked for once it has arrived.
// At rest the number stands alone and large (Ilja, 23 Dec 2026, pick BP5): −, + and the ruler come in under the pointer and
// while the tempo is changed by hand, and the number gets smaller to make room for them.
bool TempoLcd::tick(double now) {
  const bool fade = fOpen.step(now);
  fNow = now;
  const double v = value();
  bool glide = false;
  if (fShown >= 0) {
    const double dt = fTickAt < 0 ? 1 / 60.0 : std::clamp(now - fTickAt, 1 / 240.0, 1 / 20.0);
    fTickAt = now;
    fShown += (v - fShown) * (1 - std::exp(-dt * 16));
    if (std::fabs(v - fShown) < 0.02) { fShown = -1; fTickAt = -1; fDrawn = v; }  // arrived: the next picture is the tempo itself
    glide = fShown >= 0;
  }
  invalidate();
  return fade || glide;
}

void TempoLcd::paint(SkCanvas* c, const Ctx& x) {
  if (editing()) { fShown = -1; NumberField::paint(c, x); return; }
  SkRect b = bounds();
  if (!boxed) drawLcd(c, b);
  const double v = value();
  const bool held = window() && window()->captured() == this;
  const bool want = hovered() || held || fShown >= 0;
  if (fOpen.aim(want ? 1.f : 0.f, want ? 0.16 : 0.26)) animate();
  const float open = [](float k) { k = std::clamp(k, 0.f, 1.f); return k * k * (3 - 2 * k); }(fOpen.at(std::max(fNow, x.now)));
  if (fDrawn >= 0 && fShown < 0 && std::fabs(v - fDrawn) > 0.02) {
    if (want) { fShown = fDrawn; fTickAt = -1; animate(); }  // the tempo moved: glide from where the ruler stood
  }
  const double at = fShown < 0 ? v : fShown;
  fDrawn = at;
  // Every digit has a place that does not depend on the tempo: room for three whole digits (99.500 leaves the first one
  // empty), the point, three smaller and fainter decimals, then BPM. The group stands in the middle of the box.
  char t[32];
  std::snprintf(t, sizeof t, "%.*f", kDecimals, v);
  const std::string_view all = t, whole = all.substr(0, all.find('.')), dec = all.substr(whole.size());
  const bool flat = x.th.flat;
  const SkColor quiet = flat ? x.th.mut : pageC(0xff8fa3bd), ink = lcdInk(x.th);
  const float size = 13 - 1.5f * open;
  const SkFont f = x.text.inter(flat ? 600 : 700, size), d = x.text.inter(flat ? 500 : 600, size * 0.77f);
  const SkFont u = x.text.inter(flat ? 400 : 600, flat ? 7.5f - open : 6.5f);
  const float cell = utf8::digitCell(f), room = cell * 3, dw = utf8::digitsWidth(d, dec), uw = utf8::width(u, "BPM");
  const float x0 = b.centerX() - (room + dw + 2.5f + uw) / 2, base = b.centerY() + 4.6f - (fLights ? 3 + open : 4 * open);
  fPointX = x0 + room;
  utf8::drawDigits(c, whole, fPointX - cell * whole.size(), base, f, fillP(ink));
  const bool fine = fHeld ? fHeld == Decimals : hovered() && fOver == Decimals;  // clearer while the pointer is on them or turns them
  utf8::drawDigits(c, dec, fPointX, base, d, fillP(withAlpha(ink, fine ? 0.95f : 0.6f)));
  utf8::draw(c, "BPM", fPointX + dw + 2.5f, base, u, fillP(flat ? quiet : withAlpha(quiet, 0.8f)));
  if (fLights && open < 0.99f) paintLights(c, x, 1 - open);
  if (open <= 0.01f) return;
  // the ruler under the number (Ilja's pick T3, 22 Dec 2026): one tick a BPM, a taller one every five; it scrolls as
  // the tempo changes and the mark in the middle is the tempo. It reaches from the − to the + and fades only in its last
  // points. It stands still while the tempo does: no frames.
  {
    const float l = b.left() + kStepW - 2, r = b.right() - kStepW + 2, cx = b.centerX(), by = b.bottom() - 4.5f;
    c->save();
    c->clipRect(SkRect::MakeLTRB(l, by - 5, r, by + 0.5f));
    const int k0 = (int)std::floor(at - (cx - l) / 5) - 1, k1 = (int)std::ceil(at + (r - cx) / 5) + 1;
    for (int k = std::max(k0, 20); k <= std::min(k1, 999); ++k) {
      const float px = cx + float(k - at) * 5, edge = std::clamp(std::min(px - l, r - px) / 4, 0.f, 1.f);
      const bool tall = k % 5 == 0;
      SkPaint tp = fillP(withAlpha(quiet, (tall ? 1.f : 0.7f) * edge * open));
      tp.setAntiAlias(true);  // between two pixels while it glides
      c->drawRect(SkRect::MakeLTRB(px - 0.5f, by - (tall ? 4.5f : 2.5f), px + 0.5f, by), tp);
    }
    c->restore();
    c->drawRect(SkRect::MakeLTRB(cx - 0.75f, by - 5, cx + 0.75f, by + 0.5f), fillP(withAlpha(x.th.accent, open)));
  }
  // − and +
  for (int k = -1; k <= 1; k += 2) {
    const float cx = k < 0 ? b.left() + kStepW / 2 + 1 : b.right() - kStepW / 2 - 1, cy = b.centerY();
    if (hot == k) c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(cx - 6.5f, cy - 7, cx + 6.5f, cy + 7), ctlCorner(3), ctlCorner(3)), fillP(pageC(SkColorSetARGB(30, 255, 255, 255))));
    SkPaint pn = lineP(withAlpha(hot == k ? pageC(0xffe6f1ff) : quiet, open), 1.4f);
    pn.setAntiAlias(true);
    pn.setStrokeCap(SkPaint::kRound_Cap);
    c->drawLine(cx - 3.5f, cy, cx + 3.5f, cy, pn);
    if (k > 0) c->drawLine(cx, cy - 3.5f, cx, cy + 3.5f, pn);
  }
}

namespace {
// the BAR box: takes the click; everything else goes on to the clock
class BarBox : public View {
 public:
  explicit BarBox(ArrClock* c) : fC(c) { width(ArrClock::kW); height(ArrClock::kTall); tip = "Position: bars, beats, sixteenths, ticks. Click: go to a bar. Right-click: how the time is shown"; }
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (e.kind != PointerEvent::Down || e.button != 0) return false;
    if (fC->onBar) fC->onBar();
    return true;
  }
  std::string describe() const override { return "BAR box"; }
  void speak(Spoken& s) const override { s.role = Role::Button; s.name = "Position"; s.value = fC->barText(); }

 private:
  ArrClock* fC;
};

}  // namespace

ArrClock::ArrClock() { screen = true; width(kW); height(kTall); outset = 0; card = 9; fBarBox = add<BarBox>(this); }

bool TempoLcd::pointer(const PointerEvent& e, SkPoint p) {
  if (e.button == 1 && onMenu && !editing()) {
    if (e.kind == PointerEvent::Up && bounds().contains(p.x(), p.y())) onMenu({winRect().left() + p.x(), winRect().top() + p.y()});
    return true;
  }
  const int zone = editing() ? 0 : p.x() < kStepW + 2 ? -1 : p.x() > bounds().width() - kStepW - 2 ? 1 : 0;
  if (fHeld && e.kind != PointerEvent::Up && !dragging()) {  // the press ended without its release reaching this box
    fHeld = None;
    if (onDrop) onDrop();
  }
  if (e.kind == PointerEvent::Move && fHeld) {  // one step every two points
    const double by = (fHeld == Whole ? 1 : 0.01) * ((e.mods & kShift) ? 0.1 : 1);
    if (by != fBy) { fFrom = value(); fFromY = p.y(); fBy = by; }  // Shift during the drag: it goes on from here
    const double n = std::round((fFromY - p.y()) / 2), k = std::pow(10, kDecimals);
    setValue(std::round((fFrom + n * by) * k) / k, true);
    return true;
  }
  if (e.kind == PointerEvent::Move || e.kind == PointerEvent::Leave) {
    const int h = e.kind == PointerEvent::Leave ? 0 : zone;
    const Part o = e.kind == PointerEvent::Leave || zone || editing() ? None : p.x() < fPointX ? Whole : Decimals;
    if (h != hot || o != fOver) { hot = h; fOver = o; invalidate(); }
    if (zone == 0 || e.kind == PointerEvent::Leave) return NumberField::pointer(e, p);
    return true;
  }
  if (e.kind == PointerEvent::Up && fHeld) {
    fHeld = None;
    invalidate();
    if (onDrop) onDrop();
    if (value() == fFrom && std::fabs(p.y() - fFromY) < 2) NumberField::key({true, false, Key::Enter, 0});  // a click: type
    return true;
  }
  if (zone != 0 && e.button == 0) {  // − and + go to the next whole BPM
    if (e.kind == PointerEvent::Down) setValue(std::clamp(zone > 0 ? std::floor(value() + 1e-6) + 1 : std::ceil(value() - 1e-6) - 1, 20.0, 999.0), true);
    return true;
  }
  if (e.kind == PointerEvent::Down && e.button == 0 && e.clicks < 2 && !editing()) {
    fHeld = p.x() < fPointX ? Whole : Decimals;
    fFrom = value();
    fFromY = p.y();
    fBy = (fHeld == Whole ? 1 : 0.01) * ((e.mods & kShift) ? 0.1 : 1);
    invalidate();
    if (onGrab) onGrab();
    return true;
  }
  return NumberField::pointer(e, p);
}

bool TempoLcd::dragging() const { return fHeld != None && window() && window()->captured() == this; }

std::string TempoLcd::hintAt(SkPoint p) const {
  if (editing() || p.x() < kStepW + 2 || p.x() > bounds().width() - kStepW - 2) return NumberField::hintAt(p);
  return tip + " · " + (p.x() < fPointX ? "Drag: whole BPM" : "Drag: hundredths of a BPM") + " · Shift: ten times finer · Double-click: type";
}

std::string clockText(double s, const std::string& format) {
  char t[40];
  const int ms = int(std::fmod(s, 1) * 1000), sec = int(s) % 60, mn = int(s / 60);
  if (format == "ms") std::snprintf(t, sizeof t, "%d:%02d.%03d", mn, sec, ms);
  else if (format == "tc") std::snprintf(t, sizeof t, "%02d:%02d:%02d:%02d", mn / 60, mn % 60, sec, int(std::fmod(s, 1) * 30));
  else std::snprintf(t, sizeof t, "%02d:%02d:%02d.%03d", mn / 60, mn % 60, sec, ms);
  return t;
}

SkRect ArrClock::strip() const { return SkRect::MakeLTRB(7, kTall - 5, kW - 7, kTall); }

void ArrClock::playing(bool on) {
  if (fOrbit.aim(on ? 1.f : 0.f, 0.7)) animate();
}

SkRect ArrClock::signRect() const { return SkRect::MakeLTRB(3, 12, 27, 23); }

bool ArrClock::tick(double now) {
  fNow = now;
  const bool turns = fOrbit.pend || fOrbit.w.dur > 0;
  bool more = fOrbit.step(now);
  if (!more) fOrbit.w.dur = 0;
  if (turns) invalidate(signRect());
  if (std::fabs(fPend) < 0.05) { fPos = std::fmod(fPos + fPend + stripSpan(), stripSpan()); fPend = 0; return more; }
  const double st = std::clamp(fPend * 0.22, -3.0, 3.0);
  fPend -= st;
  fPos = std::fmod(fPos + st + stripSpan(), stripSpan());
  invalidate(strip());
  return true;
}

void ArrClock::set(double beat, const song::Song* S) {
  beat = std::max(0.0, beat);
  fBeat = beat;
  const bool flat = !S || S->sigs.flat();
  std::string a = barsText(beat, flat ? nullptr : &S->sigs), t = clockText(S ? S->tempo.secOf(beat) : beat / 2, fFormat);
  int six = int(std::fmod(beat, 4) * 4), cells = 16, per = 4;
  if (!flat) {
    const song::SigMap::Pos p = S->sigs.pos(beat);
    six = int(p.in * 4);
    cells = std::max(1, (int)std::lround(p.len * 4));
    per = std::max(1, 16 / p.sig->d);
  }
  // a version that leaves the ticks away is drawn anew only when something it shows is new
  const bool plain = fBar == Bar::All && fTimeAs == Time::Played, said = reckon(beat, S);
  const bool bars = fBar == Bar::All && fBars != a, time = fTimeAs == Time::Played && fTime != t;
  const bool first = fBars.empty() || cells != fCells || per != fPer;
  fBars = a; fTime = t; fSix = six; fCells = cells; fPer = per;
  if (first || bars || time || (said && !plain)) invalidate();
  if (onBeat) onBeat(fSaid.beat, fSaid.beats);
  const double tg = beat * 10;
  const float span = stripSpan();  // one bar on the strips
  if (!flat) {  // other time signatures: straight to the place in the bar
    const float at = std::fmod(float(S->sigs.pos(beat).in * 10), span);
    if (at != fPos) { fPos = at; fPend = 0; invalidate(strip()); }
  } else if (fPrev >= 0 && tg != fPrev) {
    // while playing the strips move with the clock's numbers (30 a second, no frames of their own); a jump or a scrub
    // rolls the rest out at 3 points a frame
    fPend = std::clamp(fPend + tg - fPrev, -36.0, 36.0);
    const double st = std::clamp(fPend, -6.0, 6.0);
    fPend -= st;
    fPos = std::fmod(fPos + st + span, span);
    invalidate(strip());
    if (std::fabs(fPend) >= 0.05) animate();
  }
  fPrev = tg;
}

bool ArrClock::pointer(const PointerEvent& e, SkPoint p) {
  if (e.kind != PointerEvent::Down || e.button != 1 || !onMenu) return false;
  onMenu({winRect().left() + p.x(), winRect().top() + p.y()});
  return true;
}

void ArrClock::paint(SkCanvas* c, const Ctx& x) {
  if (fBars.empty()) set(0, nullptr);
  const bool flat = x.th.flat;
  const SkColor amber = flat ? x.th.warn : pageC(0xfff5a742), ink = lcdInk(x.th);
  const float turn = standing() ? 0 : (float)std::fmod(fBeat / 16, 1.0);  // once round in four bars
  drawLcd(c, bounds());
  const SkFont lab = x.text.inter(flat ? 600 : 700, 7.5f), num = x.text.inter(600, 13), tf = x.text.inter(600, 9.5f);
  utf8::draw(c, "BAR", 7, 12.3f, lab, fillP(amber));
  if (fTimeAs != Time::Played && fTimeAs != Time::Both && fTimeAs != Time::Song) {}  // it has a sign of its own
  else if (!drawWorn(c, worn, SkRect::MakeXYWH(6, 14.5f, 20, 11), ink)) drawTimeSign(c, x, {{12.5f, 20.8f}, {14.1f, 20.8f}, 2.9f, 7.5f}, fOrbit.at(fNow), turn, amber, ink);
  if (fBar == Bar::All) utf8::drawDigits(c, fBars, kW - 8 - utf8::digitsWidth(num, fBars), kBarY, num, fillP(ink));
  else paintBar(c, x);
  if (fTimeAs != Time::Played) paintTime(c, x);
  else utf8::drawDigits(c, fTime, kW - 8 - utf8::digitsWidth(tf, fTime), kTimeY, tf, fillP(flat ? x.th.lab : pageC(0xffa9bdd6)));
  // one dot a beat of the bar, the one that sounds lit while the song plays (Ilja's pick, 30 Dec 2026). Under BAR, between the
  // sign and the time; not where the line is full of words or the bar counter has lights of its own
  if (dotted()) {
    const int inBar = std::clamp(fCells / std::max(1, fPer), 1, 8), sounds = standing() ? -1 : fSix / std::max(1, fPer);
    const float apart = std::min(7.5f, kDotsW / inBar);
    for (int i = 0; i < inBar; ++i) c->drawCircle(32 + i * apart, 20.5f, i == sounds ? 2.6f : 2.1f, fillP(i == sounds ? ink : flat ? x.th.dis : pageC(0xff4a4c50)));
  }
  // the scrolling tick strip at the foot (a long tick = a bar, a short one = a beat)
  const SkRect r = strip();
  SkAutoCanvasRestore ar(c, true);
  c->clipRect(r);
  const float step = fPer * 2.5f;
  const int beats = std::max(1, fCells / fPer);
  for (int k = 0; k < 200; ++k) {
    const float tx = std::round(r.left() - float(fPos) + k * step) + 0.5f;
    if (tx > r.right() + 1) break;
    if (k % beats == 0) c->drawLine(tx, r.bottom() - 4, tx, r.bottom(), lineP(flat ? x.th.mut : pageC(SkColorSetARGB(168, 255, 255, 255))));
    else c->drawLine(tx, r.bottom() - 2.5f, tx, r.bottom(), lineP(flat ? x.th.dis : pageC(SkColorSetARGB(110, 255, 255, 255))));
  }
}

// How busy it was in the last half minute, as a small wave, with the word and the number under it (Ilja's pick, 30 Dec 2026)
void CpuMeter::paint(SkCanvas* c, const Ctx& x) {
  if (x.th.screen) {  // a small dark screen in a light theme too
    const ScreenColours dark;
    return paint(c, Ctx{*x.th.screen, x.text, x.now});
  }
  const SkRect b = bounds();
  const bool hot = hovered(), flat = x.th.flat;
  const SkColor quiet = flat ? (hot ? x.th.lab : x.th.mut) : pageC(hot ? 0xffc9ccd4 : 0xff8a8f9c);
  const bool over = fV >= 85, warn = !over && fV >= 60;
  const SkColor alarm = over ? (flat ? x.th.over : pageC(0xffff6b6b)) : (flat ? x.th.warn : pageC(0xfff5c84c));
  const SkColor col = fV < 0 ? quiet : over || warn ? alarm : flat ? (hot ? x.th.ink : x.th.lab) : pageC(hot ? 0xffffffff : 0xffdcdee6);
  const SkRect box = SkRect::MakeLTRB(2, 0, b.right() - 2, kBarTall);
  const float r = ctlCorner(4), base = wordLine(b), foot = base - kWordCap - 2, high = foot - 3;
  if (flat) c->drawRRect(SkRRect::MakeRectXY(box, r, r), fillP(shaded(x.th.well)));
  else drawLcd(c, box);
  if (fCount < 2) c->drawRect(SkRect::MakeLTRB(box.left() + 3, foot - 1, box.right() - 3, foot), fillP(flat ? x.th.mut : quiet));  // nothing measured yet: a line at rest
  else {
    const float x1 = box.right() - 3;
    auto y = [&](int ago) { return foot - std::max(0.75f, high * (float)std::clamp(past(ago), 0, 100) / 100); };
    SkPathBuilder p;
    p.moveTo(x1, foot);
    for (int i = 0; i < fCount; ++i) p.lineTo(x1 - 2.f * (float)i, y(i));
    p.lineTo(x1 - 2.f * (float)(fCount - 1), foot);
    p.close();
    SkPaint q = fillP(over || warn ? alarm : flat ? x.th.mut : quiet);
    q.setAntiAlias(true);
    c->drawPath(p.detach(), q);
  }
  const std::string v = fV < 0 ? "\u2013" : std::to_string(fV) + "%";  // – = no sound engine to measure
  const SkFont f = x.text.inter(600, kWordSize);  // capitals exactly kWordCap high, like every word on the bar
  const float gap = 3, room = utf8::digitsWidth(f, "00%"), at = std::round(box.centerX() - (utf8::width(f, "CPU") + gap + room) / 2);  // it stands still while the digits change
  utf8::draw(c, "CPU", at, base, f, fillP(flat ? x.th.lab : quiet));
  utf8::drawDigits(c, v, at + utf8::width(f, "CPU") + gap, base, f, fillP(col));
}

// one more reading at the right end of the wave; without a sound engine it stands still
void CpuMeter::keep() {
  if (fV < 0) return;
  fPast[(size_t)fNext] = fV;
  fNext = (fNext + 1) % kPast;
  fCount = std::min(fCount + 1, kPast);
  invalidate();
}

void MidiLights::light(bool out) {
  if (!window() || hidden()) return;
  fAt[out] = window()->now();
  if (fOn[out]) return;  // the wake that is due puts it out, or asks again
  fOn[out] = true;
  invalidate();
  wakeAt(fAt[out] + kLit);
}

void MidiLights::wake(double now) {
  double due = -1;
  for (int i = 0; i < 2; ++i) {
    if (!fOn[i]) continue;
    const double at = fAt[i] + kLit;
    if (now >= at - 0.002) { fOn[i] = false; invalidate(); }
    else due = due < 0 ? at : std::min(due, at);
  }
  if (due > 0) wakeAt(due);
}

// Two small arrows, down = notes coming in, up = notes going out, with the word under them (Ilja's pick, 30 Dec 2026)
void MidiLights::paint(SkCanvas* c, const Ctx& x) {
  const SkRect b = bounds();
  const bool flat = x.th.flat, hot = hovered();
  const SkColor quiet = flat ? (hot ? x.th.lab : x.th.mut) : pageC(hot ? 0xffc9ccd4 : 0xff8a8f9c);
  const float mid = std::round(b.centerX()), y = 10.5f;
  for (int i = 0; i < 2; ++i) {
    const float cx = mid + (i ? 7.f : -7.f), d = i ? 1.f : -1.f;
    SkPathBuilder p;
    p.moveTo(cx - 4, y + d * 3);
    p.lineTo(cx + 4, y + d * 3);
    p.lineTo(cx, y - d * 3.5f);
    p.close();
    SkPaint q = fillP(fOn[i] ? pageC(0xff3ecf8e) : withAlpha(quiet, 0.45f));
    q.setAntiAlias(true);
    c->drawPath(p.detach(), q);
  }
  const SkFont f = x.text.inter(600, kWordSize);
  utf8::draw(c, "MIDI", std::round(mid - utf8::width(f, "MIDI") / 2), wordLine(b), f, fillP(quiet));
}

void LinkSign::show(int others, bool waits) {
  if (others == fOthers && waits == fWaits) return;
  fOthers = others;
  fWaits = waits;
  invalidate();
}

void LinkSign::paint(SkCanvas* c, const Ctx& x) {
  const SkRect b = bounds();
  const bool flat = x.th.flat, hot = hovered();
  const SkColor quiet = flat ? (hot ? x.th.lab : x.th.mut) : pageC(hot ? 0xffc9ccd4 : 0xff8a8f9c), ink = flat ? x.th.ink : pageC(0xffffffff);
  const SkColor on = fWaits ? pageC(0xfff5c542) : fOthers ? pageC(0xff3ecf8e) : quiet;
  const float y = b.centerY();
  SkPaint line = fillP(withAlpha(on, fOthers ? 1.f : 0.45f));
  line.setStyle(SkPaint::kStroke_Style);
  line.setStrokeWidth(1.5f);
  c->drawLine(8, y, 18, y, line);
  c->drawCircle(7, y, 3.2f, fillP(fOthers ? on : quiet));
  if (fOthers) c->drawCircle(19, y, 3.2f, fillP(on));
  else c->drawCircle(19, y, 2.8f, line);  // nobody there yet: an empty ring
  utf8::draw(c, fOthers > 9 ? "9+" : std::to_string(fOthers), 25, y + 3.8f, x.text.inter(flat ? 400 : 500, 11), fillP(fOthers ? ink : quiet));
}

void CpuMeter::sample(bool playing) {
  if (!read || !window() || (fAt >= 0 && window()->now() - fAt < 0.95)) return;
  fAt = window()->now();
  fAsked = false;
  set(read());
  keep();
  const bool more = falls && falls();
  fLeft = playing ? (more ? 15 : 3) : std::max(0, fLeft - 1);  // after Stop: a few more readings, then the window rests again
  if (!more) fLeft = std::min(fLeft, 3);
  if (fLeft > 0) wakeAt(fAt + 1);
}

// ============================================================================================ the top tab bar

namespace {
// the ground of the top bar and its row; in the flat look a panel like the others: the theme's panel grey, ended by one thin line
void topGround(SkCanvas* c, const Theme& th, const SkRect& b) {
  SkPaint p;
  p.setColor(shaded(th.flat ? th.panel : pageC(0xff232529)));
  c->drawRect(b, p);
  if (!th.flat) return;
  p.setColor(shaded(th.line));
  c->drawRect(SkRect::MakeLTRB(b.left(), b.bottom() - 1, b.right(), b.bottom()), p);
}
class TopBar : public View {
 public:
  TopBar() { movesWindow = true; row(); fit(1); alignItems(0); height(27); YGNodeStyleSetPadding(node(), YGEdgeLeft, 8); YGNodeStyleSetPadding(node(), YGEdgeRight, 10); gap(4); outset = 0; }
  // thin lines that end a group of buttons (Ilja's pick GR 3, 2 Jan 2027): after each of `after`, before the first of `before` that is there, in
  // the middle of the gap to its neighbour. They follow the buttons wherever Customise puts them
  std::vector<View*> after, before;
  void paint(SkCanvas* c, const Ctx& x) override {
    topGround(c, x.th, bounds());
    auto seen = [](const View* v) { return v && !v->hidden() && v->frame().width() > 0; };
    auto rule = [&](float at) { c->drawRect(SkRect::MakeXYWH(std::round(at), 6, 1, bounds().height() - 12), fillP(shaded(x.th.flat ? x.th.line : pageC(0xff3d3f44)))); };
    const auto& all = children();
    for (size_t i = 0; i < all.size(); ++i) {
      const View* v = all[i].get();
      if (!seen(v)) continue;
      if (std::count(after.begin(), after.end(), v))
        for (size_t j = i + 1; j < all.size(); ++j) if (seen(all[j].get())) { rule((v->frame().right() + all[j]->frame().left()) / 2); break; }
    }
    for (const View* v : before) {  // before the first of them that is there
      if (!seen(v)) continue;
      const auto at = std::find_if(all.begin(), all.end(), [&](auto& q) { return q.get() == v; });
      for (auto j = at; j != all.begin();) if (seen((--j)->get())) { rule((v->frame().left() + (*j)->frame().right()) / 2); break; }
      break;
    }
  }
};

// The row the top bar stands in. The window has no title bar, so its own buttons have their room here (setWindowRoom),
// outside the bar: a bar drawn smaller in a narrow window does not go under them.
class TopRow : public View {
 public:
  TopRow() { movesWindow = true; row(); alignItems(2); outset = 0; }
  std::function<void()> onEmptyRight;  // a right-click that no part of the row took
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (e.button != 1 || !onEmptyRight) return false;
    if (e.kind == PointerEvent::Down) onEmptyRight();
    return true;
  }
  void paint(SkCanvas* c, const Ctx& x) override { topGround(c, x.th, bounds()); }
};

}  // namespace

namespace {
class FloatRow : public View {  // around the transport bar: the tracks behind it take the clicks
  bool hitSelf(SkPoint) const override { return !FloatHolder::behind(this); }
};
}  // namespace

void ArrangeScreen::shrinkBar(bool on) {
  auto* b = static_cast<BottomBar*>(fTransport);
  if (!b || b->mayFold == on) return;
  b->mayFold = on;
  b->animate();
}

void ArrangeScreen::showUpdate(const std::string& version) {
  if (!fUpdateBtn || fUpdateBtn->hidden() == version.empty()) return;
  fUpdateBtn->tip = "Fortuan " + version + " is out";
  fUpdateBtn->setHidden(version.empty());
  relayout();
}

void ArrangeScreen::showSaved(bool dirty) {
  fName->setText(fSong->name);
  static_cast<TabStrip*>(fTabStrip)->unsaved(dirty);
  if (fTopName) fTopName->setText((dirty ? "• " : "") + fSong->name);
}
void ArrangeScreen::setTabs(const std::vector<TabInfo>& tabs, int shown) {
  fName = static_cast<TabStrip*>(fTabStrip)->set(tabs, shown);
  if (shown >= 0 && shown < (int)tabs.size()) fTopName->setText((tabs[(size_t)shown].dirty ? "• " : "") + tabs[(size_t)shown].name);
}

void ArrangeScreen::tabSignTo(double beat, double now, bool playing) {
  static_cast<TabStrip*>(fTabStrip)->songAt(std::clamp(beat / std::max(1.0, fSong->endBeat), 0.0, 1.0), now, playing);
}
double ArrangeScreen::tabSignTurned() const { return static_cast<TabStrip*>(fTabStrip)->turned(); }
SkRect ArrangeScreen::tabCloudBox(int tab) const { return static_cast<TabStrip*>(fTabStrip)->cloudBox(tab); }
SkRect ArrangeScreen::tabMatesBox(int tab) const { return static_cast<TabStrip*>(fTabStrip)->matesBox(tab); }
void ArrangeScreen::setHolders(std::map<std::string, std::string> byTrack) {
  if (byTrack == fHolders) return;
  fHolders = std::move(byTrack);
  if (fHeaders) fHeaders->invalidate();
}
void ArrangeScreen::setKeyMarks(const std::map<std::string, std::string>& byTrack) {
  if (byTrack == fKeyMarks) return;
  fKeyMarks = byTrack;
  if (fHeaders) fHeaders->invalidate();
  syncLiveTracks();
}
SkRect ArrangeScreen::tabSignBox() const { return static_cast<TabStrip*>(fTabStrip)->signBox(); }

std::string ArrangeScreen::tabText() const { return fName ? fName->text() : ""; }

void ArrangeScreen::buildTopBar() {
  auto* whole = add<TopRow>();
  fTopRow = whole;
  whole->onEmptyRight = [this] { if (runCmd) runCmd("view.moveButtons"); };
  auto end = [this] { View* v = fTopRow->add<View>(); v->movesWindow = true; v->width(0); v->shrink(0); v->height(1); return v; };
  fTopLeft = end();
  View* bar = fTopRow->add<TopBar>();
  bar->grow();
  bar->shrink(1);
  fTopName = fTopRow->add<Label>("", 1, Label::Custom, 500);
  fTopName->colorFn = [](const Theme&) { return pageC(0xffaeb1ba); };
  fTopName->center().oneLine();
  fTopName->grow();
  fTopName->shrink(1);
  fTopName->alignSelf(1);
  fTopName->scrolls = 4;  // a song's name may be shortened
  fTopName->setHidden(true);
  fTopRight = end();
  fTopBar = bar;
  auto group = [&](float w) {
    auto* g = bar->add<WebGroup>(true);
    g->ground = WebButton::Ghost;
    g->width(w);
    g->height(20);
    marginTop(g, 3);
    return g;
  };
  auto* tabs = bar->add<TabStrip>(this);
  fTabStrip = tabs;
  fName = tabs->set({{"No song open", false}}, 0);
  // ＋: a new song or open one (the page's #pAdd)
  auto* plus = bar->add<WebButton>("", nullptr);
  plus->style = WebButton::Plain;
  plus->ink = 0xffdcdee6;
  plus->textSize = 13;
  plus->textWeight = 400;
  plus->width(22);
  plus->height(18);
  marginTop(plus, 4);
  plus->tip = "New project or open a song";
  plus->ground = WebButton::Ghost;
  plus->extra = [plus](SkCanvas* c, const Ctx& x, const SkRect& b) {
    SkPaint p = lineP(x.th.flat && !plus->hovered() ? x.th.lab : pageC(0xffdcdee6), 1.4f);
    p.setAntiAlias(true);
    p.setStrokeCap(SkPaint::kRound_Cap);
    c->drawLine(b.centerX() - 4.5f, b.centerY(), b.centerX() + 4.5f, b.centerY(), p);
    c->drawLine(b.centerX(), b.centerY() - 4.5f, b.centerX(), b.centerY() + 4.5f, p);
  };
  plus->onClick = [this, plus] {
    SkRect r = plus->winRect();
    openMenu(*window(), menuOf({{"New project…", [this] { if (runCmd) runCmd("project.new"); }}, {"Open…", [this] { if (onOpenFile) onOpenFile(); }},
                                   {"Unsaved songs…", [this] { if (runCmd) runCmd("project.openAutosave"); }},
                                   {"New song", [this] { if (runCmd) runCmd("project.newDefault"); }},
                                   {"Save as template…", [this] { if (runCmd) runCmd("project.saveTemplate"); }},
                                   {"Start me a loop", [this] { if (runCmd) runCmd("project.startLoop"); }}}),
             {r.left(), r.bottom() + 2});
  };
  // undo, redo and Time Machine: history stands at the left, beside the song tabs (Ilja's pick LY 4 "Edit left", 2 Jan 2027)
  WebGroup* gu = group(64);
  auto* un = gu->add<WebButton>("", &kUndo, [this] { undo(); });
  fUndoBtn = un;
  un->cmd = "edit.undo";
  un->first = true;
  un->grow();
  un->ink = 0xffcfd3db;
  auto* re = gu->add<WebButton>("", &kRedo, [this] { redo(); });
  fRedoBtn = re;
  re->cmd = "edit.redo";
  re->grow();
  re->ink = 0xffcfd3db;
  // right-click: the list of steps (the web app's Undo, Redo and Time Machine buttons)
  auto steps = [this](WebButton* b, int dir) {
    return [this, b, dir] { SkRect r = b->winRect(); if (onHistory) onHistory({r.left(), r.bottom() + 4}, dir); };
  };
  un->onRightClick = steps(un, -1);
  re->onRightClick = steps(re, 1);
  // Time Machine (lit, the page's .tmic)
  WebGroup* gm = group(32);
  auto* tm = fHistB = gm->add<HistoryButton>([this] { if (onTimeMachine) onTimeMachine(); });
  tm->first = true;
  tm->onRightClick = steps(tm, 0);
  tm->grow();
  tm->tip = "Time Machine: every saved version of this song on a timeline. Go back to any point, or fork from it";
  userBar = bar->add<View>();  // task NGP5: My toolbar (the Workshop's command buttons)
  userBar->row().alignItems(1).gap(4);
  userBar->height(24);
  userBar->setHidden(true);
  View* sp = fTopSpace = bar->add<View>();
  sp->width(10);
  sp->movesWindow = true;
  fStatus = bar->add<HintLine>();
  fStatus->minWidth(112);  // "421Thalamus: ready" stays readable; only a long message is shortened (task CTX)
  // a new version: a small button that waits here, no window over the song (Ilja's pick UP2, 31 Dec 2026)
  auto* up = bar->add<WebButton>("Update", nullptr, [this] { if (runCmd) runCmd("help.checkUpdates"); });
  fUpdateBtn = up;
  up->style = WebButton::Plain;
  up->ground = WebButton::Ghost;
  up->ink = 0xff6ea8ff;  // colour: the blue of an update in every theme
  up->textSize = 11.5f;
  up->textWeight = 600;
  up->width(58);
  up->height(20);
  marginTop(up, 3);
  up->setHidden(true);
  // Energy saver's leaf, on the left of the buttons: they stay where they are when it comes and goes
  WebGroup* ge = group(32);
  auto* leaf = fLeaf = ge->add<LeafButton>([this] { if (onLeaf) onLeaf(); });
  leaf->first = true;
  leaf->grow();
  leaf->onRightClick = [this] { leafMenu(); };
  // Fortuan OS: the web, and how loud its video is while it is open (os/web.cpp)
  if (const char* own = std::getenv("FORTUAN_SYSTEM"); own && *own) {
    WebGroup* gw = group(32);
    auto* wb = fWebBtn = gw->add<WebButton>("", &kWeb, [this] { if (onWeb) onWeb(); });
    wb->first = true;
    wb->grow();
    wb->ground = WebButton::Ghost;
    wb->tip = "Web: videos, tutorials, downloads. Click again: put it away, and the video floats on. Not while Live is on";
    wb->onFn = [this] { return webOpen; };
    auto* v = fWebVolume = bar->add<Slider>(64);
    v->height(12);
    v->quiet = true;
    marginTop(v, 7);
    v->tip = "Volume of the web's sound. It never gets into the song";
    v->setHidden(true);
    v->onChange = v->onDrag = [this](float x) { if (onWebVolume) onWebVolume(x); };
    barControl("top.web", "Web button", wb, 30, false, wb, true);
  }
  // signing in (account/): who is in. There only while somebody is, or a sign-in is on its way (accountShows)
  WebGroup* ga = group(32);
  auto* ab = fAccountBtn = ga->add<AccountButton>("", &kPerson, [this] { if (onAccount) onAccount(); });
  ab->first = true;
  ab->grow();
  ab->ground = WebButton::Ghost;
  barControl("top.account", "Account sign", ab, 30, false, ab, true);
  fBarControls.back().gone = true;
  ab->setHidden(true);
  ga->setHidden(true);
  // help and notices
  WebGroup* gh = group(36);
  auto* hp = gh->add<WebButton>("", &kHelp);
  hp->first = true;
  hp->grow();
  fHelpBtn = hp;
  hp->onFn = [this] { return tutorial() != nullptr; };
  hp->tip = "Help: search, point at things, tutorials. Right-click: shortcuts, what is new, feedback";
  hp->onClick = [this] { if (tutorial()) toggleTutorial(); else if (onHelp) onHelp(); };
  hp->onRightClick = [this, hp] {
    SkRect r = hp->winRect();
    auto R = [this](const char* id) { return [this, id] { if (runCmd) runCmd(id); }; };
    std::vector<MenuItem> m = menuOf({{"Point at things", R("help.tutorial")}, {"Tutorials…", R("help.lessons")}, {"Keyboard shortcuts", R("help.shortcuts")},
                                {"Command palette", R("help.palette")}, {"What is new", R("help.whatsNew")}, {"Send feedback…", R("help.feedback")}});
    addControlItems(m, "top.help");
    openMenu(*window(), std::move(m), {r.right() - 180, r.bottom() + 2});
  };
  // feedback: one press and one can write (feedback/window.cpp)
  WebGroup* gw = group(32);
  auto* fb = gw->add<WebButton>("", &kFeedback, [this] { if (runCmd) runCmd("help.feedback"); });
  fb->first = true;
  fb->grow();
  fb->cmd = "help.feedback";
  fb->onFn = [this] { return cmdOn && cmdOn("help.feedback"); };
  fb->tip = "Send feedback: what is wrong, or missing";
  WebGroup* gb = group(32);
  auto* bell = fBell = gb->add<BellButton>([this] { if (runCmd) runCmd("view.notifications"); });
  bell->first = true;
  bell->grow();
  bell->tip = "Recent notifications. Right-click: which ones show as cards";
  bell->onRightClick = [this, bell] { bellMenu(bell); };
  // the app's own button, last in the row: in the top right corner (Ilja, 30 Dec 2026: signs are read towards it, and it no
  // longer stands beside the song tab's cassette). A click opens Settings, a right-click the quick actions
  auto* logo = fMark = bar->add<SettingsMark>([this] { if (runCmd) runCmd("view.settings"); });
  logo->style = WebButton::Plain;
  logo->menuMark = false;  // no corner mark on the logo: it shows its own arrow beside the pill, under the pointer
  logo->width(SettingsMark::kWidth);
  logo->height(SettingsMark::kTall);
  marginTop(logo, 1);
  logo->tip = "Settings. Right-click: quick actions and Low latency mode. A blue dot: Low latency mode is on";
  logo->onRightClick = [this, logo] { logoMenu(logo); };
  logo->lowLatency = [this] { return latency == 0 ? 0 : latencyActive() ? 2 : 1; };
  barControl("transport.logo", "Fortuan menu button", logo, SettingsMark::kWidth, true, logo);
  for (WebButton* b : std::initializer_list<WebButton*>{leaf, un, re, tm, hp, fb, bell}) b->ground = WebButton::Ghost;
  // the mark of a menu of its own shows only under the pointer (Ilja's pick MK 2, 2 Jan 2027)
  for (Button* b : std::initializer_list<Button*>{leaf, un, re, tm, hp, bell}) b->menuMarkOnHover = true;
  // a thin line ends history, and one stands before who is signed in and the app's own button
  YGNodeStyleSetMargin(gm->node(), YGEdgeRight, 5);
  YGNodeStyleSetMargin(ga->node(), YGEdgeLeft, 5);
  YGNodeStyleSetMargin(logo->node(), YGEdgeLeft, 4);
  static_cast<TopBar*>(bar)->after = {gm};
  static_cast<TopBar*>(bar)->before = {ga, logo};
  // what can be hidden, renamed and moved (bar_menus.cpp, controls.cpp)
  barControl("top.new", "New song button", plus, 22, false, plus);
  barControl("top.energy", "Energy saver sign", leaf, 30, false, leaf, true);
  fBarControls.back().gone = true;  // until it saves (energyShows)
  leaf->setHidden(true);
  ge->setHidden(true);
  barControl("top.undo", "Undo button", un, 31, false, un, true);
  barControl("top.redo", "Redo button", re, 31, false, re, true);
  barControl("top.timeMachine", "Time Machine button", tm, 30, false, tm, true);
  barControl("top.help", "Help button", hp, 34, false, hp, true);
  barControl("top.feedback", "Feedback button", fb, 30, false, fb, true);
  fBarControls.back().off = true;  // Send Feedback opens from Help's menus; its button comes back with Show again (Ilja's pick LY 4)
  fb->setHidden(true);
  gw->setHidden(true);
  barControl("top.notifications", "Notifications button", bell, 30, false, bell, true);
}

// ============================================================================================ the bottom bar + Map

namespace {
// buttons that float over the arrangement: beside them it takes the pointer. It fills its place and cuts them off at its
// edges; ArrangeScreen::viewChanged moves those on the first track with it (scrollOff)
class FloatTools : public View {
 public:
  FloatTools() {
    row().wrap().alignItems(1);
    YGNodeStyleSetAlignContent(node(), YGAlignFlexStart);
    YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
    for (YGEdge e : {YGEdgeLeft, YGEdgeTop, YGEdgeRight, YGEdgeBottom}) YGNodeStyleSetPosition(node(), e, 0);
    coversMeters = true;
    clips = true;
    outset = 0;
  }
  bool hitSelf(SkPoint) const override { return false; }
  void covers(std::vector<SkRRect>& out) const override {
    const size_t n = out.size();
    for (auto& k : children()) if (!k->hidden()) k->covers(out);
    const SkRect in = winArea();
    for (size_t i = n; i < out.size();) {  // only what is not behind the ruler
      SkRect q = out[i].rect();
      if (in.contains(q)) { ++i; continue; }
      if (q.intersect(in)) out[i++] = SkRRect::MakeRect(q);
      else out.erase(out.begin() + (long)i);
    }
  }
};
}  // namespace

// Over the arrangement (Ilja, 23 Dec 2026). On the left: Arrange / Clips / Live, which stay on the ruler's left end, and the header
// buttons and the archive on top of the first track, which scroll with it and go under the ruler (Ilja, 2 Jan 2027). Always in reach
// at the right end, under the ruler, while the tracks scroll beneath them: Grid, Overlap, the two tools and Follow. The view switch is a
// layer of its own over all three views, so it stands in the same place in each.
void ArrangeScreen::buildFloats() {
  fHeadTools = fHeaders->parent()->add<FloatTools>();
  fHeadTools->gap(4).padding(4, 0);
  fTools = fTimeline->parent()->add<FloatTools>();
  fTools->justify(2).gap(5).padding(6, 8);
  fModeTools = fLeftV->parent()->parent()->add<FloatTools>();
  fModeTools->padding(kModesY, kModesX);
  for (View* v : {fHeadTools, fTools, fModeTools}) v->overGlass = true;
  auto group = [](View* in, float w) {
    auto* g = in->add<WebGroup>(true);
    g->width(w);
    g->height(20);
    return g;
  };
  fCorner = fHeadTools->add<ArrCorner>(this);
  WebGroup* ga = group(fHeadTools, 42);
  auto* arch = ga->add<BoxButton>([this] { SkRect r = fArchBtn->winRect(); archiveMenu({r.left(), r.bottom() + 2}); });
  fArchBtn = arch;
  arch->first = true;
  arch->grow();
  arch->tip = "Archived tracks and automation";
  arch->showText = false;
  arch->extra = [this](SkCanvas* c, const Ctx& x, const SkRect& b) {
    if (!fSong || fSong->arch.empty()) return;
    std::string n = std::to_string(fSong->arch.size());
    SkFont f = x.text.inter(700, 8);
    c->drawCircle(b.right() - 7, b.top() + 5, 5, fillP(pageC(0xff4c8dff)));
    float w = utf8::width(f, n);
    utf8::draw(c, n, b.right() - 7 - w / 2, b.top() + 8, f, fillP(pageC(SK_ColorWHITE)));
  };
  // the cables, beside the archive (Ilja, 2 Jan 2027: floating over the ruler it looked wrong). Two plugs and the cable between
  WebGroup* cables = group(fHeadTools, 30);
  fTrackCableButton = cables->add<WebButton>("", nullptr, [this] { showTrackCables(fTrackCables->hidden()); });
  fTrackCableButton->grow();
  fTrackCableButton->tip = "Cables: link keyboards and chords to tracks";
  static_cast<WebButton*>(fTrackCableButton)->extra = [this](SkCanvas* c, const Ctx& x, const SkRect& r) {
    const SkColor ink = !flatLook() ? pageC(0xffe6e8ec) : fTrackCableButton->on() ? pageTheme().onAccent : x.th.ink;
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(ink);
    const float cx = r.centerX(), cy = r.centerY();
    c->drawCircle(cx - 7, cy + 3, 2.6f, p);
    c->drawCircle(cx + 7, cy - 3, 2.6f, p);
    p.setStroke(true);
    p.setStrokeWidth(1.4f);
    SkPath w;
    w.moveTo(cx - 7, cy + 3);
    w.cubicTo(cx, cy + 3, cx, cy - 3, cx + 7, cy - 3);
    c->drawPath(w, p);
  };
  // which view fills the window: exactly one of the three is on, in solid blue. A second click on Clips or Live goes back
  WebGroup* gv = group(fModeTools, kModesW);
  gv->ground = WebButton::Well;
  const char* mn[3] = {"Arrange", "Clips", "Live"};
  const float mw[3] = {60, 44, 42};
  for (int i = 0; i < 3; ++i) {
    auto* b = gv->add<WebButton>(mn[i], nullptr, [this, i] { setMode(fMode == Mode(i) ? Mode::Arrangement : Mode(i)); });
    fModeBtn[i] = b;
    b->first = true;
    b->ground = WebButton::Well;
    b->width(mw[i]);
    b->ink = 0xffaeb3bf;
    b->litTop = 0xff3d6cc8;
    b->onInk = SK_ColorWHITE;
    b->textSize = 11;
    b->setOn(i == 0);
  }
  fModeBtn[0]->tip = "Arrangement";
  fModeBtn[1]->tip = "The clip launcher: scenes down, tracks across. Click again: back to the arrangement";
  fModeBtn[1]->cmd = "view.clips";
  fModeBtn[2]->tip = "Live: one playhead loops a page of bars. Click again: back to the arrangement";
  gv->setHidden(!liveParts);  // the switch is put away with its views (core/live_parts.h)
  // Grid (the one snap setting)
  WebGroup* gg = group(fTools, 81);
  auto* snapB = fMagnet = gg->add<MagnetButton>("Grid");
  fSnapBtn = snapB;
  snapB->first = true;
  snapB->chevron = true;
  snapB->grow();
  snapB->tip = "Snap: what clips, loop edges, playhead and automation lock to. Click: choose. Right-click: on or off. A dot: clips also stick to clip edges. Alt while dragging: free";
  snapB->extra = [this](SkCanvas* c, const Ctx&, const SkRect& b) {
    if (snapOpt.edges && snapStep() > 0) c->drawCircle(b.right() - 6, b.top() + 5, 2, fillP(pageC(0xff4cc9f0)));
  };
  fSnapBtn->onClick = [this] { const SkRect r = fSnapBtn->winRect(); snapMenu({r.left(), r.bottom() + 2}); };
  fSnapBtn->onRightClick = [this] { if (runCmd) runCmd("snap.toggle"); };
  // Overlap (the page's drag mode): the native app has the plain overlap only, for now
  WebGroup* go = group(fTools, 95);
  auto* ov = go->add<WebButton>("Overlap", &kOverlap);
  ov->first = true;
  ov->chevron = true;
  ov->grow();
  ov->tip = "Drag mode: what happens when you drop a clip on another one";
  ov->onInk = 0xfff5c84c;
  fDragBtn = ov;
  ov->onClick = [this, ov] { dragModeMenu(ov); };
  // the two tool picks: left-click tool, right-click tool (a right-click on one goes back to the Pointer / the Menu)
  WebGroup* gt = group(fTools, 107);
  auto pick = [&](bool right) {
    auto* b = gt->add<WebButton>("", nullptr);
    b->first = !right;
    b->grow(52.5f);  // beside an added tool's button, which is as wide as its key is long
    b->extra = [this, right](SkCanvas* c, const Ctx&, const SkRect& r) {
      const bool on = right ? toolRight != Tool::Menu : tool != Tool::Pointer;
      const float x = r.left() + (right ? 2 : 1);
      const SkColor grey = !flatLook() ? 0 : on ? pageTheme().onAccent : pageTheme().lab;  // the flat look: solid blue while it is not the plain one
      drawIcon(c, right ? kMouseR : kMouseL, SkRect::MakeXYWH(x, r.centerY() - 7, 10, 14), grey ? grey : pageC(0xff8a8e99));
      drawIcon(c, toolIcon(right ? toolRight : tool), SkRect::MakeXYWH(x + 17, r.centerY() - 7.5f, 15, 15), grey ? grey : on ? pageC(0xfff5c84c) : pageC(0xff8a8e99));
      drawIcon(c, kChevron, SkRect::MakeXYWH(x + 35, r.centerY() - 6, 12, 12), grey ? grey : pageC(0xff8a8e99));
    };
    b->onClick = [this, right, b] {
      std::vector<MenuItem> items;
      toolItems(items, right);
      const SkRect r = b->winRect();
      openMenu(*window(), std::move(items), {r.left(), r.bottom() + 2});
    };
    b->onRightClick = [this, right] { if (right) setToolRight(Tool::Menu); else setTool(Tool::Pointer); };
    return b;
  };
  fToolBtn = pick(false);
  fToolBtn->tip = "Left-click tool: Pointer. Scissors is also on C";
  fToolR = pick(true);
  fToolR->tip = "Right-click tool: Menu";
  // the added tools (mouse_tools.cpp): the third button is the first of them, the fourth the second, or, with more, the one used last
  for (int k = 0; k < 2; ++k) {
    auto* b = gt->add<WebButton>("", nullptr);
    b->grow();
    b->extra = [this, k](SkCanvas* c, const Ctx& x, const SkRect& r) { paintMore(c, x, r, k); };
    b->onFn = [this, k] { const int i = moreLit(); return i >= 0 && (k == 0 ? i == 0 : i > 0); };  // solid only while it is held
    b->onClick = b->onRightClick = [this, k, b] { moreMenu(k, b); };
    b->menuMark = false;
    fMoreBtn[k] = b;
  }
  // Follow, last: the view goes with the playhead. While it waits, because you moved the view, a click brings the view back
  WebGroup* gf = group(fTools, 32);
  auto* fol = gf->add<WebButton>("", &kFollow, [this] { if (followRests()) jumpToPlayhead(); else setFollow(!follow); });
  fFollowBtn = fol;
  fol->first = true;
  fol->grow();
  fol->ink = 0xffc9ccd4;
  fol->onInk = 0xff6aa8ff;
  fol->onFn = [this] { return follow && !followRests(); };
  fol->tip = "Follow: the view goes with the playhead. Move the view and it waits; click to bring it back. Right-click: how it follows";
  fol->onRightClick = [this, fol] { SkRect r = fol->winRect(); followMenu({r.left(), r.bottom() + 2}); };
  barControl("top.archive", "Archive button", arch, 40, false, arch, true);
  barControl("top.cables", "Cables button", fTrackCableButton, 28, false, fTrackCableButton, true);
  if (liveParts) {
    barControl("view.arrange", "Arrange button", fModeBtn[0], 60, false, fModeBtn[0], true);
    barControl("view.clips", "Clips button", fModeBtn[1], 44, false, fModeBtn[1], true);
    barControl("view.live", "Live button", fModeBtn[2], 42, false, fModeBtn[2], true);
  }
  barControl("top.follow", "Follow button", fol, 30, false, fol, true);
  barControl("top.snap", "Grid button", fSnapBtn, 79, false, fSnapBtn, true);
  barControl("top.drag", "Drag mode button", ov, 93, false, ov, true);
  barControl("top.toolLeft", "Left-click tool", fToolBtn, 52.5f, false, fToolBtn, true);
  barControl("top.toolRight", "Right-click tool", fToolR, 52.5f, false, fToolR, true);
  barControl("top.tool3", "Third mouse tool", fMoreBtn[0], 52.5f, false, fMoreBtn[0], true);
  barControl("top.tool4", "Fourth mouse tool", fMoreBtn[1], 52.5f, false, fMoreBtn[1], true);
  for (Button* b : fMoreBtn) b->setHidden(true);
  for (auto& k : fBarControls) if (k.view == fMoreBtn[0] || k.view == fMoreBtn[1]) k.gone = true;  // until a tool is added
  for (auto& k : fBarControls) if (k.id == "top.drag" || k.id == "top.archive") k.rename = false;  // their text is a state
}

// The transport bar (Ilja's pick of 28 Dec 2026): one bar of smoked glass with no outline, in one system. Every part is 32 high;
// buttons stand on the control grey, read-outs on the dark screen, other text on the bar itself; a thin line stands between two groups.
// Left: the windows (Browser, Mixer with its loudness), then Keys and Capture. Centre: the transport, automation, tempo with the
// metronome in it and the position, the loop's ends. Right: the assistant and CPU, then Live at the end. The three parts have free
// room between them; Settings > Look shows them as three islands, and turns words under the signs on. What a narrow window has no
// room for waits in a second row that comes up over the bar's middle.
void ArrangeScreen::buildBottom() {
  auto holder = std::make_unique<FloatHolder>();  // transport bar + Map, under the devices dock
  FloatHolder* h = fFoot = holder.get();
  h->overGlass = true;
  analysers.bottom = h->add<View>();  // a docked analyser above the transport bar
  h->floats(analysers.bottom, [v = analysers.bottom](auto& panels, auto&) { panels.push_back({v->bounds(), 0, pageC(0xff121417), 1}); });
  // the transport bar
  View* outer = h->add<FloatRow>();
  fTransportRow = outer;
  outer->padding(4, 10);  // 50 high with the bar, less when the bar is drawn smaller
  auto* bar = outer->add<BottomBar>();
  fTransport = bar;
  // an empty place: straight to moving the parts, without a menu (Ilja, 26 Dec 2026)
  bar->onEmptyRight = [this] { if (runCmd) runCmd("view.moveButtons"); };
  // smoked glass: a black tint one sees through; no rim of light, a dark edge and a soft shadow instead. One pane from
  // edge to edge, or one for each island (Settings > Look > Bar as three islands)
  h->floats(outer, [bar](auto& panels, auto&) {
    const SkRect f = bar->frame();
    const float s = bar->fitScale();
    const bool own = glassPart("bar");  // Settings > Look > Theme > Glass windows: the bar's own glass
    for (const SkRect& r : bar->isles())
      panels.push_back({SkRect::MakeXYWH(f.left() + r.left() * s, f.top() + r.top() * s, r.width() * s, r.height() * s), BottomBar::kRadius * s, own ? 0 : pageC(0xff07080a), own ? 1 : 0.42f, !own, true, 0, 0, true});
  });
  h->keeps(bar);
  bar->setGlass("bar", true);
  bar->glassKeeps = true;
  auto group = [&](float w) {
    auto* g = bar->add<WebGroup>(false);
    g->width(w);
    g->height(kBarTall);
    return g;
  };
  // The Browser (devices/dock.h: instruments, effects, presets, samples, favourites and tags): its books float on the bar, right
  // under the arrow that folds the devices
  WebGroup* gb = group(54);
  auto* smp = fShelfB = gb->add<ShelfButton>("Browser", [this] { if (onSamples) onSamples(); });
  smp->onFn = smp->isOpen = [this] { return cmdOn && cmdOn("view.browser"); };
  smp->heard = [this] { return fEngine && fEngine->previewing(); };
  smp->first = smp->stacked = smp->signLit = true;
  smp->captioned = true;
  smp->ink = 0xffcfd3db;
  smp->onInk = 0xff8fb8ff;
  smp->grow();
  smp->tip = "Browser: instruments, effects, presets, samples, the Stash, favourites and colour tags. Drop a clip here to stash it";
  // the assistant: a speech bubble with the main animal in it
  auto* ai = fAsk = bar->add<AskButton>([this] { if (runCmd) runCmd("help.assistant"); });
  ai->style = WebButton::Plain;
  ai->height(kBarTall);
  ai->tip = "Ask Axolotl, the assistant. A second press closes it";
  ai->onFn = [this] { return cmdOn && cmdOn("help.assistant"); };
  bar->gapL = bar->add<View>();
  bar->gapL->width(BottomBar::kTight);
  bar->gapL->shrink(0);
  // ---- the parts; the islands they stand on are set below, once all of them are there
  // capture and the keyboard piano
  WebGroup* gc = group(102);
  auto* cap = gc->add<CaptureButton>([this] { if (runCmd) runCmd("capture.window"); });
  fCapture = cap;
  cap->first = true;
  cap->grow();
  cap->tinted = true;
  cap->captioned = true;
  cap->menuMark = false;  // the tape runs to its edge
  cap->onFn = [this] { return cmdOn && cmdOn("capture.window"); };
  cap->tip = "Capture: the notes you just played, ready to become a clip. Right-click: what you played before, and the button's picture and place";
  cap->onRightClick = [this, cap] {
    MenuItem h;
    h.label = "What you played before…";
    h.run = [this] { if (runCmd) runCmd("capture.history"); };
    std::vector<MenuItem> m{h};
    addControlItems(m, "transport.capture");
    openBarMenu(cap, std::move(m));
  };
  // the computer's keys play notes, and the arrow beside it for the window with the keys
  WebGroup* gk = group(KeysPart::kMain + KeysPart::kArrow + 2);
  gk->bare = true;  // the part draws its face
  gk->card = 0;
  auto* kb = fKeysPart = gk->add<KeysPart>();
  kb->grow();
  kb->tip = "Computer keyboard piano";
  auto runs = [this](WebButton* b, const char* command, const char* tip) {
    b->onClick = [this, command] { if (runCmd) runCmd(command); frameStateChanged(); };
    b->onInk = 0xff4cc9f0;
    b->signLit = true;
    b->onFn = [this, command] { return cmdOn && cmdOn(command); };
    b->tip = tip;
    b->cmd = command;
  };
  fKeysLit = kb->play;
  runs(kb->play, "keyboard.play", "Keys play notes: on / off");
  runs(kb->win, "view.keyboard", "Keyboard piano window");
  kb->play->setText("Qwerty");
  kb->play->stacked = kb->play->captioned = true;
  fLocL = bar->add<LocatorLcd>(this, false);
  fLocR = bar->add<LocatorLcd>(this, true);
  fLocL->tip = "Loop start, and its song part. Drag up or down: whole bars. Right-click: loop a part of the song";
  fLocR->tip = "Loop end, and its song part. Drag up or down: whole bars. Right-click: loop a part of the song";
  for (LocatorLcd* l : {fLocL, fLocR}) { l->onMenu = [this, l](SkPoint at) { partsMenu(l, at); }; }
  // transport: Play and Stop are one button (pick TR6)
  WebGroup* gt = group(138);
  auto tset = [&](WebButton* b, float w, SkColor ink) {
    b->showText = false;  // the screen still writes "▶ Play" / "❚❚ Stop" into the play button's label
    b->outset = 1;        // the flat face is a point bigger than its place in the group (flatCell)
    b->width(w);
    b->height(kBarTall - 2);
    b->ink = ink;
    return b;
  };
  auto tbtn = [&](const Icon* ic, SkColor ink, std::function<void()> f) { return tset(gt->add<WebButton>("", ic, std::move(f)), 34, ink); };
  auto* home = tbtn(&kHome, 0xffc9ccd4, [this] { this->home(); });
  fHomeBtn = home;
  home->first = true;
  home->tip = "Go to start";
  home->cmd = "transport.home";
  auto* loop = fLoopSign = gt->add<LoopButton>([this] { loopKey(); });
  tset(loop, 34, 0xffc9ccd4);
  fLoopBtn = loop;
  loop->tip = "Loop the best bars at the playhead. Right-click: length, start, next best loop";
  loop->onRightClick = [this, loop] { loopMenu(loop); };
  loop->onHover = [this](bool in) { smartHint(in && smartLoopOn() && fSong && !fSong->loopOn ? smartBars() : -1); };
  loop->cmd = "transport.loop";
  // stopped: a green triangle. Playing: the square, dark on a green face. Stopped, pressed twice quickly: back to the start
  auto* playB = gt->add<PlayStop>(nullptr);
  tset(playB, 34, 0xff3ecf8e);
  playB->onClick = [this] { if (playing()) stopPress(); else pressPlay(); };
  fPlayBtn = playB;
  playB->litTop = 0xff3ecf8e;
  playB->onInk = 0xff06140d;
  fPlayStop = playB;
  playB->tip = "Play. While the song plays this is Stop. Right-click: the button's flash";
  playB->cmd = "transport.play";
  playB->onRightClick = [this, playB] { playMenu(playB); };
  playB->extra = [this](SkCanvas* c, const Ctx&, const SkRect& b) {
    if (fPlayFlash > 0) c->drawRRect(SkRRect::MakeRectXY(b.makeInset(0.5f, 0.5f), ctlCorner(4), ctlCorner(4)), fillP(SkColorSetARGB((int)((calmFlash ? 50 : 150) * fPlayFlash), 255, 255, 255)));
  };
  auto* recB = fRecLit = gt->add<RecordButton>(&kRec, [this] { if (runCmd) runCmd("transport.record"); });
  tset(recB, 34, 0xffff5a5a);
  recB->onFn = [this] { return cmdOn && cmdOn("transport.record"); };
  recB->cmd = "transport.record";
  recB->tip = "Record: onto the armed tracks, or the selected one. With the loop on, every pass is a take. Right-click: punch, quantize, takes, this computer's sound";
  recB->onRightClick = [this, recB] { recordMenu(recB); };
  fRecordB = recB;
  // tempo with the metronome in it (pick BP5), position, time
  auto* tbox = bar->add<TempoBox>();
  auto* click = tbox->add<MetroButton>([this] { if (runCmd) runCmd("transport.metronome"); frameStateChanged(); });
  fMetro = click;
  click->height(kBarTall);
  click->onFn = [this] { return cmdOn && cmdOn("transport.metronome"); };
  click->tip = "Metronome. Its arm swings in time while the song plays. Right-click: volume, sound, count-in, tap tempo and the advanced settings";
  click->cmd = "transport.metronome";
  click->onRightClick = [this] { toggleMetroPop(); };
  auto* tempo = tbox->add<TempoLcd>();
  fTempo = tempo;
  tempo->boxed = true;
  fTempo->onChange = [this](double v) { setBpm(v); };
  tempo->onGrab = [this] { fTempoGrab = fBeat; if (fSong) fSong->endGesture(); };
  tempo->onDrop = [this] {
    fTempoGrab = -1;
    if (!fSong) return;
    fSong->endGesture();
    fTempo->setValue(tempoShown(fBeat));
  };
  fTempo->tip = "Tempo. − and +: next whole BPM. Drag the whole number or the decimals, or double-click to type. Right-click: tap tempo, tempo changes, time signature, song swing, skip a part";
  tempo->onMenu = [this](SkPoint) {
    std::vector<MenuItem> m;
    if (fSong) {
      // Tap tempo, the simple way (Ilja, 24 Dec 2026): the row stays open and every click on it is a tap; the tempo
      // beside it shows what the taps gave. No window of its own. The metronome's menu has the same as a pad.
      MenuItem tap;
      tap.label = "Tap tempo";
      tap.sub = "Click in time";
      tap.keep = true;
      tap.shortcut = "=transport.tapTempo";
      tap.run = [this] { if (runCmd) runCmd("transport.tapTempo"); };
      m.push_back(std::move(tap));
      MenuItem l0; l0.label = "-"; m.push_back(l0);
      for (auto& i : tempoItems(fBeat)) m.push_back(std::move(i));
      MenuItem sw;  // one swing for the song: the arpeggiators and the drums the assistant writes follow it
      sw.label = "Song Swing";
      const double now = fm::scene::songSwing(fSong->store().root());
      static const std::pair<int, const char*> kSwings[] = {{50, "Straight"}, {54, "54 %"}, {58, "58 %"}, {62, "62 %"}, {66, "66 % Triplet"}, {70, "70 %"}, {75, "75 %"}};
      for (auto& [pct, name] : kSwings) {
        MenuItem i;
        i.label = name;
        i.check = true;
        i.checked = std::lround(now) == pct;
        i.run = [this, p = pct] { if (fSong) fSong->setSwing(p); };
        sw.kids.push_back(std::move(i));
      }
      sw.value = now > 50 ? std::to_string(std::lround(now)) + " %" : std::string("Straight");
      m.push_back(std::move(sw));
      std::vector<MenuItem> k = skipItems();
      if (!k.empty()) { MenuItem l; l.label = "-"; m.push_back(l); for (auto& i : k) m.push_back(std::move(i)); }
    }
    addControlItems(m, "transport.tempo");
    versionsFirst(m, {{"arrange.tempoShows", "Tempo shows"}});
    openBarMenu(fTempo, std::move(m));  // beside the bar, never over the number: tapping shows there
  };
  fClock = bar->add<ArrClock>();
  fClock->tip = "Position and time (T+). Right-click: how the time is shown";
  fClock->onMenu = [this](SkPoint at) {
    std::vector<MenuItem> m;
    const bool full = fClock->timeShows() == ArrClock::Time::Played;  // the other versions write minutes and seconds
    if (full) {
      MenuItem h;
      h.label = "Time clock shows";
      h.head = true;
      m.push_back(h);
    }
    static const char* const kinds[][2] = {{"hms", "Hours, minutes, seconds.milliseconds"}, {"ms", "Minutes and seconds.milliseconds"}, {"tc", "Timecode, 30 frames a second"}};
    if (full) for (auto& k : kinds) {
      MenuItem i;
      i.label = k[1];
      i.check = true;
      i.checked = fClock->format() == k[0];
      i.run = [this, f = std::string(k[0])] { if (onClockFormat) onClockFormat(f); else setClockFormat(f); };
      m.push_back(std::move(i));
    }
    addControlItems(m, "transport.clock");
    versionsFirst(m, {{"arrange.barShows", "Bar counter shows"}, {"arrange.timeShows", "Time shows"}});
    openMenu(*window(), std::move(m), at);
  };
  fClock->onBar = [this] { askBar(); };
  fClock->onBeat = [this](int beat, int of) { static_cast<TempoLcd*>(fTempo)->beatAt(beat, of); };
  bar->gapR = bar->add<View>();
  bar->gapR->grow();
  bar->gapR->minWidth(BottomBar::kTight);
  // Back to automation, Record automation and an arrow for how it writes. Back is there only while a lane is off because its
  // knob was moved by hand.
  auto* ga = bar->add<AutoPill>();
  fAutoGroup = ga;
  auto* back = ga->back = ga->add<WebButton>("Back", &kBackAuto, [this] { backToAutomation(); });
  fBackBtn = back;
  back->stacked = true;
  back->onFn = [] { return true; };  // it only shows while it has something to bring back
  back->litTop = 0xffffaa3c;
  back->ink = back->onInk = back->textInk = 0xff17120a;
  auto* ar = ga->arm = ga->add<AutoButton>("Auto", [this] { setAutoRec(autoRec == AutoRec::Off ? autoMode : AutoRec::Off); });
  fRecBtn = ar;
  ar->stacked = true;
  ar->ink = 0xffdcdee6;
  ar->onInk = ar->signOn = 0xffffffff;  // colour: white on the red of Record in every theme
  ar->litTop = 0xffd8404a;              // colour: the name litColor knows Record by
  // red: every control moved while the song plays is written down (Ilja, 25 Dec 2026)
  ar->tip = "Record automation while playing. Right-click for modes and Touch return time";
  ar->onRightClick = [this, ar] {
    std::vector<MenuItem> items = autoMenuItems();
    addControlItems(items, "track.recordAutomation");
    openBarMenu(ar, std::move(items));
  };
  auto* am = ga->mode = ga->add<ArrowButton>();
  fAutoMode = am;
  am->showText = false;
  am->ink = 0xffc9ccd4;
  am->tip = "Automation mode: Write, Touch, Latch or Trim";
  am->onClick = [this, am] { openBarMenu(am, autoMenuItems()); };
  ga->lanesOff = [this] { return fSong ? std::max(0, fLanesOff) : 0; };
  ga->userHides = [this](const char* id) { return pref && pref(std::string("ui.hide.") + id) == "1"; };
  ga->resized = [bar] { bar->relayout(); };
  fAutoSync = [ga](bool force) { ga->sync(force); };
  // the Mixer: the level of every track and of the master, and their faders under the pointer
  WebGroup* gx = group(72);
  auto* mx = gx->add<MixerButton>(this, [this] { toggleMixer(); });
  mx->onRightClick = [this] { toggleMasterPop(); };
  fMixerBtn = mx;
  mx->menuMark = false;  // its corner is the master's level
  mx->first = true;
  mx->grow();
  mx->textInk = 0xffdcdee6;
  mx->onInk = 0xff8fb8ff;
  mx->captioned = true;
  mx->cmd = "view.mixer";
  mx->tip = "Show / hide the Mixer. Right-click: the master volume. Scroll: turn it up or down";
  // the master's loudness: a button of its own
  WebGroup* gl = group(48);
  bar->linkA = gx;
  bar->linkB = gl;
  auto* lb = gl->add<LoudButton>(loud, [this] { toggleLoudness(); });
  fLoudBtn = lb;
  lb->onRightClick = [this, lb] {
    std::vector<MenuItem> m = loud.targetMenu();
    addControlItems(m, "transport.loudness");
    versionsFirst(m, {{"arrange.loudShows", "LUFS shows"}});
    openBarMenu(lb, std::move(m));
  };
  lb->first = true;
  lb->captioned = true;
  lb->grow();
  fCpu = bar->add<CpuMeter>();
  fCpu->tip = "CPU: how busy 421Thalamus is. Near 100 % sound breaks up. Click: CPU and frame box. Right-click: the heaviest tracks and related settings";
  fCpu->onClick = [this] { if (runCmd) runCmd("view.cpu"); };
  lb->menuMark = fCpu->menuMark = false;  // plain text on the bar: no corner marks beside it, the tips name the right-click
  fCpu->onRightClick = [this] { cpuMenu(); };
  // MIDI In / Out Display: there while a MIDI device is on (AppCore says so), its switch is view.midiio
  fMidiLights = bar->add<MidiLights>();
  fMidiLights->tip = "MIDI In / Out: lights when MIDI comes in or goes out. Click: Controllers and MIDI mappings";
  fMidiLights->onClick = [this] { if (runCmd) runCmd("ctl.mappings"); };
  fLinkSign = bar->add<LinkSign>();
  fLinkSign->tip = "Ableton Link: how many others play in time with you. Yellow: Play waits for the bar. Click: its window";
  fLinkSign->onClick = [this] { if (runCmd) runCmd("link.panel"); };
  // the master's spectrum, small and live: a click opens the analyser (Ilja's pick, 27 Dec 2026)
  auto* mini = fSpecMini = bar->add<AnaMini>(analysers, [this] { miniSpectrum(); });
  mini->tip = "Spectrum of the Master, live. Click: the analyser, large and over everything";
  mini->cmd = "view.spectrum";
  // ---- the second row (pick SH5): it comes up beside the bar's middle while the pointer rests on its grip, and stays after
  // a click on the grip. It holds what a narrow window has no room for and, as a Settings choice, the three switches below.
  fShelfOwn = std::make_unique<BarShelf>();
  fShelf = static_cast<BarShelf*>(fShelfOwn.get());
  auto* grip = fShelfGrip = outer->add<ShelfGrip>();
  grip->onClick = [this] { fShelf->pinned = !fShelf->pinned; openShelf(fShelf->pinned); };
  grip->placeNow(SkRect::MakeXYWH(0, 0, ShelfGrip::kW, ShelfGrip::kTall));
  // Spectrum and Low latency mode: not on the bar until the user puts them there (Low latency comes with Live by itself; Ilja,
  // 28 Dec 2026). Settings > Look can send them to the second row.
  WebGroup* gs = group(60);
  auto dress = [](WebButton* b, float w) {
    b->stacked = true;
    b->width(w);
    b->height(kBarTall - 2);
    b->ink = 0xffaeb3bf;
    b->onInk = 0xff8fb8ff;
    b->signLit = true;
    return b;
  };
  auto chip = [&](const char* text, const Icon* ic, float w, std::function<void()> f) { return dress(gs->add<WebButton>(text, ic, std::move(f)), w); };
  auto* sp = chip("Spectrum", &kSpectrumIcon, 30, [this] { toggleSpectrum(); });
  fSpecBtn = sp;
  sp->first = true;
  sp->onFn = [this] { return analysers.isOpen(); };
  sp->tip = "Spectrum: a see-through spectrum of the master (and selected track) over everything. Also in the Map's menu";
  fBolt = gs->add<BoltButton>("Low latency", nullptr);
  auto* lat = dress(fBolt, 30);
  fLatBtn = lat;
  lat->menuMark = false;  // its name takes the corner; the tip tells of the right-click
  lat->tip = "Low latency mode, for playing live: a simpler arrangement, meters at full speed. Right-click: when it acts, buffer size, reduced latency when monitoring";
  lat->onClick = [this] { setLatency(latency == 0 ? 2 : 0); };
  lat->onRightClick = [this, lat] {
    std::vector<MenuItem> items = latencyMenu();
    addControlItems(items, "transport.latency");
    openBarMenu(lat, std::move(items));
  };
  // Live, all the way on the right and red while it is on (Ilja, 28 Dec 2026). Low latency goes with it; its right-click has that alone
  WebGroup* gv = nullptr;
  if (partsLive) {
    gv = group(52);
    auto* lv = gv->add<LiveButton>([this] { if (runCmd) runCmd("live.ready"); });  // first the ready check (core/ready_check.h)
    fLiveBtn = lv;
    lv->first = true;
    lv->grow();
    lv->quick = [this] { return latencyActive(); };
    lv->cmd = "live.on";
    lv->tip = "Live: this part goes round until you choose another, by click or number key. Low latency comes on with it. Right-click: Low latency alone, when a part takes over, and what the screen does";
    lv->onRightClick = [this, lv] {
      std::vector<MenuItem> items = liveItems();
      addLiveLatency(items);
      addControlItems(items, "transport.live");
      openBarMenu(lv, std::move(items));
    };
  }
  // on the bar, or in the second row: there while the setting says so, or while a narrow window has no room for them
  fChips = [this, bar, gs] {
    const bool row = fShelfTab || fChipsFolded;
    View* to = row ? fShelf->tray() : static_cast<View*>(bar);
    View* from = gs->parent();
    if (from != to) {
      if (row && pref && fRows.empty()) orderControls();  // the bar's order as built, before a part leaves it
      if (std::unique_ptr<View> own = from->takeChild(gs)) to->addChild(std::move(own));
      if (row) {  // first in the row
        std::vector<View*> order{gs};
        for (auto& k : to->children()) if (k.get() != gs) order.push_back(k.get());
        to->orderChildren(order);
      } else {    // back at its place
        std::vector<View*> order;
        for (View* v : fBarBuilt) if (v->parent() == bar) order.push_back(v);
        bar->orderChildren(order);
        if (pref) orderControls();
      }
      bar->relayout();
    }
    placeBarParts();
  };
  // ---- the Map's tab (picks MP1, then MT1 of 24 Dec): grown out of the bar's edge; its menu says where the Map sits
  auto* mh = fMapHandle = newDock(nullptr).tab;
  mh->cmd = "view.map";
  // ---- a narrow window: these take their small form or go to the second row, one after the other, until the bar fits
  const size_t mixFold = 4;  // its place in the list below
  auto fit = [bar, mx, gx, mixFold] {
    gx->width(mx->room() + 2);
    if (mixFold < bar->folds.size()) bar->folds[mixFold].saves = mx->room(false) - mx->room(true);  // each look has its own width
  };
  fMixerPair = [fit, ga] { fit(); ga->sync(true); };
  // to the second row and back; Capture is the last to go (Ilja: it stays visible while there is room)
  auto stow = [this, bar](std::vector<View*> vs) {
    return [this, bar, vs](bool on) {
      if (on && pref && fRows.empty()) orderControls();  // the bar's order as built, before a part leaves it
      View* from = on ? (View*)bar : fShelf->tray();
      View* to = on ? fShelf->tray() : (View*)bar;
      for (View* v : vs)
        if (v->parent() == from) if (std::unique_ptr<View> own = from->takeChild(v)) to->addChild(std::move(own));
      if (on) return;
      std::vector<View*> order;  // back at its place
      for (View* v : fBarBuilt) if (v->parent() == bar) order.push_back(v);
      bar->orderChildren(order);
      if (pref) orderControls();
    };
  };
  auto away = [&](std::vector<View*> vs) { bar->folds.push_back({0, stow(vs), vs}); };
  away({mini});
  bar->folds.push_back({0, [this](bool on) { fChipsFolded = on; fChips(); }, {gs}});
  away({fMidiLights});
  away({fLinkSign});
  bar->folds.push_back({0, [mx, fit](bool on) { mx->small = on; fit(); }});
  fit();
  fLoopFold = bar->folds.size();
  bar->folds.push_back({0, [this](bool on) { fLocL->setNarrow(on); }});
  away({fLocL, fLocR});
  away({fCpu});
  away({gl});
  away({gk});
  away({gc});
  // ---- the groups as they come (Ilja's pick, 28 Dec 2026). "Move the buttons" puts a part anywhere else
  std::vector<View*> built{gb, gx, gl, gk, gc, bar->gapL, gt, ga, tbox, fClock, fLocL, fLocR, bar->gapR, ai, fLinkSign, fMidiLights, mini, gs, fCpu};
  if (gv) built.push_back(gv);
  bar->orderChildren(built);
  bar->groups = {{gb, gx, gl}, {gk, gc}, {gt}, {ga}, {tbox, fClock}, {fLocL, fLocR}, {ai, fLinkSign, fMidiLights, mini, gs, fCpu}, {gv}};
  for (auto& k : bar->children()) fBarBuilt.push_back(k.get());
  // what can be hidden and renamed, by the old app's names (bar_menus.cpp)
  barControl("top.samples", "Browser button", smp, 52, false, smp, true);
  barControl("transport.assistant", "Engineers button", ai, AskButton::kW, false, ai);
  barControl("transport.locatorLeft", "left locator", fLocL, LocatorLcd::kFlatW);
  barControl("transport.locatorRight", "right locator", fLocR, LocatorLcd::kFlatW);
  barControl("transport.home", "Go to start button", home, 34, false, home, true);
  barControl("transport.loop", "Loop button", loop, 34, false, loop, true);
  barControl("transport.play", "Play and Stop button", playB, 34, false, playB, true);
  barControl("transport.record", "Record button", recB, 34, true, recB, true);
  barControl("transport.capture", "Capture button", cap, 100, false, cap, true);
  barControl("transport.keyboard", "Keyboard piano button", kb, KeysPart::kMain + KeysPart::kArrow, false, nullptr, true);
  for (WebButton* b : {(WebButton*)kb->play, kb->win}) {
    b->menuMark = false;
    b->onRightClick = [this, b] { barRightClick(b, "transport.keyboard"); };
  }
  // The Spectrum has its own button in the Map's corner (Ilja, 24 Dec 2026: "too
  // much out in the open" on the bar). Customise the buttons can put the Spectrum on the bar.
  // the two stand in one box, which moves as a button group does (and so can be put on another island)
  barControl("transport.metronome", "Metronome button", click, 26, false, click, true);
  barControl("transport.tempo", "tempo box", fTempo, 92, false, nullptr, true);
  barControl("transport.mixer", "Mixer button", mx, 70, false, mx, true);
  barControl("transport.midi", "MIDI In / Out lights", fMidiLights, MidiLights::kW, false, fMidiLights);
  barControl("transport.link", "Ableton Link sign", fLinkSign, LinkSign::kW, false, fLinkSign);
  barControl("transport.performance", "performance meter", fCpu, CpuMeter::kW, true, fCpu);
  barControl("transport.clock", "position and clock", fClock, ArrClock::kW);
  barControl("top.backToAutomation", "Back to automation button", back, AutoPill::kBack, false, back, true);
  barControl("track.recordAutomation", "Record automation button", ar, AutoPill::kArm + AutoPill::kArrow, false, ar, true);
  barControl("transport.spectrum", "Spectrum button", sp, 30, false, sp, true);
  barControl("transport.spectrumMini", "small spectrum", mini, AnaMini::kW, false, mini);
  barControl("transport.latency", "Low latency mode button", lat, 30, false, lat, true);
  if (partsLive) barControl("transport.live", "Live button", fLiveBtn, 50, false, fLiveBtn, true);
  barControl("transport.map", "Map handle", mh, MapHandle::kW);
  barControl("transport.loudness", "loudness box", lb, 46, true, nullptr, true);
  for (auto& k : fBarControls) if (k.id == "transport.play" || k.id == "top.backToAutomation" || k.id == "track.recordAutomation" || k.id == "transport.latency" || k.id == "transport.spectrum" || k.id == "transport.live" || k.id == "transport.spectrumMini" || k.id == "transport.assistant") k.rename = false;  // their text is a state, or the very small name under an icon
  for (auto& k : fBarControls) if (k.id == "transport.spectrum" || k.id == "transport.spectrumMini" || k.id == "transport.latency") { k.off = true; k.view->setHidden(true); if (k.id != "transport.spectrumMini") k.wordy = k.id == "transport.latency" ? 64 : 50; }
  for (auto& k : fBarControls) if (k.id == "transport.midi" || k.id == "transport.link" || k.id == "transport.performance" || k.id == "transport.spectrumMini") k.plain = true;
  for (auto& k : fBarControls) if (k.id == "transport.midi" || k.id == "transport.link") { k.gone = true; k.rename = false; k.view->setHidden(true); }  // until a MIDI device is on
  gs->setHidden(true);
  lat->first = true;
  ga->sync(true);
  // the Map
  fMap = h->add<ArrMapPanel>(this);
  fDocks[0]->map = fMap;
  fOverview = fMap->song();
  listMaps();
  // its edge, dragged far past its smallest size and let go there: it hides (pick MR1)
  fMap->onHideDrag = [this] { if (mapShown()) toggleMap(); };
  analysers.miniShown = [this] { return fSpecMini->seen(); };
  analysers.onMini = [this] { fSpecMini->invalidate(); };
  analysers.opened = [this] { fSpecBtn->invalidate(); fSpecMini->invalidate(); for (ArrMapPanel* m : fMaps) m->specButton()->invalidate(); };
  fBottom = h;
  analysers.window = [this] { return window(); };
  analysers.engine = [this] { return fEngine.get(); };
  analysers.wakeUp = [this] { animate(); };
  viz.window = analysers.window;
  viz.wakeUp = analysers.wakeUp;
  // "let's have the spectrum button in the Map's menu" (Ilja, 23 Dec 2026)
  viz.panelItems = [this](std::vector<MenuItem>& o) {
    MenuItem m;
    m.label = "Analyser";
    m.sub = "Master and selected track";
    m.check = true;
    m.checked = analysers.isOpen();
    m.run = [this] { toggleSpectrum(); };
    o.push_back(std::move(m));
  };
  auto track = [this](const std::string& id) -> const song::Track* {
    if (fSong) for (auto& t : fSong->tracks) if (t.id == id) return &t;
    return nullptr;
  };
  analysers.tracks = [this] { std::vector<std::string> o; if (fSong) for (auto& t : fSong->tracks) o.push_back(t.id); return o; };
  analysers.trackName = [track](const std::string& id) { auto* t = track(id); return t ? t->name : std::string(); };
  analysers.trackColor = [track](const std::string& id) { auto* t = track(id); return t ? t->color : SkColor(0xff4cc9f0); };
  fBottomOwn = std::move(holder);
}

void ArrangeScreen::mixerLook(const std::string& id) {
  auto* b = static_cast<MixerButton*>(fMixerBtn);
  b->setLook(MixerButton::lookOf(id));
  mixerFadersSync();
  fMixerPair();
  b->invalidate();
  if (fTransport) fTransport->relayout();
}

void ArrangeScreen::mixerColours(const std::string& id) { static_cast<MixerButton*>(fMixerBtn)->setColours(MixerButton::coloursOf(id)); }

void ArrangeScreen::mixerFader(int track, float pos) {
  if (!fSong || track >= (int)fSong->tracks.size()) return;
  fFaderLive[track] = pos;
  const int n = (int)fSong->tracks.size();
  if (track >= 0) fFaderLast[n <= 3 ? track : track * 3 / n] = fSong->tracks[(size_t)track].id;
  mixerFadersSync();
}

void ArrangeScreen::mixerFaderDone() {
  fFaderLive.clear();
  mixerFadersSync();
}

// Each slider is a third of the tracks in their order: the one whose fader was moved last, else the first that is no group.
int ArrangeScreen::faderTrack(int slider) const {
  if (!fSong) return -1;
  const int n = (int)fSong->tracks.size();
  int first = -1, single = -1;
  for (int t = 0; t < n; ++t) {
    if ((n <= 3 ? t : t * 3 / n) != slider) continue;
    const song::Track& k = fSong->tracks[(size_t)t];
    if (k.id == fFaderLast[slider]) return t;
    if (first < 0) first = t;
    if (single < 0 && !k.group && !k.bus) single = t;
  }
  return single >= 0 ? single : first;
}

// The Mixer button's three sliders stand where the faders stand; the master's fader takes all of them with it.
void ArrangeScreen::mixerFadersSync() {
  if (!fMixerBtn || !fSong || (fMixer && fMixer->blind())) return;  // a Blind test: the faders must not tell which mix is on
  const int n = (int)fSong->tracks.size();
  // a volume turned anywhere else (a track's header, a controller) is a fader that was moved, too
  int moved = -1, many = (int)fFaderSeen.size() == n ? 0 : 2;
  fFaderSeen.resize((size_t)n);
  for (int t = 0; t < n; ++t) {
    const song::Track& k = fSong->tracks[(size_t)t];
    auto& s = fFaderSeen[(size_t)t];
    if (s.first != k.id) s = {k.id, k.vol}, many = 2;
    else if (s.second != k.vol) s.second = k.vol, moved = t, ++many;
  }
  if (many == 1) fFaderLast[n <= 3 ? moved : moved * 3 / n] = fSong->tracks[(size_t)moved].id;
  auto live = [this](int t, double gain) { const auto it = fFaderLive.find(t); return it == fFaderLive.end() ? gain : 2.0 * it->second * it->second; };
  const double db = mixValue("ms", fSong->masterDb);
  const double master = live(-1, db <= -60 ? 0 : std::pow(10, db / 20));
  float pos[3];
  for (int i = 0; i < 3; ++i) {
    const int t = faderTrack(i);
    if (t < 0) { pos[i] = faderPos(master); continue; }
    const song::Track& k = fSong->tracks[(size_t)t];
    pos[i] = faderPos(live(t, mixValue("t:" + k.id + ":vol", k.vol)) * master);
  }
  auto* button = static_cast<MixerButton*>(fMixerBtn);
  button->faders(pos);
  // the Skyline's quiet faders, in the tracks' order
  const int cols = std::min(n, MixerButton::kMarks);
  std::vector<MixerButton::Mark> marks;
  marks.reserve((size_t)cols);
  for (int i = 0; i < cols; ++i) {
    const int t = (i * n + cols - 1) / cols;
    const song::Track& k = fSong->tracks[(size_t)t];
    marks.push_back({faderPos(live(t, mixValue("t:" + k.id + ":vol", k.vol))), k.color});
  }
  button->marks(std::move(marks), faderPos(master));
}

void ArrangeScreen::captureChanged() {
  fCapture->refresh();
  uint32_t keys = 0;
  if (heldNotes) for (int p : heldNotes()) keys |= KeysButton::keyOf(p);
  fKeysLit->hold(keys);
}

SkRect ArrangeScreen::keysButton() const {
  for (const View* v = fKeysPart; v; v = v->parent()) if (v->hidden()) return SkRect::MakeEmpty();
  return fKeysPart ? fKeysPart->windowPlace() : SkRect::MakeEmpty();
}

// right-click on the loop's start or end: every part of the song, the looped one ticked
void ArrangeScreen::partsMenu(LocatorLcd* l, SkPoint at) {
  std::vector<MenuItem> m;
  if (fSong && !fSong->sections.empty()) {
    MenuItem h;
    h.label = "Loop a part of song";
    h.head = true;
    m.push_back(h);
    std::vector<int> order(fSong->sections.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = (int)i;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return fSong->sections[a].start < fSong->sections[b].start; });
    for (int i : order) {
      const song::Section& s = fSong->sections[i];
      MenuItem k;
      k.label = s.name;
      k.shortcut = "bar " + std::to_string(fSong->sigs.pos(s.start + 1e-6).bar + 1);
      k.check = true;
      k.checked = sectionLooped(i);
      k.icon = [col = s.color](SkCanvas* c, SkPoint p, SkColor) { c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(p.x() - 5, p.y() - 5, 10, 10), 3, 3), fillP(col)); };
      k.run = [this, i] { loopSection(i); };
      m.push_back(std::move(k));
    }
  }
  if (fSong && !fSong->loops.empty()) {
    m.push_back({"Kept loops"});
    m.back().head = true;
    for (int i = 0; i < (int)fSong->loops.size(); ++i) {
      const song::KeptLoop& l = fSong->loops[(size_t)i];
      MenuItem k{l.name, [this, id = l.id] { loopKept(id); }, "bar " + std::to_string(fSong->sigs.pos(l.a + 1e-6).bar + 1)};
      k.check = true;
      k.checked = fSong->loopOn && keptIsLoop(this, i);
      m.push_back(std::move(k));
    }
  }
  m.push_back({"Keep loop…", [this] { nameLoop(); }, "=loop.keep"});
  MenuItem row;
  row.label = "Song parts";
  row.sub = "Name and colour intro, drop, break";
  row.check = true;
  row.checked = cmdOn && cmdOn("view.sections");
  row.run = [this] { if (runCmd) runCmd("view.sections"); };
  m.push_back(std::move(row));
  addControlItems(m, controlAt(l));
  versionsFirst(m, {{"arrange.loopShows", "Loop shows"}});
  openMenu(*window(), std::move(m), at);
}

void ArrangeScreen::toggleLoudness() {
  if (Window* w = window()) LoudWindow::toggle(*w, loud, fBottom && !fBottom->hidden() ? fLoudBtn : nullptr, [this] { analysers.show(); });
}

void ArrangeScreen::webShows(bool runs, bool open, bool allowed, float volume) {
  if (!fWebBtn) return;
  if (webOpen != open) { webOpen = open; fWebBtn->invalidate(); }
  fWebBtn->setEnabled(allowed);
  if (std::abs(fWebVolume->value() - volume) > .001f) fWebVolume->setValue(volume);
  if (fWebVolume->hidden() == runs) { fWebVolume->setHidden(!runs); fTopBar->relayout(); }
}

void ArrangeScreen::levelSpectrum(int track) {
  if (!fSong || track >= (int)fSong->tracks.size()) return;
  if (track < 0) analysers.showOf({"@master"});
  else analysers.showOf({"@master", fSong->tracks[(size_t)track].id});
}

void ArrangeScreen::miniSpectrum() {
  Window* w = window();
  const bool flows = w && !Tween::instant;
  if (fAnaGenie) fAnaGenie->stop();
  auto floating = [this]() -> AnalyserView* {
    AnalyserView* v = analysers.list().empty() ? nullptr : analysers.view(analysers.list()[0]->id);
    return v && v->floating() ? v : nullptr;
  };
  AnalyserView* v = floating();
  const bool was = analysers.isOpen();
  auto grow = [&](AnalyserView* a, bool in) {
    if (!flows || !a) return;
    if (!fAnaGenie) fAnaGenie = add<Genie>(Genie::Times{0.16, 0.2, 0.06});
    sk_sp<SkPicture> pic = w->picture(a);  // lays it out first
    fAnaGenie->start(a, pic, a->winRect(), fSpecMini->winRect(), in);
  };
  if (was) grow(v, true);
  toggleSpectrum();
  analysers.settle();
  if (!was) grow(floating(), false);
}

void ArrangeScreen::toggleSpectrum() {
  const bool sel = fSong && selTrack >= 0 && selTrack < (int)fSong->tracks.size();
  analysers.toggle(sel ? fSong->tracks[(size_t)selTrack].id : "");
}

void ArrangeScreen::showTopBar(bool on) {
  if (!fTopBar || fTopBar->hidden() == !on) return;
  fTopBar->setHidden(!on);
  placeTopRow();
}

void ArrangeScreen::setWindowRoom(float left, float right, float minH) {
  fTopLeft->width(left);
  fTopRight->width(right);
  fTopRow->height(std::max(27.f, minH));
  fTopRoom = left > 0 || right > 0;
  placeTopRow();
}

void ArrangeScreen::placeTopRow() {
  const bool bar = !fTopBar->hidden();
  fTopRow->setHidden(!bar && !fTopRoom);  // Focus: only the window's buttons and the song's name are left
  fTopName->setHidden(bar);
  relayout();
}

void ArrangeScreen::buildTopSlot() { fTopSlot = add<FloatHolder>(); }

void ArrangeScreen::placeFloats() {
  fSongOv->place();
  if (fPiano) fPiano->roomChanged(fTimeline->winRect().width());
  autoPlace();
  if (!fFoot) return;
  setFoot(fFoot->place(hidden() ? nullptr : this));
  placeBarParts();
}

void ArrangeScreen::setSideRoom(float w, bool right) {
  View* body = fSideV->parent();  // its children stand from right to left
  if (w > 0 && right != (body->children().front().get() == fSideV)) {
    std::vector<View*> o;
    if (right) o.push_back(fSideV);
    for (auto& k : body->children()) if (k.get() != fSideV) o.push_back(k.get());
    if (!right) o.push_back(fSideV);
    body->orderChildren(o);
    relayout();
  }
  if ((w > 0) == !fSideV->hidden() && (w <= 0 || w == fSideV->frame().width())) return;
  fSideV->width(w).setHidden(w <= 0);
  relayout();
}

void ArrangeScreen::setFoot(float h) {
  fFootH = h;
  for (auto& d : fDocks) mapUnder(*d);
  for (View* v : {(View*)this, fSideV, fLeftV->parent()->parent()->parent(), fLeftV->parent()->parent(), fLeftV->parent(), fLeftV, fMapSlot[0], fMapSlot[1], (View*)fClipsV, (View*)fClipsV->canvas(), (View*)fSongOv, fTools, fModeTools}) v->setUnder(h);
  // scrolled up, the track headers and the buttons on them stop at the ruler and its rows and go under them (Ilja, 2 Jan 2027)
  for (View* v : {(View*)fHeaders, fHeaders->parent(), fTrackCables->parent(), fHeadTools}) v->setUnder(h);
  // sideways the arrangement goes on behind the tracks, to the window's edge
  const float w = fRightV->hidden() ? 0 : fLeftV->frame().width() + fLineV->frame().width() + (fClipDials->hidden() ? 0 : fClipDials->frame().width()), l = fHdrRight ? 0 : w, r = w - l;
  for (View* v : {fRightV, (View*)fTimeline, (View*)fRangeBox, fTimeline->parent(), fAutoHold}) if (v) v->setUnder(h, l, r);
  for (View* v : {(View*)fLiveRow, (View*)fRuler, (View*)fTempoRow, (View*)sectionRow, (View*)chordRow, arcRow, (View*)filmRow, (View*)fLive}) v->setUnder(0, l, r);
}

void ArrangeScreen::setHeadersRight(bool on) {
  if (on == fHdrRight) return;
  fHdrRight = on;
  View* body = fLeftV->parent();
  YGNodeStyleSetFlexDirection(body->node(), on ? YGFlexDirectionRow : YGFlexDirectionRowReverse);
  placeHeads();
  fModeTools->justify(on ? 2 : 0);  // over the empty end of the ruler, not over bar 1
  fClipsV->modesRight(on);
  body->relayout();
  body->invalidate();
}

void ArrangeScreen::frameStateChanged() {
  if (fTopBar) fTopBar->invalidate();
  if (fTransport) fTransport->invalidate();
  if (fRecBtn) fRecBtn->setText(autoRec == AutoRec::Off ? "Auto" : autoRec == AutoRec::Trim ? "Trim" : "Writing");
  if (fAutoMode) fAutoMode->setText(autoModeName(autoMode));
  if (fAutoSync) fAutoSync(false);
  if (fSong && monitorHears) {  // an Auto input monitor lights and goes out with play and stop: drawn again only then
    std::string heard;
    for (size_t k = 0; k < fSong->tracks.size(); ++k) heard += monitorHears((int)k) ? '1' : '0';
    if (heard != fHeard) {
      fHeard = heard;
      if (fHeaders) fHeaders->invalidate();
      if (onHeard) onHeard();
    }
  }
  if (onState) onState();
}

void ArrangeScreen::setClockFormat(const std::string& f) {
  fClock->setFormat(f);
  fClock->set(fBeat, fSong.get());
}

}  // namespace fn::ui
