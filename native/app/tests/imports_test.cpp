// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: projects of other programs. The test writes a small Ableton Live Set of its own (the way Live 12 writes
// one: gzip of XML) with a recording beside it, opens it and looks at every part of the song that comes out.
//   fortuan_native_imports_test --out DIR          (exit 0 = every check passed)
//   fortuan_native_imports_test --sets DIR [--save DIR]   reads every project under DIR and says what it found (a tool:
//                                                  --save writes each as a .421)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "imports/als_read.h"
#include "imports/bitwig_read.h"
#include "imports/build.h"
#include "imports/flp_read.h"
#include "imports/rpp_read.h"
#include "imports/s1_read.h"
#include "imports/translate.h"
#include "json.h"
#include "song/engine.h"
#include "song/song.h"
#include "../../dsp/al_fade.h"
#include "../../dsp/al_mix.h"
#include "tests/als_fixture.h"
#include "zip.h"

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
bool nearly(double a, double b, double eps = 1e-3) { return std::fabs(a - b) <= eps; }

using alsfix::writeGzip;

const Value* at(const Value& v, const char* k) { return v.isObj() ? v.find(std::string_view(k)) : nullptr; }
double num(const Value& v, const char* k, double d = 0) { const Value* x = at(v, k); return x && x->isNum() ? x->num() : d; }
std::string str(const Value& v, const char* k) { const Value* x = at(v, k); return x && x->isStr() ? std::string(x->str()) : ""; }
size_t count(const Value& v, const char* k) { const Value* x = at(v, k); return x && x->isArr() ? x->size() : 0; }

int ownSet(const fs::path& out) {
  const fs::path dir = out / "Test Project";
  const std::string file = alsfix::project(dir);

  check(imports::isForeign(file) && imports::foreignApp(file) == "Ableton Live", "an .als is a project of Ableton Live");
  check(!imports::isForeign((dir / "song.421").string()), "a .421 is not");

  imports::Project p;
  std::string err;
  check(imports::readForeign(file, p, err), "the set reads" + (err.empty() ? "" : ": " + err));
  check(p.app == "Ableton Live 12.2.7", "it says which Live wrote it");
  check(p.tracks.size() == 4, "four tracks: " + std::to_string(p.tracks.size()));
  if (p.tracks.size() != 4) return 1;
  check(p.tracks[0].kind == imports::FTrack::Midi && p.tracks[0].name == "Keys" && nearly(p.tracks[0].vol, 0.5) && nearly(p.tracks[0].pan, -0.25), "the MIDI track with its level and pan");
  check(p.tracks[2].parent == 1 && p.tracks[1].kind == imports::FTrack::Group, "the recording's track sits in the group");
  check(p.tracks[3].kind == imports::FTrack::Return, "the return comes last");
  check(p.tracks[0].sends.size() == 1 && nearly(p.tracks[0].sends[0], 0.5) && p.tracks[2].sends[0] == 0, "sends: half open, and Live's lowest value is closed");
  check(p.tracks[0].clips.size() == 1 && p.tracks[0].clips[0].notes.size() == 4, "the clip's four notes");
  check(p.tracks[0].devices.size() == 3 && p.tracks[0].devices[0].kind == "ableton:Eq8", "three devices, EQ Eight first");
  check(nearly(p.tracks[0].devices[0].value("Bands.0/ParameterA/Freq", 0), 1000), "a device's numbers under the file's names");
  check(p.tracks[2].clips.size() == 2 && !p.tracks[2].clips[0].file.empty() && p.tracks[2].clips[1].file.empty(), "one recording found beside the set, one not there");
  check(nearly(p.bpm, 120) && p.tempo.size() == 2 && nearly(p.tempo.back().bpm, 100), "tempo 120, then 100");
  check(p.sigs.size() == 1 && p.sigs[0].n == 3 && p.sigs[0].d == 4 && nearly(p.sigs[0].b, 32), "3/4 from beat 32");
  check(p.markers.size() == 2 && p.markers[0].name == "Intro" && p.markers[1].name == "Verse", "locators in order");

  imports::Project q;
  check(imports::readForeign(file, q, err, false) && q.tracks.size() == 4 && q.tracks[0].clips[0].notes.empty(), "the quick read lists the tracks without their notes");

  imports::Report rep;
  auto s = imports::openForeign(file, rep, err);
  check(s != nullptr, "the set opens as a song" + (err.empty() ? "" : ": " + err));
  if (!s) return 1;
  const Value& v = s->value();
  {
    std::string js;
    fm::json::write(js, v);
    std::ofstream(out / "song.json", std::ios::binary) << js;
  }
  check(nearly(num(v, "bpm"), 120), "song tempo");
  const Value* T = at(v, "tracks");
  check(T && T->size() == 4, "four tracks in the song");
  if (!T || T->size() != 4) return 1;
  const Value& keys = T->at(0);
  const Value& band = T->at(1);
  const Value& tone = T->at(2);
  const Value& ret = T->at(3);
  check(str(keys, "kind") == "inst" && str(band, "kind") == "group" && str(tone, "kind") == "audio" && str(ret, "kind") == "return", "their kinds");
  check(str(tone, "grp") == str(band, "id") && !str(band, "id").empty(), "the group holds the recording's track");
  check(nearly(num(keys, "vol"), 0.5) && nearly(num(keys, "pan"), -0.25) && nearly(num(tone, "pan"), 0.5), "levels and pans");
  {
    const Value* sd = at(keys, "sends");
    const Value* g = sd && sd->isObj() ? sd->find(str(ret, "id")) : nullptr;
    check(g && g->isNum() && nearly(g->num(), 0.5), "the send goes to the return");
  }
  // the looped clip: 8 beats of a 4 beat loop = two rounds
  {
    const Value* C = at(keys, "clips");
    check(C && C->size() == 2, "the looped clip is two rounds: " + std::to_string(C ? C->size() : 0));
    if (C && C->size() == 2) {
      check(nearly(num(C->at(0), "start"), 4) && nearly(num(C->at(0), "len"), 4) && nearly(num(C->at(1), "start"), 8), "at beats 4 and 8");
      check(count(C->at(0), "notes") == 4 && count(C->at(1), "notes") == 4, "each with its four notes");
      const Value* n = at(C->at(0), "notes");
      if (n && n->size() == 4) check(at(n->at(3), "m") && !at(n->at(0), "m"), "the note switched off in Live is muted here");
      if (n && n->size()) check(nearly(num(n->at(0), "p"), 60) && nearly(num(n->at(0), "l"), 1) && nearly(num(n->at(0), "v"), 100.0 / 127, 0.01), "a note's key, length and velocity");
    }
  }
  // devices
  {
    const Value* fx = at(keys, "fx");
    check(fx && fx->size() == 2, "two effects (the third has no counterpart): " + std::to_string(fx ? fx->size() : 0));
    if (fx && fx->size() == 2) {
      check(str(fx->at(0), "type") == "eq" && str(fx->at(1), "type") == "comp", "Pro EQ and Compressor");
      const Value* pp = at(fx->at(0), "p");
      const Value* bands = pp ? at(*pp, "bands") : nullptr;
      bool bell = false;
      if (bands && bands->isArr())
        for (size_t i = 0; i < bands->size(); ++i)
          if (nearly(num(bands->at(i), "f"), 1000, 0.5) && nearly(num(bands->at(i), "g"), 6, 0.01) && nearly(num(bands->at(i), "q"), 2, 0.01)) bell = true;
      check(bell, "the EQ's bell: 1 kHz, +6 dB, Q 2");
      const Value* cp = at(fx->at(1), "p");
      std::string js;
      if (cp) fm::json::write(js, *cp);
      std::printf("     compressor: %s\n", js.c_str());
    }
    check(rep.left.count("Corpus") == 1, "the report names the device left out");
    check(rep.close.count("EQ Eight") + rep.same.count("EQ Eight") == 1, "and the ones that came along");
  }
  // the recording
  {
    const Value* C = at(tone, "clips");
    check(C && C->size() == 1, "the found recording is a clip, the missing one is not: " + std::to_string(C ? C->size() : 0));
    if (C && C->size() == 1) {
      const Value& c = C->at(0);
      check(nearly(num(c, "start"), 8) && nearly(num(c, "len"), 3) && nearly(num(c, "off"), 1), "its place, length and start inside");
      check(nearly(num(c, "gain"), -6.02, 0.05), "its gain in dB");
      check(nearly(num(c, "fi"), 0.5), "its fade in");
      const Value* w = at(c, "warp");
      check(w && w->isObj() && str(*w, "mode") == "cx", "warped, Complex");
      const auto pts = song::Song::warpPts(w ? *w : Value());
      check(pts.size() >= 2 && nearly(pts.back().b - pts.front().b, 4 * (pts.back().s - pts.front().s), 0.01), "the warp markers: one second of sound over four beats");
    }
    check(rep.soundsMissing == 1 && rep.missing.size() == 1 && rep.missing[0] == "gone.wav", "the report names the missing sound");
  }
  // automation, tempo, the rest
  {
    const Value* pa = at(v, "pauto");
    const std::string pid = "t:" + str(keys, "id") + ":vol";
    const Value* lane = pa && pa->isObj() ? pa->find(pid) : nullptr;
    check(lane && lane->isArr() && lane->size() >= 3, "volume automation on the track");
    if (lane && lane->isArr() && lane->size() >= 3) check(num(lane->at(0), "v") < num(lane->at(lane->size() - 1), "v") && nearly(num(lane->at(lane->size() - 1), "b"), 16), "it rises to beat 16");
    const Value* tp = at(v, "tempo");
    check(tp && tp->isArr() && tp->size() >= 1 && nearly(num(tp->at(tp->size() - 1), "bpm"), 100) && nearly(num(tp->at(tp->size() - 1), "b"), 16), "the tempo change at beat 16");
    const Value* sg = at(v, "sigs");
    check(sg && sg->isArr() && sg->size() == 1 && nearly(num(sg->at(0), "n"), 3), "3/4 later in the song");
    check(count(v, "markers") == 2, "two markers");
  }
  const Value* rfx = at(ret, "fx");
  check(rfx && rfx->size() == 1 && str(rfx->at(0), "type") == "hall", "the return's Reverb");
  std::printf("     report:\n");
  for (auto& l : rep.lines()) std::printf("       %s\n", l.c_str());

  // as a song file: saved, opened again, everything still there; asked twice, made once
  const std::string made = imports::toSongFile(file, err);
  check(!made.empty() && fs::exists(fs::u8path(made)), "the set as a song file" + (err.empty() ? "" : ": " + err));
  check(imports::toSongFile(file, err) == made, "made once for the same set");
  if (!made.empty()) {
    song::Song again;
    check(again.open(made, err), "that file opens");
    const Value* T2 = at(again.value(), "tracks");
    check(T2 && T2->size() == 4 && count(T2->at(2), "clips") == 1 && count(T2->at(0), "fx") == 2, "with its tracks, the recording and the effects");
  }

  // files that are not sets
  {
    std::ofstream(dir / "broken.als", std::ios::binary) << "not a set at all";
    imports::Project b;
    std::string e;
    const bool r1 = imports::readForeign((dir / "broken.als").string(), b, e);
    check(!r1 && !e.empty(), "a broken file is refused with a reason: " + e);
    writeGzip(dir / "other.als", "<?xml version=\"1.0\"?><Ableton><GroupDevicePreset/></Ableton>");
    e.clear();
    const bool r2 = imports::readForeign((dir / "other.als").string(), b, e);
    check(!r2 && !e.empty(), "a file without a Live Set too: " + e);
  }
  return 0;
}

