// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Clean Up Project on a messy song, in the whole app. With the engine, the song is rendered before and after.
//   fortuan_native_tidy_test --out DIR     (exit 0 = every check passed)
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "platform/fontmgr.h"
#include "song/song.h"
#include "tidy/tidy.h"
#include "tidy/window.h"

namespace fs = std::filesystem;
using namespace fn;
using fm::Value;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void saveFileDialog(const std::string& s, std::function<void(std::string)> done) override { done(dir + "/" + fs::path(s).filename().string()); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

// no names, no order: a bass, a lead, a kick, a hat, and a muted track with nothing on it
const char* kSong = R"({"bpm":120,"master":0.8,"mfx":[],"tracks":[
 {"id":"t1","name":"Inst 1","kind":"inst","color":"#7a8bff","vol":0.8,"pan":0,"inst":{"preset":"saw"},"sends":{},"lanes":[],"fx":[],
  "clips":[{"id":"c1","name":"Bass","start":0,"len":4,"notes":[{"p":36,"s":0,"l":1,"v":0.8},{"p":38,"s":2,"l":1,"v":0.8}]}]},
 {"id":"t2","name":"Inst 2","kind":"inst","color":"#ff7a7a","vol":0.7,"pan":0.3,"inst":{"preset":"saw"},"sends":{},"lanes":[],"fx":[],
  "clips":[{"id":"c2","name":"Lead","start":0,"len":4,"notes":[{"p":72,"s":1,"l":1,"v":0.7}]}]},
 {"id":"t3","name":"","kind":"inst","color":"#66cc66","vol":0.8,"pan":0,"inst":{"preset":"saw"},"sends":{},"lanes":[],"fx":[],
  "clips":[{"id":"c3","name":"Kick","start":0,"len":4,"notes":[{"p":48,"s":0,"l":0.25,"v":0.9},{"p":48,"s":1,"l":0.25,"v":0.9}]}]},
 {"id":"t4","name":"Audio 9","kind":"inst","color":"#cccc66","vol":0.5,"pan":-0.4,"mute":true,"inst":{"preset":"saw"},"sends":{},"lanes":[],"fx":[],"clips":[]},
 {"id":"t5","name":"Inst 7","kind":"inst","color":"#66cccc","vol":0.6,"pan":0,"inst":{"preset":"saw"},"sends":{},"lanes":[],"fx":[],
  "clips":[{"id":"c5","name":"Hat","start":0,"len":4,"notes":[{"p":90,"s":0.5,"l":0.25,"v":0.5}]}]}]})";

struct App {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  std::string out;
  double now = 0;
  App(const std::string& o, const std::string& file) : out(o) {
    host.dir = o + "/state";
    app = std::make_unique<AppCore>(host, 0, false);
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1500, 940, SkColorSpace::MakeSRGB()));
    settle(0.2);
    check(app->openSong(file), "the app opens the song");
    app->showArrangement(true);
    settle(0.4);
  }
  void settle(double s = 0.3) {
    for (double t = 0; t < s; t += 1 / 60.0) {
      now += 1 / 60.0;
      if (!app->needsFrame(now)) continue;
      app->draw(surf->getCanvas(), 1500, 940, 1, now);
      app->frameDone({2.0, -1, 1000 / 60.0});
    }
  }
  void compared() {  // until the two renders are compared
    for (int i = 0; i < 3000 && tidy::busy(*app); ++i) {
      settle(0.02);
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    settle(0.3);
  }
  void png(const std::string& n) {
    SkPixmap pm;
    SkFILEWStream f((out + "/" + n).c_str());
    if (surf->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {});
  }
  song::Song* song() { return app->arrangement()->song(); }
  Value value() { return song()->value(); }
  std::string names() {
    std::string s;
    const Value T = value().get("tracks");
    for (size_t i = 0; i < T.size(); ++i) s += (i ? ", " : "") + std::string(T.at(i).get("name").str());
    return s;
  }
  Value byId(const std::string& id) {
    const Value T = value().get("tracks");
    for (size_t i = 0; i < T.size(); ++i)
      if (T.at(i).get("id").str() == id) return T.at(i);
    return {};
  }
  // what is heard of one track: everything but its name, colour and place
  std::string sound(const std::string& id) {
    Value t = byId(id);
    for (const char* k : {"name", "color", "grp", "fold"}) t = fm::objWithout(t, fm::key(k));
    Value c = t.get("clips");
    std::string s;
    for (size_t i = 0; i < c.size(); ++i) s += fm::json::toText(fm::objWithout(c.at(i), fm::key("name")));
    return fm::json::toText(fm::objWithout(t, fm::key("clips"))) + s;
  }
};
}  // namespace

