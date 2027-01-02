// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what was played in Live as a new song (Ilja, 25 Dec 2026, extra LX3: "a new song tab"). It never interrupts: the
// tab appears beside the others and waits there, the song you play from stays on screen and as it is.
#include <algorithm>
#include <cstdio>
#include <filesystem>

#include "arrange/arrange.h"
#include "core/ui/notice_heard.h"
#include "core/app_core.h"
#include "core/sound_page.h"
#include "files/files.h"
#include "frame/frame.h"
#include "song/song.h"

namespace fn {
namespace fs = std::filesystem;
using frame::Json;
namespace {
constexpr size_t kMaxTabs = 7;  // as in song_tabs.cpp
fs::path u8(const std::string& s) { return fs::u8path(s); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
// what lies beside the copy: its name and a line about it
std::string sideOf(const std::string& name, const fm::Value& root) {
  Json j = Json::object();
  j.set("name", name);
  j.set("path", std::string());
  size_t clips = 0;
  const fm::Value T = root.get("tracks");
  for (size_t k = 0; k < T.size(); ++k) clips += T.at(k).get("clips").size();
  char info[80];
  std::snprintf(info, sizeof info, "%.0f BPM, %d track%s, %d clip%s", root.get("bpm").isNum() ? root.get("bpm").num() : 120.0, (int)T.size(), T.size() == 1 ? "" : "s", (int)clips, clips == 1 ? "" : "s");
  j.set("info", std::string(info));
  return j.dump(true);
}
}  // namespace

std::string AppCore::tabName(int i) const {
  if (i < 0 || i >= (int)fTabs.size()) return "";
  if (i == fTab && fArr->song()) return fArr->song()->name;
  return fTabs[(size_t)i].song ? fTabs[(size_t)i].song->name : fTabs[(size_t)i].name;
}

void AppCore::wireLiveTakes() {
  fArr->onSongLeaves = [this] { if (fSound) fSound->stopHowl("Song changed"); writeLiveTakes(); };
  fArr->onGone = [this](std::unique_ptr<song::Song> s) { songGone(std::move(s)); };
  if (fFiles2 && fFiles2->live()) fFiles2->live()->onTake = [this](fm::Value root) { return addLiveTake(std::move(root)); };
}

void AppCore::songGone(std::unique_ptr<song::Song> s) {
  if (!s || std::none_of(fLiveTakes.begin(), fLiveTakes.end(), [&](const LiveTake& t) { return t.from == s.get(); })) return;
  const std::shared_ptr<song::Song> own = std::move(s);
  for (LiveTake& t : fLiveTakes) if (t.from == own.get()) t.own = own;
}

std::string AppCore::addLiveTake(fm::Value root) {
  song::Song* s = fArr->song();
  if (!s) return "";
  // "Song live take 3", counted over the open tabs, the kept copies and the songs beside this one; a take of a take goes on counting
  std::string base = s->name;
  if (const size_t p = base.rfind(" live take "); p != std::string::npos && p + 11 < base.size() && base.find_first_not_of("0123456789", p + 11) == std::string::npos) base.resize(p);
  base += " live take ";
  int n = 1;
  auto seen = [&](const std::string& name) { if (name.rfind(base, 0) == 0) n = std::max(n, std::atoi(name.c_str() + base.size()) + 1); };
  for (const SongTab& t : fTabs) { seen(t.name); if (t.song) seen(t.song->name); }
  for (const LiveTake& t : fLiveTakes) seen(t.name);
  seen(s->name);
  std::error_code ec;
  for (auto& e : fs::directory_iterator(u8(fHost.settingsDir()) / "autosave", ec)) seen(str(e.path().stem()));
  if (!s->path.empty()) for (auto& e : fs::directory_iterator(u8(s->path).parent_path(), ec)) if (e.path().extension() == ".421") seen(str(e.path().stem()));

  LiveTake t;
  t.name = base + std::to_string(n);
  t.root = std::move(root);
  t.from = s;
  song::Song id;
  id.name = t.name;
  t.kept = giveKeepId(id);
  fLiveTakes.push_back(t);
  noteTab();
  const bool room = !fNoSong && fTabs.size() < kMaxTabs;
  if (room) {
    SongTab b;
    b.name = t.name;
    b.kept = t.kept;
    b.dirty = true;
    fTabs.push_back(std::move(b));
    showTabs();
  }
  if (fArr->playing()) writeTakeBeside(); else writeLiveTakes();
  if (room)
    fUi.notify("live.take", "What you played is a new song: \xE2\x80\x9C" + t.name + "\xE2\x80\x9D", 1, {{"Open it", [this, kept = t.kept] {
      for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].kept == kept || (fTabs[i].song && fTabs[i].song->keepId == kept)) { switchTab((int)i); return; }
    }}}, 12);
  else fUi.notify("What you played is kept as \xE2\x80\x9C" + t.name + "\xE2\x80\x9D. Seven songs are open, so it has no tab: File > Unsaved songs", 1);
  return t.name;
}

// The take is in memory only until it is written, and a set can go on for an hour. Plug-ins are not asked for their newest settings, as
// with the safety copy; when playing stops, a take that is not on the disk yet is written the usual way.
void AppCore::writeTakeBeside() {
  if (fLiveTakes.empty() || fTakeBeside.busy()) return;
  const LiveTake& t = fLiveTakes.front();
  const fs::path dir = u8(fHost.settingsDir()) / "autosave";
  std::error_code ec;
  fs::create_directories(dir, ec);
  song::Song::CopyJob job = t.from->copyJob();
  job.song = t.root;
  job.history = {};
  job.withHistory = false;
  job.info.noHistory = true;
  fTakeBeside.start(std::move(job), t.kept, 0, str(dir / u8(t.kept + ".421")), str(dir / u8(t.kept + ".json")), sideOf(t.name, t.root), [this] { fHost.wakeFromThread(); });
}

void AppCore::takesPump() {
  KeepBeside::Done d;
  if (!fTakeBeside.take(d)) return;
  const auto it = std::find_if(fLiveTakes.begin(), fLiveTakes.end(), [&](const LiveTake& t) { return t.kept == d.id; });
  if (it == fLiveTakes.end()) return;
  if (!d.ok) return;  // tried again when playing stops, and said then
  fLiveTakes.erase(it);
  fSessionLive = true;
  noteSession();
  writeTakeBeside();
}

bool AppCore::writeLiveTakes(const song::Song* from) {
  if (fWritingLiveTakes) return false;  // settling a plug-in can deliver another recording callback
  fWritingLiveTakes = true;
  struct Reset { bool& writing; ~Reset() { writing = false; } } reset{fWritingLiveTakes};
  fTakeBeside.drop();
  bool all = true;
  for (size_t i = 0; i < fLiveTakes.size();) {
    LiveTake& t = fLiveTakes[i];
    if (from && t.from != from) { ++i; continue; }
    std::error_code ec;
    const fs::path dir = u8(fHost.settingsDir()) / "autosave", file = dir / u8(t.kept + ".421");
    fs::create_directories(dir, ec);
    std::string err;
    if (!t.from->saveCopyOf(t.root, str(file), err)) {
      fUi.notify("\xE2\x80\x9C" + t.name + "\xE2\x80\x9D could not be written: " + err, ui::kMustSee);
      all = false;
      ++i;
      continue;
    }
    fs::path side = file;
    side.replace_extension(".json");
    frame::writeFileAtomic(str(side), sideOf(t.name, t.root));
    fSessionLive = true;
    fLiveTakes.erase(fLiveTakes.begin() + (long)i);
    noteSession();
  }
  return all;
}

}  // namespace fn
