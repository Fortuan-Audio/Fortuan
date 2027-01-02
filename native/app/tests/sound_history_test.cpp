// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Sound history (rest/sound_history.h) in the whole app with the real 421Thalamus. 64 versions of a song with
// a planted change each time; it has to name the version and the track, in few renders, and never a change nobody hears.
//   fortuan_native_sound_history_test --out DIR     (exit 0 = every check passed)
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "platform/fontmgr.h"
#include "rest/sound_history.h"
#include "song/engine.h"
#include "song/song.h"

using namespace fn;
namespace fs = std::filesystem;

namespace {
int gChecks = 0, gFails = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  if (!ok) ++gFails;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  std::fflush(stdout);
}
struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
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
  sk_sp<SkSurface> surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1600, 1000, SkColorSpace::MakeSRGB()));
  const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
  float top = 0;
  explicit Rig(const std::string& dir) {
    fs::create_directories(dir);
    host.dir = dir;
    app = std::make_unique<AppCore>(host, 50, false);
    app->showArrangement(true);
  }
  ~Rig() { app->frame().shutdown(); }
  double now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }
  bool until(double most, const std::function<bool()>& f) {  // the app's loop in real time
    top = 0;
    for (const double end = now() + most; now() < end;) {
      app->engineReady();
      app->timeUp();
      if (app->needsFrame(now())) { app->draw(surf->getCanvas(), 1600, 1000, 1, now()); app->frameDone({2, -1, 16}); }
      for (auto& v : app->arrangement()->meters()) top = std::max(top, std::max(v.l, v.r));
      if (f && f()) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(6));
    }
    return !f;
  }
  bool says(ui::View* v, const std::string& t) {
    if (v->hidden()) return false;
    if (v->describe().find(t) != std::string::npos) return true;
    for (auto& k : v->children()) if (says(k.get(), t)) return true;
    return false;
  }
  bool said(const std::string& t) { for (ui::View* l : app->ui().layers()) if (says(l, t)) return true; return says(app->ui().root(), t); }
};
}  // namespace