int main(int argc, char** argv) {
  std::string out = "tidy-shots";
  for (int i = 1; i + 1 < argc; ++i)
    if (std::string(argv[i]) == "--out") out = argv[i + 1];
  fs::remove_all(out);
  fs::create_directories(out + "/state");

  std::string file = out + "/messy.421";
  {
    song::Song s;
    Value v;
    std::string err;
    check(fm::json::read(kSong, v, err), "the test song reads " + err);
    s.openValue(v, "");
    check(s.save(file, err), "and saves " + err);
  }
  App a(out, file);
  const Value before = a.value();
  const std::string names0 = a.names();
  const std::string s1 = a.sound("t1"), s2 = a.sound("t2"), s3 = a.sound("t3"), s5 = a.sound("t5");

  check(a.app->frame().cmds.find("project.tidy") != nullptr, "Clean Up Project is a command");
  tidy::open(*a.app);
  a.settle(1.0);
  a.png("plan.png");
  check(a.value().sameNode(before), "opening the window changes nothing");

  tidy::cleanUp(*a.app);
  a.compared();
  a.png("cleaned.png");
  std::printf("     %s\n     %s\n", a.names().c_str(), tidy::status(*a.app).c_str());
  check(a.names() != names0 && a.byId("t1").get("name").str() == "Bass" && a.byId("t2").get("name").str() == "Lead", "tracks get real names");
  check(a.byId("t4").isNull() && a.value().get("arch").size() == 1, "the empty muted track is in the archive, not gone");
  check(a.sound("t1") == s1 && a.sound("t2") == s2 && a.sound("t3") == s3 && a.sound("t5") == s5, "no note, fader, pan or device changed");
  check(tidy::cleanShowing(*a.app), "the clean layout shows");
#ifdef FN_WITH_ENGINE
  check(tidy::status(*a.app).rfind("Same sound", 0) == 0, "rendered before and after: " + tidy::status(*a.app));
#endif

  const Value cleaned = a.value();
  a.song()->undo();
  a.settle();
  check(fm::json::toText(a.value()) == fm::json::toText(before), "one Undo takes the whole clean-up back");
  a.song()->redo();
  a.settle();
  check(fm::json::toText(a.value()) == fm::json::toText(cleaned), "and Redo does it again");

  // a collaborator works in the clean song: moves a fader, adds a part
  check(a.song()->setTrackColor(a.song()->trackIndex("t1"), 0xff123456), "a colour changed by the collaborator");
  Value T = a.value().get("tracks");
  std::vector<Value> list;
  for (size_t i = 0; i < T.size(); ++i) {
    Value t = T.at(i);
    if (t.get("id").str() == "t1") t = fm::objWith(t, fm::key("vol"), Value::num(0.42));
    list.push_back(t);
  }
  Value extra;
  std::string err;
  fm::json::read(R"({"id":"tx","name":"Shaker","kind":"inst","color":"#888888","vol":0.5,"pan":0,"inst":{"preset":"saw"},"sends":{},"lanes":[],"fx":[],
    "clips":[{"id":"cx","name":"Shaker","start":0,"len":4,"notes":[{"p":80,"s":0,"l":0.25,"v":0.4}]}]})", extra, err);
  list.push_back(extra);
  a.song()->restore(fm::objWith(a.value(), fm::key("tracks"), fm::makeArr(std::move(list))), "Collaborator");

  // saved, sent, opened again: the way back is still there
  const std::string back = out + "/back.421";
  check(a.song()->save(back, err), "saves " + err);
  check(a.app->openSong(back), "opens again");
  a.settle(0.5);
  check(a.value().get("tidy").get("mine").isObj(), "my layout is kept in the song file");

  tidy::showMine(*a.app);
  a.settle(0.5);
  a.png("mine.png");
  std::printf("     %s\n     %s\n", a.names().c_str(), tidy::status(*a.app).c_str());
  check(a.names().rfind(names0, 0) == 0, "my names in my order: " + a.names());
  check(!a.byId("t4").isNull() && a.value().get("arch").size() == 0, "the archived track is back in its place");
  check(std::abs(a.byId("t1").get("vol").num() - 0.42) < 1e-9, "the collaborator's fader move stays");
  check(!a.byId("tx").isNull() && tidy::status(*a.app).find("Shaker") != std::string::npos, "the new track stays and is named as new");
  check(a.byId("t1").get("color").str() == before.get("tracks").at(0).get("color").str(), "my colour is back");
  check(!tidy::cleanShowing(*a.app), "my layout shows");

  tidy::showClean(*a.app);
  a.settle(0.5);
  check(a.byId("t1").get("name").str() == "Bass" && a.byId("t4").isNull() && !a.byId("tx").isNull(), "and the clean layout again: " + a.names());

  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
