// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: recordings survive a crash and a power cut (take_safe.h).
#include "files/take_safe.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "files/run_lock.h"
#include "../../common/wav64.h"
#include "files/run_lock.h"
#include "frame/store.h"
#include "json.h"
#include "pf421.h"
#include "song/song.h"

namespace fn::files {
namespace fs = std::filesystem;
using frame::Json;
namespace {
fs::path u8(const std::string& s) { return fs::u8path(s); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
double wall() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }
constexpr const char* kSong = "song.info";  // not .json: those are the engine's, one per take

// The engine's own WAV: its header, then 32-bit float stereo. Its sizes are written once a second, so after a power cut the
// file is longer than it says; what is really there counts. A take from before 1.873 has no room for sizes over 4 GB: it says
// 4 GB at most.
double mend(const std::string& wav) {
  namespace w64 = al::wav64;
  std::error_code ec;
  const uint64_t size = fs::file_size(u8(wav), ec);
  if (ec || size < w64::kPlain + 8) return 0;
  std::fstream f(u8(wav), std::ios::in | std::ios::out | std::ios::binary);
  uint8_t h[w64::kRoom] = {}, now[w64::kRoom];
  if (!f.read((char*)h, (std::streamsize)std::min<uint64_t>(size, sizeof h)) || !w64::isWav(h)) return 0;
  const bool room = !std::memcmp(h + 12, "JUNK", 4) || !std::memcmp(h + 12, "ds64", 4);
  const size_t at = room ? w64::kRoom : w64::kPlain;
  if (size < at + 8 || std::memcmp(h + at - 32, "fmt ", 4)) return 0;
  const uint32_t rate = (uint32_t)w64::get(h + at - 20, 4);
  if (rate < 8000 || rate > 768000) return 0;
  uint64_t frames = (size - at) / 8;
  if (!room) frames = std::min<uint64_t>(frames, (w64::kMost - w64::kRoom) / 8);
  w64::head(now, rate, 2, frames, room);
  if (std::memcmp(h, now, at)) {
    f.seekp(0);
    f.write((const char*)now, (std::streamsize)at);
    if (!f.flush()) return 0;
  }
  return (double)frames / rate;
}

bool readLost(const fs::path& dir, LostTakes& l) {
  std::string t;
  bool ok = false;
  l.dir = str(dir);
  if (frame::readFile(str(dir / kSong), &t)) {
    const Json j = Json::parse(t, &ok);
    if (ok) {
      l.name = j.get("name"); l.path = j.get("path"); l.kept = j.get("kept");
      l.at = j.getNum("at"); l.tries = (int)j.getNum("tries");
      if (j.getNum("bpm") > 0) l.bpm = j.getNum("bpm");
    }
  }
  std::error_code ec;
  for (auto& e : fs::directory_iterator(dir, ec)) {
    if (e.path().extension() != ".json" || !frame::readFile(str(e.path()), &t)) continue;
    const Json j = Json::parse(t, &ok);
    LostTakes::Take k;
    fs::path wav = e.path();
    k.wav = str(wav.replace_extension(".wav"));
    k.seconds = mend(k.wav);
    if (k.seconds < 0.05) continue;
    if (ok) {  // a power cut can leave this small file empty: the sound comes back all the same
      k.track = j.get("id"); k.name = j.get("name");
      k.n = (int)j.getNum("take"); k.beat = j.getNum("beat");
      if (j.getNum("rate") > 0) k.pre = std::min(j.getNum("pre") / j.getNum("rate"), k.seconds - 0.05);
    }
    l.takes.push_back(std::move(k));
  }
  std::sort(l.takes.begin(), l.takes.end(), [](const auto& a, const auto& b) { return a.n != b.n ? a.n < b.n : a.wav < b.wav; });
  return !l.takes.empty();
}
}  // namespace

double LostTakes::seconds() const {
  double s = 0;
  for (auto& t : takes) s = std::max(s, t.seconds);
  return s;
}

struct TakeSafe::Lock : RunLock {};

TakeSafe::TakeSafe() = default;

TakeSafe::~TakeSafe() {
  std::error_code ec;
  fLock.reset();
  // a folder that holds nothing any more goes; one with a recording in it stays for the next start
  if (!fRun.empty() && fMine.empty()) fs::remove_all(u8(fRun), ec);
}

void TakeSafe::open(const std::string& settingsDir) {
#ifndef __EMSCRIPTEN__  // the browser preview has no disk to come back to
  if (settingsDir.empty() || !fRoot.empty()) return;
  fRoot = str(u8(settingsDir) / "takes");
  std::error_code ec;
  std::vector<fs::path> runs;
  for (auto& e : fs::directory_iterator(u8(fRoot), ec)) if (e.is_directory(ec)) runs.push_back(e.path());
  for (auto& r : runs) {
    auto lock = std::make_unique<Lock>();
    if (!lock->take(r / "lock")) continue;  // another open app records there
    bool any = false;
    std::vector<fs::path> dirs;
    for (auto& e : fs::directory_iterator(r, ec)) if (e.is_directory(ec)) dirs.push_back(e.path());
    for (auto& d : dirs) {
      LostTakes l;
      if (readLost(d, l)) { fLost.push_back(std::move(l)); any = true; }
    }
    if (any) { fTheirs.push_back(std::move(lock)); continue; }
    lock.reset();
    fs::remove_all(r, ec);
  }
  std::sort(fLost.begin(), fLost.end(), [](const LostTakes& a, const LostTakes& b) { return a.at < b.at; });
#endif
}

std::string TakeSafe::folder(const song::Song& s) {
  std::error_code ec;
  const std::string temp = (s.audioDir().empty() ? str(fs::temp_directory_path()) : str(u8(s.audioDir()).parent_path())) + "/takes";
  if (!fRoot.empty() && !fLock) {
    char id[32];
    std::snprintf(id, sizeof id, "%llx", (long long)(wall() * 1000));
    const fs::path run = u8(fRoot) / id;
    auto lock = std::make_unique<Lock>();
    if (fs::create_directories(run, ec) && lock->take(run / "lock")) { fRun = str(run); fLock = std::move(lock); }
  }
  const fs::path dir = u8(fRun) / std::to_string(++fN);
  if (!fLock || (!fs::create_directories(dir, ec) && ec)) {  // no room there: as good as it goes
    fs::create_directories(u8(temp), ec);
    return temp;
  }
  Json j = Json::object();
  j.set("name", s.name).set("path", s.path).set("kept", s.keepId).set("bpm", Json(s.bpm)).set("at", Json(wall())).set("tries", Json(0.0));
  fm::pf::writeSync(str(dir / kSong), j.dump(true));
  fMine.push_back({str(dir), &s, false});
  return str(dir);
}

void TakeSafe::ended() {
  for (auto& m : fMine) m.over = true;
  if (onEnded) onEnded();
}

void TakeSafe::onDisk(const song::Song& s) {
  std::error_code ec;
  for (auto it = fMine.begin(); it != fMine.end();) {
    if (it->song != &s || !it->over) { ++it; continue; }
    fs::remove_all(u8(it->dir), ec);
    it = fMine.erase(it);
  }
}

std::vector<std::string> TakeSafe::inSong(const song::Song& s) const {
  std::vector<std::string> v;
  for (auto& m : fMine) if (m.song == &s && m.over) v.push_back(m.dir);
  return v;
}

void TakeSafe::forget(const std::string& dir) {
  std::error_code ec;
  const auto it = std::find_if(fLost.begin(), fLost.end(), [&](const LostTakes& l) { return l.dir == dir; });
  if (it == fLost.end()) return;  // only what lies here from before, never a folder a file names
  fs::remove_all(u8(dir), ec);
  fLost.erase(it);
}

void TakeSafe::tried(LostTakes& l) {
  Json j = Json::object();
  j.set("name", l.name).set("path", l.path).set("kept", l.kept).set("bpm", Json(l.bpm)).set("at", Json(l.at)).set("tries", Json((double)++l.tries));
  fm::pf::writeSync(str(u8(l.dir) / kSong), j.dump(true));
}

void TakeSafe::back(const LostTakes& l, const song::Song& s) { fMine.push_back({l.dir, &s, true}); }

}  // namespace fn::files
