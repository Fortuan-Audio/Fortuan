// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Tool Picker (picker/picker.h): where the slots stand, the gesture, that it can never stay in the hand, the
// second picker, what is kept of it, and that a picker that stands still asks for no frame.
//   fortuan_native_picker_test --out DIR      (exit 0 = every check passed; DIR gets the pictures)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "arrange/arrange.h"
#include "arrange/mouse_tools.h"
#include "core/app_core.h"
#include "devices/catalog.h"
#include "devices/dock.h"
#include "ease/holds.h"
#include "frame/settings_backup.h"
#include "frame/settings_mouse.h"
#include "frame/settings_picker.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "mixer/mixer.h"
#include "pianoroll/piano_roll.h"
#include "picker/picker.h"
#include "picker/watch.h"
#include "platform/fontmgr.h"

namespace fs = std::filesystem;
using namespace fn;
using T = ui::ArrangeScreen::Tool;
using picker::Shape;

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

constexpr int kMid = 2;

struct Rig {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  ui::ArrangeScreen* A;
  std::string dir;
  double now = 0;
  int W = 1440, H = 900, songs = 0, drawn = 0;
  int held = 0;  // the buttons that are down, as the platform says it
  explicit Rig(const std::string& d) : dir(d) {
    fs::create_directories(d + "/settings");
    host.dir = d + "/settings";
    app = std::make_unique<AppCore>(host, 50, false);
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W * 2, H * 2, SkColorSpace::MakeSRGB()));
    app->showArrangement(true);
    A = app->arrangement();
  }
  ~Rig() { app->frame().shutdown(); }
  picker::System& P() { return *app->picker(); }
  song::Song* S() { return A->song(); }
  void fresh() {
    const std::string pluck = fm::json::toText(dev::newInst(*dev::Catalog::get().inst("pluck")));
    const std::string text = R"({"bpm":120,"sections":[{"id":"s1","name":"Intro","start":0,"len":16},{"id":"s2","name":"Drop","start":16,"len":16}],"tracks":[
      {"id":"t1","kind":"audio","name":"Beat","color":"#f72585","vol":0.8,"pan":0,"fx":[],"clips":[]},
      {"id":"t2","kind":"inst","name":"Pluck","color":"#80ed99","vol":0.8,"pan":0,"fx":[],"inst":)" + pluck + R"(,"clips":[
        {"id":"m1","name":"Notes","start":4,"len":6,"off":0,"notes":[{"s":0,"l":2,"p":57,"v":0.8},{"s":2,"l":1,"p":60,"v":0.8}]}]},
      {"id":"t3","kind":"inst","name":"Pad","color":"#4cc9f0","vol":0.8,"pan":0,"fx":[],"inst":)" + pluck + R"(,"clips":[]},
      {"id":"t4","kind":"audio","name":"Voice","color":"#ffd166","vol":0.8,"pan":0,"fx":[],"clips":[]}]})";
    fm::Value v;
    std::string err;
    if (!fm::json::read(text, v, err)) { check(false, "the test song reads: " + err); return; }
    auto s = std::make_unique<song::Song>();
    s->openValue(v, "picker test " + std::to_string(++songs));
    A->openSong(std::move(s));
    A->setTool(T::Pointer);
    A->focus();
    settle();
  }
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
  // the mouse, without a frame in between: a quick hand
  void mv(SkPoint p, uint32_t m = 0) { app->pointer({PointerEvent::Move, p.x(), p.y(), 0, 1, m}); }
  void dn(SkPoint p, int button = kMid, uint32_t m = 0) { held |= 1 << button; app->pointer({PointerEvent::Down, p.x(), p.y(), button, 1, m, held}); }
  void up(SkPoint p, int button = kMid, uint32_t m = 0) { held &= ~(1 << button); app->pointer({PointerEvent::Up, p.x(), p.y(), button, 1, m}); }
  void key(Key k, bool down, uint32_t m = 0, bool repeat = false, uint8_t pos = 0) { app->key({down, repeat, k, m, pos}); }
  // open and seen, the button held
  void hold(SkPoint p, uint32_t m = 0) { mv(p); frame(); dn(p, kMid, m); settle(.3); }
  SkPoint slot(int i) { return P().layer() ? P().layer()->board().L.spots[(size_t)i].c() : SkPoint{0, 0}; }
  SkPoint row(int i) { const picker::ListBox* l = P().layer() ? P().layer()->list() : nullptr; const SkRect r = l ? l->row(i) : SkRect::MakeEmpty(); return {r.centerX(), r.centerY()}; }
  int rows() { const picker::ListBox* l = P().layer() ? P().layer()->list() : nullptr; return l ? (int)l->list.rows.size() : -1; }
  SkPoint middle() { const SkRect r = A->timeline()->winRect(); return {std::round(r.centerX()), std::round(r.centerY())}; }
  void give(const std::function<void(picker::Sets&)>& f) { picker::Sets s = picker::defaults(); f(s); P().set(s); }
  void clean() {  // whatever a check left open
    P().lost();
    held = 0;
    settle(.3);
    A->setTool(T::Pointer);
  }
};

const picker::Slot kSolo{"smart:solo", "", "", ""}, kPencil{"tool:pencil", "", "", ""};

// ============================================================================================ sums

void testGeometry() {
  using namespace picker;
  const SkSize wins[] = {{1440, 900}, {900, 600}};
  for (const ShapeInfo& s : shapes()) {
    bool on = true, hits = true, apart = true, middle = true, same = true, size = true;
    std::string where;
    for (const SkSize& w : wins)
      for (int n : {1, 3, s.usual, s.first, s.first + 4})
        for (float k : {0.8f, 1.f, 1.3f})
          for (int wide = 0; wide < 4; ++wide)
            for (const SkPoint& at : {SkPoint{0, 0}, SkPoint{w.width(), 0}, SkPoint{0, w.height()}, SkPoint{w.width(), w.height()}, SkPoint{w.width() / 2, 0}, SkPoint{w.width() / 2, w.height()},
                                      SkPoint{0, w.height() / 2}, SkPoint{w.width(), w.height() / 2}, SkPoint{40, 70}, SkPoint{w.width() / 2, w.height() / 2}}) {
              std::vector<SkSize> z;
              for (int i = 0; i < n; ++i) z.push_back(s.shape == Shape::Column ? SkSize{116, 28} : wide % 2 && i % 2 ? SkSize{72, 40} : SkSize{44, 44});
              Metrics m;
              m.joined = wide > 1;
              const Layout L = layOut(s.shape, z, at, w, k, m);
              char b[120];
              std::snprintf(b, sizeof b, " (%d slots, %.1f, at %.0f,%.0f of %.0f)", n, k, at.x(), at.y(), w.width());
              auto bad = [&](bool& flag) { if (flag) where += b; flag = false; };
              if ((int)L.spots.size() != n) bad(size);
              if (!L.inside(w)) bad(on);
              for (int i = 0; i < (int)L.spots.size(); ++i) {
                if (L.hit(L.spots[(size_t)i].c(), false) != i) bad(hits);
                for (int j = i + 1; j < (int)L.spots.size(); ++j) if (SkRect r = L.spots[(size_t)i].r.makeInset(.5f, .5f); r.intersect(L.spots[(size_t)j].r)) bad(apart);
              }
              if (L.at != at) bad(middle);
              if (L.hit(at, true) != -1 || L.hit(at + SkPoint{9, 9}, true) != -1) bad(middle);
              const Layout again = layOut(s.shape, z, at, w, k, m);
              for (int i = 0; i < n; ++i) if (again.spots[(size_t)i].r != L.spots[(size_t)i].r) bad(same);
            }
    const std::string name = s.name;
    check(size && on, name + ": every slot on the screen, in the corners and at the edges too" + where);
    check(hits, name + ": the middle of each slot is that slot" + where);
    check(apart, name + ": no slot over another");
    check(middle && same, name + ": the middle stays where the button went down, and is no slot while it is held");
  }
  const std::vector<SkSize> five(5, SkSize{44, 44}), eight(8, SkSize{44, 44});
  const Layout h = layOut(Shape::Half, five, {700, 450}, {1440, 900});
  const SkPoint c{700, 450};
  check(h.hit(c + SkPoint{-500, 0}, true) == 0 && h.hit(c + SkPoint{0, -400}, true) == 2 && h.hit(c + SkPoint{600, 10}, true) == 4, "Half circle: left, up and right, however far");
  check(h.hit(c + SkPoint{0, 60}, true) == -1 && h.hit(c + SkPoint{-60, 60}, true) == -1 && h.hit(c + SkPoint{20, 300}, true) == -1, "Half circle: below is no slot");
  const Layout o = layOut(Shape::Circle, eight, c, {1440, 900});
  bool dirs = true;
  for (int i = 0; i < 5; ++i) dirs &= o.hit(h.spots[(size_t)i].c(), false) == i;
  check(dirs && o.hit(c + SkPoint{0, 200}, true) == 6, "Circle: the half circle's slots keep their directions, the others are below");
  const Layout top = layOut(Shape::Half, five, {700, 10}, {1440, 900});
  bool order = true;
  for (int i = 1; i < 5; ++i) order &= turned(top.spots[(size_t)i].a - top.spots[(size_t)i - 1].a) > 0;
  check(top.turn != 0 && order, "Half circle at the top edge: it turns, the order stays");
  const Layout g = layOut(Shape::Grid, eight, c, {1440, 900});
  check(g.hit(c, false) == -1 && g.hit(c + SkPoint{-90, -60}, true) == 0 && g.hit(c + SkPoint{300, 0}, true) == 4 && g.hit(c + SkPoint{80, 0}, false) == 4 && g.hit(c + SkPoint{300, 0}, false) == -1,
        "Grid: the middle is free, the nearest slot counts for a hand that holds; a click a long way off is none");
  const Layout ge = layOut(Shape::Grid, eight, {2, 2}, {1440, 900});
  check(ge.flick(SkPoint{2, 2} + SkPoint{50, 0}) == g.flick(c + SkPoint{50, 0}), "Grid in a corner: a flick means what it means anywhere");
  Layout tiny = layOut(Shape::Circle, std::vector<SkSize>(12, SkSize{70, 48}), {100, 80}, {260, 220});
  check(tiny.inside({260, 220}) && tiny.scale < 1, "A window with no room: the picker gets smaller");
  for (Shape sh : {Shape::Half, Shape::Fan}) {
    const picker::Layout L = picker::layOut(sh, std::vector<SkSize>(5, SkSize{76, 30}), {700, 450}, {1440, 900}, 1, {});
    check(L.turn == 0 && L.spots.size() == 5, std::string(picker::shapeInfo(sh).name) + ": long names make it wider, it turns at an edge only");
  }
}

void testJson() {
  using namespace picker;
  Sets s = defaults();
  s.all[1].on = ui::holdOf(Key::Q);
  s.all[1].labels = Labels::Both;
  s.all[1].look = Look::Boxes;
  s.all[1].size = 1.25f;
  s.all[1].delay = 0.15;
  s.all[0].slots[1] = {"smart:solo", "My solo", "eye", "this:t2"};
  s.all[2].slots[4] = {"cmd:edit.undo", "", "", ""};
  s.all[2].look = Look::Plate;
  s.all[2].place = Place::Mixer;
  s.feel = {Motion::Each, Pointing::Edge, Middle::Cross, By::Through, Tracks::Columns, Asks::Nothing, false};
  bool ok = false;
  const Sets b = fromJson(frame::Json::parse(toJson(s).dump(), &ok));
  check(ok && b == s, "Kept and read again: the same");
  check(fromJson(frame::Json()) == defaults() && fromJson(frame::Json("x")) == defaults(), "Nothing or nonsense: the pickers the app comes with");
  const Sets odd = fromJson(frame::Json::parse(R"({"v":9,"new":1,"pickers":[7,{"name":"A","on":"left","shape":"star","labels":3,"size":99,"delay":"x","slots":["tool:pencil",5,{"do":"later:thing","how":"z"},{}]},{"id":"p1"}]})"));
  check(odd.all.size() == 2 && odd.all[0].shape == Shape::Half && !odd.all[0].hasTrigger() && odd.all[0].size <= 1.6f && odd.all[0].slots.size() == 4 && odd.all[0].slots[0].id == "tool:pencil" &&
            odd.all[0].slots[1].empty() && odd.all[0].slots[2].id == "later:thing" && odd.all[0].id != odd.all[1].id,
        "What it does not know is left as it is, the rest is read");
  // a set from before there was one for devices
  Sets old = defaults();
  old.all.pop_back();
  for (int i : {0, 1, 3}) old.all[4].slots[(size_t)i].how.clear();
  frame::Json j = toJson(old);
  j.set("v", 1);
  check(defaults().all.back().id == "device" && fromJson(j) == defaults(), "Pickers of 1.880 get the one for devices, and Solo under the pointer in the Mixer");
  old.all[4].slots[0] = {"cmd:edit.redo", "", "", ""};
  old.all[4].on = Picker::noTrigger();
  j = toJson(old);
  j.set("v", 1);
  check(fromJson(j) == old, "But nothing the user has set is touched");
  check(fromJson(toJson(old)) == old, "And one that was removed does not come back");
  const std::vector<Slot> three = {{"smart:mute", "", "", "this:t2"}, {"turn:vol", "", "", "set:0.25"}, {"cmd:transport.play", "", "", ""}};
  check(stepsOf(stepsId(three)) == three && stepsOf("steps:").empty() && stepsOf("tool:pencil").empty(), "Steps: written and read again");
  check(stepsOf(stepsId({{"ui:a\nb\tc", "", "", ""}, {stepsId(three), "", "", ""}, {}})).size() == 1, "Steps: no line break gets in, no steps in steps, no empty one");
  check(stepsOf(stepsId(std::vector<Slot>(40, three[0]))).size() == (size_t)kMostSteps, "Steps: 12 at most");
  Picker p = defaults().all[0];
  const auto five = p.slots;
  setShape(p, Shape::Circle);
  check(p.slots.size() == 8 && std::equal(five.begin(), five.end(), p.slots.begin()) && p.slots[6].id == "tool:mute", "Tools as a circle: Glue, Mute and Fade below, the rest where it was");
  setShape(p, Shape::Half);
  check(p.slots == five, "And back");
  p.slots.push_back({"cmd:edit.undo", "", "", ""});
  setShape(p, Shape::Grid);
  setShape(p, Shape::Half);
  check(p.slots.size() == 6 && p.slots[5].id == "cmd:edit.undo", "Another shape never drops a slot that does something");
}

