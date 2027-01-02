// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Time Machine's side of the app. When a version is made, going back to one, and the versions inside the
// song file: a .421 carries its versions with it (history/index.json, as the web app wrote it), so they are there on another
// computer too. Each open song's versions are listed under its file, a never-saved one under its autosave name.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>

#include "core/app_core.h"
#include "picker/picker.h"
#include "rest/sound_history.h"
#include "arrange/live_icons.h"
#include "devices/gauge.h"
#include "json.h"
#include "zip.h"

namespace fn {
namespace fs = std::filesystem;
namespace {
double wall() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }
fs::path u8(const std::string& s) { return fs::u8path(s); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }

std::string clockNow() {
  const std::time_t t = std::time(nullptr);
  char b[16];
  std::strftime(b, sizeof b, "%H:%M", std::localtime(&t));
  return b;
}

std::string safeName(std::string s) {
  for (char& c : s) if (std::string("/\\:*?\"<>|").find(c) != std::string::npos || (unsigned char)c < 32) c = '-';
  return s.empty() ? "Song" : s;
}

bool parseVersion(const std::string& data, fm::Value& song) {  // data = the song's file on line one, then the song as text
  const size_t nl = data.find('\n');
  std::string err;
  return nl != std::string::npos && fm::json::read(std::string_view(data).substr(nl + 1), song, err) && song.isObj();
}

// The settings inside the plug-ins (base64, some of several MB) are no part of the song's value. A version names them by their
// hash, song.plugStates = {plug-in's key: hash}, and each different one lies once in the settings folder, in versions/plugs.
struct PlugShelf {
  fs::path dir;
  struct Seen { size_t size = 0, quick = 0; std::string id; };
  std::map<std::string, Seen> seen;  // by plug-in, so an unchanged one is not hashed again
  uint64_t fresh = 0;                // bytes written since the last tidy
  std::string put(const std::string& key, const std::string& st) {
    Seen& k = seen[dir.string() + key];
    if (const size_t q = std::hash<std::string>{}(st); k.id.empty() || k.size != st.size() || k.quick != q) k = {st.size(), q, fm::Sha256::hex(st)};
    const fs::path to = dir / k.id;
    std::error_code ec;
    if (fs::exists(to, ec)) { fs::last_write_time(to, fs::file_time_type::clock::now(), ec); return k.id; }
    std::string z;
    fs::create_directories(dir, ec);
    if (!fm::zip::deflateRaw(st, z, 1) || !frame::writeFileAtomic(str(to), z)) return "";
    fresh += z.size();
    return k.id;
  }
  bool get(const std::string& id, std::string& st) const {
    std::string z;
    if (id.size() != 64 || id.find_first_not_of("0123456789abcdef") != std::string::npos || !frame::readFile(str(dir / id), &z)) return false;
    return fm::zip::inflateRawAny(z, (size_t)1 << 30, st) && fm::Sha256::hex(st) == id;
  }
  // A version puts a new date on what it names: what is older than the oldest version belongs to none. At most 1 GB in all
  void tidy(double oldest) {
    std::error_code ec;
    struct One { fs::path p; double at; uint64_t size; };
    std::vector<One> all;
    uint64_t sum = 0;
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
      std::error_code e;
      const double age = std::chrono::duration<double>(fs::file_time_type::clock::now() - it->last_write_time(e)).count();
      all.push_back({it->path(), wall() - age, (uint64_t)it->file_size(e)});
      sum += all.back().size;
    }
    std::sort(all.begin(), all.end(), [](const One& a, const One& b) { return a.at < b.at; });
    for (auto& o : all) if (o.at < oldest - 60 || sum > (1ull << 30)) { fs::remove(o.p, ec); sum -= o.size; }
    fresh = 0;
  }
};
PlugShelf& shelf() { static PlugShelf s; return s; }

// the song as a version keeps it
fm::Value withPlugs(const song::Song& s) {
  const fm::Value v = s.value();
  fm::ObjBuilder b;
  int n = 0;
  for (const std::string& k : song::Song::plugKeysOf(v))
    if (const std::string st = s.plugState(k); !st.empty())
      if (const std::string id = shelf().put(k, st); !id.empty()) { b.set(fm::key(k), fm::Value::str(id)); ++n; }
  return n ? fm::objWith(v, fm::key("plugStates"), b.build()) : v;
}

