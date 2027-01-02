// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Every edit is kept, also while the song plays (files/edit_safe.h, model/edit_log.h):
//  - what changed between two songs, written down and read again, gives the second song; a file cut off or damaged anywhere
//    gives the state before that place, never a wrong one;
//  - the app is killed while it plays and is edited: the next start has the edits, their sounds and one Undo step before them;
//  - a file that was saved elsewhere since is never written over, and nothing comes back after a save.
//  - killed in the middle of a show: one press goes on at that bar or part, in Live and at that place of the set (core/show_place.h).
// fortuan_native_edit_safe_test --out <folder> [--only log|app|show]. (--edit and --show <folder> are the apps that get killed.)
#include <algorithm>
#include <random>

#include "core/set_list.h"
#include "core/show_place.h"
#include "edit_log.h"
#include "killed_app.h"

namespace {
using fm::Value;
std::string text(const Value& v) { return fm::json::toText(v); }
std::string bytesOf(const std::string& p) { std::string b; readFile(p, &b); return b; }
int filesIn(const std::string& dir, const std::string& name) {
  int n = 0;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) n += it->path().filename() == name;
  return n;
}

// ---- the file
struct Maker {
  std::mt19937 g{421};
  int r(int n) { return (int)(g() % (unsigned)n); }
  Value any(int depth) {
    switch (depth <= 0 ? r(4) : r(7)) {
      case 0: return Value::num(r(1000) / 7.0);
      case 1: return Value::boolean(r(2));
      case 2: return Value::str(std::string("t\"\n\xC3\xA9") + std::to_string(r(99)));
      case 3: return Value();
      case 4: case 5: { fm::ObjBuilder b; for (int i = r(5); i >= 0; --i) b.set(fm::key(r(9) ? std::string(1, (char)('a' + r(9))) : std::to_string(r(12))), any(depth - 1)); return b.build(); }
      default: { std::vector<Value> v; for (int i = r(7); i > 0; --i) v.push_back(any(depth - 1)); return fm::makeArr(std::move(v)); }
    }
  }
  Value changed(const Value& v, int depth) {
    if (v.isObj() && v.size()) {
      const fm::KeyId k = v.obj()->keyAt((uint32_t)r((int)v.size()));
      switch (r(6)) {
        case 0: return fm::objWithout(v, k);
        case 1: return fm::objWith(v, fm::key(std::string(1, (char)('a' + r(20)))), any(2));
        default: return fm::objWith(v, k, changed(v.get(fm::keyText(k)), depth + 1));
      }
    }
    if (v.isArr() && v.size()) {
      const size_t i = (size_t)r((int)v.size());
      switch (r(5)) {
        case 0: return fm::arrRemoved(v, i);
        case 1: return fm::arrInserted(v, i, any(2));
        case 2: { std::vector<Value> x; for (size_t k = v.size(); k-- > 0;) x.push_back(v.at(k)); return fm::makeArr(std::move(x)); }
        default: return fm::arrWith(v, i, changed(v.at(i), depth + 1));
      }
    }
    return any(2);
  }
};

