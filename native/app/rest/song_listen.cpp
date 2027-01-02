// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "rest/song_listen.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <utility>
#include <vector>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "files/audio.h"
#include "frame/frame.h"
#include "frame/json.h"

namespace fs = std::filesystem;

namespace fn::rest {
namespace {

constexpr double kKeepSec = 10, kLeastSec = 3;
constexpr size_t kKept = 40;  // songs; the oldest go

std::string gDir, gSong, gHeard;  // the folder, the song whose Play set the mark, the song being listened to
uint64_t gMark = 0;
bool gPlaying = false;

fs::path pathOf(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string quoted(const std::string& s) { return frame::Json(s).dump(); }

// only while Capture listens to the mix: the input is somebody's voice or instrument, not the song
bool mix(AppCore& app) { return app.frame().prefs.text("capture.sound") == "mix"; }

void prune() {
  std::error_code ec;
  std::vector<std::pair<fs::file_time_type, fs::path>> all;
  for (const auto& e : fs::directory_iterator(pathOf(gDir), ec)) all.push_back({e.last_write_time(ec), e.path()});
  if (all.size() <= kKept) return;
  std::sort(all.begin(), all.end());
  for (size_t i = 0; i + kKept < all.size(); ++i) fs::remove(all[i].second, ec);
}

}  // namespace

uint64_t listenFrames(uint64_t now, uint64_t mark, double rate) {
  if (now <= mark || !(rate > 0)) return 0;
  const uint64_t n = std::min<uint64_t>(now - mark, (uint64_t)(kKeepSec * rate));
  return n < (uint64_t)(kLeastSec * rate) ? 0 : n;
}

std::string listenFile(const std::string& songPath) {
  if (gDir.empty() || songPath.empty()) return "";
  uint64_t h = 1469598103934665603ull;  // FNV-1a: the same name at every start
  for (unsigned char c : songPath) h = (h ^ c) * 1099511628211ull;
  char name[24];
  std::snprintf(name, sizeof name, "%016llx.wav", (unsigned long long)h);
  return gDir + "/" + name;
}

void installListen(AppCore&, const std::string& settingsDir) {
  gDir = settingsDir + "/previews";
  gSong.clear();
  gHeard.clear();
  gPlaying = false;
}

void listenMark(AppCore& app) {
  ui::ArrangeScreen* a = app.arrangement();
  const bool playing = a && a->playing();
  if (playing == gPlaying) return;
  gPlaying = playing;
  if (!playing) return;
  gHeard.clear();
  gSong.clear();
  if (!a->song() || a->song()->path.empty() || !mix(app)) return;
  a->engine().send("{\"cmd\":\"retro\"}", [song = a->song()->path](const std::string& ans) {
    const frame::Json j = frame::Json::parse(ans);
    if (!j.find("w")) return;
    gMark = (uint64_t)j.getNum("w");
    gSong = song;
  });
}

void listenKeep(AppCore& app, const std::string& songPath) {
  ui::ArrangeScreen* a = app.arrangement();
  if (!a || gDir.empty() || songPath != gSong || !mix(app)) return;
  a->engine().send("{\"cmd\":\"retro\"}", [ap = &app, songPath](const std::string& ans) {
    const frame::Json j = frame::Json::parse(ans);
    const uint64_t n = listenFrames((uint64_t)j.getNum("w"), gMark, j.getNum("rate", 48000));
    if (!n || songPath != gSong) return;
    std::error_code ec;
    fs::create_directories(pathOf(gDir), ec);
    ap->arrangement()->engine().send("{\"cmd\":\"retro\",\"out\":" + quoted(listenFile(songPath)) + ",\"n\":" + std::to_string(n) + "}",
                                     [](const std::string&) { prune(); });
  });
}

void listenPlay(AppCore& app, const std::string& songPath) {
  ui::ArrangeScreen* a = app.arrangement();
  if (!a) return;
  a->engine().previewStop();
  if (std::exchange(gHeard, std::string()) == songPath) return;
  files::Pcm pcm;
  std::string err;
  if (!files::readAudio(listenFile(songPath), pcm, err) || pcm.L.empty()) { app.ui().notify("Preview could not be played", 2); return; }
  gSong.clear();  // it goes through the buffer too: never kept as the open song's sound
  gHeard = songPath;
  a->engine().preview(pcm.L, pcm.R, pcm.sr, 1.f);
}

}  // namespace fn::rest
