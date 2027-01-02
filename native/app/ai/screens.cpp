// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 15): the screens of analysis and AI: Assistant (the animal team's chat), Generate, Split into
// stems, Sample listening, Cortex models, Check my mix. Floating panels in the window's layers, built from the stage 4
// widgets; long work runs as jobs and reports back through the pump (no timer, loop or canvas of their own).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <thread>

#include "ai/speak_button.h"
#include "ai/ai.h"
#include "ai/limits.h"
#include "ai/chat_parts.h"
#include "core/safe_text.h"
#include "ai/studio.h"
#include "ai/unmix.h"
#include "core/ui/widgets.h"
#include "frame/axolotl.h"
#include "frame/frame.h"
#include "frame/settings_look.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkRRect.h"
#include "include/core/SkImage.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradientShader.h"
#include "core/ui/anim.h"
#include "core/ui/label_text.h"
#include "core/ui/live_sign.h"
#include "core/ui/win_tab.h"
#include "ai/find.h"
#include "ai/team.h"
#include "arrange/draw_util.h"
#include "arrange/animals.h"
#include "core/ui/soon.h"
#include "song/song.h"
#include "song/song_key.h"
#include "yoga/Yoga.h"

namespace fs = std::filesystem;

namespace fn::ai {

using ui::Box;
using ui::Button;
using ui::Label;
using ui::ScrollView;
using ui::View;
using ui::Window;

namespace {

std::string f1(double v) { char b[32]; std::snprintf(b, sizeof b, "%.1f", v); return b; }
std::string U8(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }

// a floating panel: title row with ✕, Escape closes
class Panel : public Box {
 public:
  Panel(float w, const std::string& title, SkColor bg = 0) : Box(Box::Panel2, 8, true), fBg(bg) {
    width(w).padding(12).gap(8);
    outset = 14;
    View* head = add<View>();
    head->row().alignItems(1).gap(8);
    fHead = head->add<View>();
    fHead->row().alignItems(1).gap(8).grow().shrink(1);
    ui::addWinTab(this, head, title, {}, [this] { return own ? own() : std::vector<ui::MenuItem>{}; });
  }
  View* head() const { return fHead; }  // what a window adds to its first row
  std::function<std::vector<ui::MenuItem>()> own;  // its own entries of the gear's menu
  // for work that reports back later: expired once this panel is gone. The address alone is not enough, a panel opened
  // afterwards can get the same one
  std::weak_ptr<int> life() const { return fLife; }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    if (!fBg) { Box::paint(c, x); return; }
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(ui::winBody(fBg));
    c->drawRRect(SkRRect::MakeRectXY(bounds(), ui::winCorner(8), ui::winCorner(8)), p);
    if (!x.th.flat) return;
    p.setColor(x.th.tipEdge);
    p.setStyle(SkPaint::kStroke_Style);
    c->drawRRect(SkRRect::MakeRectXY(bounds().makeInset(0.5f, 0.5f), x.th.radiusW, x.th.radiusW), p);
  }
  bool key(const KeyEvent& e) override {
    if (e.key == fn::Key::Escape) { window()->closeLayer(this); return true; }
    return false;
  }

 private:
  SkColor fBg;
  View* fHead;
  std::shared_ptr<int> fLife = std::make_shared<int>(0);
};

// who speaks in the chat: the person, the assistant (in full or quiet writing), what a tool did, an error
enum class Said { Mine, Answer, Quiet, Did, Error };
struct SaidLook { SkColor ground, ink; };
SaidLook saidLook(Said s, const ui::Theme& t) {
  if (t.flat) switch (s) {
    case Said::Mine: return {t.accentFill, t.onAccent};
    case Said::Answer: return {t.strip, t.ink};
    case Said::Quiet: return {t.strip, t.lab};
    case Said::Did: return {t.display, t.lab};
    case Said::Error: return {ui::mix(t.rec, t.panel, 0.2f), t.ink};
  }
  switch (s) {
    case Said::Mine: return {0xff2c4a7a, 0xffffffff};
    case Said::Answer: return {0xff1c1f28, 0xffe8eaf0};
    case Said::Quiet: return {0xff1c1f28, 0xffb8bcc8};
    case Said::Did: return {0xff16241f, 0xffbfe8d4};
    case Said::Error: break;
  }
  return {0xff3a1c1f, 0xffffc4c4};
}

// a chat bubble / card: rounded fill with wrapped text
class Bubble : public View {
 public:
  Bubble(const std::string& text, Said who, const std::string& tag = "") : fWho(who) {
    padding(7, 10).gap(3);
    if (!tag.empty()) add<Label>(tag, 1, Label::Custom, 600)->colorFn = [](const ui::Theme& t) { return t.flat ? t.ink : 0xff8fd3ff; };
    add<Label>(text, 2, Label::Custom)->colorFn = [who](const ui::Theme& t) { return saidLook(who, t).ink; };
    fText = text;
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(saidLook(fWho, x.th).ground);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), ui::cardCorner(8), ui::cardCorner(8)), p);
  }
  void covers(std::vector<SkRRect>& out) const override {
    const float q = ui::cardCorner(8) * winScale();
    out.push_back(SkRRect::MakeRectXY(winRect(), q, q));
  }
  std::string describe() const override { return fText; }

 private:
  Said fWho;
  std::string fText;
};

// a thin progress bar
class Bar : public View {
 public:
  Bar() { height(6); }
  void set(double f) { if (std::fabs(f - fF) > .002) { fF = std::clamp(f, 0.0, 1.0); invalidate(); } }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(x.th.display);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), ui::ctlCorner(3), ui::ctlCorner(3)), p);
    p.setColor(x.th.accent);
    c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeWH(bounds().width() * (float)fF, bounds().height()), ui::ctlCorner(3), ui::ctlCorner(3)), p);
  }

 private:
  double fF = 0;
};

// what a job says and how far it is, beside the sign of what it does now
void addWork(View* to, ui::SignView*& sign, Label*& text, Bar*& bar) {
  View* row = to->add<View>();
  row->row().alignItems(1).gap(10);
  sign = row->add<ui::SignView>(ui::Sign::Dish, 26);
  sign->setHidden(true);
  View* col = row->add<View>();
  col->gap(6).grow().shrink(1);
  text = col->add<Label>("", 1, Label::Mut);
  bar = col->add<Bar>();
}

}  // namespace

// ======================================================================= Assistant

namespace {
// what the animal behind the chat shows between: only the bubbles and buttons in here hide it, not the space around them
class Through : public View {
 public:
  void covers(std::vector<SkRRect>& out) const override {
    for (auto& k : children()) if (!k->hidden()) k->covers(out);
  }
};
class ChatList : public ScrollView {
 public:
  void covers(std::vector<SkRRect>& out) const override {
    const SkRect in = winRect();
    for (auto& k : content()->children()) {
      const SkRect r = k->winRect();
      if (k->hidden() || !SkRect::Intersects(r, in)) continue;
      if (in.contains(r)) { k->covers(out); continue; }
      SkRect part = r;  // scrolled half out: only what is still in the list
      if (part.intersect(in)) out.push_back(SkRRect::MakeRect(part));
    }
  }
};

// What stands behind the chat: the helper who answers. While the chat is empty it is in the free space under the greeting;
// once the chat talks it glides down out of the way, fainter, and looks out from behind the buttons. Clear brings it back.
// It moves only while the assistant thinks (Ilja's pick, 31 Dec 2026), 20 pictures a second, as an overlay, so no text is
// painted again for it.
struct Behind {
  ui::Glide aside;
  std::function<SkRect()> room;  // where it stands while the chat is empty, window points; its lower edge is the chat's
  static constexpr float kFade = 64;
  bool off = false;  // all the helpers stand where the chat was: no picture over them
  SkRect chat(const View* v) const {  // the free part of the list, the view's own points
    const SkRect w = v->winRect(), r = room ? room() : w;
    return r.makeOffset(-w.left(), -w.top());
  }
};

// The axolotl, the main helper (Ilja, 2 Jan 2027: "where is the axolotl?"): the wireframe model in its water, as it was
// behind the chat until 31 Dec 2026. A water line lies across the window at its head; its gills look out above it. Its
// picture is kept: a frame drawn for something else (the playhead) only copies it.
class AxoBehind : public frame::AxolotlCard {
 public:
  AxoBehind() {
    tip.clear();
    fRound = 12;  // calmer than in Settings: somebody reads here
    YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
    for (YGEdge e : {YGEdgeLeft, YGEdgeTop, YGEdgeRight, YGEdgeBottom}) YGNodeStyleSetPosition(node(), e, 0);
  }
  Behind in;

  void aside(bool on) {
    if (!in.aside.aim(on ? 1.f : 0.f, 1.4)) return;
    if (window() && !ui::Tween::instant && !hidden()) animate();
    else { in.aside.end(); invalidate(); }
  }
  void think(bool on) {
    on = on && !hidden() && !ui::Tween::instant;
    if (on == fThinks) return;
    fThinks = on;
    if (on) arm();
    else AxolotlCard::stilled();
  }
  bool thinks() const { return fThinks; }
  bool isAside() const { return in.aside.to > 0.5f; }
  SkRect at() const { return boxOf(place().mid); }

  bool hitSelf(SkPoint) const override { return false; }
  bool canFocus() const override { return false; }
  void covers(std::vector<SkRRect>&) const override {}
  bool tick(double t) override {
    const bool on = in.aside.step(t);
    overlayMoved();
    return on;
  }
  void stilled() override { AxolotlCard::stilled(); in.aside.end(); fThinks = false; }
  std::string describe() const override { return "axolotl behind the chat"; }
  void speak(ui::Spoken& s) const override { s.role = ui::Role::Group; }
  void paint(SkCanvas*, const ui::Ctx&) override { useOverlay(); if (fThinks) arm(); }
  SkRect overlayArea() const override {
    if (in.off) return SkRect::MakeEmpty();
    const Place p = place();
    SkRect r = boxOf(p.mid);
    r.join(water(p));
    if (in.aside.at(now()) > 0) r.fBottom = std::min(r.bottom(), in.chat(this).bottom() + Behind::kFade);
    if (!r.intersect(bounds())) r.setEmpty();
    return r;
  }
  void paintOverlay(SkCanvas* c, const ui::Ctx&) override {
    if (in.off) return;
    const Place p = place();
    const float k = std::max(0.5f, c->getTotalMatrix().getScaleX());
    const SkRect box = boxOf({0, 0});
    const SkISize px{(int)std::ceil(box.width() * k), (int)std::ceil(box.height() * k)};
    if (!fSurf || fSurf->width() != px.width() || fSurf->height() != px.height()) {
      fImg.reset();
      fSurf = c->makeSurface(SkImageInfo::MakeN32Premul(px, c->imageInfo().refColorSpace()));
      if (!fSurf) return;
      fDrawn = -1e9f;
    }
    if (fDrawn != turn()) {
      fDrawn = turn();
      fImg.reset();  // or the surface keeps the old picture and copies itself
      SkCanvas* s = fSurf->getCanvas();
      s->clear(SK_ColorTRANSPARENT);
      s->save();
      s->scale(k, k);
      frame::AxoLook l = frame::axoWhiteGold();
      l.fill = kDeep;
      l.lw = l.gw = l.sil = 0.4f; l.fine = 9; l.inner = 0.6f;  // hairlines, as Ilja wants them on the card
      frame::drawAxolotl(s, {-box.left(), -box.top()}, kUnit, turn(), l, 10, 8);
      s->restore();
      fImg = fSurf->makeImageSnapshot();
    }
    c->save();
    c->clipRRect(SkRRect::MakeRectXY(bounds(), ui::cardCorner(8), ui::cardCorner(8)), true);
    const float t = in.aside.at(now());
    const float low = in.chat(this).bottom() + Behind::kFade;
    {  // the water: a line across the window and the deep under it, fading out downwards
      const SkRect w = water(p);
      const float y = w.top() + 1;
      const SkPoint ends[2] = {{0, y}, {0, t > 0 ? std::min(w.bottom(), low) : w.bottom()}};
      const SkColor deep[2] = {SkColorSetA(kWater, (U8CPU)std::lround(34 * p.strength)), SkColorSetA(kWater, 0)};
      SkPaint wp;
      wp.setShader(SkGradientShader::MakeLinear(ends, deep, nullptr, 2, SkTileMode::kClamp));
      c->drawRect(SkRect::MakeLTRB(w.left(), y, w.right(), ends[1].y()), wp);
      const SkPoint sides[2] = {{w.left(), 0}, {w.right(), 0}};
      const SkColor line[3] = {SkColorSetA(kWater, 0), SkColorSetA(kWater, (U8CPU)std::lround(120 * p.strength)), SkColorSetA(kWater, 0)};
      SkPaint lp;
      lp.setShader(SkGradientShader::MakeLinear(sides, line, nullptr, 3, SkTileMode::kClamp));
      c->drawRect(SkRect::MakeLTRB(w.left(), y - 1, w.right(), y), lp);
    }
    // on whole pixels, or its hairlines blur
    const SkMatrix m = c->getTotalMatrix();
    const SkRect to = boxOf(p.mid);
    const float x = std::round(m.getTranslateX() + to.left() * k), y = std::round(m.getTranslateY() + to.top() * k);
    c->setMatrix(SkMatrix::Translate(x, y));
    SkPaint a;
    a.setAlphaf(p.strength);
    const SkSamplingOptions crisp(SkFilterMode::kNearest);
    if (t <= 0) c->drawImage(fImg, 0, 0, crisp, &a);
    else {  // it fades away downwards behind the buttons
      const float y0 = (low - Behind::kFade - 14 - to.top()) * k, y1 = (low - to.top()) * k;
      const SkPoint ends[2] = {{0, y0}, {0, y1}};
      const SkColor cols[2] = {SK_ColorBLACK, SkColorSetARGB((U8CPU)std::lround(255 * (1 - std::min(1.f, t * 2))), 0, 0, 0)};
      a.setShader(SkShaders::Blend(SkBlendMode::kDstIn, fImg->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, crisp),
                                   SkGradientShader::MakeLinear(ends, cols, nullptr, 2, SkTileMode::kClamp)));
      c->drawRect(SkRect::Make(fImg->bounds()), a);
    }
    c->restore();
  }