void logChecks() {
  Maker m;
  int wrong = 0, unread = 0;
  for (int run = 0; run < 60; ++run) {
    Value v = fm::objWith(m.any(4), fm::key("a"), m.any(4));
    std::string file = fm::elog::kMagic + fm::elog::entry(0, fm::elog::wholeText(v));
    std::vector<std::string> states{text(v)};
    std::vector<size_t> ends{file.size()};
    for (uint32_t i = 1; i <= 40; ++i) {
      Value to = v;
      for (int k = m.r(4); k >= 0; --k) to = m.changed(to, 0);
      if (!to.isObj()) continue;
      const auto ops = fm::elog::diff(v, to);
      if (ops.empty()) continue;
      file += fm::elog::entry((uint32_t)states.size(), fm::elog::opsText(ops));
      states.push_back(text(to));
      ends.push_back(file.size());
      v = to;
    }
    fm::elog::Read r;
    std::string err;
    if (!fm::elog::read(file, r, err) || r.cut || r.entries != states.size()) ++unread;
    else if (text(r.state) != states.back()) ++wrong;
    for (int k = 0; k < 60; ++k) {  // cut off, or one byte wrong: the state before that place, exactly
      std::string bad = file;
      const size_t at = 4 + (size_t)m.r((int)file.size() - 4);
      if (k % 2) bad.resize(at); else bad[at] = (char)(bad[at] ^ (1 << m.r(8)));
      const size_t whole = (size_t)(std::upper_bound(ends.begin(), ends.end(), at) - ends.begin());
      const bool ok = fm::elog::read(bad, r, err);
      if (ok != (whole > 0) || (ok && (r.entries != whole || text(r.state) != states[whole - 1]))) ++wrong;
    }
  }
  check(!unread, "2,400 random changes are read again (" + std::to_string(unread) + " files not)");
  check(!wrong, "cut off or damaged anywhere: the state before that place (" + std::to_string(wrong) + " wrong)");
  std::vector<Value> notes;
  for (int i = 0; i < 5000; ++i) { fm::ObjBuilder b; b.set(fm::key("s"), Value::num(i)); b.set(fm::key("p"), Value::num(60)); notes.push_back(b.build()); }
  const Value a = fm::makeArr(std::move(notes)), b = fm::arrInserted(a, 2500, Value::num(1)), c = fm::arrWith(a, 9, fm::objWith(a.at(9), fm::key("p"), Value::num(61)));
  check(fm::elog::opsText(fm::elog::diff(a, b)).size() < 60 && fm::elog::opsText(fm::elog::diff(a, c)).size() < 60, "one of 5,000 notes is a line, not the list");
}

// ---- the app that dies while it plays
int editUntilKilled(const std::string& dir, bool saved) {
  const bool blocked = fs::exists(dir + "/blocked");  // the folder for the edits cannot be made until the sounds are in the song
  if (blocked) std::ofstream(dir + "/edits") << "a file in its place";
  Rig r;
  r.start(dir);
  r.app->newSong("", 90);
  auto* A = r.app->arrangement();
  if (!r.loaded()) return 3;
  r.run(0.3);
  std::vector<float> L(48000), R(48000);
  for (size_t i = 0; i < L.size(); ++i) L[i] = R[i] = 0.2f * (float)std::sin(i * 0.05);
  std::string err;
  auto sound = [&](const char* name, double beat) {
    const std::string buf = A->song()->addAudio(L, R, 48000, err);
    A->song()->addAudioTrack((int)A->song()->tracks.size() - 1, name, buf, beat, name, "Add sound");
    A->edited();
    return buf;
  };
  sound("Before", 0);
  std::ofstream(dir + "/before", std::ios::binary) << text(A->song()->value());
  if (saved && !A->song()->save(dir + "/Tour.421", err)) return 2;
  // a recording that ended: it is in the song, and its files are still there
  A->selTrack = -1;
  r.app->frame().cmds.run("transport.record");
  if (!r.until(5, [&] { return r.app->fileServices().recording() && A->playing(); })) return 4;
  r.run(1.5);
  r.app->frame().cmds.run("transport.record");
  if (!r.until(8, [&] { return !r.app->fileServices().taking(); })) return 6;
  A->play(0);
  if (!r.until(5, [&] { return A->playing(); })) return 7;
  const std::string buf = sound("While it plays", 4);
  A->song()->renameTrack(0, "First name");
  A->edited();
  if (blocked) {
    r.app->noteEditsNow();
    r.app->fileServices().edits.settle(5);
    if (fs::is_directory(dir + "/edits")) return 14;
    fs::remove(dir + "/edits");
  }
  double worst = 0, sum = 0;
  for (int i = 0; i < 200; ++i) {  // a drag
    A->song()->moveClips({{A->song()->tracks.back().clips[0].id, 4 + i * 0.05, -1}}, false, true);
    const auto t0 = std::chrono::steady_clock::now();
    r.app->noteEditsNow();
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    worst = std::max(worst, us); sum += us;
    if (i % 4 == 0) { A->edited(false); r.run(0.01); }
  }
  A->song()->endGesture();
  A->edited();
  if (fs::exists(dir + "/undone")) {  // all the way back to what the file has, then forward again: every sound must be written once more
    while (A->song()->dirty() && !A->song()->undoLabel().empty()) { A->song()->undo(); A->edited(); }
    if (A->song()->dirty()) return 12;
    r.app->noteEditsNow();
    if (!r.app->fileServices().edits.settle(5) || filesIn(dir + "/edits", "edits.log")) return 13;
    while (!A->song()->redoLabel().empty()) { A->song()->redo(); A->edited(); }
  }
  const bool slow = fs::exists(dir + "/slow");  // the last edit is made while a whole copy is being written beside the song
  if (slow) {
    r.app->beside().slowS = 1;
    if (!r.app->keepBeside(*A->song())) return 10;
  }
  A->song()->renameTrack(0, "Last name \xE2\x99\xAA");
  A->edited();
  if (!A->playing()) return 8;
  if (!r.app->fileServices().edits.settle(5)) return 9;
  if (slow && (!r.app->beside().busy() || !r.until(8, [&] { return !r.app->beside().busy(); }) || !A->playing())) return 11;
  if (slow) r.run(0.2);
  std::printf("     handing over an edit: %.0f us, at most %.0f us\n", sum / 200, worst);
  std::ofstream(dir + "/sound", std::ios::binary) << buf;
  std::ofstream(dir + "/song", std::ios::binary) << text(A->song()->value());
  std::ofstream(dir + "/now") << "playing";
  r.run(30);
  return 5;  // nobody killed it
}