// ============================================================================================ the gesture

void testGesture(Rig& R) {
  R.fresh();
  const SkPoint c = R.middle();
  R.hold(c);
  check(R.P().held() && R.P().layer() && R.P().layer()->board().p.name == "Tools", "Middle button down: the tools stand around it");
  if (!R.P().layer()) return;
  const SkPoint pencil = R.slot(1);
  R.mv(pencil);
  R.settle(.2);
  check(R.P().layer()->hover() == 1, "Moved to a slot: it lights up");
  R.up(pencil);
  check(R.A->tool == T::Pencil && !R.P().open(), "Let go: picked and closed");
  R.settle();
  check(R.app->ui().layers().empty(), "Its last motion over: the layer is gone");

  R.dn(c); R.mv(c + SkPoint{-60, 4}); R.up(c + SkPoint{-60, 4});
  check(R.A->tool == T::Scissors, "Flick to the left before anything is drawn: Scissors");
  R.clean();
  R.dn(c); R.mv(c + SkPoint{10, -14}); R.up(c + SkPoint{10, -14});
  check(R.P().open() && !R.P().held() && R.A->tool == T::Pointer, "A small move is no flick: it stays open");
  R.clean();

  R.hold(c);
  R.up(c + SkPoint{3, 2});
  R.settle(.2);
  check(R.P().open(), "Let go in the middle: it stays open");
  const SkPoint er = R.slot(4);
  R.mv(er); R.frame(); R.dn(er, 0); R.up(er, 0);
  check(R.A->tool == T::Eraser && !R.P().open(), "Then a click picks");
  R.settle();

  auto keptOpen = [&] { R.A->setTool(T::Pointer); R.hold(c); R.up(c); R.settle(.2); return R.P().open(); };
  bool o = keptOpen();
  R.key(Key::Escape, true); R.key(Key::Escape, false);
  check(o && !R.P().open() && R.A->tool == T::Pointer, "Escape closes it");
  o = keptOpen();
  R.dn(R.slot(0), 1); R.up(c, 1);
  check(o && !R.P().open() && R.A->tool == T::Pointer && !R.app->ui().menuOpen(R.app->ui().root()), "A right click closes it, and opens no menu");
  o = keptOpen();
  R.dn(c); R.up(c);
  check(o && !R.P().open() && R.A->tool == T::Eraser, "The button once more in the middle: the tool before this one");
  o = keptOpen();
  check(R.P().layer() && R.P().layer()->board().rest == "Back to Eraser", "And the middle says so");
  R.dn(c, 0); R.up(c, 0);
  check(o && !R.P().open() && R.A->tool == T::Eraser, "A click there does the same");
  o = keptOpen();
  R.dn(c + SkPoint{0, 120}, 0); R.up(c + SkPoint{0, 120}, 0);
  check(o && !R.P().open() && R.A->tool == T::Pointer, "A click where there is no slot closes it");
  R.hold(c);
  R.mv(c + SkPoint{0, 90}); R.up(c + SkPoint{0, 90});
  check(!R.P().open() && R.A->tool == T::Pointer, "Pulled down and let go: closed, nothing changed");
  R.settle();
  R.mv(c); R.frame(); R.dn(c); R.frame(); R.mv(c + SkPoint{-20, 0}); R.up(c + SkPoint{-20, 0});
  check(R.P().open() && !R.P().held() && R.A->tool == T::Pointer, "A quick tap of a hand that jerks picks nothing, though it is drawn");
  const SkPoint there = c + SkPoint{-260, 0};
  R.settle(.2); R.mv(there); R.dn(there); R.settle(.2);
  check(R.P().held() && R.P().layer() && R.P().layer()->board().L.at == there, "The button once more somewhere else: it opens there");
  R.up(there); R.settle(.2);
  R.dn(there + SkPoint{-300, 0}, 0); R.up(there + SkPoint{-300, 0}, 0);
  check(!R.P().open() && R.A->tool == T::Pointer, "A click a long way beside it closes it");
  R.settle();

  bool clear = true;  // the names stand on the screen and over no slot
  for (const picker::ShapeInfo& s : picker::shapes())
    for (const SkPoint& at : {c, SkPoint{3, 3}, SkPoint{1437, 450}, SkPoint{700, 897}}) {
      picker::Picker p = picker::defaults().all[1];
      picker::setShape(p, s.shape);
      p.labels = picker::Labels::Icons;
      const picker::Board b(p, R.P().actions(), R.app->ui().theme(), R.app->ui().text(), at, {1440, 900});
      for (int i = 0; i < (int)p.slots.size(); ++i) {
        const SkRect t = b.tagRect(i);
        clear &= t.left() >= 3.5f && t.top() >= 3.5f && t.right() <= 1436.5f && t.bottom() <= 896.5f;
        for (const picker::Spot& o : b.L.spots) clear &= !SkRect::Intersects(t, o.r);
      }
    }
  check(clear, "Names: on the screen and over no slot, in every shape and at the edges");

  const double x0 = R.A->view().x0;
  R.mv(c, kShift); R.dn(c, kMid, kShift); R.mv(c + SkPoint{-80, 0}, kShift); R.settle(.1); R.up(c + SkPoint{-80, 0}, kMid, kShift);
  check(!R.P().open() && R.A->view().x0 != x0, "Shift + middle still drags the view");
  R.settle();

  // Warp is picked twice: its command would put it down again
  R.give([](picker::Sets& s) { s.all[0].slots = {{"tool:warp", "", "", ""}, {"tool:pencil", "", "", ""}, {"smart:last", "", "", ""}}; });
  R.A->setTool(T::Pencil);
  for (int i = 0; i < 2; ++i) { R.hold(c); R.up(R.slot(0)); R.settle(); }
  check(R.A->tool == T::Warp, "Warp picked twice stays Warp");
  R.hold(c); R.up(R.slot(2)); R.settle();
  check(R.A->tool == T::Pencil, "Last tool: the one before");
  R.hold(c); R.up(R.slot(1)); R.settle();
  check(R.A->tool == T::Pencil, "The tool in the hand picked again stays");
  R.give([](picker::Sets&) {});
  R.clean();
}

void testDelay(Rig& R) {
  R.fresh();
  const SkPoint c = R.middle();
  R.give([](picker::Sets& s) { s.all[0].delay = 0.3; });
  R.mv(c); R.dn(c); R.settle(.15);
  check(R.P().held() && !R.P().layer(), "Show after 0.3 s: nothing yet");
  R.mv(c + SkPoint{60, 0}); R.up(c + SkPoint{60, 0});
  check(R.A->tool == T::Eraser && !R.P().open(), "A flick picks without a picture");
  R.A->setTool(T::Pointer);
  R.dn(c); R.settle(.4);
  check(R.P().layer() && R.P().layer()->drawn(), "And it comes when the hand waits");
  R.up(R.slot(1)); R.settle();
  check(R.A->tool == T::Pencil, "Then it works as always");
  R.give([](picker::Sets&) {});

  frame::Prefs& p = R.app->frame().prefs;
  p.set(picker::kWheel, frame::Json("move"));
  R.A->setTool(T::Pointer);
  double x0 = R.A->view().x0;
  R.mv(c); R.dn(c); R.mv(c + SkPoint{-30, 0}); R.mv(c + SkPoint{-90, 0}); R.settle(.1);
  check(!R.P().open() && R.A->view().x0 > x0, "Move at once: the view goes along");
  R.up(c + SkPoint{-90, 0});
  check(!R.app->ui().captured(), "And it is let go");
  x0 = R.A->view().x0;
  R.mv(c); R.dn(c); R.settle(.25);
  check(R.P().held() && R.P().layer() && R.A->view().x0 == x0, "Held still for 0.15 s: the picker");
  R.up(R.slot(0));
  check(R.A->tool == T::Scissors, "And it picks");
  R.settle();
  R.dn(c); R.up(c); R.settle(.1);
  check(R.P().open() && !R.P().held(), "A tap: it stays open");
  p.reset(picker::kWheel);
  R.clean();
}

void testNeverStuck(Rig& R) {
  R.fresh();
  const SkPoint c = R.middle();
  auto closed = [&](const std::string& how) {
    const bool ok = !R.P().open() && !R.app->ui().captured();
    R.settle();
    check(ok && R.app->ui().layers().empty() && R.A->tool == T::Pointer, "Never stuck: " + how);
    R.clean();
  };
  R.hold(c); R.app->keysLost(); closed("another window takes the keyboard");
  R.hold(c); R.held = 0; R.dn(c + SkPoint{200, 100}, 0); R.up(c + SkPoint{200, 100}, 0); closed("the release never came, the next press says so");
  R.hold(c); R.held = 0; R.dn(c + SkPoint{5, 5});
  check(R.P().held() && SkPoint::Distance(R.P().layer()->board().L.at, c + SkPoint{5, 5}) < 1, "Never stuck: the same button again begins anew");
  R.up(c + SkPoint{5, 5}); R.clean();
  R.hold(c); R.key(Key::Escape, true); R.key(Key::Escape, false); R.up(c); closed("Escape while it is held");
  R.hold(c); R.key(Key::L, true); R.key(Key::L, false); closed("another key");
  if (R.S()->loopOn) R.A->toggleLoop();
  R.A->setTool(T::Pointer);
  R.hold(c); R.fresh(); R.mv(c + SkPoint{-60, 0}); closed("another song opens");
  R.hold(c); R.app->newSong(""); closed("a new song");
  R.fresh();
  R.hold(c); for (ui::View* l : R.app->ui().layers()) R.app->ui().closeLayer(l); R.mv(c + SkPoint{-60, 0}); closed("its layer was closed by somebody else");
  R.hold(c); R.app->frame().cmds.run("app.settings"); R.mv(c + SkPoint{-60, 0});
  check(!R.P().open(), "Never stuck: a window opens");
  R.up(c); R.app->ui().closeLayersAbove(nullptr);
  for (ui::View* l : R.app->ui().layers()) R.app->ui().closeLayer(l);
  R.clean();

  // a key that is held
  R.give([](picker::Sets& s) { s.all[1].on = ui::holdOf(Key::Q); s.all[1].shape = Shape::Half; s.all[1].slots = s.all[0].slots; });
  auto q = [&](bool down, uint32_t m = 0, bool rep = false) { R.key(Key::Q, down, m, rep, 14); };
  R.mv(c); R.frame(); q(true); R.settle(.3);
  check(R.P().held() && R.P().layer() && R.P().layer()->board().L.at == c, "A key: it opens at the pointer");
  q(true, 0, true);
  check(R.P().held() && R.P().ateText(), "Its repeats change nothing, and its letter is no text");
  R.mv(R.slot(1)); q(false);
  check(R.A->tool == T::Pencil && !R.P().open(), "Let go of the key: picked");
  R.clean();
  R.mv(c); q(true); R.settle(.2); R.app->key({false, false, Key::Unknown, kShift, 14});
  check(R.P().open() && !R.P().held(), "Its release comes under another name: known by its place");
  q(true);
  check(!R.P().open(), "The key again closes it");
  q(false); R.clean();
  R.mv(c); q(true); R.settle(.2); R.app->modifiers(kCmd); closed("Command goes down while the key is held");
  R.app->modifiers(0);
  R.mv(c); q(true); R.settle(.2); q(true); check(R.P().held(), "The key down again without a release: a fresh press");
  R.settle(.2); q(false); R.clean();  // held, not tapped: a tap of Q is quantize (mouse_test, Hands)
  R.mv(c); q(true); R.settle(.2); R.app->keysLost(); q(true, 0, true); closed("the key's repeats after the keyboard went"); q(false);
  R.hold(c);
  {  // the app ends while it is in the hand
    R.host.later.clear();
  }
  R.clean();
  R.give([](picker::Sets&) {});
}