// a version back into the song and what its plug-ins were set to; false: it can't be read
bool takeVersion(const std::string& data, fm::Value& song, std::map<std::string, std::string>& plugs) {
  if (!parseVersion(data, song)) return false;
  const fm::Value P = song.get("plugStates");
  if (!P.isObj()) return true;
  for (uint32_t i = 0; i < P.obj()->size(); ++i)
    if (std::string st; P.obj()->valAt(i).isStr() && shelf().get(std::string(P.obj()->valAt(i).str()), st)) plugs[std::string(fm::keyText(P.obj()->keyAt(i)))] = std::move(st);
  song = fm::objWithout(song, fm::key("plugStates"));
  return true;
}

uint64_t editsOf(const song::Song& s) { return s.keepMark(); }  // another number: something for a new version
}  // namespace

void AppCore::wireVersions() {
  shelf().dir = u8(fHost.settingsDir()) / "versions" / "plugs";
  // a kept version = the song's file on the first line, then the song as text (its recordings stay in the file)
  fFrame->snapshotProject = [this]() -> std::string {
    const song::Song* s = fArr->song();
    return s ? s->path + "\n" + fm::json::toText(withPlugs(*s)) : std::string();
  };
  fFrame->restoreProject = [this](const std::string& data, const std::string& label) {
    fm::Value v;
    std::map<std::string, std::string> plugs;
    if (!takeVersion(data, v, plugs)) { fUi.notify("This version could not be read", 3); return; }
    const std::string path = data.substr(0, data.find('\n'));
    if (!fArr->song()) return;
    if (path != fArr->song()->path) {  // a version of another song: that song first
      if (fArr->song()->dirty()) { fUi.notify("Save this song first: the version belongs to another song", 2); return; }
      std::error_code ec;
      if (path.empty() || !fs::exists(u8(path), ec)) { fUi.notify("The song this version belongs to is not there any more", 2); return; }
      if (!openSong(path)) return;
      fFrame->session.project = path;
    }
    fArr->song()->restore(v, "Back to: " + label);
    fArr->song()->takePlugStates(plugs);
    fArr->edited(true);
    fUi.notify("Back to “" + label + "” (Undo returns)", 1);
  };
  fFrame->keepVersion = [this] {
    return keepVersion("manual", "Snapshot " + clockNow());
  };
  fFrame->timeMachineFor = [this] {
    frame::TimeMachineHooks h;
    song::Song* s = fArr->song();
    if (!s) return h;
    takeFileVersions(*s);
    h.song = versionsKey(*s);
    h.name = s->name;
    h.pending = [this] { song::Song* s = fArr->song(); return s && s->dirty() && s->versionSeq != editsOf(*s); };
    h.moved = [this] { fArr->historyButton()->turn(); };
    h.snapNow = [this] { if (fFrame->keepVersion()) fUi.notify("Snapshot saved", 1); };
    h.restore = [this](const frame::Snapshot& v, const std::string& d) { goBack(v, d); };
    h.copy = [this](const frame::Snapshot& v, const std::string& d) { openVersion(v, d); };
    h.findSound = [this](const std::vector<int>& ids, std::function<void(bool, int, const std::string&)> tell) {
      std::vector<rest::SoundHistory::Version> line;
      for (int id : ids)
        line.push_back({id, [this, id](fm::Value& song) {
          std::string d;
          std::map<std::string, std::string> plugs;
          return fFrame->timeMachine.read(id, &d) && takeVersion(d, song, plugs);
        }});
      fSoundHistory->find(std::move(line), [tell](const rest::SoundHistory::Told& t) { tell(t.done, t.id, t.text); });
    };
    h.stopSound = [this] { fSoundHistory->stop(); };
    return h;
  };
  fFrame->timeMachine.fetch = [this](const frame::Snapshot& v, std::string* data) {
    const song::Song* s = fArr->song();
    fm::Value w;
    if (!s || !s->versionSong(v.node, w)) return false;
    *data = s->path + "\n" + fm::json::toText(w);
    return true;
  };
  song::Song::versionsForFile = [this](const song::Song& s, bool saving, fm::pf::History& h) { return versionsForFile(s, saving, h); };
}

std::string AppCore::versionsKey(song::Song& s) { return s.path.empty() ? "unsaved: " + giveKeepId(s) : s.path; }

// another song is on screen; `back` = a tab that was open already
void AppCore::songOpened(bool back) {
  if (fPicker) fPicker->cancel();  // its tracks are another song's
  togetherSong();
  song::Song* s = fArr->song();
  fSnapT = fVersionDue = -1;
  fSeenSeq = fSaveSeq = ~0ull;
  fVersionsOf.clear();
  if (fFiles2 && !fFiles2->safe.lost().empty()) { fTakesDue = true; fHost.callLater(0.1); }
  dev::gauges().clear();  // the measuring devices start again with the song
  fArr->engine().measureReset("*");
  if (!s || s->empty() || !fFrame->prefs.flag("project.timeMachine")) return;
  if (!back && s->versionSeq == ~0ull) { keepVersion("open", ""); return; }
  takeFileVersions(*s);
  fVersionsOf = versionsKey(*s);
  fHadFile = !s->path.empty();
}