// a small project saved by Bitwig Studio 6 (tests/data): five tracks, notes, two recordings that are not beside it
int bitwigProject() {
  const std::string file = (fs::u8path(FN_SOURCE_DIR) / "tests/data/truth.bwproject").string();
  check(imports::isForeign(file) && imports::foreignApp(file) == "Bitwig Studio", "a .bwproject is a project of Bitwig Studio");
  imports::Project p;
  std::string err;
  check(imports::readForeign(file, p, err), "it reads" + (err.empty() ? "" : ": " + err));
  size_t clips = 0, notes = 0, autos = 0;
  for (auto& t : p.tracks) { clips += t.clips.size(); autos += t.autos.size(); for (auto& c : t.clips) notes += c.notes.size(); }
  check(p.tracks.size() == 5 && clips == 5 && notes == 8 && autos == 1, "5 tracks, 5 clips, 8 notes, 1 automation lane: " + std::to_string(p.tracks.size()) + ", " + std::to_string(clips) + ", " + std::to_string(notes) + ", " + std::to_string(autos));
  check(p.panLaw == 1 && p.sameLevel, "it pans as Bitwig does, and is as loud");
  imports::Built b;
  check(imports::build(p, b, err) && b.song.get("panLaw").isArr() && b.report.notesN == 17, "and a song is made from it, its loops played out: 17 notes, " + std::to_string(b.report.notesN));
  return 0;
}

// a small project as REAPER writes it: two tracks in a folder, notes, a volume line, a pan
int reaperProject() {
  const fs::path f = fs::temp_directory_path() / "fn-imports-rpr.rpp";
  std::ofstream(f, std::ios::binary) << R"RPP(<REAPER_PROJECT 0.1 "7.30/macOS-arm64" 1798615585
  TEMPO 128 4 4
  MASTER_VOLUME 1 0 -1 -1 1
  <TRACK
    NAME Drums
    VOLPAN 0.5 0 -1 -1 1
    MUTESOLO 0 0 0
    ISBUS 1 1
  >
  <TRACK
    NAME Kick
    VOLPAN 1 -0.5 -1 -1 1
    MUTESOLO 0 0 0
    ISBUS 2 -1
    <VOLENV2
      ACT 1 -1
      PT 0 1 0
      PT 2 0.5 0
    >
    <ITEM
      POSITION 0
      LENGTH 1.875
      LOOP 0
      MUTE 0 0
      NAME Beat
      VOLPAN 1 0 1 -1
      <SOURCE MIDI
        HASDATA 1 960 QN
        E 0 90 24 64
        E 480 80 24 00
        E 480 90 26 50
        E 480 80 26 00
        E 2400 b0 7b 00
      >
    >
  >
>
)RPP";
  check(imports::isForeign(f.string()) && imports::foreignApp(f.string()) == "REAPER", "a .rpp is a project of REAPER");
  imports::Project p;
  std::string err;
  const bool ok = imports::readForeign(f.string(), p, err);
  check(ok, "it reads" + (err.empty() ? "" : ": " + err));
  size_t clips = 0, notes = 0, autos = 0;
  for (auto& t : p.tracks) { clips += t.clips.size(); autos += t.autos.size(); for (auto& c : t.clips) notes += c.notes.size(); }
  check(p.tracks.size() == 2 && clips == 1 && notes == 2 && autos == 1, "2 tracks, 1 clip, 2 notes, 1 automation lane: " + std::to_string(p.tracks.size()) + ", " + std::to_string(clips) + ", " + std::to_string(notes) + ", " + std::to_string(autos));
  check(p.panLaw == 2 && p.sameLevel, "it pans as REAPER does, and is as loud");
  imports::Built b;
  check(imports::build(p, b, err) && nearly(b.song.get("bpm").num(), 128, 1e-9), "and a song is made from it, at its tempo");
  std::error_code ec;
  fs::remove(f, ec);
  return 0;
}

