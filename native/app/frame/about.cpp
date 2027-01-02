// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The About window (Ilja, 25 Dec 2026: "make it clean"; 31 Dec: "a picture each"). Left the wireframe axolotl, drawn live, swimming in
// flat water. Right the name, the version and eight ideas, each with a small wire model (about_pics.cpp). "More features" turns the
// whole window to the list with a line about each and the facts about this copy, "How it works" or a press on Shortest path turns it to
// the framework map (about_map.cpp).
// Sizes are points on a window 960 wide; a smaller app window makes all of it smaller (u), a narrow one leaves the axolotl out.
// At rest only the axolotl and the bubbles move: an overlay, 20 pictures a second (frame/axolotl.h, docs/perf/cpu-rules.md).
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "arrange/fortuan_logo.h"
#include "arrange/frame_bars.h"
#include "core/safe_text.h"
#include "frame/about_parts.h"
#include "frame/axolotl.h"
#include "frame/panels.h"
#include "frame/splash.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "yoga/Yoga.h"

namespace fn::frame {
using namespace ui;

namespace {

constexpr float kW = 960, kH = 600, kArt = 320, kPad = 40;  // the window, the picture in it, the air round the text

// the whole list: three columns, each with a picture, and a line about everything. Names say what a thing does: its own name in
// Fortuan means nothing to somebody who does not know it yet (Ilja, 31 Dec 2026)
struct Item { const char* name; const char* what; };
struct Column { const char* title; const char* pic; std::vector<Item> items; };
const std::vector<Column>& columns() {
  static const std::vector<Column> c = {
      {"Write", "follow", {
          {"Piano roll", "Notes with chance, slides, quantize and swing"},
          {"Chord matching", "Chords on top, matching notes below"},
          {"Part generator", "Melodies, basses, chords and rhythms to start from"},
          {"Retroactive recording", "Keeps what you just played, armed or not"},
          {"Voice to notes", "Hum a melody, an instrument plays it"},
          {"Neural synthesizer", "Train it on your own recordings"},
          {"Sample to instrument", "One recording becomes a drum kit or a synth"}}},
      {"Shape", "sound", {
          {"Audio warping", "Any recording locks to grid"},
          {"Pitch editor", "Reshape sung notes right on clip"},
          {"Stem separation", "Vocals, drums and more out of one recording"},
          {"Automation and modulators", "Curves, LFO, Random and Steps on any dial"},
          {"Groove transfer", "Feel of one clip, given to others"},
          {"Mix analysis", "Finds levels, clashes and mono problems"},
          {"Reference tracks", "Compare your mix, matched in loudness"}}},
      {"Play and work", "live", {
          {"Set list", "Several songs in a row, without a gap"},
          {"Ableton Push 1", "Display, pads, dials and mixer"},
          {"Shortcuts of other programs", "Keep keys you already know"},
          {"Version history", "Back to an earlier state of a song"},
          {"Engineers", "Answer questions, change a song when asked"},
          {"Own sound engine", "421Thalamus, built for steady playback"},
          {"Shortcut trainer", "Shows every shortcut on a small Fortuan"}}}};
  return c;
}

SkPaint fill(SkColor c) { SkPaint p; p.setAntiAlias(true); p.setColor(c); return p; }
SkPaint line(SkColor c, float w) { SkPaint p = fill(c); p.setStroke(true); p.setStrokeWidth(w); return p; }

// one line of text on a baseline; returns its width
float draw(SkCanvas* c, const SkFont& f, const std::string& s, float x, float base, SkColor col) {
  utf8::draw(c, s, x, base, f, fill(col));
  return utf8::width(f, s);
}

void place(View* v, float x, float y, float w, float h) {
  YGNodeStyleSetPositionType(v->node(), YGPositionTypeAbsolute);
  YGNodeStyleSetPosition(v->node(), YGEdgeLeft, x);
  YGNodeStyleSetPosition(v->node(), YGEdgeTop, y);
  v->width(w).height(h);
}

// ---- the picture: flat layers of water, each edge a wave, and the axolotl swimming in them. The same in every theme.
constexpr SkColor kWater[4] = {0xff1f4a68, 0xff1b3757, 0xff182a47, 0xff131f38};  // colour: the picture's water, light at the top
constexpr SkColor kSky = 0xff2b6a7c;     // colour: the picture's light over the water
constexpr SkColor kFoam = 0xff9fd8de;    // colour: the picture's thin light lines
constexpr SkColor kBody = 0xff1c2a58;    // colour: the axolotl's body
constexpr SkColor kMesh = 0xff4fe0c8;    // colour: the axolotl's lines, at the head: the pictures' teal
constexpr SkColor kMesh2 = 0xffb39bff;   // colour: and at the tail: the pictures' violet
constexpr SkColor kLight = 0xffffdf9e;   // colour: the light on its side: the pictures' amber
constexpr SkColor kGills = 0xffff9fc0;   // colour: the axolotl's gills and eyes: the pictures' pink

class AboutPicture : public AxolotlCard {
 public:
  AboutPicture() { tip.clear(); fRound = 16; screen = true; }
  float u = 1;
  std::string describe() const override { return "Axolotl"; }

  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRect b = bounds();
    const float rad = winCorner(14);  // the window's own corners on its side
    c->save();
    c->clipRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(b.left(), b.top(), b.right() + rad, b.bottom()), rad, rad), true);
    c->clipRect(b);
    c->drawRect(b, fill(kSky));
    const float top[4] = {0.155f, 0.40f, 0.62f, 0.82f}, high[4] = {7, 11, 13, 12}, from[4] = {0.3f, 2.1f, 4.4f, 0.9f}, waves[4] = {1.6f, 1.1f, 1.35f, 1.0f};
    for (int i = 0; i < 4; ++i) {
      SkPathBuilder p;
      p.moveTo(b.left() - 4, b.bottom() + 4);
      for (float px = -4; px <= b.width() + 4; px += 3) {
        const float k = px / b.width();
        p.lineTo(px, b.height() * top[i] + high[i] * u * std::sin(from[i] + k * waves[i] * 2 * (float)M_PI));
      }
      p.lineTo(b.right() + 4, b.bottom() + 4).close();
      const SkPath path = p.detach();
      c->drawPath(path, fill(kWater[i]));
      if (!i) c->drawPath(path, line(withAlpha(kFoam, 0.55f), 1));  // the surface
    }
    c->restore();
    useOverlay();
    arm();
  }

  void paintOverlay(SkCanvas* c, const Ctx& x) override {
    const SkRect b = bounds();
    const float t = turn() / 360;  // 0..1 over one round
    // bubbles: each goes up the whole way in a round or in half of one, so the round closes without a jump
    static const struct { float x, at, r; int speed; } kB[7] = {{.13f, .10f, 5, 1}, {.20f, .62f, 2.5f, 2}, {.84f, .35f, 4, 1}, {.90f, .80f, 7, 1}, {.78f, .05f, 2.5f, 2}, {.30f, .45f, 3, 1}, {.94f, .55f, 2, 2}};
    const float surface = b.height() * 0.17f, deep = b.height() + 10 * u;
    for (auto& q : kB) {
      const float k = std::fmod(t * (float)q.speed + q.at + 1, 1.f);
      const SkPoint at{b.width() * q.x + 5 * u * std::sin(k * 9 + q.at * 20), deep + (surface - deep) * k};
      const float a = std::min({k * 6, (1 - k) * 8, 1.f});
      c->drawCircle(at, q.r * u, line(withAlpha(kFoam, 0.55f * a), 1));
    }
    AxoLook k;
    k.line = kMesh; k.tail = kMesh2; k.gold = kGills; k.fill = kBody;
    k.lw = 0.6f; k.gw = 0.9f; k.sil = 1.5f; k.fine = 6; k.inner = 0.85f;
    k.rim = 1; k.rimLight = kLight;  // no line round it: light from the upper left (Ilja, 31 Dec 2026)
    // it does not spin: it looks round slowly, a little up and down with the water
    const float s = std::sin(t * 2 * (float)M_PI), unit = 113 * u;  // hands and tail stay in the picture over the whole turn
    drawAxolotl(c, {b.centerX(), b.height() * 0.50f + 5 * u * std::sin(t * 4 * (float)M_PI)}, unit, kFacing + 28 * s, k, 10, 8);
  }

 private:
  static constexpr float kFacing = -12;
};

