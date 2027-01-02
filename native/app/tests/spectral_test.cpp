// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP, worker spectral): headless checks of the repair devices, the spectral edits and the Spectrum
// view (synthetic signals: clicks removed, hum down by N dB, noise gated, room tail and S sounds turned down; edits by
// time, band, harmonics and brush; Delete / Extract / Heal; the window drawn to a PNG).
//   fortuan_native_spectral_test --out DIR      (exit code 0 = every check passed)
#include <thread>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <random>
#include <string>

#include "core/app_core.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"
#include "spectral/edits.h"
#include "spectral/repair.h"
#include "spectral/view.h"

namespace fs = std::filesystem;
using namespace fn;
using namespace fn::spectral;
using frame::Json;

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
std::string f1(double v) { char b[32]; std::snprintf(b, sizeof b, "%.1f", v); return b; }

const double SR = 48000;
std::vector<float> tone(double hz, double amp, double secs, double sr = SR) {
  std::vector<float> x((size_t)(secs * sr));
  for (size_t i = 0; i < x.size(); ++i) x[i] = (float)(amp * std::sin(2 * kPi * hz * i / sr));
  return x;
}
void addTo(std::vector<float>& a, const std::vector<float>& b, int64_t at = 0) {
  for (size_t i = 0; i < b.size() && at + (int64_t)i < (int64_t)a.size(); ++i) a[at + i] += b[i];
}
std::vector<float> noise(double rmsDbfs, double secs, unsigned seed = 1) {
  std::mt19937 rng(seed);
  std::normal_distribution<float> nd(0.f, (float)std::pow(10.0, rmsDbfs / 20));
  std::vector<float> x((size_t)(secs * SR));
  for (auto& v : x) v = nd(rng);
  return x;
}
int64_t S(double sec) { return (int64_t)(sec * SR); }

void testFftStft() {
  Chans c = {noise(-10, 1, 3), noise(-10, 1, 4)};
  Chans o = c;
  stftGains(o, 2048, 512, [](int, int64_t, const float*, float*) { return true; });
  double e = 0;
  for (int k = 0; k < 2; ++k) for (size_t i = 0; i < c[k].size(); ++i) e = std::max(e, (double)std::fabs(o[k][i] - c[k][i]));
  check(e < 1e-4, "STFT -> ISTFT gives the signal back (max error " + std::to_string(e) + ")");
  check(std::fabs(toneDb(tone(1000, 0.5, 1), SR, 1000) - 20 * std::log10(0.5)) < 0.2, "tone meter reads a 0.5 sine as -6 dB");
}

void testDeclick() {
  auto clean = tone(440, 0.3, 2);
  auto x = clean;
  std::mt19937 rng(7);
  int placed = 0;
  for (int i = 0; i < 20; ++i) {
    int64_t at = S(0.05) + (int64_t)(rng() % (uint32_t)S(1.9));
    x[at] += 0.9f; x[at + 1] -= 0.7f; x[at + 2] += 0.4f;
    ++placed;
  }
  auto errDb = [&](const std::vector<float>& y) {
    std::vector<float> d(y.size());
    for (size_t i = 0; i < y.size(); ++i) d[i] = y[i] - clean[i];
    return rmsDb(d);
  };
  double before = errDb(x);
  Chans c = {x};
  Module m;
  m.on = true;
  m.p = {{"s", 55}, {"ml", 4}};
  int n = declick(c, SR, m);
  double after = errDb(c[0]);
  check(n >= 18 && n <= 24, "De-click finds the clicks (" + std::to_string(n) + " of " + std::to_string(placed) + ")");
  check(before - after >= 20, "De-click: click energy down by " + f1(before - after) + " dB (>= 20)");
  Chans q = {tone(440, 0.3, 1)};
  check(declick(q, SR, m) == 0, "De-click leaves a clean tone alone");
}

// a click on one side only, and one that goes up on the left and down on the right (none in the sum of both)
void testDeclickSides() {
  const std::vector<float> clean = tone(440, .3, 1);
  Module m;
  m.on = true;
  Chans one{clean, clean};
  one[0][20000] += .8f;
  check(declick(one, SR, m) == 1 && one[1] == clean, "De-click leaves the side without the click as it is");
  Chans c{clean, clean};
  c[0][20000] += .5f;
  c[1][20000] -= .5f;
  const int n = declick(c, SR, m);
  float off = 0;
  for (int s = 0; s < 2; ++s) for (int i = 19950; i < 20050; ++i) off = std::max(off, std::fabs(c[(size_t)s][(size_t)i] - clean[(size_t)i]));
  check(n == 1 && off < .05f, "De-click fills a click that is opposite on both sides (" + std::to_string(off) + " left)");
}

// both ends of a recording that hums from its first sample to its last
void testDehumEnds() {
  for (const double w : {2., 12.}) {
    std::vector<float> x((size_t)S(2));
    for (size_t i = 0; i < x.size(); ++i) x[i] = (float)(.3 * std::sin(2 * kPi * 50 * (double)i / SR + 1) + .3 * std::sin(2 * kPi * 1000 * (double)i / SR));
    Chans c{x};
    Module m;
    m.on = true;
    m.p = {{"f", 50}, {"h", 4}, {"d", 40}, {"w", w}};
    dehum(c, SR, m);
    auto hum = [&](double a) { return toneDb(std::vector<float>(c[0].begin() + S(a), c[0].begin() + S(a + .1)), SR, 50); };
    check(c[0].size() == x.size() && hum(0) < -45 && hum(1.9) < -45, "De-hum works from the first to the last moment (" + f1(hum(0)) + " and " + f1(hum(1.9)) + " dB, " + f1(hum(1)) + " in the middle)");
  }
}