 private:
  static constexpr float kUnit = 124, kDepth = 150;
  static constexpr SkColor kWater = 0xff8fb8ff, kDeep = 0xff141734;   // colour: the assistant is the same dark panel in every theme
  struct Place { SkPoint mid; float strength; };
  static SkRect boxOf(SkPoint m) {
    return SkRect::MakeLTRB(m.x() - frame::kAxoSide * kUnit - 2, m.y() - frame::kAxoUp * kUnit - 2, m.x() + frame::kAxoSide * kUnit + 2, m.y() + frame::kAxoDown * kUnit + 2);
  }
  SkRect water(const Place& p) const {  // from the line at its head down into the deep, the window's whole width
    const float y = std::round(p.mid.y() - frame::kAxoUp * kUnit * 0.42f);
    return SkRect::MakeLTRB(0, y - 1, bounds().width(), y + kDepth);
  }
  Place place() const {
    const SkRect b = bounds();
    const SkRect r = in.chat(this);
    const float t = in.aside.at(now());
    const SkPoint free{b.centerX(), r.centerY() + (frame::kAxoUp - frame::kAxoDown) / 2 * kUnit};
    const SkPoint away{b.centerX(), r.bottom() + frame::kAxoUp * kUnit - 78};
    return {{free.x() + (away.x() - free.x()) * t, free.y() + (away.y() - free.y()) * t}, 0.92f + (0.5f - 0.92f) * t};
  }
  sk_sp<SkSurface> fSurf;
  sk_sp<SkImage> fImg;
  float fDrawn = -1e9f;  // the angle in the kept picture
  bool fThinks = false;
};

// Another helper's drawing in the same place, small and quiet: the chat is what is read here.
class AnimalBehind : public View {
 public:
  AnimalBehind() {
    YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
    for (YGEdge e : {YGEdgeLeft, YGEdgeTop, YGEdgeRight, YGEdgeBottom}) YGNodeStyleSetPosition(node(), e, 0);
  }
  Behind in;

  void show(ui::Animal a) {
    if (a == fAnimal) return;
    fAnimal = a;
    overlayMoved();
  }
  ui::Animal animal() const { return fAnimal; }
  void aside(bool on) {
    if (!in.aside.aim(on ? 1.f : 0.f, 1.4)) return;
    if (window() && !ui::Tween::instant && !hidden()) animate();
    else { in.aside.end(); invalidate(); }
  }
  void think(bool on) {
    on = on && window() && !hidden() && !ui::Tween::instant;
    if (on == fThinks) return;
    fThinks = on;
    fSince = fDrawn = -1;
    fT = -1;
    if (on) animate();
    overlayMoved();
  }
  bool thinks() const { return fThinks; }
  bool isAside() const { return in.aside.to > 0.5f; }
  SkRect at() const { return boxOf(place().mid); }

  bool hitSelf(SkPoint) const override { return false; }
  void covers(std::vector<SkRRect>&) const override {}
  bool tick(double t) override {
    const bool glides = in.aside.step(t);
    if (fThinks && fSince < 0) fSince = t;
    if (glides || (fThinks && t - fDrawn >= 0.05)) {
      fDrawn = t;
      fT = fThinks ? (float)(t - fSince) : -1;
      overlayMoved();
    }
    return glides || fThinks;
  }
  void stilled() override { in.aside.end(); fThinks = false; fT = -1; }
  std::string describe() const override { return "animal behind the chat"; }
  void paint(SkCanvas*, const ui::Ctx&) override { useOverlay(); }
  SkRect overlayArea() const override {
    if (in.off) return SkRect::MakeEmpty();
    SkRect r = boxOf(place().mid);
    if (in.aside.at(now()) > 0) r.fBottom = std::min(r.bottom(), in.chat(this).bottom() + Behind::kFade);
    if (!r.intersect(bounds())) r.setEmpty();
    return r;
  }
  void paintOverlay(SkCanvas* c, const ui::Ctx&) override {
    if (in.off) return;
    const Place p = place();
    const SkRect to = boxOf(p.mid);
    c->save();
    c->clipRRect(SkRRect::MakeRectXY(bounds(), ui::cardCorner(8), ui::cardCorner(8)), true);
    SkPaint layer;
    layer.setAlphaf(p.strength);
    c->saveLayer(&to, &layer);
    ui::drawAnimal(c, fAnimal, to, {ui::animalInk(fAnimal), true, true}, fT);
    const float t = in.aside.at(now());
    if (t > 0) {  // it fades away downwards behind the buttons
      const float low = in.chat(this).bottom();
      const SkPoint ends[2] = {{0, low - 14}, {0, low + Behind::kFade}};
      const SkColor cols[2] = {SK_ColorBLACK, SkColorSetARGB((U8CPU)std::lround(255 * (1 - std::min(1.f, t * 2))), 0, 0, 0)};
      SkPaint fade;
      fade.setBlendMode(SkBlendMode::kDstIn);
      fade.setShader(SkGradientShader::MakeLinear(ends, cols, nullptr, 2, SkTileMode::kClamp));
      c->drawRect(to, fade);
    }
    c->restore();
    c->restore();
  }

 private:
  static constexpr float kSize = 132;
  struct Place { SkPoint mid; float strength; };
  static SkRect boxOf(SkPoint m) { return SkRect::MakeXYWH(m.x() - kSize / 2, m.y() - kSize / 2, kSize, kSize); }
  Place place() const {
    const SkRect b = bounds();
    const SkRect r = in.chat(this);
    const float t = in.aside.at(now());
    const SkPoint free{b.centerX(), r.centerY()};
    const SkPoint away{b.centerX(), r.bottom() + kSize / 2 - 62};
    return {{free.x() + (away.x() - free.x()) * t, free.y() + (away.y() - free.y()) * t}, 0.6f + (0.32f - 0.6f) * t};
  }
  ui::Animal fAnimal = ui::Animal::Bat;
  bool fThinks = false;
  double fSince = -1, fDrawn = -1;
  float fT = -1;  // seconds of movement in the picture, -1 = it stands
};

// The team, one animal per job: the row holds the main one and the five last at work, "All" shows every one. The one who answers stands on its own
// colour with a line under it; a press holds that one (a frame in its colour), a press again or on Ask lets the question
// pick. A planned one shows as Soon and cannot be pressed.
class TeamMember : public View {
 public:
  TeamMember(int i, std::function<void()> press, bool tall = false) : fI(i), fPress(std::move(press)), fTall(tall) {
    if (tall) height(68).width(78);
    else height(52).grow().shrink(1).width(52);
    who(i);
  }
  int helper() const { return fI; }
  void who(int i) {
    fI = i;
    const Helper& h = team()[(size_t)i];
    if (h.soon) tip = std::string(h.job) + ": " + h.does + " Not built yet";
    else {
      tip = std::string(h.name) + (*h.kind ? std::string(" (") + h.kind + ")" : std::string()) + ". " + h.does;
      cursor = fn::Cursor::Point;
    }
    invalidate();
  }
  void set(bool lit, bool held) {
    if (lit == fLit && held == fHeld) return;
    fLit = lit;
    fHeld = held;
    invalidate();
  }
  bool lit() const { return fLit; }
  bool held() const { return fHeld; }
  bool canFocus() const override { return !team()[(size_t)fI].soon; }
  bool key(const KeyEvent& e) override {
    if (!canFocus() || (e.key != fn::Key::Enter && e.key != fn::Key::Space)) return false;
    fPress();
    return true;
  }
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (!canFocus() || e.button != 0) return false;
    if (e.kind == PointerEvent::Down) return true;
    if (e.kind != PointerEvent::Up) return false;
    fPress();
    return true;
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const Helper& h = team()[(size_t)fI];
    const SkRect b = bounds();
    const float cx = b.centerX(), rad = ui::ctlCorner(5);
    const SkColor ink = ui::animalInk(h.animal);
    SkPaint p;
    p.setAntiAlias(true);
    if (fLit) {
      p.setColor(SkColorSetA(ink, 34));
      c->drawRRect(SkRRect::MakeRectXY(b, rad, rad), p);
      p.setColor(ink);
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(cx - 9, b.bottom() - 3, 18, 2), 1, 1), p);
      if (fHeld) {
        p.setStyle(SkPaint::kStroke_Style);
        c->drawRRect(SkRRect::MakeRectXY(b.makeInset(0.5f, 0.5f), rad, rad), p);
      }
    } else if (hovered() && canFocus()) {
      p.setColor(SkColorSetARGB(18, 255, 255, 255));
      c->drawRRect(SkRRect::MakeRectXY(b, rad, rad), p);
    }
    const SkRect pic = SkRect::MakeXYWH(cx - 14, 4, 28, 28);
    const float strength = h.soon ? ui::kSoonPicture : fLit || hovered() ? 1.f : 0.72f;
    ui::drawAnimal(c, h.animal, pic, {SkColorSetA(ink, (U8CPU)(255 * strength)), false, true});
    const SkFont f = x.text.inter(600, 10.5f);
    const std::string word = h.soon ? ui::kSoon : h.job;
    utf8::draw(c, word, std::round(cx - utf8::width(f, word) / 2), 44, f, ui::fillP(h.soon ? 0xff6f7280 : fLit ? 0xfff4f6ff : 0xff9aa0b0));   // colour: the assistant is the same dark panel in every theme
    if (h.soon) ui::drawSoonLine(c, x.th, b.makeInset(1, 1), rad);
    if (!fTall) return;
    // its name, and under a given name the animal, small and grey
    const SkFont small = x.text.inter(500, 10.f), tiny = x.text.inter(500, 9.f);
    utf8::draw(c, h.name, std::round(cx - utf8::width(small, h.name) / 2), 55, small, ui::fillP(0xffc3c8d6));   // colour: the same dark panel
    if (*h.kind) utf8::draw(c, h.kind, std::round(cx - utf8::width(tiny, h.kind) / 2), 65, tiny, ui::fillP(0xff7d8393));   // colour: the same dark panel
  }
  std::string describe() const override { return std::string("helper ") + team()[(size_t)fI].job + (team()[(size_t)fI].soon ? " (soon)" : ""); }

 private:
  int fI;
  std::function<void()> fPress;
  bool fTall = false, fLit = false, fHeld = false;
};

// "All" at the end of the row: every helper, by kind of work.
class AllTile : public View {
 public:
  explicit AllTile(std::function<void()> press) : fPress(std::move(press)) {
    height(52).grow().shrink(1).width(52);
    tip = "All " + std::to_string(team().size()) + " helpers";
    cursor = fn::Cursor::Point;
  }
  void set(bool open) {
    if (open == fOpen) return;
    fOpen = open;
    invalidate();
  }
  bool canFocus() const override { return true; }
  bool key(const KeyEvent& e) override {
    if (e.key != fn::Key::Enter && e.key != fn::Key::Space) return false;
    fPress();
    return true;
  }
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (e.button != 0) return false;
    if (e.kind == PointerEvent::Down) return true;
    if (e.kind != PointerEvent::Up) return false;
    fPress();
    return true;
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const SkRect b = bounds();
    const float cx = b.centerX(), rad = ui::ctlCorner(5);
    SkPaint p;
    p.setAntiAlias(true);
    if (fOpen || hovered()) {
      p.setColor(SkColorSetARGB(fOpen ? 34 : 18, 255, 255, 255));
      c->drawRRect(SkRRect::MakeRectXY(b, rad, rad), p);
    }
    p.setColor(fOpen || hovered() ? 0xfff4f6ff : 0xff9aa0b0);   // colour: the assistant is the same dark panel in every theme
    for (int i = 0; i < 9; ++i) c->drawCircle(cx - 8 + 8 * (i % 3), 10 + 8 * (i / 3), 2.4f, p);
    const SkFont f = x.text.inter(600, 10.5f);
    utf8::draw(c, "All", std::round(cx - utf8::width(f, "All") / 2), 44, f, p);
  }
  std::string describe() const override { return "all helpers"; }

 private:
  std::function<void()> fPress;
  bool fOpen = false;
};

// The greeting of an empty chat: plain writing on the window, no card (Ilja's design of the axolotl's chat).
class Greeting : public View {
 public:
  Greeting(const std::string& hi, const Helper& h) {
    padding(10, 6).gap(5);
    View* top = add<View>();
    top->row().alignItems(3).gap(7);
    top->add<Label>(hi, 3, Label::Custom, 700)->colorFn = [](const ui::Theme&) { return (SkColor)0xfff4f6ff; };   // colour: the assistant is the same dark panel in every theme
    // which animal it is, where it has a name of its own
    if (*h.kind) top->add<Label>(h.kind, 1, Label::Custom)->colorFn = [](const ui::Theme&) { return (SkColor)0xff7d8393; };   // colour: the same dark panel
    add<Label>(h.fact, 1, Label::Custom)->colorFn = [](const ui::Theme&) { return (SkColor)0xff9aa0b0; };   // colour: the same dark panel
    add<Label>(h.does, 2, Label::Custom)->colorFn = [](const ui::Theme&) { return (SkColor)0xffa9afc0; };   // colour: the same dark panel
  }
  void covers(std::vector<SkRRect>& out) const override { out.push_back(SkRRect::MakeRect(winRect())); }
  std::string describe() const override { return "greeting"; }
};