// FL Studio, Studio One and Pro Tools: small public projects (tests/data/imports)
void otherPrograms() {
  struct Want { const char* file; const char* app; size_t tracks, clips, notes; };
  const Want all[] = {{"pyflp.flp", "FL Studio", 13, 64, 192}, {"ccprobe.song", "Studio One", 1, 1, 1}, {"TestPTX.ptx", "Pro Tools", 6, 6, 29}, {"goodplaylists2.ptf", "Pro Tools", 4, 13, 0}};
  for (const Want& w : all) {
    const std::string file = (fs::u8path(FN_SOURCE_DIR) / "tests/data/imports" / w.file).string();
    check(imports::isForeign(file) && imports::foreignApp(file) == w.app, std::string(w.file) + " is a project of " + w.app);
    imports::Project p;
    std::string err;
    const bool ok = imports::readForeign(file, p, err);
    check(ok, std::string(w.file) + " reads" + (err.empty() ? "" : ": " + err));
    size_t clips = 0, notes = 0;
    for (auto& t : p.tracks) { clips += t.clips.size(); for (auto& c : t.clips) notes += c.notes.size(); }
    std::printf("%s: %s, %.2f bpm, %zu tracks, %zu clips, %zu notes\n", w.file, p.app.c_str(), p.bpm, p.tracks.size(), clips, notes);
    check(p.tracks.size() == w.tracks && clips == w.clips && notes == w.notes, std::string(w.file) + ": tracks, clips and notes");
    imports::Built b;
    check(ok && imports::build(p, b, err), std::string(w.file) + ": a song is made from it");
    imports::Report rep;
    check(imports::openForeign(file, rep, err) != nullptr, std::string(w.file) + " opens" + (err.empty() ? "" : ": " + err));
    for (auto& l : rep.lines()) std::printf("  %s\n", l.c_str());
  }
}

// a Studio One song with a recording, an effect channel and a send, written here: the public one holds a single note
// FL Studio: the parts of a project made here byte by byte, as FL 21 lays them out
void flStudio(const std::string& dir) {
  std::string ev;
  auto num = [&](int id, uint32_t v, int n) { ev += (char)id; for (int i = 0; i < n; ++i) ev += (char)(v >> (8 * i)); };
  auto blob = [&](int id, const std::string& b) {
    ev += (char)id;
    size_t n = b.size();
    do { ev += (char)((n & 127) | (n > 127 ? 128 : 0)); n >>= 7; } while (n);
    ev += b;
  };
  auto le = [](uint64_t v, int n) { std::string o; for (int i = 0; i < n; ++i) o += (char)(v >> (8 * i)); return o; };
  auto real = [&](double v) { uint64_t u; std::memcpy(&u, &v, 8); return le(u, 8); };
  auto text = [](const std::string& t) { std::string o; for (char c : t) { o += c; o += '\0'; } return o + std::string(2, '\0'); };
  blob(199, std::string("21.0.3") + '\0');
  num(156, 120000, 4);
  // the automation channel 1 turns the VST3's second parameter and the bus's level
  auto link = [&](int from, int param, int dest) { blob(227, le(0, 2) + le(from, 2) + le(0, 4) + le(param, 2) + le(dest, 2) + le(8, 4) + le(469, 4)); };
  link(1, 0x8001, 0);
  link(2, 0x1fc0, 0x2000 + (2 << 6));
  // channel 0: a wrapped VST3 with settings, into insert 1
  num(64, 0, 2);
  num(21, 2, 1);
  num(22, 1, 1);
  blob(201, text("Fruity Wrapper"));
  auto record = [&](int id, const std::string& v) { return le(id, 4) + le(v.size(), 8) + v; };
  std::string state = le(1, 4) + le(1, 4) + le(0x40, 8) + le(1, 4) + std::string(60, '\0');
  state += record(3, "SOUND") + record(2, "WINDOW") + record(4, le(2, 4) + le(111, 4) + le(222, 4));
  const std::string guid("XTSVsfsXserum\0\0\0", 16);
  blob(213, le(10, 4) + record(52, guid) + record(53, state) + record(54, "Serum"));
  // two automation channels: from 0 up to 1 over four beats
  for (int a : {1, 2}) {
    num(64, a, 2);
    num(21, 5, 1);
    blob(219, le(0, 4) + le(12800, 4) + le(0, 4));
    std::string env = le(1, 4) + le(64, 4) + std::string(1, '\0') + le(4, 4) + le(3, 4) + le(2, 4);
    env += real(0) + real(0) + le(0, 8) + real(4) + real(1) + le(0, 8);
    blob(234, env);
  }
  num(65, 1, 2);
  std::string note(24, '\0');
  note[8] = 96;
  note[12] = 60;
  note[21] = 100;
  blob(224, note);
  // the playlist: the pattern and both automation clips, from beat 4, 4 beats long
  num(99, 0, 2);
  std::string pl;
  for (int index : {20481, 1, 2}) {
    std::string item = le(384, 4) + le(20480, 2) + le(index, 2) + le(384, 4) + le(498, 2) + std::string(10, '\0') + le(0xffffffffu, 4) + le(0xffffffffu, 4);
    pl += item + std::string(60 - item.size(), '\0');
  }
  blob(233, pl);
  // mixer: the Master, insert 1 (goes to insert 2), insert 2 (a bus with an EQ)
  auto insert = [&](const std::string& name, int to, bool eq) {
    blob(236, "");
    blob(204, text(name));
    if (eq) {
      blob(201, text("Fruity Parametric EQ 2"));
      std::string st = le(8, 4);
      for (int i = 0; i < 36; ++i) st += le(i == 2 ? 600 : i == 9 ? 32768 : i == 23 ? 6 : i == 16 ? 25412 : 0, 4);
      blob(213, st);
      num(98, 0, 2);
    }
    std::string route(3, '\0');
    if (to >= 0) route[to] = 1;
    blob(235, route);
    num(147, 0, 4);
  };
  insert("Master", -1, false);
  insert("Synth", 2, false);
  insert("Bus", 0, true);
  std::string d = "FLhd";
  d.append("\x06\0\0\0\0\0\x03\0\x60\0", 10);
  d += "FLdt" + le(ev.size(), 4) + ev;
  const fs::path f = fs::u8path(dir) / "made.flp";
  std::ofstream(f, std::ios::binary) << d;
  imports::Project p;
  std::string err;
  const bool ok = imports::readFlStudio(f.string(), p, err);
  check(ok && p.tracks.size() == 2 && p.tracks[0].kind == imports::FTrack::Group && p.tracks[0].name == "Bus" && p.tracks[1].parent == 0,
        "FL Studio: an insert that goes to another is a track in that bus's group " + err);
  if (!ok || p.tracks.size() != 2) return;
  const imports::FTrack &bus = p.tracks[0], &synth = p.tracks[1];
  const imports::FDevice* vst = synth.devices.empty() ? nullptr : &synth.devices[0];
  check(vst && vst->plugFormat == "vst3" && vst->plugId == "56535458" "66735873" "736572756D000000" && vst->plugState == "SOUND" && vst->plugControl == "WINDOW",
        "FL Studio: a VST3 has its class id in the usual order and its settings: " + (vst ? vst->plugId : std::string()));
  const auto knob = vst && !synth.autos.empty() ? vst->knob.find(synth.autos[0].target) : std::map<std::string, std::string>::const_iterator();
  check(vst && synth.autos.size() == 1 && knob != vst->knob.end() && knob->second == "p222",
        "FL Studio: automation of a plug-in's second knob reaches that parameter's id");
  check(synth.autos.size() == 1 && synth.autos[0].pts.size() >= 2 && synth.autos[0].pts.front().b == 4 && synth.autos[0].pts.back().b == 8 &&
            synth.autos[0].pts.front().v == 0 && synth.autos[0].pts.back().v == 1,
        "FL Studio: an automation clip's curve lies where the clip lies");
  check(bus.autos.size() == 1 && bus.autos[0].target == "vol" && bus.autos[0].pts.back().v > 1.8, "FL Studio: mixer level automation reaches the bus");
  check(bus.devices.size() == 1 && bus.devices[0].value("Band.2/Level") == 6 && bus.devices[0].value("Band.2/Type") == 6, "FL Studio: the EQ's bands are read");
  imports::Built b;
  check(imports::build(p, b, err) && b.report.autos >= 1, "FL Studio: a song is made with the bus's automation lane (the plug-in is not installed here) " + err);
}

