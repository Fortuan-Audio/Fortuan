// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: every edit is on the disk a moment after it was made (edit_safe.h).
#include "files/edit_safe.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "edit_log.h"
#include "files/run_lock.h"
#include "frame/store.h"
#include "json.h"
#include "pf421.h"
#include "song/song.h"

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#elif !defined(__EMSCRIPTEN__)
#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>
#ifdef __APPLE__
#include <pthread/qos.h>
#else
#include <sys/syscall.h>
#endif
#endif

namespace fn::files {
namespace fs = std::filesystem;
using fm::Value;
using frame::Json;
namespace {
using Clock = std::chrono::steady_clock;
constexpr const char *kLog = "edits.log", *kInfo = "song.info", *kBase = "base.421";
constexpr double kGap = 0.1;     // seconds between two entries at least: a drag is a few entries, not hundreds
constexpr double kSync = 2;      // the disk is asked this often to really keep it (as recordings, parts/recsync.inc)
constexpr size_t kGrown = (size_t)16 << 20;  // a file longer than this and than four times its first entry begins again
constexpr int kTries = 3, kKeepDays = 30;

fs::path u8(const std::string& s) { return fs::u8path(s); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
double wall() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }

double asofOf(const std::string& side) {
  bool ok = false;
  const Json j = Json::parse(side, &ok);
  const Json* v = ok ? j.find("asof") : nullptr;
  return v ? v->num(0) : 0;
}

}  // namespace
void calm() {  // after everything else, the sound first of all
#if defined(_WIN32)
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#elif defined(__APPLE__)
  pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#elif defined(__linux__)
  setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
#endif
}
namespace {

FILE* openFile(const fs::path& p, bool fresh) {  // programs started by the app do not get it
#ifdef _WIN32
  return _wfopen(p.c_str(), fresh ? L"wbN" : L"abN");
#else
  return std::fopen(p.c_str(), fresh ? "wbe" : "abe");
#endif
}
bool toDisk(FILE* f) {
  if (std::fflush(f)) return false;
#ifdef _WIN32
  return _commit(_fileno(f)) == 0;
#elif defined(__APPLE__)
  return fcntl(fileno(f), F_FULLFSYNC) == 0 || fsync(fileno(f)) == 0;
#else
  return fsync(fileno(f)) == 0;
#endif
}

Value texts(const std::vector<std::string>& L) {
  std::vector<Value> v;
  for (auto& s : L) v.push_back(Value::str(s));
  return fm::makeArr(std::move(v));
}
}  // namespace

// ---------------------------------------------------------------- writing
struct EditSafe::Work {
  struct Sound { std::string part; std::shared_ptr<const std::string> bytes; };  // part: "audio/<id>.flac", or kBase
  struct Item {
    std::string kept;
    bool done = false;                 // the song is on the disk another way
    Value song, view, sounds;          // sounds: their entries for the file's list
    std::string name, path;
    std::vector<std::string> takes;
    std::vector<Sound> fresh;
    double at = 0;                     // when the app handed it over
  };
  // ---- the app's side
  Item last;                                                 // what was handed over last
  size_t lastParts = 0;
  std::set<std::string> noted;                               // the songs (keepId) that have edits here
  std::map<std::string, std::set<std::string>> has;          // by keepId: the sounds the kept copy has, or that were handed over
  bool again = false;                                        // something could not be written: hand it over once more
  // ---- between the two
  std::mutex m;
  std::condition_variable wake, idle;
  std::deque<Item> todo;
  bool stop = false, busy = false, failed = false;
  std::string trouble;
  bool said = false;
  // ---- the thread's side
  std::string root, run;
  RunLock lock;
  struct Journal { std::string dir, kept; FILE* f = nullptr; Value state; uint32_t n = 0; size_t size = 0, first = 0; };
  std::map<std::string, std::vector<Sound>> owed;             // by keepId: handed over, not on the disk yet
  std::unique_ptr<Journal> now;
  std::vector<std::pair<std::string, std::string>> dirs;     // keepId, folder
  int made = 0;
  bool unsynced = false;
  Clock::time_point synced{}, wrote{};
  std::thread thread;

  ~Work() {
    { std::lock_guard<std::mutex> g(m); stop = true; }
    wake.notify_all();
    if (thread.joinable()) thread.join();
  }