void killed(const std::string& exe, const std::string& out, const std::string& kind) {
  const bool saved = kind != "new";
  const std::string dir = out + "/killed-" + kind;
  const std::string what = kind == "saved" ? "A saved song: " : kind == "new" ? "A song that was never saved: " : kind == "torn" ? "The last entry half written: " : kind == "undone" ? "Undone to the saved song and redone: " : kind == "blocked" ? "The folder could not be written at first: " : kind == "slow" ? "An edit while a copy is written: " : kind == "beside" ? "A copy that landed after the last edits: " : "Its file saved elsewhere since: ";
  fs::create_directories(dir);
  if (kind == "slow" || kind == "undone" || kind == "blocked") std::ofstream(dir + "/" + kind) << "1";
  Other app;
#ifndef _WIN32
  app.exe = exe;
  bool dead = !app.start(dir, saved, "--edit");
#else
  (void)exe;
  bool dead = !app.start(dir, saved, L"--edit");
#endif
  int code = 0;
  for (int i = 0; i < 600 && !fs::exists(dir + "/now") && !dead; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); dead = app.ended(code); }
  check(!dead && fs::exists(dir + "/now"), what + "it plays and is edited" + (dead ? " (it ended with " + std::to_string(code) + ")" : ""));
  if (dead) return;
  app.kill();
  if (kind == "slow") check(fs::exists(dir + "/autosave") && !fs::is_empty(dir + "/autosave"), what + "the copy reached its place after it");
  else check(!fs::exists(dir + "/autosave"), what + "no autosave was made while it played");
  std::string log;
  for (auto& e : fs::recursive_directory_iterator(dir + "/edits")) if (e.path().filename() == "edits.log") log = e.path().string();
  check(!log.empty(), what + "its edits lie in the settings folder");
  if (log.empty()) return;
  {
    fm::elog::Read r;
    std::string err;
    fm::elog::read(bytesOf(log), r, err);
    std::printf("     %u entries, %.1f KB\n", r.entries, fs::file_size(log) / 1024.0);
    check(r.entries > (kind == "undone" ? 0 : 2) && r.entries < 60, what + "a drag of 200 steps is a few entries");
  }
  std::string want = bytesOf(dir + "/song");
  if (kind == "torn") fs::resize_file(log, fs::file_size(log) - 7);
  if (kind == "beside") {  // a whole copy was still being written when the last edits were made, and reached its place after them
    fm::elog::Read r;
    std::string err;
    fm::elog::read(bytesOf(log), r, err);
    const std::string id(r.state.get("kept").str());
    auto copyAt = [&](const std::string& to, double off) {
      fs::create_directories(to + "/autosave");
      fs::copy_file(dir + "/Tour.421", to + "/autosave/" + id + ".421", fs::copy_options::overwrite_existing);
      fs::last_write_time(to + "/autosave/" + id + ".421", fs::file_time_type::clock::now() + std::chrono::seconds(5));
      char j[160];
      std::snprintf(j, sizeof j, "{\"name\":\"Tour\",\"asof\":%.3f}", r.state.get("at").num() + off);
      std::ofstream(to + "/autosave/" + id + ".json") << j;
    };
    const std::string other = dir + "-after";  // the other way round: the copy has them all
    fs::create_directories(other);
    fs::copy(dir + "/edits", other + "/edits", fs::copy_options::recursive);
    copyAt(other, 0.5);
    const std::string was = bytesOf(other + "/autosave/" + id + ".421");
    files::EditSafe e;
    e.open(other);
    check(e.lost() && e.back(true, 20).empty() && bytesOf(other + "/autosave/" + id + ".421") == was && !filesIn(other + "/edits", "edits.log"), what + "a copy taken after the last edit stays as it is");
    copyAt(dir, -0.5);
  }
  const std::string tour = dir + "/Tour.421", tourWas = saved ? bytesOf(tour) : "";
  if (kind == "elsewhere") fs::last_write_time(tour, fs::file_time_type::clock::now() + std::chrono::seconds(30));
  {
    Rig r;
    r.start(dir, true);
    const bool asked = r.until(3, [&] { return r.named("Start normally") != nullptr; });
    check(asked, what + "it asks how to start");
    r.run(0.3);
    if (asked) r.click(r.named("Start normally"));
    auto* A = r.app->arrangement();
    check(r.until(20, [&] { return A->song() && A->song()->tracks.size() >= 3; }) && r.loaded(), what + "the song is back");
    song::Song* s = A->song();
    if (!s || s->tracks.size() < 3) return;
    r.run(0.5);
    if (kind == "torn") check(s->tracks[0].name == "First name", what + "everything but that entry: " + s->tracks[0].name);
    else check(text(s->value()) == want, what + "exactly as it was when the app was killed");
    check(s->path == (kind != "new" && kind != "elsewhere" ? tour : ""), what + "its file: \"" + s->path + "\"");
    check(s->dirty(), what + "it counts as not saved");
    check(!saved || bytesOf(tour) == tourWas, what + "the file itself is untouched");
    std::string err;
    std::vector<float> L, R;
    double rate = 0;
    const std::string buf = bytesOf(dir + "/sound"), wav = s->wavPath(buf);
    check(s->audio.count(buf) && song::decodeSound(s->soundBytes(buf), s->audio.at(buf), L, R, rate, err) && L.size() == 48000 && std::fabs(L[1000] - 0.2 * std::sin(50.0)) < 1e-4, what + "the sound added while it played is there " + err);
    int heard = 0;
    for (auto& t : s->tracks) for (auto& c : t.clips) heard += s->audio.count(c.buf) > 0;
    check(heard == 3 && r.app->fileServices().safe.lost().empty(), what + "three sounds, the recording among them once (" + std::to_string(heard) + ")");
    check(r.named("is back, with every edit up to") != nullptr, what + "a note says so");
    if (saved) {
      check(s->undoLabel() == "Edits before Fortuan stopped", what + "Undo leads before them: " + s->undoLabel());
      s->undo();
      Value before;
      fm::json::read(bytesOf(dir + "/before"), before, err);
      if (kind == "slow") {  // to the whole copy, and with the steps in that copy on to the file's own song
        check(s->tracks[0].name == "First name" && s->tracks.size() >= 5, what + "to the song as the copy has it");
        for (int i = 0; i < 20 && !fm::equal(s->value(), before) && !s->undoLabel().empty(); ++i) s->undo();
      }
      const bool same = fm::equal(s->value(), before);
      check(same, what + "and gives the file's own song");
      if (!same) std::printf("     %s\n     %s\n", text(s->value()).c_str(), text(before).c_str());
      while (!s->redoLabel().empty()) s->redo();
    }
    A->edited();
    check(s->save(dir + "/Kept.421", err), what + "it is saved " + err);
    r.app->fileServices().edits.settle(5);
    check(!filesIn(dir + "/edits", "edits.log"), what + "then its edits go");
  }
  Rig r;
  r.start(dir);
  check(!r.app->fileServices().edits.lost() && r.app->fileServices().safe.lost().empty(), what + "and nothing comes back twice");
}
// ---- the app that dies in the middle of a show. The folder's "kind": live | bar | stopped
Json placeIn(const std::string& dir) { return Json::parse(bytesOf(dir + "/playing.json")); }
bool saysPlaying(const std::string& dir) { const Json j = placeIn(dir); const Json* p = j.find("playing"); return p && p->boolean(); }

