// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Save for Live. Sets are written, read back with our own reader and compared; the document's own rules are
// looked at (well formed, each number once, everything that is pointed at is there). Whether Live opens them only Live can say:
//   fortuan_native_als_write_test --out DIR     (exit 0 = every check passed)
// writes six sets with their sounds and a READ ME into DIR, to be opened in Live 11 and 12 (docs/imports/README.md).
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "files/audio.h"
#include "imports/als_read.h"
#include "imports/als_write.h"
#include "imports/build.h"
#include "imports/unbuild.h"
#include "json.h"
#include "rest/dawproject.h"
#include "song/song.h"
#include "song/tempo.h"

namespace fs = std::filesystem;
using namespace fn;
using namespace fn::imports;
using fm::Value;
using rest::XmlNode;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
bool nearly(double a, double b, double eps = 1e-6) { return std::fabs(a - b) <= eps; }
constexpr double kRate = 48000;

// ---------------------------------------------------------------- sounds made here
using Pcm = files::Pcm;
Pcm silence(double secs) { Pcm p; p.sr = kRate; p.L.assign((size_t)std::llround(secs * kRate), 0.f); return p; }
void beep(Pcm& p, double at, double hz, double secs = 0.05, double level = 0.5) {
  const size_t a = (size_t)std::llround(at * kRate), n = (size_t)(secs * kRate);
  for (size_t i = 0; i < n && a + i < p.L.size(); ++i) {
    const double t = (double)i / kRate, edge = std::min(1.0, std::min(t, secs - t) / 0.002);
    p.L[a + i] += (float)(level * edge * std::sin(2 * M_PI * hz * t));
  }
}
std::string save(const fs::path& to, const Pcm& p) {
  std::string err;
  std::error_code ec;
  fs::create_directories(to.parent_path(), ec);
  files::WriteOpts o;
  o.dither = false;
  if (!files::writeAudio(to.string(), p, o, err)) std::printf("FAIL cannot write %s: %s\n", to.string().c_str(), err.c_str()), ++gFails;
  return to.string();
}

FTrack track(FTrack::Kind k, const std::string& name, uint32_t color, const std::string& id) {
  FTrack t;
  t.kind = k;
  t.name = name;
  t.color = color;
  t.info = "fortuan:" + id;
  return t;
}
FNote note(double s, double l, int p, double v, bool mute = false) { FNote n; n.s = s; n.l = l; n.p = p; n.v = v; n.mute = mute; return n; }
FClip notes(const std::string& name, double start, double len, std::vector<FNote> n, double off = 0) {
  FClip c;
  c.midi = true; c.name = name; c.start = start; c.len = len; c.off = off; c.notes = std::move(n);
  return c;
}
FClip sound(const std::string& name, const std::string& file, double start, double len, double off = 0) {
  FClip c;
  c.midi = false; c.warped = false; c.name = name; c.file = file; c.start = start; c.len = len; c.off = off;
  return c;
}