void testLists(Rig& R) {
  R.fresh();
  R.give([](picker::Sets& s) { s.all[0].slots = {kSolo, kPencil, {"turn:vol", "", "", ""}, {"smart:snap", "", "", ""}, {"smart:part", "", "", ""}}; });
  const SkPoint c = R.middle();
  auto solos = [&] { std::string s; for (auto& t : R.S()->tracks) s += t.solo ? '1' : '0'; return s; };
  auto undos = [&] { return R.S()->history().undoSteps().size(); };
  R.hold(c);
  R.mv(R.slot(0)); R.settle(.1);
  check(R.rows() < 0, "Solo pointed at: not at once");
  R.settle(.3);
  check(R.rows() == 4 && R.P().layer()->list()->list.rows[1].text == "Pluck" && !R.P().layer()->list()->list.any, "After 0.18 s: every track, in the song's order");
  R.shot("solo-four");
  size_t u = undos();
  R.mv(R.row(1)); R.frame(); R.up(R.row(1));
  check(solos() == "0100" && !R.P().open() && undos() == u + 1, "Let go on a track: solo, one undo step");
  R.settle();

  R.hold(c); R.mv(R.slot(0)); R.settle(.3);
  check(R.P().layer()->list()->list.any && R.P().layer()->board().faces[0].on, "Again: it shows what is solo now");
  R.mv(R.slot(1)); R.frame();
  check(R.rows() < 0 && R.P().layer()->hover() == 1, "Moved back: the tools are there again");
  R.mv(c); R.up(c); R.clean();

  // released on Solo: it stays, and one press slides over several
  R.hold(c); R.up(R.slot(0)); R.settle(.3);
  check(R.P().open() && R.rows() == 4, "Let go on Solo: the tracks stay open");
  u = undos();
  R.mv(R.row(0)); R.dn(R.row(0), 0);
  check(solos() == "1000", "A press takes the solo to that track, as in the headers");
  R.mv(R.row(1)); R.mv(R.row(2)); R.mv(R.row(1)); R.mv(R.row(2)); R.up(R.row(2), 0);
  check(solos() == "1110" && R.P().open() && undos() == u + 1, "Slid over more: each once, one undo step for all");
  R.settle(.2);
  const SkRect cl = R.P().layer()->list()->clear();
  R.dn({cl.centerX(), cl.centerY()}, 0); R.up({cl.centerX(), cl.centerY()}, 0);
  check(solos() == "0000" && R.P().open() && !R.P().layer()->list()->list.any, "Clear takes all of them off");
  R.key(Key::Escape, true); R.key(Key::Escape, false);
  check(!R.P().open(), "Escape closes the list");
  R.A->undo();
  check(solos() == "1110", "Undo brings them back");
  R.A->clearSolos();
  R.clean();

  // while the picker's button is held the left one slides too
  R.hold(c); R.mv(R.slot(0)); R.settle(.3);
  R.mv(R.row(2)); R.dn(R.row(2), 0); R.mv(R.row(3)); R.up(R.row(3), 0);
  check(solos() == "0011" && R.P().held(), "Both buttons: the left one slides over the tracks");
  R.up(R.row(3));
  check(solos() == "0011" || solos() == "0010", "And the picker's own closes it");
  R.A->clearSolos();
  R.clean();

  // pull a volume
  R.A->selectTrack(1);
  const double v0 = R.S()->tracks[1].vol;
  u = undos();
  R.hold(c); const SkPoint v = R.slot(2); R.mv(v); R.settle(.3);
  R.mv(v + SkPoint{0, -20}); R.mv(v + SkPoint{0, -40}); R.settle(.1);
  R.shot("volume");
  R.up(v + SkPoint{0, -40}); R.settle(.8);
  check(R.S()->tracks[1].vol > v0 + 0.05 && undos() == u + 1 && !R.P().open(), "Volume pulled up right there, one undo step");
  const double v1 = R.S()->tracks[1].vol;
  R.hold(c); R.mv(v); R.settle(.4); R.up(v); R.settle(.6);
  check(std::fabs(R.S()->tracks[1].vol - v1) < 1e-9, "Rested on it and let go: the volume stays");
  R.hold(c); R.up(v); R.settle(.2);

  check(!R.P().open() || R.P().layer()->slider() == 2, "Let go on it: the slider waits");
  R.dn(v, 0); R.mv(v + SkPoint{0, 30}); R.up(v + SkPoint{0, 30}, 0); R.settle(.8);
  check(R.S()->tracks[1].vol < v1, "Then a press pulls it");
  R.clean();

  {  // open, and pulled with its own button
    R.hold(c); R.up(v); R.settle(.2);
    R.dn(v); R.mv(v + SkPoint{0, -30}); R.up(v + SkPoint{0, -30});
    const double let = R.S()->tracks[1].vol;
    R.mv(v + SkPoint{0, 40}); R.settle(.3);
    check(let > v1 - .2 && std::fabs(R.S()->tracks[1].vol - let) < 1e-9, "Its own button pulls it too, and letting go lets go");
    R.clean();
  }

  R.hold(c); R.mv(R.slot(3)); R.settle(.3);
  int bar = -1;
  if (const picker::ListBox* l = R.P().layer()->list()) for (int i = 0; i < R.rows(); ++i) if (l->list.rows[(size_t)i].id == "bar") bar = i;
  R.mv(R.row(bar)); R.up(R.row(bar)); R.settle();
  check(R.A->snap == "1 bar", "Snap: a step picked from its list");
  R.hold(c); R.mv(R.slot(4)); R.settle(.3);
  check(R.rows() == 2, "Go to part: the parts of the song");
  R.mv(R.row(1)); R.up(R.row(1)); R.settle();
  check(std::fabs(R.A->cursor() - 16) < 1e-6, "And the playhead goes there");

  // the ways one slot can solo
  R.A->selectTrack(2);
  R.give([](picker::Sets& s) { s.all[0].slots = {{"smart:solo", "", "", "selected"}, {"smart:mute", "", "", "this:t1"}, {"picker:edit", "", "", ""}, {"cmd:transport.loop", "", "", "held"}, {}}; });
  R.hold(c); R.up(R.slot(0)); R.settle();
  check(solos() == "0010", "Solo of the selected track: at once");
  R.hold(c); R.up(R.slot(1)); R.settle();
  check(R.S()->tracks[0].mute, "Mute of the track it was mapped from");
  R.hold(c); R.up(R.slot(2)); R.settle(.3);
  check(R.P().open() && R.P().layer()->board().p.id == "edit", "A slot that opens another picker");
  R.clean();
  const bool was = R.S()->loopOn;
  R.hold(c); R.mv(R.slot(3)); R.settle(.3);
  const bool on = R.S()->loopOn;
  R.up(R.slot(3)); R.settle();
  check(on != was && R.S()->loopOn == was, "While held: on for as long as the hand stays");
  int empty = -1;
  R.P().onEmpty = [&](const std::string& id, int slot, SkPoint) { empty = id == "tools" ? slot : -2; };
  R.hold(c); R.up(R.slot(4)); R.settle();
  check(empty == 4 && !R.P().open(), "An empty slot says so");
  R.P().onEmpty = nullptr;
  R.give([](picker::Sets&) {});
  R.clean();
}

void testNotes(Rig& R) {
  R.fresh();
  R.A->select({"m1"}, false);
  R.A->openPianoRoll("m1");
  R.settle();
  ui::PianoRoll* N = R.A->pianoRoll();
  N->setTool(ui::PianoRoll::Tool::Select);
  const SkRect w = N->canvas()->winRect();
  const SkPoint c{w.centerX(), w.centerY()};
  R.hold(c);
  R.shot("notes");
  R.up(R.slot(0)); R.settle();
  check(N->tool == ui::PianoRoll::Tool::Slice && R.A->tool == T::Pointer, "Over the note editor: its own tool, not the arrangement's");
  N->close();
  R.settle();
  R.clean();
}

void testNeighbours(Rig& R) {
  R.fresh();
  const SkPoint c = R.middle();
  R.app->frame().prefs.set("arrange.mouseTools", frame::Json("middle=mute"));
  R.settle(.1);
  R.mv(c); R.dn(c); R.settle(.1);
  check(!R.P().open() && R.P().clash(R.P().sets().all[0]).find("Mute") != std::string::npos, "A tool on the middle button keeps it, and the settings can say why: " + R.P().clash(R.P().sets().all[0]));
  R.up(c);
  R.app->frame().prefs.reset("arrange.mouseTools");
  R.settle(.1);
  check(R.P().clash(R.P().sets().all[0]).empty(), "Without it the picker has the button");
  R.give([](picker::Sets& s) { s.all[2].on = {0, 2}; });
  check(!R.P().clash(R.P().sets().all[2]).empty() && R.P().clash(R.P().sets().all[0]).empty(), "Two pickers on one button: the first one opens");
  R.give([](picker::Sets&) {});
  // something in the hand
  const SkPoint empty = c + SkPoint{0, 40};
  R.mv(empty); R.dn(empty, 0); R.mv(empty + SkPoint{30, 10}); R.dn(empty + SkPoint{30, 10});
  check(!R.P().open(), "A drag in the hand: the middle button opens nothing");
  R.up(empty, kMid); R.up(empty, 0);
  R.clean();
  check(!frame::ownData(R.app->frame().prefs, picker::kPref) && !frame::ownData(R.app->frame().prefs, picker::kWheel), "The pickers are in the settings backups");
}