void testDehum() {
  for (double mains : {50.0, 60.0}) {
    auto x = tone(1000, 0.2, 3);
    addTo(x, tone(mains, 0.1, 3));
    addTo(x, tone(mains * 2, 0.05, 3));
    addTo(x, tone(mains * 3, 0.03, 3));
    Chans c = {x, x};
    check(detectHum(c, SR) == mains, "De-hum finds " + f1(mains) + " Hz mains");
    double h0 = toneDb(c[0], SR, mains, S(0.5), S(2.5)), h2 = toneDb(c[0], SR, mains * 2, S(0.5), S(2.5)), k0 = toneDb(c[0], SR, 1000, S(0.5), S(2.5));
    Module m;
    m.on = true;
    m.p = {{"f", 0}, {"h", 4}, {"d", 30}, {"w", 12}};
    double f = dehum(c, SR, m);
    double h0b = toneDb(c[0], SR, mains, S(0.5), S(2.5)), h2b = toneDb(c[0], SR, mains * 2, S(0.5), S(2.5)), k0b = toneDb(c[0], SR, 1000, S(0.5), S(2.5));
    check(f == mains && h0 - h0b >= 20 && h2 - h2b >= 20, "De-hum " + f1(mains) + " Hz: fundamental down " + f1(h0 - h0b) + " dB, 2nd harmonic " + f1(h2 - h2b) + " dB (>= 20)");
    check(std::fabs(k0 - k0b) < 0.5, "De-hum keeps a 1 kHz tone (" + f1(k0b - k0) + " dB)");
  }
}

void testDenoise() {
  auto x = noise(-46, 3, 11);
  auto t = tone(1000, 0.3, 1);
  addTo(x, t, S(1));
  for (int learned = 0; learned < 2; ++learned) {
    Chans c = {x};
    Module m;
    m.on = true;
    m.p = {{"r", 24}, {"s", 60}, {"sm", 30}};
    if (learned) m.np = learnNoise(Chans{std::vector<float>(x.begin(), x.begin() + S(0.9))}, SR);
    double n0 = rmsDb(c[0], S(0.1), S(0.8)), k0 = toneDb(c[0], SR, 1000, S(1.2), S(1.8));
    spectralRepair(c, SR, &m, nullptr, nullptr);
    double n1 = rmsDb(c[0], S(0.1), S(0.8)), k1 = toneDb(c[0], SR, 1000, S(1.2), S(1.8));
    std::string how = learned ? "learned print" : "auto print";
    check(n0 - n1 >= 10, "De-noise (" + how + "): noise down " + f1(n0 - n1) + " dB (>= 10)");
    check(std::fabs(k1 - k0) < 1.5, "De-noise (" + how + ") keeps the tone (" + f1(k1 - k0) + " dB)");
  }
}

void testDereverb() {
  // dry: short noise bursts every 0.5 s; wet: + an exponentially decaying noise tail (T60 1.2 s)
  std::vector<float> dry((size_t)S(3), 0.f);
  for (int b = 0; b < 6; ++b) addTo(dry, noise(-10, 0.02, 20 + b), S(0.5 * b));
  auto tail = noise(-14, 1.5, 99);
  for (size_t i = 0; i < tail.size(); ++i) tail[i] *= (float)std::exp(-6.9 * (double)i / (1.2 * SR));
  std::vector<float> wet = dry;
  for (int b = 0; b < 6; ++b) addTo(wet, tail, S(0.5 * b) + S(0.02));
  Chans c = {wet};
  Module m;
  m.on = true;
  m.p = {{"a", 70}, {"t", 1.2}, {"r", 18}};
  double tl0 = rmsDb(c[0], S(1.2), S(1.45)), br0 = rmsDb(c[0], S(1.0), S(1.02));
  spectralRepair(c, SR, nullptr, &m, nullptr);
  double tl1 = rmsDb(c[0], S(1.2), S(1.45)), br1 = rmsDb(c[0], S(1.0), S(1.02));
  check(tl0 - tl1 >= 3, "De-reverb: room tail down " + f1(tl0 - tl1) + " dB (>= 3)");
  check(br0 - br1 < 3, "De-reverb keeps the hits (" + f1(br1 - br0) + " dB)");
}

void testDeess() {
  auto x = tone(300, 0.3, 2);
  auto s = tone(8000, 0.3, 0.2);
  addTo(x, s, S(0.8));
  Chans c = {x};
  Module m;
  m.on = true;
  m.p = {{"f", 6000}, {"th", -30}, {"r", 10}};
  double s0 = toneDb(c[0], SR, 8000, S(0.85), S(0.95)), l0 = toneDb(c[0], SR, 300, S(0.2), S(0.6));
  spectralRepair(c, SR, nullptr, nullptr, &m);
  double s1 = toneDb(c[0], SR, 8000, S(0.85), S(0.95)), l1 = toneDb(c[0], SR, 300, S(0.2), S(0.6));
  check(s0 - s1 >= 6, "De-ess: the S sound down " + f1(s0 - s1) + " dB (>= 6)");
  check(std::fabs(l1 - l0) < 0.3, "De-ess keeps the low tone (" + f1(l1 - l0) + " dB)");
}

void testRepairJson() {
  bool ok = false;
  Json sp = Json::parse(R"({"rp":{"hum":{"on":true,"p":{"f":50,"h":4,"d":30,"w":12}},"click":{"on":false},"noise":{"ab":1,"p":{}}}})", &ok);
  Repair r = parseRepair(sp);
  check(ok && r.hum.on && !r.click.on && !r.noise.on && !r.verb.on && r.hum.get("f") == 50, "repair data: on / off / Before read as the page writes them");
  auto x = tone(1000, 0.2, 2);
  addTo(x, tone(50, 0.1, 2));
  Chans c = {x};
  RepairInfo info = repairStage(c, SR, sp);
  check(info.humHz == 50 && toneDb(c[0], SR, 50, S(0.5), S(1.5)) < -40, "repairStage (order 50) runs De-hum from the clip's JSON");
}

// spectral edits; spb = 24000 (120 BPM)
const double SPB = 24000;
double sec2b(double s) { return s * SR / SPB; }