// Connect Claude: the user's own Claude works on the open song (ai/connect.h). Nothing here asks for a login or a key.
class ConnectView : public Panel {
 public:
  explicit ConnectView(AiServices& ai) : Panel(400, "Connect Claude"), fAi(ai) {
    add<Label>("Claude works on your open song.", 2, Label::Ink);
    add<Label>("Uses your own Claude plan. No API key.", 1, Label::Mut);
    add<Button>("Add to Claude", [this] { say(fAi.addToClaude()); });
    add<Label>("Claude's desktop app asks once: press Install.", 1, Label::Mut);
    if (!claudeCodeProgram().empty())
      add<Button>("Add to Claude Code", [this] {
        say("Adding…");
        fAi.addToClaudeCode([this, alive = life()](std::string s) { if (!alive.expired()) say(s); });
        fOff->setHidden(false);
      });
    add<Button>("Chat here", [this] {
      say("");
      fAi.chatOnPlan([this, alive = life()](std::string s) { if (!alive.expired()) say(s); });
    });
    add<Label>("Sign in once. Counts against your plan.", 1, Label::Mut);
    fSaid = add<Label>("", 1, Label::Lab);
    View* r = add<View>();
    r->row().gap(6);
    r->add<Button>("Use API key instead", [this] { fAi.frame.cmds.run("help.assistant"); });
    fOff = r->add<Button>("Disconnect", [this] {
      fAi.disconnectClaude();
      say("Disconnected. In Claude, remove Fortuan in Settings.");
    });
    fOff->setHidden(!fAi.frame.prefs.flag("claude.connected"));
  }
  ~ConnectView() override { if (fAi.connectView == this) fAi.connectView = nullptr; }

 private:
  void say(const std::string& s) {
    fSaid->setText(s);
    fOff->setHidden(!fAi.frame.prefs.flag("claude.connected"));
    relayout();
  }
  AiServices& fAi;
  Label* fSaid = nullptr;
  Button* fOff = nullptr;
};

// The Assistant (Ilja, 2 Jan 2027: "the previous one was better"; one gear, an undo that says what it takes back, Clear where
// it was). From the top: its name, the AI in use (a quick switcher), Clear, and the window's own gear and X; the team; the
// chat on the water; what the newest answer offers; the helper's commands; the field.
class AssistantView : public Panel {
 public:
  explicit AssistantView(AiServices& ai) : Panel(430, "Engineers", 0xff101116), fAi(ai) {
    fAiBtn = head()->add<Button>("", [this] { openAis(); });
    fAiBtn->drop();
    fAiBtn->tip = "AI that answers. Commands work without one";
    fAiBtn->shrink(1);  // it gives way: the fonts of Windows are wider
    head()->add<View>()->grow();
    fClear = head()->add<Button>("Clear", [this] { fAi.assistant.clear(); });
    fClear->tip = "Empty chat. Song stays as it is";
    own = [this] {
      ui::MenuItem set{"Engineers Settings", [this] { showSettings(fSettings->hidden()); }};
      set.check = true;
      set.checked = !fSettings->hidden();
      ui::MenuItem undo{undoWords(), [this] { fAi.assistant.undoLast(); }};
      undo.disabled = !fAi.assistant.canUndo();
      ui::MenuItem clear{"Clear chat", [this] { fAi.assistant.clear(); }};
      clear.disabled = fAi.assistant.messages().empty();
      return std::vector<ui::MenuItem>{set, undo, clear, {"Report an answer…", [this] { fAi.frame.cmds.run("assistant.report"); }}};
    };
    fAxo = add<AxoBehind>();  // first, so that everything else covers them
    fPic = add<AnimalBehind>();
    fPic->setHidden(true);
    fRow = add<ContextRow>(ai, [this](const std::string& t) { sendText(t); }, [this](const std::string& t) { mention(t); });
    View* row = add<Through>();
    row->row().gap(2);
    loadRow();
    for (int k = 0; k <= kSlots; ++k) {
      const int i = k ? fSlot[k - 1] : 0;
      fTeam.push_back(row->add<TeamMember>(i, [this, k] { fAi.assistant.hold(fTeam[(size_t)k]->helper()); }));
    }
    fAll = row->add<AllTile>([this] { showAll(fGrid->hidden()); });
    fAxo->in.room = fPic->in.room = [this] {  // the list under the newest line
      SkRect in = fScroll->winRect();
      if (!fList->children().empty()) in.fTop = std::min(in.fBottom, fList->children().back()->winRect().bottom());
      return in;
    };
    // settings (hidden until the gear's menu or the AI list asks)
    fSettings = add<View>();
    fSettings->gap(6);
    buildSettings();
    fSettings->setHidden(true);
    fScroll = add<ChatList>();
    fScroll->height(360);
    buildAll();
    fList = fScroll->content();
    fList->gap(6).padding(2);
    fVersions = add<Through>();  // the versions being compared: A / B / C, off, keep
    fVersions->row().wrap().gap(4);
    fFixes = add<Through>();  // the newest fix-it list: a button per item, lit while its change is in the song
    fFixes->row().wrap().gap(4);
    fChips = add<Through>();  // what the helper who answers starts with
    fChips->row().wrap().gap(4);
    View* in = add<Through>();
    in->row().gap(6).alignItems(1);
    // everything the helper can do without an AI, by kind of work
    fCmds = in->add<Button>("Commands", [this] { openCommands(); });
    fCmds->drop();
    auto* field = in->add<AskField>("", "Ask or type command", 300);
    fField = field;
    fField->grow().shrink(1);
    fField->onEnter = [this](const std::string& t) { sendText(t); };
    // while typing, the drawer over the field fills with what fits
    fField->onChange = [this](const std::string& t) { fDrawer->set(picksFor(fAi, t)); };
    field->first = [this](const KeyEvent& e) { return fDrawer->key(e); };
    // a question by voice: the words go into the field, Send sends them
    in->add<SpeakButton>(ai, [this](const std::string& t) { fill(t); });
    fSend = in->add<Button>("Send", [this] {
      if (fAi.assistant.busy()) fAi.assistant.stop();
      else sendText(fField->value());
    });
    fDrawer = add<Drawer>([this](const Pick& p, bool fillOnly) { take(p, fillOnly); });
    YGNodeStyleSetPositionType(fDrawer->node(), YGPositionTypeAbsolute);
    YGNodeStyleSetPosition(fDrawer->node(), YGEdgeLeft, 12);
    YGNodeStyleSetPosition(fDrawer->node(), YGEdgeRight, 12);
    YGNodeStyleSetPosition(fDrawer->node(), YGEdgeBottom, 48);  // over the field
    fAi.assistant.changed = [this] { rebuild(); };
    rebuild();
  }
  ~AssistantView() override {
    fAi.assistant.changed = nullptr;
    if (fAi.assistantView == this) fAi.assistantView = nullptr;
  }
  void fill(const std::string& t) { fField->setValue(t); window()->focus(fField); }
  // a pick of the drawer: a name goes where "@" stands, Tab puts a sentence in the field, a press sends it
  void take(const Pick& p, bool fillOnly) {
    const std::string typed = fField->value();
    if (p.insert) fill(typed.substr(0, typed.rfind('@')) + p.text + " ");
    else if (fillOnly) fill(p.text);
    else { sendText(p.text); return; }
    fDrawer->close();
  }
  void mention(const std::string& t) {
    const std::string typed = fField->value();
    fill(typed.empty() ? t + " " : typed + (typed.back() == ' ' ? "" : " ") + t);
  }
  // the selection or the song moved
  void follow() {
    fRow->follow();
    if (revisable() != fRevisable) rebuild();  // a change by hand takes the slider away
  }
  bool revisable() const {
    const auto& m = fAi.assistant.messages();
    for (size_t i = m.size(); i-- > 0;) if (m[i].undoable) return m[i].card && fAi.assistant.canRevise(*m[i].card);
    return false;
  }
  void sendText(const std::string& t) {
    if (fAi.assistant.busy()) return;  // what is typed stays until the answer is there
    if (t.empty()) {  // a press always answers (docs/design/clear-controls.md)
      window()->focus(fField);
      window()->notify("Type question or command first.", 2);
      return;
    }
    fField->setValue("");
    fDrawer->close();
    showAll(false);
    fAi.assistant.send(t);
    fAi.kick();
  }
  void rebuild() {
    const Provider* p = provider(fAi.assistant.settings.provider);
    const std::string who = p ? p->name.substr(0, p->name.find(" (")) : "";  // the row has no room for what is in brackets, the list says it
    fAiBtn->setText(who + (fAi.assistant.hasKey() ? "" : ": no key"));
    fList->clearChildren();
    const auto& m = fAi.assistant.messages();
    const int now = fAi.assistant.helper();
    const Helper& h = team()[(size_t)now];
    inRow(now);
    const int held = fAi.assistant.held();
    for (TeamMember* t : fTeam) t->set(t->helper() == now, t->helper() > 0 && t->helper() == held);
    for (TeamMember* t : fEvery) t->set(t->helper() == now, t->helper() > 0 && t->helper() == held);
    const bool axo = h.animal == ui::Animal::Axolotl;
    if (!axo) fPic->show(h.animal);
    if (axo == fAxo->hidden()) {  // the other one takes the place, where this one stood
      (axo ? fPic->in.aside : fAxo->in.aside).end();
      fAxo->think(false);
      fPic->think(false);
      fAxo->setHidden(!axo);
      fPic->setHidden(axo);
      if (axo) { fAxo->in.aside.to = fPic->in.aside.to; fAxo->in.aside.end(); }
      else { fPic->in.aside.to = fAxo->in.aside.to; fPic->in.aside.end(); }
    }
    if (axo) fAxo->think(fAi.assistant.busy());
    else fPic->think(fAi.assistant.busy());
    if (m.empty()) fList->add<Greeting>(std::string("Hi, I'm ") + h.name + ".", h);
    size_t undoAt = m.size();  // the answer Undo takes back: the newest one that changed the song
    for (size_t i = m.size(); i-- > 0;) if (m[i].undoable) { undoAt = i; break; }
    for (size_t i = 0; i < m.size(); ++i) {
      const ChatMsg& x = m[i];
      if (x.role == "user") fList->add<Bubble>(x.text, Said::Mine)->alignSelf(2);
      else if (x.role == "assistant") {
        // a mix check's card holds the findings: the bubble keeps what was listened to
        const bool mix = x.card && x.card->kind == Card::Mix && !x.card->found.empty();
        fList->add<Bubble>((mix ? x.text.substr(0, x.text.find("\n•")) : x.text) + (x.usd > 0 ? "\n$" + f1(x.usd * 100) + "¢" : ""), Said::Answer);
      }
      else if (x.role == "tool") fList->add<Bubble>(utf8::cut(x.text, 700), Said::Did, x.tool);
      else fList->add<Bubble>(x.text, Said::Error);
      if (x.card) fList->addChild(makeCard(fAi, x.card, [this](const std::string& t) { sendText(t); }));
      if (i != undoAt) continue;
      View* r = fList->add<Through>();
      r->row();
      auto* b = r->add<Button>(undoWords(), [this] { fAi.assistant.undoLast(); });
      b->tip = "Take back what this answer changed. One step";
    }
    if (fAi.assistant.busy()) {
      Bubble* b = fList->add<Bubble>(std::string(h.name) + " is thinking…", Said::Quiet);
      b->row().alignItems(1).gap(9);
      auto* cradle = b->add<ui::SignView>(ui::Sign::Cradle, 18);
      cradle->ink = [](const ui::Theme& t) { return saidLook(Said::Quiet, t).ink; };
      cradle->run(true);
    }
    fAxo->aside(!m.empty());
    fPic->aside(!m.empty());
    fClear->setHidden(m.empty());
    fSend->setText(fAi.assistant.busy() ? "Stop" : "Send");
    fSend->tip = fAi.assistant.busy() ? "Stop this answer" : "";
    showChips(now);
    showVersions();
    showFixes();
    fRevisable = revisable();
    fRow->follow();
    relayout();
    fScroll->scrollTo(m.empty() ? 0 : 1e6f);  // the greeting from its first line; a chat at its newest
  }
  bool axolotlShows() const { return !fAxo->hidden(); }
  std::string describe() const override { return "assistant"; }

