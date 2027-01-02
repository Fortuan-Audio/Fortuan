// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the setup of a new app (setup/): it opens once on a first start, and once for somebody who has the app, every
// question has its drawings and writes real settings, the app builds up, and "Set up again" keeps or puts back each group.
//   fortuan_native_setup_test --out DIR      (exit 0 = every check passed; DIR gets the pictures)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "frame/frame.h"
#include "frame/settings.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "keyboard/key_piano.h"
#include "lessons/lessons.h"
#include "pianoroll/piano_roll.h"
#include "platform/fontmgr.h"
#include "setup/setup.h"
#include "setup/signs.h"

namespace fs = std::filesystem;
using namespace fn;
using setup::Setup;

namespace {
int gFails = 0;
std::string gOut;
double gClock = 100;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}

struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  std::vector<double> later;
  void requestFrame() override {}
  void callLater(double s) override { later.push_back(gClock + s); }
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

struct Rig {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  double now = 0;
  int W = 1440, H = 900, drawn = 0;
  // startup: as the program starts, with the first frame opening its windows
  Rig(const std::string& d, bool startup, int w = 1440, int h = 900) : W(w), H(h) {
    fs::create_directories(d);
    host.dir = d;
    app = std::make_unique<AppCore>(host, 50, startup);
    app->frame().prefs.set("general.splash", frame::Json(false));
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W * 2, H * 2, SkColorSpace::MakeSRGB()));
    if (!startup) { app->showArrangement(true); app->newSong(""); }
    settle();
  }
  ~Rig() { app->frame().shutdown(); }
  frame::Prefs& P() { return app->frame().prefs; }
  Setup* S() { return setup::current(); }
  void time(double dt) {
    now += dt;
    gClock += dt;
    std::vector<double> due;
    std::erase_if(host.later, [&](double t) { if (t > gClock) return false; due.push_back(t); return true; });
    for (size_t i = 0; i < due.size(); ++i) app->timeUp();
  }
  void frame(double dt = 1 / 60.0) {
    time(dt);
    if (!app->needsFrame(now)) return;
    ++drawn;
    app->draw(surf->getCanvas(), W * 2, H * 2, 2, now);
    app->frameDone({2.0, -1, dt * 1000});
  }
  void settle(double s = .4) { for (double t = 0; t < s; t += 1 / 60.0) frame(); }
  void shot(const std::string& name, SkRect part = SkRect::MakeEmpty()) {
    app->draw(surf->getCanvas(), W * 2, H * 2, 2, now, true);
    if (part.isEmpty()) part = SkRect::MakeWH((float)W, (float)H);
    SkIRect r = SkRect::MakeLTRB(part.left() * 2, part.top() * 2, part.right() * 2, part.bottom() * 2).round();
    if (!r.intersect(SkIRect::MakeWH(W * 2, H * 2))) return;
    SkPixmap pm, cut;
    surf->peekPixels(&pm);
    if (!pm.extractSubset(&cut, r)) return;
    SkFILEWStream f((gOut + "/" + name + ".png").c_str());
    SkPngEncoder::Encode(&f, cut, {});
  }
  void next() { S()->act(Setup::Next); settle(.8); }
  // a second in which nothing happens is laid out and drawn (nearly) never: until 1.870 the open setup drew without end
  bool rests() { const auto was = app->ui().stats().layouts; settle(1); return app->ui().stats().layouts - was <= 2; }
  int tracks() { return app->arrangement()->song() ? (int)app->arrangement()->song()->tracks.size() : -1; }
};

std::string fresh(const char* name) {
  const std::string d = gOut + "/" + name;
  fs::remove_all(d);
  return d;
}