// ---------------------------------------------------------------- the six sets
struct Probe { std::string name, says; Project p; };
std::vector<Probe> probes(const fs::path& dir) {
  std::vector<Probe> v;
  const fs::path snd = dir / "Sounds";
  {
    Probe q{"1 Empty", "Two empty tracks, \"Notes\" (MIDI, blue) and \"Sound\" (audio, orange). 120 BPM, 4/4. Eight empty scenes.", {}};
    q.p.tracks = {track(FTrack::Midi, "Notes", 0xff5480E4, "p1"), track(FTrack::Audio, "Sound", 0xffFFA529, "p2")};
    v.push_back(q);
  }
  {
    Probe q{"2 Notes", "Track \"Scale\": clip \"Up\" in bars 1-2, eight notes C3 to C4, each louder than the one before, the last one switched off (grey). "
                       "Clip \"Second half\" in bar 3: the same notes from the fifth one on (G3 A3 B3). Clip \"Off\" in bar 4 is deactivated. "
                       "Track \"Chords\": one clip over 4 bars, a chord in each bar. No instrument: drop one on to hear them.", {}};
    std::vector<FNote> up;
    const int scale[] = {60, 62, 64, 65, 67, 69, 71, 72};
    for (int i = 0; i < 8; ++i) up.push_back(note(i, 0.9, scale[i], (20 + 15 * i) / 127.0, i == 7));
    FTrack t = track(FTrack::Midi, "Scale", 0xff1AFF2F, "p1");
    t.clips = {notes("Up", 0, 8, up), notes("Second half", 8, 4, up, 4), notes("Off", 12, 4, up)};
    t.clips[2].mute = true;
    FTrack c = track(FTrack::Midi, "Chords", 0xffD86CE4, "p2");
    std::vector<FNote> ch;
    const int roots[] = {60, 57, 65, 67};
    for (int i = 0; i < 4; ++i) for (int k : {0, roots[i] == 57 ? 3 : 4, 7}) ch.push_back(note(i * 4, 3.5, roots[i] + k, 0.7));
    c.clips = {notes("Chords", 0, 16, ch)};
    q.p.tracks = {t, c};
    v.push_back(q);
  }
  {
    Probe q{"3 Audio", "Not warped (Warp is off in every clip). Track \"Tone\": a beep on each of the 8 beats of bars 1-2, the first of each bar higher. "
                       "Track \"Cut\": in bar 3 the same file from its fifth beep on, 6 dB quieter; in bar 5 a steady tone that fades in for a beat and out for a beat. "
                       "Track \"Down\": in bar 7 the beeps an octave lower and at half speed.", {}};
    Pcm b = silence(4);
    for (int i = 0; i < 8; ++i) beep(b, i * 0.5, i % 4 ? 440 : 880);
    const std::string beeps = save(snd / "Beeps 120.wav", b);
    Pcm s = silence(2);
    beep(s, 0, 330, 2, 0.4);
    const std::string tone = save(snd / "Tone.wav", s);
    FTrack t = track(FTrack::Audio, "Tone", 0xffFF3636, "p1"), c = track(FTrack::Audio, "Cut", 0xff10A4EE, "p2"), d = track(FTrack::Audio, "Down", 0xff3DC300, "p3");
    t.clips = {sound("Beeps", beeps, 0, 8)};
    FClip half = sound("From fifth beep, -6 dB", beeps, 8, 4, 4), fade = sound("Fades", tone, 16, 4);
    half.gain = 0.5;
    fade.fi = fade.fo = 1;
    c.clips = {half, fade};
    FClip low = sound("Octave lower", beeps, 24, 8);
    low.pitch = -12;
    d.clips = {low};
    q.p.tracks = {t, c, d};
    v.push_back(q);
  }
  {
    Probe q{"4 Warped audio", "Track \"Straight\": beeps at 120 BPM, not warped. Track \"Beats\": beeps recorded at 90 BPM, warped (Beats) onto the same beats: both sound together. "
                              "Track \"Uneven\": beeps played unevenly, warped (Complex) with a marker on each: they too fall on the beats. "
                              "Track \"Re-Pitch\": the 90 BPM beeps in Re-Pitch, a little higher.", {}};
    Pcm a = silence(4), b = silence(8 * 60.0 / 90), u = silence(5);
    std::vector<FWarp> even{{0, 0}, {8 * 60.0 / 90, 8}}, marks;
    double at = 0;
    const double steps[] = {0.5, 0.62, 0.45, 0.58, 0.5, 0.66, 0.52, 0.6};
    for (int i = 0; i < 8; ++i) {
      beep(a, i * 0.5, i % 4 ? 440 : 880);
      beep(b, i * 60.0 / 90, i % 4 ? 440 : 880);
      beep(u, at, i % 4 ? 660 : 1320);
      marks.push_back({at, (double)i});
      at += steps[i];
    }
    marks.push_back({at, 8});
    const std::string f1 = save(snd / "Beeps straight.wav", a), f2 = save(snd / "Beeps 90.wav", b), f3 = save(snd / "Beeps uneven.wav", u);
    FTrack t1 = track(FTrack::Audio, "Straight", 0xffA9A9A9, "p1"), t2 = track(FTrack::Audio, "Beats", 0xffF7F47C, "p2"), t3 = track(FTrack::Audio, "Uneven", 0xff25FFA8, "p3"),
           t4 = track(FTrack::Audio, "Re-Pitch", 0xffFF94A6, "p4");
    t1.clips = {sound("Straight", f1, 0, 8), sound("Straight", f1, 8, 8)};
    auto warped = [](FClip c, const char* mode, const std::vector<FWarp>& w) { c.warped = true; c.warpMode = mode; c.warp = w; return c; };
    t2.clips = {warped(sound("90 BPM", f2, 0, 8), "beats", even)};
    t3.clips = {warped(sound("Uneven", f3, 0, 8), "cx", marks)};
    t4.clips = {warped(sound("90 BPM", f2, 8, 8), "pitch", even)};
    q.p.tracks = {t1, t2, t3, t4};
    v.push_back(q);
  }
  {
    Probe q{"5 Groups and levels", "Group \"Band\" at -6 dB holds \"Left\" (panned all left) and the group \"Inside\", which holds \"Right\" (panned all right, -12 dB) and \"Muted\" (switched off). "
                                   "\"Outside\" stands alone, 0 dB, in the middle. Master at -3 dB. Locators: Intro (bar 1), Verse (bar 3), Chorus & end (bar 5).", {}};
    Pcm b = silence(8);
    for (int i = 0; i < 16; ++i) beep(b, i * 0.5, 440);
    const std::string f = save(snd / "Beeps long.wav", b);
    FTrack g = track(FTrack::Group, "Band", 0xff007DC0, "p1"), l = track(FTrack::Audio, "Left", 0xff19E9FF, "p2"), g2 = track(FTrack::Group, "Inside", 0xff99724B, "p3"),
           r = track(FTrack::Audio, "Right", 0xffFFF034, "p4"), m = track(FTrack::Audio, "Muted", 0xff3C3C3C, "p5"), o = track(FTrack::Audio, "Outside", 0xffFFFFFF, "p6");
    g.vol = std::pow(10, -6 / 20.0);
    l.parent = 0; g2.parent = 0; r.parent = 2; m.parent = 2;
    l.pan = -1; r.pan = 1; r.vol = std::pow(10, -12 / 20.0); m.mute = true;
    l.clips = r.clips = m.clips = o.clips = {sound("Beeps", f, 0, 16)};
    q.p.tracks = {g, l, g2, r, m, o};
    q.p.masterVol = std::pow(10, -3 / 20.0);
    q.p.markers = {{0, "Intro"}, {8, "Verse"}, {16, "Chorus & end"}};
    v.push_back(q);
  }
  {
    Probe q{"6 Tempo change", "120 BPM, a jump to 90 at bar 5, a glide from 90 at bar 7 up to 140 at bar 9; 3/4 from bar 11. Track \"Finished sound\": one clip that is not warped, with a beep on every "
                              "beat as Fortuan counted them. Track \"Beats\": a note on every beat (drop an instrument on). Turn on the metronome: beeps, notes and metronome stay together to the end.", {}};
    q.p.tempoRamp0 = false;
    q.p.tempo = {{16, 90, false}, {24, 90, true}, {32, 140, false}};
    q.p.sigs = {{40, 3, 4}};
    q.p.markers = {{16, "90"}, {24, "Up to 140"}, {32, "140"}, {40, "3/4"}};
    song::TempoMap m;
    std::vector<song::TempoPt> pts;
    for (auto& x : q.p.tempo) pts.push_back({x.b, x.bpm, x.ramp});
    m.set(120, false, pts);
    Pcm b = silence(m.secOf(52));
    if (b.L.size() % 2) b.L.push_back(0);  // 24 bits and one channel: an even number of bytes
    std::vector<FNote> n;
    for (int i = 0; i < 52; ++i) { beep(b, m.secOf(i), (i < 40 ? i % 4 : (i - 40) % 3) ? 440 : 880); n.push_back(note(i, 0.25, 72, 0.8)); }
    FTrack t = track(FTrack::Audio, "Finished sound", 0xffFFA374, "p1"), k = track(FTrack::Midi, "Beats", 0xffAE98E5, "p2");
    t.clips = {sound("Finished sound", save(snd / "Finished sound.wav", b), 0, 52)};
    k.clips = {notes("Beats", 0, 52, n)};
    q.p.tracks = {t, k};
    v.push_back(q);
  }
  return v;
}