void AppCore::versionLeave() {
  song::Song* s = fArr->song();
  if (!s || s->empty() || !s->dirty() || fArr->playing() || fFiles2->taking() || !fFrame->prefs.flag("project.timeMachine")) return;
  if (s->versionSeq != editsOf(*s)) keepVersion("auto", "");
}

void AppCore::takeFileVersions(song::Song& s) {
  if (s.versionsRead) return;
  s.versionsRead = true;
  std::vector<frame::Snapshot> found;
  std::vector<std::string> parents;
  std::string now;
  double nowT = -1;
  for (auto& v : s.fileVersions()) {
    frame::Snapshot q;
    q.node = v.id;
    q.time = v.time;
    q.kind = v.kind == "named" ? "manual" : v.kind == "save" || v.kind == "open" || v.kind == "before" ? v.kind : "auto";
    q.label = !v.label.empty() ? v.label : v.kind == "undo" ? "Undo step" : v.kind == "branch" ? "Undone steps (a branch)" : "";
    q.name = s.name;
    q.fav = v.fav;
    q.stars = v.stars;
    q.tracks = v.tracks; q.clips = v.clips; q.notes = v.notes; q.bpm = v.bpm;
    q.earlier = v.id.rfind("nv-", 0) != 0;
    if (v.now && v.time >= nowT) { now = v.id; nowT = v.time; }
    found.push_back(std::move(q));
    parents.push_back(v.parent);
  }
  if (!found.empty())
    fFrame->timeMachine.takeIn(versionsKey(s), std::move(found), parents, now, frame::TimeMachine::songHash("\n" + fm::json::toText(withPlugs(s))));
}

// the list for the song file, and with `saving` the version this save itself is. True = some data came from the settings folder.
bool AppCore::versionsForFile(const song::Song& cs, bool saving, fm::pf::History& h) {
  song::Song& s = const_cast<song::Song&>(cs);  // only its autosave name may be given here
  fSaveSeq = ~0ull;
  if (!s.versionsRead || !fFrame->prefs.flag("project.timeMachine")) return false;  // the ones in the file stay as they are
  auto& tm = fFrame->timeMachine;
  bool loaded = false;
  std::string head;
  std::map<int, std::string> nodes;
  const auto list = tm.listOf(versionsKey(s));
  for (auto& v : list) nodes[v.id] = v.node;
  h.allVersions = true;
  for (auto& v : list) {
    fm::pf::History::Version o;
    o.id = v.node;
    if (auto up = nodes.find(v.parent); up != nodes.end()) o.parent = up->second;
    o.kind = v.kind == "manual" ? "named" : v.kind;
    o.label = v.label;
    o.time = v.time;
    o.fav = v.fav;
    o.stars = v.stars;
    if (v.head) head = v.node;
    if (s.holdsVersion(v.node)) s.versionSong(v.node, o.root);
    else if (!s.versionInFile(v.node)) {
      std::string data;
      if (v.away || !tm.read(v.id, &data) || !parseVersion(data, o.root)) o.root = fm::Value();
      else loaded = true;
    }
    h.versions.push_back(std::move(o));
  }
  if (saving && &s == fArr->song() && s.versionSeq != editsOf(s)) {
    fm::pf::History::Version o;
    fSaveTime = wall();
    fSaveSeq = editsOf(s);
    char b[32];
    std::snprintf(b, sizeof b, "nv-%llx-save", (unsigned long long)(fSaveTime * 1000));
    o.id = fSaveNode = b;
    o.parent = head;
    o.kind = "save";
    o.time = fSaveTime;
    o.root = withPlugs(s);
    h.versions.push_back(std::move(o));
  }
  return loaded;
}

// a save without the history (Settings > Project): versions that are only in the old file get their own copy first
void AppCore::versionsOutOfFile() {
  song::Song* s = fArr->song();
  if (!s || song::Song::undoInFile || !s->versionsRead) return;
  auto& tm = fFrame->timeMachine;
  for (auto& v : tm.listOf(versionsKey(*s))) {
    std::string data;
    if (v.away && tm.read(v.id, &data)) tm.store(v.id, data);
  }
}