void studioOneAudio(const std::string& dir) {
  const fs::path at = fs::u8path(dir) / "s1";
  std::error_code ec;
  fs::create_directories(at, ec);
  std::ofstream(at / "beat.wav", std::ios::binary) << "RIFF";  // only its name matters here
  const std::string song = "\xEF\xBB\xBF<?xml version=\"1.0\"?><Song><Attributes x:id=\"Root\"><Attributes x:id=\"timeContext\"><TempoMap x:id=\"tempoMap\">"
      "<TempoMapSegment start=\"0\" tempo=\"0.4\"/></TempoMap></Attributes><List x:id=\"Tracks\"><MediaTrack mediaType=\"Audio\" name=\"Drums\" color=\"FF112233\">"
      "<UID x:id=\"channelID\" uid=\"{A}\"/><List x:id=\"Events\"><AudioEvent clipID=\"{W}\" start=\"4\" length=\"0.8\" offset=\"0.4\" timeFormat=\"0\"/></List></MediaTrack></List></Attributes></Song>";
  const std::string pool = "<MediaPool><Attributes x:id=\"rootFolder\"><AudioClip mediaID=\"{W}\"><Url x:id=\"path\" url=\"file:///gone/beat.wav\"/></AudioClip></Attributes></MediaPool>";
  const std::string mixer = "<AudioMixer><Attributes x:id=\"channels\"><ChannelGroup name=\"AudioTrack\"><AudioTrackChannel gain=\"0.5\" pan=\"0.75\"><UID x:id=\"uniqueID\" uid=\"{A}\"/>"
      "<Attributes x:id=\"Sends\"><Attributes name=\"Send01\" level=\"0.25\" prefader=\"1\"><Connection x:id=\"destination\" objectID=\"{F}/Input\"/></Attributes></Attributes>"
      "</AudioTrackChannel></ChannelGroup><ChannelGroup name=\"AudioEffect\"><AudioEffectChannel gain=\"1\" label=\"Room\"><UID x:id=\"uniqueID\" uid=\"{F}\"/></AudioEffectChannel></ChannelGroup></Attributes></AudioMixer>";
  fm::zip::Writer w;
  w.add("Song/song.xml", song, true);
  w.add("Song/mediapool.xml", pool, true);
  w.add("Devices/audiomixer.xml", mixer, false);
  w.finish();
  const std::string file = (at / "made.song").string();
  std::ofstream(file, std::ios::binary) << w.take();
  imports::Project p;
  std::string err;
  const bool ok = imports::readForeign(file, p, err);
  check(ok && p.tracks.size() == 2 && nearly(p.bpm, 150, 1e-9), "a Studio One song with an effect channel: 2 tracks at 150 bpm " + err);
  if (!ok || p.tracks.size() != 2 || p.tracks[0].clips.size() != 1 || p.tracks[0].sends.size() != 1) { check(false, "its clip and send"); return; }
  const imports::FTrack& t = p.tracks[0];
  const imports::FClip& c = t.clips[0];
  check(nearly(c.start, 4, 1e-9) && nearly(c.len, 2, 1e-9) && nearly(c.off, 1, 1e-9) && !c.file.empty(), "seconds become beats, the recording is found beside the song");
  check(nearly(t.vol, 0.5, 1e-9) && nearly(t.pan, 0.5, 1e-9) && nearly(t.sends[0], 0.25, 1e-9) && t.sendPre[0] && t.color == 0xff112233u, "level, pan, send and colour");
}

// ---- damaged and unfriendly files: no crash, no number that is not a number, no memory without end, nothing read
// from beside the project by a name that should be a plain file name.
void be32(std::string& o, uint32_t v) { for (int i = 3; i >= 0; --i) o.push_back((char)(v >> (8 * i))); }
// Bitwig's tree: an object is its class, then (key, type, value) until the key 0
std::string bwObj(const std::string& fields, uint32_t cls = 2) { std::string o; be32(o, cls); o += fields; be32(o, 0); return o; }
std::string bwF(uint32_t key, int type, const std::string& v) { std::string o; be32(o, key); o.push_back((char)type); return o + v; }
std::string bwInt(uint32_t key, int v) { return bwF(key, 0x01, std::string(1, (char)v)); }
std::string bwDouble(uint32_t key, double v) { uint64_t x; std::memcpy(&x, &v, 8); std::string b; be32(b, (uint32_t)(x >> 32)); be32(b, (uint32_t)x); return bwF(key, 0x07, b); }
std::string bwText(uint32_t key, const std::string& t) { std::string b; be32(b, (uint32_t)t.size()); return bwF(key, 0x08, b + t); }
std::string bwO(uint32_t key, const std::string& fields) { return bwF(key, 0x09, bwObj(fields)); }
std::string bwList(uint32_t key, const std::vector<std::string>& each) { std::string b; for (auto& f : each) b += bwObj(f); be32(b, 3); return bwF(key, 0x12, b); }
// a project with one track that holds one clip
void bwProject(const fs::path& to, const std::string& clip, const std::string& more, bool audio = false) {
  std::string end;
  be32(end, 3);
  const std::string track = bwInt(2343, audio ? 1 : 0) + bwO(11256, bwO(11662, bwF(543, 0x12, clip + end)));
  std::string d = "BtWg" + std::string(42, '0');
  d.replace(16, 8, "0000002e");
  d += bwObj(bwO(400, more) + bwO(1245, bwList(1246, {track})));
  std::ofstream(to, std::ios::binary) << d;
}
std::string bwClip(const std::string& lines, double len, uint32_t cls) {
  return bwObj(bwDouble(687, 0) + bwDouble(38, len) + bwO(10985, bwO(4329, bwO(1180, lines))), cls);
}