// ---------------------------------------------------------------- the document's own rules
struct Walk {
  std::map<std::string, int> pointees;  // of automation targets and the like: each number once
  std::set<int64_t> targets;
  std::vector<int64_t> wants;
  int64_t top = 0;
  size_t twins = 0, slots = 0, clips = 0, noId = 0;
  bool isTarget(const std::string& n) const { return n == "AutomationTarget" || n == "Pointee" || n.find("ModulationTarget") != std::string::npos || n.rfind("ControllerTargets.", 0) == 0; }
  void go(const XmlNode& n, const std::string& up) {
    const std::string id = n.attr("Id");
    if (!id.empty()) top = std::max<int64_t>(top, std::atoll(id.c_str()));
    if (isTarget(n.name)) { ++pointees[id]; targets.insert(std::atoll(id.c_str())); }
    if (n.name == "PointeeId") wants.push_back(std::atoll(n.attr("Value").c_str()));
    std::map<std::string, std::set<std::string>> own;  // the members of a list have a number each
    size_t same = 0;
    for (auto& k : n.kids) {
      if (!k.attr("Id").empty() && !isTarget(k.name) && !own[k.name].insert(k.attr("Id")).second) ++twins;
      same += k.name == n.kids[0].name;
    }
    if (n.kids.size() > 1 && same == n.kids.size() && n.kids[0].attr("Id").empty() && n.kids[0].attr("NoteId").empty()) ++noId;
    for (auto& k : n.kids) go(k, n.name);
  }
};
std::vector<const XmlNode*> all(const XmlNode& n, const std::string& name) {
  std::vector<const XmlNode*> v;
  if (n.name == name) v.push_back(&n);
  for (auto& k : n.kids) for (auto* x : all(k, name)) v.push_back(x);
  return v;
}
void rules(const std::string& file) {
  const std::string who = fs::path(file).filename().string() + ": ";
  std::string xml, err;
  XmlNode root;
  check(abletonXml(file, xml, err) && rest::parseXml(xml, root, err), who + "well formed " + err);
  Walk w;
  w.go(root, "");
  check(std::all_of(w.pointees.begin(), w.pointees.end(), [](auto& x) { return x.second == 1; }) && !w.pointees.count(""), who + "every target has a number of its own (" + std::to_string(w.pointees.size()) + ")");
  check(w.twins == 0 && w.noId == 0, who + "members of a list are told apart");
  check(std::all_of(w.wants.begin(), w.wants.end(), [&](int64_t n) { return w.targets.count(n) > 0; }), who + "every envelope points at something");
  const XmlNode* set = root.child("LiveSet");
  check(set && std::atoll(set->child("NextPointeeId")->attr("Value").c_str()) > w.top, who + "the next number is above all of them");
  if (!set) return;
  const size_t scenes = set->child("Scenes")->kids.size();
  bool rows = true, order = true;
  std::vector<std::string> open;
  std::set<std::string> seen;
  std::string before;
  for (auto& t : set->child("Tracks")->kids) {
    for (auto* L : all(t, "ClipSlotList")) rows = rows && (L->kids.size() == scenes || (t.name == "GroupTrack" && L->kids.empty()));
    if (auto* s = t.child("Slots")) rows = rows && s->kids.size() == scenes;
    const std::string g = t.child("TrackGroupId")->attr("Value");
    order = order && (g == "-1" || seen.count(g));
    const std::string out = all(t, "AudioOutputRouting")[0]->child("Target")->attr("Value");
    order = order && (out == "AudioOut/GroupTrack") == (g != "-1");
    order = order && seen.insert(t.attr("Id")).second;
  }
  check(rows, who + "a slot for every scene");
  check(order, who + "a group stands before its tracks, which play into it");
  bool paths = true, notes = true, apart = true;
  for (auto* f : all(root, "FileRef")) {
    const std::string rel = f->child("RelativePath")->attr("Value");
    paths = paths && !rel.empty() && fs::is_regular_file(fs::path(file).parent_path() / fs::u8path(rel));
  }
  check(paths, who + "its sounds lie where it says, from its own folder");
  for (auto* c : all(root, "MidiClip")) {
    int64_t top = 0;
    std::set<std::string> ids;
    for (auto* n : all(*c, "MidiNoteEvent")) { notes = notes && ids.insert(n->attr("NoteId")).second; top = std::max<int64_t>(top, std::atoll(n->attr("NoteId").c_str())); }
    notes = notes && std::atoll(all(*c, "NextId")[0]->attr("Value").c_str()) > top;
    for (auto* k : all(*c, "KeyTrack")) {
      double end = -1e9;
      for (auto* n : all(*k, "MidiNoteEvent")) { apart = apart && n->num("Time") >= end - 1e-6; end = n->num("Time") + n->num("Duration"); }
    }
  }
  check(notes && apart, who + "notes have numbers, none lies over another of its key");
}

