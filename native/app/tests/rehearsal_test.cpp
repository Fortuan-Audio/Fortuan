// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the show rehearsal (core/rehearsal.h) with 421Thalamus, in real time on a silent device: a set with a good song,
// one that makes the program fall, one with a missing sound and one whose file is no song. Each fault has to be found, each song
// after it still played, and the songs and the settings must be what they were.
//   fortuan_native_rehearsal_test --out DIR     (exit 0 = every check passed; about half a minute)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/rehearsal.h"
#include "core/set_list.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "platform/fontmgr.h"
#include "rest/rest_util.h"
#include "song/engine.h"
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
  std::atomic<bool> woken{false};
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
  void wakeFromThread() override { woken = true; }
};
std::string bytes(const std::string& f) { std::ifstream in(f, std::ios::binary); return {std::istreambuf_iterator<char>(in), {}}; }

std::string make(const std::string& dir, const std::string& name, bool missing) {
  std::string clips;
  for (int c = 0; c < 2; ++c) {
    std::string notes;
    for (int i = 0; i < 8; ++i) notes += (i ? "," : "") + std::string("{\"p\":") + std::to_string(48 + i % 5) + ",\"s\":" + std::to_string(i) + ",\"l\":0.5,\"v\":0.9}";
    const std::string n = std::to_string(c), at = std::to_string(c * 8);
    clips += (c ? "," : "") + std::string("{\"id\":\"c") + n + "\",\"name\":\"c\",\"start\":" + at + ",\"len\":8,\"off\":0,\"notes\":[" + notes + "]}";
  }
  std::string audio;
  if (missing) audio = ",{\"id\":\"ta\",\"name\":\"Voice\",\"kind\":\"audio\",\"color\":\"#ff8844\",\"vol\":0.7,\"pan\":0,\"clips\":[{\"id\":\"v1\",\"name\":\"voice take\",\"start\":0,\"len\":8,\"off\":0,\"buf\":\"gone1\"}]}";
  fm::Value v;
  std::string err;
  fm::json::read("{\"bpm\":140,\"tracks\":[{\"id\":\"t0\",\"name\":\"Bass\",\"kind\":\"inst\",\"color\":\"#4cc9f0\",\"vol\":0.7,\"pan\":0,\"inst\":{\"preset\":\"acid\"},\"clips\":[" + clips + "]}" + audio + "]"
                 ",\"sections\":[{\"id\":\"a\",\"name\":\"Verse\",\"start\":0,\"len\":8,\"color\":\"#4cc9f0\"},{\"id\":\"b\",\"name\":\"Drop\",\"start\":8,\"len\":8,\"color\":\"#7a8bff\"}]}", v, err);
  song::Song S;
  S.openValue(v, name);
  const std::string f = dir + "/" + name + ".421";
  check(S.save(f, err), "saved " + name + " " + err);
  return f;
}
}  // namespace

int main(int argc, char** argv) {
  song::useThalamus(argv[0]);
  rehearse::onPress = [](AppCore& a, int song, int press) {  // in the program beside the app only
    if (song == 1 && press == 4) a.arrangement()->engine().setOutput("", 48000, 256, [](bool, std::string) {});  // the device closes: what it got is written
    if (press == 3 && a.arrangement()->song()->path.find("Falls") != std::string::npos) std::abort();
  };
  int code = 0;
  if (rehearse::child(argc, argv, code)) return code;
  std::string out = "rehearsal-out";
  for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--out") out = argv[++i];
  out = fs::absolute(out).string();
  fs::remove_all(out);
  fs::create_directories(out + "/state");
  fs::create_directories(out + "/songs");
  std::vector<std::string> files = {make(out + "/songs", "Good", false), make(out + "/songs", "Also Good", false), make(out + "/songs", "Falls", false), make(out + "/songs", "Silent Voice", true), out + "/songs/Broken.421"};
  std::ofstream(files[4], std::ios::binary) << "this is no song";
  std::vector<std::string> was;
  for (auto& f : files) was.push_back(bytes(f));

  TestHost host;
  host.dir = out + "/state";
  AppCore app(host, 0, false);
  const int W = 1500, H = 1000;
  auto surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
  const auto t0 = std::chrono::steady_clock::now();
  auto until = [&](double most, const std::function<bool()>& is) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(most);
    while (std::chrono::steady_clock::now() < end) {
      if (is && is()) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(16));
      if (host.woken.exchange(false)) app.engineReady();
      const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      if (!app.needsFrame(now)) continue;
      app.draw(surf->getCanvas(), W, H, 1, now);
      app.frameDone({2.0, -1, 1000 / 60.0});
    }
    return is && is();
  };
  auto png = [&](const char* n) { SkPixmap pm; SkFILEWStream f((out + "/" + n).c_str()); if (surf->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {}); };
  until(0.3, nullptr);
  check(app.newSong(""), "a new song");
  until(1, nullptr);
  app.setList().add(files);
  until(0.5, nullptr);
  rehearse::Run& R = app.setList().rehearsal();
  rehearse::Run::seconds = 3;
  rehearse::Run::seed = 7;
  bool fine = true;
  check(rehearse::Run::last(app, app.setList().names()[0], fine).empty(), "no rehearsal yet: the ready check says nothing about it");
  app.frame().cmds.run("set.rehearse");
  check(rest::findSheet("rehearsal") != nullptr, "the command opens the window");
  const std::string heard = out + "/heard.wav";