int main(int argc, char** argv) {
  std::string out = "sound-history-out";
  for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--out") out = argv[++i];
  fs::remove_all(out);
  fs::create_directories(out);
  out = fs::absolute(out).string();
  using rest::SoundHistory;
  using rest::soundhist::Search;
  {
    int worst = 0;
    bool right = true;
    for (int n = 2; n <= 130; ++n)
      for (int k = 1; k <= n; ++k) {  // versions 0 .. k - 1 sound the same
        Search s(n);
        int asked = 0;
        for (int i; (i = s.next()) >= 0; ++asked) s.tell(i, i < k);
        right &= s.lo == k - 1 && s.hi == k;
        if (n <= 64) worst = std::max(worst, asked);
      }
    check(right && worst <= 7, "the halving: always the right one, 64 versions in " + std::to_string(worst) + " questions at most");
  }
  song::useThalamus(argv[0]);
  SoundHistory::quietSec = .2;
  // three tracks; everything a version differs in is set here
  struct Is { double bass = 1, lead = 1, leadPan = 0, late = 1; int note = 57; double cut = 1; bool pad = true; };
  auto song = [](const Is& s) {
    auto notes = [](int p, int from, int to, double off) {
      std::string n;
      for (int b = from; b < to; ++b) n += std::string(n.empty() ? "" : ",") + "{\"p\":" + std::to_string(p + b % 4) + ",\"s\":" + std::to_string(b + off) + ",\"l\":0.8,\"v\":0.6}";
      return n;
    };
    auto track = [](const std::string& id, const std::string& name, double vol, double pan, const std::string& n) {
      return "{\"id\":\"" + id + "\",\"name\":\"" + name + "\",\"kind\":\"inst\",\"vol\":" + std::to_string(vol) + ",\"pan\":" + std::to_string(pan) + ",\"fx\":[],\"inst\":{\"preset\":\"keys\"},\"clips\":[{\"id\":\"c" + id +
             "\",\"name\":\"C\",\"start\":0,\"len\":128,\"off\":0,\"notes\":[" + n + "]}]}";
    };
    fm::Value v;
    std::string e;
    fm::json::read("{\"bpm\":120,\"tracks\":[" + track("t1", "Bass", s.bass * .5, 0, notes(36, 0, 128, 0)) + "," + track("t2", "Lead", s.lead * .5, s.leadPan, notes(s.note, 0, 64, 0) + "," + notes((int)(s.late * 60), 64, 128, 0)) +
                   (s.pad ? "," + track("t3", "Pad", .5, 0, notes(50, 0, 128, .5)) : "") + "]}", v, e);
    return v;
  };
  const std::string file = out + "/song.421";
  std::string er;
  {
    song::Song s;
    s.openValue(song({}), "History");
    check(s.save(file, er), "a song " + er);
  }
  Rig r(out + "/state");
  check(r.app->openSong(file), "it opens");
  SoundHistory* H = r.app->soundHistory();
  SoundHistory::Told got;
  // line[k] = version 64 - k; `of(version)` = how it is
  auto ask = [&](std::function<Is(int)> of, int n = 64) {
    got = {};
    std::vector<SoundHistory::Version> line;
    for (int k = n; k >= 1; --k) line.push_back({k, [=](fm::Value& v) { v = song(of(k)); return true; }});
    const int before = H->renders();
    const double t0 = r.now();
    H->find(std::move(line), [&](const SoundHistory::Told& t) { got = t; });
    const bool ok = r.until(120, [&] { return got.done; });
    std::printf("     %s | version %d, %d renders, %.1f s\n", got.text.c_str(), got.id, H->renders() - before, r.now() - t0);
    return ok ? H->renders() - before : 999;
  };
  auto has = [&](const char* t) { return got.text.find(t) != std::string::npos; };
  int n = ask([](int v) { Is s; if (v >= 46) s.bass = .5; s.lead = 1; return s; });
  check(got.id == 46 && has("Bass") && has("6.0 dB quieter") && n <= 8, "the bass went down in version 46");
  // edits all the time, each too small to hear or in other bars: only the real one counts
  n = ask([](int v) { Is s; s.lead = 1 + .0004 * v; s.late = 1 + .05 * (v % 7); if (v >= 23) s.leadPan = .6; return s; });
  check(got.id == 23 && has("Lead") && has("right") && n <= 9, "the lead went right in version 23, among 63 edits nobody hears in these bars");
  n = ask([](int v) { Is s; if (v >= 9) s.note = 64; return s; });
  check(got.id == 9 && has("Lead"), "the lead plays other notes since version 9");
  n = ask([](int v) { Is s; s.pad = v >= 60; return s; });
  check(got.id == 60 && has("Pad: added"), "the pad came in version 60");
  n = ask([](int v) { Is s; s.late = v % 2 ? 1 : 1.1; return s; });
  check(got.id == 0 && has("same in all") && n == 0, "changes in other bars only: the same in all, nothing rendered");
  n = ask([](int v) { Is s; if (v >= 46) s.bass = .5; return s; });
  check(got.id == 46 && n == 0, "asked again: known already");
  // it was changed and changed back: the newest place where it began
  n = ask([](int v) { Is s; if (v >= 20 && v < 40) s.bass = .25; if (v < 5) s.bass = .7; return s; });
  check(got.id == 5 || got.id == 40, "changed and changed back: a place where it really began");
  // Play goes first
  ui::ArrangeScreen* A = r.app->arrangement();
  A->togglePlay();
  r.until(.5, {});
  got = {};
  std::vector<SoundHistory::Version> line;
  for (int k = 9; k >= 1; --k) line.push_back({k, [=](fm::Value& v) { Is s; if (k >= 4) s.bass = .33; v = song(s); return true; }});
  const int before = H->renders();
  H->find(line, [&](const SoundHistory::Told& t) { got = t; });
  r.until(1.5, {});
  check(!got.done && H->renders() == before, "while it plays it waits: " + got.text);
  A->togglePlay();
  check(r.until(60, [&] { return got.done; }) && got.id == 4, "and carries on after Stop: " + got.text);
  H->find(line, [&](const SoundHistory::Told& t) { got = t; });
  H->stop();
  check(!H->busy(), "it can be stopped");

  // the window: versions of the song itself
  song::Song* S = A->song();
  for (double v : {.5, .45, .2, .21}) {
    S->setTrackNum(0, "vol", v);
    A->edited(true);
    r.app->frame().keepVersion();
  }
  r.app->frame().commands.run("project.timeMachine");
  r.until(.5, {});
  std::function<ui::View*(ui::View*, const std::string&)> seek = [&](ui::View* v, const std::string& t) -> ui::View* {
    if (v->hidden()) return nullptr;
    if (v->describe().find(t) != std::string::npos && v->children().empty()) return v;
    for (auto& k : v->children()) if (auto* f = seek(k.get(), t)) return f;
    return nullptr;
  };
  auto click = [&](const std::string& t) {
    for (ui::View* l : r.app->ui().layers())
      if (ui::View* b = seek(l, t)) {
        const SkRect w = b->winRect();
        for (auto k : {PointerEvent::Move, PointerEvent::Down, PointerEvent::Up}) {
          PointerEvent e;
          e.kind = k;
          e.x = w.centerX();
          e.y = w.centerY();
          e.button = 0;
          e.clicks = 1;
          r.app->pointer(e);
        }
        return true;
      }
    return false;
  };
  auto shot = [&](const char* name) {
    r.app->draw(r.surf->getCanvas(), 1600, 1000, 1, r.now(), true);
    SkPixmap pm;
    SkFILEWStream f((out + "/" + name + ".png").c_str());
    if (r.surf->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {});
  };
  check(click("Find where sound changed"), "the button is there");
  check(r.until(60, [&] { return r.said("began to sound like this here"); }), "the window says where");
  check(r.said("Bass: ") && r.said("dB quieter"), "and what");
  r.until(.3, {});
  shot("found");
  check(click("Look further back"), "and looks further back");
  check(r.until(60, [&] { return r.said("Find where sound changed") || r.said("Look further back"); }), "to the one before");
  r.until(.3, {});
  shot("further");
  std::printf("\n%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