bool sameClip(const FClip& a, const FClip& b, std::string& why) {
  auto no = [&](const char* w) { why = a.name + ": " + w; return false; };
  if (a.name != b.name || a.midi != b.midi) return no("name");
  if (!nearly(a.start, b.start) || !nearly(a.len, b.len, 1e-4) || !nearly(a.off, b.off, 1e-4)) return no("place");
  if (a.mute != b.mute || b.loop) return no("on, loop");
  if (a.midi) {
    if (a.notes.size() != b.notes.size()) return no("notes");
    auto L = a.notes, R = b.notes;
    auto by = [](const FNote& x, const FNote& y) { return x.s < y.s || (x.s == y.s && x.p < y.p); };
    std::sort(L.begin(), L.end(), by);
    std::sort(R.begin(), R.end(), by);
    for (size_t i = 0; i < L.size(); ++i)
      if (!nearly(L[i].s, R[i].s) || !nearly(L[i].l, R[i].l) || L[i].p != R[i].p || !nearly(L[i].v, R[i].v, 1e-4) || L[i].mute != R[i].mute) return no("a note");
    return true;
  }
  if (fs::path(a.file).lexically_normal() != fs::path(b.file).lexically_normal()) return no("file");
  // our reader reads a set as Live plays it: 4 ms at an open end, and a transposed recording that is not warped as Re-Pitch
  const bool tape = !a.warped && std::fabs(a.pitch) > 0.005 && b.warped && b.warpMode == "pitch";
  auto edge = [](double was, double is) { return nearly(was, is, 1e-5) || (was == 0 && is > 0 && is <= 0.0101); };
  if (!nearly(a.gain, b.gain, 1e-5) || !edge(a.fi, b.fi) || !edge(a.fo, b.fo)) return no("gain, fades");
  if (tape) return true;
  if (a.warped != b.warped || !nearly(a.pitch, b.pitch, 1e-3)) return no("warp, pitch");
  if (a.warped) {
    if (a.warpMode != b.warpMode || b.warp.size() < a.warp.size()) return no("warp");
    for (size_t i = 0; i < a.warp.size(); ++i) if (!nearly(a.warp[i].sec, b.warp[i].sec) || !nearly(a.warp[i].beat, b.warp[i].beat)) return no("a marker");
  }
  return true;
}
std::string same(const Project& a, const Project& b) {
  if (!nearly(a.bpm, b.bpm) || a.sigN != b.sigN || a.sigD != b.sigD || !nearly(a.masterVol, b.masterVol)) return "tempo, time, Master";
  if (a.tracks.size() != b.tracks.size()) return "tracks";
  for (size_t i = 0; i < a.tracks.size(); ++i) {
    const FTrack &x = a.tracks[i], &y = b.tracks[i];
    if (x.kind != y.kind || x.name != y.name || x.info != y.info || x.parent != y.parent) return x.name + ": kind, name, group";
    if (abletonColor(abletonColorIndex(x.color)) != y.color) return x.name + ": colour";
    if (!nearly(x.vol, y.vol) || !nearly(x.pan, y.pan) || x.mute != y.mute) return x.name + ": level";
    if (x.clips.size() != y.clips.size()) return x.name + ": clips";
    std::string why;
    for (size_t k = 0; k < x.clips.size(); ++k) if (!sameClip(x.clips[k], y.clips[k], why)) return x.name + ", " + why;
  }
  song::TempoMap m, n;
  auto map = [](const Project& p, song::TempoMap& t) {  // as build() makes it: two values on one beat are a jump
    Project one = p;
    one.tracks = {FTrack()};
    Built b;
    std::string err;
    if (build(one, b, err)) t = song::tempoOf(b.song, p.bpm);
  };
  map(a, m);
  map(b, n);
  for (double at = 0; at < 60; at += 0.25) if (!nearly(m.bpmAt(at), n.bpmAt(at), 1e-3) || !nearly(m.secOf(at), n.secOf(at), 1e-3)) return "tempo at beat " + std::to_string(at) + ": " + std::to_string(m.bpmAt(at)) + ", " + std::to_string(n.bpmAt(at));
  if (a.sigs.size() != b.sigs.size() || a.markers.size() != b.markers.size()) return "signatures, locators";
  for (size_t i = 0; i < a.sigs.size(); ++i) if (!nearly(a.sigs[i].b, b.sigs[i].b) || a.sigs[i].n != b.sigs[i].n || a.sigs[i].d != b.sigs[i].d) return "a signature";
  for (size_t i = 0; i < a.markers.size(); ++i) if (!nearly(a.markers[i].b, b.markers[i].b) || a.markers[i].name != b.markers[i].name) return "a locator";
  return "";
}