// ---- a name in the whole list and the line about it
class ItemView : public View {
 public:
  explicit ItemView(const Item& i) : fI(i) {}
  float u = 1;
  bool hitSelf(SkPoint) const override { return false; }
  std::string describe() const override { return fI.name; }
  void paint(SkCanvas* c, const Ctx& x) override {
    draw(c, x.text.inter(600, 13 * u), fI.name, 0, 13 * u, x.th.ink);
    draw(c, x.text.inter(400, 11.5f * u), fI.what, 0, 29 * u, x.th.lab);
  }

 private:
  const Item& fI;
};

// ---- the window's buttons, in the one flat face, as large as the window allows
class AboutButton : public Button {
 public:
  enum Kind { Face, Main, Bare, Cross };  // Bare: only writing with an arrow, Cross: the X
  AboutButton(std::string text, Kind k, std::function<void()> f) : Button(std::move(text), std::move(f)), fKind(k) { label()->setHidden(true); glows = false; }
  float u = 1;
  bool back = false;  // the arrow points left, before the text
  float need(const TextKit& t) const { return utf8::width(t.inter(600, 12.5f * u), label()->text()) + (fKind == Bare ? 16 : 28) * u; }
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRect r = bounds();
    if (fKind == Face || fKind == Main || (fKind == Cross && hovered())) flatFace(c, x.th, r, {fKind == Main, hovered(), fPressed && hovered()});
    const SkColor ink = fKind == Main ? x.th.onAccent : fKind == Bare ? (hovered() ? x.th.ink : x.th.accent) : hovered() ? x.th.ink : fKind == Cross ? x.th.lab : x.th.btnInk;
    SkPaint p = line(ink, 1.5f * u);
    p.setStrokeCap(SkPaint::kRound_Cap);
    if (fKind == Cross) {
      const float a = 4.5f * u, cx = r.centerX(), cy = r.centerY();
      c->drawLine(cx - a, cy - a, cx + a, cy + a, p);
      c->drawLine(cx + a, cy - a, cx - a, cy + a, p);
      return;
    }
    const SkFont f = x.text.inter(600, 12.5f * u);
    const std::string s = label()->text();
    const float w = utf8::width(f, s), base = r.centerY() + 4.5f * u;
    if (fKind != Bare) { draw(c, f, s, r.centerX() - w / 2, base, ink); return; }
    draw(c, f, s, back ? 14 * u : 0, base, ink);
    const float a = 3.5f * u, ax = back ? 3 * u : w + 9 * u, d = back ? -1 : 1;
    const SkPoint tip{ax + (back ? 0 : a), r.centerY()};
    c->drawLine(tip.x(), tip.y(), tip.x() - d * a, tip.y() - a, p);
    c->drawLine(tip.x(), tip.y(), tip.x() - d * a, tip.y() + a, p);
  }

 private:
  Kind fKind;
};