 private:
  // what Undo takes back, in the words that asked for it
  std::string undoWords() const {
    const auto& m = fAi.assistant.messages();
    for (size_t i = m.size(); i-- > 0;) {
      if (!m[i].undoable) continue;
      for (size_t k = i + 1; k-- > 0;)
        if (m[k].role == "user") return "Undo: " + utf8::cut(m[k].text, 34);
      break;
    }
    return "Undo last change";
  }
  // ---- the row: five places beside the main one. Who answers takes the place of the one longest not at work.
  static constexpr int kSlots = 5;
  void loadRow() {
    const int n = (int)team().size();
    const std::string was = fAi.frame.prefs.text("assistant.row");
    size_t at = 0;
    for (int& s : fSlot) s = 0;
    for (int k = 0; k < kSlots && at < was.size(); ++k) {
      const int i = std::atoi(was.c_str() + at);
      if (i > 0 && i < n && !std::count(std::begin(fSlot), std::end(fSlot), i)) fSlot[k] = i;
      at = was.find(',', at);
      if (at != std::string::npos) ++at;
    }
    for (int k = 0, next = 1; k < kSlots; ++k) {
      while (!fSlot[k]) {
        if (!std::count(std::begin(fSlot), std::end(fSlot), next)) fSlot[k] = next;
        ++next;
      }
    }
  }
  void inRow(int now) {
    if (now <= 0) return;
    int k = (int)(std::find(std::begin(fSlot), std::end(fSlot), now) - std::begin(fSlot));
    const bool there = k < kSlots;
    if (!there) {
      k = (int)(std::min_element(std::begin(fUsed), std::end(fUsed)) - std::begin(fUsed));
      // the one a press holds keeps its place
      if (fSlot[k] == fAi.assistant.held()) k = (k + 1) % kSlots;
      fSlot[k] = now;
      fTeam[(size_t)k + 1]->who(now);
      std::string s;
      for (int i : fSlot) s += (s.empty() ? "" : ",") + std::to_string(i);
      fAi.frame.prefs.set("assistant.row", Json(s));
    }
    fUsed[k] = ++fUses;
  }
  // ---- every helper, by kind of work, where the chat stands
  void buildAll() {
    fGrid = add<ScrollView>();
    fGrid->height(360);
    View* in = fGrid->content();
    in->gap(2).padding(2);
    for (int g = 0; g < (int)std::size(kGroups); ++g) {
      in->add<Label>(kGroups[g], 1, Label::Custom, 700)->colorFn = [](const ui::Theme&) { return (SkColor)0xff9aa0b0; };   // colour: the same dark panel
      View* r = in->add<View>();
      r->row().wrap().gap(2);
      for (int i = 0; i < (int)team().size(); ++i)
        if (team()[(size_t)i].group == g)
          fEvery.push_back(r->add<TeamMember>(i, [this, i] {
            if (fAi.assistant.held() != i) fAi.assistant.hold(i);  // picking one again keeps it
            showAll(false);
          }, true));
    }
    fGrid->setHidden(true);
  }
  void showAll(bool on) {
    fGrid->setHidden(!on);
    fScroll->setHidden(on);
    fAll->set(on);
    fAxo->in.off = fPic->in.off = on;
    fAxo->overlayMoved();
    fPic->overlayMoved();
    relayout();
  }
  void showSettings(bool on) {
    fSettings->setHidden(!on);
    relayout();
  }
  // the quick switcher: every AI, the one in use ticked; keys and the monthly stop are one row further
  void openAis() {
    std::vector<ui::MenuItem> items;
    for (auto& p : providers()) {
      if (p.id == "fortuan" && !fAi.brain->installed()) continue;  // not on this computer: no dead choice
      ui::MenuItem it{p.name, [this, id = p.id] { useAi(id); }};
      it.check = true;
      it.checked = p.id == fAi.assistant.settings.provider;
      items.push_back(it);
    }
    items.push_back({"-", {}});
    items.push_back({"Connect Claude…", [this] { fAi.openConnect(); }});
    ui::MenuItem keys{"Key and monthly stop", [this] { showSettings(fSettings->hidden()); }};
    keys.check = true;
    keys.checked = !fSettings->hidden();
    items.push_back(keys);
    ui::openMenu(*window(), items, {fAiBtn->winRect().left(), fAiBtn->winRect().bottom()});
  }
  void useAi(const std::string& id) {
    fAi.assistant.settings.provider = id;
    if (id != "fortuan") fAi.brain->unload();  // its memory back
    fAi.assistant.settings.model = "";
    fAi.frame.prefs.set("assistant.provider", Json(id));
    fAi.frame.prefs.set("assistant.model", Json(""));
    refreshSettings();
  }
  // the sentences name bar 17 (or 9); in a shorter song it is a bar half way
  std::string fit(std::string p) const {
    const song::Song* s = fAi.studio->song();
    const int bars = s ? (int)std::ceil(s->endBeat / 4 - 1e-6) : 32;
    for (int b : {17, 9})
      if (const size_t at = p.find("bar " + std::to_string(b)); at != std::string::npos && bars < b) p.replace(at + 4, b == 17 ? 2 : 1, std::to_string(std::max(2, bars / 2 + 1)));
    return p;
  }
  // The commands of the helper who answers, by section; the main helper has every list, one per kind of work
  void openCommands() {
    const Helper& h = team()[(size_t)fAi.assistant.helper()];
    const bool all = !*h.lists;
    std::vector<ui::MenuItem> items;
    auto rowOf = [](std::vector<ui::MenuItem>& in, const std::string& name) -> ui::MenuItem& {
      auto it = std::find_if(in.begin(), in.end(), [&](const ui::MenuItem& x) { return x.label == name; });
      if (it == in.end()) { in.push_back({name, {}}); it = in.end() - 1; }
      return *it;
    };
    for (auto& sk : fAi.skills.list())
      for (auto& m : sk.menu) {
        if (!helperLists(h, m.tab, m.section)) continue;
        const std::string p = fit(m.phrase);
        auto& to = all ? rowOf(rowOf(items, m.tab).kids, m.section) : rowOf(items, m.section);
        to.kids.push_back({p, [this, p] { sendText(p); }});
      }
    if (all) {  // in the order of the work
      const std::vector<std::string> order = {"Mix", "Dynamics", "Write", "Arrange", "Sound", "Live"};
      std::stable_sort(items.begin(), items.end(), [&](const ui::MenuItem& a, const ui::MenuItem& b) {
        return std::find(order.begin(), order.end(), a.label) < std::find(order.begin(), order.end(), b.label);
      });
    }
    if (items.empty()) { window()->notify(std::string(h.job) + " has no commands yet.", 2); return; }
    ui::openMenu(*window(), items, {fCmds->winRect().left(), fCmds->winRect().bottom()});
  }
  // The buttons under the chat follow who answers: the main helper's are the skills' own, another's are the first of each
  // of its sections
  void showChips(int helper) {
    // after an answer that changed the song: what to do next
    std::vector<std::string> next;
    const auto& m = fAi.assistant.messages();
    if (!m.empty() && m.back().card) next = nextAfter(*m.back().card);
    const bool own = fAi.assistant.settings.provider == "fortuan" && !fAi.assistant.busy();
    const bool wrong = own && !m.empty() && m.back().own;
    std::string key = std::to_string(helper) + (own ? wrong ? "w" : "o" : "");
    for (auto& n : next) key += "|" + n;
    if (key == fChipsOf) return;
    fChipsOf = key;
    fChips->clearChildren();
    const Helper& h = team()[(size_t)helper];
    fCmds->tip = std::string("Everything ") + h.name + " does without AI";
    if (own) {
      if (wrong) fChips->add<Button>("That Was Wrong", [this] { fAi.ownWrong(); })->tip = "Undo it and keep it on this computer as a lesson";
      fChips->add<Button>("Test Yourself", [this] { sendText("Test yourself"); })->tip = "Fixed commands on a made-up song: right or wrong, time, memory";
      if (wrong) return;
    }
    if (!next.empty()) {
      rowName(fChips, "Next");
      for (auto& c : next) fChips->add<Button>(c, [this, c] { sendText(c); });
      return;
    }
    std::vector<std::string> chips;
    if (!*h.lists) chips = fAi.skills.chips();
    else {
      std::vector<std::string> seen;
      for (auto& sk : fAi.skills.list())
        for (auto& m : sk.menu) {
          if (chips.size() >= 4 || !helperLists(h, m.tab, m.section) || m.phrase.size() > 24) continue;
          if (std::find(seen.begin(), seen.end(), m.section) != seen.end()) continue;
          seen.push_back(m.section);
          chips.push_back(fit(m.phrase));
        }
    }
    for (auto& c : chips) fChips->add<Button>(c, [this, c] { sendText(c); });
  }
  // what a row of buttons under the chat is, in quiet writing in front of it
  static void rowName(View* row, const std::string& name) {
    row->alignItems(1);
    auto* l = row->add<Label>(name, 1, Label::Custom, 600);
    l->colorFn = [](const ui::Theme&) { return (SkColor)0xff9aa0b0; };   // colour: the assistant is the same dark panel in every theme
    l->margin(3);
  }
  void showVersions() {
    fVersions->clearChildren();
    VariantSet* vs = fAi.studio->set();
    fVersions->setHidden(!vs);
    if (!vs) return;
    auto say = [this](const std::string& t) { return [this, t] { fAi.assistant.send(t); }; };
    rowName(fVersions, "Compare");
    for (size_t i = 0; i < vs->v.size(); ++i) {
      const std::string l(1, (char)('A' + i));
      auto* b = fVersions->add<Button>(l + "  " + vs->v[i].name, say("Switch to " + l));
      b->setOn((int)i == vs->cur);
      b->tip = vs->v[i].note;
    }
    auto* off = fVersions->add<Button>("Off", say("Compare off"));
    off->setOn(vs->cur < 0);
    off->tip = "Hear song without any of them";
    if (vs->cur >= 0) {
      const std::string l(1, (char)('A' + vs->cur));
      fVersions->add<Button>("Keep " + l, say("Keep " + l))->tip = "Keep this one and stop comparing";
    }
  }
  void showFixes() {
    fFixes->clearChildren();
    const auto& l = fAi.studio->fixes;
    size_t can = 0, open = 0;
    if (l) for (auto& it : l->items) if (it.move || it.run) { ++can; open += !fAi.studio->isDone(it); }
    fFixes->setHidden(!l);
    if (!l) return;
    auto say = [this](const std::string& t) { return [this, t] { sendText(t); }; };
    rowName(fFixes, can ? "Fix item" : "Fix list");
    for (size_t i = 0; i < l->items.size(); ++i) {
      const FixItem& it = l->items[i];
      if (!it.move && !it.run) continue;
      const std::string n = std::to_string(i + 1);
      const bool on = fAi.studio->isDone(it);
      auto* b = fFixes->add<Button>(n, say((on ? "Undo " : "Fix ") + n));
      b->setOn(on);
      b->tip = (on ? "Take back: " : "") + it.fix;
    }
    if (open) fFixes->add<Button>("Fix next", say("Fix next"))->tip = "Do the most urgent item that is open";
    fFixes->add<Button>("Re-check", say("Re-check"))->tip = "Listen again and make a new list";
    fFixes->add<Button>("Close list", [this] { fAi.studio->fixes = nullptr; rebuild(); })->tip = "Put the list away; what was done stays";
  }
  void buildSettings() {
    auto& st = fAi.assistant.settings;
    fSettings->add<Button>("Connect Claude, no API key…", [this] { fAi.openConnect(); });
    View* r1 = fSettings->add<View>();
    r1->row().gap(6).alignItems(1);
    r1->add<Label>("Model", 2, Label::Custom)->colorFn = [](const ui::Theme& t) { return t.flat ? t.lab : 0xffb8bcc8; };
    fModelBtn = r1->add<Button>("", [this] {
      std::vector<ui::MenuItem> items;
      const Provider* p = provider(fAi.assistant.settings.provider);
      if (p)
        for (auto& m : p->models)
          items.push_back({m, [this, m] { fAi.assistant.settings.model = m; fAi.frame.prefs.set("assistant.model", Json(m)); refreshSettings(); }});
      if (!items.empty()) ui::openMenu(*window(), items, {fModelBtn->winRect().left(), fModelBtn->winRect().bottom()});
    })->drop();
    View* r2 = fSettings->add<View>();
    r2->row().gap(6).alignItems(1);
    fKey = r2->add<ui::TextField>("", "API key (kept in " + fAi.assistant.keyWhere() + ")", 240);
    fKey->grow();
    r2->add<Button>("Save key", [this] {
      const bool ok = fAi.assistant.setKey(fKey->value());
      fKey->setValue("");
      window()->notify(ok ? "Key saved in " + fAi.assistant.keyWhere() + "." : "That does not look like a key for this AI.", ok ? 1 : 2);
      refreshSettings();
    });
    View* r3 = fSettings->add<View>();
    r3->row().gap(6).alignItems(1);
    r3->add<Label>("Monthly stop", 2, Label::Custom)->colorFn = [](const ui::Theme& t) { return t.flat ? t.lab : 0xffb8bcc8; };
    auto* stop = r3->add<ui::NumberField>(st.stopUsd, 0, 5000, "$", 0);
    stop->onChange = [this](double v) { fAi.assistant.settings.stopUsd = v; fAi.frame.prefs.set("assistant.stopUsd", Json(v)); };
    fSpend = r3->add<Label>("", 1, Label::Custom);
    fSpend->colorFn = [](const ui::Theme& t) { return t.flat ? t.lab : 0xff9aa0b0; };
    refreshSettings();
  }
  void refreshSettings() {
    const Provider* p = provider(fAi.assistant.settings.provider);
    fModelBtn->setText(fAi.assistant.settings.model.empty() ? (p ? p->model : "") : fAi.assistant.settings.model);
    fSpend->setText("this month " + f1(fAi.assistant.monthUsd()) + " $");
    if (fList) rebuild();
  }
  AiServices& fAi;
  AxoBehind* fAxo = nullptr;
  AnimalBehind* fPic = nullptr;
  std::vector<TeamMember*> fTeam, fEvery;
  AllTile* fAll = nullptr;
  ScrollView* fGrid = nullptr;
  int fSlot[kSlots] = {}, fUsed[kSlots] = {}, fUses = 0;
  Label* fSpend = nullptr;
  Button *fAiBtn = nullptr, *fClear = nullptr, *fCmds = nullptr, *fSend = nullptr;
  std::string fChipsOf;
  ContextRow* fRow = nullptr;
  Drawer* fDrawer = nullptr;
  bool fRevisable = false;
  View *fSettings = nullptr, *fList = nullptr, *fChips = nullptr, *fVersions = nullptr, *fFixes = nullptr;
  ScrollView* fScroll = nullptr;
  ui::TextField *fField = nullptr, *fKey = nullptr;
  Button* fModelBtn = nullptr;
};
}  // namespace

View* AiServices::openConnect() {
  if (connectView && win.hasLayer(connectView)) {
    win.bringBack(connectView);
    return connectView;
  }
  return connectView = win.openLayer(std::make_unique<ConnectView>(*this), {90, 70}, false, true);
}

void AiServices::songMoved() {
  if (assistantView && win.hasLayer(assistantView)) static_cast<AssistantView*>(assistantView)->follow();
}

View* AiServices::openAssistant(const std::string& text) {
  if (assistantView && win.hasLayer(assistantView)) {
    win.bringBack(assistantView);
    win.focus(assistantView);
    if (!text.empty()) static_cast<AssistantView*>(assistantView)->fill(text);
    return assistantView;
  }
  auto v = std::make_unique<AssistantView>(*this);
  const SkSize ws = win.size();
  assistantView = win.openLayer(std::move(v), {std::max(10.f, ws.width() - 450), 50}, false, false);
  if (!text.empty()) static_cast<AssistantView*>(assistantView)->fill(text);
  return assistantView;
}

// ======================================================================= Split into stems