void testEdits() {
  auto base = tone(440, 0.3, 2);
  addTo(base, tone(3000, 0.2, 2));
  {  // band: take out 2.5-3.5 kHz for the whole clip
    Chans c = {base};
    Edit e; e.op = "erase"; e.k = "box"; e.t0 = 0; e.t1 = sec2b(2); e.f0 = 2500; e.f1 = 3500;
    double a0 = toneDb(c[0], SR, 3000, S(0.5), S(1.5)), b0 = toneDb(c[0], SR, 440, S(0.5), S(1.5));
    applyEdits(c, SR, SPB, {e});
    double a1 = toneDb(c[0], SR, 3000, S(0.5), S(1.5)), b1 = toneDb(c[0], SR, 440, S(0.5), S(1.5));
    check(a0 - a1 >= 30, "frequency selection, Delete (take out): 3 kHz down " + f1(a0 - a1) + " dB (>= 30)");
    check(std::fabs(b1 - b0) < 1, "frequency selection keeps 440 Hz (" + f1(b1 - b0) + " dB)");
    // Extract the same band: extract + delete = the original
    Chans ex = extract(Chans{base}, SR, SPB, e);
    double ea = toneDb(ex[0], SR, 3000, S(0.5), S(1.5)), eb = toneDb(ex[0], SR, 440, S(0.5), S(1.5));
    check(std::fabs(ea - a0) < 1 && eb < b0 - 30, "Extract holds the 3 kHz tone (" + f1(ea - a0) + " dB) and not 440 Hz (" + f1(eb - b0) + " dB)");
    std::vector<float> d(base.size());
    for (size_t i = 0; i < d.size(); ++i) d[i] = c[0][i] + ex[0][i] - base[i];
    check(rmsDb(d) < -60, "Delete + Extract = the clip again (difference " + f1(rmsDb(d)) + " dBFS)");
    int64_t st = 0;
    Edit tsel = e; tsel.t0 = sec2b(0.5); tsel.t1 = sec2b(1.0);
    Chans tr = extract(Chans{base}, SR, SPB, tsel, 2048, true, &st);
    Chans pv = renderSelection(Chans{base}, SR, SPB, tsel);
    check(st == S(0.5) && (int64_t)tr[0].size() == S(0.5) && pv[0].size() == tr[0].size(), "Extract trimmed / Hear the selection: only the selection's time span");
    // a box later in the clip: nothing but the box's sound comes out, also in the first frames before it
    Edit later; later.k = "box"; later.t0 = sec2b(1.2); later.t1 = sec2b(1.5); later.f0 = 2500; later.f1 = 3600;
    Chans lx = extract(Chans{tone(440, 0.5, 2)}, SR, SPB, later);
    check(rmsDb(lx[0]) < -60, "Extract of an area the sound is not in: silence (" + f1(rmsDb(lx[0])) + " dBFS)");
  }
  {  // time range: 0.5-1.0 s, all frequencies
    Chans c = {base};
    Edit e; e.op = "erase"; e.k = "box"; e.t0 = sec2b(0.5); e.t1 = sec2b(1.0); e.f0 = 0; e.f1 = 24000;
    applyEdits(c, SR, SPB, {e});
    double in = rmsDb(c[0], S(0.6), S(0.9)) - rmsDb(base, S(0.6), S(0.9));
    std::vector<float> d(base.size());
    for (size_t i = 0; i < d.size(); ++i) d[i] = c[0][i] - base[i];
    check(in <= -40, "time selection, Delete: " + f1(in) + " dB inside (<= -40)");
    check(rmsDb(d, 0, S(0.4)) < -80 && rmsDb(d, S(1.1), S(2)) < -80, "time selection leaves the rest untouched");
  }
  {  // two boxes minus one: 3 kHz goes at 0.2-0.8 s and 1.2-1.8 s, but stays at 1.4-1.6 s; saved and read back
    auto box = [](double a, double b, double f0, double f1) { Edit e; e.t0 = sec2b(a); e.t1 = sec2b(b); e.f0 = f0; e.f1 = f1; return e; };
    Edit cut = box(1.35, 1.65, 2000, 4000);
    cut.sub = true;
    Edit e = joined({box(.2, .8, 2500, 3500), box(1.2, 1.8, 2500, 3500), cut});
    e.op = "erase";
    e = parseEdit(frame::Json::parse(editJson(e).dump()));
    Chans c = {base};
    applyEdits(c, SR, SPB, {e});
    auto down = [&](double a, double b) { return toneDb(base, SR, 3000, S(a), S(b)) - toneDb(c[0], SR, 3000, S(a), S(b)); };
    check(e.parts.size() == 3 && down(.35, .65) > 30 && down(1.24, 1.3) > 20 && down(1.7, 1.76) > 20, "several shapes at once: each part is taken out");
    check(std::fabs(down(1.45, 1.55)) < 1 && std::fabs(down(.95, 1.05)) < 1, "what was taken away from the selection stays, and so does what lies between");
  }
  {  // harmonics of 200 Hz, attenuate 24 dB
    std::vector<float> x((size_t)S(2), 0.f);
    for (int h = 1; h <= 5; ++h) addTo(x, tone(200 * h, 0.1, 2));
    addTo(x, tone(1500, 0.1, 2));
    Chans c = {x};
    Edit e; e.op = "att"; e.db = 24; e.k = "harm"; e.t0 = 0; e.t1 = sec2b(2); e.f = 200; e.n = 5; e.w = 0.6;
    applyEdits(c, SR, SPB, {e});
    double worst = 100;
    for (int h = 1; h <= 5; ++h) worst = std::min(worst, toneDb(x, SR, 200 * h, S(0.5), S(1.5)) - toneDb(c[0], SR, 200 * h, S(0.5), S(1.5)));
    double keep = toneDb(c[0], SR, 1500, S(0.5), S(1.5)) - toneDb(x, SR, 1500, S(0.5), S(1.5));
    check(worst >= 18, "harmonics selection, Delete -24 dB: every harmonic down >= " + f1(worst) + " dB (>= 18)");
    check(std::fabs(keep) < 1, "harmonics selection keeps 1.5 kHz (" + f1(keep) + " dB)");
  }
  {  // brush along a 2 kHz tone from 0.5 to 1.0 s
    auto x = tone(2000, 0.3, 2);
    addTo(x, tone(500, 0.1, 2));
    Chans c = {x};
    Edit e; e.op = "erase"; e.k = "brush"; e.rt = sec2b(0.05); e.rf = 0.2;
    for (double t = 0.5; t <= 1.0001; t += 0.02) e.pts.emplace_back(sec2b(t), 2000);
    applyEdits(c, SR, SPB, {e});
    double d2 = toneDb(c[0], SR, 2000, S(0.6), S(0.9)) - toneDb(x, SR, 2000, S(0.6), S(0.9));
    double d5 = toneDb(c[0], SR, 500, S(0.6), S(0.9)) - toneDb(x, SR, 500, S(0.6), S(0.9));
    check(d2 <= -15 && std::fabs(d5) < 1, "brush selection: 2 kHz " + f1(d2) + " dB, 500 Hz " + f1(d5) + " dB");
  }
  {  // Heal: a loud 2 kHz burst in a quiet noise bed is filled from the level around it
    auto x = noise(-40, 2, 5);
    auto b = tone(2000, 0.5, 0.2);
    addTo(x, b, S(1.0));
    Chans c = {x};
    Edit e; e.op = "heal"; e.k = "box"; e.t0 = sec2b(1.0); e.t1 = sec2b(1.2); e.f0 = 0; e.f1 = 24000;
    double bed = rmsDb(x, S(0.3), S(0.8)), was = rmsDb(x, S(1.03), S(1.17));
    applyEdits(c, SR, SPB, {e});
    double now = rmsDb(c[0], S(1.03), S(1.17));
    check(was - bed > 25 && std::fabs(now - bed) < 4, "Heal: the burst (+" + f1(was - bed) + " dB) now " + f1(now - bed) + " dB from the level around it");
  }
  {  // JSON round trip + stage + eab (Before)
    Edit e; e.id = "e1"; e.op = "att"; e.db = 18; e.k = "harm"; e.t0 = 1; e.t1 = 2; e.f = 110; e.n = 6; e.w = 0.5;
    Json sp = Json::object();
    Json a = Json::array(); a.push(editJson(e));
    sp.set("edits", a);
    auto back = parseEdits(sp);
    check(back.size() == 1 && back[0].op == "att" && back[0].db == 18 && back[0].k == "harm" && back[0].n == 6, "edit JSON round trip");
    sp.set("eab", true);
    check(parseEdits(sp).empty() && parseEdits(sp, false).size() == 1, "sp.eab (Before) mutes the edits in the stage, the list keeps them");
    sp.set("eab", false);
    Chans c = {base};
    Edit z; z.op = "erase"; z.k = "box"; z.t0 = 0; z.t1 = sec2b(2); z.f0 = 2500; z.f1 = 3500;
    Json a2 = Json::array(); a2.push(editJson(z));
    sp.set("edits", a2);
    spectralStage(c, SR, sp, SPB);
    check(toneDb(c[0], SR, 3000, S(0.5), S(1.5)) < -40, "spectralStage (order 55) runs the clip's edits");
  }
}