void testItems() {
  Rig r(fresh("items"), false);
  bool pics = true, defs = true, writes = true, back = true;
  std::string where;
  for (auto& s : setup::steps()) {
    std::vector<std::string> ids = s.items;
    for (auto& g : setup::itemsOf(s.group)) if (std::find(ids.begin(), ids.end(), g) == ids.end()) ids.push_back(g);
    for (auto& id : ids) {
      const setup::Item& i = setup::item(id);
      if (setup::valueOf(*r.app, i) != i.def) { defs = false; where += " def:" + id; }
      for (auto& o : setup::optionsOf(*r.app, i)) {
        if (!setup::hasPic(id, o.value)) { pics = false; where += " pic:" + id + "=" + o.value; }
        for (auto& [k, j] : o.writes) if (!frame::findSetting(k) && !r.P().defaultOf(k)) { writes = false; where += " set:" + k; }
        setup::choose(*r.app, i, o.value);
        if (setup::counts(*r.app, i) && setup::valueOf(*r.app, i) != o.value) { writes = false; where += " take:" + id + "=" + o.value; }
      }
      setup::putBack(*r.app, i);
      if (setup::changed(*r.app, i)) { back = false; where += " back:" + id; }
    }
  }
  check(defs, "a new app has the answer the setup shows as chosen" + where);
  check(pics, "every option has its drawing");
  check(writes, "every option takes, and its settings exist");
  check(setup::optionsOf(*r.app, setup::item("picker")).size() == 3, "tools: Tool Bar, Half circle, Logic Style");
  setup::choose(*r.app, setup::item("picker"), "logic");
  check(!setup::counts(*r.app, setup::item("trigger")) && !setup::counts(*r.app, setup::item("labels")), "what opens the half circle is asked only with it");
  setup::putBack(*r.app, setup::item("picker"));
  check(back, "every question goes back to its default");
}

void testFirst(int w, int h, const std::string& tag) {
  const std::string d = fresh(("first" + tag).c_str());
  int own = 0;  // tracks of an empty song
  { Rig e(fresh("empty"), false); own = e.tracks(); }
  {
    Rig r(d, true, w, h);
    r.settle(1);
    check(r.S() && r.S()->first(), tag + "the first start opens the setup");
    if (!r.S()) return;
    check(r.S()->step() == Setup::kWho && r.P().text("you.level").empty(), tag + "it first asks who is there, nothing picked");
    r.shot(tag + "who");
    r.S()->level("daw");
    r.settle(.8);
    check(r.S()->step() == Setup::kSigns && r.S()->signs(), tag + "a DAW user sees the small signs first");
    check(SkRect::MakeWH((float)w, (float)h).contains(r.S()->cardRect()) && !r.S()->cardScrolls(), tag + "signs: all on the card, inside the window");
    r.shot(tag + "signs-daw");
    r.next();
    check(r.P().text("setup.done") == "open", tag + "it is noted as begun");
    check(r.tracks() == 4, tag + "over the example song");
    check(r.S()->covered(Setup::Middle) && r.S()->covered(Setup::Foot), tag + "the app is nearly empty");
    const SkRect win = SkRect::MakeWH((float)w, (float)h);
    for (int i = 0; i < Setup::kLast; ++i) {
      const std::string name = tag + setup::steps()[(size_t)i].id;
      check(r.S()->step() == i, name + ": its turn");
      check(win.contains(r.S()->cardRect()), name + ": the card is inside the window");
      SkRect card = r.S()->cardRect();
      const SkRect p = r.S()->part();
      if (w >= 1200) check(p.isEmpty() || !card.intersect(p), name + ": the card is beside its part");
      check(r.rests(), name + ": it comes to rest");
      r.shot(name);
      if (!setup::moreOf(*r.app, r.S()->now()).empty()) {
        r.S()->act(Setup::More);
        r.settle(.8);
        check(r.S()->moreOpen() && win.contains(r.S()->cardRect()), name + ": More opens and stays inside");
        r.shot(name + "-more");
      }
      r.next();
    }
    bool none = true;
    for (int i = 0; i < Setup::kCovers; ++i) none = none && !r.S()->covered((Setup::Cover)i);
    check(r.S()->step() == Setup::kLast && none, tag + "at the end the whole app is there");
    r.S()->act(Setup::SeeSigns);
    r.settle(.8);
    check(r.S()->step() == Setup::kSigns && r.S()->signs(), tag + "the last page opens the small signs again");
    r.next();
    check(r.S()->step() == Setup::kLast, tag + "and comes back to the last page");
    r.shot(tag + "last");
    r.settle(1);
    int asked = 0;  // (a wake that waits keeps the clock running; what counts is that nothing is painted)
    r.app->ui().onInvalid = [&asked](const ui::View*, const SkRect&) { ++asked; };
    r.settle(1);
    r.app->ui().onInvalid = nullptr;
    check(asked == 0, tag + "it stands still and paints nothing (" + std::to_string(asked) + ")");
    check(r.P().text("share.how") == "ask", tag + "nothing is shared before Done");
    r.S()->act(Setup::Finish);
    r.settle(1);
    check(!r.S() && r.P().text("setup.done") == "done" && r.tracks() == own, tag + "Done leaves an empty song");
    check(r.P().text("share.how") == "always" && r.P().flag("share.chosen"), tag + "the share tick starts ticked and Done says yes");
    check(r.app->tabCount() == 1, tag + "in one tab");
    r.P().save();
  }
  Rig r(d, true, w, h);
  r.settle(1);
  check(!r.S(), tag + "the second start does not ask");
}

