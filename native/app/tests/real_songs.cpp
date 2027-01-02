// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: real songs opened in the whole app and rendered with the real 421Thalamus, for the release-to-release check
// (tools/release-watch/songs.py). No sound card and no window.
//   fortuan_native_real_songs --out DIR song.421 ...
// Writes DIR/<song>.wav (the Master), DIR/<song>.seal (every point of the mixer, dsp/al_seal.h) and DIR/songs.json.
// DIR/canary.seal is the first song with one track turned down by 0.2 dB: a comparison that does not notice it is broken.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "platform/fontmgr.h"
#include "rest/analysis.h"
#include "song/engine.h"
#include "song/song.h"

using namespace fn;
namespace fs = std::filesystem;

namespace {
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
  explicit Rig(const std::string& dir) {
    fs::create_directories(dir);
    host.dir = dir;
    app = std::make_unique<AppCore>(host, 50, false);
    app->showArrangement(true);
  }
  ~Rig() { app->frame().shutdown(); }
  double now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }
  bool until(double most, const std::function<bool()>& f) {  // the app's loop in real time
    for (const double end = now() + most; now() < end;) {
      app->engineReady();
      app->timeUp();
      if (app->needsFrame(now())) { app->draw(surf->getCanvas(), 1280, 820, 1, now()); app->frameDone({2, -1, 16}); }
      if (f()) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(6));
    }
    return false;
  }
  // one render: seal = the fingerprints, else the sound. The engine's answer, empty when it failed
  std::string render(const std::string& out, const std::string& work, bool seal) {
    song::Song* s = app->arrangement()->song();
    song::Engine::BounceJob j;
    j.scene = rest::mixScene(*s);
    j.autoList = s->autoListJson();
    j.to = rest::songEndBeat(*s);
    j.tail = 2;
    j.seed = 1;  // the same random numbers in every version
    j.out = out;
    bool done = false, ok = false;
    std::string res;
    auto say = [&](bool o, std::string r) { done = true, ok = o, res = std::move(r); };
    // a background render gives way when the app loads the song again by itself, as it may shortly after opening: again then
    for (int go = 0; go < 6 && !ok; ++go) {
      until(2, [] { return false; });
      done = false;
      if (seal) app->arrangement()->engine().seal(j, work, say);
      else app->arrangement()->engine().bounce(j, work, say);
      until(1800, [&] { return done; });
      if (!done || (res.find("cancelled") == std::string::npos && res.find("busy") == std::string::npos)) break;
      std::printf("again: %s\n", res.c_str());
    }
    if (!ok) std::printf("FAIL render of %s: %s\n", out.c_str(), done ? res.c_str() : "no answer in half an hour");
    return ok ? "{" + res + "}" : std::string();
  }
};
}  // namespace

int main(int argc, char** argv) {
  std::string out = "songs-out";
  std::vector<std::string> songs;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--out" && i + 1 < argc) out = argv[++i];
    else songs.push_back(a);
  }
  fs::create_directories(out);
  out = fs::absolute(out).string();
  song::useThalamus(argv[0]);
  std::string all;  // songs.json, written by hand
  int fails = 0;
  bool canary = false;
  for (const std::string& path : songs) {
    const std::string name = fs::path(path).stem().string(), work = out + "/work/" + name;
    fs::create_directories(work);
    // a copy: the app may write beside the song it opens
    const std::string file = work + "/" + name + ".421";
    fs::copy_file(path, file, fs::copy_options::overwrite_existing);
    Rig r(work + "/settings");
    const double before = r.now();
    const bool opened = r.app->openSong(file) && r.until(300, [&] { return !r.app->arrangement()->engine().loading(); });
    const double openSec = r.now() - before;
    std::string sound, seal;
    if (opened) sound = r.render(out + "/" + name + ".wav", work, false);
    if (!sound.empty()) seal = r.render(out + "/" + name + ".seal", work, true);
    const bool ok = opened && !sound.empty() && !seal.empty();
    fails += !ok;
    std::string quoted;
    for (char c : name) quoted += c == '"' || c == '\\' ? std::string{'\\', c} : std::string(1, c);
    all += std::string(all.empty() ? "" : ",") + "{\"name\":\"" + quoted + "\",\"ok\":" + (ok ? "true" : "false") + ",\"openSec\":" + std::to_string(openSec) + ",\"render\":" + (ok ? sound : "null") + "}";
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", path.c_str());
    std::fflush(stdout);
    if (ok && !canary) {
      song::Song* s = r.app->arrangement()->song();
      for (size_t t = 0; t < s->tracks.size() && !canary; ++t) {
        if (s->tracks[t].vol <= 0) continue;
        s->setTrackValue((int)t, "vol", s->tracks[t].vol * 0.977, false);
        canary = !r.render(out + "/canary.seal", work, true).empty();
      }
    }
  }
  std::ofstream(out + "/songs.json") << "[" << all << "]";
  std::fflush(nullptr);
  _Exit(fails ? 1 : 0);
}