int showUntilKilled(const std::string& dir) {
  const std::string kind = bytesOf(dir + "/kind");
  Rig r;
  r.start(dir, true);
  if (!r.until(20, [&] { return r.app->frame().startupComplete(); })) return 2;
  r.run(0.3);
  for (View* l : r.app->ui().layers()) r.app->ui().closeLayer(l);
  r.app->newSong("", 240);
  auto* A = r.app->arrangement();
  if (!r.loaded()) return 3;
  std::vector<float> L(48000, 0.1f), R(48000, 0.1f);
  std::string err;
  const std::string buf = A->song()->addAudio(L, R, 48000, err);
  A->song()->addAudioTrack(0, "Keys", buf, 0, "Keys", "Add sound");
  for (int i = 0; i < 3; ++i) A->song()->addSection(std::vector<const char*>{"Intro", "Verse", "Chorus"}[(size_t)i], i * 16, 16);
  A->edited();
  if (kind == "live") {
    if (!A->song()->save(dir + "/Tour.421", err)) return 4;
    SetList& S = r.app->setList();
    S.newSet("Tonight");
    S.add({dir + "/Tour.421", dir + "/Tour.421"});
    S.here(S.set(), 1);
    A->livePlay().setOn(true, 16);
  } else r.app->frame().prefs.set("general.restoreSession", Json(false));
  A->play(kind == "live" ? 16 : 20);
  if (!r.until(5, [&] { return A->playing() && saysPlaying(dir); })) return 5;
  r.run(3);  // it is written again while the song goes on
  if (kind == "stopped") { A->stop(); if (!r.until(5, [&] { return !saysPlaying(dir); })) return 6; }
  r.app->showPlace().settle();
  r.app->fileServices().edits.settle(5);
  std::ofstream(dir + "/now") << "playing";
  r.run(30);
  return 7;
}

