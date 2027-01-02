// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: sound files that say more than their sound, headless (loops/, files/alac.h, files/m4a.h): Acid WAV, Apple Loops,
// markers, SoundFont and SFZ; read, put into a song, sliced, saved, opened again and heard.
//   fortuan_native_loops_test --out DIR [--engine]   (exit 0 = every check passed; PNGs go to DIR)
//   fortuan_native_loops_test --read FILE            prints what a real file says: every sound of a SoundFont, an SFZ, a loop
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <thread>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "files/audio.h"
#include "files/m4a.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "loops/loop_info.h"
#include "loops/rex.h"
#include "../../third_party/velociloops/velociloops.h"
#include "loops/sampled.h"
#include "platform/fontmgr.h"
#include "rest/clip_menu.h"
#include "rest/rest.h"
#include "rest/slice_cuts.h"
#include "samples/library.h"
#include "song/engine.h"
#include "song/song.h"

namespace fs = std::filesystem;
using namespace fn;
using fm::Value;
using song::Song;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
bool is(double a, double b, double e = 1e-6) { return std::fabs(a - b) <= e; }
std::string gOut;
bool gEngine = false;
constexpr double kTwoPi = 6.283185307179586;

struct TestHost : Host {
  std::string clip, dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string& s) override { clip = s; }
  std::string clipboardText() override { return clip; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void saveFileDialog(const std::string& s, std::function<void(std::string)> done) override { done(dir + "/" + fs::path(s).filename().string()); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

// ---- files made here
std::string le(uint32_t v, int n) { std::string s; for (int i = 0; i < n; ++i) s += (char)(v >> (8 * i)); return s; }
std::string be(uint64_t v, int n) { std::string s; for (int i = n - 1; i >= 0; --i) s += (char)(v >> (8 * i)); return s; }
std::string chunk(const char* id, const std::string& d) { return id + le((uint32_t)d.size(), 4) + d + (d.size() & 1 ? std::string(1, '\0') : std::string()); }
std::string bigChunk(const char* id, const std::string& d) { return id + be(d.size(), 4) + d + (d.size() & 1 ? std::string(1, '\0') : std::string()); }
std::string f32(float f) { uint32_t u; std::memcpy(&u, &f, 4); return le(u, 4); }
void put(const std::string& path, const std::string& b) { std::ofstream(path, std::ios::binary) << b; }

std::vector<float> hits(double secs, double every, int sr = 44100) {  // a decaying hit every `every` seconds
  std::vector<float> o((size_t)(secs * sr));
  uint32_t r = 1;
  for (double t = 0; t < secs - .05; t += every)
    for (int i = 0; i < 1900; ++i) { r = r * 1664525u + 1013904223u; o[(size_t)(t * sr) + (size_t)i] = ((r >> 8) / 16777216.f - .5f) * 1.6f * std::exp(-(float)i / 380.f); }
  return o;
}
std::vector<float> sine(double hz, double secs, int sr = 44100, float amp = .5f) {
  std::vector<float> o((size_t)std::llround(secs * sr));
  for (size_t i = 0; i < o.size(); ++i) o[i] = amp * (float)std::sin(kTwoPi * hz * (double)i / sr);
  return o;
}
std::string pcm16(const std::vector<float>& x) { std::string s; for (float v : x) s += le((uint16_t)(int16_t)std::lround(v * 32767), 2); return s; }
std::string wavOf(const std::vector<float>& x, const std::string& more, int sr = 44100) {
  const std::string body = "WAVE" + chunk("fmt ", le(1, 2) + le(1, 2) + le((uint32_t)sr, 4) + le((uint32_t)sr * 2, 4) + le(2, 2) + le(16, 2)) + chunk("data", pcm16(x)) + more;
  return "RIFF" + le((uint32_t)body.size(), 4) + body;
}
std::string acid(uint32_t flags, int root, uint32_t beats, float tempo) {
  return chunk("acid", le(flags, 4) + le((uint32_t)root, 2) + le(0x8000, 2) + le(0, 4) + le(beats, 4) + le(4, 2) + le(4, 2) + f32(tempo));
}
std::string cues(const std::vector<uint32_t>& at) {
  std::string s = le((uint32_t)at.size(), 4);
  for (size_t i = 0; i < at.size(); ++i) s += le((uint32_t)i + 1, 4) + le(at[i], 4) + "data" + le(0, 4) + le(0, 4) + le(at[i], 4);
  return chunk("cue ", s);
}

void testInfo() {
  const std::vector<float> two = hits(2 * 60 / 100.0 * 2, .3);  // 4 beats at 100
  auto i = loops::infoOf(wavOf(two, acid(2, 57, 4, 100)));
  check(i.follows() && is(i.bpm, 100, .01) && i.beats == 4 && i.root == 9 && i.num == 4 && i.den == 4, "an Acid loop says 4 beats at 100 BPM, key A");
  i = loops::infoOf(wavOf(two, acid(1, 60, 0, 0)));
  check(i.oneShot && !i.follows(), "an Acid one-shot is no loop");
  i = loops::infoOf(wavOf(two, acid(0, 60, 0, 120)));
  check(!i.oneShot && !i.follows(), "a tempo without beats is not believed");
  i = loops::infoOf(wavOf(hits(3, .3), acid(0, 60, 4, 100)));
  check(is(i.bpm, 100, .01) && is(i.beats, 5, .01), "a tail after the last beat does not change the tempo");
  i = loops::infoOf(wavOf(two, cues({0, 13230, 26460, 26460, 9999999})));
  check(i.cuts.size() == 2 && is(i.cuts[0], .3) && is(i.cuts[1], .6), "markers in a WAV are its cuts, without the start, doubles and what lies outside");
  i = loops::infoOf(wavOf(two, chunk("smpl", le(0, 12) + le(64, 4) + le(0, 12) + le(1, 4) + le(0, 4) + le(0, 8) + le(1000, 4) + le(1999, 4) + le(0, 8))));
  check(i.key == 64 && is(i.loopA, 1000 / 44100.0) && is(i.loopB, 2000 / 44100.0), "a sampler's key and loop");

  // AIFF: basc and MARK
  std::string pcm;
  for (float v : two) pcm += be((uint16_t)(int16_t)std::lround(v * 32767), 2);
  const std::string comm = be(1, 2) + be(two.size(), 4) + be(16, 2) + be(0x400E, 2) + be(0xAC44000000000000ull, 8);
  const std::string basc = be(1, 4) + be(4, 4) + be(50, 2) + be(1, 2) + be(4, 2) + be(4, 2) + be(1, 2) + std::string(66, '\0');
  const std::string mark = be(2, 2) + be(1, 2) + be(13230, 4) + std::string("\x03one", 4) + be(2, 2) + be(26460, 4) + std::string("\x02hi\0", 4);
  const std::string aiff = "AIFF" + bigChunk("COMM", comm) + bigChunk("basc", basc) + bigChunk("MARK", mark) + bigChunk("SSND", std::string(8, '\0') + pcm);
  put(gOut + "/loop.aif", "FORM" + be(aiff.size(), 4) + aiff);
  smp::Pcm a;
  std::string err;
  check(smp::decodeFile(gOut + "/loop.aif", a, 60, &err) && a.loop && is(a.loop->bpm, 100, .01) && a.loop->root == 2 && a.loop->minor == 1 && a.loop->cuts.size() == 2 && is(a.loop->cuts[1], .6),
        "an Apple Loop in AIFF: 100 BPM, D minor, two markers " + err);
  if (a.loop) { const smp::Info n = smp::analyse(a, "loop"); check(n.kind == "loop" && is(n.bpm, 100, .01) && n.keyRoot == 2 && n.keyMode == 1, "the Samples tab takes its tempo and key"); }

  // CAF with AAC and Apple Lossless, M4A with Apple Lossless, 8-bit WAV
  const std::string data = std::string(FN_REPO_DIR) + "/native/app/tests/data/";
  files::Pcm p;
  check(files::readAudio(data + "apple-loop.caf", p, err) && p.frames() == 88200 && p.R.empty() && p.loop && is(p.loop->bpm, 120) && p.loop->root == 6 && p.loop->minor == 1 && p.loop->cuts.size() == 3 && is(p.loop->cuts[0], .5),
        "an Apple Loop in CAF: 2 s of AAC, 120 BPM, F# minor, its beats " + err);
  float top = 0;
  for (size_t k = 22050; k < 26000 && k < p.L.size(); ++k) top = std::max(top, std::fabs(p.L[k]));
  check(top > .35f && top < .6f, "and its second hit sits on the beat");
  for (const char* f : {"tone-alac.caf", "tone-alac.m4a"}) {
    files::Pcm q;
    const bool ok = files::readAudio(data + f, q, err);
    double off = 0;
    for (size_t k = 0; k < q.L.size(); ++k) off = std::max({off, std::fabs(q.L[k] - .4 * std::sin(kTwoPi * 220 * (double)k / 22050)), std::fabs(q.R[k] - .2 * std::sin(kTwoPi * 330 * (double)k / 22050))});
    check(ok && q.frames() == 11025 && q.sr == 22050 && off < 1.0 / 32768, std::string(f) + ": Apple Lossless, sample for sample " + err);
  }
  std::string b8 = "WAVE" + chunk("fmt ", le(1, 2) + le(1, 2) + le(8000, 4) + le(8000, 4) + le(1, 2) + le(8, 2)) + chunk("data", std::string("\x80\xff\x00\x80", 4));
  files::Pcm e;
  check(files::readAudioBytes("RIFF" + le((uint32_t)b8.size(), 4) + b8, e, err) && e.L.size() == 4 && e.L[0] == 0 && e.L[1] > .99f && e.L[2] == -1, "8-bit WAV");
  check(!files::readAudioBytes(std::string("caff\0\1\0\0", 8), e, err) && !err.empty(), "an empty CAF is refused with a reason");
}

// a small SoundFont: "Piano" (bank 0, program 0: a stereo sound below C5, a mono one above, two loudness steps) and "Kit" (bank 128)
std::string soundFont() {
  const std::vector<float> l = sine(441, 1), r = sine(882, 1), m = sine(441, .5, 44100, .25f);
  std::string smpl = pcm16(l) + std::string(92, '\0') + pcm16(r) + std::string(92, '\0') + pcm16(m) + std::string(92, '\0');
  const uint32_t sl = 0, sr = (uint32_t)l.size() + 46, sm = sr + (uint32_t)r.size() + 46;
  auto name = [](std::string n) { n.resize(20, '\0'); return n; };
  auto gen = [](int id, int v) { return le((uint32_t)id, 2) + le((uint32_t)(uint16_t)v, 2); };
  auto range = [](int id, int lo, int hi) { return le((uint32_t)id, 2) + le((uint32_t)(lo | hi << 8), 2); };
  std::string igen, ibag, pgen, pbag;
  int ig = 0, pg = 0;
  auto izone = [&](const std::string& g) { ibag += le((uint32_t)ig, 2) + le(0, 2); igen += g; ig += (int)g.size() / 4; };
  auto pzone = [&](const std::string& g) { pbag += le((uint32_t)pg, 2) + le(0, 2); pgen += g; pg += (int)g.size() / 4; };
  izone(gen(38, -3986) + gen(48, 50));                                                              // for all: release 0.1 s, 5 dB written = 2 dB
  izone(range(43, 0, 71) + gen(17, -500) + gen(54, 1) + gen(53, 0));                                // left
  izone(range(43, 0, 71) + gen(17, 500) + gen(54, 1) + gen(53, 1));                                 // right
  izone(range(43, 72, 127) + range(44, 0, 63) + gen(51, 12) + gen(8, 8000) + gen(53, 2));
  izone(range(43, 72, 127) + range(44, 64, 127) + gen(57, 3) + gen(37, 200) + gen(53, 2));
  izone("");
  pzone(gen(52, 10) + gen(41, 0));
  pzone(range(43, 36, 40) + gen(41, 0));
  pzone("");
  const std::string inst = name("Inst") + le(0, 2) + name("EOI") + le(5, 2);
  const std::string phdr = name("Kit") + le(0, 2) + le(128, 2) + le(1, 2) + le(0, 12) + name("Piano") + le(0, 2) + le(0, 2) + le(0, 2) + le(0, 12) + name("EOP") + le(0, 2) + le(0, 2) + le(2, 2) + le(0, 12);
  auto shdr = [&](const char* n, uint32_t at, uint32_t len, uint32_t a, uint32_t b, int type) { return name(n) + le(at, 4) + le(at + len, 4) + le(at + a, 4) + le(at + b, 4) + le(44100, 4) + std::string("\x45\x00", 2) + le(0, 2) + le((uint32_t)type, 2); };
  const std::string sh = shdr("Left", sl, 44100, 4400, 44000, 4) + shdr("Right", sr, 44100, 4400, 44000, 2) + shdr("High", sm, 22050, 0, 0, 1) + name("EOS") + le(0, 26);
  const std::string info = "INFO" + chunk("ifil", le(2, 2) + le(1, 2)), pdta = "pdta" + chunk("phdr", phdr) + chunk("pbag", pbag) + chunk("pmod", std::string(10, '\0')) + chunk("pgen", pgen + gen(0, 0)) +
                                   chunk("inst", inst) + chunk("ibag", ibag) + chunk("imod", std::string(10, '\0')) + chunk("igen", igen + gen(0, 0)) + chunk("shdr", sh);
  const std::string body = "sfbk" + chunk("LIST", info) + chunk("LIST", "sdta" + chunk("smpl", smpl)) + chunk("LIST", pdta);
  return "RIFF" + le((uint32_t)body.size(), 4) + body;
}

void testSoundFont() {
  // the places in the file must rise: Piano (zone 0) goes before Kit (zone 1)
  std::string b = soundFont();
  const size_t kit = b.find(std::string("Kit") + std::string(17, '\0')), piano = b.find(std::string("Piano") + std::string(15, '\0'));
  std::string k = b.substr(kit, 38), p = b.substr(piano, 38);
  b.replace(kit, 38, p);
  b.replace(piano, 38, k);
  const std::string path = gOut + "/small.sf2";
  put(path, b);
  std::string err;
  const auto names = loops::soundFontPresets(path, err);
  check(names.size() == 2 && names[0].name == "Piano" && names[1].name == "Kit" && names[1].bank == 128, "a SoundFont lists its two sounds " + err);
  loops::Sampled s;
  check(loops::readSoundFont(path, 0, s, err) && s.zones.size() == 3 && s.sounds.size() == 2 && s.name == "Piano", "Piano: three zones, two sounds, left and right joined " + err);
  if (s.zones.size() == 3) {
    const auto &a = s.zones[0], &hi = s.zones[1], &loud = s.zones[2];
    check(a.lo == 0 && a.hi == 71 && a.pan == 0 && !s.sounds[(size_t)a.sound].R.empty() && a.loop == 1 && is(a.ls, 4400 / 44100.0) && is(a.le, 44000 / 44100.0) && a.root == 69, "its stereo zone loops and is rooted on A4");
    check(is(a.db, -2 + 3.01, .01) && is(a.env[4], .026, .001) && is(a.cents, 10), "level, release and the preset's fine tuning");
    check(hi.vlo == 1 && hi.vhi == 63 && is(hi.cents, 1210) && is(hi.fc, 830.6, 1) && loud.vlo == 64 && loud.group == 3 && is(loud.env[3], .1) && !loud.fc, "two loudness steps, each with its own values");
    check(a.layer != hi.layer && hi.layer != loud.layer, "zones sound side by side, they do not take turns");
    const auto& L = s.sounds[(size_t)a.sound];
    check(L.L.size() == 44100 && L.R.size() == 44100 && std::fabs(L.L[25] - .5f * (float)std::sin(kTwoPi * 441 * 25 / 44100.0)) < 1e-4f && std::fabs(L.R[25] - .5f * (float)std::sin(kTwoPi * 882 * 25 / 44100.0)) < 1e-4f, "left stays left");
  }
  check(loops::readSoundFont(path, 1, s, err) && s.zones.size() == 1 && s.zones[0].lo == 36 && s.zones[0].hi == 40, "Kit: only the keys its preset allows");
  check(!loops::readSoundFont(path, 9, s, err) && !err.empty(), "no such preset");
  put(gOut + "/cut.sf2", b.substr(0, b.size() - 300));
  loops::readSoundFont(gOut + "/cut.sf2", 0, s, err);  // must not fall over
  put(gOut + "/not.sf2", "hello");
  check(loops::soundFontPresets(gOut + "/not.sf2", err).empty() && !err.empty(), "what is no SoundFont is refused");
}

void testSfz() {
  const std::string d = gOut + "/sfz";
  fs::create_directories(d + "/My Samples");
  put(d + "/My Samples/Piano C4.wav", wavOf(sine(261.63, 1), chunk("smpl", le(0, 12) + le(60, 4) + le(0, 12) + le(1, 4) + le(0, 4) + le(0, 8) + le(2000, 4) + le(39999, 4) + le(0, 8))));
  put(d + "/My Samples/hat one.wav", wavOf(hits(.2, 1), ""));
  put(d + "/My Samples/hat two.wav", wavOf(hits(.2, 1), ""));
  put(d + "/more.txt", "<region> sample=hat one.wav key=$OPEN group=2 off_by=1 // open\n<region> sample=hat two.wav key=42 group=1\n");
  put(d + "/test.sfz", R"(/* a comment
over two lines */
#define $OPEN 46
<control> default_path=my samples\
<global> ampeg_release=0.3 amp_veltrack=50
<group> lokey=48 hikey=b4 volume=-6
<region> sample=Piano C4.wav lovel=1 hivel=80 pitch_keycenter=c4 tune=-5 pan=-50
<region> sample=Piano C4.wav lovel=81 hivel=127 pitch_keycenter=sample loop_mode=one_shot offset=4410
<region> sample=Piano C4.wav trigger=release
<region> sample=Piano C4.wav locc64=64
<region> sample=gone.wav key=20
<group> key=38 seq_length=2
<region> seq_position=1 sample=hat one.wav
<region> seq_position=2 sample=hat two.wav cutoff=2000 resonance=6
#include "more.txt"
)");
  loops::Sampled s;
  std::string err;
  const bool ok = loops::readSfz(d + "/test.sfz", s, err);
  check(ok && s.zones.size() == 6 && s.sounds.size() == 3 && s.missing == 1, "an SFZ file: six zones, three sounds, one missing (" + std::to_string(s.zones.size()) + ", " + std::to_string(s.sounds.size()) + ", " + std::to_string(s.missing) + ") " + err);
  if (s.zones.size() != 6) return;
  const auto& z = s.zones;
  check(z[0].lo == 48 && z[0].hi == 71 && z[0].root == 60 && z[0].cents == -5 && z[0].db == -6 && z[0].pan == -.5 && z[0].velTrack == .5 && is(z[0].env[4], .1), "note names, tuning, level, pan, velocity and release");
  check(z[0].loop == 1 && is(z[0].ls, 2000 / 44100.0) && is(z[0].le, 40000 / 44100.0), "the loop comes from the sample itself");
  check(z[1].root == 60 && z[1].loop == 3 && is(z[1].from, .1) && z[1].vlo == 81, "one-shot, offset, the sample's own key");
  check(z[2].layer == z[3].layer && z[2].lo == 38 && z[3].fc == 2000 && z[3].fq == 6 && z[0].layer != z[1].layer, "two that take turns share a layer");
  check(z[4].lo == 46 && z[4].group == 1 && z[5].lo == 42 && z[5].group == 1, "#include and #define; the closed hat stops the open one");
  put(d + "/round.sfz", "#define $ab bb$a$a\n#include \"$a$ab\"\n#define $K 4\n#define $KEY $K2\n<region> sample=My Samples/hat one.wav key=$KEY\n");  // the first two names could make each other for ever
  check(loops::readSfz(d + "/round.sfz", s, err) && s.zones.size() == 1 && s.zones[0].lo == 42, "names made of names are put in once, and a file ends " + err);
  {  // a sound for every key, too much together: neighbours join, never half the keyboard on its lowest sound
    const std::string big = d + "/big.wav", many = d + "/many";
    fs::create_directories(many);
    { std::ofstream f(big, std::ios::binary); const std::string h = wavOf(std::vector<float>(2000000, 0.f), ""); f.write(h.data(), (std::streamsize)h.size()); }
    std::string t;
    for (int k = 21; k <= 108; ++k) {
      const std::string n = many + "/" + std::to_string(k) + ".wav";
      std::error_code ec;
      fs::remove(n, ec);
      fs::create_hard_link(big, n, ec);
      if (ec) fs::copy_file(big, n, ec);
      t += "<region> sample=many/" + std::to_string(k) + ".wav key=" + std::to_string(k) + "\n";
    }
    put(d + "/big.sfz", t);
    const bool got = loops::readSfz(d + "/big.sfz", s, err);
    int wide = 0;
    std::set<int> keys;
    for (const auto& q : s.zones) { wide = std::max(wide, q.hi - q.lo + 1); for (int k = q.lo; k <= q.hi; ++k) keys.insert(k); }
    check(got && s.thinned && keys.size() == 88 && wide <= 6, "a large instrument is made smaller evenly (at most " + std::to_string(wide) + " keys on one sound, " + std::to_string(keys.size()) + " keys sound) " + err);
    fs::remove_all(many);
    fs::remove(big);
    s = {};
  }
  put(d + "/lost.sfz", "<region> sample=nothing.wav");
  check(!loops::readSfz(d + "/lost.sfz", s, err) && err.find("not found") != std::string::npos, "samples that are not there: " + err);
}

struct Rig {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  ui::ArrangeScreen* A;
  Song* S = nullptr;
  std::string dir;
  double now = 0;
  int W = 1440, H = 900, songs = 0;
  explicit Rig(const std::string& d) : dir(d) {
    fs::create_directories(d + "/settings");
    host.dir = d + "/settings";
    app = std::make_unique<AppCore>(host, 50, false);
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
    app->showArrangement(true);
    A = app->arrangement();
  }
  void fresh() {
    Value v;
    std::string err;
    if (!fm::json::read(R"({"bpm":120,"tracks":[{"id":"t1","kind":"audio","name":"Loops","color":"#f72585","vol":0.8,"pan":0,"fx":[],"clips":[]}]})", v, err)) check(false, err);
    app->ui().closeLayersAbove(nullptr);
    auto s = std::make_unique<Song>();
    s->openValue(v, "loops test " + std::to_string(++songs));
    s->writeAudio(dir + "/audio" + std::to_string(songs), err);
    A->openSong(std::move(s));
    S = A->song();
    settle();
  }
  void frame(double dt = 1 / 60.0) {
    now += dt;
    if (!app->needsFrame(now)) return;
    app->draw(surf->getCanvas(), W, H, 1, now);
    app->frameDone({2.0, -1, dt * 1000});
  }
  void settle(double s = .3) { for (double t = 0; t < s; t += 1 / 60.0) frame(); }
  bool until(const std::function<bool()>& f, double secs = 20) {
    for (int i = 0; i < secs * 200; ++i) { if (f()) return true; frame(); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    return f();
  }
  void shot(const std::string& name) {
    settle(.2);
    app->draw(surf->getCanvas(), W, H, 1, now, true);
    SkPixmap pm;
    surf->peekPixels(&pm);
    SkFILEWStream f((gOut + "/" + name + ".png").c_str());
    SkPngEncoder::Encode(&f, pm, {});
  }
  static ui::View* find(ui::View* v, const std::string& t) {
    if (v->hidden()) return nullptr;
    if (v->describe() == t) return v;
    for (auto& k : v->children()) if (ui::View* f = find(k.get(), t)) return f;
    return nullptr;
  }
  ui::View* findTop(const std::string& t) {
    auto ls = app->ui().layers();
    for (auto it = ls.rbegin(); it != ls.rend(); ++it) if (ui::View* f = find(*it, t)) return f;
    return nullptr;
  }
  bool click(const std::string& t) {
    ui::View* v = findTop(t);
    if (!v) { check(false, "no \"" + t + "\" to click"); return false; }
    const SkRect r = v->winRect();
    for (auto k : {PointerEvent::Move, PointerEvent::Down, PointerEvent::Up}) app->pointer({k, r.centerX(), r.centerY(), 0, 1, 0});
    frame();
    return true;
  }
  files::Pcm hear(const std::string& track, double beats) {
    files::Pcm got;
    bool done = false;
    song::Song::BouncePart part;
    part.tracks = {track};
    part.level = false;
    rest::renderPart(*app, part, 0, beats, 0, [&](files::Pcm a) { got = std::move(a); done = true; }, [&] { done = true; });
    until([&] { return done; });
    return got;
  }
};
double rmsOf(const files::Pcm& p, double a, double b) {
  double s = 0;
  size_t n = 0;
  for (size_t i = (size_t)(a * p.sr); i < (size_t)(b * p.sr) && i < p.L.size(); ++i, ++n) s += p.L[i] * p.L[i];
  return std::sqrt(s / (double)std::max<size_t>(1, n));
}

// a REX loop written by the library that reads it: three slices of a 2.4 s loop, 4 beats at 100, the middle one muted if asked
std::string rexOf(const std::vector<float>& x, bool muted) {
  VLError e = VL_OK;
  const VLFile f = vl_create_new(1, 44100, 100000, &e);
  if (!f) return {};
  VLFileInfo i{};
  vl_get_info(f, &i);
  i.original_tempo = 100000;
  i.ppq_length = 4 * 15360;
  i.total_frames = i.loop_end = 105840;  // the length counts before the slices come
  vl_set_info(f, &i);
  const int at[4] = {0, 26460, 52920, 105840};  // beats 0, 1 and 2
  for (int k = 0; k < 3; ++k) vl_add_slice(f, at[k] / 26460 * 15360, x.data() + at[k], nullptr, at[k + 1] - at[k]);
  if (muted) vl_set_slice_info(f, 1, VL_SLICE_FLAG_MUTED, 0x7fff);
  size_t n = 0;
  vl_save_to_memory(f, nullptr, &n);
  std::string b(n, '\0');
  e = vl_save_to_memory(f, b.data(), &n);
  vl_close(f);
  b.resize(n);
  return e == VL_OK ? b : std::string();
}

void testRex(Rig& R) {
  const std::vector<float> x = hits(2.4, .3);
  const std::string path = gOut + "/Break.rx2", bytes = rexOf(x, false);
  put(path, bytes);
  files::Pcm p;
  std::string err;
  check(loops::isRex(bytes) && !loops::isRex(wavOf(x, "")) && files::readAudio(path, p, err), "a REX loop opens " + err);
  check(p.loop && is(p.loop->bpm, 100, .01) && is(p.loop->beats, 4) && p.loop->cuts.size() == 2 && is(p.loop->cuts[0], .6, 1e-3) && is(p.loop->cuts[1], 1.2, 1e-3), "4 beats at 100 BPM, cut at .6 and 1.2 s");
  double xy = 0, xx = 0, off = 0;
  for (size_t i = 0; i < std::min(p.L.size(), x.size()); ++i) xy += p.L[i] * x[i], xx += x[i] * x[i];
  const double g = xy / xx;
  for (size_t i = 0; i < std::min(p.L.size(), x.size()); ++i) off = std::max(off, std::fabs(p.L[i] - g * x[i]));
  check(std::llabs((long long)p.L.size() - (long long)x.size()) <= 1 && off < 2e-4 && g > .8 && g <= 1.001, "its sound is the recording (gain " + std::to_string(g) + ", off " + std::to_string(off) + ")");
  put(gOut + "/muted.rx2", rexOf(x, true));
  check(files::readAudio(gOut + "/muted.rx2", p, err) && p.L.size() > 100000 && std::fabs(p.L[26460 + 100]) == 0 && std::fabs(p.L[52920 + 100]) > 0, "a muted slice is silent " + err);
  std::string cut = bytes;
  cut.resize(bytes.size() / 2);
  put(gOut + "/cut.rx2", cut);
  const bool half = files::readAudio(gOut + "/cut.rx2", p, err);
  check(!half && !err.empty(), "half a file is refused: " + err);
  err.clear();
  smp::Pcm q;
  check(smp::isAudioFile("A.RX2") && smp::isAudioFile("a.rcy") && smp::decodeFile(path, q, 1, &err) && q.L.size() == 44100 && q.R.size() == 44100 && q.loop && is(q.loop->bpm, 100, .01), "the Samples tab hears it and knows its tempo " + err);

  R.fresh();
  check(R.app->placeSound(path, 0, 0) && R.S->tracks[0].clips.size() == 1, "it is placed in the song");
  if (R.S->tracks[0].clips.empty()) return;
  const std::string id = R.S->tracks[0].clips[0].id, file = gOut + "/rex.421";
  check(R.S->tracks[0].clips[0].warpOn && is(R.S->tracks[0].clips[0].len, 4, 1e-3), "and follows the song: 4 beats long at 120");
  check(R.S->save(file, err), "saved " + err);
  auto again = std::make_unique<Song>();
  check(again->open(file, err) && again->audio.at(again->tracks[0].clips[0].buf).cuts.size() == 2, "opened again with its slices " + err);
  check(R.S->splitAtHits(id, .5) && R.S->tracks[0].clips.size() == 3, "Split at hits cuts at its slices");
}

void testSong(Rig& R) {
  R.fresh();
  const std::string loop = gOut + "/Break.wav", shot = gOut + "/Kick 90bpm.wav";
  put(loop, wavOf(hits(2.4, .3), acid(0, 60, 4, 100) + cues({13230, 26460, 52920})));  // 4 beats at 100, cut at .3 .6 1.2 s
  put(shot, wavOf(hits(2.4, .3), acid(1, 60, 0, 0)));
  R.A->autoWarp = false;
  check(R.app->placeSound(loop, 0, 0) && R.S->tracks[0].clips.size() == 1, "the loop is placed");
  if (R.S->tracks[0].clips.empty()) return;
  {
    const song::Clip& c = R.S->tracks[0].clips[0];
    check(c.warpOn && is(c.len, 4, 1e-3) && R.S->history().undoSteps().size() == 1, "it follows the song by itself: 4 beats long at 120, one undo step");
    check(R.S->audio.at(c.buf).cuts.size() == 3, "its cuts are kept with the recording");
  }
  R.app->placeSound(shot, 0, 8);
  check(R.S->tracks[0].clips.size() == 2 && !R.S->tracks[0].clips[1].warpOn, "a one-shot stays as it is");
  R.A->autoWarp = true;
  R.app->placeSound(shot, 0, 16);
  check(R.S->tracks[0].clips.size() == 3 && !R.S->tracks[0].clips[2].warpOn, "also when new clips warp by themselves");

  const std::string id = R.S->tracks[0].clips[0].id, file = gOut + "/kept.421";
  auto b = std::make_shared<clipfx::Buf>();
  b->sr = 44100;
  b->ch = {hits(2.4, .3)};
  rest::SliceCuts k;
  check(k.take(*R.app, id, b) && k.mode == "file", "the Slices tab starts with the file's own slices");
  k.find();
  const auto sl = k.slices();
  check(sl.size() == 4 && is(sl[1].first, .3, 1e-3) && is(sl[3].first, 1.2, 1e-3), "four slices where the file cuts");
  check(is(k.beat(1.2), 2, 1e-2), "the cut at 1.2 s is beat 2");
  k.mode = "grid";
  check(k.take(*R.app, id, b) && k.mode == "grid", "another choice stays for this clip");

  std::string err;
  check(R.S->save(file, err), "saved " + err);
  auto again = std::make_unique<Song>();
  check(again->open(file, err) && again->tracks[0].clips[0].warpOn && again->audio.at(again->tracks[0].clips[0].buf).cuts.size() == 3, "opened again: warp and cuts are there " + err);

  check(R.S->splitAtHits(id, .5), "Split at hits");
  std::vector<double> at;
  for (auto& c : R.S->tracks[0].clips) if (c.start < 4) at.push_back(c.start);
  std::sort(at.begin(), at.end());
  check(at.size() == 4 && is(at[1], .5, 1e-2) && is(at[2], 1, 1e-2) && is(at[3], 2, 1e-2), "cuts at the file's slices");
  R.A->edited(true);
  R.shot("loops");
}

void testSampled(Rig& R) {
  R.fresh();
  const std::string font = gOut + "/small.sf2";
  rest::openSampled(*R.app, font, 0);
  R.settle();
  check(R.findTop("SoundFont sounds") && R.findTop("Kit"), "a SoundFont with two sounds shows its list");
  R.shot("soundfont");
  R.click("Piano");
  R.until([&] { return R.S->tracks.size() == 2; });
  check(R.S->tracks.size() == 2 && R.S->tracks[1].name == "Piano", "Piano is on a new track");
  if (R.S->tracks.size() != 2) return;
  Value inst = R.S->trackValue(1).get("inst");
  check(inst.get("preset").str() == "sampler" && inst.get("npz").size() == 3 && inst.get("npz").at(0).get("ls").num() > 0 && inst.get("ftype").str() == "lowpass", "a Sampler with its three zones");
  check(R.S->history().undoSteps().size() == 1, "one undo step");
  rest::openZones(*R.app, R.S->tracks[1].id);
  R.settle();
  R.shot("zones");
  R.app->ui().closeLayersAbove(nullptr);
  if (gEngine) {
    R.S->editTrack(1, "Notes", [&](Value& v) {
      Value clips;
      std::string e;
      fm::json::read(R"([{"id":"n1","name":"Notes","start":0,"len":8,"off":0,"notes":[{"s":0,"l":4,"p":69,"v":1},{"s":6,"l":1,"p":81,"v":1}]}])", clips, e);
      v = fm::objWith(v, fm::key("clips"), clips);
      return true;
    });
    R.A->edited(true);
    R.settle();
    const files::Pcm p = R.hear(R.S->tracks[1].id, 8);
    int up = 0;
    for (size_t i = (size_t)(1.0 * p.sr) + 1; i < (size_t)(1.5 * p.sr) && i < p.L.size(); ++i) up += p.L[i - 1] < 0 && p.L[i] >= 0;
    check(rmsOf(p, 1.4, 1.9) > .05 && std::abs(up - 222) <= 2, "421Thalamus holds the note past its 1 s sound, at its pitch (" + std::to_string(up) + ")");
    check(rmsOf(p, 2.3, 2.9) < 1e-4 && rmsOf(p, 3.0, 3.1) > .01, "it ends with the key; the high zone sounds after it");
  }
  std::string err;
  const std::string file = gOut + "/sampled.421";
  check(R.S->save(file, err), "saved " + err);
  auto again = std::make_unique<Song>();
  check(again->open(file, err) && again->tracks.size() == 2 && again->trackValue(1).get("inst").get("npz").size() == 3 && again->audio.count(std::string(again->trackValue(1).get("inst").get("npz").at(0).get("f").str())), "opened again with its sounds " + err);
  R.app->placeSound(gOut + "/sfz/test.sfz", 1, 0);
  R.until([&] { return R.S->tracks.size() == 3; });
  check(R.S->tracks.size() == 3 && R.S->tracks[2].name == "test", "an SFZ file from the Files tab: a new track under it");
}
int readReal(const std::string& path) {
  std::string err;
  auto line = [&](const std::string& name, bool ok, const loops::Sampled& s) {
    size_t n = 0;
    double top = 0;
    for (auto& a : s.sounds) { n += a.L.size() + a.R.size(); for (float v : a.L) top = std::max(top, (double)std::fabs(v)); }
    int loops = 0;
    for (auto& z : s.zones) loops += z.loop == 1 || z.loop == 2;
    std::printf("%s %-24s %zu zones, %d loop, %zu sounds, %.1f MB, peak %.2f%s%s %s\n", ok ? "ok  " : "FAIL", name.c_str(), s.zones.size(), loops, s.sounds.size(), (double)n * 4 / 1e6, top,
                s.thinned ? ", thinned" : "", s.missing ? (", missing " + std::to_string(s.missing)).c_str() : "", err.c_str());
    return ok;
  };
  loops::Sampled s;
  if (loops::isSoundFont(path)) {
    const auto p = loops::soundFontPresets(path, err);
    int bad = p.empty();
    for (size_t i = 0; i < p.size(); ++i) { const bool ok = loops::readSoundFont(path, i, s, err); bad += !line(p[i].name, ok, s); }
    return bad ? 1 : 0;
  }
  if (loops::isSampled(path)) { const bool ok = loops::readSfz(path, s, err); return line(s.name, ok, s) ? 0 : 1; }
  files::Pcm a;
  const bool ok = files::readAudio(path, a, err);
  const auto i = a.loop ? *a.loop : loops::LoopInfo();
  std::printf("%zu frames at %g, %g BPM, %g beats, key %d %d, one-shot %d, %zu cuts\n", a.frames(), a.sr, i.bpm, i.beats, i.root, i.minor, (int)i.oneShot, i.cuts.size());
  return ok ? 0 : 1;
}
}  // namespace

int main(int argc, char** argv) {
  gOut = "loops-out";
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--out" && i + 1 < argc) gOut = argv[++i];
    else if (a == "--engine") gEngine = true;
    else if (a == "--read" && i + 1 < argc) return readReal(argv[i + 1]);
  }
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  fs::create_directories(gOut);
  gOut = fs::absolute(gOut).string();
#ifdef FN_ENGINE
  if (gEngine) song::useThalamus(argv[0]);
#else
  if (gEngine) check(false, "--engine needs a build with FN_ENGINE");
#endif
  testInfo();
  testSoundFont();
  testSfz();
  {
    Rig R(gOut + "/app");
    testRex(R);
    testSong(R);
    testSampled(R);
  }
  std::printf("loops test: %d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
