// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the recordings of plug-in tracks in the whole app with the real 421Thalamus (docs/native-ui/plugins.md, "Recordings
// that stand in"): one is made while nothing plays, goes into the saved song without an edit, and plays where the plug-in is not.
//   fortuan_native_standby_test --out DIR --plugins FOLDER     (FOLDER: al-strict-synth; exit 0 = every check passed)
//   fortuan_native_standby_test --out DIR --again              (then, another start of the app: the plug-in is gone)
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "json.h"
#include "platform/fontmgr.h"
#include "plugins/plugins.h"
#include "rest/standby.h"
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
  sk_sp<SkSurface> surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1280, 820, SkColorSpace::MakeSRGB()));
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
      if (app->needsFrame(now())) { app->draw(surf->getCanvas(), 1280, 820, 1, now()); app->frameDone({2, -1, 16}); }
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
  {
    int code = 0;
    if (song::pluginScannerChild(argc, argv, code)) return code;
  }
  std::string out = "standby-out", plugs;
  for (int i = 1; i + 1 < argc; ++i) { if (std::string(argv[i]) == "--out") out = argv[++i]; else if (std::string(argv[i]) == "--plugins") plugs = argv[++i]; }
  fs::create_directories(out);
  out = fs::absolute(out).string();
  song::useThalamus(argv[0]);
  rest::Standby::quietSec = 0.3;
  const std::string file = out + "/song.421";
  if (!plugs.empty()) {
    for (const char* d : {"/a", "/b", "/plugs"}) fs::remove_all(out + d);
    fs::create_directories(out + "/plugs");
    fs::copy(plugs + "/al-strict-synth.vst3", out + "/plugs/al-strict-synth.vst3", fs::copy_options::recursive);
    plugs = out + "/plugs";
    Rig r(out + "/a");
    bool done = false;
    std::string err = "?";
    r.app->plugins().scan([&](const std::string& e) { err = e; done = true; }, {plugs});
    r.until(60, [&] { return done; });
    const plug::Found* f = nullptr;
    for (auto& p : r.app->plugins().list().plugins) if (p.inst && p.path.compare(0, plugs.size(), plugs) == 0) f = &p;
    check(f, "an instrument is found " + err);
    if (!f) return 1;
    std::string notes;
    for (int i = 0; i < 16; ++i) notes += std::string(i ? "," : "") + "{\"p\":57,\"s\":" + std::to_string(i) + ",\"l\":0.9,\"v\":0.9}";
    fm::Value v;
    std::string er;
    fm::json::read("{\"bpm\":120,\"tracks\":[{\"id\":\"t1\",\"name\":\"Lead\",\"kind\":\"inst\",\"vol\":0.8,\"pan\":0,\"fx\":[],\"inst\":{\"preset\":\"vst3\",\"vst3\":{\"path\":\"" + f->path + "\",\"uid\":\"" + f->uid + "\",\"name\":\"" + f->name +
                       "\",\"key\":\"k1\"}},\"clips\":[{\"id\":\"c\",\"name\":\"C\",\"start\":0,\"len\":16,\"off\":0,\"notes\":[" + notes + "]}]}]}", v, er);
    song::Song s;
    s.openValue(v, "Standby");
    check(s.save(file, er), "the song is saved " + er);
    check(r.app->openSong(file), "and opened");
    song::Song* S = r.app->arrangement()->song();
    r.app->arrangement()->engine().setPluginsApart(true);
    check(r.until(20, [&] { return r.app->standby()->made() == 1 && !r.app->standby()->busy(); }), "its track is recorded while nothing plays");
    r.until(1, nullptr);
    check(S->standbyHas("t1") && !S->dirty(), "the song holds the recording, and that is no edit");
    r.until(1, nullptr);
    check(r.app->standby()->made() == 1, "it is not made again");
    std::printf("the song's file: %d bytes\n", (int)fs::file_size(file));
    r.app->arrangement()->play(0);
    r.until(1.5, nullptr);
    check(r.top > 0.01f, "the plug-in itself plays (" + std::to_string(r.top) + ")");
    r.app->arrangement()->togglePlay();
    {  // the rehearsal: as the other computer will play it
      const std::string was = fm::json::toText(S->value());
      auto loaded = [&] { r.until(.3, nullptr); return r.until(10, [&] { return !r.app->arrangement()->engine().loading(); }); };
      auto loud = [&] { r.app->arrangement()->play(0); r.until(.4, nullptr); r.until(1, nullptr); const float t = r.top; r.app->arrangement()->togglePlay(); r.until(.3, nullptr); return t; };
      auto keep = std::make_shared<int>(0);
      S->bare = keep;
      S->readStandby();
      r.app->arrangement()->sendAgain();
      loaded();
      const float rec = loud();
      check(rec > 0.01f, "without the plug-in its recording plays (" + std::to_string(rec) + ")");
      const fm::Value held = S->viewValue("standby");
      S->setViewValue("standby", fm::emptyObj(), false);
      r.app->arrangement()->sendAgain();
      loaded();
      const float none = loud();
      check(none < 0.0005f, "without a recording it is silent (" + std::to_string(none) + ")");
      S->setViewValue("standby", held, false);
      keep.reset();
      r.app->arrangement()->sendAgain();
      loaded();
      const float back = loud();
      check(std::fabs(back - rec) < rec * .5f + .02f && back > 0.01f && fm::json::toText(S->value()) == was, "after it the plug-in plays again, and the song is as it was (" + std::to_string(back) + ")");
    }
    S->setTrackValue(0, "vol", 0.5, false);
    r.app->arrangement()->edited(true);
    r.app->standby()->look();
    r.until(3, [&] { return r.app->standby()->made() > 1; });
    check(r.app->standby()->made() == 1, "the fader needs no new one");
  }
  else {  // another computer: without this plug-in
    plugs = out + "/plugs";
    fs::remove_all(plugs);
    Rig r(out + "/b");
    bool done = false;
    fs::create_directories(plugs);
    r.app->plugins().scan([&](const std::string&) { done = true; }, {plugs});  // it has looked, and there is none
    r.until(60, [&] { return done; });
    check(r.app->openSong(file), "opened where the plug-in is missing");
    song::Song* S = r.app->arrangement()->song();
    check(S->plugsMissing(0) && S->standbyHas("t1"), "it is missed, and the recording is there");
    check(r.until(5, [&] { return r.said("Its track plays from its recording"); }), "the app says so");
    r.until(10, [&] { return !r.app->arrangement()->engine().loading(); });
    r.app->arrangement()->play(0);
    r.until(2, nullptr);
    check(r.top > 0.01f, "and the track sounds (" + std::to_string(r.top) + ")");
    r.app->arrangement()->togglePlay();
    r.until(.3, nullptr);
  }
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  std::fflush(nullptr);
  _Exit(gFails ? 1 : 0);
}