  void put(Item i) {
    {
      std::lock_guard<std::mutex> g(m);
      if (i.done) todo.erase(std::remove_if(todo.begin(), todo.end(), [&](const Item& t) { return t.kept == i.kept; }), todo.end());
      else if (!todo.empty() && todo.back().kept == i.kept && !todo.back().done) {  // only the newest state counts; the sounds of both
        std::vector<Sound> f = std::move(todo.back().fresh);
        f.insert(f.end(), i.fresh.begin(), i.fresh.end());
        i.fresh = std::move(f);
        todo.pop_back();
      }
      todo.push_back(std::move(i));
    }
    if (!thread.joinable()) thread = std::thread([this] { loop(); });
    wake.notify_all();
  }

  void loop() {
    calm();
    std::unique_lock<std::mutex> g(m);
    const auto secs = [](double s) { return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(s)); };
    for (;;) {
      auto some = [&] { return stop || !todo.empty(); };
      if (unsynced) wake.wait_until(g, synced + secs(kSync), some);
      else wake.wait(g, some);
      if (!todo.empty()) {
        if (!todo.front().done) wake.wait_until(g, wrote + secs(kGap), [&] { return stop; });
        if (todo.empty()) continue;  // (it was saved meanwhile)
        Item i = std::move(todo.front());
        todo.pop_front();
        busy = true;
        g.unlock();
        std::string why;
        const bool ok = i.done ? (remove(i.kept), true) : write(i, why);
        i = Item();                  // old states go here, not on the app's thread
        wrote = Clock::now();
        g.lock();
        busy = false;
        if (ok) failed = said = false;
        else { failed = true; if (!said) trouble = why; said = true; }
        if (todo.empty()) idle.notify_all();
      }
      if (unsynced && (stop || Clock::now() >= synced + secs(kSync))) {
        g.unlock();
        if (now && now->f) toDisk(now->f);
        unsynced = false;
        synced = Clock::now();
        g.lock();
      }
      if (stop && todo.empty()) break;
    }
    g.unlock();
    close();
    std::error_code ec;
    if (!run.empty() && dirs.empty()) fs::remove_all(u8(run), ec);  // one with edits in it stays for the next start
  }

  void close() {
    if (now && now->f) std::fclose(now->f);
    now.reset();
    unsynced = false;
  }
  void remove(const std::string& kept) {
    if (now && now->kept == kept) close();
    owed.erase(kept);
    std::error_code ec;
    for (auto it = dirs.begin(); it != dirs.end();) {
      if (it->first != kept) { ++it; continue; }
      fs::remove_all(u8(it->second), ec);
      it = dirs.erase(it);
    }
  }

  bool begin(const std::string& kept, std::string& why) {
    std::error_code ec;
    if (run.empty()) {
      char id[32];
      std::snprintf(id, sizeof id, "%llx", (long long)(wall() * 1000));
      const fs::path r = u8(root) / id;
      if (!fs::create_directories(r, ec) || !lock.take(r / "lock")) { why = "the settings folder cannot be written"; return false; }
      run = str(r);
    }
    const fs::path dir = u8(run) / std::to_string(++made);
    fs::create_directories(dir, ec);
    if (ec) { why = "the settings folder cannot be written"; return false; }
    now = std::make_unique<Journal>();
    now->dir = str(dir);
    now->kept = kept;
    dirs.push_back({kept, now->dir});
    return true;
  }