namespace {
// what the split gave: the audio, its picture and its level
struct Heard {
  StemPart part;
  std::vector<std::pair<float, float>> pic;  // lowest and highest sample of each column
  double db = -120;                          // average level
  bool on = true;                            // becomes a track
  double seconds() const { return part.L && part.rate > 0 ? part.L->size() / part.rate : 0; }
  bool silent() const { return db < -60; }
};

// job thread: the stem back at the song audio's own rate and length, so it lies exactly where the mix lay
Heard heardOf(Audio a, const Audio& in, const std::string& name, uint32_t color) {
  if (std::fabs(a.sr - in.sr) > 1e-9) a = resample(a, in.sr);
  a = stereo(a);
  Heard h;
  double e = 0;
  const size_t n = in.frames(), cols = 480;
  for (auto& c : a.ch) c.resize(n, 0.f);
  for (size_t i = 0; i < cols && n; ++i) {
    const size_t s0 = n * i / cols, s1 = std::min(n, std::max(s0 + 1, n * (i + 1) / cols));
    float lo = 0, hi = 0;
    for (size_t k = s0; k < s1; ++k) {
      for (auto& c : a.ch) { lo = std::min(lo, c[k]); hi = std::max(hi, c[k]); }
      e += (double)a.ch[0][k] * a.ch[0][k] + (double)a.ch[1][k] * a.ch[1][k];
    }
    h.pic.push_back({lo, hi});
  }
  if (n) h.db = 10 * std::log10(std::max(1e-12, e / (2.0 * n)));
  h.part = {name, color, std::make_shared<const std::vector<float>>(std::move(a.ch[0])), std::make_shared<const std::vector<float>>(std::move(a.ch[1])), in.sr};
  return h;
}

// one stem's waveform; a click plays it from there. Only the thin strip around the line is drawn again while it plays
class StemLane : public View {
 public:
  StemLane(const Heard& h, float peak) : fH(h), fPeak(std::max(1e-4f, peak)) { height(28).grow().shrink(1); cursor = fn::Cursor::Point; }
  std::function<void(double part)> onPick;
  void line(double part) {  // 0..1, < 0 = none
    const float x = part < 0 ? -1 : (float)(part * bounds().width());
    if (std::fabs(x - fX) < 0.5f && (x < 0) == (fX < 0)) return;
    for (float q : {fX, x}) if (q >= 0) invalidate(SkRect::MakeXYWH(q - 2, 0, 4, bounds().height()));
    fX = x;
  }
  void dim(bool d) { if (d != fDim) { fDim = d; invalidate(); } }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const float w = bounds().width(), h = bounds().height();
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(x.th.display);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), ui::ctlCorner(4), ui::ctlCorner(4)), p);
    p.setAntiAlias(false);
    p.setColor(SkColorSetA(fH.part.color, fDim ? 0x55 : 0xe6));
    const SkRect clip = c->getLocalClipBounds();
    const size_t n = fH.pic.size();
    for (int i = std::max(0, (int)clip.left() - 1); i < std::min((int)w, (int)clip.right() + 2) && n; ++i) {
      auto [lo, hi] = fH.pic[std::min(n - 1, (size_t)(i / w * n))];
      const float m = h / 2, k = (h / 2 - 2) / fPeak;
      c->drawRect(SkRect::MakeLTRB((float)i, m - std::max(.5f, std::min(m, hi * k)), i + 1.f, m + std::max(.5f, std::min(m, -lo * k))), p);
    }
    if (fX < 0) return;
    p.setColor(x.th.ink);
    c->drawRect(SkRect::MakeXYWH(fX - .75f, 0, 1.5f, h), p);
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind != PointerEvent::Down || e.button != 0) return e.kind == PointerEvent::Up;
    if (onPick) onPick(std::clamp(p.x() / std::max(1.f, bounds().width()), 0.f, 0.999f));
    return true;
  }
  std::string describe() const override { return "lane " + fH.part.name; }

 private:
  const Heard& fH;
  float fPeak, fX = -1;
  bool fDim = false;
};

// Unmix: the parts in the order they are taken out of the song. A row slides to its new place when the order changes, and
// shows its state while the work runs. A click ticks a part on or off; a drag gives it another place (Other stays last)
class UnmixList : public View {
 public:
  static constexpr float kRow = 25;
  std::function<void(const std::vector<int>& order)> onOrder;  // a part was dropped somewhere else
  UnmixList(std::vector<bool>& keep, std::function<void()> changed) : fKeep(keep), fChanged(std::move(changed)) {
    shrink(0);
    cursor = fn::Cursor::Point;
  }
  void more() {  // the parts that start unticked as well, until the window closes
    fMore = true;
    for (int p = kOther + 1; p < kUnmixParts; ++p) { fY[p].to = (float)(unmixOrder().size()); fY[p].end(); }
    order(unmixOrder(fOrder), true);
  }
  void order(std::vector<int> o, bool move) {
    if (!fMore) std::erase_if(o, isMore);
    if (o.size() != fOrder.size()) height(kRow * (float)o.size());
    fOrder = o;
    for (size_t i = 0; i < o.size(); ++i) {
      if (move) fY[o[i]].aim((float)i, 0.28);
      else { fY[o[i]].to = (float)i; fY[o[i]].end(); }
    }
    if (move) animate();
    invalidate();
  }
  void work(std::vector<int> now, std::vector<int> done) {  // both empty = at rest
    if (now == fNow && done == fDone) return;
    fNow = std::move(now);
    fDone = std::move(done);
    invalidate();
  }
  bool tick(double t) override {
    bool on = false;
    for (auto& y : fY) on |= y.step(t);
    invalidate();
    return on;
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const StemModel& m = *stemModel("um");
    const float w = bounds().width();
    const bool busy = !fNow.empty() || !fDone.empty();
    SkPaint p;
    p.setAntiAlias(true);
    std::vector<int> draw = fOrder;  // the one in the hand lies over the others
    if (fMoved) std::stable_partition(draw.begin(), draw.end(), [&](int q) { return q != fDrag; });
    for (int part : draw) {
      const bool held = fMoved && part == fDrag, on = fKeep[(size_t)part], hot = (held || (part == fHot && !fMoved)) && !busy;
      const bool now = std::count(fNow.begin(), fNow.end(), part), done = std::count(fDone.begin(), fDone.end(), part);
      const int nr = 1 + (int)std::count_if(fOrder.begin(), std::find(fOrder.begin(), fOrder.end(), part), [&](int q) { return fKeep[(size_t)q] && !isKit(q); });
      const bool kit = isKit(part);
      const float in = kit ? 18.f : 0.f;  // the kit stands under Drums
      const float y = held ? fHeldY : fY[part].at(x.now) * kRow, mid = y + kRow / 2;
      if (held) {
        p.setColor(x.th.panel2);
        c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(0, y + 1, w, kRow - 2), ui::ctlCorner(5), ui::ctlCorner(5)), p);
      }
      if (now || hot) {
        p.setColor(now ? SkColorSetA(m.colors[(size_t)part], 0x33) : ui::quietFace(x.th, true));
        c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(0, y + 1, w, kRow - 2), ui::ctlCorner(5), ui::ctlCorner(5)), p);
      }
      const SkFont num = x.text.inter(600, 11), name = x.text.inter(500, 12.5f), small = x.text.inter(400, 11);
      auto text = [&](const std::string& s, float at, const SkFont& f, SkColor col, bool right = false) {
        p.setColor(col);
        if (right) at -= f.measureText(s.data(), s.size(), SkTextEncoding::kUTF8);
        c->drawSimpleText(s.data(), s.size(), SkTextEncoding::kUTF8, at, mid + 4, f, p);
      };
      if (on && !kit) text(std::to_string(nr), 20, num, x.th.mut, true);
      ui::drawTick(c, x.th, SkRect::MakeXYWH(30 + in, mid - 7, 14, 14), on ? 1.f : 0.f, hot);
      p.setColor(SkColorSetA(m.colors[(size_t)part], on ? 0xff : 0x55));
      c->drawCircle(57 + in, mid, 4.5f, p);
      text(m.stems[(size_t)part], 70 + in, name, on ? x.th.ink : x.th.dis);
      const std::string note = done ? "done" : now ? "working\u2026" : part == kOther ? "what is left" : on ? part == kDrums && kitOn() ? "without the parts below" : ""
                               : kit && fKeep[kDrums] ? "stays in Drums" : "stays in Other";
      if (!note.empty()) text(note, w - (part == kOther || kit || busy ? 10 : 28), small, x.th.mut, true);
      if (part != kOther && !kit && !busy) {  // the grip
        p.setColor(hot ? x.th.ink : x.th.dis);
        for (int k = -1; k < 2; ++k) c->drawRect(SkRect::MakeXYWH(w - 20, std::floor(mid) + 3.f * (float)k, 10, 1), p);
      }
    }
  }
  bool pointer(const PointerEvent& e, SkPoint q) override {
    const int row = (int)std::floor(q.y() / kRow), part = row >= 0 && row < (int)fOrder.size() ? fOrder[(size_t)row] : -1;
    const bool busy = !fNow.empty() || !fDone.empty();
    if (e.kind == PointerEvent::Down && e.button == 0) {
      fDrag = busy ? -1 : part;
      fMoved = false;
      fFrom = q.y();
      fWas = fOrder;
      return true;
    }
    if (e.kind == PointerEvent::Move) {
      if (fDrag >= 0 && fDrag != kOther && !isKit(fDrag) && !busy && (fMoved || std::fabs(q.y() - fFrom) > 5)) {
        fMoved = true;
        const int home = (int)(std::find(fWas.begin(), fWas.end(), fDrag) - fWas.begin());
        fHeldY = std::clamp(home * kRow + q.y() - fFrom, 0.f, kRow * (float)(fWas.size() - 2));
        std::vector<int> rest = fWas, o;
        std::erase_if(rest, [&](int q) { return q == fDrag || isKit(q); });
        float best = 1e9f;
        for (size_t at = 0; at < rest.size(); ++at) {  // Other is the last of them: in front of it at the latest
          std::vector<int> t = rest;
          t.insert(t.begin() + (long)at, fDrag);
          t = unmixOrder(t);
          if (!fMore) std::erase_if(t, isMore);
          const float off = std::fabs((float)(std::find(t.begin(), t.end(), fDrag) - t.begin()) * kRow - fHeldY);
          if (off < best) { best = off; o = t; }
        }
        if (o != fOrder) order(o, true);
        invalidate();
      } else if (fDrag < 0 && part != fHot) { fHot = part; invalidate(); }
      return true;
    }
    if (e.kind != PointerEvent::Up) return false;
    const int d = std::exchange(fDrag, -1);
    if (std::exchange(fMoved, false)) {
      fY[d].w.jump(fHeldY / kRow);  // from the hand into its place
      fY[d].to = -1;
      order(fOrder, true);
      if (fOrder != fWas && onOrder) onOrder(fOrder);
    } else if (d >= 0 && d == part && !busy) {
      fKeep[(size_t)d] = !fKeep[(size_t)d];
      invalidate();
      fChanged();
    }
    return true;
  }
  void hoverChanged() override { fHot = -1; invalidate(); }
  std::string describe() const override {
    std::string s = "unmix parts:";
    for (int p : fOrder) if (fKeep[(size_t)p]) s += " " + stemModel("um")->stems[(size_t)p] + ",";
    return s;
  }

 private:
  bool kitOn() const { return fKeep[kKick] || fKeep[kSnare] || fKeep[kToms]; }
  std::vector<bool>& fKeep;
  std::function<void()> fChanged;
  bool fMore = false;
  std::vector<int> fOrder, fNow, fDone;
  ui::Glide fY[kUnmixParts];
  int fHot = -1, fDrag = -1;  // fDrag: the part under the pressed button
  bool fMoved = false;        // and it has left its place
  float fFrom = 0, fHeldY = 0;
  std::vector<int> fWas;      // the order when it was picked up
};

// a window with several sounds to compare by ear: each has a button and its waveform, and the next one goes on from the same place
class ListenPanel : public Panel {
 public:
  ListenPanel(AiServices& ai, float w, const std::string& title) : Panel(w, title), fAi(ai) {}
  ~ListenPanel() override { drop(); }

 protected:
  struct Row { Button* play = nullptr; StemLane* lane = nullptr; };
  Row listenRow(View* r, size_t i, float peak, const std::string& tip) {
    Heard& h = fParts[i];
    Row w;
    w.play = r->add<Button>("▶", [this, i] { if (fPlaying == (int)i) hush(); else play((int)i, place()); });
    w.play->width(34);
    w.play->tip = tip;
    r->add<Label>(h.part.name, 2, Label::Ink)->oneLine().width(104);
    w.lane = r->add<StemLane>(h, peak);
    w.lane->tip = "Click to listen from here";
    w.lane->onPick = [this, i](double p) { fFrom = p * fParts[i].seconds(); play((int)i, fFrom); };
    return w;
  }
  float loudest() const { float p = 0; if (!fParts.empty()) for (auto& q : fParts[0].pic) p = std::max({p, -q.first, q.second}); return p; }
  double place() const { return fPlaying >= 0 ? fAt + (now() - fT0) : fFrom; }  // where the next one starts: the same place
  void play(int i, double at) {
    if (!fAi.bridge.hear || i >= (int)fParts.size()) return;
    const double len = fParts[(size_t)i].seconds();
    if (at >= len) at = 0;
    if (fPlaying >= 0) quiet();
    fTicket = fAi.bridge.hear(fParts[(size_t)i].part, at);
    fPlaying = i;
    fAt = at;
    fT0 = now();
    fRows[(size_t)i].play->setText("■");
    fRows[(size_t)i].play->setOn(true);
    animate();
  }
  void quiet() {  // the row only
    Row& r = fRows[(size_t)fPlaying];
    r.play->setText("▶");
    r.play->setOn(false);
    r.lane->line(-1);
    fPlaying = -1;
  }
  void hush() {
    if (fPlaying < 0) return;
    quiet();
    if (fAi.bridge.hush) fAi.bridge.hush();
  }
  bool tick(double t) override {
    if (fPlaying < 0) return false;
    const double len = fParts[(size_t)fPlaying].seconds(), at = fAt + (t - fT0);
    if (at >= len || !fAi.bridge.hearing(fTicket)) { quiet(); return false; }  // its end, or another sound took over
    fRows[(size_t)fPlaying].lane->line(at / len);
    return true;
  }
  void stilled() override { hush(); }
  // the audio is let go: stopped, and once the sound engine has faded it out it gives its hold on the samples back
  void drop() {
    if (fParts.empty()) return;
    const bool mine = fPlaying >= 0;
    fPlaying = -1;
    if (mine && fAi.bridge.hush) fAi.bridge.hush();
    if (!fTicket) return;
    fTicket = 0;
    AiServices* A = &fAi;
    A->work([A](Jobs::Cancel) -> std::function<void()> {
      std::this_thread::sleep_for(std::chrono::milliseconds(80));
      return [A] { if (A->bridge.hearing) A->bridge.hearing(0); };
    });
  }