void setHome(const std::string& to) {
#ifdef _WIN32
  _putenv_s("HOME", to.c_str());
#else
  setenv("HOME", to.c_str(), 1);
#endif
}

void damagedFiles(const std::string& out) {
  const fs::path at = fs::u8path(out) / "damaged", proj = at / "project";
  std::error_code ec;
  fs::remove_all(at, ec);
  fs::create_directories(proj / "samples", ec);
  fs::create_directories(at / "home/Documents/Image-Line/FL Studio", ec);
  std::ofstream(at / "secret.wav", std::ios::binary) << "RIFF";
  const double nan = std::nan(""), inf = std::numeric_limits<double>::infinity();
  imports::Project p;
  std::string err;

  // Bitwig: numbers that are not numbers
  {
    const std::string note1 = bwDouble(687, nan) + bwDouble(38, 1), note2 = bwDouble(687, 1) + bwDouble(38, inf);
    const std::string lines = bwList(6347, {bwInt(238, 60) + bwList(543, {note1, note2})});
    const fs::path f = proj / "nan.bwproject";
    bwProject(f, bwClip(lines, 4, 2), bwO(529, bwDouble(712, nan)) + bwO(10972, bwList(543, {bwDouble(687, nan), bwDouble(687, inf)})));
    const bool ok = imports::readBitwig(f.string(), p, err);
    bool finite = std::isfinite(p.bpm);
    for (auto& m : p.markers) finite = finite && std::isfinite(m.b);
    size_t notes = 0;
    for (auto& t : p.tracks) for (auto& c : t.clips) for (auto& n : c.notes) { ++notes; finite = finite && std::isfinite(n.s) && std::isfinite(n.l); }
    check(ok && p.tracks.size() == 1 && p.tracks[0].kind == imports::FTrack::Midi &&
              notes == 2 && p.markers.size() == 2 && finite && p.bpm == 120,
          "a Bitwig project with NaN and infinity imports both notes and both markers with finite values " + err);
  }
  // Bitwig: a recording whose name walks out of the project
  {
    const std::string file = bwO(4766, bwText(1298, "../secret.wav"));
    const std::string ev = bwDouble(687, 0) + bwDouble(38, 4) + bwO(648, bwO(525, bwO(1204, file)));
    const fs::path f = proj / "walk.bwproject";
    bwProject(f, bwClip(bwList(6347, {bwList(543, {ev})}), 4, 238), "", true);
    const bool ok = imports::readBitwig(f.string(), p, err);
    const bool one = ok && !p.tracks.empty() && p.tracks[0].clips.size() == 1;
    check(one && p.tracks[0].clips[0].file.empty() && p.tracks[0].clips[0].fileName == "secret.wav", "a sound's name cannot walk out of a Bitwig project");
  }
  // FL Studio: a %folder% path that walks out of that folder
  {
    setHome((at / "home").string());
    std::string ev;
    auto word = [&](int id, int v) { ev.push_back((char)id); ev.push_back((char)v); ev.push_back(0); };
    auto blob = [&](int id, const std::string& s) { ev.push_back((char)id); ev.push_back((char)s.size()); ev += s; };
    word(64, 0);
    blob(196, std::string("%x%/../../../../secret.wav") + '\0');
    word(65, 1);
    std::string note(24, '\0');
    note[8] = 96;
    note[12] = 60;
    note[21] = 100;
    blob(224, note);
    std::string d = "FLhd";
    d.append("\x06\0\0\0\0\0\x01\0\x60\0", 10);
    d += "FLdt";
    for (int i = 0; i < 4; ++i) d.push_back((char)(ev.size() >> (8 * i)));
    d += ev;
    const fs::path f = proj / "walk.flp";
    std::ofstream(f, std::ios::binary) << d;
    const bool ok = imports::readFlStudio(f.string(), p, err);
    std::string got = "no sampler";
    for (auto& t : p.tracks) for (auto& dev : t.devices) for (auto& s : dev.samples) got = s.file;
    check(ok && got.empty(), "a %folder% path of FL Studio cannot walk out of that folder: '" + got + "' " + err);
  }
  // Studio One: a length that is not a number, and a notes file of endless tiny entries
  {
    auto song = [&](const std::string& musicx) {
      fm::zip::Writer w;
      w.add("Song/song.xml", "<?xml version=\"1.0\"?><Song><Attributes x:id=\"Root\"><List x:id=\"Tracks\"><MediaTrack mediaType=\"Music\" name=\"K\">"
            "<List x:id=\"Events\"><MusicPart clipID=\"{M}\" start=\"0\" length=\"4\"/></List></MediaTrack></List></Attributes></Song>", true);
      w.add("Song/mediapool.xml", "<MediaPool><MusicClip mediaID=\"{M}\"><Url x:id=\"dataPath\" url=\"media:///Performances/a.musicx\"/></MusicClip></MediaPool>", true);
      w.add("Performances/a.musicx", musicx, true);
      w.finish();
      const fs::path f = proj / "bad.song";
      std::ofstream(f, std::ios::binary) << w.take();
      return imports::readStudioOne(f.string(), p, err);
    };
    const auto notes = [&] { size_t n = 0; for (auto& t : p.tracks) for (auto& c : t.clips) n += c.notes.size(); return n; };
    const auto reportedDamage = [&] {
      return std::find(p.notes.begin(), p.notes.end(), "part of a damaged performance") != p.notes.end();
    };
    const std::string real = std::string("{i\x06" "events[{i\x05" "pitchi<}");
    check(song(real + "]}") && p.tracks.size() == 1 && notes() == 1 && !reportedDamage(),
          "a Studio One read replaces the previous project with its own track and note");
    const char nanLength[] = "]i\x01" "aSd\x7f\xc0\0\0}";
    check(song(real + std::string(nanLength, sizeof nanLength - 1)) && notes() == 1 && reportedDamage(),
          "a Studio One text whose length is NaN is reported while earlier notes are kept");
    check(song(real + std::string(5000000, 'T') + "]}") && notes() == 0, "a Studio One notes file with millions of entries is left out");
  }
  // files far larger than any project of that kind: refused before they are read into memory
  {
    auto huge = [&](const fs::path& f, const std::string& head, uint64_t size) {
      std::ofstream(f, std::ios::binary) << head;
      fs::resize_file(f, size, ec);  // sparse: takes no room on disk
    };
    const fs::path rpp = proj / "huge.rpp";
    huge(rpp, "<REAPER_PROJECT 0.1\n  <TRACK\n  >\n>\n", 600ull << 20);
    check(!imports::readReaper(rpp.string(), p, err) && err == "is too big", "a 600 MB .rpp is refused: " + err);
    const fs::path als = proj / "huge.als";
    huge(als, "<?xml version=\"1.0\"?><Ableton/>", 600ull << 20);
    std::string xml;
    check(!imports::abletonXml(als.string(), xml, err) && err == "is too big", "a 600 MB .als is refused: " + err);
    const fs::path bw = proj / "huge.bwproject";
    bwProject(bw, bwClip("", 4, 2), "");
    fs::resize_file(bw, 600ull << 20, ec);
    check(!imports::readBitwig(bw.string(), p, err) && err == "is too big", "a 600 MB .bwproject is refused: " + err);
    fs::remove(rpp, ec);
    fs::remove(als, ec);
    fs::remove(bw, ec);
  }
  // two threads turning Simplers into Samplers at once (the window and Together): run under -fsanitize=thread
  {
    imports::FDevice d;
    d.kind = "ableton:OriginalSimpler";
    d.name = "Simpler";
    d.instrument = true;
    imports::FSample s;
    s.file = s.fileName = "a.wav";
    d.samples.push_back(s);
    size_t made[2] = {0, 0};
    auto run = [&](int i) {
      for (int k = 0; k < 20; ++k) {
        std::vector<imports::Made> m;
        imports::Report r;
        imports::translateChain({d}, true, m, r);
        for (auto& x : m) made[i] += x.sounds.size();
      }
    };
    std::thread other(run, 1);
    run(0);
    other.join();
    check(made[0] == 20 && made[1] == 20, "two threads translate at once");
  }
}