void sixSets(const fs::path& out) {
  std::string read =
      "FORTUAN: SIX SETS TO TRY IN ABLETON LIVE\r\n\r\n"
      "Fortuan wrote these sets by itself; they have not been opened in Live yet. Please open each one in Live 11 and in Live 12\r\n"
      "(keep the folder \"Sounds\" beside them) and tell us for each: does it open, without a message? Does it show and play\r\n"
      "what stands below? Which version of Live, on which computer? Then save one under another name and open that again.\r\n\r\n";
  for (Probe& q : probes(out)) {
    const std::string file = (out / (q.name + ".als")).string();
    std::error_code ec;
    fs::remove(file, ec);
    std::string err;
    AlsNotes n;
    check(writeAbleton(q.p, file, err, &n) && n.left.empty(), q.name + " is written " + err);
    check(n.trackIds.size() == q.p.tracks.size() && std::set<int64_t>(n.trackIds.begin(), n.trackIds.end()).size() == n.trackIds.size(), q.name + ": every track has a number");
    rules(file);
    Project back;
    check(readAbleton(file, back, err), q.name + " reads back " + err);
    const std::string diff = same(q.p, back);
    check(diff.empty(), q.name + ": the same as before" + (diff.empty() ? "" : " (" + diff + ")"));
    if (q.name[0] == '6') {
      const FClip& c = back.tracks[0].clips[0];
      check(nearly(c.start + c.len, 52, 1e-3) && !c.warped, "the finished sound ends on the beat the song ends on");
    }
    std::string says = q.name + ".als\r\n  ", row;
    for (size_t i = 0; i < q.says.size(); ++i) {
      if (q.says[i] == ' ' && row.size() > 105) { says += row + "\r\n  "; row.clear(); } else row += q.says[i];
    }
    read += says + row + "\r\n\r\n";
  }
  std::ofstream((out / "READ ME.txt").string(), std::ios::binary) << read;
}

