// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: no button off the screen (Ilja, 31 Dec 2026: Next was below the window and setup could not be finished).
// Every command is run in a large, a small and a tiny window, the setup is walked through with every "More", and after each
// Window::outOfReach() has to be empty: every button of every open window is seen whole or can be scrolled to.
//   fortuan_native_reach_test --out DIR [--only WIDTH]      (exit 0 = nothing is out of reach)
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "arrange/arrange.h"
#include "rest/rest_util.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "frame/settings.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "lessons/adaptive.h"
#include "platform/fontmgr.h"
#include "setup/example.h"
#include "setup/setup.h"

namespace fs = std::filesystem;
using namespace fn;
using setup::Setup;

namespace {
int gFails = 0;
std::set<std::string> gSeen;  // a button is named once, however often it is found
void check(bool ok, const std::string& what) {
  if (!ok) ++gFails;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
}

struct TestHost : Host {
  std::string clip, dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string& s) override { clip = s; }
  std::string clipboardText() override { return clip; }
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
  int W, H;
  Rig(const std::string& dir, int w, int h) : W(w), H(h) {
    host.dir = dir;
    fs::remove_all(dir);
    fs::create_directories(dir);
    app = std::make_unique<AppCore>(host, 50, false);
    app->frame().prefs.set("general.splash", frame::Json(false));
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
    app->showArrangement(true);
    app->newSong("");
    settle(.5);
  }
  ~Rig() { app->frame().shutdown(); }
  ui::Window& win() { return app->ui(); }
  void settle(double s) {
    for (double t = 0; t < s; t += 1 / 30.0) {
      now += 1 / 30.0;
      if (app->needsFrame(now)) app->draw(surf->getCanvas(), W, H, 1, now);
    }
  }
  void closeAll() {
    for (int i = 0; i < 4 && setup::current(); ++i) { setup::current()->act(Setup::Close); settle(.3); }
    for (ui::View* v : win().layers()) if (ui::View::alive(v)) win().closeLayer(v);
    win().places.clear();
    win().hangs.clear();
    settle(.1);
  }
  void look(const std::string& when) {
    for (const std::string& s : win().outOfReach())
      if (gSeen.insert(s.substr(0, s.find(" at "))).second) check(false, std::to_string(W) + "x" + std::to_string(H) + ", " + when + ": " + s);
  }
  static void find(ui::View* v, const std::string& what, std::vector<ui::View*>& out) {
    if (v->hidden()) return;
    if (v->describe() == what) out.push_back(v);
    for (auto& k : v->children()) find(k.get(), what, out);
  }
  std::vector<ui::View*> inWindows(const std::string& what) {
    std::vector<ui::View*> out;
    for (ui::View* v : win().layers()) find(v, what, out);
    return out;
  }
  // what the windows show now, and every other tab of them
  void lookThrough(const std::string& when) {
    look(when);
    for (ui::View* v : inWindows("tabs")) {
      auto* t = static_cast<ui::Tabs*>(v);
      for (int i = 0; i < t->count(); ++i) {
        if (!ui::View::alive(t)) return;
        t->select(i);
        settle(.3);
        look(when + ", tab " + std::to_string(i + 1));
      }
    }
  }
};

void walkSetup(Rig& r, bool first) {
  Setup* s = setup::openSetup(*r.app, first);
  r.settle(.8);
  for (int step = first ? 0 : Setup::kAgain; step <= Setup::kLast && setup::current() == s; ++step) {
    s->go(step);
    r.settle(.8);
    const std::string when = std::string(first ? "first start" : "Set up again") + ", step " + std::to_string(step);
    r.look(when);
    if (step >= 0 && step < Setup::kLast && !setup::moreOf(*r.app, s->now()).empty()) {
      s->act(Setup::More);
      r.settle(.8);
      r.look(when + " with More");
    }
  }
  r.closeAll();
}

// devices arrive or a list grows while the setup stands still (what left Ilja without Next): the foot stays
void grows(Rig& r) {
  Setup* s = setup::openSetup(*r.app, false);
  s->go(0);
  r.settle(1.5);
  const auto scrolls = r.inWindows("scroll");
  check(!scrolls.empty(), "the setup's questions scroll");
  if (!scrolls.empty()) static_cast<ui::ScrollView*>(scrolls.front())->content()->add<ui::View>()->height(900);
  r.settle(.3);
  r.look("setup that grew by itself");
  r.closeAll();
}