class AboutView : public View {
 public:
  AboutView(Window& w, const AboutInfo& i) {
    outset = 14;
    clips = true;
    Window* win = &w;
    fMain = add<Side>();
    fAll = add<Side>();
    std::string sounds = "Synths, basses, drums, keys and effects";
    if (i.instruments > 0 && i.effects > 0) sounds = std::to_string(i.instruments) + " instruments, " + std::to_string(i.effects) + " effects, and your plug-ins";
    const struct { const char *id, *name; std::string what; std::function<void()> press; } ideas[8] = {
        {"sound", "Sound", sounds, nullptr},
        {"room", "Room", "Every sound has its place around you", nullptr},
        {"live", "Live", "Play your song's parts by hand", nullptr},
        {"follow", "Follow", "The song follows your tempo, not the other way round.", nullptr},
        {"push", "Push", "Learns where you play each sound. The timing stays yours.", i.openPush ? std::function<void()>([this, win, f = i.openPush] { win->closeLayer(this); f(); }) : nullptr},
        {"steady", "Steady", "A plug-in can fail. Your song plays on.", nullptr},
        {"sharp", "Sharp", "Drawn for the exact pixels of your screen", nullptr},
        {"path", "Shortest path", "From the key to the speaker without a detour", [this] { turn(Map); }}};
    for (int k = 0; k < 8; ++k) fPics.push_back(addAboutPic(*fMain, k, ideas[k].id, ideas[k].name, ideas[k].what, ideas[k].press));
    for (size_t k = 0; k < 3; ++k) fColPics.push_back(addAboutPic(*fAll, (int)k, columns()[k].pic, columns()[k].title, "", nullptr));
    for (const Column& c : columns()) for (const Item& it : c.items) fItems.push_back(fAll->add<ItemView>(it));

    std::string plat = i.platform.rfind("mac", 0) == 0 ? "macOS" : i.platform.rfind("win", 0) == 0 ? "Windows" : i.platform.rfind("linux", 0) == 0 ? "Linux" : i.platform;
    if (size_t d = i.platform.find('-'); d != std::string::npos) plat += " · " + i.platform.substr(d + 1);
    fFacts = {{"Build date", i.build.empty() ? "–" : i.build}, {"System", plat}, {"Sound engine", i.engine},
              {"Created by", "Ilja V. Jakovliev"}, {"Licence", "Open source, GPL-3.0"}, {"Plug-ins found", i.plugins < 0 ? "Not looked yet" : std::to_string(i.plugins)}};
    const std::string info = "Fortuan " + (i.product.empty() ? i.version : i.product + " (app " + i.version + ")") + " · " + i.engine + " · " + i.platform + " · " + i.build;
    fMap = addAboutMap(*this, i);
    fMore = add<AboutButton>("More features", AboutButton::Bare, [this] { turn(fTurned == Main ? All : Main); });
    fHow = add<AboutButton>("How it works", AboutButton::Bare, [this] { turn(Map); });
    fHow->tip = "Fortuan's parts, from your hands to your ears";
    fCopy = fAll->add<AboutButton>("Copy details", AboutButton::Face, [win, info] { win->host().setClipboardText(info); win->notify("Copied", 1); });
    fCopy->tip = "Copies the version, the system and the build, for a report";
    fUpd = add<AboutButton>("Check for updates", AboutButton::Main, [this, win, f = i.checkUpdates] { win->closeLayer(this); if (f) f(); });
    fUpd->tip = "Looks for a newer Fortuan, shows what is new and installs it";
    fX = add<AboutButton>("Close", AboutButton::Cross, [this, win] { win->closeLayer(this); });
    fX->tip = "Close (Esc)";
    fPic = add<AboutPicture>();  // last: what moves in it is drawn only where no later part of the window lies
    fAll->setHidden(true);
    fMap->setHidden(true);
    fit(w);
  }
  void open() { for (PicView* p : fPics) p->open(); }
  std::string describe() const override { return "Fortuan 4:2:1 " + artVersionLine(); }
  bool canFocus() const override { return true; }
  bool key(const KeyEvent& e) override {
    if (e.key != Key::Escape) return false;
    window()->closeLayer(this);
    return true;
  }