// every choice of "All pickers", and the places
void testFeel(Rig& R) {
  using namespace picker;
  R.fresh();
  const SkPoint c = R.middle();
  auto with = [&](const std::function<void(Feel&)>& f, const std::function<void(Sets&)>& g = {}) {
    R.clean();
    R.give([&](Sets& s) { f(s.feel); if (g) g(s); });
    R.A->setTool(T::Pointer);
  };
  with([](Feel& f) { f.by = By::LetGo; });
  R.A->setTool(T::Mute); R.hold(c); R.up(R.slot(1)); R.settle();
  R.dn(c); R.up(c);
  check(!R.P().open() && R.A->tool == T::Mute, "Let go: a tap in the middle is the tool before this one");
  R.settle(); R.hold(c); R.mv(R.slot(1)); R.frame(); R.mv(c); R.up(c);
  check(!R.P().open() && R.A->tool == T::Mute, "Let go: out and back closes it, nothing changed");
  R.settle(); R.hold(c); R.up(R.slot(0));
  check(R.A->tool == T::Scissors, "Let go: on a slot it picks");

  with([](Feel& f) { f.by = By::Click; });
  R.hold(c); R.up(R.slot(1)); R.settle(.2);
  check(R.P().open() && R.A->tool == T::Pointer, "Click: letting go on a slot picks nothing, it stays");
  R.dn(R.slot(1), 0); R.up(R.slot(1), 0);
  check(!R.P().open() && R.A->tool == T::Pencil, "Click: a click does");

  with([](Feel& f) { f.by = By::Through; });
  R.hold(c); R.mv(R.slot(1)); R.frame();
  check(R.P().held(), "Pass through: on the slot it waits");
  const SkPoint way = R.slot(1) - c;
  R.mv(c + way * 3);
  check(!R.P().open() && R.A->tool == T::Pencil, "Pass through: out of its edge it is picked, the button still down");
  const double x0 = R.A->view().x0;
  R.mv(c + way * 4); R.up(c + way * 4); R.settle();
  check(R.A->view().x0 == x0 && !R.app->ui().captured() && R.A->tool == T::Pencil, "And its release reaches nothing");
  with([](Feel& f) { f.by = By::Through; }, [](Sets& s) { s.all[0].slots[1] = kSolo; });
  R.hold(c); R.mv(c + way * 3); R.frame();
  check(R.P().held(), "Pass through: a slot that opens more does not go by itself");

  // it comes to rest the same way whatever the motion, and asks for no more frames
  for (const auto& w : kMotions) {
    with([&](Feel& f) { f.motion = w.v; });
    R.mv(c); R.frame(); R.dn(c); R.frame(); R.frame(); R.frame(); R.frame();
    R.shot(std::string("motion-") + w.id, SkRect::MakeXYWH(c.x() - 130, c.y() - 110, 260, 180));
    R.settle(.8);
    const int d = R.drawn;
    R.settle(.3);
    check(R.drawn == d && R.P().held(), std::string("Opening, ") + w.name + ": it comes to rest");
    R.up(R.slot(1)); R.settle();
    check(R.A->tool == T::Pencil && R.app->ui().layers().empty(), std::string("Opening, ") + w.name + ": it picks and goes");
  }
  // what a pointed slot leaves behind must be gone: the picture after a round trip is the one before
  auto copy = [&](SkRect q) {
    SkPixmap pm, cut;
    R.surf->peekPixels(&pm);
    std::vector<uint32_t> v;
    if (pm.extractSubset(&cut, SkRect::MakeLTRB(q.left() * 2, q.top() * 2, q.right() * 2, q.bottom() * 2).round()))
      for (int y = 0; y < cut.height(); ++y) v.insert(v.end(), cut.addr32(0, y), cut.addr32(0, y) + cut.width());
    return v;
  };
  const SkRect around = SkRect::MakeXYWH(c.x() - 220, c.y() - 180, 440, 340);
  for (const auto& w : kPointings)
    for (const auto& k : kLooks) for (const Shape sh : {Shape::Half, Shape::Grid, Shape::Honey, Shape::Column}) {
      with([&](Feel& f) { f.pointing = w.v; f.last = false; }, [&](Sets& s) { s.all[0].look = k.v; setShape(s.all[0], sh); });
      R.hold(c); R.settle(.4);
      const auto before = copy(around);
      R.mv(R.slot(1)); R.settle(.4);
      const auto on = copy(around);
      if (sh == Shape::Half) R.shot(std::string("point-") + w.id + "-" + k.id, SkRect::MakeXYWH(c.x() - 130, c.y() - 110, 260, 180));
      R.mv(c); R.settle(.5);
      if (on == before || copy(around) != before) check(false, std::string("Pointing leaves nothing behind: ") + w.name + ", " + k.name + ", " + shapeInfo(sh).name);
    }
  check(true, "Pointing: four ways on four looks and four shapes");
  for (const auto& w : kMiddles) {
    with([&](Feel& f) { f.middle = w.v; });
    R.A->setTool(T::Pencil); R.P().actions().noteTool();
    R.hold(c); R.up(c); R.settle(.3);
    R.shot(std::string("middle-") + w.id, SkRect::MakeXYWH(c.x() - 130, c.y() - 110, 260, 180));
    R.dn(c, 0); R.up(c, 0);
    check(!R.P().open() && (R.A->tool == T::Pencil) == (w.v == Middle::Cross), std::string("Middle, ") + w.name + ": a click there " + (w.v == Middle::Cross ? "closes" : "brings the last tool"));
  }

  // the tracks as a fan and as columns
  auto solos = [&] { std::string s; for (auto& t : R.S()->tracks) s += t.solo ? '1' : '0'; return s; };
  for (const Tracks form : {Tracks::Fan, Tracks::Columns}) {
    const std::string name = form == Tracks::Fan ? "Fan" : "Columns";
    with([&](Feel& f) { f.tracks = form; }, [](Sets& s) { s.all[0].slots[0] = kSolo; });
    R.hold(c); R.mv(R.slot(0)); R.settle(.4);
    const ListBox* l = R.P().layer() ? R.P().layer()->list() : nullptr;
    check(l && l->form == form && R.rows() == 4, name + ": the tracks");
    if (!l) continue;
    bool ok = true;
    for (int i = 0; i < 4; ++i) {
      const SkRect q = l->row(i);
      ok &= l->at({q.centerX(), q.centerY()}) == i && q.left() >= 4 && q.top() >= 4 && q.right() <= 1436 && q.bottom() <= 896;
      for (const Spot& s : R.P().layer()->board().L.spots) ok &= !SkRect::Intersects(q, s.r);
    }
    check(ok, name + ": each on the screen, over no slot, and hit in its middle");
    R.mv(R.row(2)); R.settle(.2); R.shot("tracks-" + std::string(form == Tracks::Fan ? "fan" : "columns"));
    check(R.P().layer()->list() && R.P().layer()->row() == 2, name + ": the hand gets there");
    R.up(R.row(2)); R.settle();
    check(solos() == "0010", name + ": let go on one: solo");
    R.hold(c); R.up(R.slot(0)); R.settle(.3);
    R.mv(R.row(0)); R.dn(R.row(0), 0); R.mv(R.row(1)); R.up(R.row(1), 0); R.settle(.2);
    check(solos().substr(0, 2) == "11" && R.P().open(), name + ": slid over two");
    if (R.P().layer() && R.P().layer()->list()) { const SkRect k = R.P().layer()->list()->clear(); R.dn({k.centerX(), k.centerY()}, 0); R.up({k.centerX(), k.centerY()}, 0); }
    check(solos() == "0000", name + ": Clear");
    R.A->clearSolos();
  }
  with([](Feel& f) { f.tracks = Tracks::Fan; }, [](Sets& s) { setShape(s.all[0], Shape::Grid); s.all[0].slots[0] = kSolo; });
  R.hold(c); R.mv(R.slot(0)); R.settle(.4);
  check(R.P().layer()->list() && R.P().layer()->list()->form == Tracks::List, "Fan beside a grid: a list");

  // the place under the pointer
  with([](Feel&) {});
  R.app->frame().cmds.run("view.mixer"); R.settle(.8);
  const SkRect m = R.A->mixer()->winRect();
  const SkPoint in{m.centerX(), m.centerY()};
  R.hold(in);
  check(R.P().held() && R.P().layer()->board().p.id == "mixer", "Over the Mixer: its own slots");
  R.shot("place-mixer");
  R.clean();
  R.give([](Sets& s) { s.all[4].on = Picker::noTrigger(); });
  R.hold(in);
  check(R.P().held() && R.P().layer()->board().p.id == "tools", "Without them: the one for everywhere");
  R.clean();
  R.app->frame().cmds.run("view.mixer"); R.settle(.8);
  R.give([](Sets& s) { s.all[1].on = {0, 2}; s.all[1].place = Place::Notes; });
  check(R.P().clash(R.P().sets().all[1]).empty() && !R.P().clash(R.P().sets().all[3]).empty(), "Two for one place clash, two places do not");
  R.give([](Sets&) {});
  R.clean();
}

// Tool Bar, Logic Style, Click Tools
void testWays(Rig& R) {
  R.fresh();
  auto tools = [&] { return ui::writeMouseTools(R.A->moreTools()); };
  auto seen = [&](const char* id) { const ui::BarControl* k = R.A->findControl(id); return k && k->view && !k->view->hidden(); };
  R.A->setMoreTools(ui::readMouseTools("middle=mute"));
  R.A->setToolRight(T::Eraser);
  check(R.A->toolWay() == "bar" && seen("top.toolRight"), "Tool Bar is the usual way");
  R.A->setToolWay("logic"); R.settle(.2);
  check(R.A->moreTools().size() == 2 && R.A->moreTools()[0].on == ui::MouseTrigger{kPrimary, 0} && R.A->moreTools()[0].tool == T::Marquee && R.A->toolRight == T::Menu && !seen("top.toolRight") && seen("top.tool3"),
        "Logic Style: a click and Cmd + click, the user's own tools stay: " + tools());
  R.A->setMoreTools(ui::readMouseTools("mod+left=glue"));
  R.A->setToolWay("click"); R.settle(.2);
  check(R.A->moreTools().size() == 4 && R.A->toolRight == T::Eraser && seen("top.toolRight"), "Click Tools: every click has its own: " + tools());
  const SkRect lanes = R.A->timeline()->winRect();
  SkPoint at{0, 0};  // the middle of the clip with notes
  for (float y = lanes.top() + 4; y < lanes.bottom() && at.y() == 0; y += 6)
    for (float x = lanes.left() + 4; x < lanes.right() && at.y() == 0; x += 6)
      if (R.A->timeline()->hitAt({x - lanes.left(), y - lanes.top()}).clipId == "m1") at = {x + 120, y + 24};
  const size_t had = R.S()->tracks[1].clips.size();
  R.mv(at, kPrimary); R.dn(at, 1, kPrimary); R.up(at, 1, kPrimary); R.settle(.2);
  check(R.S()->tracks[1].clips.size() == had + 1 && R.A->tool == T::Pointer, "And it works: Cmd + right click cuts: " + std::to_string(had) + " to " + std::to_string(R.S()->tracks[1].clips.size()) + ", at " + std::to_string(at.x()) + " " + std::to_string(at.y()));
  R.A->setToolWay("logic");
  check(tools() == "mod+left=glue", "Each way keeps its own tools");
  R.A->setToolWay("bar"); R.settle(.2);
  check(tools() == "middle=mute" && R.A->toolRight == T::Eraser && seen("top.toolRight"), "And Tool Bar is as it was: " + tools() + ", right " + ui::toolInfo(R.A->toolRight).id + (seen("top.toolRight") ? "" : ", no button"));
  R.A->setToolRight(T::Menu);
  R.A->setMoreTools({});
  for (const char* id : {"arrange.toolWay.bar", "arrange.toolWay.logic", "arrange.toolWay.click"}) R.app->frame().prefs.reset(id);
  R.clean();
}

void testIdle(Rig& R) {
  R.fresh();
  const SkPoint c = R.middle();
  R.settle(1.5);
  auto frames = [&](double s) { const int d = R.drawn; R.settle(s); return R.drawn - d; };
  check(frames(1) == 0, "Closed: no frame is asked for");
  auto pixel = [&](SkPoint p) { SkPixmap pm; R.surf->peekPixels(&pm); return pm.getColor((int)(p.x() * 2), (int)(p.y() * 2)); };
  const picker::Layout L0 = picker::Board(R.P().sets().all[0], R.P().actions(), R.app->ui().theme(), R.app->ui().text(), c, R.app->ui().size()).L;
  const SkPoint spot{L0.spots[0].r.left() + 2, L0.spots[0].r.top() + 2};
  const SkColor before = pixel(spot);
  R.hold(c); R.settle(.6);
  check(pixel(spot) != before && pixel(spot) == (R.app->ui().theme().strip | 0xff000000), "It is drawn without a move of the pointer");
  check(frames(1) == 0 && R.P().held(), "Held and still: no frame");
  R.mv(R.slot(1)); R.settle(.6);
  check(frames(1) == 0, "On a slot: no frame");
  R.up(c); R.settle(.6);
  check(frames(1) == 0 && R.P().open(), "Open: no frame");
  R.clean();
  R.give([](picker::Sets& s) { s.all[0].slots[0] = kSolo; });
  R.hold(c); R.mv(R.slot(0)); R.settle(1);
  check(frames(1) == 0 && R.rows() > 0, "The second picker open: no frame");
  R.clean();
  R.settle(.5);
  // one slot to the next: only these two and the words are drawn again
  R.give([](picker::Sets&) {});
  R.hold(c); R.settle(.5); R.mv(R.slot(1)); R.settle(.5);
  R.mv(R.slot(2)); R.frame();
  check(R.app->ui().stats().dirtyShare < 0.05, "From slot to slot: a small part of the window is drawn again");
  R.clean();
  // the reduced motion switch
  ui::Tween::instant = true;
  R.mv(c); R.dn(c); R.frame(); R.frame();
  const int d = R.drawn;
  R.frame(); R.frame();
  check(R.drawn == d && R.P().layer(), "Fewer animations: there at once");
  R.up(R.slot(0)); R.frame(); R.frame();
  check(R.app->ui().layers().empty() && R.A->tool == T::Scissors, "And gone at once");
  ui::Tween::instant = false;
  R.clean();
}

// ============================================================================================ changing it where it stands