// the small signs: each is a real control, and trying it ticks its row
void testSigns(Rig& r, const SkRect& win, const std::string& tag) {
  using setup::Signs;
  ui::Window& U = r.app->ui();
  auto S = [&] { return r.S()->signs(); };
  auto mid = [](const ui::View* v) { const SkRect q = v->winRect(); return SkPoint{q.centerX(), q.centerY()}; };
  auto click = [&](SkPoint p, int button, int clicks = 1) {
    U.pointer({PointerEvent::Move, p.x(), p.y()});
    U.pointer({PointerEvent::Down, p.x(), p.y(), button, clicks, 0});
    U.pointer({PointerEvent::Up, p.x(), p.y(), button, clicks, 0});
    r.settle(.4);
  };
  check(win.contains(r.S()->cardRect()) && !r.S()->cardScrolls(), tag + "signs: all on the card, inside the window");
  check(S()->triedCount() == 0, tag + "signs: nothing is ticked before it is tried");
  {  // a button with a corner and a tip that says nothing of it: the hint line adds what the corner means, until one was right-clicked
    ui::Button b("Plain");
    b.tip = "Plain button";
    b.onRightClick = [] {};
    check(b.hintAt({0, 0}).empty(), tag + "corner: outside a window a button adds nothing");
    check(ui::cornerHint == "Right-click: menu" && !r.P().flag("you.corner"), tag + "corner: a new app still teaches it (" + ui::cornerHint + ")");
  }
  check(r.rests(), tag + "signs: the page comes to rest");
  r.shot(tag + "signs", r.S()->cardRect().makeOutset(8, 8));
  // the corner mark: a right-click opens a real menu
  const size_t layers = U.layers().size();
  click(mid(S()->corner()), 0);
  check(U.layers().size() == layers && S()->corner()->on() && !S()->tried(Signs::Corner), tag + "signs: a left click only presses the corner button");
  click(mid(S()->corner()), 1);
  check(U.layers().size() == layers + 1 && S()->tried(Signs::Corner), tag + "signs: a right-click on the corner button opens its menu");
  check(ui::cornerHint.empty() && r.P().flag("you.corner"), tag + "signs: after that right-click the hint line stops saying what a corner means");
  r.shot(tag + "signs-menu", r.S()->cardRect().makeOutset(8, 60));
  check(!S()->cornerMenu().empty() && S()->cornerMenu()[0].head, tag + "signs: the menu says what it is");
  U.closeLayer(U.layers().back());
  r.settle(.3);
  // the arrow: a click opens a list, a pick is written on the button
  click(mid(S()->arrow()), 0);
  check(U.layers().size() == layers + 1 && S()->tried(Signs::Arrow), tag + "signs: a click on the arrow button opens its list");
  r.shot(tag + "signs-list", r.S()->cardRect().makeOutset(8, 60));
  U.closeLayer(U.layers().back());
  r.settle(.3);
  auto list = S()->arrowList();
  list[0].run();
  check(S()->arrow()->describe().find("1/4") != std::string::npos, tag + "signs: the pick stands on the button (" + S()->arrow()->describe() + ")");
  // the dial: a drag turns it, a double-click puts it back
  const SkPoint d = mid(S()->dial());
  U.pointer({PointerEvent::Move, d.x(), d.y()});
  U.pointer({PointerEvent::Down, d.x(), d.y(), 0, 1, 0});
  for (int k = 1; k <= 8; ++k) U.pointer({PointerEvent::Move, d.x(), d.y() - 5.f * k});
  U.pointer({PointerEvent::Up, d.x(), d.y() - 40, 0, 1, 0});
  r.settle(.3);
  check(S()->dial()->value() > .55f && S()->tried(Signs::Turn), tag + "signs: a drag turns the dial");
  const SkPoint top{d.x(), S()->dial()->winRect().top() + 10};
  click(top, 0, 2);
  check(std::fabs(S()->dial()->value() - .5f) < .01f, tag + "signs: a double-click puts it back");
  // the hint line reads what the pointer is on
  const SkPoint c = mid(S()->corner());
  U.pointer({PointerEvent::Move, c.x(), c.y()});
  r.settle(.3);
  check(S()->hint().find("Example button") != std::string::npos && S()->tried(Signs::Hint), tag + "signs: the hint line reads the button under the pointer (" + S()->hint() + ")");
  check(S()->triedCount() == Signs::kTried, tag + "signs: every tried row is ticked");
  r.shot(tag + "signs-tried", r.S()->cardRect().makeOutset(8, 8));
  U.pointer({PointerEvent::Move, 2, 2});
  check(r.rests(), tag + "signs: tried, it rests again");
  // Back returns to the pads, and the signs come again
  r.S()->act(Setup::Back);
  r.settle(.8);
  check(r.S()->step() == Setup::kHear && !r.S()->signs(), tag + "signs: Back goes to the pads");
  r.S()->act(Setup::Heard);
  r.settle(.8);
}