void settingsPages(Rig& r) {
  const auto& all = frame::settingsSchema();
  for (size_t i = 0; i < all.size(); ++i)
    for (int sub = 0; sub < 8; ++sub) {
      r.app->frame().prefs.set("settings.page." + std::to_string(i), frame::Json((double)sub));
      frame::openSettings(r.win(), r.app->frame().prefs, {}, all[i].id);
      r.settle(.3);
      r.lookThrough("Settings, " + all[i].id + " page " + std::to_string(sub + 1));
      r.closeAll();
    }
}

// a window of its own with a button at its foot: the software keeps the button on the screen, only the user's drag does not
void moved(Rig& r) {
  auto v = std::make_unique<ui::View>();
  v->winId = "reach-test";
  v->width(240);
  ui::View* body = v->add<ui::View>();
  body->height(120);
  v->add<ui::Button>("Next");
  ui::View* p = r.win().openLayer(std::move(v), {100, 100}, false, false);
  r.win().placeLayer(p, {100, (float)r.H - p->winRect().height() - 10}, true);  // parked at the foot of the screen
  r.settle(.3);
  body->height(300);  // "More"
  r.settle(.3);
  check(r.win().outOfReach().empty(), std::to_string(r.W) + "x" + std::to_string(r.H) + ": a moved window that grows moves up, its button stays");
  r.closeAll();
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "reach-out";
  int only = 0;  // one window width alone, while a fault is being looked for
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::string(argv[i]) == "--out") out = argv[i + 1];
    if (std::string(argv[i]) == "--only") only = std::atoi(argv[i + 1]);
  }
  fs::create_directories(out);
  setvbuf(stdout, nullptr, _IOLBF, 0);
  for (const auto& [w, h] : {std::pair{1440, 900}, std::pair{1000, 640}, std::pair{800, 520}}) {
    if (only && w != only) continue;
    Rig r(out + "/state", w, h);
    std::printf("---- %dx%d\n", w, h);
    moved(r);
    lessons::LearningData training(out + "/state/export");
    check(training.setEnabled(true), "enable recording for export layout");
    lessons::openTrainingExport(*r.app, training);
    r.settle(.3);
    check(!r.inWindows("Allow export").empty(), "training confirmation opened");
    r.look("tutorial training consent");
    r.closeAll();
    walkSetup(r, false);
    walkSetup(r, true);
    grows(r);
    r.app->showArrangement(true);
    r.app->newSong("");
    rest::openBlind(*r.app, -1, "", "Compressor", 3);  // opens only after a measurement, so no command shows it
    r.settle(.3);
    r.look("Blind test");
    r.closeAll();
    settingsPages(r);
    std::vector<std::string> ids;
    for (const auto& c : r.app->frame().cmds.all())
      if (c.id.find("enchmark") == std::string::npos) ids.push_back(c.id);  // it runs and saves the song in the repository
    for (const std::string& id : ids) {
      if (std::getenv("REACH_TRACE")) std::printf(".. %s\n", id.c_str());
      r.app->frame().cmds.run(id);
      r.settle(.3);
      r.lookThrough("command " + id);
      if (!r.win().layers().empty()) r.closeAll();
    }
    std::printf("%dx%d: %zu commands\n", w, h, ids.size());
    // once more over a song with something in it: the windows that are about a track, a clip or its notes
    for (const std::string& id : ids) {
      if (id.rfind("track.", 0) && id.rfind("clip.", 0) && id.rfind("notes.", 0) && id.rfind("piano", 0) && id.rfind("edit.", 0) && id.rfind("view.", 0) && id.rfind("device", 0)) continue;
      r.app->openExample(setup::exampleSong());
      r.app->arrangement()->selectTrack(0);
      r.app->arrangement()->openPianoRoll(setup::kExampleClip);
      r.settle(.2);
      if (std::getenv("REACH_TRACE")) std::printf(".. song %s\n", id.c_str());
      r.app->frame().cmds.run(id);
      r.settle(.3);
      r.lookThrough("with a clip open, command " + id);
      if (!r.win().layers().empty()) r.closeAll();
    }
  }
  std::printf("%d failed\n", gFails);
  return gFails ? 1 : 0;
}