// a painted button or dial of any view that shows, by its id, window points
SkRect spotOf(Rig& R, const std::string& id) {
  SkRect found = SkRect::MakeEmpty();
  std::function<void(ui::View*)> walk = [&](ui::View* v) {
    if (v->hidden() || !found.isEmpty()) return;
    std::vector<ui::View::ActionSpot> a;
    std::vector<ui::View::KnobSpot> k;
    v->actionSpots(a);
    v->knobSpots(k);
    const SkRect w = v->winRect();
    for (auto& s : a) if (found.isEmpty() && s.id == id) found = s.r.makeOffset(w.left(), w.top());
    for (auto& s : k) if (found.isEmpty() && s.pid == id) found = s.r.makeOffset(w.left(), w.top());
    for (auto& c : v->children()) walk(c.get());
  };
  for (ui::View* l : R.app->ui().layers()) walk(l);
  walk(R.app->ui().root());
  return found;
}
SkPoint mid(const SkRect& r) { return {r.centerX(), r.centerY()}; }
SkPoint barSpot(Rig& R, const std::string& id) { const ui::BarControl* k = R.A->findControl(id); return k && k->view ? mid(k->view->winRect()) : SkPoint{0, 0}; }
void click(Rig& R, SkPoint p, uint32_t m = 0) { R.mv(p, m); R.dn(p, 0, m); R.up(p, 0, m); R.settle(.15); }
void drag(Rig& R, SkPoint a, SkPoint b) { R.mv(a); R.dn(a, 0); R.mv(a + SkPoint{5, 5}); R.frame(); R.mv(b); R.frame(); R.up(b, 0); R.settle(.15); }
std::string ids(Rig& R, int which = 0) { std::string s; for (const picker::Slot& k : R.P().sets().all[(size_t)which].slots) s += (k.id.empty() ? "-" : k.id) + (k.how.empty() ? "" : "/" + k.how) + " "; return s; }

void testEdit(Rig& R) {
  R.fresh();
  const SkPoint c = R.middle();
  R.give([](picker::Sets& s) { s.all[0].slots.push_back({}); });
  const int n = (int)R.P().sets().all[0].slots.size();
  const std::string first = ids(R);
  picker::Editor* E = R.P().edit("tools", c);
  R.settle();
  check(E && R.P().editor() == E && !R.P().open(), "Edit: the picker stands open, with its tray");
  const SkSize win = R.app->ui().size();
  const SkRect all = E->board().L.bounds();
  check(E->tray().left() >= 0 && E->tray().right() <= win.width() && E->tray().top() >= 0 && E->tray().bottom() <= win.height() && !SkRect::Intersects(E->tray(), all), "The tray is on the screen and beside the picker");
  auto slot = [&](int i) { return E->board().L.spots[(size_t)i].c(); };
  auto id = [&](int i) { return R.P().sets().all[0].slots[(size_t)i].id; };
  const std::string a = id(0), b = id(2);
  drag(R, slot(0), slot(2));
  check(id(0) == b && id(2) == a, "A slot dragged onto another one: they change places");
  drag(R, slot(1), {all.left() - 60, all.bottom() + 60});
  check(id(1).empty(), "Dragged out: it is gone");
  R.key(Key::Z, true, kPrimary); R.settle(.1);
  check(!id(1).empty() && id(0) == b, "Undo: it is back");
  R.key(Key::Z, true, kPrimary); R.settle(.1);
  check(ids(R) == first, "Undo: and the first two");
  click(R, mid(E->buttonRect("redo")));
  check(id(0) == b, "Redo with its button");
  click(R, mid(E->buttonRect("undo")));
  drag(R, mid(E->chipRect("smart:solo")), slot(1));
  check(id(1) == "smart:solo" && E->chosen() == 1, "From the tray into a slot");
  click(R, slot(1)); check(E->chosen() == -1, "A click on the chosen slot: none is chosen");
  click(R, mid(E->chipRect("cmd:transport.play")));
  check(id(n - 1) == "cmd:transport.play", "A click in the tray: into the first empty slot");
  click(R, slot(3)); click(R, mid(E->chipRect("smart:last")));
  check(id(3) == "smart:last", "Or into the chosen one: Last tool");
  click(R, mid(E->buttonRect("clear")));
  check(id(3).empty(), "The cross at a slot empties it");
  click(R, mid(E->buttonRect("more"))); click(R, mid(E->buttonRect("more")));
  check((int)R.P().sets().all[0].slots.size() == n + 2, "+ makes room for more");
  click(R, mid(E->buttonRect("less")));
  check((int)R.P().sets().all[0].slots.size() == n + 1, "- takes the last one away");
  click(R, slot(3)); click(R, mid(E->buttonRect("any"))); R.settle(.3);
  check(R.app->ui().layers().size() > 1, "Any command: a list to search");
  for (char ch : std::string("duplicate")) R.app->text({std::string(1, ch)});
  R.settle(.2);
  R.key(Key::Enter, true); R.settle(.3);
  check(R.P().editor() == E && id(3).rfind("cmd:", 0) == 0, "And one of it goes into the slot: " + id(3));
  const T before = R.A->tool;
  R.key(Key::M, true); R.settle(.1);
  check(!R.S()->tracks[0].mute && R.A->tool == before, "No letter works on the song behind it");
  {  // Undo with a slot in the hand that it takes away
    const size_t had = R.P().sets().all[0].slots.size();
    click(R, mid(E->buttonRect("more")));
    E->put((int)had, kPencil);
    R.settle(.1);
    R.dn(slot((int)had), 0); R.mv(slot((int)had) + SkPoint{9, 9}); R.frame(); R.mv(slot(0)); R.frame();
    R.key(Key::Z, true, kPrimary); R.key(Key::Z, true, kPrimary);
    const std::string now = ids(R);
    R.mv(slot(1)); R.frame(); R.up(slot(1), 0); R.settle(.1);
    check(R.P().sets().all[0].slots.size() == had && ids(R) == now, "Undo with a slot in the hand lets go of it: " + now + " / " + ids(R));
  }
  R.mv(c); R.dn(c); R.settle(.2);
  check(!R.P().open(), "Its own button opens nothing over it");
  R.up(c);
  R.dn(slot(0), 0); R.mv(slot(1)); R.frame(); R.P().lost(); R.settle(.1);
  R.up(slot(1), 0);
  check(R.P().editor() == E && id(0) == a, "Another program comes in front with a slot in the hand: it goes back");
  R.key(Key::Escape, true); R.settle();
  check(!R.P().editor() && R.app->ui().layers().empty(), "Escape closes it");
  R.app->frame().cmds.run("picker.edit"); R.settle();
  check(R.P().editor() && R.P().editor()->picker().id == "tools", "Edit Tool Picker opens the last one");
  click(R, mid(R.P().editor()->buttonRect("done")));
  R.settle();
  check(!R.P().editor(), "Done closes it");
  R.give([](picker::Sets& s) { s.all[0].slots.resize(25, kPencil); });
  E = R.P().edit("tools", c);
  R.settle();
  if (E) { click(R, mid(E->buttonRect("less"))); E->done(); }
  R.settle();
  check(R.P().sets().all[0].slots.size() == 24, "- takes one away from a large picker too (" + std::to_string(R.P().sets().all[0].slots.size()) + " of 25)");
  R.give([](picker::Sets& s) { s.all[0].slots[1] = {}; });
  R.hold(c); R.up(R.slot(1)); R.settle();
  check(R.P().editor() && R.P().editor()->chosen() == 1, "An empty slot let go on: it opens there, that slot chosen");
  R.fresh();
  check(R.P().editor() || R.app->ui().layers().empty(), "Another song: nothing is stuck");
  if (R.P().editor()) R.P().editor()->done();
  R.settle();
  R.give([](picker::Sets&) {});
  R.clean();
}

void testMap(Rig& R) {
  R.fresh();
  const SkPoint c = R.middle();
  R.give([](picker::Sets&) {});
  const picker::Ground G = R.P().actions().ground();
  auto at = [&](SkPoint p) { return picker::controlAt(G, p, nullptr); };
  check(at(mid(spotOf(R, "track:solo:@t2"))).id == "track:solo:@t2" && at(mid(spotOf(R, "track:solo:@t2"))).name == "Solo, Pluck", "Found: Solo in a track header");
  check(at(mid(spotOf(R, "track:mute:@t3"))).id == "track:mute:@t3", "Found: Mute in a track header");
  check(at(barSpot(R, "transport.play")).id == "cmd:transport.play", "Found: Play");
  check(!at(c), "The empty arrangement is nothing: " + at(c).id);

  auto open = [&](int slot) { picker::Editor* E = R.P().edit("tools", c, slot); R.settle(); return E; };
  auto slot0 = [&] { return R.P().sets().all[0].slots[0]; };
  auto solos = [&] { std::string s; for (auto& t : R.S()->tracks) s += t.solo ? '1' : '0'; return s; };
  auto cable = [&](SkPoint p) {
    picker::Editor* E = R.P().editor();
    click(R, mid(E->buttonRect("map")));
    check(E->mapping(), "Map: the cable hangs");
    R.mv(p); R.frame(); R.frame();
  };
  auto close = [&] { if (R.P().editor()) R.P().editor()->done(); R.settle(); };

  picker::Editor* E = open(0);
  const std::string old = slot0().id;
  cable(mid(spotOf(R, "track:solo:@t2")));
  check(E->under().name == "Solo, Pluck", "The button under the pointer says its name");
  R.key(Key::Escape, true); R.settle(.1);
  check(!E->mapping() && R.P().editor() == E && slot0().id == old, "Escape stops the cable, nothing changed");
  // the question, its three ways
  for (int way = 0; way < 3; ++way) {
    cable(mid(spotOf(R, "track:solo:@t2")));
    click(R, mid(spotOf(R, "track:solo:@t2")));
    check(solos() == "0000" && slot0().id == "smart:solo" && E->asking() && E->ways().size() == 4, "A click maps it and does not press it; the question comes");
    if (!E->asking()) break;
    const SkRect q = E->askRect(way);
    const std::string how = E->ways()[(size_t)way].id;
    check(q.left() >= 0 && q.right() <= R.W && q.top() >= 0 && !SkRect::Intersects(q, E->tray()), "Its drawings are on the screen, beside the tray");
    click(R, mid(q));
    check(!E->asking() && slot0().how == (way ? how : ""), "One tap answers: " + E->ways()[0].id + slot0().how);
    close();
    R.A->selectTrack(2);
    R.hold(c); R.up(R.slot(0)); R.settle();
    if (how == "choose") { check(R.P().open() && R.rows() >= 4, "Choose track: the tracks stand there"); R.up(R.row(1), 0); R.clean(); }
    else check(solos() == (how == "selected" ? "0010" : "0100"), how + ": this one solos " + solos());
    R.A->clearSolos();
    R.clean();
    E = open(0);
  }
  cable(mid(spotOf(R, "track:mute:@t1"))); click(R, mid(spotOf(R, "track:mute:@t1")));
  click(R, {40, (float)R.H - 40});
  check(!E->asking() && slot0() == picker::Slot{"smart:mute", "", "", ""}, "A click beside the question: the first way stays");
  // pulled out of the button in one drag
  {
    const SkPoint a = mid(E->buttonRect("map")), b = barSpot(R, "transport.play");
    R.mv(a); R.dn(a, 0); R.mv(a + SkPoint{-20, -20}); R.frame(); R.mv(b); R.frame(); R.up(b, 0); R.settle(.1);
    check(slot0().id == "cmd:transport.play" && !E->asking() && !E->mapping(), "The cable pulled onto Play: a plain action asks nothing");
  }
  close();
  const bool ran = R.A->playing();
  R.hold(c); R.up(R.slot(0)); R.settle(.2);
  check(R.A->playing() != ran, "And the slot plays");
  R.app->frame().cmds.run("transport.stop"); R.settle(.2);
  R.clean();

  // the Mixer, its buttons and dials: the cable stands above it
  R.app->frame().cmds.run("view.mixer"); R.settle(.6);
  E = open(0);
  SkRect mute = SkRect::MakeEmpty(), vol = SkRect::MakeEmpty();
  const SkRect tl = R.A->headers()->winRect();
  for (float y = 60; y < (float)R.H - 4 && (mute.isEmpty() || vol.isEmpty()); y += 5)
    for (float x = 4; x < (float)R.W - 4 && (mute.isEmpty() || vol.isEmpty()); x += 5) {
      if (tl.contains(x, y)) continue;
      const picker::Control k = picker::controlAt(G, {x, y}, E);
      if (k.id == "track:mute:@t2" && mute.isEmpty()) mute = k.r;
      if (k.id.rfind("knob:", 0) == 0 && k.id.find("t2") != std::string::npos && vol.isEmpty()) vol = k.r;
    }
  check(!mute.isEmpty() && !vol.isEmpty(), "Found in the Mixer: Mute and a fader or dial");
  cable(mid(mute));
  check(E->under().id == "track:mute:@t2", "The cable reaches the Mixer");
  R.shot("cable-mixer");
  click(R, mid(mute));
  check(slot0().id == "smart:mute" && !R.S()->tracks[1].mute, "Mapped from the Mixer, not pressed");
  if (E->asking()) click(R, mid(E->askRect(0)));
  cable(mid(vol)); click(R, mid(vol));
  check(slot0().id.rfind("knob:", 0) == 0 && E->asking() && E->ways().size() == 2, "A fader: slide or reset: " + slot0().id);
  if (E->asking()) click(R, mid(E->askRect(0)));
  close();
  R.app->frame().cmds.run("view.mixer"); R.settle(.6);
  R.clean();

  // a dial of a device
  R.A->selectTrack(1);
  R.settle(.8);
  SkRect dial = SkRect::MakeEmpty();
  std::string pid;
  for (int turn = 0; turn < 2 && dial.isEmpty(); ++turn) {
    if (turn) { R.app->frame().cmds.run("view.devices"); R.settle(.8); }
  for (float y = (float)R.H * .5f; y < (float)R.H - 4 && dial.isEmpty(); y += 5)
    for (float x = 200; x < (float)R.W - 4 && dial.isEmpty(); x += 5)
      if (const picker::Control k = at({x, y}); k.id.rfind("knob:", 0) == 0 && !R.A->headers()->winRect().contains(x, y)) { dial = k.r; pid = k.id; }
  }
  check(!dial.isEmpty(), "Found: a dial of a device: " + pid);
  if (!dial.isEmpty()) {
    E = open(0);
    cable(mid(dial));
    R.shot("cable-dial");
    click(R, mid(dial));
    check(slot0().id == pid && E->asking(), "Mapped: " + slot0().id);
    if (E->asking()) click(R, mid(E->askRect(0)));
    close();
    const picker::Face f0 = R.P().actions().face(slot0());
    R.hold(c); R.mv(R.slot(0)); R.dn(R.slot(0), 0); R.mv(R.slot(0) + SkPoint{0, -40}); R.frame(); R.mv(R.slot(0) + SkPoint{0, 40}); R.frame(); R.mv(R.slot(0) + SkPoint{0, -25}); R.frame();
    const picker::Face f1 = R.P().actions().face(slot0());
    R.up(R.slot(0), 0); R.clean();
    check(f0.value != f1.value, "And its slot turns it: " + f0.value + " > " + f1.value);
  }

  // a button that has no command: pressed where it stands
  struct Lamp : ui::View {
    int n = 0;
    Lamp() { ownSize = true; movable = false; dimsUnder = false; width(120); height(40); cursor = Cursor::Point; }
    std::string describe() const override { return "Lamp"; }
    bool pointer(const PointerEvent& e, SkPoint) override { n += e.kind == PointerEvent::Down; return true; }
  };
  auto own = std::make_unique<Lamp>();
  Lamp* lamp = own.get();
  R.app->ui().openLayer(std::move(own), {30, 500}, false, false);
  R.settle(.3);
  const picker::Control l = at(mid(lamp->winRect()));
  check(l.id.rfind("ui:", 0) == 0 && l.name == "Lamp", "Found: a button without a command: " + l.id);
  E = open(0);
  cable(mid(lamp->winRect())); click(R, mid(lamp->winRect()));
  check(slot0().id == l.id && lamp->n == 0, "Mapped, not pressed");
  close();
  check(!R.P().actions().face(slot0()).dim, "While it is on the screen: bright");
  R.hold(c); R.up(R.slot(0)); R.settle(.2);
  check(lamp->n == 1, "The slot presses it where it stands");
  R.clean();
  R.app->ui().closeLayer(lamp); R.settle(.3);
  check(R.P().actions().face(slot0()).dim, "Not on the screen: dim");
  R.hold(c); R.mv(R.slot(0)); R.settle(.3); R.shot("dim", SkRect::MakeXYWH(c.x() - 330, c.y() - 230, 660, 460)); R.up(R.slot(0)); R.settle();
  check(!R.P().open(), "And it does nothing");
  // kept and read again
  const picker::Sets s = R.P().sets();
  check(picker::fromJson(picker::toJson(s)) == s, "What was mapped is kept as it is");
  R.give([](picker::Sets&) {});
  R.clean();
}

