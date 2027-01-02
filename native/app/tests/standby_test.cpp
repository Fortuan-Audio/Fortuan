// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the recordings of plug-in tracks in the whole app with the real 421Thalamus (docs/native-ui/plugins.md, "Recordings
// that stand in"): one is made while nothing plays, goes into the saved song without an edit, and plays where the plug-in is not.
//   fortuan_native_standby_test --out DIR --plugins FOLDER     (FOLDER: al-strict-synth; exit 0 = every check passed)
//   fortuan_native_standby_test --out DIR --again              (then, another start of the app: the plug-in is gone)
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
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
#include "rest/rest_util.h"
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
  ui::View* find(ui::View* v, const std::string& t) {
    if (v->hidden()) return nullptr;
    if (v->describe() == t) return v;
    for (auto& k : v->children()) if (ui::View* f = find(k.get(), t)) return f;
    return nullptr;
  }
  bool press(const std::string& t) {  // a button of any window
    for (ui::View* l : app->ui().layers())
      if (auto* b = static_cast<ui::Button*>(find(l, t)); b && b->onClick) { const auto f = b->onClick; f(); return true; }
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
    S->setTrackValue(0, "vol", 0.5, false);
    r.app->arrangement()->edited(true);
    r.app->standby()->look();
    r.until(3, [&] { return r.app->standby()->made() > 1; });
    check(r.app->standby()->made() == 1, "the fader needs no new one");

    // ---- the helper computer (docs/native-ui/helper.md), both ends in this app: its track goes there, the helper disappears
    // while the song plays, and the song plays on
    auto& P = r.app->frame().prefs;
    std::vector<plug::Loaded> now;
    auto loaded = [&] { bool in = false; r.app->plugins().loaded([&](std::vector<plug::Loaded> l, std::string) { now = std::move(l); in = true; }); r.until(5, [&] { return in; }); return now.size() == 1; };
    const std::string code = r.app->arrangement()->engine().newHelperKey();
    r.app->frame().cmds.run("helper.panel");
    r.until(.3, nullptr);
    check(r.press("Here") && !S->toHelper("t1") && r.said("address and code first"), "without an address and a code nothing goes, and it says so");
    P.set("helper.key", frame::Json(code));
    P.set("helper.on", frame::Json(std::string("on")));
    P.set("helper.at", frame::Json(std::string("127.0.0.1")));
    P.set("helper.peer", frame::Json(code));
    r.app->frame().cmds.run("helper.panel");
    check(r.until(8, [&] { return r.said(" cores, Fortuan "); }), "the helper says what it can do");
    check(!r.said("Not on helper"), "and lacks nothing");
    check(loaded() && !now[0].helper, "paired, and still nothing runs there by itself");
    check(r.press("Here") && S->toHelper("t1"), "its track is sent there");
    check(r.until(15, [&] { return loaded() && now[0].helper; }), "and its plug-in runs there");
    r.until(1, nullptr);
    check(r.app->standby()->made() == 1, "its recording is still the right one");
    r.app->arrangement()->play(0);
    r.until(1.5, nullptr);
    check(r.top > 0.01f, "it sounds from there (" + std::to_string(r.top) + ")");
    r.app->arrangement()->engine().serveHelp(false, "", {}, err);
    float least = 1;
    for (int i = 0; i < 12; ++i) { r.until(.25, nullptr); least = std::min(least, r.top); }
    check(least > 0.01f, "the helper disappears: the song sounds all the time (least " + std::to_string(least) + ")");
    check(r.app->arrangement()->playing(), "and never stopped");
    check(r.said("Helper computer is gone"), "it says so");
    check(loaded() && !now[0].helper && now[0].home, "its plug-in runs here now");
    r.app->frame().cmds.run("helper.panel");  // (it helps again)
    r.until(1, nullptr);
    check(loaded() && !now[0].helper, "the helper is back, and nothing moves by itself");
    check(r.press("Back to Helper") || r.press("Back to helper"), "one button sends it back");
    check(r.until(15, [&] { return loaded() && now[0].helper; }), "and it runs there again");
    r.until(1, nullptr);
    check(r.top > 0.01f, "and sounds");
    r.app->arrangement()->togglePlay();
    if (rest::Sheet* sh = rest::findSheet("helper")) sh->close();
    S->setToHelper("t1", false);
    P.set("helper.on", frame::Json(std::string()));
    P.set("helper.at", frame::Json(std::string()));
    r.app->arrangement()->sendAgain();
    check(r.until(15, [&] { return loaded() && !now[0].helper && !now[0].home; }), "and back here by hand");
    r.app->arrangement()->engine().serveHelp(false, "", {}, err);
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