void never(const fs::path& out) {
  const std::string file = (out / "Theirs.als").string();
  std::ofstream(file, std::ios::binary) << "a set somebody saved";
  Project p;
  p.tracks = {track(FTrack::Midi, "A", 0xffffffff, "a")};
  std::string err;
  check(!writeAbleton(p, file, err) && err == "is there already", "a file that is there is never written over");
  std::string now;
  {  // closed before it is removed: Windows does not remove an open file
    std::ifstream in(file, std::ios::binary);
    now.assign(std::istreambuf_iterator<char>(in), {});
  }
  check(now == "a set somebody saved" && !fs::exists(file + ".part"), "it is as it was");
  fs::remove(file);
}

void odd(const fs::path& out) {  // things a song may hold that a set may not
  Project p;
  FTrack t = track(FTrack::Midi, "A <b> & \"c\"\x01\xff", 0xff123456, "a"), a = track(FTrack::Audio, "Lost", 0, "b");
  t.clips = {notes("over", 0, 4, {note(0, 2, 60, 1), note(1, 2, 60, 0), note(1, 1, 60, 0.5), note(0, 1, 200, 1)}), notes("cuts", 2, 4, {note(0, 1, 60, 2)}), notes("behind", 2, 2, {})};
  a.clips = {sound("Gone", (out / "gone.wav").string(), 0, 4)};
  p.tracks = {t, a};
  p.sigN = 7; p.sigD = 8;
  p.bpm = 87.654321;
  AlsNotes n;
  std::string err;
  const std::string file = (out / "Odd \xc3\xa4 & ends.als").string();
  std::error_code ec;
  fs::remove(fs::u8path(file), ec);
  check(writeAbleton(p, file, err, &n), "odd names and overlaps go out " + err);
  rules(file);
  Project b;
  const bool back = readAbleton(file, b, err) && b.tracks.size() == 2 && b.tracks[0].clips.size() == 2;
  check(back, "odd names and overlaps read back " + err);
  if (!back) return;
  check(b.tracks[0].name.rfind("A <b> & \"c\"", 0) == 0, "a name with signs XML uses: " + b.tracks[0].name);
  check(b.sigN == 7 && b.sigD == 8 && nearly(b.bpm, 87.654321), "7/8 and a tempo with decimals");
  check(b.tracks[0].clips.size() == 2 && nearly(b.tracks[0].clips[0].len, 2), "a later clip cuts the one before it");
  check(b.tracks[0].clips[0].notes.size() == 2 && nearly(b.tracks[0].clips[0].notes[0].l, 1), "a later note cuts the one before it");
  check(b.tracks[1].clips.empty() && n.left == std::vector<std::string>{"Gone"}, "a sound that is missing is left out and named");
  check(abletonSig(4, 4) == 201 && abletonSig(3, 4) == 200 && abletonSig(7, 8) == 303 && abletonSig(4, 3) < 0 && abletonSig(4, 32) < 0, "time signatures as Live counts them");
  bool colours = true;
  for (int i = 0; i < 70; ++i) colours = colours && abletonColor(abletonColorIndex(abletonColor(i))) == abletonColor(i);
  check(colours, "Live's own colours stay themselves");
}