  void paint(SkCanvas* c, const Ctx& x) override {
    if (window() && window()->size() != fFor) { fit(*window()); relayout(); }  // follows the window
    const SkRect b = bounds();
    const float rad = winCorner(14), l = fLeft + (fTurned == All ? 32 : kPad) * fU, u = fU;
    c->drawRRect(SkRRect::MakeRectXY(b, rad, rad), fill(x.th.panel));
    if (fTurned == Map) return;  // the map draws its own side
    // the logo and the name are one mark, as on the Settings card: the pill as tall as the capitals, on the name's baseline
    const SkFont name = x.text.inter(700, 34 * u);
    const float base = 66 * u, lu = 34 * u * 0.727f / 390;
    const LogoSize size = logoSize(390 * lu);  // the pill's left edge lines up with the writing below
    LogoLook logo = logoLook(x.th.panel);
    logo.pill = x.th.ink;
    logo.unit = lu;
    const SkPoint mid{l + (size.mid - size.left) * lu, base - 34 * u * 0.727f / 2};
    drawFortuanLogo(c, SkRect::MakeLTRB(mid.fX - 1, mid.fY - 1, mid.fX + 1, mid.fY + 1), logo);
    draw(c, name, "Fortuan", l + (size.end - size.left) * lu + 13 * u, base, x.th.ink);
    draw(c, x.text.inter(500, 14 * u), "A studio you play.", l, base + 25 * u, x.th.ink);
    draw(c, x.text.inter(400, 12 * u), artVersionLine(), l, base + 43 * u, x.th.lab);
    const float right = b.right() - (fTurned == All ? 32 : kPad) * u;
    c->drawRect(SkRect::MakeLTRB(l, b.bottom() - 74 * u, right, b.bottom() - 74 * u + 1), fill(x.th.line));
    if (fTurned == Main) { draw(c, x.text.inter(400, 12.5f * u), "Open source. Your songs stay with you.", l, b.bottom() - 90 * u, x.th.lab); return; }
    const float cw = (right - l) / float(fFacts.size());
    for (size_t i = 0; i < fFacts.size(); ++i) {
      const float fx = l + cw * float(i), fy = b.bottom() - 112 * u;
      draw(c, x.text.inter(400, 11 * u), fFacts[i].first, fx, fy, x.th.lab);
      draw(c, x.text.inter(400, 12 * u), fFacts[i].second, fx, fy + 17 * u, x.th.ink);
    }
  }
  void paintOver(SkCanvas* c, const Ctx& x) override {
    const float rad = winCorner(14);
    c->drawRRect(SkRRect::MakeRectXY(bounds().makeInset(0.5f, 0.5f), rad, rad), line(winEdge(x.th.line), 1));
  }