// somebody new to music programs: three pages, their own sound, then round 1 over the example song
void testNewcomer(int w, int h, const std::string& tag) {
  Rig r(fresh(("new" + tag).c_str()), true, w, h);
  r.settle(1);
  if (!r.S()) { check(false, tag + "the first start opens the welcome"); return; }
  const SkRect win = SkRect::MakeWH((float)w, (float)h);
  r.S()->level("never");
  r.settle(.8);
  check(r.S()->step() == Setup::kKnow && win.contains(r.S()->cardRect()), tag + "then what they know");
  r.S()->knows("play", true);
  r.S()->knows("tech", true);
  r.S()->knows("play", false);
  check(r.P().text("you.knows") == "tech", tag + "what they know is kept");
  r.shot(tag + "know");
  r.next();
  check(r.S()->step() == Setup::kHear && win.contains(r.S()->cardRect()), tag + "then a sound they make");
  r.S()->pad(0, true);
  r.S()->pad(0, false);
  check(r.S()->padsHeard() == 1 && r.app->keyPiano()->presses == 1, tag + "a pad plays a note");
  r.shot(tag + "hear");
  r.S()->act(Setup::Heard);
  r.settle(.8);
  check(r.S() && r.S()->step() == Setup::kSigns && r.S()->signs(), tag + "after their sound: the small signs");
  if (!r.S() || !r.S()->signs()) return;
  testSigns(r, win, tag);
  r.S()->act(Setup::Next);
  r.settle(1.5);
  check(!r.S() && r.P().text("setup.done") == "done", tag + "the welcome is done");
  check(r.tracks() == 4, tag + "the example song stays");
  check(setup::valueOf(*r.app, setup::item("hdr")) == "min" && setup::valueOf(*r.app, setup::item("picker")) == "bar", tag + "the simple app");
  if (tag.empty()) {  // the tutorials are one per process: only the first app of this test has them
    check(lessons::current() == "lm.firstSound" && lessons::stepIndex() == 0, "round 1 has begun");
    r.shot("round1");
    lessons::end();
  }
}

void testOld() {
  const std::string d = fresh("old");
  fs::create_directories(d);
  { std::FILE* f = std::fopen((d + "/session.json").c_str(), "w"); std::fputs("{}", f); std::fclose(f); }
  {
  Rig r(d, true);
  r.settle(1);
  check(!r.S() && r.P().text("setup.done") == "done", "somebody who has the app already and changed nothing is not asked");
  r.P().save();
  }
  Rig again(d, true);
  again.settle(1);
  check(!again.S(), "and it does not come back");
  // nothing differs from a new app: asked for, the questions come at once
  again.app->frame().cmds.run("help.setup");
  again.settle(1);
  check(again.S() && (setup::differing(*again.app).empty() == (again.S()->step() == 0)), "nothing to keep: the questions at once");
  if (again.S()) again.S()->act(Setup::Close);
  again.settle(1);
}