// Heal where there is no sound before or after the selection
void testHealEnds() {
  const std::vector<float> x = noise(-20, 2);
  auto heal = [&](double a, double b) {
    Edit e;
    e.op = "heal";
    e.t0 = a;
    e.t1 = b;
    e.f0 = 20;
    e.f1 = 20000;
    Chans c{x};
    applyEdits(c, SR, SR, {e});
    return rmsDb(c[0], S(a), S(b)) + 20;
  };
  const double start = heal(0, .1), end = heal(1.9, 2), all = heal(0, 2);
  check(std::fabs(start) < 2 && std::fabs(end) < 2, "Heal at the start and the end takes the level of the side that is there (" + f1(start) + " and " + f1(end) + " dB)");
  check(std::fabs(all) < .5, "Heal over the whole clip leaves it: there is nothing beside it (" + f1(all) + " dB)");
}

// settings no slider can give
void testBadSettings() {
  bool ok = false;
  Chans c{noise(-14, 2)};
  repairStage(c, SR, Json::parse(R"({"rp":{"noise":{"on":true,"p":{"r":12,"s":60,"sm":-200}},"ess":{"on":true,"p":{"f":-5000,"th":-30,"r":8}}}})", &ok));
  check(ok && std::all_of(c[0].begin(), c[0].end(), [](float v) { return std::fabs(v) < 2; }), "a damaged setting in the song does not make the sound explode");
}

// a shape moved in the picture with the linear scale
void testShift() {
  Edit e;
  e.f0 = 400;
  e.f1 = 800;
  shiftShape(e, 1, -5000, SR);
  check(e.t0 == 1 && e.f0 >= 0 && std::fabs(e.f1 - e.f0 - 400) < 1e-6, "pulled past the bottom a box keeps its height");
  Edit h;
  h.k = "harm";
  h.f = 200;
  shiftShape(h, 0, -5000, SR);
  check(h.f >= 20 && insideShape(h, 0, h.f, 1), "and a tone with its overtones can still be picked up");
}

// ---- the window, through a fake model
struct FakeModel : SpectralModel {
  Chans audio;
  Json spv = Json::object();
  int setCount = 0, extracts = 0, previews = 0;
  size_t extractLen = 0, previewLen = 0;
  std::string sel = "c1";
  std::string selectedAudioClip() const override { return sel; }
  std::string clipName(const std::string&) const override { return "Voice take 3"; }
  bool clipAudio(const std::string&, Chans& out, double& sr, double& spb) override { out = audio; sr = SR; spb = SPB; return true; }
  Json sp(const std::string&) const override { return spv; }
  void setSp(const std::string&, const Json& s, const std::string&) override { spv = s; ++setCount; }
  int heardN = 0;
  void heard(bool) override { ++heardN; }
  void extracted(const std::string&, const Chans& b, double, int64_t) override { ++extracts; extractLen = b.empty() ? 0 : b[0].size(); }
  Chans last;
  void preview(const Chans& b, double) override { ++previews; previewLen = b.empty() ? 0 : b[0].size(); last = b; }
  std::map<std::string, Chans> parts;  // layers
  bool clipSource(const std::string& id, ClipSource& out) override { if (!SpectralModel::clipSource(id, out)) return false; out.recording = "rec"; return true; }
  LoadFn layerSound(const std::string&) override {
    return [this](const std::string& b) { auto p = parts.find(b); return p == parts.end() ? nullptr : std::make_shared<const Chans>(p->second); };
  }
};