// ---------------------------------------------------------------- a song, out and in again
void aSong(const fs::path& out) {
  const char* src = R"({"bpm":100,"sigN":4,"sigD":4,"master":-6,"mixed":1,
    "tempo":[{"b":16,"bpm":120,"ramp":false}],
    "sections":[{"id":"s1","name":"Intro","start":0,"len":8},{"id":"s2","name":"Hook","start":8,"len":8}],
    "tracks":[
     {"id":"g1","kind":"group","name":"Drums","color":"#ff3636","vol":0.5,"pan":0,"clips":[],"fx":[]},
     {"id":"t1","kind":"inst","name":"Kick","grp":"g1","vol":0.7,"pan":0.25,"inst":{"preset":"keys","p":{}},"fx":[],
      "clips":[{"id":"c1","name":"Kicks","start":0,"len":4,"off":0,"notes":[{"s":0,"l":0.5,"p":36,"v":1},{"s":2,"l":0.5,"p":36,"v":0.5}]}]},
     {"id":"t2","kind":"inst","name":"Bare","vol":1,"pan":0,"fx":[],
      "clips":[{"id":"c2","name":"N","start":4,"len":4,"off":0,"notes":[{"s":1,"l":1,"p":64,"v":0.8}]}]},
     {"id":"t3","kind":"audio","name":"Take","grp":"g1","vol":0.9,"pan":-0.5,"fx":[],"clips":[]},
     {"id":"t4","kind":"audio","name":"Vox","vol":1,"pan":0,"mute":true,"fx":[{"id":"f1","type":"reverb","on":true,"p":{}}],"clips":[]},
     {"id":"r1","kind":"return","name":"Hall","vol":1,"pan":0,"fx":[],"clips":[]}]})";
  Value v;
  std::string err;
  song::Song s;
  check(fm::json::read(src, v, err) && s.openValue(v, "Out"), "a song " + err);
  std::error_code ec;
  fs::create_directories(out / "audio", ec);
  s.writeAudio((out / "audio").string(), err);
  std::vector<float> tone((size_t)(4 * kRate));
  for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.25f * (float)std::sin(2 * M_PI * 220 * (double)i / kRate);
  const std::string buf = s.addAudio(tone, {}, kRate, err);
  const std::string take = s.addAudioClip(3, buf, 2, "Tone"), late = s.addAudioClip(3, buf, 14, "Over the change"), vox = s.addAudioClip(4, buf, 0, "Sung");
  check(!take.empty() && !late.empty() && !vox.empty(), "with recordings " + err);
  s.editClip(take, "x", [](Value& c) { c = fm::objWith(fm::objWith(c, fm::key("off"), Value::num(1)), fm::key("len"), Value::num(3)); return true; });

  check(goesAsItself(s, 0) && !goesAsItself(s, 1) && goesAsItself(s, 2) && goesAsItself(s, 3) && !goesAsItself(s, 4), "which tracks go as they are");
  const fs::path home = out / "Song folder";
  fs::remove_all(home, ec);
  GoingOut how;
  how.sounds["t1"] = {save(home / "Sounds" / "01 Kick.wav", silence(6)), 6};
  how.sounds["t4"] = {save(home / "Sounds" / "04 Vox.wav", silence(6)), 6};
  how.sounds["r1"] = {save(home / "Sounds" / "05 Hall.wav", silence(6)), 6};
  how.recording = [&](const std::string& b) {
    const fs::path to = home / "Sounds" / "Recordings" / (b + ".wav");
    fs::create_directories(to.parent_path(), ec);
    fs::copy_file(s.wavPath(b), to, fs::copy_options::skip_existing, ec);
    return to.string();
  };
  s.setSongKey("prKey", fm::json::read(R"({"root":4,"scale":"dorian"})", v, err) ? v : Value());
  const Unbuilt u = unbuild(s, how);
  check(u.project.keyRoot == 4 && u.project.keyScale == "dorian", "the song's chosen key goes along");
  std::vector<std::string> names;
  for (auto& t : u.project.tracks) names.push_back(t.name);
  check(names == std::vector<std::string>{"Drums", "Kick", "Kick notes", "Bare", "Take", "Vox", "Vox dry", "Hall"}, "a track with devices goes as two");
  if (names.size() != 8) return;
  const auto& T = u.project.tracks;
  check(T[1].kind == FTrack::Audio && T[1].vol == 1 && T[1].pan == 0 && T[1].parent == 0 && T[2].kind == FTrack::Midi && T[2].parent == 0 && T[2].devices.empty(), "its sound at 0 dB, its notes beside it");
  check(T[4].kind == FTrack::Audio && nearly(T[4].vol, 0.9) && nearly(T[4].pan, -0.5), "one without them with its own level");
  check(T[5].mute && T[6].mute && T[7].kind == FTrack::Audio, "a muted one stays so, its recordings are off, a return is audio");
  check(!u.left.empty(), "what stays behind is said: " + (u.left.empty() ? "" : u.left[0]));
  Tag l;
  check(readInfo("my words fortuan:t1:notes and more", l) && l.track == "t1" && l.role == Role::Notes && !readInfo("fortuan:", l) && !readInfo("", l), "the info text is found among others");
  for (Role r : {Role::Whole, Role::Sound, Role::Notes, Role::Dry}) check(readInfo(infoText({"tim3", r}), l) && l.track == "tim3" && l.role == r, infoText({"tim3", r}));

  const std::string file = (home / "Out from Ana.als").string();
  AlsNotes n;
  check(writeAbleton(u.project, file, err, &n) && n.left.empty(), "it goes out " + err);
  rules(file);
  std::string own;
  check(abletonXml(file, own, err) && asWeWroteIt(own), "a set nobody touched is known");
  check(own.find("<RootNote Value=\"4\" />") != std::string::npos && own.find("<Name Value=\"Dorian\" />") != std::string::npos, "the set says E Dorian, not C Major");
  own += " ";
  check(!asWeWroteIt(own), "a set that was saved since is not ours any more");
  {  // the key comes back with the set, and a set nobody gave a key brings none
    Project back, plain;
    std::string e2;
    Built made;
    check(readAbleton(file, back, e2) && back.keyRoot == 4 && back.keyScale == "dorian", "the set's key is read: " + back.keyScale + " " + e2);
    check(build(back, made, e2) && made.song.get("prKey").get("root").num() == 4 && made.song.get("prKey").get("scale").str() == "dorian", "and is the key of the song made from it");
    Project none = u.project;
    none.keyRoot = -1;
    const std::string other = (home / "No key.als").string();
    check(writeAbleton(none, other, e2) && readAbleton(other, plain, e2) && plain.keyRoot < 0, "a set nobody gave a key brings none " + e2);
  }
  fs::rename(home, out / "Moved folder", ec);
  if (ec) { fs::remove_all(out / "Moved folder", ec); fs::rename(home, out / "Moved folder", ec); }
  Report rep;
  auto back = openForeign((out / "Moved folder" / "Out from Ana.als").string(), rep, err);
  check(back != nullptr && rep.soundsMissing == 0, "the whole folder moved: the set opens with all its sounds " + err);
  if (!back) return;
  check(back->tracks.size() == 8 && back->tracks[2].clips.size() == 1 && back->tracks[2].clips[0].notes.size() == 2 && back->tracks[1].grp == back->tracks[0].id, "tracks, groups and notes are there");
  check(nearly(back->tempo.secOf(20), s.tempo.secOf(20), 1e-3) && nearly(back->masterDb, -6, 1e-3), "tempo with its change, Master");
  size_t rec = 0;  // the members of a group stand together there
  while (rec + 1 < back->tracks.size() && back->tracks[rec].name != "Take") ++rec;
  if (back->tracks[rec].clips.size() == 2) {
    const song::Clip &a = back->tracks[rec].clips[0], &b = back->tracks[rec].clips[1];
    check(nearly(a.start, 2) && nearly(a.len, 3, 1e-3) && nearly(a.off, 1, 1e-3), "a recording that is not warped: start, length, offset");
    const song::Clip* o = nullptr;
    for (auto& c : s.tracks[3].clips) if (c.id == late) o = &c;
    check(o && nearly(b.start, 14) && nearly(b.len, o->len, 1e-3), "one over the tempo change is as long as before");
  } else {
    std::string is;
    for (auto& c : back->tracks[rec].clips) is += " " + c.name + " " + std::to_string(c.start) + "+" + std::to_string(c.len);
    check(false, "both recordings are there:" + is);
  }

  // level and pan go into the finished sound as the engine plays them
  Pcm p;
  p.sr = kRate;
  p.L.assign(1000, 1.f);
  p.R.assign(1000, 1.f);
  const Level lev = levelOf(s, "t1");
  applyLevel(lev, p);
  check(nearly(p.L[500], 0.7 * std::cos(0.25 * M_PI / 2), 1e-5) && nearly(p.R[500], 0.7 * (1 + std::sin(0.25 * M_PI / 2)), 1e-5), "level and pan, by the engine's law");
  Level two = lev;  // a song that came from a program where a pan only turns the other side down
  two.law = 2;
  Pcm q;
  q.sr = kRate;
  q.L.assign(1000, 1.f);
  q.R.assign(1000, 1.f);
  applyLevel(two, q);
  check(nearly(q.L[500], 0.7 * 0.75, 1e-5) && nearly(q.R[500], 0.7, 1e-5) && two.key() != lev.key(), "and by the law of the program the song came from");
  check(levelOf(s, "nobody").track.empty() && lev.key() == levelOf(s, "t1").key() && lev.key() != levelOf(s, "t4").key(), "no track, no level; each level has its name");
}
}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // every line is out even if a check brings the program down
  fs::path out = fs::temp_directory_path() / "fortuan-als-write";
  for (int i = 1; i + 1 < argc; ++i) if (!std::strcmp(argv[i], "--out")) out = argv[i + 1];
  std::error_code ec;
  out = fs::absolute(out);  // the reader gives whole paths, and the checks say which files are meant
  fs::create_directories(out / "sets", ec);
  fs::create_directories(out / "work", ec);
  sixSets(out / "sets");
  never(out / "work");
  odd(out / "work");
  aSong(out / "work");
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
