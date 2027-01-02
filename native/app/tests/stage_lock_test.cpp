// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the stage lock (song/stage_lock.h, docs/native-ui/stage-safety.md) in the whole app. A song plays in Live; every
// command there is runs once, every choice of the sound card's settings is pressed, and then random clicks and keys: nothing may
// stop the sound, leave Live or take the song away.
//   fortuan_native_stage_lock_test --out DIR [--off] [--clicks N] [--seed N]    (--off: counts what stops it without the lock)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <set>
#include <string>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "platform/fontmgr.h"
#include "song/live_play.h"
#include "song/song.h"

namespace fs = std::filesystem;
using namespace fn;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  std::fflush(stdout);
  if (!ok) ++gFails;
}
struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  int quits = 0;
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void saveFileDialog(const std::string& s, std::function<void(std::string)> done) override { done(dir + "/" + fs::path(s).filename().string()); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override { ++quits; }
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

struct Stage {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  double now = 0;
  const int W = 1400, H = 900;
  const song::Song* song = nullptr;
  song::StageLock::Clock::time_point clock{};

  Stage(const std::string& dir, bool lock) {
    host.dir = dir;
    fs::create_directories(dir);
    app = std::make_unique<AppCore>(host, 0, false);
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
    app->frame().prefs.set("project.askSave", frame::Json(false));
    settle(0.2);
    app->newSong("");
    app->showArrangement(true);
    settle(0.3);
    auto* S = app->arrangement()->song();
    for (int k = 0; k < 4; ++k) S->addSection(std::string(1, (char)('A' + k)), k * 16, 16);
    app->arrangement()->edited(true);
    settle(0.2);
    app->frame().prefs.set("live.readyCheck", frame::Json(false));
    app->frame().prefs.set("live.lock", frame::Json(lock));
    app->arrangement()->lock->now = [this] { return clock += std::chrono::seconds(10); };  // no second press comes in time
  }
  ui::ArrangeScreen* arr() { return app->arrangement(); }
  void frame() {
    now += 1 / 60.0;
    if (!app->needsFrame(now)) return;
    app->draw(surf->getCanvas(), W, H, 1, now);
    app->frameDone({2.0, -1, 1000 / 60.0});
  }
  void settle(double s) { for (double t = 0; t < s; t += 1 / 60.0) frame(); }
  bool on() { return arr() && arr()->song() == song && arr()->playing() && arr()->livePlay().on() && !app->frame().down() && !host.quits; }
  // Live on and the song playing, as at the start of a set
  bool go() {
    auto* A = arr();
    if (!A || !A->song() || app->frame().down()) return false;
    if (A->hidden()) app->showArrangement(true);
    if (!A->livePlay().on()) A->livePlay().setOn(true, 0);
    if (!A->playing()) A->play(0);
    settle(0.1);
    song = A->song();
    return on();
  }
  void tidy() {  // every window away
    for (int i = 0; i < 8 && app->ui().layers().size() > 1; ++i) app->ui().closeLayer(app->ui().layers().back());
    app->ui().closeLayersAbove(nullptr);
  }
};
}  // namespace