// one more version of the open song (nothing new when it did not change since the last one)
bool AppCore::keepVersion(const std::string& kind, const std::string& label) {
  song::Song* s = fArr->song();
  if (!s || s->empty()) return false;
  frame::Snapshot v;
  v.kind = kind;
  v.label = label;
  takeFileVersions(*s);
  v.song = fVersionsOf = versionsKey(*s);
  fHadFile = !s->path.empty();
  v.name = s->name;
  v.tracks = (int)s->tracks.size();
  v.bpm = s->bpm;
  for (auto& t : s->tracks)
    for (auto& c : t.clips) { ++v.clips; v.notes += (int)c.notes.size(); }
  const uint64_t seq = editsOf(*s);
  double at = wall();
  if (kind == "save" && fSaveSeq == seq) { v.node = fSaveNode; at = fSaveTime; }  // this one is in the file already
  fSaveSeq = ~0ull;
  const frame::Snapshot k = fFrame->timeMachine.add(v, fFrame->snapshotProject(), at);
  if (!k.node.empty() && !s->versionInFile(k.node)) s->holdVersion(k.node, withPlugs(*s));
  static bool sTidied = false;  // once a start, and after many new ones
  if (shelf().fresh > (64u << 20) || !sTidied) { sTidied = true; double oldest = wall(); for (auto& q : fFrame->timeMachine.list()) oldest = std::min(oldest, q.time); shelf().tidy(oldest); }
  fSnapT = -1;
  s->versionSeq = seq;
  return !k.node.empty();  // false: it could not be written
}

// a version some seconds after the last change, or 45 s into a long run of changes (the web app's rule); never while it
// plays or records: writing a big song takes a moment
void AppCore::versionTick() {
  fVersionDue = -1;
  song::Song* s = fArr->song();
  if (fTabBusy || !s || s->empty() || !s->dirty() || !fFrame->prefs.flag("project.timeMachine")) return;
  const double t = fUi.now();
  const uint64_t seq = editsOf(*s);
  if (seq == s->versionSeq) { fSnapT = -1; return; }
  if (seq != fSeenSeq) {
    fSeenSeq = seq;
    fSeenT = t;
    if (fSnapT < 0) fSnapT = t;
  }
  if (!fArr->playing() && !fFiles2->taking() && (t - fSeenT >= 5 || t - fSnapT >= 45)) keepVersion("auto", "");
  else fVersionDue = t + 5;
}

// back to a version: the present is kept first, the version becomes the one the song is at, and the next change forks
void AppCore::goBack(const frame::Snapshot& v, const std::string& data) {
  song::Song* s = fArr->song();
  fm::Value w;
  std::map<std::string, std::string> plugs;
  if (!s || !takeVersion(data, w, plugs)) { fUi.notify("This version could not be read", 3); return; }
  keepVersion("before", "Before going back");
  s->restore(w, "Back to: " + (v.label.empty() ? std::string("an earlier version") : v.label));
  s->takePlugStates(plugs);
  fArr->edited(true);
  fFrame->timeMachine.setHead(v.id);
  s->versionSeq = fSeenSeq = editsOf(*s);
  const std::time_t t = (std::time_t)v.time;
  char b[32];
  std::strftime(b, sizeof b, "%a %H:%M", std::localtime(&t));
  fUi.notify("Went back to " + std::string(b) + ". Your newer work is still in the Time Machine", 1);
}

// a version as a song file of its own, beside the song (in the settings folder while the song has no file), then opened
void AppCore::openVersion(const frame::Snapshot& v, const std::string& data) {
  song::Song* s = fArr->song();
  fm::Value w;
  std::string err;
  std::map<std::string, std::string> plugs;
  if (!s || !takeVersion(data, w, plugs)) { fUi.notify("This version could not be read", 3); return; }
  const std::time_t t = (std::time_t)v.time;
  char b[32];
  std::strftime(b, sizeof b, " %d %b %H.%M", std::localtime(&t));
  std::error_code ec;
  fs::path dir = s->path.empty() ? u8(fHost.settingsDir()) / "versions" : u8(s->path).parent_path();
  fs::create_directories(dir, ec);
  const std::string stem = safeName(v.name.empty() ? s->name : v.name) + b;
  fs::path to = dir / u8(stem + ".421");
  for (int n = 2; fs::exists(to, ec); ++n) to = dir / u8(stem + " " + std::to_string(n) + ".421");
  if (!s->saveCopyOf(w, str(to), err)) { fUi.notify("Version could not be written: " + err, 3); return; }
  if (openSong(str(to))) {
    song::Song* o = fArr->song();
    o->takePlugStates(plugs);
    if (o->dirty()) o->save("", err);  // the copy was written with what the plug-ins are set to now
    fFrame->session.project = str(to);
    fUi.notify("Opened that version as a song of its own: " + str(to.filename()), 1);
  }
}

}  // namespace fn