  bool write(Item& i, std::string& why) {
    if (now && now->kept != i.kept) close();
    std::vector<Sound>& owes = owed[i.kept];  // (by song: what could not be written waits here while another song is edited)
    owes.insert(owes.end(), i.fresh.begin(), i.fresh.end());
    if (!now && !begin(i.kept, why)) return false;
    Journal& J = *now;
    while (!owes.empty()) {  // a sound first, then the edit that uses it
      const Sound& s = owes.back();
      if (!fm::pf::writeSync(str(u8(J.dir) / u8(fm::pf::baseOf(s.part))), *s.bytes)) { why = "the disk is full, or cannot be written"; return false; }
      owes.pop_back();
    }
    fm::ObjBuilder b;
    b.set(fm::key("kept"), Value::str(i.kept));
    b.set(fm::key("name"), Value::str(i.name));
    b.set(fm::key("path"), Value::str(i.path));
    b.set(fm::key("takes"), texts(i.takes));
    b.set(fm::key("sounds"), i.sounds);
    b.set(fm::key("view"), i.view.isObj() ? i.view : fm::emptyObj());
    b.set(fm::key("song"), i.song);
    b.set(fm::key("at"), Value::num(i.at));
    const Value to = b.build();
    bool ok = true;
    if (J.f && J.n && !(J.size > kGrown && J.size > 4 * J.first)) {
      const std::vector<fm::Op> ops = fm::elog::diff(J.state, to);
      bool same = true;  // but for the time
      for (auto& o : ops) same = same && o.p.size() == 1 && o.p[0] == fm::Seg::key("at");
      if (same) return true;
      const std::string e = fm::elog::entry(J.n, fm::elog::opsText(ops));
      ok = std::fwrite(e.data(), 1, e.size(), J.f) == e.size() && std::fflush(J.f) == 0;
      if (ok) { ++J.n; J.size += e.size(); unsynced = true; }
    } else {  // a new file, or the old one has grown long: the whole song, then its name changes places with the old one
      const fs::path log = u8(J.dir) / kLog, tmp = u8(J.dir) / "edits.new";
      const std::string e = fm::elog::kMagic + fm::elog::entry(0, fm::elog::wholeText(to));
      FILE* f = openFile(tmp, true);
      ok = f && std::fwrite(e.data(), 1, e.size(), f) == e.size() && toDisk(f);
      if (f) ok = std::fclose(f) == 0 && ok;
      if (J.f) std::fclose(J.f);
      J.f = nullptr;
      std::error_code ec;
      if (ok) { fs::rename(tmp, log, ec); ok = !ec; }
      if (ok) J.f = openFile(log, false);
      ok = ok && J.f;
      if (ok) { J.n = 1; J.size = J.first = e.size(); synced = Clock::now(); }
    }
    if (ok) { J.state = to; return true; }
    if (J.f) std::fclose(J.f);  // its end may be half an entry: the next one starts a file of its own, this one stays until then
    J.f = nullptr;
    J.n = 0;
    why = "the disk is full, or cannot be written";
    return false;
  }
};

EditSafe::EditSafe() = default;
EditSafe::~EditSafe() = default;

void EditSafe::note(const song::Song& s, std::vector<std::string> takes) {
  if (fRoot.empty() || s.keepId.empty()) return;
  if (!fWork) { fWork = std::make_unique<Work>(); fWork->root = fRoot; }
  Work& W = *fWork;
  Work::Item& L = W.last;
  { std::lock_guard<std::mutex> g(W.m); W.again = W.failed; }
  const auto& parts = s.newParts();
  if (!W.again && L.kept == s.keepId && L.song.sameNode(s.value()) && L.view.sameNode(s.fileView()) && L.name == s.name && L.path == s.path && L.takes == takes && W.lastParts == parts.size()) return;
  Work::Item i;
  i.kept = s.keepId;
  i.song = s.value();
  i.view = s.fileView();
  i.name = s.name;
  i.path = s.path;
  i.at = wall();
  i.takes = std::move(takes);
  std::set<std::string>& has = W.has[s.keepId];
  std::vector<Value> list;
  for (auto& p : parts) {
    if (!p.audio.isObj()) continue;  // (pictures, recordings that stand by: made again)
    list.push_back(p.audio);
    if (has.insert(p.name).second) i.fresh.push_back({p.name, std::make_shared<const std::string>(p.bytes)});
  }
  i.sounds = fm::makeArr(std::move(list));
  if (has.insert(kBase).second && !s.fileBytes().empty()) {  // sounds that are only in memory: a copy, or a song from elsewhere, that has no file here yet
    std::error_code ec;
    if ((s.path.empty() || !fs::exists(u8(s.path), ec)) && !fs::exists(u8(fSettings) / "autosave" / u8(s.keepId + ".421"), ec))
      i.fresh.push_back({kBase, std::make_shared<const std::string>(s.fileBytes())});
  }
  L = i;
  L.fresh.clear();
  W.lastParts = parts.size();
  W.noted.insert(s.keepId);
  W.put(std::move(i));
}

void EditSafe::done(const song::Song& s) {
  if (!fWork || s.keepId.empty()) return;
  Work& W = *fWork;
  std::set<std::string>& has = W.has[s.keepId];
  for (auto& p : s.newParts()) if (p.audio.isObj()) has.insert(p.name);  // the copy that was written has them
  if (!W.noted.erase(s.keepId)) return;  // nothing was noted since
  if (W.last.kept == s.keepId) W.last = Work::Item();
  Work::Item i;
  i.kept = s.keepId;
  i.done = true;
  W.put(std::move(i));
}