// what was measured from the exports of the other programs
// a Logic project made by hand (the layout in imports/logic_read.cpp), and damaged Cubase files
int otherProjects() {
  const fs::path dir = fs::temp_directory_path() / "fortuan-imports-logic";
  fs::remove_all(dir);
  const fs::path bundle = dir / "Test.logicx";
  fs::create_directories(bundle / "Alternatives" / "000");
  auto le = [](std::string& d, size_t at, uint64_t v, int n) { for (int i = 0; i < n; ++i) d[at + i] = (char)(v >> (8 * i)); };
  std::string data("\x23\x47\xc0\xab", 4);
  data.resize(24, '\0');
  auto object = [&](const char* tag, uint32_t id, std::string body) {  // body starts 32 bytes into the object
    std::string o(32, '\0');
    o.replace(0, 4, std::string(tag, 4));
    le(o, 10, id, 4);
    le(o, 18, 0xffffffffu, 4);
    le(o, 22, 2, 4);
    o[26] = 2;
    le(o, 28, body.size(), 4);
    data += o + body;
  };
  auto events = [](const std::vector<std::string>& ev) { std::string b(4, '\0'); for (auto& e : ev) b += e; std::string end(16, '\0'); end[0] = (char)0xf1; return b + end; };
  auto event = [&](int status, uint32_t tick, size_t size) {
    std::string e(size, '\0');
    e[0] = (char)status;
    le(e, 4, tick, 4);
    for (size_t u = 16; u < size; u += 16) e[u + 7] = (char)0x80;
    return e;
  };
  std::string tempo = event(0x60, 38400, 32);
  tempo[23] = (char)0x88;
  le(tempo, 16, 1350000, 4);
  object("qSvE", 1, events({tempo}));
  std::string seq(400, '\0');  // MSeq: name at 52 of the object, then the content's start and length
  le(seq, 20, 4, 2);
  seq.replace(22, 4, "Bass");
  le(seq, 26 + 60, 3840, 4);
  object("qeSM", 7, seq);
  std::string note = event(0x90, 38400 + 960, 32);
  note[11] = 100;
  note[12] = 45;
  note[23] = (char)0x89;
  le(note, 28, 480, 4);
  object("qSvE", 8, events({note}));
  std::string place = event(0x20, 34560 + 3840, 80);
  le(place, 16, 3, 4);
  place[23] = (char)0x89;
  le(place, 28, 0x3fffffff, 4);
  le(place, 32, 7, 4);
  place[39] = (char)0x88;
  object("qSvE", 4, events({place}));
  std::ofstream(bundle / "Alternatives" / "000" / "ProjectData", std::ios::binary) << data;
  const std::string at = bundle.string();
  check(imports::isForeign(at) && imports::foreignApp(at) == "Logic", "a .logicx folder is a project of Logic");
  imports::Project p;
  std::string err;
  check(imports::readForeign(at, p, err), "it reads" + (err.empty() ? "" : ": " + err));
  const bool one = p.tracks.size() == 1 && p.tracks[0].clips.size() == 1 && p.tracks[0].clips[0].notes.size() == 1;
  check(one && nearly(p.bpm, 135, 1e-9), "135 bpm, one track, one region, one note");
  if (one) {
    const auto& c = p.tracks[0].clips[0];
    check(c.name == "Bass" && nearly(c.start, 4, 1e-9) && nearly(c.len, 4, 1e-9) && nearly(c.notes[0].s, 1, 1e-9) && nearly(c.notes[0].l, 0.5, 1e-9) && c.notes[0].p == 45,
          "the region is at bar 2, its note on beat 2");
  }
  // damaged files say so and never run past their end
  const fs::path cpr = dir / "Broken.cpr";
  std::string whole("RIF2\0\0\0\0\0\0\1\0NUND", 16);
  std::ofstream(cpr, std::ios::binary) << whole;
  imports::Project q;
  check(imports::foreignApp(cpr.string()) == "Cubase" && !imports::readForeign(cpr.string(), q, err), "an empty .cpr is refused");
  for (size_t n = 24; n < data.size(); n += 97) {
    std::ofstream(bundle / "Alternatives" / "000" / "ProjectData", std::ios::binary) << data.substr(0, n);
    imports::Project cut;
    imports::readForeign(at, cut, err);
  }
  check(true, "a cut Logic file does no harm");
  fs::remove_all(dir);
  return 0;
}