struct LongModel : FakeModel {  // 200 beats
  bool clipAudio(const std::string&, Chans& out, double& sr, double& spb) override { out = audio; sr = 8000; spb = 4000; return true; }
  std::string barText(const std::string&, double b) const override { const int k = (int)std::floor(b + 1e-6); return std::to_string(k / 4 + 1) + "." + std::to_string(k % 4 + 1); }
};

struct TestHost : Host {
  std::string clip, dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string& s) override { clip = s; }
  std::string clipboardText() override { return clip; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

void testWindow(const std::string& out) {
  TestHost host;
  host.dir = (fs::path(out) / "state").string();
  fs::create_directories(host.dir);
  auto app = std::make_unique<AppCore>(host, 200, false);
  const int W = 1280, H = 860;
  auto surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
  double now = 0;
  auto frame = [&](double dt = 1 / 60.0) { now += dt; if (app->needsFrame(now)) app->draw(surf->getCanvas(), W, H, 1, now); };
  auto settle = [&](double s = 0.4) { for (double t = 0; t < s; t += 1 / 60.0) frame(); };
  auto shot = [&](const std::string& name) {
    settle();
    app->draw(surf->getCanvas(), W, H, 1, now, true);
    SkPixmap pm;
    surf->peekPixels(&pm);
    SkFILEWStream f((out + "/" + name + ".png").c_str());
    SkPngEncoder::Encode(&f, pm, {});
  };
  frame::Registry& R = app->frame().cmds;
  for (const char* id : {"audio.spectral", "audio.spectralDelete", "audio.spectralExtract", "audio.spectralHeal"})
    check(R.find(id) != nullptr, std::string("command registered by the app: ") + id);
  check(!R.find("audio.spectral")->enabled(), "audio.spectral is off with no audio clip selected (no song)");

  FakeModel m;
  auto x = noise(-50, 3, 8);
  addTo(x, tone(440, 0.25, 3));
  addTo(x, tone(50, 0.05, 3));
  addTo(x, tone(3000, 0.1, 1), S(1));
  for (int i = 0; i < 6; ++i) x[S(0.3 + 0.4 * i)] += 0.8f;
  m.audio = {x, x};
  bool ok = false;
  m.spv = Json::parse(R"({"rp":{"click":{"on":true,"p":{"s":55,"ml":4}},"hum":{"on":true,"p":{"f":0,"h":4,"d":30,"w":12}}},"edits":[]})", &ok);
  spectral::registerCommands(R, app->ui(), [&m]() -> SpectralModel* { return &m; });
  check(R.find("audio.spectral")->enabled() && !R.find("audio.spectralDelete")->enabled(), "with an audio clip: Spectrum on, Delete waits for a selection");
  check(R.run("audio.spectral") && currentEditor() != nullptr, "audio.spectral opens the Spectrum view");
  SpectralEditor* ed = currentEditor();
  settle();
  // a drag with the Time tool selects 1.0-2.0 s
  editorSetTool(ed, "time");
  editorZoom(ed, 0, sec2b(3));
  settle(0.1);
  float z = app->ui().zoom();
  auto at = [&](double sec, double hz) { SkPoint p = editorAt(ed, sec2b(sec), hz); return SkPoint{p.x() * z, p.y() * z}; };
  auto drag = [&](std::vector<SkPoint> P, uint32_t mods = 0) {
    app->pointer({PointerEvent::Move, P[0].x(), P[0].y(), 0, 0, mods});
    app->pointer({PointerEvent::Down, P[0].x(), P[0].y(), 0, 1, mods});
    for (size_t i = 1; i < P.size(); ++i) app->pointer({PointerEvent::Move, P[i].x(), P[i].y(), 0, 0, mods});
    app->pointer({PointerEvent::Up, P.back().x(), P.back().y(), 0, 1, mods});
    settle(0.1);
  };
  auto press = [&](const std::string& name) {  // a real click on a button of the window
    std::function<ui::View*(ui::View*)> find = [&](ui::View* v) -> ui::View* {
      if (v->hidden()) return nullptr;
      if (v->describe() == name && v->canFocus()) return v;
      for (auto& k : v->children()) if (ui::View* r = find(k.get())) return r;
      return nullptr;
    };
    ui::View* v = find(app->ui().topLayer());
    if (!v || !v->enabled()) return false;
    SkRect r = v->winRect();
    drag({{r.centerX() * z, r.centerY() * z}});
    return true;
  };
  float xa = at(1, 1000).x(), xb = at(2, 1000).x(), y = at(1, 1000).y();
  app->pointer({PointerEvent::Move, xa, y});
  app->pointer({PointerEvent::Down, xa, y, 0, 1, 0});
  app->pointer({PointerEvent::Move, (xa + xb) / 2, y});
  app->pointer({PointerEvent::Move, xb, y});
  app->pointer({PointerEvent::Up, xb, y, 0, 1, 0});
  frame();
  check(editorHasSelection(ed) && R.find("audio.spectralHeal")->enabled(), "a drag on the spectrogram selects; Delete / Extract / Heal come on");
  bool heard = editorHear(ed);
  check(heard && m.previews == 1 && std::llabs((long long)m.previewLen - S(1.0)) < S(0.02), "Hear renders only the selection (" + std::to_string(m.previewLen) + " samples)");
  check(R.run("audio.spectralExtract") && m.extracts == 1 && std::llabs((long long)m.extractLen - S(1.0)) < S(0.02), "audio.spectralExtract hands the selection to the song layer");
  check(R.run("audio.spectralDelete"), "audio.spectralDelete runs");
  editorFlush(ed);
  auto E = parseEdits(m.spv, false);
  check(E.size() == 1 && E[0].k == "box" && std::fabs(E[0].t0 * SPB / SR - 1.0) < 0.02 && std::fabs(E[0].t1 * SPB / SR - 2.0) < 0.02,
        "Delete stores the selection as an edit in c.cd.sp.edits (" + f1(E.empty() ? 0 : E[0].t0 * SPB / SR) + "-" + f1(E.empty() ? 0 : E[0].t1 * SPB / SR) + " s)");
  // harmonics + Heal through the API
  Edit h; h.k = "harm"; h.t0 = sec2b(0.2); h.t1 = sec2b(0.8); h.f = 50; h.n = 4; h.w = 0.6;
  editorSelect(ed, h);
  check(R.run("audio.spectralHeal"), "audio.spectralHeal runs");
  editorFlush(ed);
  check(parseEdits(m.spv, false).size() == 2 && parseEdits(m.spv, false)[1].op == "heal", "Heal adds a heal edit");
  Edit b; b.k = "box"; b.t0 = sec2b(1.0); b.t1 = sec2b(2.0); b.f0 = 2500; b.f1 = 3500;
  editorSelect(ed, b);
  editorZoom(ed, sec2b(0.5), sec2b(2.5));
  editorFlush(ed);
  shot("spectrum");
  double ms = editorLastMs(ed);
  check(ms > 0 && ms < 3000, "render (repair + edits + picture) of 3 s stereo: " + f1(ms) + " ms");
  // task RST: what the old window could do, with real clicks and drags
  m.spv.set("edits", Json::array());
  editorSongChanged(&m);
  editorZoom(ed, 0, sec2b(3));
  settle(0.1);
  editorFlush(ed);
  check(parseEdits(editorSp(ed), false).empty(), "a change of the song (undo) reaches the open window");
  auto edits = [&] { return parseEdits(m.spv, false); };
  check(press("Lasso"), "Lasso is there");
  drag({at(.5, 300), at(.9, 500), at(.9, 900), at(.5, 1200), at(.4, 600)});
  check(press("Erase") && edits().size() == 1 && edits()[0].k == "lasso" && edits()[0].op == "erase" && edits()[0].pts.size() == 5, "Lasso, then Erase: the drawn shape is an edit");
  check(press("Harmonics"), "Harmonics is there");
  drag({at(1.2, 460), at(1.8, 460)});
  check(press("Attenuate") && edits().size() == 2 && edits()[1].k == "harm" && std::fabs(edits()[1].f - 440) < 12 && edits()[1].n == 8,
        "Harmonics finds the tone under the pointer and its overtones");
  editorSetTool(ed, "box");
  drag({at(1.05, 2000), at(1.95, 6000)});
  check(press("Heal") && edits().size() == 3 && edits()[2].op == "heal", "Box, then Heal");
  drag({at(1.5, 3500), at(2.0, 3500)});
  check(edits().size() == 3 && std::fabs(edits()[2].t0 - sec2b(1.55)) < sec2b(.02) && std::fabs(edits()[2].f0 - 2000) < 60, "an edit in the picture moves with a drag");
  check(editorHasSelection(ed) && press("Erase") && edits().size() == 3 && edits()[2].op == "erase", "a selected edit takes another action, no new one");
  shot("spectrum-edits");
  drag({at(1.6, 3000), at(1.9, 3800)}, kShift);
  check(press("Listen \u25b6") && m.previews == 2, "Shift selects on top of an edit; Listen under the selection plays it");
  int was = m.previews;
  check(press("Hear without") && m.previews == was + 1 && std::llabs((long long)m.previewLen - S(3)) < 8, "Hear without plays the clip without the selection");
  check(press("Before") && editorSp(ed).find("eab") && parseEdits(m.spv).empty(), "Before: the edits are off");
  check(press("After") && !editorSp(ed).find("eab") && parseEdits(m.spv).size() == 3, "After: they are on again");
  check(press("Wave"), "Wave is there");
  shot("spectrum-wave");
  check(press("Spectrum"), "and back to the Spectrum");
  drag({at(2.0, 3500)});
  auto key = [&](Key k) { KeyEvent e; e.key = k; app->key(e); settle(0.1); };
  {  // another tool's key in the middle of a shape
    const SkPoint a = at(2.3, 5000), b = at(2.6, 9000);
    app->pointer({PointerEvent::Move, a.x(), a.y()});
    app->pointer({PointerEvent::Down, a.x(), a.y(), 0, 1, 0});
    key(Key::L);
    const bool same = editorTool(ed) == "box";
    if (same) app->pointer({PointerEvent::Move, b.x(), b.y()});
    app->pointer({PointerEvent::Up, b.x(), b.y(), 0, 1, 0});
    settle(.1);
    check(same && editorHasSelection(ed), "a shape is finished with the tool it was begun with");
    key(Key::Escape);
    drag({at(2.0, 3500)});
  }
  key(Key::Delete);
  check(edits().size() == 2, "Delete removes the selected edit");
  drag({at(2.3, 5000), at(2.6, 9000)});
  key(Key::Escape);
  check(currentEditor() && !editorHasSelection(ed), "Esc drops the selection first");
  // the window's own play head
  was = m.previews;
  drag({{at(1.0, 1000).x(), editorCanvas(ed)->winRect().top() + 6}});
  check(std::fabs(editorHead(ed) - sec2b(1)) < sec2b(.02) && !editorPlaying(ed), "a click above the picture moves the play head");
  key(Key::Space);
  for (int i = 0; i < 200 && m.previews == was; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); settle(.02); }
  check(m.previews == was + 1 && std::llabs((long long)m.previewLen - S(2)) < S(.03), "Space plays the clip from there");
  settle(.5);
  check(editorPlaying(ed) && editorHead(ed) > sec2b(1.3) && editorHead(ed) < sec2b(2.2), "the play head moves along (" + f1(editorHead(ed)) + " beats)");
  key(Key::Space);
  const double stopped = editorHead(ed);
  settle(.3);
  check(!editorPlaying(ed) && editorHead(ed) == stopped, "and Space stops it where it is");
  key(Key::B);
  shot("spectrum-brush");
  key(Key::R);
  // several shapes as one selection
  drag({at(.2, 2000), at(.8, 4000)});
  drag({at(1.6, 2500), at(2.2, 3500)}, kShift);
  drag({at(1.8, 2200), at(2.0, 4200)}, kAlt);
  shot("spectrum-several");
  const size_t had = edits().size();
  check(press("Erase") && edits().size() == had + 1, "Shift adds a shape, Alt takes one away: still one edit");
  const Edit several = edits().back();
  check(several.k == "sel" && several.parts.size() == 3 && !several.parts[1].sub && several.parts[2].sub, "it keeps its three shapes");
  shot("spectrum-several-edit");
  drag({at(.5, 3000), at(.6, 3000)});
  check(edits().size() == had + 1 && std::fabs(edits().back().parts[1].t0 - several.parts[1].t0 - sec2b(.1)) < sec2b(.02), "they move together");
  key(Key::Delete);
  drag({at(.2, 2000), at(.8, 4000)});
  drag({at(1.6, 2500), at(2.2, 3500)}, kShift);
  { KeyEvent e; e.key = Key::Z; e.mods = kPrimary; app->key(e); settle(0.1); }
  check(press("Heal") && edits().size() == had + 1 && edits().back().k == "box" && std::fabs(edits().back().t0 - sec2b(.2)) < sec2b(.02), "Ctrl+Z in the window takes the last shape back");
  key(Key::Delete);
  check(m.heardN > 8, "every change is told to the song, so it is heard");
  check(press("Detail 2048 \u25be") && press("4096") == false, "Detail opens its menu");
  app->ui().closeLayer(app->ui().topLayer());
  settle(0.2);
  editorFlush(ed);
  // layers of an unmixed clip: 440 Hz and its like is Vocals, 3 kHz from 1 to 2 s is Drums, the rest is Other
  {
    check(!press("Layers \u25be") , "without layers there is no Layers list");
    std::vector<float> dr((size_t)S(3), 0.f), voc = tone(440, 0.25, 3), other = m.audio[0];
    addTo(dr, tone(3000, 0.1, 1), S(1));
    for (size_t i = 0; i < other.size(); ++i) other[i] -= voc[i] + dr[i];
    m.parts = {{"v", {voc, voc}}, {"d", {dr, dr}}, {"o", {other, other}}};
    Layers L;
    L.of = "rec";
    L.v = {{"vocals", "Vocals", "v", 0xffff5d8f}, {"drums", "Drums", "d", 0xffffb13d}, {"other", "Other", "o", 0xff6aa8ff}};
    m.spv = Json::object();
    m.spv.set("ly", layersJson(L));
    editorSongChanged(&m);
    editorFlush(ed);
    settle(.2);
    editorFlush(ed);
    shot("spectrum-layers");
    auto now = [&] { return parseLayers(m.spv, "rec"); };
    std::function<ui::View*(ui::View*, const std::string&)> tip = [&](ui::View* v, const std::string& t) -> ui::View* {
      if (v->hidden()) return nullptr;
      if (v->tip == t) return v;
      for (auto& k : v->children()) if (ui::View* r = tip(k.get(), t)) return r;
      return nullptr;
    };
    auto hit = [&](const std::string& t) {
      ui::View* v = tip(app->ui().topLayer(), t);
      if (!v) return false;
      const SkRect r = v->winRect();
      drag({{(r.width() > 150 ? r.left() + 50 : r.centerX()) * z, r.centerY() * z}});  // a row: on its name
      editorFlush(ed);
      settle(.1);
      return true;
    };
    check(hit("Show and hear Vocals") && !now().v[0].on, "a layer's tick hides and mutes it");
    shot("spectrum-layers-vocals-off");
    was = m.previews;
    press("Play");
    for (int i = 0; i < 300 && m.previews == was; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); settle(.02); }
    press("Stop");
    check(m.previews == was + 1 && toneDb(m.last[0], SR, 440, S(.2), S(.8)) < -60 && toneDb(m.last[0], SR, 50, S(.2), S(.8)) > -40, "Play leaves it out");
    check(hit("Show and hear Vocals") && now().v[0].on, "and back on");
    check(hit("See and hear Drums alone") && now().solo == "drums", "Solo");
    shot("spectrum-layers-solo");
    check(hit("See and hear Drums alone") && now().solo.empty(), "and off again");
    // the whole clip's 3 kHz to Vocals, through the bar under the selection
    drag({at(1.2, 2500), at(1.7, 3600)});
    settle(.1);
    shot("spectrum-layers-selected");
    {  // Find Instrument: in Other, or in the layer the tools work on
      FindAsk got;
      findHook() = [&](const FindAsk& q) { got = q; };
      app->ui().root()->invalidate();
      check(editorFind(ed) && got.layerName == "Other" && got.sound && got.t1 > got.t0 && got.f0 > 2000 && got.f1 < 4500, "Find Instrument asks about the marked sound, in what no other part explains");
      editorSetLayer(ed, "drums");
      check(editorFind(ed) && got.layer == "drums" && got.sound && !got.sound->empty() && got.f0 > 2000, "or in the chosen layer");
      editorSetLayer(ed, "");
      settle(.2);
      const bool there = press("Find Instrument");
      shot("spectrum-find");
      check(there, "its button stands under the selection");
      findHook() = nullptr;
      settle(.1);
    }
    check(press("Move to \u25be"), "Move to stands under the selection");
    settle(.2);
    shot("spectrum-layers-menu");
    KeyEvent dn; dn.key = Key::Down;
    KeyEvent en; en.key = Key::Enter;
    app->key(dn); app->key(en); settle(.2);
    editorFlush(ed);
    check(edits().size() == 1 && edits()[0].op == "move" && edits()[0].to == "vocals" && edits()[0].ly.empty(), "the first of the list: moved to Vocals");
    shot("spectrum-layers-moved");
    // Erase in one layer: a click on its row first
    check(hit("Tools work on Drums only"), "a click on a layer makes the tools work on it");
    drag({at(1.75, 2000), at(1.95, 5000)});
    was = m.previews;
    check(press("Listen \u25b6"), "Listen to that part of Drums");
    for (int i = 0; i < 300 && m.previews == was; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); settle(.02); }
    check(m.previews == was + 1 && toneDb(m.last[0], SR, 3000, S(.05), S(.15)) > -30, "it is heard");
    check(press("Erase") && edits().size() == 2 && edits()[1].ly == "drums", "Erase keeps the layer it works on");
    editorFlush(ed);
    settle(.2);
    shot("spectrum-layers-edits");
    check(press("Layers \u25be"), "Layers opens its list");
    settle(.2);
    shot("spectrum-layers-list");
    app->ui().closeLayer(app->ui().topLayer());
    settle(.2);
    editorFlush(ed);
  }
  {  // the number of a module that is off: it stays off
    std::function<ui::NumberField*(ui::View*)> find = [&](ui::View* v) -> ui::NumberField* {
      if (v->children().size() == 2 && v->children()[0]->describe() == "Room decay") return static_cast<ui::NumberField*>(v->children()[1].get());
      for (auto& k : v->children()) if (auto* r = find(k.get())) return r;
      return nullptr;
    };
    ui::NumberField* f = find(app->ui().topLayer());
    check(f != nullptr, "De-reverb has its numbers");
    if (f) f->onChange(3);
    settle(.2);
    check(f && !parseRepair(editorSp(ed)).verb.on && parseRepair(editorSp(ed)).verb.get("t") == 3, "a number changed while the repair is off does not turn it on");
  }
  // UI ms per frame: full redraws of the open window
  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < 20; ++i) app->draw(surf->getCanvas(), W, H, 1, now += 1 / 60.0, true);
  double fms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20;
  std::printf("UI: %.2f ms per full frame with the Spectrum view open (CPU raster %dx%d)\n", fms, W, H);
  check(fms < 200, "Spectrum view draws (" + f1(fms) + " ms a full frame)");
  app->ui().closeLayer(app->ui().topLayer());
  settle(0.3);
  check(currentEditor() == nullptr, "closing the window forgets it (commands go off)");
  check(!R.find("audio.spectralDelete")->enabled(), "Delete is off with no Spectrum view open");

  // the quietest level drawn: only the colours change, and the picture is the one a fresh look at the sound gives
  {
    FakeModel q;
    auto y = noise(-70, 60, 5);
    for (int k = 0; k < 12; ++k) addTo(y, tone(110 * (k + 1), 0.3 / (1 << k), 4), S(4.5 * k));
    q.audio = {y, y};
    bool good = false;
    q.spv = Json::parse(R"({"rp":{"hum":{"on":true,"p":{"f":0,"h":4,"d":30,"w":12}}},"edits":[]})", &good);
    auto seen = [&](SpectralEditor* e) {
      settle(.3);
      app->draw(surf->getCanvas(), W, H, 1, now, true);
      const SkRect r = editorCanvas(e)->winRect();
      SkPixmap pm;
      surf->peekPixels(&pm);
      std::vector<SkColor> v;
      for (int y2 = (int)(r.top() * z); y2 < (int)(r.bottom() * z); ++y2)
        for (int x2 = (int)(r.left() * z); x2 < (int)(r.right() * z); ++x2) v.push_back(pm.getColor(x2, y2));
      return v;
    };
    auto shut = [&] { app->ui().closeLayer(app->ui().topLayer()); settle(.3); };
    auto apart = [](const std::vector<SkColor>& a, const std::vector<SkColor>& b) {
      size_t n = a.size() == b.size() ? 0 : a.size();
      for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) n += a[i] != b[i];
      return n;
    };
    SpectralEditor* e = openSpectral(app->ui(), q, "c1");
    editorFlush(e);
    const auto at100 = seen(e);
    const int drawn = editorDrawn(e);
    std::vector<double> ms;
    for (double d : {-60., -120., -80., -60., -120., -80.}) {
      const auto a = std::chrono::steady_clock::now();
      editorQuietest(e, d);
      editorFlush(e);
      ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count());
    }
    std::sort(ms.begin(), ms.end());
    std::printf("quietest level changed on a minute of stereo: %.1f ms (middle of %zu)\n", (ms[2] + ms[3]) / 2, ms.size());
    check(editorDrawn(e) == drawn, "another quietest level works nothing out again (" + std::to_string(editorDrawn(e) - drawn) + " new pictures in 6 changes)");
    const auto at80 = seen(e);
    check(apart(at80, at100) > at80.size() / 10, "and is seen");
    shut();
    e = openSpectral(app->ui(), q, "c1");
    editorFlush(e);
    const size_t off = apart(at80, seen(e));
    check(off == 0, "the same picture as a fresh one at that level (" + std::to_string(off) + " of " + std::to_string(at80.size()) + " pixels differ)");
    // chosen while a picture is on its way: that one comes in the new colours
    q.spv.set("n", 4096.0);
    editorSongChanged(&q);
    settle(.02);
    editorQuietest(e, -100);
    editorFlush(e);
    const auto late = seen(e);
    shut();
    e = openSpectral(app->ui(), q, "c1");
    editorFlush(e);
    check(apart(late, seen(e)) == 0, "chosen while the picture is being worked out, it holds for that picture too");
    shut();
  }

  // the bars over a long clip, from any place
  {
    LongModel lm;
    lm.audio = {std::vector<float>(800000, .1f)};
    SpectralEditor* e = openSpectral(app->ui(), lm, "c1");
    settle();
    auto ink = [&](double from) {
      editorZoom(e, from, from + 175);
      editorFlush(e);
      settle(.3);
      app->draw(surf->getCanvas(), W, H, 1, now, true);
      const SkRect r = editorCanvas(e)->winRect();
      SkPixmap pm;
      surf->peekPixels(&pm);
      double s = 0;
      for (int y = (int)(r.top() * z) + 1; y < (int)((r.top() + 13) * z); ++y)
        for (int x2 = (int)(r.left() * z) + 60; x2 < (int)(r.right() * z) - 190; ++x2) { const SkColor a = pm.getColor(x2, y), b = pm.getColor(x2 + 1, y); s += std::abs((int)SkColorGetG(a) - (int)SkColorGetG(b)); }
      return s;
    };
    const double on = ink(0), off = ink(1.3);
    check(on > 500 && off > on * .5, "the bar numbers stay when a long clip is moved along (" + f1(on) + ", " + f1(off) + ")");
    app->ui().closeLayer(app->ui().topLayer());
    settle(.3);
  }
}

}  // namespace

int main(int argc, char** argv) {
  std::string out = "spectral-out";
  for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--out") out = argv[i + 1];
  fs::create_directories(out);
  auto t0 = std::chrono::steady_clock::now();
  testFftStft();
  testDeclick();
  testDehum();
  testDeclickSides();
  testDehumEnds();
  testHealEnds();
  testBadSettings();
  testShift();
  testDenoise();
  testDereverb();
  testDeess();
  testRepairJson();
  testEdits();
  testWindow(out);
  double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::printf("%s: %d failed, %.1f s\n", gFails ? "FAILED" : "all passed", gFails, s);
  return gFails ? 1 : 0;
}