void EditSafe::undone(const song::Song& s) {
  done(s);
  if (fWork && !s.newParts().empty()) fWork->has.erase(s.keepId);
}

std::string EditSafe::trouble() {
  if (!fWork) return "";
  std::lock_guard<std::mutex> g(fWork->m);
  return std::exchange(fWork->trouble, std::string());
}

bool EditSafe::settle(double seconds) {
  if (!fWork) return true;
  std::unique_lock<std::mutex> g(fWork->m);
  return fWork->idle.wait_for(g, std::chrono::duration<double>(seconds), [&] { return fWork->todo.empty() && !fWork->busy; });
}

// ---------------------------------------------------------------- coming back
struct EditSafe::Lost {
  std::string run;
  RunLock lock;                       // so that only one app brings it back
  std::vector<std::string> dirs;      // the oldest first
};

void EditSafe::open(const std::string& settingsDir) {
#ifndef __EMSCRIPTEN__  // the browser preview has no disk to come back to
  if (settingsDir.empty() || !fRoot.empty()) return;
  fSettings = settingsDir;
  fRoot = str(u8(settingsDir) / "edits");
  std::error_code ec;
  std::vector<fs::path> runs;
  for (auto& e : fs::directory_iterator(u8(fRoot), ec)) if (e.is_directory(ec)) runs.push_back(e.path());
  std::sort(runs.begin(), runs.end());
  for (auto& r : runs) {
    auto l = std::make_unique<Lost>();
    if (!l->lock.take(r / "lock")) continue;  // another open app writes there
    l->run = str(r);
    std::vector<std::pair<int, std::string>> d;
    for (auto& e : fs::directory_iterator(r, ec))
      if (e.is_directory(ec) && fs::exists(e.path() / kLog, ec)) d.push_back({std::atoi(str(e.path().filename()).c_str()), str(e.path())});
    std::sort(d.begin(), d.end());
    for (auto& [n, p] : d) l->dirs.push_back(p);
    if (l->dirs.empty()) { l.reset(); fs::remove_all(r, ec); }
    else fLost.push_back(std::move(l));
  }
#endif
}

namespace {
// true: the folder is not needed any more
bool bringBack(const fs::path& dir, const std::string& kept, const Value& all, double at, const fs::path& autosave, bool ours, bool history, int steps, EditSafe::Back& b) {
  std::error_code ec;
  auto when = [&](const fs::path& f) {
    const auto t = fs::last_write_time(f, ec);
    return ec ? 0.0 : wall() - std::chrono::duration<double>(fs::file_time_type::clock::now() - t).count();
  };
  const fs::path file = autosave / u8(kept + ".421");
  const bool copy = fs::exists(file, ec);
  // The copy may have reached the disk after an edit that is not in it (it is written beside a playing song): what counts is when the song
  // was taken hold of, for the copy ("asof" beside it) and for the last edit ("at"). Without them, the times of the files.
  double kept0 = when(file), last = at;
  if (std::string t; copy && frame::readFile(str(autosave / u8(kept + ".json")), &t)) {
    const double asof = asofOf(t), handed = all.get("at").isNum() ? all.get("at").num() : 0;
    if (asof > 0 && handed > 0) kept0 = asof, last = handed;
  }
  if (copy && !ours && kept0 > last) { b.kept.clear(); return true; }  // the whole song was kept after the last edit: the app ended right then
  const bool own = !b.path.empty() && fs::exists(u8(b.path), ec);
  if (own && when(u8(b.path)) > at + 1) {  // its own file was saved again since (another computer): never written over
    b.apart = true;
    b.name += " (unsaved)";
  }
  fm::pf::Song base;
  std::string e2;
  const fs::path source = copy ? file : own ? u8(b.path) : dir / kBase;
  const bool had = fs::exists(source, ec) && fm::pf::open(str(source), base, e2) && base.newer.empty();
  fm::pf::SaveInfo info;
  fm::pf::History hist;
  if (history) {
    if (had) {
      fm::pf::readHistory(base, hist);
      if (base.song.isObj()) hist.undo.push_back({base.song, "Edits before Fortuan stopped", at});
      if ((int)hist.undo.size() > std::max(1, steps)) hist.undo.erase(hist.undo.begin(), hist.undo.end() - std::max(1, steps));
      hist.redo.clear();
    }
    info.history = &hist;
  } else info.noHistory = true;
  info.name = b.name;
  std::set<std::string> there;
  if (had) { const Value A = base.manifest.get("audio"); for (size_t i = 0; i < A.size(); ++i) there.insert(std::string(A.at(i).get("id").str())); }
  const Value sounds = all.get("sounds");
  for (size_t i = 0; i < sounds.size(); ++i) {
    fm::pf::SaveInfo::Part p;
    p.audio = sounds.at(i);
    p.name = std::string(p.audio.get("part").str());
    if (p.name.rfind("audio/", 0) != 0 || there.count(std::string(p.audio.get("id").str()))) continue;
    std::string raw;
    if (!fm::pf::readFile(str(dir / u8(fm::pf::baseOf(p.name))), raw)) continue;  // the clip stays, its sound is not here
    p.bytes = std::move(raw);
    info.parts.push_back(std::move(p));
  }
  if (b.apart) b.path.clear();
  fs::create_directories(autosave, ec);
  fm::pf::PieceCache pieces;
  if (!fm::pf::save(str(file), all.get("song"), all.get("view"), had && !base.isAudiolab ? &base : nullptr, info, pieces, b.error, 0)) return false;
  const Value T = all.get("song").get("tracks");
  size_t clips = 0;
  for (size_t i = 0; i < T.size(); ++i) clips += T.at(i).get("clips").size();
  char text[80];
  std::snprintf(text, sizeof text, "%.0f BPM, %d track%s, %d clip%s", all.get("song").get("bpm").isNum() ? all.get("song").get("bpm").num() : 120.0, (int)T.size(), T.size() == 1 ? "" : "s", (int)clips, clips == 1 ? "" : "s");
  Json j = Json::object();
  j.set("name", b.name).set("path", b.path).set("info", std::string(text));
  if (all.get("at").isNum()) j.set("asof", all.get("at").num());
  if (!frame::writeFileAtomic(str(autosave / u8(kept + ".json")), j.dump(true))) { b.error = "the settings folder cannot be written"; return false; }
  return true;
}
}  // namespace