ui::View* pageOf(Rig& R) {
  std::function<bool(ui::View*)> has = [&](ui::View* v) { if (v->describe() == "Tool Picker…: page") return true; for (auto& k : v->children()) if (has(k.get())) return true; return false; };
  for (ui::View* l : R.app->ui().layers()) if (has(l)) return l;
  return nullptr;
}
SkRect named(ui::View* v, const std::string& what) {
  if (!v || v->hidden()) return SkRect::MakeEmpty();
  if (v->describe() == what) return v->winRect();
  for (auto& k : v->children()) if (const SkRect r = named(k.get(), what); !r.isEmpty()) return r;
  return SkRect::MakeEmpty();
}

// the user's own macro: several things in one slot, one undo step
void testSteps(Rig& R) {
  using picker::Slot;
  R.fresh();
  const SkPoint c = R.middle();
  auto undos = [&] { return R.S()->history().undoSteps().size(); };
  auto run = [&](const std::vector<Slot>& v) {
    R.give([&](picker::Sets& s) { s.all[0].slots[0] = {picker::stepsId(v), "My macro", "", ""}; });
    R.hold(c); R.up(R.slot(0)); R.settle(.3);
  };
  R.A->selectTrack(1);
  size_t u = undos();
  run({{"smart:mute", "", "", "this:t1"}, {"knob:hd:t2", "", "", "set:0.2500"}, {"smart:solo", "", "", "selected"}, {"tool:pencil", "", "", ""}});
  check(R.S()->tracks[0].mute && R.S()->tracks[1].solo && std::fabs(R.P().actions().ground().model->place("hd:t2") - 0.25) < 0.01 && R.A->tool == T::Pencil && !R.P().open(), "Steps: mute one, set a volume, solo another, take the Pencil");
  check(undos() == u + 1, "All of it is one undo step: " + std::to_string(undos() - u));
  R.A->undo(); R.settle(.1);
  check(!R.S()->tracks[0].mute && !R.S()->tracks[1].solo && std::fabs(R.S()->tracks[1].vol - 0.8) < 1e-6, "And undo takes all of it back");
  R.A->redo(); R.settle(.1);
  check(R.S()->tracks[0].mute && R.S()->tracks[1].solo, "Redo brings all of it again");
  R.A->undo();
  u = undos();
  run({{"smart:mute", "", "", "this:gone"}, {"later:thing", "", "", ""}, {"smart:mute", "", "", "this:t3"}});
  check(R.S()->tracks[2].mute && undos() == u + 1, "A step for a track that is gone is passed over, the others work");
  R.A->undo();
  const bool was = R.S()->loopOn;
  run({{"cmd:transport.loop", "", "", "on"}, {"cmd:transport.loop", "", "", "on"}});
  check(R.S()->loopOn, "On stays on, however often");
  run({{"cmd:transport.loop", "", "", "off"}});
  check(!R.S()->loopOn, "Off is off");
  if (was) R.A->toggleLoop();
  const int songs = R.A->songsOpened();
  run({{"cmd:app.settings", "", "", ""}, {"smart:mute", "", "", "this:t1"}});
  check(R.A->songsOpened() == songs && !R.S()->tracks[0].mute == R.app->ui().dialogOpen(), "A question on the screen stops the steps after it");
  for (ui::View* l : R.app->ui().layers()) R.app->ui().closeLayer(l);
  R.clean();

  // the marks light up one after the other, then it goes; what could not be done is named
  R.give([&](picker::Sets& s) { s.all[0].slots[0] = {picker::stepsId({{"smart:mute", "", "", "this:t1"}, {"later:thing", "", "", ""}, {"smart:mute", "", "", "this:t3"}}), "My macro", "", ""}; });
  R.hold(c); R.up(R.slot(0)); R.settle(.1);
  check(!R.P().open() && !R.app->ui().layers().empty() && R.S()->tracks[2].mute, "Done at once, while its marks still light up");
  R.shot("steps-run", SkRect::MakeXYWH(c.x() - 160, c.y() - 130, 320, 220));
  R.settle(1.2);
  check(R.app->ui().layers().empty(), "And then it is gone");
  R.clean();

  // made in edit mode
  R.fresh();
  R.give([](picker::Sets& s) { s.all[0].slots[0] = {"smart:mute", "", "", "selected"}; });
  picker::Editor* E = R.P().edit("tools", c, 0);
  R.settle();
  auto steps = [&] { return picker::stepsOf(R.P().sets().all[0].slots[0].id); };
  click(R, mid(E->buttonRect("steps")));
  check(steps().size() == 1 && steps()[0].id == "smart:mute" && steps()[0].how == "selected", "Steps: what the slot did is the first one");
  click(R, mid(E->chipRect("cmd:transport.play")));
  check(steps().size() == 2 && steps()[1].id == "cmd:transport.play", "A click in the tray adds a step");
  R.A->selectTrack(1);
  drag(R, mid(E->chipRect("turn:vol")), E->board().L.spots[0].c());
  check(steps().size() == 3 && steps()[2].how.rfind("set:", 0) == 0, "Dragged onto it: a step too, a dial to what it is now");
  click(R, mid(E->chipRect("smart:color")));
  check(steps().size() == 3, "What opens a list is no step");
  click(R, mid(E->buttonRect("map")));
  const SkPoint solo = mid(spotOf(R, "track:solo:@t3"));
  R.mv(solo); R.frame(); click(R, solo);
  check(steps().size() == 4 && steps()[3] == Slot{"smart:solo", "", "", "this:t3"} && !E->asking() && !R.S()->tracks[2].solo, "Map adds a step: that button of that track");
  R.shot("steps-edit");
  bool seen = true;
  const SkSize win = R.app->ui().size();
  for (const char* b : {"step.cut.0", "step.take.2", "step.way.3", "map", "name", "clear"}) {
    const SkRect r = E->buttonRect(b);
    seen &= !r.isEmpty() && r.left() >= 0 && r.top() >= 0 && r.right() <= win.width() && r.bottom() <= win.height() && !SkRect::Intersects(r, E->tray());
  }
  check(seen, "Its buttons are on the screen, beside the tray");
  drag(R, mid(E->stepRect(3)), mid(E->stepRect(2)) + SkPoint{0, -6});
  check(steps()[2].id == "smart:solo" && steps()[3].id == "turn:vol", "Its number dragged: another place");
  {
    const SkPoint a = mid(E->buttonRect("step.way.3"));
    const double v = std::atof(steps()[3].how.c_str() + 4);
    R.mv(a); R.dn(a, 0); R.mv(a + SkPoint{-10, 0}); R.frame(); R.mv(a + SkPoint{-44, 0}); R.frame(); R.shot("steps-value"); R.up(a + SkPoint{-44, 0}, 0); R.settle(.1);
    check(std::fabs(std::atof(steps()[3].how.c_str() + 4) - (v - 0.2)) < 0.01, "Its value dragged sideways: " + steps()[3].how);
    R.key(Key::Z, true, kPrimary); R.settle(.1);
    check(std::fabs(std::atof(steps()[3].how.c_str() + 4) - v) < 0.001, "One undo for all of that drag");
    R.key(Key::Z, true, kPrimary | kShift); R.settle(.1);
    click(R, mid(E->buttonRect("step.take.3")));
    check(std::fabs(std::atof(steps()[3].how.c_str() + 4) - v) < 0.001, "And the value the dial has now");
  }
  click(R, mid(E->buttonRect("step.way.0")));
  check(steps()[0].how == "here", "Its way: the next one: " + steps()[0].how);
  click(R, mid(E->buttonRect("step.way.3")));
  check(steps()[3].how == "reset", "A dial: to what it is now, or reset");
  click(R, mid(E->buttonRect("step.cut.1")));
  check(steps().size() == 3 && steps()[1].id == "smart:solo", "And one away");
  R.key(Key::Z, true, kPrimary); R.settle(.1);
  check(steps().size() == 4, "Undo brings it back");
  click(R, mid(E->buttonRect("name"))); R.settle(.3);
  for (char ch : std::string("Drop")) R.app->text({std::string(1, ch)});
  R.settle(.1); R.shot("steps-name");
  R.key(Key::Enter, true); R.settle(.3);
  check(R.P().editor() == E && R.P().sets().all[0].slots[0].label == "Drop", "Its name: " + R.P().sets().all[0].slots[0].label);
  for (int i = 0; i < 12; ++i) click(R, mid(E->chipRect("cmd:transport.stop")));
  check(steps().size() == 12, "12 steps and no more");
  const SkRect last = E->buttonRect("map"), cut = E->buttonRect("step.cut.11");
  check(E->buttonRect("step.cut.0").top() >= 0 && last.bottom() <= win.height() && !cut.isEmpty(), "Twelve of them are on the screen");
  click(R, mid(E->buttonRect("clear")));
  check(R.P().sets().all[0].slots[0].empty(), "The cross empties the slot");
  click(R, mid(E->chipRect("steps:")));
  check(R.P().sets().all[0].slots[0].id == "steps:" && !E->buttonRect("map").isEmpty(), "Steps from the tray: empty ones, with their card");
  // Watch me
  click(R, mid(E->buttonRect("watch"))); R.settle(.2);
  check(!R.P().editor() && R.P().watching(), "Watch me: edit mode goes, the app is there");
  if (picker::Watch* w = R.P().watching()) {
    click(R, mid(spotOf(R, "track:mute:@t1")));
    check(R.S()->tracks[0].mute && w->steps().size() == 1 && w->steps()[0] == Slot{"smart:mute", "", "", "this:t1"}, "Mute pressed: it is muted, and a step");
    R.app->frame().cmds.run("transport.loop"); R.settle(.1);
    check(w->steps().size() == 2 && w->steps()[1].id == "cmd:transport.loop" && w->steps()[1].how == (R.S()->loopOn ? "on" : "off"), "Loop: a step that puts it where it is now");
    R.A->noteKnob("t:t2:pan"); R.P().actions().ground().model->setParam("t:t2:pan", 0.3); R.P().actions().ground().model->gestureEnd("t:t2:pan");
    R.up({5, 5}, 0); R.settle(.2);
    check(w->steps().size() == 3 && w->steps()[2].id == "knob:t:t2:pan" && std::fabs(std::atof(w->steps()[2].how.c_str() + 4) - 0.3) < 0.02, "A dial: to where it was put");
    R.A->setTool(T::Pencil); R.up({5, 5}, 0); R.settle(.2);
    check(w->steps().size() == 4 && w->steps()[3].id == "tool:pencil", "A tool");
    R.shot("steps-watch");
    R.app->frame().cmds.run("edit.undo"); R.settle(.1);
    check(w->steps().size() == 3, "Undo takes the last one away");
    R.settle(6);  // the notice of the undo goes
    const int d = R.drawn;
    R.settle(1);
    check(R.drawn - d < 3, "It asks for no frames by itself: " + std::to_string(R.drawn - d));
    click(R, mid(w->stopRect())); R.settle(.3);
  }
  check(!R.P().watching() && R.P().editor() && steps().size() == 3 && R.P().editor()->chosen() == 0, "Stop: edit mode again, the steps are in the slot: " + std::to_string(steps().size()));
  E = R.P().editor();
  if (!E) return;
  R.give([](picker::Sets& s) { s.all[0].slots[0] = {"steps:", "", "", ""}; }); R.settle(.1);
  E->done(); R.settle();
  R.hold(c); R.up(R.slot(0)); R.settle();
  check(R.P().editor() && R.P().editor()->chosen() == 0, "Let go on empty steps: edit mode opens there");
  if (R.P().editor()) R.P().editor()->done();
  R.settle();
  R.give([](picker::Sets&) {});
  R.clean();
}