int main(int argc, char** argv) {
  std::string out = "stage-lock-out";
  bool lock = true;
  std::string only;
  int clicks = 1200;
  unsigned seed = 1;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--off") lock = false;
    else if (a == "--out" && i + 1 < argc) out = argv[++i];
    else if (a == "--only" && i + 1 < argc) only = argv[++i];  // these commands alone, with a comma between them
    else if (a == "--clicks" && i + 1 < argc) clicks = std::atoi(argv[++i]);
    else if (a == "--seed" && i + 1 < argc) seed = (unsigned)std::atoi(argv[++i]);
  }
  std::error_code ec;
  fs::remove_all(out, ec);
  int made = 0;
  auto fresh = [&] { return std::make_unique<Stage>(out + "/state" + std::to_string(made++), lock); };
  auto s = fresh();
  check(s->go(), "a song plays in Live");

  // ---- one press of each
  std::vector<std::string> ids;
  for (auto& c : s->app->frame().cmds.all()) if (only.empty() || ("," + only + ",").find("," + c.id + ",") != std::string::npos) ids.push_back(c.id);
  std::vector<std::string> stopped;
  for (const std::string& id : ids) {
    if (!s->on()) { s->host.quits = 0; if (!s->go()) { s = fresh(); s->go(); } }
    s->app->frame().cmds.run(id);
    s->settle(0.07);
    if (!s->on()) { stopped.push_back(id); std::printf("     stops it: %s\n", id.c_str()); std::fflush(stdout); }
    s->tidy();
    if (s->arr()->hidden()) s->app->showArrangement(true);
  }
  std::printf("%zu of %zu commands stop the sound, leave Live or take the song away\n", stopped.size(), ids.size());
  if (!lock) return 0;
  check(stopped.empty() && ids.size() > 800, "no command stops the sound with one press");

  // ---- what wants a second press, and what does not
  s = fresh();
  s->go();
  auto* A = s->arr();
  int kept = A->lock->kept;
  song::StageLock::Clock::time_point t{};
  A->lock->now = [&t] { return t; };
  s->app->key({true, false, Key::Space, 0});
  check(s->on() && A->lock->kept == kept + 1, "Space once: it plays on and says so");
  t += std::chrono::seconds(4);
  s->app->key({true, false, Key::Space, 0});
  check(s->on(), "again four seconds later: still one press");
  t += std::chrono::seconds(1);
  s->app->key({true, false, Key::Space, 0});
  check(!A->playing(), "twice: it stops");
  check(s->go(), "it plays again");
  s->app->frame().cmds.run("live.on");
  check(s->on(), "Live once: it stays on");
  s->app->frame().cmds.run("live.on");
  check(!A->livePlay().on(), "twice: Live ends");
  kept = A->lock->kept;
  s->app->frame().cmds.run("transport.stop");
  check(!A->playing() && A->lock->kept == kept, "Live off: Stop stops at once");
  s->go();
  A->stop();
  check(!A->playing(), "what the app does by itself is never held");

  // ---- the sound card's settings: a press waits, the app itself does not
  s = fresh();
  s->go();
  auto& P = s->app->frame().prefs;
  int reached = 0;
  const int w = P.observe([&](const std::string& id) { reached += id.empty(); });
  frame::CommandDef d;
  d.id = "test.buffer";
  d.run = [&P] { P.set("audio.buffer", frame::Json("512")); };
  s->app->frame().cmds.add(std::move(d));
  s->app->frame().cmds.run("test.buffer");
  check(P.text("audio.buffer") == "auto" && reached > 0, "the sound card stays as it is, and the row shows it");
  P.set("audio.output", frame::Json("another"));
  check(P.text("audio.output") == "another", "the app may still change the card after a fault");
  P.unobserve(w);
  check(!s->app->closeAsked() && s->on(), "Quit waits");
  check(s->app->closeAsked(true), "the computer shutting down does not wait");

  // ---- a hand on everything
  s = fresh();
  s->go();
  std::mt19937 r(seed);
  const Key keys[] = {Key::Space, Key::Escape, Key::Enter, Key::Num1, Key::Num2, Key::L, Key::S, Key::M, Key::R, Key::Home, Key::Delete, Key::Z, Key::N, Key::O, Key::Q, Key::W, Key::T};
  int broke = 0;
  for (int i = 0; i < clicks; ++i) {
    const float x = (float)(r() % (unsigned)s->W), y = (float)(r() % (unsigned)s->H);
    const int button = r() % 6 == 0, n = r() % 8 == 0 ? 2 : 1;
    if (r() % 4) {
      s->app->pointer({PointerEvent::Move, x, y, 0, 1, 0});
      for (int k = 1; k <= n; ++k) { s->app->pointer({PointerEvent::Down, x, y, button, k, 0}); s->app->pointer({PointerEvent::Up, x, y, button, k, 0}); }
    } else {
      const Key k = keys[r() % std::size(keys)];
      const uint32_t m = r() % 3 == 0 ? (uint32_t)kPrimary : 0;
      s->app->key({true, false, k, m});
      s->app->key({false, false, k, m});
    }
    s->settle(0.04);
    if (!s->on()) { ++broke; std::printf("     stopped at step %d\n", i); s->host.quits = 0; if (!s->go()) { s = fresh(); s->go(); } }
  }
  check(!broke, std::to_string(clicks) + " random clicks and keys: nothing stops it (" + std::to_string(s->arr()->lock->kept) + " held)");
  std::printf("stage lock: %d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