 private:
  enum Page { Main, All, Map };
  void turn(Page p) {
    fTurned = p;
    Side* sides[3] = {fMain, fAll, fMap};
    for (int k = 0; k < 3; ++k) if (k != p) sides[k]->setHidden(true);
    sides[p]->come();
    for (PicView* v : p == All ? fColPics : p == Main ? fPics : std::vector<PicView*>{}) v->open();
    fMore->setText(p == Main ? "More features" : "Back");
    fMore->back = p != Main;
    fHow->setHidden(p != Main);
    fUpd->setHidden(p == Map);
    fit(*window());
    relayout();
    invalidate();
  }
  void fit(Window& win) {
    const SkSize ws = fFor = win.size();
    const bool map = fTurned == Map, pic = fTurned == Main && ws.width() * 0.94f >= 620;
    const float full = map ? kMapW : fTurned == All || ws.width() * 0.94f >= 620 ? kW : kW - kArt, tall = map ? kMapH : kH;
    fU = std::max(0.45f, std::min({1.f, ws.width() * 0.94f / full, ws.height() * 0.92f / tall}));
    const float u = fU, w = std::round(full * u), h = std::round(tall * u);
    fLeft = pic ? std::round(kArt * u) : 0;
    width(w).height(h);
    fPic->setHidden(!pic);
    fPic->u = u;
    place(fPic, 0, 0, std::max(1.f, fLeft), h);
    place(fMain, 0, 0, w, h);
    place(fAll, 0, 0, w, h);
    place(fMap, 0, 0, w, h);
    fMap->layoutMap(u);
    const float side = (fTurned == All ? 32 : kPad) * u, l = fLeft + side, room = w - side - l;
    for (size_t i = 0; i < fPics.size(); ++i) {
      fPics[i]->u = u;
      place(fPics[i], l - 8 * u + float(i % 2) * (room / 2 + 8 * u), (122 + 93 * float(i / 2)) * u, room / 2 + 4 * u, kPicH * u);
    }
    size_t n = 0;
    for (size_t k = 0; k < columns().size(); ++k) {
      const float x = l + float(k) * room / 3;
      fColPics[k]->u = u;
      place(fColPics[k], x - 10 * u, 114 * u, room / 3 - 6 * u, kPicH * u);
      for (size_t i = 0; i < columns()[k].items.size(); ++i, ++n) {
        fItems[n]->u = u;
        place(fItems[n], x, (200 + 39 * float(i)) * u, room / 3 - 10 * u, 34 * u);
      }
    }
    for (AboutButton* b : {fMore, fHow, fCopy, fUpd, fX}) b->u = u;
    const float by = h - 50 * u, bh = 28 * u, uw = fUpd->need(win.text()), cw = fCopy->need(win.text());
    const float bl = map ? 32 * u : l, mw = fMore->need(win.text());
    place(fMore, bl, map ? h - 40 * u : by, mw, bh);
    place(fHow, l + mw + 22 * u, by, fHow->need(win.text()), bh);
    place(fUpd, w - side - uw, by, uw, bh);
    place(fCopy, w - side - uw - 8 * u - cw, by, cw, bh);
    place(fX, w - 40 * u, 12 * u, 28 * u, 28 * u);
  }
  AboutPicture* fPic;
  Side *fMain, *fAll;
  MapSide* fMap;
  std::vector<PicView*> fPics, fColPics;
  std::vector<ItemView*> fItems;
  std::vector<std::pair<std::string, std::string>> fFacts;
  AboutButton *fMore, *fHow, *fCopy, *fUpd, *fX;
  Page fTurned = Main;
  float fU = 1, fLeft = 0;
  SkSize fFor{0, 0};
};

}  // namespace

View* openAbout(Window& w, const AboutInfo& i) {
  auto made = std::make_unique<AboutView>(w, i);
  AboutView* about = made.get();
  View* v = w.openLayer(std::move(made), {0, 0}, true);
  about->open();
  v->focus();
  return v;
}

}  // namespace fn::frame