// Solo and the like of the track under the pointer, and the ring over a device
void testHere(Rig& R) {
  R.fresh();
  auto solos = [&] { std::string s; for (auto& t : R.S()->tracks) s += t.solo ? '1' : '0'; return s; };
  R.give([](picker::Sets& s) { s.all[0].slots = {{"smart:solo", "", "", "here"}, kPencil, {"smart:arm", "", "", "here"}}; });
  R.A->selectTrack(0);
  const SkRect tl = R.A->timeline()->winRect();
  SkRect row;
  SkPoint over{tl.centerX(), 0};
  for (float y = tl.top(); y < tl.bottom() && over.y() == 0; y += 4) if (R.A->trackUnder({tl.centerX(), y}, row) == 2) over.fY = y + 10;
  R.hold(over);
  check(R.P().layer() && R.P().layer()->board().faces[0].value == "Pad", "Over a track: Solo says which one");
  check(R.P().layer() && !R.P().layer()->overRect().isEmpty(), "And its name stands under the picker");
  R.shot("here");
  R.up(R.slot(0)); R.settle();
  check(solos() == "0010" && !R.P().open(), "Let go on it: that track is solo at once, " + solos());
  R.A->clearSolos();
  R.hold(over); R.mv(R.slot(0)); R.settle(.4);
  check(R.rows() == 4, "Rested on it: all tracks, as before");
  R.up(R.slot(0)); R.settle();
  check(solos() == "0010" && !R.P().open(), "And let go on the slot itself: still that track");
  R.A->clearSolos();
  R.hold(over); R.mv(R.slot(0)); R.settle(.4); R.mv(R.row(1)); R.up(R.row(1)); R.settle();
  check(solos() == "0100", "Let go on another track: that one");
  R.A->clearSolos();
  const SkPoint none{tl.centerX(), tl.top() - 20};
  R.hold(none);
  if (R.P().held()) { R.up(R.slot(0)); R.settle(.3); check(R.P().open() && R.rows() == 4 && solos() == "0000", "Over no track: the list"); }
  R.clean();
  R.give([](picker::Sets&) {});

  R.app->frame().cmds.run("view.mixer"); R.settle(.8);
  const SkRect m = R.A->mixer()->winRect();
  SkPoint strip{0, 0};
  for (float x = m.left(); x < m.right() && strip.x() == 0; x += 8) if (R.A->mixer()->trackUnder({x, m.centerY()}) == 1) strip = {x + 12, m.centerY()};
  R.hold(strip); R.up(R.slot(1)); R.settle();
  check(R.S()->tracks[1].mute && !R.P().open(), "Over a channel of the Mixer: Mute is that channel");
  R.shot("here-mixer");
  R.app->frame().cmds.run("view.mixer"); R.settle(.8);

  // a device
  R.A->selectTrack(1); R.settle(.3);
  if (!R.app->devicesDock()->shows()) { R.app->frame().cmds.run("view.devices"); R.settle(.8); }
  const auto panels = R.app->devicesDock()->chain()->panels();
  check(!panels.empty(), "The Pluck stands in the dock");
  if (panels.empty()) return;
  const SkRect p = panels[0]->winRect();
  const SkPoint on{p.centerX(), p.centerY()};
  R.hold(on);
  check(R.P().layer() && R.P().layer()->board().p.id == "device" && !R.P().layer()->board().faces[0].dim && R.P().layer()->board().faces[0].text.rfind("Dial", 0) != 0,
        "Over a device: a ring of its own dials, " + (R.P().layer() ? R.P().layer()->board().faces[0].text + " " + R.P().layer()->board().faces[0].value : ""));
  R.mv(R.slot(1)); R.settle(.4);
  R.shot("device");
  const std::string pid = R.P().actions().ground().model->devices(1)[1].params[1];
  const double was = R.A->knobNow(pid);
  const size_t u = R.S()->history().undoSteps().size();
  const SkPoint k = R.slot(1);
  const float by = was > 0.5 ? 40.f : -40.f;
  R.mv(k + SkPoint{0, by / 2}); R.mv(k + SkPoint{0, by}); R.settle(.3); R.shot("device-held"); R.up(k + SkPoint{0, by}); R.settle(.8);
  check(std::fabs(R.A->knobNow(pid) - was) > 0.05 && R.S()->history().undoSteps().size() == u + 1 && !R.P().open(), "Pulled up or down right there: " + pid + ", one undo step");
  R.give([](picker::Sets& s) { s.all[5].on = picker::Picker::noTrigger(); });
  R.hold(on);
  check(R.P().layer() && R.P().layer()->board().p.id == "tools", "Without it: the one for everywhere");
  R.clean();
  R.give([](picker::Sets&) {});
  R.clean();
}

void testPage(Rig& R) {
  R.fresh();
  R.give([](picker::Sets&) {});
  frame::pickerChosen().clear();
  R.app->frame().cmds.run("picker.page"); R.settle(.5);
  ui::View* L = pageOf(R);
  check(L != nullptr, "Tool Picker… opens its page");
  if (!L) return;
  auto P0 = [&](size_t i) { return R.P().sets().all[i]; };
  R.shot("page-first");
  for (const picker::ShapeInfo& s : picker::shapes()) if (frame::pickerChoiceRect(L, "shape", s.id).isEmpty()) check(false, std::string("no drawing for ") + s.name);
  const int n = (int)P0(0).slots.size();
  click(R, mid(frame::pickerChoiceRect(L, "shape", "circle")));
  check(P0(0).shape == Shape::Circle && (int)P0(0).slots.size() >= n, "Shape: a click on its drawing");
  click(R, mid(frame::pickerChoiceRect(L, "names", "icons")));
  check(P0(0).labels == picker::Labels::Icons, "Names");
  click(R, mid(frame::pickerChoiceRect(L, "look", "boxes")));
  check(P0(0).look == picker::Look::Boxes, "Look");
  click(R, mid(frame::pickerChoiceRect(L, "size", "1.23")));
  check(P0(0).size > 1.1f, "Size");
  // what is the same for all of them
  auto choose = [&](const char* of, const char* v) {
    ui::View* s = nullptr;
    std::function<void(ui::View*)> walk = [&](ui::View* k) { if (k->describe() == std::string("Drawings: ") + of) s = k; for (auto& q : k->children()) walk(q.get()); };
    walk(L);
    for (ui::View* q = s; q; q = q->parent())
      if (q->scrolls == 2 || q->scrolls == 3) {
        auto* roll = static_cast<ui::ScrollView*>(q);
        roll->scrollTo(std::max(0.f, roll->offset() + s->winRect().top() - q->winRect().top() - 60));
        break;
      }
    R.settle(.4);
    click(R, mid(frame::pickerChoiceRect(L, of, v)));
  };
  for (const auto& w : picker::kMotions) { choose("motion", w.id); if (R.P().sets().feel.motion != w.v) check(false, std::string("Opening: ") + w.name); }
  for (const auto& w : picker::kPointings) { choose("pointing", w.id); if (R.P().sets().feel.pointing != w.v) check(false, std::string("Pointing: ") + w.name); }
  for (const auto& w : picker::kMiddles) { choose("middle", w.id); if (R.P().sets().feel.middle != w.v) check(false, std::string("Middle: ") + w.name); }
  for (const auto& w : picker::kBys) { choose("by", w.id); if (R.P().sets().feel.by != w.v) check(false, std::string("Pick by: ") + w.name); }
  for (const auto& w : picker::kTracks) { choose("tracks", w.id); if (R.P().sets().feel.tracks != w.v) check(false, std::string("Track list: ") + w.name); }
  for (const auto& w : picker::kAsks) { choose("asks", w.id); if (R.P().sets().feel.asks != w.v) check(false, std::string("Map asks: ") + w.name); }
  for (const char* w : {"logic", "click", "bar"}) { choose("way", w); if (R.A->toolWay() != w) check(false, std::string("Tools in bar: ") + w); }
  check(true, "All pickers: every choice of the page is taken");
  R.A->setMoreTools({});
  { picker::Sets s = R.P().sets(); s.feel = {}; R.P().set(s); R.settle(.2); }
  choose("shape", "circle");
  click(R, mid(named(L, "Reset")));
  check(P0(0) == picker::defaults().all[0], "Reset: as it came");
  // its button
  auto field = [&] { return mid(named(L, "Button or key that opens it")); };
  R.mv(field()); R.dn(field(), 3); R.up(field(), 3); R.settle(.2);
  check(P0(0).on == ui::MouseTrigger{0, 3}, "Side button pressed on the field: it opens with it");
  click(R, field()); R.key(Key::J, true); R.key(Key::J, false); R.settle(.2);
  check(P0(0).on == ui::holdOf(Key::J), "A click, then a key: it opens while J is held: " + ui::triggerName(P0(0).on));
  click(R, field()); R.key(Key::Escape, true); R.settle(.2);
  check(pageOf(R) == L && P0(0).on == ui::holdOf(Key::J), "Escape there keeps it, and the page stays");
  click(R, field()); R.key(Key::Space, true); R.key(Key::Space, false); R.settle(.2);
  check(P0(0).on == ui::holdOf(Key::J), "Space keeps its own job");
  R.mv(field()); R.dn(field(), 1); R.up(field(), 1); R.settle(.2);
  check(P0(0).on == ui::holdOf(Key::J), "So does the plain right button");
  click(R, mid(named(L, "Off")));
  check(!P0(0).hasTrigger(), "Off: no button");
  // the button is another tool's
  R.app->frame().prefs.set("arrange.mouseTools", frame::Json("middle=mute")); R.settle(.2);
  check(named(L, "Use it here").isEmpty(), "No clash without a button");
  R.mv(field()); R.dn(field()); R.up(field()); R.settle(.2);
  check(P0(0).on == ui::MouseTrigger{0, kMid} && R.P().clash(P0(0)).find("Tool Bar") != std::string::npos, "The middle button is a tool's: " + R.P().clash(P0(0)));
  R.shot("page-clash");
  const SkRect use = named(L, "Use it here");
  check(!use.isEmpty(), "The page says so, with Use it here");
  click(R, mid(use));
  check(R.P().clash(P0(0)).empty() && R.app->frame().prefs.text("arrange.mouseTools").find("middle") == std::string::npos && named(L, "Use it here").isEmpty(), "Use it here: the button is the picker's now");
  R.app->frame().prefs.reset("arrange.mouseTools");
  // the wheel, another picker, its slots
  choose("wheel", "move");
  check(R.app->frame().prefs.text(picker::kWheel) == "move", "The wheel, dragged: it moves the view");
  R.settle(.2);
  choose("wheel", "picker");
  auto top = [&] {
    std::function<void(ui::View*)> walk = [&](ui::View* k) { if (k->scrolls == 2 || k->scrolls == 3) static_cast<ui::ScrollView*>(k)->scrollTo(0); for (auto& q : k->children()) walk(q.get()); };
    walk(L); R.settle(.4);
  };
  top();
  const size_t many = R.P().sets().all.size();
  click(R, mid(frame::pickerCardRect(L, ""))); R.key(Key::Down, true); R.key(Key::Enter, true); R.settle(.4);
  check(R.P().sets().all.size() == many + 1 && frame::pickerChosen() == R.P().sets().all.back().id, "+: another picker, and it is the chosen one");
  click(R, mid(named(L, "Remove")));
  check(R.P().sets().all.size() == many, "Remove");
  click(R, mid(frame::pickerCardRect(L, R.P().sets().all[1].id)));
  check(frame::pickerChosen() == R.P().sets().all[1].id, "A click on a picture chooses it");
  click(R, mid(named(L, "Edit slots"))); R.settle(.5);
  check(R.P().editor() && R.P().editor()->picker().id == R.P().sets().all[1].id && !pageOf(R), "Edit slots: the page goes, the picker stands in the arrangement");
  if (R.P().editor()) click(R, mid(R.P().editor()->buttonRect("done")));
  R.settle(.5);
  L = pageOf(R);
  check(L != nullptr, "Done: back on the page");
  if (L) R.app->ui().closeLayer(L);
  R.app->frame().prefs.reset(picker::kWheel);
  R.give([](picker::Sets&) {});
  R.settle(.3);
  R.clean();
}