  AiServices& fAi;
  std::vector<Heard> fParts;  // [0] = the original
  std::vector<Row> fRows;
  int fPlaying = -1, fTicket = 0;
  double fAt = 0, fT0 = 0, fFrom = 0;  // it plays from fAt since fT0; fFrom: where a click last put the start
};

class SplitView : public ListenPanel {
 public:
  SplitView(AiServices& ai, const std::string& path, const std::string& clip) : ListenPanel(ai, 560, "Split into stems"), fPath(path), fClip(clip) {
    View* f = add<View>();
    f->row().gap(6).alignItems(1);
    fFile = f->add<Label>("", 2, Label::Lab);
    fFile->grow();
    f->add<Button>("Choose audio…", [this] {
      window()->host().openFileDialog([this](std::vector<std::string> p) { if (!p.empty()) { fPath = p[0]; fClip.clear(); if (!fBusy) showParts({}); forget(); refresh(); } });
    });
    fModels = add<View>();
    fModels->gap(8);
    for (auto& m : stemModels()) {
      View* row = fModels->add<View>();
      row->row().gap(8).alignItems(1);
      auto* b = row->add<Button>(m.label, [this, k = m.key] { if (fBusy || k == fKey) return; fKey = k; fKeep.clear(); refresh(); });
      b->width(210);
      fModelBtns.push_back({m.key, b});
      row->add<Label>(m.model + " · " + m.best, 1, Label::Mut)->grow().shrink(1);
    }
    fStems = add<View>();
    fStems->row().gap(10).wrap();
    fUnmix = add<View>();
    fUnmix->gap(6);
    usualParts();
    fList = fUnmix->add<UnmixList>(fKeep, [this] { say(); });
    fList->order(unmixOrder(), false);
    fList->onOrder = [this](const std::vector<int>& o) { ownOrder(o); };
    fMore = fUnmix->add<Button>("More: kick, snare, toms, strings, synth", [this] {
      fMore->setHidden(true);
      fList->more();
      relayout();
    });
    fMore->tip = "Parts for songs that have them. Each is a 74 MB download once";
    View* opt = fUnmix->add<View>();
    opt->row().gap(8).alignItems(1);
    fHow = opt->add<Label>("", 2, Label::Lab);
    fHow->grow().shrink(1);
    fUsual = opt->add<Button>("Usual order", [this] { if (!fBusy) ownOrder({}); });
    fUsual->tip = "Back to the order that measured cleanest";
    const std::vector<std::pair<std::string, std::string>> q = {{"0", "Fast"}, {"1", "Balanced"}, {"2", "High"}};
    auto* seg = opt->add<frame::SegRow>(q, "quality", [this](const std::string& v) {
      if (fBusy) return;
      fQuality = v[0] - '0';
      fSeg->setValue(v);
      say();
    });
    seg->width(frame::SegRow::widthOf(q));
    fSeg = seg;
    fSeg->setValue("1");
    addWork(this, fSign, fPhase, fBar);
    View* bot = add<View>();
    bot->row().gap(6).justify(2);
    fGo = bot->add<Button>("Split", [this] { go(); });
    fListen = add<View>();
    fListen->gap(4);
    fListen->setHidden(true);
    refresh();
  }
  ~SplitView() override { *fCancel = true; }
  void usualParts() {
    fKeep.assign(kUnmixParts, true);
    for (int p = 0; p < kUnmixParts; ++p) if (isMore(p)) fKeep[(size_t)p] = false;
  }
  bool folded() const { return fKey == "um" && !fParts.empty(); }
  SplitWant want() const { return {fKey, fKeep, fQuality, fOrder}; }
  void ownOrder(std::vector<int> o) {
    std::erase_if(o, [](int p) { return p == kOther || isKit(p); });
    if (unmixOrder(o) == unmixOrder()) o.clear();
    fOrder = o;
    fList->order(unmixOrder(o), true);
    say();
  }
  void refresh() {
    fFile->setText(fPath.empty() ? "No audio chosen" : U8(fs::u8path(fPath).filename()));
    const StemModel* m = stemModel(fKey);
    const bool um = fKey == "um";
    for (auto& [k, b] : fModelBtns) b->setOn(k == fKey);
    fStems->clearChildren();
    fStems->setHidden(um);
    fUnmix->setHidden(!um || folded());
    if (um && fKeep.size() != kUnmixParts) usualParts();
    if (fKeep.size() != m->stems.size()) fKeep.assign(m->stems.size(), true);
    for (size_t i = 0; i < m->stems.size() && !um; ++i) {
      View* s = fStems->add<View>();
      s->row().gap(4).alignItems(1);
      s->add<ui::Toggle>(fKeep[i], [this, i](bool on) { fKeep[i] = on; });
      s->add<Label>(m->stems[i], 2, Label::Lab);
    }
    say();
    relayout();
  }
  void say() {  // what this choice still has to download
    if (fBusy) return;
    const size_t n = unmixPlan(fKeep, fQuality, fOrder).size(), usual = unmixPlan(fKeep, fQuality).size();
    fUsual->setHidden(fOrder.empty());
    fHow->setText(fOrder.empty() ? "Drag a part up to take it out first" : "Own order: " + std::to_string(n) + (n == 1 ? " pass" : " passes") + (n > usual ? ", slower" : ""));
    double mb = 0;
    const bool ready = fAi.splitter.ready(want(), &mb);
    fPhase->setText(fKey == "quick" ? "Built in: nothing to download." : ready ? "Models ready." : "Downloads " + f1(mb) + " MB once, then works offline.");
  }
  void go() {
    if (fBusy) { *fCancel = true; fGo->setText("Stopping…"); return; }
    if (folded()) { putBy(); showParts({}); return; }
    if (fPath.empty()) { window()->notify("Choose an audio file (WAV) first.", 2); return; }
    if (std::count(fKeep.begin(), fKeep.end(), true) == 0) { window()->notify("Tick a part first.", 2); return; }
    putBy();
    showParts({});
    fBar->set(0);
    fBusy = true;
    fCancel = std::make_shared<std::atomic<bool>>(false);  // the job keeps its own: this window may close before it ends
    fGo->setText("Stop");
    fUsual->setEnabled(false);
    fSeg->setEnabled(false);
    const std::string key = fKey, path = fPath, clip = fClip;
    const SplitWant ask = want();
    AiServices* A = &fAi;
    SplitView* self = this;
    Window* w = &fAi.win;  // not window(): a panel can start a job before it is attached (the constructor)
    auto alive = [w, self, l = life()] { return !l.expired() && w->hasLayer(self); };
    fAi.work([A, key, path, clip, ask, self, w, alive, stop = fCancel](Jobs::Cancel) -> std::function<void()> {
      Audio in;
      std::string err;
      SplitResult res;
      bool ok = readWav(path, in, err);
      if (std::getenv("FN_VERBOSE")) std::printf("split job: read %d\n", (int)ok);
      if (ok)
        ok = A->splitter.split(ask, in, res, [A, self, ask, alive](const SplitProgress& p) {
          A->jobs.post([self, p, ask, alive] {
            if (!alive()) return;
            self->fPhase->setText(p.phase == "runtime" ? "Getting ONNX Runtime… " + f1(p.mb) + " MB"
                                  : p.phase == "download" ? "Downloading model… " + f1(p.mb) + " MB"
                                  : p.phase == "load" ? "Loading model…" : p.phase == "run" ? (p.steps > 1 ? "Step " + std::to_string(p.step + 1) + " of " + std::to_string(p.steps) + "…" : "Splitting…") : "Done");
            self->fBar->set((p.step + p.frac) / std::max(1, p.steps));
            if (ask.key == "um" && p.phase == "run") {
              std::vector<int> now, done;
              const auto plan = unmixPlan(ask.keep, ask.quality, ask.order);
              for (int k = (int)plan.size(); k-- > 0;)  // from the end: a part that a later step takes again is not done yet
                for (int q : plan[(size_t)k].parts) {
                  if (!ask.keep.empty() && !ask.keep[(size_t)q]) continue;
                  if (k == p.step) now.push_back(q);
                  else if (k < p.step && std::find(now.begin(), now.end(), q) == now.end()) done.push_back(q);
                }
              for (int k = p.step + 1; k < (int)plan.size(); ++k)
                for (int q : plan[(size_t)k].parts) std::erase(done, q);
              self->fList->work(now, done);
            }
            if (p.phase == "runtime" || p.phase == "download") self->fSign->work(ui::Sign::Dish, (float)p.frac);
            else if (p.phase == "done") self->fSign->rest();
            else self->fSign->work(ui::Sign::Prism, p.phase == "run" ? (float)p.frac : 0.f);
          });
        }, *stop, err);
      if (std::getenv("FN_VERBOSE")) std::printf("split job: split %d %s\n", (int)ok, err.c_str());
      std::vector<std::string> files;
      auto parts = std::make_shared<std::vector<Heard>>();
      if (ok) {
        const std::string out = A->dir + "/stems/" + U8(fs::u8path(path).stem()) + "-" + key;
        std::error_code ec;
        fs::create_directories(fs::u8path(out), ec);
        std::vector<int> turn;  // Unmix: as its list shows them, the kit beside Drums
        if (ask.key == "um") turn = unmixOrder();
        else for (size_t i = 0; i < res.stems.size(); ++i) turn.push_back((int)i);
        for (const int at : turn) {
          const size_t i = (size_t)at;
          if (i >= res.stems.size() || res.stems[i].ch.empty()) continue;
          const std::string f = out + "/" + (i < res.names.size() ? res.names[i] : "stem" + std::to_string(i)) + ".wav";
          if (writeWav(f, res.stems[i], err)) files.push_back(f);
          const StemModel* m = stemModel(key);
          parts->push_back(heardOf(std::move(res.stems[i]), in, i < res.names.size() ? res.names[i] : "Stem " + std::to_string(i + 1),
                                   i < m->colors.size() ? m->colors[i] : 0xff4cc9f0));
          parts->back().on = !parts->back().silent();
        }
        parts->insert(parts->begin(), heardOf(in, in, "Original", 0xffc9ccd6));
      }
      const double secs = res.seconds;
      if (std::getenv("FN_VERBOSE")) std::printf("split job: wrote %d\n", (int)files.size());
      return [A, self, alive, ok, err, files, secs, path, clip, parts, ask] {
        A->lastSplitInfo = ok ? std::to_string(files.size()) + (files.size() == 1 ? " stem in " : " stems in ") + f1(secs) + " s" : err;
        if (!alive()) return;
        self->fBusy = false;
        self->fSign->rest();
        self->fList->work({}, {});
        self->fUsual->setEnabled(true);
        self->fSeg->setEnabled(true);
        self->fGo->setText("Split");
        if (!ok) { self->fPhase->setText(err == "stopped" ? "Stopped." : "Could not split: " + err); return; }
        self->fFolder = files.empty() ? A->dir : U8(fs::u8path(files[0]).parent_path());
        self->fPhase->setText(A->lastSplitInfo + ". Also saved in " + self->fFolder);
        self->fBar->set(1);
        self->fDoneClip = clip;
        self->fDoneName = U8(fs::u8path(path).stem());
        self->fSays = ask.key != "um" ? stemModel(ask.key)->label : std::string(ask.quality == 0 ? "Fast" : ask.quality == 1 ? "Balanced" : "High") + (ask.order.empty() ? "" : ", own order");
        self->showParts(std::move(*parts));
      };
    });
  }