std::vector<EditSafe::Back> EditSafe::back(bool history, int undoSteps) {
  std::vector<Back> out;
  std::set<std::string> made;  // copies written here: a later folder of the same song goes on from them
  std::error_code ec;
  for (auto& l : fLost) {
    bool all = true;
    for (const std::string& d : l->dirs) {
      const fs::path dir = u8(d), log = dir / kLog;
      Back b;
      // noted before it is tried: if it is what ends the app, it is left alone after the third time
      std::string t;
      int tries = 0;
      if (frame::readFile(str(dir / kInfo), &t)) tries = std::atoi(t.c_str());
      const auto written = fs::last_write_time(log, ec);
      const double age = ec ? 0 : std::chrono::duration<double>(fs::file_time_type::clock::now() - written).count();
      if (tries >= kTries) {
        if (age > kKeepDays * 86400.0) fs::remove_all(dir, ec); else all = false;
        continue;
      }
      fm::pf::writeSync(str(dir / kInfo), std::to_string(tries + 1));
      std::string bytes;
      fm::elog::Read r;
      bool ok = frame::readFile(str(log), &bytes) && fm::elog::read(bytes, r, b.error);
      if (ok) {
        const std::string kept = std::string(r.state.get("kept").str());
        b.kept = kept;
        b.name = std::string(r.state.get("name").str());
        b.path = std::string(r.state.get("path").str());
        b.at = wall() - age;
        const Value T = r.state.get("takes");
        for (size_t i = 0; i < T.size(); ++i) b.takes.push_back(std::string(T.at(i).str()));
        // (a folder cannot send a copy anywhere else than into "autosave")
        if (kept.empty() || kept.find_first_of("/\\") != std::string::npos) { ok = false; b.error = "it does not say which song it is"; }
        else ok = bringBack(dir, kept, r.state, b.at, u8(fSettings) / "autosave", made.count(kept) > 0, history, undoSteps, b);
        if (ok && !b.kept.empty()) made.insert(kept);
      }
      if (ok) fs::remove_all(dir, ec);
      else all = false;
      if (!ok || !b.kept.empty()) out.push_back(std::move(b));
    }
    const std::string run = l->run;
    l.reset();
    if (all) fs::remove_all(u8(run), ec);
  }
  fLost.clear();
  return out;
}

}  // namespace fn::files