void showGoesOn(const std::string& exe, const std::string& out, const std::string& kind) {
  const std::string dir = out + "/show-" + kind, what = kind == "live" ? "Live, a set: " : kind == "bar" ? "A song that was never saved: " : kind == "other" ? "Another start: " : "A song that stood still: ";
  fs::create_directories(dir);
  std::ofstream(dir + "/kind") << (kind == "other" ? "bar" : kind);
  Other app;
#ifndef _WIN32
  app.exe = exe;
  bool dead = !app.start(dir, true, "--show");
#else
  (void)exe;
  bool dead = !app.start(dir, true, L"--show");
#endif
  int code = 0;
  for (int i = 0; i < 600 && !fs::exists(dir + "/now") && !dead; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); dead = app.ended(code); }
  check(!dead && fs::exists(dir + "/now"), what + "it was on" + (dead ? " (it ended with " + std::to_string(code) + ")" : ""));
  if (dead) return;
  app.kill();
  const Json was = placeIn(dir);
  const int bar = (int)was.getNum("bar");
  Rig r;
  r.start(dir, true);
  auto* A = r.app->arrangement();
  r.until(3, [&] { return r.named("Start normally") || r.named("Continue at"); });
  View* go = r.named("Continue at");
  if (kind == "stopped") { check(!go && r.named("Start normally"), what + "nothing to go on with, the usual question"); return; }
  check(go && go->describe().find(kind == "live" ? "Continue at Verse" : "Continue at Bar " + std::to_string(bar)) != std::string::npos, what + (go ? go->describe() : "no offer"));
  if (!go) return;
  check(!A->playing(), what + "nothing plays before the press");
  if (kind == "other") {
    r.click(r.named("Other ways to start"));
    check(r.until(3, [&] { return r.named("Start normally") != nullptr; }), what + "then the usual question");
    r.click(r.named("Start normally"));
    check(r.until(20, [&] { return r.app->frame().startupComplete(); }), what + "and the usual start");
    r.run(1);
    r.app->showPlace().settle();
    check(!A->playing() && !saysPlaying(dir), what + "nothing plays, and it is not offered again");
    return;
  }
  const double t0 = r.now();
  KeyEvent k;
  k.key = Key::Enter; k.down = true;
  r.app->key(k);
  check(r.until(20, [&] { return A->playing(); }), what + "Enter: it plays");
  std::printf("     %.2f s after the press\n", r.now() - t0);
  r.run(0.3);
  const song::Song* s = A->song();
  const double beat = A->beatNow();
  check(s && s->sections.size() == 3 && s->tracks.size() == 2, what + "the song is that one");
  if (kind == "live") {
    check(A->livePlay().on() && A->livePlay().part() == was.get("part") && beat >= 16 && beat < 32, what + "in Live, in the same part, beat " + std::to_string(beat));
    check(r.app->setList().now() == 1 && r.app->setList().names()[(size_t)r.app->setList().set()] == "Tonight", what + "at its place in the set");
  } else {
    check(s && std::fabs(beat - (bar - 1) * 4) < 4, what + "at the start of bar " + std::to_string(bar) + ", beat " + std::to_string(beat));
  }
  check(!r.app->ui().dialogOpen(), what + "nothing opened over it");
  A->stop();
  r.app->showPlace().settle();
  check(r.until(5, [&] { return !saysPlaying(dir); }), what + "Stop: nothing to go on with any more");
}
}  // namespace