// opened by itself over an app in use with things changed: yours or standard, Done, and it is gone
void testUnasked() {
  const std::string d = fresh("unasked");
  fs::create_directories(d);
  { std::FILE* f = std::fopen((d + "/session.json").c_str(), "w"); std::fputs("{}", f); std::fclose(f); }
  Rig r(d, true);
  r.settle(1);
  r.P().set("look.zoom", frame::Json(1.25));
  r.P().set("browser.place", frame::Json("right"));
  r.P().set("arrange.follow", frame::Json(false));
  r.P().set("setup.done", frame::Json(""));
  check(r.app->frame().seeSetupOnce(), "unasked: something differs, it opens by itself");
  r.settle(1);
  if (!r.S()) { check(false, "unasked: open"); return; }
  r.shot("unasked");
  r.S()->keep("follow", false);
  r.settle(.3);
  r.shot("unasked-standard");
  r.next();
  check(!r.S(), "unasked: Done closes it");
  check(r.P().number("look.zoom") == 1.25 && r.P().text("browser.place") == "right", "unasked: yours is kept");
  check(setup::valueOf(*r.app, setup::item("follow")) == "page", "unasked: the picked one is standard again");
}

// everything at once (Ilja, 31 Dec 2026): on every usual screen no page of the card scrolls, "More" open too, and on a large
// screen the card is drawn large
void testAllAtOnce() {
  for (auto [w, h] : {std::pair{900, 600}, std::pair{1000, 640}, std::pair{1280, 800}, {1440, 900}, {1920, 1080}, {2560, 1440}}) {
    const std::string size = std::to_string(w) + "x" + std::to_string(h);
    Rig r(fresh(("room" + size).c_str()), true, w, h);
    r.settle(1);
    if (!r.S()) { check(false, size + ": the setup is open"); return; }
    auto fits = [&](const std::string& what) {
      r.settle(1.5);
      const SkRect card = r.S()->cardRect();
      if (w >= 1280) check(!r.S()->cardScrolls(), size + " " + what + ": everything at once, " + std::to_string(r.S()->cardColumns()) + " columns");
      check(SkRect::MakeWH((float)w, (float)h).contains(card), size + " " + what + ": inside the window");
      if (w >= 1920) check(r.S()->cardScale() >= 1, size + " " + what + ": not drawn small");
      r.shot(size + "-" + what);
    };
    for (int i = 0; i <= Setup::kLast; ++i) {
      r.S()->go(i);
      fits("page" + std::to_string(i));
      if (i < Setup::kLast && !setup::moreOf(*r.app, setup::steps()[(size_t)i]).empty()) { r.S()->act(Setup::More); fits("page" + std::to_string(i) + "more"); }
    }
    r.S()->go(1);
    r.settle(1.5);
    const SkRect at = r.S()->cardRect();
    ui::Window& U = r.app->ui();
    const float gx = at.left() + at.width() / 2, gy = at.top() + 12;
    U.pointer({PointerEvent::Move, gx, gy});
    U.pointer({PointerEvent::Down, gx, gy, 0, 1, 0});
    U.pointer({PointerEvent::Move, gx + 90, gy + 30});
    U.pointer({PointerEvent::Up, gx + 90, gy + 30, 0, 1, 0});
    r.settle(1);
    check(std::abs(r.S()->cardRect().left() - at.left()) > 40, size + ": the card can be dragged");
    r.S()->go(2);
    r.settle(1.5);
    check(SkRect::MakeWH((float)w, (float)h).contains(r.S()->cardRect()), size + ": moved by hand, the next page is wholly on the screen");
    if (w == 2560) check(r.S()->cardScale() > 1.4f, size + ": a large screen gets a large card");
    r.S()->act(Setup::Close);
    r.settle(1);
  }
}

// the moving picture of each kind, at its end (pictures to look at)
void testStages() {
  Rig r(fresh("stages"), true);
  r.settle(1);
  if (!r.S()) return;
  auto see = [&](int step, const char* id, const char* value) {
    r.S()->go(step);
    r.settle(.5);
    r.S()->chosen(id, value);
    r.settle(2.5);
    r.shot(std::string("stage-") + id + "-" + value, r.S()->cardRect());
  };
  see(0, "keys", "cubase");
  see(1, "hdr", "all");
  see(1, "layout", "right");
  see(2, "picker", "bar");
  see(2, "picker", "half");
  see(2, "picker", "logic");
  see(2, "noteplace", "clip");
  see(2, "noteplace", "window");
  r.S()->act(Setup::Close);
  r.settle(1);
}