// Live's effects by their own names and numbers: which of ours each becomes, and that a knob lands where it was measured
void liveEffects() {
  const auto dev = [](const char* kind, std::initializer_list<std::pair<const char*, double>> values) {
    imports::FDevice d;
    d.kind = std::string("ableton:") + kind;
    d.name = kind;
    for (auto& v : values) d.num[v.first] = v.second;
    return d;
  };
  const std::vector<imports::FDevice> chain = {
      dev("Saturator", {{"PreDrive", 18}, {"DryWet", 1}}),  dev("Redux2", {{"BitDepth", 5}, {"SampleRate", 3000}}),
      dev("AutoFilter2", {{"Filter_Frequency", 800}}),      dev("FilterEQ3", {{"GainLo", 2}, {"GainMid", 1}, {"GainHi", 1}}),
      dev("Chorus2", {{"Rate", 2}}),                        dev("PhaserNew", {{"Modulation_Frequency", 1}}),
      dev("Echo", {{"DryWet", 0.7}, {"Feedback", 0.5}}),    dev("DrumBuss", {{"DriveAmount", 0.6}}),
      dev("MultibandDynamics", {{"BelowRatioMid", 0.76}, {"AboveRatioMid", -0.98}, {"GlobalAmount", 1}})};
  std::vector<imports::Made> out;
  imports::Report rep;
  imports::translateChain(chain, false, out, rep);
  const char* types[] = {"clip", "crush", "afilt", "eq", "chorus", "phaser", "delay", "dbus", "ott"};
  bool all = out.size() == 9 && rep.left.empty();
  for (size_t i = 0; all && i < out.size(); ++i) all = out[i].value.get("type").str() == types[i];
  check(all, "nine of Live's effects become ours");
  if (all) check(nearly(out[6].value.get("p").get("dry").num(), 30, 1e-6), "Echo turns the dry sound down");
}

// Live's older devices and its own synths: each finds one of ours, and a synth's octave moves the notes
void liveOlderAndSynths() {
  const auto dev = [](const char* kind, std::initializer_list<std::pair<const char*, double>> values) {
    imports::FDevice d;
    d.kind = std::string("ableton:") + kind;
    d.name = kind;
    for (auto& v : values) d.num[v.first] = v.second;
    return d;
  };
  std::vector<imports::Made> out;
  imports::Report rep;
  imports::translateChain({dev("MidiPitcher", {{"Pitch", -12}})}, false, out, rep);
  check(out.size() == 1 && out[0].noteFx && out[0].shift == -12, "Live's Pitch moves the notes");
  out.clear();
  imports::translateChain({dev("AutoFilter", {{"Cutoff", 69}}), dev("Overdrive", {}), dev("Hybrid", {}), dev("ChannelEq", {})}, false, out, rep);
  const char* types[] = {"afilt", "drive", "hall", "eq"};
  bool all = out.size() == 4 && rep.left.empty();
  for (size_t i = 0; all && i < out.size(); ++i) all = out[i].value.get("type").str() == types[i];
  check(all, "Live's older Auto Filter and three more effects become ours");
  if (all) check(nearly(out[0].value.get("p").get("freq").num(), 440, 0.5), "its frequency counts in semitones");
  const std::pair<const char*, const char*> synths[] = {{"Drift", "wtab"}, {"InstrumentVector", "wtab"}, {"UltraAnalog", "wtab"}, {"InstrumentMeld", "wtab"}, {"Operator", "fm6"}};
  for (auto& [theirs, ours] : synths) {
    out.clear();
    auto d = dev(theirs, {{"Globals/Transpose", 12}});
    d.instrument = true;
    imports::translateChain({d}, true, out, rep);
    check(out.size() == 1 && out[0].inst && out[0].value.get("preset").str() == ours, std::string(theirs) + " plays " + ours);
  }
  check(out.size() == 1 && out[0].shift == 12, "Operator's octave moves the notes");
  out.clear();
  auto drift = dev("Drift", {{"Global_Volume", 0.1}});
  drift.instrument = true;
  imports::translateChain({drift}, true, out, rep);
  check(out.size() == 1 && nearly(out[0].value.get("gain").num(), 0.05, 1e-6), "a quiet Drift stays quiet");
  out.clear();
  rep.tempo = 150;
  imports::translateChain({dev("MidiArpeggiator", {{"Mode", 1}, {"SyncState", 0}, {"FreeRate", 100}, {"Gate", 200}})}, true, out, rep);
  const auto arp = out.empty() ? decltype(out[0].value){} : out[0].value;
  check(out.size() == 1 && arp.get("type").str() == "arp" && arp.get("p").get("style").str() == "down" && arp.get("p").get("rate").str() == "1/16" && nearly(arp.get("p").get("gate").num(), 200, 1e-6),
        "Live's Arpeggiator plays its notes one by one: down, 100 ms as 1/16 at 150 BPM");
  out.clear();
  imports::translateChain({dev("Compressor2", {{"Threshold", 0.1}, {"Ratio", 4}, {"Gain", 0}})}, false, out, rep);
  check(out.size() == 1 && nearly(out[0].value.get("p").get("og").num(), -9, 1e-3), "a compressor adds no loudness of its own: -20 dB at 4:1 takes 9 dB off again");
  out.clear();
  auto rack = dev("AudioEffectGroupDevice", {});
  imports::FChain wet, dry;
  wet.devices.push_back(dev("Overdrive", {}));
  dry.vol = 0.5;
  rack.chains = {wet, dry};
  imports::translateChain({rack}, false, out, rep);
  check(out.size() == 1 && out[0].value.get("type").str() == "util", "a rack with an untouched chain plays that one, at its fader");
}

void measured() {
  check(nearly(al::FadeS(0.5, 0.0).at(0.5f), 0.1651, 2e-4) && nearly(al::FadeS(-0.9, 0.8).at(0.25f), 0.869, 3e-4), "a fade of Live, moved and bent");
  al::PanLaw law;
  law.kind = al::PanLaw::Power;
  law.k = std::sqrt(2.0);
  check(nearly(law.at(0.25), 1.17588, 1e-4) && nearly(law.at(-0.25), 0.78569, 1e-4) && nearly(law.at(0), 1, 1e-9), "Live's pan: 3 dB up at a side");
  law = al::PanLaw{al::PanLaw::Balance};
  check(nearly(law.at(-0.75), 0.25, 1e-9) && nearly(law.at(0.5), 1, 1e-9), "REAPER's pan and Cubase's: the other side goes down");
  law = al::PanLaw{al::PanLaw::Cubase};
  check(nearly(law.at(-0.5, true), 0.35355, 1e-5) && nearly(law.at(0, true), 0.70711, 1e-5) && nearly(law.at(-0.5), 0.5, 1e-9), "Cubase's mono sound: 3 dB down");
  law = al::PanLaw{al::PanLaw::Logic};
  check(nearly(law.at(-0.5), 0.25, 1e-9) && nearly(law.at(1, true), 1.41254, 1e-4) && nearly(law.at(0, true), 1, 1e-9), "Logic's pan: stereo squared, mono 3 dB up at a side");
  check(nearly(al::FadeS::reaper(1, 0).at(0.5f), 0.75, 1e-6) && nearly(al::FadeS::reaper(0, 0.5).at(0.5f), 0.28125, 1e-6) && nearly(al::FadeS::reaper(5, 0).at(0.25f), 0.15625, 1e-6), "REAPER's fades, straight, fast and S");
}