#ifndef _WIN32
  setenv("AL_NULL_RECORD", heard.c_str(), 1);  // what the program sends to the sound card
#endif
  check(R.start("My set", app.setList().songs()), "it starts");
  until(6, [&] { return R.results()[0].state == rehearse::Result::Plays; });
  until(0.3, nullptr);
  png("rehearsal-plays.png");
  check(until(150, [&] { return !R.on(); }), "it comes to its end");
  until(0.5, nullptr);
  png("rehearsal-done.png");
  auto all = [](const rehearse::Result& r) { std::string s; for (auto& x : r.says) s += (s.empty() ? "" : " | ") + x; return s; };
  for (auto& r : R.results()) std::printf("     %-14s %5.0f %%  %d presses  %s\n", r.name.c_str(), r.load, r.presses, all(r).c_str());
  const auto& q = R.results();
  check(q.size() == 5, "all five songs");
  for (auto& r : q) check(r.state == rehearse::Result::Done, r.name + " was played");
  // on a busy computer a good song may be late or near the limit: that is its result, and not a fault of the rehearsal
  for (int i : {0, 1}) check(all(q[(size_t)i]).find("Fortuan stopped") == std::string::npos && all(q[(size_t)i]).find("take over") == std::string::npos && all(q[(size_t)i]).find("could not") == std::string::npos, q[(size_t)i].name + " is fine: " + all(q[(size_t)i]));
  check(q[0].presses >= 5 && q[0].load > 0, "it was played with " + std::to_string(q[0].presses) + " presses and measured");
  check(all(q[2]).find("Fortuan stopped after: ") != std::string::npos, "the one that falls is found, with the last press");
  check(all(q[3]).find("1 sound is missing") != std::string::npos, "the missing sound is found");
  check(all(q[4]).find("could not be opened") != std::string::npos, "the file that is no song is found");
  for (size_t i = 0; i < files.size(); ++i) check(bytes(files[i]) == was[i], fs::path(files[i]).filename().string() + " is as it was");
#ifndef _WIN32
  unsetenv("AL_NULL_RECORD");
  {
    const std::string w = bytes(heard);
    float top = 0;
    size_t n = 0;
    if (const size_t d = w.find("data"); d != std::string::npos)
      for (size_t i = d + 8; i + 4 <= w.size(); i += 4, ++n) { float v; std::memcpy(&v, w.data() + i, 4); top = std::max(top, std::fabs(v)); }
    check(n > 48000 && top < 1e-4f, "nothing of it is heard: " + std::to_string(n / 96000) + " s, at most " + std::to_string(top));
  }
#endif
  const std::string said = rehearse::Run::last(app, "My set", fine);
  check(!fine && said.find("to look at, today") != std::string::npos, "the ready check says it: " + said);
  check(app.arrangement()->song() && !app.arrangement()->playing(), "the app itself played nothing");

  // somebody plays: it ends at once
  check(R.start("My set", app.setList().songs()), "once more");
  until(1, nullptr);
  app.arrangement()->togglePlay();
  check(until(2, [&] { return !R.on(); }) && R.said() == "Stopped because you play", "Play ends it");
  check(!R.start("My set", app.setList().songs()), "and it does not start while the song plays");
  app.arrangement()->stop();
  until(0.3, nullptr);
  int left = 0;
  std::error_code ec;
  for (auto& e : fs::directory_iterator(fs::temp_directory_path(), ec)) left += e.path().filename().string().rfind("fortuan-rehearsal-", 0) == 0;
  check(left == 0, "nothing of it is left on the disk");
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