int main(int argc, char** argv) {
  std::string only, out = "edit-safe-out", edit, show;
  bool saved = false;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string a = argv[i];
    if (a == "--out") out = argv[i + 1];
    if (a == "--edit") edit = argv[i + 1];
    if (a == "--show") show = argv[i + 1];
    if (a == "--only") only = argv[i + 1];
    if (a == "--saved") saved = argv[i + 1][0] == '1';
  }
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  env("AL_NULL_INPUT_TONE", "440");
  if ((only.empty() || only == "log") && edit.empty() && show.empty()) logChecks();
  if (only == "log") { std::printf("%d failed\n", gFails); return gFails ? 1 : 0; }
  song::useThalamus();
  if (!edit.empty()) return editUntilKilled(edit, saved);
  if (!show.empty()) return showUntilKilled(show);
  out = fs::absolute(out).string();
  fs::remove_all(out);
  fs::create_directories(out);
  for (const char* k : {"saved", "new", "torn", "elsewhere", "beside", "slow", "undone", "blocked"}) if (only != "show") killed(argv[0], out, k);
  for (const char* k : {"live", "bar", "other", "stopped"}) if (only != "app") showGoesOn(argv[0], out, k);
  std::printf("%d failed\n", gFails);
  return gFails ? 1 : 0;
}