// a song as a WAV file of 32 bit numbers, as its export makes it
bool renderTo(song::Song& T, const fs::path& to, double beats, double rate) {
  song::useThalamus();
  auto e = song::makeEngine();
  e->setTempo(T.tempo);
  const std::string dir = to.parent_path().string();
  song::Engine::BounceJob j;
  j.rate = rate;
  std::string err;
  T.writeAudio(dir + "/sounds", err);
  j.scene = T.sceneJson(rate, dir + "/sounds");
  // warped recordings are made first, as the app makes them
  std::error_code ec;
  fs::create_directories(dir + "/warp", ec);
  bool warped = false;
  for (const song::Track& t : T.tracks)
    for (const song::Clip& c : t.clips) {
      std::string key;
      if (T.warpJob(c, dir + "/sounds", "", key).empty()) continue;
      const std::string wav = dir + "/warp/" + song::Song::warpName(key) + ".wav", raw = wav + ".raw";
      const auto au = T.audio.find(c.buf);
      const int sr = au != T.audio.end() ? (int)std::lround(au->second.sr) : 48000;
      if (e->runJob(T.warpJob(c, dir + "/sounds", raw, key)).find("\"ok\":true") == std::string::npos ||
          !song::Song::warpRawToWav(raw, wav, std::strtod(key.c_str() + key.rfind(',') + 1, nullptr), sr)) { std::printf("     a warped sound was not made\n"); continue; }
      T.warpWav[c.id] = wav;
      warped = true;
    }
  if (warped) j.scene = T.sceneJson(rate, dir + "/sounds");
  std::ofstream(dir + "/scene.json") << j.scene;
  j.autoList = T.autoListJson();
  j.out = to.string();
  j.to = beats;
  bool done = false, ok = false;
  e->bounce(j, dir, [&](bool o, std::string s) { done = true; ok = o; if (!o) std::printf("render: %s\n", s.c_str()); });
  for (int i = 0; i < 12000 && !done; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
  return ok;
}

// FN_DUMP=1: what was read of a set, to hold beside what its own program shows
void dump(const std::string& path) {
  imports::Project p;
  std::string err;
  if (!imports::readForeign(path, p, err)) return;
  struct Clean { const imports::Project& p; ~Clean() { std::error_code ec; if (!p.temp.empty()) fs::remove_all(fs::u8path(p.temp), ec); } } clean{p};
  std::printf("  %.3f bpm %d/%d, master %.3f, pan law %d\n", p.bpm, p.sigN, p.sigD, p.masterVol, p.panLaw);
  for (auto& t : p.tempo) std::printf("  tempo %.3f at %.3f\n", t.bpm, t.b);
  for (auto& m : p.markers) std::printf("  marker %.3f %s\n", m.b, m.name.c_str());
  for (size_t i = 0; i < p.tracks.size(); ++i) {
    auto& t = p.tracks[i];
    std::printf("  [%zu] %s \"%s\" vol %.3f pan %.2f%s%s in %d out %d", i, t.kind == imports::FTrack::Midi ? "midi" : t.kind == imports::FTrack::Audio ? "audio" : t.kind == imports::FTrack::Group ? "group" : "return",
                t.name.c_str(), t.vol, t.pan, t.mute ? " muted" : "", t.solo ? " solo" : "", t.parent, t.out);
    for (double v : t.sends) std::printf(" send %.3f", v);
    std::printf("\n");
    for (auto& d : t.devices) std::printf("      device %s%s\n", d.name.c_str(), d.on ? "" : " (off)");
    for (auto& c : t.clips) {
      std::printf("      clip %.3f +%.3f off %.3f%s%s \"%s\"", c.start, c.len, c.off, c.loop ? " loop" : "", c.mute ? " muted" : "", c.name.c_str());
      if (!c.midi) std::printf(" %s%s gain %.3f fades %.3f %.3f%s", c.fileName.c_str(), c.file.empty() ? " (not found)" : "", c.gain, c.fi, c.fo, c.warped ? " warped" : "");
      for (size_t n = 0; n < c.notes.size() && n < 5; ++n) std::printf(" (%.3f %d %d %.3f)", c.notes[n].s, c.notes[n].p, (int)std::lround(c.notes[n].v * 127), c.notes[n].l);
      std::printf("\n");
    }
    for (auto& a : t.autos) {
      std::printf("      auto %s:", a.target.c_str());
      for (size_t k = 0; k < a.pts.size() && k < 5; ++k) std::printf(" (%.3f %.3f)", a.pts[k].b, a.conv ? a.conv(a.pts[k].v) : a.pts[k].v);
      std::printf("\n");
    }
  }
}

int manySets(const std::string& dir, const std::string& save, double beats, double rate) {
  int n = 0, bad = 0;
  std::vector<fs::path> files;
  for (fs::recursive_directory_iterator it(fs::u8path(dir), fs::directory_options::skip_permission_denied), end; it != end; ++it) {
    const bool bundle = it->is_directory() && it->path().extension() == ".logicx";  // a Logic project is a folder
    if (bundle) it.disable_recursion_pending();
    if (bundle || (it->is_regular_file() && imports::isForeign(it->path().string()))) files.push_back(it->path());
  }
  std::sort(files.begin(), files.end());
  if (!save.empty()) fs::create_directories(save);
  for (auto& f : files) {
    ++n;
    imports::Report rep;
    std::string err;
    if (std::getenv("FN_DUMP")) dump(f.string());
    auto s = imports::openForeign(f.string(), rep, err);
    if (!s) { ++bad; std::printf("FAIL %s: %s\n", f.string().c_str(), err.c_str()); continue; }
    std::printf("ok   %s\n     %s, %d tracks, %d clips, %d notes, %d sounds (%d missing), %d automation lanes\n", f.string().c_str(), rep.app.c_str(), rep.tracks, rep.clips, rep.notesN,
                rep.sounds, rep.soundsMissing, rep.autos);
    for (auto& l : rep.lines()) std::printf("     %s\n", l.c_str());
    if (!save.empty()) {
      std::string e2;
      const std::string to = (fs::u8path(save) / (f.stem().string() + ".421")).string();
      if (!s->saveCopy(to, e2, false)) { ++bad; std::printf("FAIL saving %s: %s\n", to.c_str(), e2.c_str()); }
      else {
        song::Song again;
        if (!again.open(to, e2)) { ++bad; std::printf("FAIL opening %s again: %s\n", to.c_str(), e2.c_str()); }
        else if (beats > 0 && !renderTo(again, fs::u8path(save) / (f.stem().string() + ".wav"), beats, rate)) { ++bad; std::printf("FAIL rendering\n"); }
      }
    }
  }
  std::printf("%d sets, %d failed\n", n, bad);
  return bad ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "imports-out", sets, save;
  double beats = 0, rate = 48000;  // --render <beats>, with --save: each song's sound too
  for (int i = 1; i + 1 < argc; i += 2) {
    if (!std::strcmp(argv[i], "--out")) out = argv[i + 1];
    else if (!std::strcmp(argv[i], "--sets")) sets = argv[i + 1];
    else if (!std::strcmp(argv[i], "--rate")) rate = std::atof(argv[i + 1]);
    else if (!std::strcmp(argv[i], "--render")) beats = std::atof(argv[i + 1]);
    else if (!std::strcmp(argv[i], "--save")) save = argv[i + 1];
  }
  if (!sets.empty()) return manySets(sets, save, beats, rate);
  fs::create_directories(out);
  const int r = ownSet(out) + bitwigProject() + reaperProject() + otherProjects();
  otherPrograms();
  flStudio(out);
  studioOneAudio(out);
  damagedFiles(out);
  measured();
  liveEffects();
  liveOlderAndSynths();
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return r || gFails ? 1 : 0;
}