// ============================================================================================ pictures

void pictures(Rig& R) {
  // a copy: what is changed here is saved by itself
  const std::string song = gOut + "/app/Fractals_remake.421";
  std::error_code ec;
  fs::copy_file(std::string(FN_SOURCE_DIR) + "/../../tools/test-songs/Fractals_remake.421", song, fs::copy_options::overwrite_existing, ec);
  check(R.app->openSong(song), "Fractals opens");
  R.settle(1);
  const SkPoint c = R.middle();
  const SkRect near_ = SkRect::MakeXYWH(c.x() - 330, c.y() - 230, 660, 460);
  for (const char* theme : {"dark", "light"}) {
    const std::vector<std::string> ids = ui::Theme::ids();
    std::string t = theme;
    if (std::find(ids.begin(), ids.end(), t) == ids.end()) for (const std::string& id : ids) if (ui::Theme::load(id).light) t = id;
    R.app->ui().setTheme(t);
    R.settle(.3);
    const std::string tag = t == "dark" ? "" : "-light";
    for (const picker::ShapeInfo& s : picker::shapes()) {
      R.give([&](picker::Sets& v) {
        picker::Picker& p = v.all[0];
        picker::setShape(p, s.shape);
        if (s.shape != Shape::Half && s.shape != Shape::Circle && s.shape != Shape::Fan) {
          p.slots = v.all[1].slots;
          for (const char* id : {"tool:pencil", "tool:scissors", "tool:glue", "turn:vol", "cmd:transport.play", "cmd:view.mixer", "smart:color"}) p.slots.push_back({id, "", "", ""});
          p.slots.resize((size_t)s.usual);
        }
      });
      R.hold(c);
      R.mv(R.slot(s.shape == Shape::Half || s.shape == Shape::Fan || s.shape == Shape::Circle ? 1 : 3)); R.settle(.4);
      R.shot(std::string("shape-") + s.id + tag, near_);
      R.clean();
    }
    R.give([](picker::Sets& v) { v.all[1].on = v.all[0].on; v.all[0].on = picker::Picker::noTrigger(); });
    R.hold(c); R.mv(R.slot(0)); R.settle(.5);
    R.mv(R.row(3)); R.settle(.3);
    R.shot("solo" + tag);
    R.up(R.row(3)); R.settle(.4);
    R.hold(c); R.up(R.slot(0)); R.settle(.4);
    R.dn(R.row(5), 0, kPrimary); R.mv(R.row(6), kPrimary); R.up(R.row(6), 0, kPrimary); R.settle(.3);
    R.shot("solo-on" + tag);
    R.A->clearSolos();
    R.clean();
    R.hold(c); R.mv(R.slot(5)); R.settle(.4); R.shot("part" + tag, near_); R.clean();
  }
  R.app->ui().setTheme("dark");
  // looks and labels
  for (const char* look : {"half", "circle", "grid", "column"})
    for (int k = 0; k < 2; ++k) {
      R.give([&](picker::Sets& v) {
        picker::Picker& p = v.all[0];
        for (const picker::ShapeInfo& s : picker::shapes()) if (std::string(look) == s.id) picker::setShape(p, s.shape);
        if (p.shape == Shape::Grid || p.shape == Shape::Column) p.slots = v.all[1].slots;
        p.labels = k ? picker::Labels::Icons : picker::Labels::Both;
        p.look = picker::Look::Boxes;
      });
      R.hold(c); R.mv(R.slot(1)); R.settle(.4);
      R.shot(std::string("boxes-") + look + (k ? "-icons" : ""), near_);
      R.clean();
    }
  R.give([](picker::Sets& v) { v.all[2].on = {0, 2}; v.all[0].on = picker::Picker::noTrigger(); v.all[2].slots[2] = kSolo; });
  R.hold(c); R.mv(R.slot(0)); R.settle(.4); R.shot("empty", near_); R.clean();
  R.give([](picker::Sets& v) { v.all[0].labels = picker::Labels::Text; });
  R.hold(c); R.mv(R.slot(1)); R.settle(.4); R.shot("text", near_); R.clean();
  // the edges
  R.give([](picker::Sets&) {});
  const SkRect tl = R.A->timeline()->winRect();
  int n = 0;
  for (const SkPoint& p : {SkPoint{tl.right() - 3, tl.top() + 40}, SkPoint{tl.right() - 3, tl.centerY()}, SkPoint{c.x(), tl.top() + 6}}) {
    R.hold(p); R.mv(R.slot(1)); R.settle(.4);
    R.shot("edge-" + std::to_string(++n), SkRect::MakeXYWH(p.x() - 400, p.y() - 250, 800, 500));
    R.clean();
  }
  // on its way in
  R.mv(c); R.frame(); R.dn(c); R.frame(); R.frame(); R.frame(); R.frame();
  R.shot("opening", near_);
  R.settle(.3); const SkPoint pick = R.slot(3); R.mv(pick); R.settle(.2); R.up(pick); R.frame(); R.frame(); R.frame();
  R.shot("picked", near_);
  R.clean();
  // changing it: edit mode, the cable, the question, the page
  for (const char* theme : {"dark", "light"}) {
    std::string t = theme;
    const std::vector<std::string> ids = ui::Theme::ids();
    if (std::find(ids.begin(), ids.end(), t) == ids.end()) for (const std::string& id : ids) if (ui::Theme::load(id).light) t = id;
    R.app->ui().setTheme(t);
    const std::string tag = t == "dark" ? "" : "-light";
    R.give([](picker::Sets& v) { v.all[0].slots.resize(7); v.all[0].slots[5] = kSolo; });
    R.settle(.3);
    picker::Editor* E = R.P().edit("tools", c);
    R.settle();
    auto slot = [&](int i) { return E->board().L.spots[(size_t)i].c(); };
    R.shot("edit" + tag);
    click(R, slot(5)); R.mv(slot(5) + SkPoint{0, 60}); R.settle(.2);
    R.shot("edit-slot" + tag);
    R.mv(mid(E->chipRect("cmd:transport.play"))); R.dn(mid(E->chipRect("cmd:transport.play")), 0); R.mv(slot(6) + SkPoint{20, 8}); R.settle(.2); R.mv(slot(6) + SkPoint{6, 4}); R.settle(.2);
    R.shot("edit-drag" + tag);
    R.up(slot(6), 0); R.settle(.2);
    click(R, slot(5)); click(R, mid(E->buttonRect("map")));
    const SkRect solo = spotOf(R, "track:solo:@" + R.S()->tracks[3].id);
    R.mv(mid(solo)); R.settle(.6);
    R.shot("cable" + tag);
    R.mv(barSpot(R, "transport.play")); R.settle(.4);
    R.shot("cable-play" + tag);
    R.mv(mid(solo)); click(R, mid(solo)); R.settle(.3);
    R.shot("question" + tag);
    click(R, mid(E->askRect(1)));
    click(R, slot(2)); click(R, mid(E->buttonRect("any"))); R.settle(.3);
    R.shot("any-command" + tag);
    R.key(Key::Escape, true); R.settle(.2);
    E->done(); R.settle();
    for (const char* shape : {"circle", "grid", "column", "rings"}) {
      R.give([&](picker::Sets& v) { for (const picker::ShapeInfo& s : picker::shapes()) if (std::string(shape) == s.id) picker::setShape(v.all[0], s.shape); v.all[0].slots[0] = kSolo; });
      E = R.P().edit("tools", c, 0); R.settle();
      if (E->buttonRect("mode").isEmpty()) check(false, "no mode button"); else click(R, mid(E->buttonRect("mode")));
      R.settle(.2);
      R.shot(std::string("edit-") + shape + tag);
      E->done(); R.settle();
    }
    R.give([](picker::Sets&) {});
    frame::pickerChosen().clear();
    R.app->frame().cmds.run("picker.page"); R.settle(.6);
    R.shot("page" + tag);
    if (ui::View* L = pageOf(R)) {
      click(R, mid(frame::pickerCardRect(L, R.P().sets().all[1].id))); R.settle(.3);
      R.shot("page-second" + tag);
      std::function<void(ui::View*)> down = [&](ui::View* k) { if (k->scrolls == 2 || k->scrolls == 3) static_cast<ui::ScrollView*>(k)->scrollTo(560); for (auto& q : k->children()) down(q.get()); };
      down(L); R.settle(.4);
      R.shot("page-all" + tag);
      R.app->ui().closeLayer(L);
    }
    R.settle(.3);
  }
  R.app->ui().setTheme("dark");
  R.give([](picker::Sets&) {});
  R.clean();
}
}  // namespace

int main(int argc, char** argv) {
  gOut = "picker-out";
  std::string only;  // --only pictures, --only own (steps, the track and the device under the pointer)
  for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--only") only = argv[i + 1];
  for (int i = 1; i < argc; ++i) if (std::string(argv[i]) == "--out" && i + 1 < argc) gOut = argv[++i];
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  fs::remove_all(gOut);
  fs::create_directories(gOut);
  gOut = fs::absolute(gOut).string();
  ease::holdClock = [] { return gClock; };
  picker::clock = [] { return gClock; };
  if (only.empty()) testGeometry();
  if (only.empty() || only == "own") testJson();
  {
    Rig R(gOut + "/app");
    if (only.empty()) {
      testGesture(R);
      testDelay(R);
      testNeverStuck(R);
      testLists(R);
      testNotes(R);
      testNeighbours(R);
      testFeel(R);
      testWays(R);
      testEdit(R);
      testMap(R);
      testSteps(R);
      testHere(R);
      testPage(R);
      testIdle(R);
    }
    if (only == "own") { testSteps(R); testHere(R); }
    else pictures(R);
    R.fresh();
    R.hold(R.middle());  // the app ends while it is in the hand
  }
  check(true, "The app ends with a picker in the hand");
  std::printf("%s\n", gFails ? "FAILED" : "PASS");
  return gFails ? 1 : 0;
}