  // ---- listen, compare, choose: a row for the original and one for each stem
  void showParts(std::vector<Heard> v) {
    drop();
    fParts = std::move(v);
    fAt = fFrom = 0;
    fLastShown = false;
    build();
  }
  // the result that is left is kept beside the next one, so that both can be heard. Not when it is too long for this computer
  void putBy() {
    if (fParts.empty()) return;
    if (fLastShown) { std::swap(fParts, fLast); std::swap(fSays, fLastSays); fLastShown = false; }
    hush();
    uint64_t bytes = 0;
    for (auto& h : fParts) if (h.part.L) bytes += h.part.L->size() * sizeof(float) * 2;
    forget();
    if (bytes > physicalMemory() / 8) return;
    fLast = fParts;
    fLastSays = fSays;
  }
  void forget() { fLast.clear(); fLastSays.clear(); fLastShown = false; }
  void other(bool last) {  // the other result; what plays goes on in it, from the same place
    if (last == fLastShown || fLast.empty()) return;
    const std::string was = fPlaying >= 0 ? fParts[(size_t)fPlaying].part.name : "";
    const double at = place();
    if (fPlaying >= 0) quiet();
    std::swap(fParts, fLast);
    std::swap(fSays, fLastSays);
    fLastShown = last;
    build();
    fFrom = at;
    for (size_t i = 0; i < fParts.size() && !was.empty(); ++i) if (fParts[i].part.name == was) { play((int)i, at); return; }
    if (!was.empty() && fAi.bridge.hush) fAi.bridge.hush();
  }
  void build() {
    fListen->clearChildren();
    fRows.clear();
    fAdd = nullptr;
    fListen->setHidden(fParts.empty());
    fModels->setHidden(folded());  // seven parts to listen to and the choices together are taller than a small screen
    fUnmix->setHidden(fKey != "um" || folded());
    if (!fBusy) fGo->setText(folded() ? "Split again" : "Split");
    if (fParts.empty()) { relayout(); return; }
    fListen->add<Label>("Listen, then choose which ones become tracks", 2, Label::Ink, 600);
    if (!fLast.empty()) {
      const std::vector<std::pair<std::string, std::string>> two = {{"new", "New: " + (fLastShown ? fLastSays : fSays)}, {"last", "Last: " + (fLastShown ? fSays : fLastSays)}};
      auto* seg = fListen->add<frame::SegRow>(two, "result", [this](const std::string& v) {
        fAi.work([this, v, l = life()](Jobs::Cancel) -> std::function<void()> {  // a moment later: it takes this row away
          return [this, v, l] { if (!l.expired()) other(v == "last"); };
        });
      });
      seg->width(frame::SegRow::widthOf(two));
      seg->setValue(fLastShown ? "last" : "new");
      seg->tip = "Compare both results: what plays goes on from the same place";
    }
    const float peak = loudest();
    for (size_t i = 0; i < fParts.size(); ++i) {
      Heard& h = fParts[i];
      View* r = fListen->add<View>();
      r->row().gap(8).alignItems(1);
      if (i) {
        auto* t = r->add<ui::Toggle>(h.on, [this, i](bool on) { fParts[i].on = on; fRows[i].lane->dim(!on); choose(); });
        t->tip = "On: " + h.part.name + " becomes a track";
      } else r->add<View>()->width(30);
      Row w = listenRow(r, i, peak, i ? "Listen to " + h.part.name + ". While another one plays, it goes on from the same place" : std::string("Listen to audio before split"));
      w.lane->dim(i && !h.on);
      Label* l = r->add<Label>(h.silent() ? "silent" : f1(h.db) + " dB", 1, Label::Mut);
      l->oneLine().width(56);
      fRows.push_back(w);
    }
    View* b = fListen->add<View>();
    b->row().gap(6).alignItems(1);
    b->add<Label>(fDoneClip.empty() ? "" : "Tracks take place of clip", 1, Label::Mut)->grow().shrink(1);
    fLay = nullptr;
    if (!fDoneClip.empty() && fAi.bridge.addLayers) {
      fLay = b->add<Button>("Keep in clip as layers", [this] { addLayers(); });
      fLay->tip = "The clip stays as it is. In its Spectrum view each part can be hidden, heard alone, turned down and edited";
    }
    fAdd = b->add<Button>("", [this] { addTracks(); });
    fAdd->setOn(true);
    choose();
    relayout();
  }
  void choose() {
    size_t n = 0;
    for (size_t i = 1; i < fParts.size(); ++i) n += fParts[i].on;
    fAdd->setText(n == 0 ? "Choose a stem" : n == 1 ? "Add 1 track" : "Add " + std::to_string(n) + " tracks");
    fAdd->setEnabled(n > 0);
    if (fLay) fLay->setEnabled(n > 0);
  }
  void addTracks() {
    std::vector<StemPart> v;
    for (size_t i = 1; i < fParts.size(); ++i) if (fParts[i].on) v.push_back(fParts[i].part);
    if (v.empty()) return;
    hush();
    std::string said;
    Window* w = window();
    if (fAi.bridge.addStems && fAi.bridge.addStems(fDoneClip, v, fDoneClip.empty() ? fDoneName : "the clip", said)) {
      w->notify(said, 1);
      w->closeLayer(this);
      return;
    }
    fPhase->setText(said.empty() ? "No song is open. The stems are saved in " + fFolder : said);
  }
  void addLayers() {
    std::vector<StemPart> v;
    for (size_t i = 1; i < fParts.size(); ++i) if (fParts[i].on) v.push_back(fParts[i].part);
    if (v.empty()) return;
    hush();
    std::string said;
    Window* w = window();
    const StemPart whole = fParts[0].part;
    if (fAi.bridge.addLayers(fDoneClip, whole, v, said)) {
      w->notify(said, 1);
      w->closeLayer(this);
    } else fPhase->setText(said);
  }
  std::string describe() const override { return "split"; }
  ui::SignView* fSign;
  Label* fPhase;
  Bar* fBar;
  Button* fGo;
  bool fBusy = false;
  std::shared_ptr<std::atomic<bool>> fCancel = std::make_shared<std::atomic<bool>>(false);

 private:
  std::string fPath, fClip, fKey = "um";  // fClip: the song's clip that plays fPath, "" = a file
  Label* fFile;
  View *fModels, *fStems, *fUnmix;
  UnmixList* fList;
  frame::SegRow* fSeg;
  Label* fHow;
  Button* fUsual;
  Button* fMore = nullptr;
  int fQuality = 1;
  std::vector<int> fOrder;    // own order of Unmix, empty = the usual one
  // after the split
  std::vector<Heard> fLast;   // the other of the two results
  std::string fSays, fLastSays;  // how each was made
  bool fLastShown = false;    // fParts is the older one
  View* fListen = nullptr;
  Button *fAdd = nullptr, *fLay = nullptr;
  std::string fDoneClip, fDoneName, fFolder;
  std::vector<bool> fKeep;
  std::vector<std::pair<std::string, Button*>> fModelBtns;
};
}  // namespace

View* AiServices::openSplit(const std::string& wav, const std::string& clip) { return win.openLayer(std::make_unique<SplitView>(*this, wav, clip), {70, 60}, false, false); }

// ======================================================================= Find Instrument
namespace {
class FindView : public ListenPanel {
 public:
  FindView(AiServices& ai, const AiServices::FindStart& q) : ListenPanel(ai, 560, "Find Instrument"), fQ(q) {
    auto at = [](double s) { char b[24]; std::snprintf(b, sizeof b, "%d:%04.1f", (int)s / 60, std::fmod(s, 60)); return std::string(b); };
    auto hz = [](double f) { return f < 1000 ? std::to_string((int)std::lround(f)) + " Hz" : f1(f / 1000) + " kHz"; };
    add<Label>("Marked: " + at(q.mark.t0) + " to " + at(q.mark.t1) + ", " + hz(q.mark.f0) + " to " + hz(q.mark.f1) + (q.layerName.empty() ? "" : ", in " + q.layerName), 2, Label::Lab);
    addWork(this, fSign, fPhase, fBar);
    fListen = add<View>();
    fListen->gap(4);
    fListen->setHidden(true);
    View* bot = add<View>();
    bot->row().gap(6).justify(2);
    fGo = bot->add<Button>("Find", [this] { if (fBusy) { *fCancel = true; fPhase->setText("Stopping\u2026"); } else look(); });
    double mb = 0;
    SplitWant w;
    w.key = "find";
    if (fAi.splitter.ready(w, &mb)) look();
    else fPhase->setText("Downloads " + f1(mb / 1000) + " GB once, then works offline.");
  }
  ~FindView() override { *fCancel = true; }
  std::string describe() const override { return "find instrument"; }

 private:
  // job thread: part of the sound (all of it: n = 0)
  static Audio soundOf(const StemPart& p, size_t from = 0, size_t n = 0) {
    Audio a;
    a.sr = p.rate;
    for (auto* c : {p.L.get(), p.R.get()}) {
      const size_t b = std::min(from, c->size()), e = n ? std::min(c->size(), b + n) : c->size();
      a.ch.emplace_back(c->begin() + (long)b, c->begin() + (long)e);
    }
    return a;
  }
  // one split; then what it found, on the UI thread
  void work(SplitWant w, const std::string& doing, std::function<std::function<void()>(SplitResult&, const Audio&)> then) {
    fBusy = true;
    fCancel = std::make_shared<std::atomic<bool>>(false);
    fGo->setText("Stop");
    fGo->setHidden(false);
    fBar->set(0);
    for (Button* b : fTake) b->setEnabled(false);
    AiServices* A = &fAi;
    Window* win = &fAi.win;
    auto alive = [win, self = (View*)this, l = life()] { return !l.expired() && win->hasLayer(self); };
    const bool some = w.key == "find";
    fAi.work([this, A, w, doing, then, alive, some, stop = fCancel, sound = fQ.sound](Jobs::Cancel) mutable -> std::function<void()> {
      const double len = (double)sound.L->size() / sound.rate, t = some ? findFrom(w.mark, len) : 0;
      const Audio in = some ? soundOf(sound, (size_t)(t * sound.rate), (size_t)(kFindSamples / 44100.0 * sound.rate)) : soundOf(sound);
      w.mark.t0 -= t;
      w.mark.t1 -= t;
      SplitResult res;
      std::string err;
      const bool ok = A->splitter.split(w, in, res, [A, this, doing, alive](const SplitProgress& p) {
        A->jobs.post([this, p, doing, alive] {
          if (!alive()) return;
          const bool net = p.phase == "runtime" || p.phase == "download";
          fPhase->setText(net ? "Downloading model\u2026 " + f1(p.mb) + " MB" : p.phase == "load" ? "Loading model\u2026" : doing);
          fBar->set(p.frac);
          if (p.phase == "done") fSign->rest();
          else fSign->work(net ? ui::Sign::Dish : ui::Sign::Prism, (float)p.frac);
        });
      }, *stop, err);
      std::function<void()> show = ok ? then(res, in) : nullptr;
      return [this, alive, ok, err, show] {
        if (!alive()) return;
        fBusy = false;
        fSign->rest();
        fGo->setText("Find");
        fGo->setHidden(!fFound.empty() || ok);  // the same mark gives the same answer
        for (Button* b : fTake) b->setEnabled(true);
        if (!ok) { fBar->set(0); fPhase->setText(err == "stopped" ? "Stopped." : "Could not do it: " + err); return; }
        fBar->set(1);
        show();
      };
    });
  }
  void look() {
    hush();
    SplitWant w;
    w.key = "find";
    w.mark = fQ.mark;
    work(w, "Listening for 53 instruments\u2026", [this](SplitResult& r, const Audio& in) -> std::function<void()> {
      auto v = std::make_shared<std::vector<Heard>>();
      v->push_back(heardOf(in, in, "Everything", 0xffc9ccd6));  // colour: as the original in a split
      for (size_t i = 0; i < r.stems.size(); ++i) v->push_back(heardOf(std::move(r.stems[i]), in, r.found[i].name, guessColor(i)));
      return [this, v, found = r.found] { show(std::move(*v), found); };
    });
  }
  void show(std::vector<Heard> v, const std::vector<FoundPart>& found) {
    drop();
    fParts = std::move(v);
    fFound = found;
    fFrom = std::max(0.0, fQ.mark.t0 - findFrom(fQ.mark, (double)fQ.sound.L->size() / fQ.sound.rate));  // listening starts at the mark
    fListen->clearChildren();
    fRows.clear();
    fTake.clear();
    fListen->setHidden(false);
    fPhase->setText(found.empty() ? "None of the 53 instruments fits. Mark a place where it stands out more." : "Best guess first: how much of the marked sound each one explains.");
    const float peak = loudest();
    for (size_t i = 0; i < fParts.size(); ++i) {
      View* r = fListen->add<View>();
      r->row().gap(8).alignItems(1);
      fRows.push_back(listenRow(r, i, peak, i ? "Listen to " + fParts[i].part.name + " alone" : std::string("Listen to these seconds as they are")));
      r->add<Label>(i ? std::to_string((int)std::lround(found[i - 1].share * 100)) + " %" : "", 1, Label::Mut)->oneLine().width(36);
      if (!i) { r->add<View>()->width(76); continue; }
      Button* b = r->add<Button>("Take out", [this, i] { take(i); });
      b->width(76);
      b->tip = "Take " + fParts[i].part.name + " out of " + (fQ.layerName.empty() ? "the whole clip" : fQ.layerName) + ", as a layer of its own";
      fTake.push_back(b);
    }
    relayout();
  }
  void take(size_t i) {
    if (fBusy) return;
    hush();
    SplitWant w;
    w.key = "one:" + fFound[i - 1].key;
    const std::string name = fFound[i - 1].name;
    const uint32_t color = guessColor(i - 1);
    work(w, "Taking " + name + " out of the whole clip\u2026", [this, name, color](SplitResult& r, const Audio& in) -> std::function<void()> {
      auto h = std::make_shared<Heard>(heardOf(std::move(r.stems[0]), in, name, color));
      return [this, h] {
        std::string said;
        Window* win = window();
        if (fAi.bridge.addLayer && fAi.bridge.addLayer(fQ.clip, fQ.layer, fQ.sound, h->part, said)) {
          win->notify(said, 1);
          win->closeLayer(this);
        } else fPhase->setText(said.empty() ? "No song is open." : said);
      };
    });
  }

  AiServices::FindStart fQ;
  ui::SignView* fSign;
  Label* fPhase;
  Bar* fBar;
  Button* fGo;
  View* fListen;
  std::vector<Button*> fTake;
  std::vector<FoundPart> fFound;
  bool fBusy = false;
  std::shared_ptr<std::atomic<bool>> fCancel = std::make_shared<std::atomic<bool>>(false);
};
}  // namespace

View* AiServices::openFind(const FindStart& q) { return win.openLayer(std::make_unique<FindView>(*this, q), {90, 80}, false, false); }

// ======================================================================= AI voices (stage 15b)