void testNotes() {
  Rig r(fresh("notes"), true);
  r.settle(1);
  if (!r.S()) { check(false, "notes: the setup is open"); return; }
  r.S()->go(2);
  r.settle(.8);
  ui::PianoRoll* R = r.app->arrangement()->pianoRoll();
  r.S()->chosen("noteplace", "clip");
  r.settle(.8);
  check(R->isOpen() && R->inClip, "notes: in the clip, seen at once");
  r.shot("notes-clip");
  r.S()->chosen("noteplace", "window");
  r.settle(.8);
  check(R->isOpen() && !R->inClip, "notes: in a window, seen at once");
  r.shot("notes-window");
  r.S()->act(Setup::Close);
  r.settle(1);
  check(!r.S() && !R->isOpen() && r.P().text("notes.place") == "window", "notes: Skip keeps what was picked");
}

// the sound card stands where no device is (the picking itself: sound_test, which has devices)
void testSound() {
  Rig r(fresh("soundstep"), true);
  r.settle(1);
  if (!r.S()) { check(false, "sound: the setup is open"); return; }
  r.S()->go(3);
  r.settle(1);
  check(SkRect::MakeWH((float)r.W, (float)r.H).contains(r.S()->cardRect()), "sound: the card is inside the window");
  check(r.rests(), "sound: it comes to rest");
  r.shot("sound-none");
  r.S()->act(Setup::Close);
  r.settle(1);
}

void testAgain() {
  Rig r(fresh("again"), false);
  r.P().set("look.theme", frame::Json("light"));
  r.P().set("look.zoom", frame::Json(1.25));
  r.P().set("arrange.hdr.layout", frame::Json::object());
  setup::choose(*r.app, setup::item("hdr"), "all");
  setup::choose(*r.app, setup::item("snap"), "bar");
  r.settle();
  const song::Song* mine = r.app->arrangement()->song();
  r.app->frame().cmds.run("help.setup");
  r.settle(1);
  check(r.S() && !r.S()->first() && r.S()->step() == Setup::kAgain, "again: it asks what to keep");
  if (!r.S()) return;
  check(!r.S()->covered(Setup::Middle) && r.app->arrangement()->song() == mine, "again: the user's own song stays, nothing is covered");
  for (const char* program : {"reaper", "fortuan"}) {
    r.S()->chosen("keys", program);
    r.settle(.2);
    check(r.P().text("look.theme") == "light" && r.P().text("mixer.like") == "fortuan", std::string("again: shortcuts of ") + program + " leave a theme of one's own");
  }
  r.shot("again");
  for (auto& id : setup::itemsOf("song")) r.S()->keep(id, false);
  r.settle(.3);
  r.shot("again-default");
  r.next();
  check(r.P().text("look.theme") == "light" && r.P().number("look.zoom") == 1.25, "again: what was not picked back is kept");
  check(setup::valueOf(*r.app, setup::item("hdr")) == "std" && r.P().text("arrange.snap") == "auto", "again: Song is as it came");
  check(fs::exists(r.host.dir + "/settings-backups.json"), "again: a backup was made first");
  check(r.S() && r.S()->step() == 0, "again: then the questions");
  for (int i = 0; i < Setup::kLast; ++i) { r.shot("again-" + setup::steps()[(size_t)i].id); r.next(); }
  r.S()->act(Setup::Finish);
  r.settle(1);
  check(!r.S() && r.app->tabCount() == 1, "again: Done, the same song");
}
}  // namespace

int main(int argc, char** argv) {
  gOut = "setup-out";
  for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--out") gOut = argv[i + 1];
  fs::create_directories(gOut);
  testNewcomer(1440, 900, "");  // first, for its tutorial
  testNewcomer(1000, 640, "low-");
  testItems();
  testFirst(1440, 900, "");
  testFirst(1000, 640, "low-");
  testNotes();
  testSound();
  testOld();
  testAgain();
  testUnasked();
  testAllAtOnce();
  testStages();
  std::printf("%d failed\n", gFails);
  return gFails ? 1 : 0;
}