namespace {
class VoiceView : public Panel {
 public:
  VoiceView(AiServices& ai, const std::string& path) : Panel(560, "AI voices"), fAi(ai), fPath(path) {
    fModel = add<Label>("", 1, Label::Mut);
    View* f = add<View>();
    f->row().gap(6).alignItems(1);
    fFile = f->add<Label>("", 2, Label::Lab);
    fFile->grow();
    f->add<Button>("Choose recording…", [this] {
      window()->host().openFileDialog([this](std::vector<std::string> p) { if (!p.empty()) { fPath = p[0]; refresh(); } });
    })->tip = "A WAV of singing or talking: it is sung again with the voice you pick";
    add<Label>("Voice", 2, Label::Lab);
    fList = add<View>();
    fList->gap(3);
    View* mk = add<View>();
    mk->row().gap(6).alignItems(1);
    mk->add<Button>("Make a voice from an example…", [this] {
      window()->host().openFileDialog([this](std::vector<std::string> p) { if (!p.empty()) make(p[0]); });
    })->tip = "10 to 30 seconds of one person singing or talking (a WAV), kept for every song";
    addWork(this, fSign, fPhase, fBar);
    View* bot = add<View>();
    bot->row().gap(6).justify(2);
    fGo = bot->add<Button>("Sing with this voice", [this] { go(); });
    refresh();
  }
  void refresh() {
    fFile->setText(fPath.empty() ? "No recording chosen" : U8(fs::u8path(fPath).filename()));
    const double mb = fAi.voice.downloadMb();
    fModel->setText("OpenVoice V2 (MyShell, MIT) on this computer's processor. " +
                    (mb > 0.05 ? "Downloads " + f1(mb) + " MB once, then works offline." : std::string("Model ready.")));
    fVoices = fAi.voice.voices();
    if (fSel.empty() && !fVoices.empty()) fSel = fVoices[0].id;
    fList->clearChildren();
    fBtns.clear();
    for (auto& v : fVoices) {
      View* row = fList->add<View>();
      row->row().gap(8).alignItems(1);
      auto* b = row->add<Button>(v.name, [this, id = v.id] { fSel = id; for (auto& [k, x] : fBtns) x->setOn(k == fSel); });
      b->width(180);
      b->setOn(v.id == fSel);
      fBtns.push_back({v.id, b});
      row->add<Label>(v.builtin ? v.from + " (built in)" : v.from, 1, Label::Mut)->grow().shrink(1);
      if (!v.builtin)
        row->add<Button>("✕", [this, id = v.id] {
          fAi.voice.removeVoice(id);
          if (fSel == id) fSel.clear();
          refresh();
        })->tip = "Forget this voice";
    }
    relayout();
  }
  void make(const std::string& wav) {
    if (fBusy) { window()->notify("Wait for the current AI job to finish.", 2); return; }
    fBusy = true;
    fCancel = false;
    fPhase->setText("Listening to voice…");
    AiServices* A = &fAi;
    VoiceView* self = this;
    Window* w = &fAi.win;
    auto alive = [w, self, l = life()] { return !l.expired() && w->hasLayer(self); };
    fAi.work([A, wav, self, alive](Jobs::Cancel c) -> std::function<void()> {
      Audio ex;
      std::string err;
      Voice v;
      bool ok = readWav(wav, ex, err);
      if (ok && !A->voice.encRun) ok = A->voice.ready([A, self, alive](double f, double mb) {
        A->jobs.post([self, f, mb, alive] { if (alive()) { self->fPhase->setText("Downloading voice model… " + f1(mb) + " MB"); self->fBar->set(f); self->fSign->work(ui::Sign::Dish, (float)f); } });
      }, c, err);
      const std::string name = U8(fs::u8path(wav).stem());
      if (ok) ok = A->voice.makeVoice(name, "made from " + U8(fs::u8path(wav).filename()), ex, v, err);
      return [A, self, alive, ok, err, v] {
        A->lastVoiceInfo = ok ? "voice " + v.name + " made" : err;
        if (!alive()) return;
        self->fBusy = false;
        self->fSign->rest();
        if (!ok) { self->fPhase->setText("Could not make voice: " + err); return; }
        self->fSel = v.id;
        self->refresh();
        self->fPhase->setText("Saved voice " + v.name + ". Pick a recording and press Sing.");
      };
    });
  }
  void go() {
    if (fBusy) { fCancel = true; fGo->setText("Stopping…"); return; }
    if (fPath.empty()) { window()->notify("Choose a recording (WAV) first.", 2); return; }
    const Voice* pick = nullptr;
    for (auto& v : fVoices) if (v.id == fSel) pick = &v;
    if (!pick) { window()->notify("Choose a voice first (or make one from an example).", 2); return; }
    fBusy = true;
    fCancel = false;
    fGo->setText("Stop");
    const std::string path = fPath;
    const Voice v = *pick;
    AiServices* A = &fAi;
    VoiceView* self = this;
    Window* w = &fAi.win;
    auto alive = [w, self, l = life()] { return !l.expired() && w->hasLayer(self); };
    fAi.work([A, path, v, self, alive, this](Jobs::Cancel) -> std::function<void()> {
      const auto t0 = std::chrono::steady_clock::now();
      Audio in, out;
      std::string err, file;
      auto say = [A, self, alive](const std::string& s, double f, bool loads) {
        A->jobs.post([self, s, f, loads, alive] {
          if (!alive()) return;
          self->fPhase->setText(s);
          self->fBar->set(f);
          if (loads) self->fSign->work(ui::Sign::Dish, (float)f); else self->fSign->rest();
        });
      };
      bool ok = readWav(path, in, err);
      if (ok && !A->voice.encRun) ok = A->voice.ready([&](double f, double mb) { say("Downloading voice model… " + f1(mb) + " MB", f, true); }, fCancel, err);
      if (ok) ok = A->voice.sing(in, v, out, [&](double f) { say("Singing with " + v.name + "…", f, false); }, fCancel, err);
      if (ok) {
        const std::string dir = A->dir + "/voice-ai/out";
        std::error_code ec;
        fs::create_directories(fs::u8path(dir), ec);
        std::string safe;
        for (char c : v.name) safe += std::isalnum((unsigned char)c) ? c : '-';
        file = dir + "/" + U8(fs::u8path(path).stem()) + "-" + safe + ".wav";
        ok = writeWav(file, out, err);
      }
      const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      return [A, self, alive, ok, err, file, secs, v] {
        A->lastVoiceInfo = ok ? "sung with " + v.name + " in " + f1(secs) + " s" : err;
        if (!alive()) return;
        self->fBusy = false;
        self->fSign->rest();
        self->fGo->setText("Sing with this voice");
        if (!ok) { self->fPhase->setText(err == "stopped" ? "Stopped." : "Could not sing: " + err); return; }
        const std::string added = A->bridge.addAudio ? A->bridge.addAudio({file}, v.name + " voice") : "";
        self->fPhase->setText("Done in " + f1(secs) + " s. " + (added.empty() ? "Saved as " + file : added));
        self->fBar->set(1);
      };
    });
  }
  std::string describe() const override { return "voices"; }
  ui::SignView* fSign;
  Label* fPhase;
  Bar* fBar;
  Button* fGo;
  bool fBusy = false;
  std::atomic<bool> fCancel{false};
  std::string fSel;

 private:
  AiServices& fAi;
  std::string fPath;
  Label *fFile, *fModel;
  View* fList;
  std::vector<Voice> fVoices;
  std::vector<std::pair<std::string, Button*>> fBtns;
};
}  // namespace

View* AiServices::openVoices(const std::string& wav) { return win.openLayer(std::make_unique<VoiceView>(*this, wav), {80, 60}, false, false); }

// ======================================================================= Samples (listening)

namespace {
class SamplesView : public Panel {
 public:
  explicit SamplesView(AiServices& ai) : Panel(620, "Samples: listen, find similar, fits this song"), fAi(ai) {
    View* r = add<View>();
    r->row().gap(6).alignItems(1);
    r->add<Button>("Add folder…", [this] {
      window()->host().openFolderDialog([this](std::string dir) {
        if (dir.empty()) return;
        fAi.samples.addFolder(dir);
        listen();
      });
    })->tip = "The folder and all sounds in it join your library";
    r->add<Button>("Listen now", [this] { listen(); });
    fFit = r->add<ui::Toggle>(false, [this](bool) { fill(); });
    r->add<Label>("Fits this song", 2, Label::Lab);
    fInfo = r->add<Label>("", 1, Label::Mut);
    fInfo->grow();
    auto* sv = add<ScrollView>();
    sv->height(380);
    fList = sv->content();
    fList->gap(2);
    fill();
    if (fAi.samples.todo()) listen();  // what is new gets listened to while the song is stopped
  }
  void listen() {
    if (fAi.bridge.playing && fAi.bridge.playing()) { fInfo->setText("Listening waits until song stops."); return; }
    if (fBusy || !fAi.samples.todo()) { fill(); return; }
    fBusy = true;
    fInfo->setText("Listening… " + std::to_string(fAi.samples.todo()) + " to go");
    // the library is only touched by this job until it reports back
    AiServices* A = &fAi;
    Window* w = &fAi.win;  // not window(): a panel can start a job before it is attached (the constructor)
    SamplesView* self = this;
    fAi.work([A, w, self, l = life()](Jobs::Cancel c) -> std::function<void()> {
      A->samples.runIdle(1 << 30, c);
      return [A, w, self, l] {
        A->saveSamples();
        if (l.expired() || !w->hasLayer(self)) return;
        self->fBusy = false;
        self->fill();
      };
    });
  }
  void fill() {
    if (fBusy) return;
    fList->clearChildren();
    SongKey sk;
    if (song::Song* s = fAi.bridge.song ? fAi.bridge.song() : nullptr) {
      std::vector<std::pair<int, double>> notes;
      for (auto& t : s->tracks) for (auto& c : t.clips) for (auto& n : c.notes) notes.push_back({n.p, n.l});
      sk = songKeyFromNotes(notes, s->bpm);
      if (const song::ChosenKey k = song::chosenKey(s->value()); k.root >= 0) sk.root = k.root, sk.mode = k.minor ? 1 : 0;
    }
    std::vector<std::pair<const Sample*, double>> rows;
    if (fSeed.fp.size()) rows = fAi.samples.similar(fSeed, 200, fSeedPath);
    else for (auto& s : fAi.samples.samples()) rows.push_back({&s, -1});
    int shown = 0;
    for (auto& [s, score] : rows) {
      Fit f = SampleLibrary::fits(s->a, sk);
      if (fFit->on() && (f.key == 0 || f.tempo == 0 || s->a.v < 2)) continue;
      if (++shown > 300) break;
      View* row = fList->add<View>();
      row->row().gap(8).alignItems(1);
      std::string words;
      for (auto& x : s->a.words) words += x + " ";
      auto* b = row->add<Button>(s->name, [this, s = s] { fSeed = s->a; fSeedPath = s->path; fInfo->setText("Like " + s->name); fill(); });
      b->width(220);
      b->tip = "Find similar";
      row->add<Label>(words, 1, Label::Accent)->width(130);
      row->add<Label>(keyName(s->a.keyRoot, s->a.keyMode) + (s->a.bpm > 0 ? " · " + std::to_string((int)std::lround(s->a.bpm)) + " BPM" : ""), 1, Label::Mut)->width(110);
      row->add<Label>(score >= 0 ? f1(score * 100) + " %" : (sk.root >= 0 ? f.why : s->a.kind), 1, Label::Mut)->grow().shrink(1);
    }
    if (!shown) fList->add<Label>(fAi.samples.samples().empty() ? "Add a folder of samples to start." : "Nothing fits.", 2, Label::Mut);
    if (fSeed.fp.empty())
      fInfo->setText(std::to_string(fAi.samples.samples().size()) + " samples" + (fAi.samples.todo() ? ", " + std::to_string(fAi.samples.todo()) + " not listened to yet" : ""));
    relayout();
  }
  std::string describe() const override { return "samples"; }
  bool fBusy = false;

 private:
  AiServices& fAi;
  ui::Toggle* fFit;
  Label* fInfo;
  View* fList;
  SampleInfo fSeed;
  std::string fSeedPath;
};
}  // namespace

View* AiServices::openSamples() { return win.openLayer(std::make_unique<SamplesView>(*this), {60, 60}, false, true); }

// ======================================================================= Cortex models

namespace {
class CortexView : public Panel {
 public:
  explicit CortexView(AiServices& ai) : Panel(520, "Cortex models"), fAi(ai) {
    fInfo = add<Label>("Asking model store…", 1, Label::Mut);
    fList = add<View>();
    fList->gap(4);
    AiServices* A = &fAi;
    Window* w = &ai.win;
    CortexView* self = this;
    fAi.work([A, w, self, l = life()](Jobs::Cancel) -> std::function<void()> {
      std::string err;
      bool online = false;
      const bool ok = A->cortex.refresh(err, &online);
      return [A, w, self, l, ok, err, online] {
        if (l.expired() || !w->hasLayer(self)) return;
        self->fInfo->setText(ok ? (online ? "Real-instrument models for Cortex: download once, then they play offline." : "Offline: last known list.")
                                : "Could not read model list: " + err);
        self->fill();
      };
    });
  }
  void fill() {
    fList->clearChildren();
    for (auto& m : fAi.cortex.models()) {
      View* row = fList->add<View>();
      row->row().gap(8).alignItems(1);
      row->add<Label>(m.name, 2, Label::Ink, 600)->width(170);
      row->add<Label>(f1(m.bytes / 1048576) + " MB · " + m.licence, 1, Label::Mut)->grow();
      auto* dish = row->add<ui::SignView>(ui::Sign::Dish, 20);
      dish->setHidden(true);
      auto* b = row->add<Button>(m.have ? "Installed" : "Download", nullptr);
      b->setEnabled(!m.have);
      b->onClick = [this, id = m.id, b, dish] { download(id, b, dish); };
    }
    relayout();
  }
  void download(const std::string& id, Button* b, ui::SignView* dish) {
    dish->work(ui::Sign::Dish, 0);
    b->setText("0 %");
    b->setEnabled(false);
    AiServices* A = &fAi;
    Window* w = &fAi.win;
    CortexView* self = this;
    fAi.work([A, w, self, l = life(), id, b, dish](Jobs::Cancel c) -> std::function<void()> {
      std::string err;
      const bool ok = A->cortex.download(id, [A, w, self, l, b, dish](double f, double) {
        A->jobs.post([w, self, l, b, dish, f] {
          if (l.expired() || !w->hasLayer(self) || !View::alive(b)) return;  // another download ended: the list is new
          b->setText(std::to_string((int)(f * 100)) + " %");
          dish->value((float)f);
        });
      }, c, err);
      return [A, w, self, l, ok, err] {
        if (ok && A->modelsChanged) A->modelsChanged();  // a Cortex of the song may be waiting for it
        if (l.expired() || !w->hasLayer(self)) return;
        if (!ok) self->fInfo->setText("Download failed: " + err);
        self->fill();
      };
    });
  }
  std::string describe() const override { return "cortex models"; }

 private:
  AiServices& fAi;
  Label* fInfo;
  View* fList;
};
}  // namespace

View* AiServices::openCortex() { return win.openLayer(std::make_unique<CortexView>(*this), {90, 70}, false, true); }

}  // namespace fn::ai
