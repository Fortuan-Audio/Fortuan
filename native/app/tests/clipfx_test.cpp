// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP clipfx): headless checks of the audio clip devices.
//   fortuan_native_clipfx_test --out DIR   (exit 0 = every check passed; PNGs of the windows go to DIR)
// DSP: WAV files, transpose, warp, the post stage, gain line, Clip FX, slices, strip silence, a registered stage.
// Song: renders on the worker reach the engine's scene (Song::playAs), undo finds the cached render, Commit, Bounce,
// Consolidate, Remove silence, To drum pads. App: the panel, its tabs, the gain line by pointer, the two windows, UI ms.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>

#include "arrange/arrange.h"
#include "clipfx/chord_fit.h"
#include "clipfx/effects.h"
#include "clipfx/panel.h"
#include "clipfx/pipeline.h"
#include "clipfx/pitch.h"
#include "clipfx/render.h"
#include "clipfx/silence.h"
#include "clipfx/slices.h"
#include "clipfx/tools.h"
#include "ai/ai.h"
#include "core/app_core.h"
#include "devices/panel.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "files/files.h"
#include "spectral/view.h"
#include "platform/fontmgr.h"
#include "song/song.h"
#include "spectral/layers.h"
#include "spectral/repair.h"
#ifdef FN_ENGINE
#include "thalamus.h"
#endif

namespace fs = std::filesystem;
using namespace fn;
using namespace fn::clipfx;
using fm::Value;

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
std::string gOut;

Buf sine(double f, double secs, double sr = 48000, float amp = 0.5f, int ch = 1) {
  Buf b;
  b.sr = sr;
  b.ch.assign((size_t)ch, std::vector<float>((size_t)(secs * sr)));
  for (auto& c : b.ch) for (size_t i = 0; i < c.size(); ++i) c[i] = amp * (float)std::sin(2 * kPi * f * i / sr);
  return b;
}
double freqOf(const std::vector<float>& x, double sr, size_t a, size_t b) {  // from zero crossings
  int n = 0;
  for (size_t i = a + 1; i < b && i < x.size(); ++i) if ((x[i - 1] < 0) != (x[i] < 0)) ++n;
  return n / 2.0 / ((double)(std::min(b, x.size()) - a) / sr);
}
double rmsOf(const std::vector<float>& x, size_t a, size_t b) {
  double s = 0;
  for (size_t i = a; i < b && i < x.size(); ++i) s += (double)x[i] * x[i];
  return std::sqrt(s / std::max<size_t>(1, b - a));
}
// clicks (short noise bursts) every `every` seconds
Buf hits(double secs, double every, double sr = 48000) {
  Buf b;
  b.sr = sr;
  b.ch.assign(2, std::vector<float>((size_t)(secs * sr), 0.f));
  uint32_t r = 1;
  for (double t = 0; t < secs - 0.05; t += every)
    for (size_t i = 0; i < (size_t)(0.04 * sr); ++i) {
      r = r * 1664525u + 1013904223u;
      float v = ((r >> 8) / 16777216.f - 0.5f) * 1.6f * (float)std::exp(-(double)i / (0.008 * sr));
      size_t k = (size_t)(t * sr) + i;
      b.ch[0][k] = v; b.ch[1][k] = v * 0.8f;
    }
  return b;
}
Value obj(std::initializer_list<std::pair<const char*, Value>> kv) {
  fm::ObjBuilder o;
  for (auto& [k, v] : kv) o.set(fm::key(k), v);
  return o.build();
}
Value N(double d) { return Value::num(d); }
Value S(const char* s) { return Value::str(s); }
Value clipV(const char* id, const char* buf, double start, double len, double dur, Value cd = Value()) {
  Value c = obj({{"id", S(id)}, {"name", S("Loop")}, {"buf", S(buf)}, {"start", N(start)}, {"len", N(len)}, {"off", N(0)}, {"dur", N(dur)}});
  if (!cd.isNull()) c = fm::objWith(c, fm::key("cd"), cd);
  return c;
}

FxSpec fxWith(const char* type, std::initializer_list<std::pair<const char*, Value>> kv) {
  FxSpec f = makeFx(type);
  for (auto& [k, v] : kv) f.p = fm::objWith(f.p, fm::key(k), v);
  return f;
}

// ---------------------------------------------------------------------------------------------------- DSP

void silenceFound();
void silenceKinds();
void silenceOnSong(ClipModel& m, song::Song* S);

// the layers of an unmixed clip in its render: 500 Hz is Vocals, 3 kHz is Drums, a little 120 Hz is Other
void layersRendered() {
  const double sr = 48000;
  const fs::path d = fs::path(gOut) / "layers";
  fs::create_directories(d);
  Buf voc = sine(500, 4, sr, .3f, 2), dr = sine(3000, 4, sr, .2f, 2), oth = sine(120, 4, sr, .1f, 2), rec = voc;
  for (int c = 0; c < 2; ++c) for (size_t i = 0; i < rec.frames(); ++i) rec.ch[c][i] += dr.ch[c][i] + oth.ch[c][i];
  std::vector<std::pair<std::string, std::string>> files;
  for (auto& [n, b] : {std::pair<const char*, const Buf*>{"v", &voc}, {"d", &dr}, {"o", &oth}}) { files.push_back({n, (d / (std::string(n) + ".wav")).string()}); writeWav(files.back().second, *b); }
  auto job = [&](const std::string& change, const std::string& edits = "", Value warp = Value(), const char* recBuf = "rec", const std::string& solo = "") {
    fm::Value sp;
    std::string err, l;
    for (auto [k, n] : {std::pair{"v", "Vocals"}, {"d", "Drums"}, {"o", "Other"}})
      l += std::string(l.empty() ? "" : ",") + "{\"k\":\"" + k + "\",\"n\":\"" + n + "\",\"buf\":\"" + k + "\",\"c\":\"#ff8800\"" + (change.find(k) != std::string::npos ? ",\"on\":false" : "") + "}";
    fm::json::read("{\"ly\":{\"of\":\"rec\",\"solo\":\"" + solo + "\",\"list\":[" + l + "]},\"edits\":[" + edits + "]}", sp, err);
    Value c = clipV("c", recBuf, 0, 8, 4, obj({{"sp", sp}}));
    if (!warp.isNull()) c = fm::objWith(c, fm::key("warp"), warp);
    ClipJob j = parseClip(c, 120);
    j.layerFiles = files;
    return j;
  };
  auto db = [&](const Buf& b, double hz, double a, double z) { return spectral::toneDb(b.ch[0], sr, hz, (int64_t)(a * sr), (int64_t)(z * sr)); };
  auto render = [&](const ClipJob& j, const Buf& r) { return renderClip(j, r); };
  check(!needsRender(job("")), "Layers: all on and nothing edited, the clip plays its recording itself");
  Buf x = render(job("v"), rec);
  check(needsRender(job("v")) && db(x, 500, .5, 3.5) < -90 && std::fabs(db(x, 3000, .5, 3.5) - db(rec, 3000, .5, 3.5)) < .01, "Layers: Vocals off, only the voice is gone (500 Hz " + std::to_string(db(x, 500, .5, 3.5)) + " dB)");
  check(x.ch[0].size() == rec.frames() && render(job("vdo"), rec).peak() < 1e-5, "Layers: all off is silence, they are the whole clip");
  x = render(job("", "", Value(), "rec", "d"), rec);
  check(db(x, 3000, .5, 3.5) > -20 && db(x, 500, .5, 3.5) < -90 && db(x, 120, .5, 3.5) < -90, "Layers: Solo leaves one");
  check(!needsRender(job("v", "", Value(), "other")), "Layers: another recording in the clip, they are not used");
  // a marked area from one layer to another: beats 2 to 4 (1 to 2 s), around 3 kHz
  const std::string box = "\"k\":\"box\",\"t0\":2,\"t1\":4,\"f0\":2000,\"f1\":4000}";
  const std::string move = "{\"id\":\"m\",\"op\":\"move\",\"to\":\"v\"," + box, from = "{\"id\":\"m\",\"op\":\"move\",\"ly\":\"o\",\"to\":\"v\"," + box;
  check(!needsRender(job("", move)), "Layers: a move between layers that all sound changes nothing you hear");
  x = render(job("v", move), rec);
  check(db(x, 3000, 1.2, 1.8) < -50 && std::fabs(db(x, 3000, 2.3, 3.5) - db(rec, 3000, 2.3, 3.5)) < .1, "Layers: what was moved to Vocals goes with Vocals (" + std::to_string(db(x, 3000, 1.2, 1.8)) + " dB there)");
  x = render(job("v", from), rec);
  check(std::fabs(db(x, 3000, 1.2, 1.8) - db(rec, 3000, 1.2, 1.8)) < .1, "Layers: a move from Other leaves Drums alone");
  Buf with = render(job("d", move), rec), without = render(job("vo", move), rec);
  double diff = 0;
  for (size_t i = 0; i < rec.frames(); ++i) diff = std::max(diff, (double)std::fabs(with.ch[0][i] + without.ch[0][i] - rec.ch[0][i]));
  check(diff < 1e-4, "Layers: after a move they still add up to the clip (difference " + std::to_string(diff) + ")");
  x = render(job("", "{\"id\":\"e\",\"op\":\"erase\",\"ly\":\"v\",\"k\":\"box\",\"t0\":0,\"t1\":8,\"f0\":0,\"f1\":24000}"), rec);
  check(db(x, 500, .5, 3.5) < -60 && std::fabs(db(x, 3000, .5, 3.5) - db(rec, 3000, .5, 3.5)) < .1, "Layers: Erase on one layer leaves the others whole");
  // warped to half speed in Re-Pitch: 3 kHz sounds at 1.5 kHz, and beats 4 to 6 of the clip are 1 to 1.5 s of the recording
  Value warp;
  std::string err;
  fm::json::read(R"({"on":true,"mode":"pitch","pts":[{"s":0,"b":0},{"s":4,"b":16}]})", warp, err);
  x = render(job("", "{\"id\":\"e\",\"op\":\"erase\",\"ly\":\"d\",\"k\":\"box\",\"t0\":4,\"t1\":6,\"f0\":1300,\"f1\":1700}", warp), rec);
  check(db(x, 1500, 2.2, 2.8) < -50 && db(x, 1500, .5, 1.7) > -20 && db(x, 1500, 3.3, 3.9) > -20, "Layers: in a warped clip an edit is where it was drawn, in time and in pitch (" + std::to_string(db(x, 1500, 2.2, 2.8)) + " dB there)");
  // a mono recording
  Buf mono = rec;
  mono.ch.resize(1);
  x = render(job("v"), mono);
  check(x.channels() == 1 && db(x, 500, .5, 3.5) < -90, "Layers: a mono recording with stereo layers");
}

void testDsp() {
  std::string d = gOut + "/tmp";
  fs::create_directories(d);
  Buf a = sine(440, 0.5, 48000, 0.5f, 2);
  check(writeWav(d + "/a.wav", a), "WAV: write");
  Buf r;
  check(readWav(d + "/a.wav", r) && r.frames() == a.frames() && r.channels() == 2 && r.ch[1][1234] == a.ch[1][1234], "WAV: read back the same samples");

  Buf p = sine(220, 1.0);
  pitchShift(p, 12, 0);
  double f = freqOf(p.ch[0], p.sr, 12000, 36000);
  check(std::fabs(f - 440) < 15 && p.frames() == 48000, "Transpose +12 st (Signalsmith): 220 Hz -> " + std::to_string((int)f) + " Hz, same length");

  WarpSet w;
  w.on = true;
  w.mode = "beats";
  w.pts = {{0, 0}, {2, 8}};  // 2 s of audio over 8 beats at 120 BPM = 4 s
  Buf src = hits(2, 0.5);
  Buf wr = warpRender(src, w, 0.5);
  check(std::fabs(wr.seconds() - 4) < 0.01, "Warp (aj_warp Beats): 2 s on 8 beats at 120 BPM = " + std::to_string(wr.seconds()) + " s");
  w.mode = "repitch";
  Buf rp = warpRender(sine(440, 2), w, 0.5);
  check(std::fabs(freqOf(rp.ch[0], 48000, 24000, 168000) - 220) < 6, "Warp Re-Pitch: twice as long = an octave down");

  // the post stage and the cut of the used part
  Buf rec = sine(100, 2, 48000, 0.5f, 2);
  for (size_t i = 0; i < rec.frames(); ++i) rec.ch[1][i] = 0.1f;
  ClipJob j = parseClip(clipV("c", "b", 0, 2, 2, obj({{"rev", Value::boolean(true)}, {"pol", Value::boolean(true)}, {"swap", Value::boolean(true)}})), 120);
  j.off = 0.5;  // a quarter second in
  j.len = 2;    // one second
  Buf o = renderClip(j, rec);
  check(o.frames() == 48000, "Render: the used part only (off 0.5 beats, len 2 beats = 1 s)");
  check(std::fabs(o.ch[0][10] + 0.1f) < 1e-6, "Post: swap then polarity (left = -right)");
  size_t last = 12000 + 48000 - 1 - 100;  // reversed: output frame 100 = recording frame (12000 + 47999 - 100)
  check(std::fabs(o.ch[1][100] + rec.ch[0][last]) < 1e-5, "Post: reverse of the used part");
  ClipJob mono = parseClip(clipV("c", "b", 0, 4, 2, obj({{"mono", Value::boolean(true)}})), 120);
  Buf m = renderClip(mono, rec);
  check(std::fabs(m.ch[0][777] - m.ch[1][777]) < 1e-7, "Post: mono");

  // gain line: -6 dB held over the clip halves the level; a ramp passes through the middle
  ClipJob g = parseClip(clipV("c", "b", 0, 4, 2, obj({{"gl", gainLineValue({{0, -6.0206, 0}})}})), 120);
  Buf gr = renderClip(g, rec);
  check(std::fabs(rmsOf(gr.ch[1], 0, 48000) / rmsOf(rec.ch[1], 0, 48000) - 0.5) < 0.01, "Gain line: -6 dB dot = half the level");
  check(std::fabs(gainLineAt({{0, -12, 0}, {4, 0, 0}}, 2) + 6) < 1e-9 && gainLineAt({{1, -3, 0}}, 0) == -3, "Gain line: straight between dots, held before the first");

  // Clip FX: the engine's own devices
#ifdef FN_ENGINE
  setFxRenderer(&thal::renderFx);
  ClipJob fx = parseClip(clipV("c", "b", 0, 2, 1, obj({{"fx", fxValue({fxWith("delay", {{"mix", N(50)}, {"feedback", N(0)}, {"sync", S("1/8 dotted")}})})}, {"tail", N(2)}})), 120);
  Buf burst = hits(1, 10);
  Buf fo = renderClip(fx, burst);
  check(fo.frames() == 96000, "Clip FX: Tail adds 2 beats (1 s) after the clip");
  check(rmsOf(fo.ch[0], 18000, 20000) > 0.01 && rmsOf(fo.ch[0], 6000, 17000) < 1e-3 && rmsOf(burst.ch[0], 18000, 24000) == 0, "Clip FX Echo delay: one echo, 3/4 beat later, in the clip's tempo");
  Buf again = renderClip(fx, burst);
  check(again.ch[0] == fo.ch[0], "Clip FX: the same settings render the same samples");
  Buf cb = sine(200, 1, 48000, 0.9f);
  runFxChain({fxWith("comp", {{"threshold", N(-30)}, {"makeup", N(0)}, {"ratio", N(20)}})}, cb, 120);
  check(cb.channels() == 2 && rmsOf(cb.ch[0], 24000, 48000) < 0.9 / std::sqrt(2) * 0.9, "Clip FX Compressor turns a loud sine down");
  {  // no device moves the sound in time: a click keeps its place, whatever look-ahead the device has
    std::string moved;
    const std::vector<FxSpec> late = {
        fxWith("comp", {{"threshold", N(0)}}), fxWith("eq", {{"lin", Value::boolean(true)}}), fxWith("limit", {}), fxWith("limit", {{"style", S("tp4")}}),
        fxWith("limit", {{"style", S("aggressive")}, {"look", N(8)}}), fxWith("trans", {{"look", N(5)}, {"attack", N(0)}, {"sustain", N(0)}}),
        fxWith("clip", {{"ph", S("lin")}, {"os", S("8x")}}), fxWith("clip", {{"ph", S("lin")}, {"os", S("2x")}, {"tp", Value::boolean(false)}}),
        fxWith("gate", {{"look", N(5)}, {"thr", N(-80)}}), fxWith("ott", {{"depth", N(0)}}), fxWith("mband", {{"t1", N(0)}, {"t2", N(0)}, {"t3", N(0)}, {"x1", N(1000)}, {"x2", N(12000)}}),
        fxWith("pshift", {{"mix", N(0)}}), fxWith("pcorr", {{"mix", N(0)}}), fxWith("reson", {{"mix", N(0)}}), fxWith("voice", {{"mix", N(0)}, {"rg", S("l")}}), fxWith("snps", {{"mix", N(0)}})};
    for (const FxSpec& f : late) {
      Buf k;
      k.sr = 48000;
      k.ch.assign(2, std::vector<float>(48000, 0.f));
      const int w = f.type == "ott" ? 4 : 40;  // OTT: its crossovers turn the phase of the lows, so a click with hardly any lows says where it is
      for (int i = -w; i <= w; ++i) k.ch[0][20000 + i] = k.ch[1][20000 + i] = 0.4f * (float)(0.5 + 0.5 * std::cos(kPi * i / w));
      runFxChain({f}, k, 120);
      size_t at = 0;
      for (size_t i = 0; i < 48000; ++i) if (std::fabs(k.ch[0][i]) > std::fabs(k.ch[0][at])) at = i;
      if (std::abs((long)at - 20000) > (f.type == "mband" ? 30 : f.type == "ott" ? 10 : 6)) /* their crossovers turn the phase a little */ moved += " " + f.type + ":" + std::to_string((long)at - 20000);
    }
    check(moved.empty(), "Clip FX: look-ahead devices keep the sound in place" + (moved.empty() ? "" : " (moved:" + moved + ")"));
  }
  {  // every device the menu offers has a port and gives sound back
    std::string bad;
    int n = 0;
    for (auto& d : dev::Catalog::get().effects()) {
      if (!clipFxDevice(d)) continue;
      ++n;
      Buf in = hits(0.5, 0.125);
      std::string left = thal::renderFx(fm::json::toText(fxValue({makeFx(d.type)})), in.ch[0], in.ch[1], 48000, 120);
      bool fin = true;
      for (auto& c : in.ch) for (float v : c) fin = fin && std::isfinite(v);
      if (!left.empty() || !fin || in.frames() != 24000) bad += " " + d.type;
    }
    check(bad.empty() && n > 40, "Clip FX: all " + std::to_string(n) + " devices of the menu render" + (bad.empty() ? "" : " (not:" + bad + ")"));
  }
#endif

  // songs from before: the small effects open as the engine's devices, sounding alike
  auto old = [&](const char* type, Value p) { return parseClip(clipV("c", "b", 0, 4, 2, obj({{"fx", fm::makeArr({obj({{"id", S("o1")}, {"type", S(type)}, {"p", p}})})}})), 120).fx.at(0); };
  FxSpec oe = old("eq", obj({{"lo", N(12)}, {"mid", N(0)}, {"mf", N(1000)}, {"hi", N(0)}})), oc = old("comp", obj({{"thr", N(-18)}, {"ratio", N(4)}, {"att", N(10)}, {"rel", N(120)}, {"mk", N(0)}})),
         orv = old("reverb", obj({{"size", N(0.6)}, {"damp", N(0.4)}, {"mix", N(0.3)}})), od = old("delay", obj({{"time", N(0.75)}, {"fb", N(0.35)}, {"mix", N(0.3)}}));
  check(oe.p.get("bands").size() == 3 && oe.p.get("bands").at(0).get("g").num() == 12, "Old song: EQ Low +12 dB = a low shelf of the Pro EQ");
  check(oc.p.get("threshold").num() == -18 && oc.p.get("ratio").num() == 4 && oc.p.get("release").num() == 120, "Old song: Compressor settings kept");
  check(orv.p.get("decay").num() > 1 && orv.p.get("decay").num() < 2 && orv.p.get("mix").num() == 30, "Old song: Reverb size becomes the decay");
  check(od.p.get("sync").str() == "1/8 dotted" && od.p.get("feedback").num() == 35 && od.p.get("mix").num() == 30, "Old song: Delay 0.75 beats = 1/8 dotted");
  FxSpec keep = oc;
  check(!upgradeOldFx(keep, 120), "Old song: an upgraded effect is not converted twice");
#ifdef FN_ENGINE
  Buf lo = sine(60, 1, 48000, 0.2f);
  runFxChain({oe}, lo, 120);
  check(rmsOf(lo.ch[0], 24000, 48000) > 0.2 / std::sqrt(2) * 2.5, "Old song: EQ lifts 60 Hz as before");
  Buf oc1 = sine(200, 1, 48000, 0.9f);
  runFxChain({oc}, oc1, 120);
  double ocr = rmsOf(oc1.ch[0], 24000, 48000) / (0.9 / std::sqrt(2));  // before: 17.1 dB over, 4:1 = 12.8 dB down
  check(std::fabs(20 * std::log10(ocr) + 12.8) < 1.5, "Old song: Compressor takes a loud sine down as before (" + std::to_string(20 * std::log10(ocr)) + " dB)");
  Buf rv = hits(1, 10);
  rv.resize(96000);
  runFxChain({orv}, rv, 120);
  check(rmsOf(rv.ch[0], 12000, 24000) > 1e-4, "Old song: Reverb gives a tail");
#endif

  // the four that came with 1.815
  FxSpec otd = old("tdelay", obj({{"time", N(1.5)}, {"fb", N(45)}, {"mix", N(28)}, {"wow", N(0)}, {"width", N(0)}, {"ping", N(1)}}));
  check(otd.p.get("sync").str() == "1/4 dotted" && otd.p.get("feedback").num() == 45 && otd.p.get("ping").boolean() && !upgradeOldFx(otd, 120), "1.815 song: Timeless delay 1.5 beats = 1/4 dotted");
#ifdef FN_ENGINE
  auto peak = [](const std::vector<float>& c, size_t a, size_t b) { float m = 0; for (size_t i = a; i < b; ++i) m = std::max(m, std::fabs(c[i])); return m; };
  Buf dq = sine(200, 1, 48000, 0.1f), d1 = sine(200, 1, 48000, 1.f);
  runFxChain({old("drive", obj({{"drive", N(28)}, {"mix", N(100)}}))}, dq, 120);
  runFxChain({old("drive", obj({{"drive", N(28)}, {"mix", N(100)}}))}, d1, 120);
  check(rmsOf(d1.ch[0], 24000, 48000) / rmsOf(dq.ch[0], 24000, 48000) < 2 && std::fabs(peak(d1.ch[0], 24000, 48000) - 1 / (1 + 28 / 60.)) < .05, "Clip FX Drive: soft and loud come together, full scale at 1 / (1 + drive / 60)");
  Buf f1 = sine(200, 1, 48000, 0.5f), f2 = sine(10000, 1, 48000, 0.5f);
  runFxChain({old("filter", obj({{"freq", N(2500)}, {"q", N(1)}}))}, f1, 120);
  runFxChain({old("filter", obj({{"freq", N(2500)}, {"q", N(1)}}))}, f2, 120);
  check(rmsOf(f1.ch[0], 24000, 48000) > .33 && rmsOf(f2.ch[0], 24000, 48000) < .035, "Clip FX Filter: a low pass at 2.5 kHz");
  auto burstAt = [] { Buf b; b.sr = 48000; b.ch.assign(2, std::vector<float>(48000 * 4, 0.f)); for (int i = 0; i < 480; ++i) b.ch[0][(size_t)i] = b.ch[1][(size_t)i] = .5f * (float)std::sin(2 * kPi * 1000 * i / 48000); return b; };
  Buf t1 = burstAt();
  runFxChain({old("tdelay", obj({{"time", N(1.5)}, {"fb", N(45)}, {"mix", N(28)}, {"lowcut", N(180)}, {"highcut", N(4500)}, {"drive", N(35)}, {"wow", N(0)}, {"rate", N(0.6)}, {"width", N(0)}, {"ping", N(0)}}))}, t1, 120);  // 1.5 beats at 120 = 0.75 s
  check(peak(t1.ch[0], 0, 480) > .49 && peak(t1.ch[0], 2000, 35000) < 1e-3 && peak(t1.ch[0], 36000, 36600) > .1 && peak(t1.ch[0], 72000, 72700) > .03 && peak(t1.ch[0], 72000, 72700) < peak(t1.ch[0], 36000, 36600), "Clip FX Timeless delay: the sound stays, the echoes come every 1.5 beats and get quieter");
  Buf t2 = burstAt();
  runFxChain({old("tdelay", obj({{"time", N(1.5)}, {"fb", N(45)}, {"mix", N(28)}, {"lowcut", N(180)}, {"highcut", N(4500)}, {"drive", N(35)}, {"wow", N(0)}, {"rate", N(0.6)}, {"width", N(0)}, {"ping", N(1)}}))}, t2, 120);
  check(peak(t2.ch[0], 36000, 36600) > .1 && peak(t2.ch[1], 36000, 36600) < 1e-3, "Ping-pong: the first echo comes from the left only");
  Buf b1 = burstAt();
  runFxChain({old("blur", obj({{"size", N(0.35)}, {"blur", N(70)}, {"hold", N(99)}, {"tone", N(5000)}, {"mix", N(100)}}))}, b1, 120);
  check(peak(b1.ch[0], 0, 480) > .49 && rmsOf(b1.ch[0], 24000, 48000) > 1e-3 && rmsOf(b1.ch[1], 140000, 190000) > 1e-3 && peak(b1.ch[0], 480, 190000) < 2, "Clip FX Blur: a smear that holds on without running away");
#endif

  // fades
  check(std::fabs(fadeShape(0.5, 0, true) - 0.5) < 1e-9 && fadeShape(0.5, -0.5, false) < 0.3 && fadeShape(0.5, 0.5, false) > 0.7, "Fade shapes: S, slow start, fast start");

  // slices
  Buf h = hits(2, 0.25);  // 8 hits
  SliceSet s;
  s.on = true;
  s.by = "grid";
  s.gr = 1;
  check(sliceCuts(h, s, 0.5).size() == 4, "Slices: grid of 1 beat over 2 s at 120 BPM = 4 slices");
  s.by = "bars";
  s.n = 1;
  check(sliceCuts(h, s, 0.25).size() == 2, "Slices: bars (one bar per slice)");
  s.by = "equal";
  s.n = 5;
  check(sliceCuts(h, s, 0.5).size() == 5, "Slices: 5 equal parts");
  s.by = "hits";
  auto cuts = sliceCuts(h, s, 0.5);
  bool nearOk = cuts.size() == 8;
  for (size_t i = 1; i < cuts.size(); ++i) nearOk = nearOk && std::fabs((double)cuts[i] - i * 12000.0) < 500;
  check(nearOk, "Slices: hits found at every burst (" + std::to_string(cuts.size()) + ")");
  auto sh1 = shuffled(playOrder(SliceSet{}, 8), 7, 1), sh2 = shuffled(playOrder(SliceSet{}, 8), 7, 1), sh3 = shuffled(playOrder(SliceSet{}, 8), 8, 1);
  bool same = true, diff = false;
  for (int k = 0; k < 8; ++k) { same = same && sh1[k].i == sh2[k].i; diff = diff || sh1[k].i != sh3[k].i; }
  check(same && diff && !plainOrder(sh1), "Slices: shuffle is the same for the same seed, another for another seed");
  // swap slices 0 and 1 of a ramp: the start plays what was at the second slice
  Buf ramp;
  ramp.sr = 48000;
  ramp.ch.assign(1, std::vector<float>(96000));
  for (size_t i = 0; i < 96000; ++i) ramp.ch[0][i] = (float)i / 96000.f;
  SliceSet sw;
  sw.on = true; sw.by = "grid"; sw.gr = 1;
  sw.p = {{1}, {0}};
  renderSlices(ramp, sw, 0.5);
  check(std::fabs(ramp.ch[0][6000] - (24000 + 6000) / 96000.f) < 1e-4 && std::fabs(ramp.ch[0][30000] - 6000 / 96000.f) < 1e-4, "Slices: play order 2,1 swaps the pieces");
  SliceSet rv2 = sw;
  rv2.p = {{0, true}};
  Buf ramp2;
  ramp2.sr = 48000;
  ramp2.ch.assign(1, std::vector<float>(96000));
  for (size_t i = 0; i < 96000; ++i) ramp2.ch[0][i] = (float)i / 96000.f;
  renderSlices(ramp2, rv2, 0.5);
  check(ramp2.ch[0][100] > ramp2.ch[0][20000], "Slices: a reversed slice plays backwards");

  silenceFound();
  silenceKinds();

  // a stage registered by another worker (repair slot, order 50): halves clips that have c.cd.sp
  registerStage(50, "test repair", [](Buf& b, const StageCtx& c) { (void)c; for (auto& ch : b.ch) for (float& v : ch) v *= 0.5f; },
                [](const Value& clip) { return clip.get("cd").get("sp").isObj(); });
  ClipJob sp = parseClip(clipV("c", "b", 0, 4, 2, obj({{"sp", obj({})}})), 120);
  check(needsRender(sp) && !builtinActive(sp), "registerStage: a clip with only c.cd.sp renders");
  Buf so = renderClip(sp, rec);
  check(std::fabs(so.ch[1][500] - 0.05f) < 1e-6, "registerStage: the stage runs in the render (order 50)");
  bool listed = false;
  for (auto& st : stages()) if (st.order == 50 && st.name == "test repair") listed = true;
  check(listed, "registerStage: listed in stages()");
  registerStage(50, "repair (empty slot)", nullptr, nullptr);

  // the spectral worker's stages wired in: De-hum (repair, order 50) on a clip that is only 50 Hz hum
  registerSpectralStages();
  fm::Value spv;
  std::string err;
  fm::json::read("{\"rp\":{\"hum\":" + spectral::defaultModuleJson("hum").dump() + "}}", spv, err);
  ClipJob hum = parseClip(clipV("c", "b", 0, 4, 2, obj({{"sp", spv}})), 120);
  Buf hb = sine(50, 2, 48000, 0.5f, 1);
  Buf ho = renderClip(hum, hb);
  check(needsRender(hum) && rmsOf(ho.ch[0], 24000, 72000) < rmsOf(hb.ch[0], 24000, 72000) * 0.3,
        "Spectral worker's De-hum (registerSpectralStages, order 50) runs in the render: 50 Hz down to " +
            std::to_string((int)(100 * rmsOf(ho.ch[0], 24000, 72000) / rmsOf(hb.ch[0], 24000, 72000))) + " %");
  bool both = false, rep = false;
  for (auto& st : stages()) { if (st.order == 55 && st.name == "spectral") both = true; if (st.order == 50 && st.name == "repair") rep = true; }
  check(both && rep, "Stages 50 repair and 55 spectral are registered");
  // an edit lies on the sound: a clip that begins 2 s into its recording has it where the window shows it
  Buf long1 = sine(1000, 6, 48000, 0.5f, 2);
  fm::json::read(R"({"edits":[{"id":"e","on":true,"op":"erase","k":"box","t0":5,"t1":6,"f0":0,"f1":24000}]})", spv, err);
  auto at = [&](double off) { Value v = clipV("c", "b", 0, 4, 6, obj({{"sp", spv}})); return fm::objWith(v, fm::key("off"), N(off)); };
  Buf late = renderClip(parseClip(at(4), 120), long1);
  check(rmsOf(late.ch[0], 24000 + 6000, 48000 - 6000) < .003 && rmsOf(late.ch[0], 60000, 90000) > .3, "Spectral edit: in its place in a clip that begins later in its recording");
  layersRendered();
}

// ---------------------------------------------------------------------------------------------------- Chord Fit

// the level of one frequency in a stretch of samples (a sine of amplitude 1 reads 1)
double toneAt(const std::vector<float>& x, double f, size_t a, size_t z, double sr = 48000) {
  double re = 0, im = 0, w = 0;
  for (size_t i = a; i < z; ++i) {
    const double h = 0.5 - 0.5 * std::cos(2 * kPi * (i - a) / (double)(z - a));
    re += x[i] * h * std::cos(2 * kPi * f * i / sr), im += x[i] * h * std::sin(2 * kPi * f * i / sr), w += h;
  }
  return 2 * std::hypot(re, im) / w;
}
// notes (MIDI pitches) of six harmonics each
Buf played(const std::vector<double>& midi, double secs, double sr = 48000, double wobble = 0) {
  Buf b;
  b.sr = sr;
  b.ch.assign(2, std::vector<float>((size_t)(secs * sr), 0.f));
  for (double m : midi) {
    double ph = 0;
    for (size_t i = 0; i < b.frames(); ++i) {
      ph += 2 * kPi * 440 * std::pow(2.0, (m + wobble * std::sin(2 * kPi * 5 * i / sr) - 69) / 12) / sr;
      float v = 0;
      for (int h = 1; h <= 6; ++h) v += (float)(0.15 / h * std::sin(h * ph));
      b.ch[0][i] += v, b.ch[1][i] += 0.5f * v;
    }
  }
  return b;
}
double hz(double m) { return 440 * std::pow(2.0, (m - 69) / 12); }

void chordFitChecks() {
  const unsigned Cmaj = (1u << 0) | (1u << 4) | (1u << 7), Fmaj = (1u << 5) | (1u << 9) | (1u << 0);
  ChordFitSet set;
  set.on = true; set.snap = 1; set.glide = 0;
  const size_t a = 48000, z = 96000;
  auto lvl = [&](const Buf& o, double m) { return toneAt(o.ch[0], hz(m), a, z); };

  // F4 and A4 over C major: they go to E4 and G4, their harmonics with them, both sides alike
  const Buf two = played({65, 69}, 3);
  Buf o = two;
  chordFit(o, {{0, 3, Cmaj}}, set);
  check(lvl(o, 64) > 0.12 && lvl(o, 67) > 0.12 && lvl(o, 65) < 0.015 && lvl(o, 69) < 0.015,
        "Chord Fit: F and A over C major play E and G (" + std::to_string(lvl(o, 64)) + ", " + std::to_string(lvl(o, 67)) + "; left " +
            std::to_string(lvl(o, 65)) + ", " + std::to_string(lvl(o, 69)) + ")");
  check(toneAt(o.ch[0], 3 * hz(64), a, z) > 0.035 && toneAt(o.ch[0], 3 * hz(65), a, z) < 0.008, "Chord Fit: a note's harmonics move with it");
  check(std::fabs(toneAt(o.ch[1], hz(64), a, z) - 0.5 * lvl(o, 64)) < 0.01, "Chord Fit: the stereo picture stays");
  check(rmsOf(o.ch[0], a, z) > 0.85 * rmsOf(two.ch[0], a, z) && rmsOf(o.ch[0], a, z) < 1.15 * rmsOf(two.ch[0], a, z), "Chord Fit: as loud as before");

  // the chord changes under the sound
  Buf c = played({64}, 3);
  chordFit(c, {{0, 1.5, Cmaj}, {1.5, 3, Fmaj}}, set);
  check(toneAt(c.ch[0], hz(64), 24000, 60000) > 0.12 && toneAt(c.ch[0], hz(65), 96000, 132000) > 0.12 && toneAt(c.ch[0], hz(64), 96000, 132000) < 0.02,
        "Chord Fit: E stays over C major and becomes F over F major");

  // notes already in the chord, and places with no chord, stay
  Buf in = played({60, 67}, 3), same = in;
  chordFit(same, {{0, 3, Cmaj}}, set);
  double diff = 0;
  for (size_t i = a; i < z; ++i) diff = std::max(diff, (double)std::fabs(same.ch[0][i] - in.ch[0][i]));
  check(diff < 0.01, "Chord Fit: notes of the chord sound as they did (off by " + std::to_string(diff) + ")");
  Buf none = two;
  chordFit(none, {{10, 11, Cmaj}}, set);
  diff = 0;
  for (size_t i = 0; i < none.frames(); ++i) diff = std::max(diff, (double)std::fabs(none.ch[0][i] - two.ch[0][i]));
  check(diff < 1e-5, "Chord Fit: where no chord is, nothing changes");

  // noise is no note
  Buf noise;
  noise.sr = 48000;
  noise.ch.assign(1, std::vector<float>(144000));
  uint32_t r = 7;
  for (float& v : noise.ch[0]) { r = r * 1664525u + 1013904223u; v = (float)(r / 4294967295.0 - 0.5) * 0.4f; }
  Buf n2 = noise;
  chordFit(n2, {{0, 3, Cmaj}}, set);
  Buf d = n2;
  for (size_t i = 0; i < d.frames(); ++i) d.ch[0][i] -= noise.ch[0][i];
  check(rmsOf(d.ch[0], a, z) < 0.35 * rmsOf(noise.ch[0], a, z), "Chord Fit: noise is mostly left alone (changed " + std::to_string(rmsOf(d.ch[0], a, z) / rmsOf(noise.ch[0], a, z)) + ")");

  // Only change: what is heard is the new minus the old
  ChordFitSet only = set;
  only.delta = true;
  Buf dl = two;
  chordFit(dl, {{0, 3, Cmaj}}, only);
  diff = 0;
  for (size_t i = 0; i < dl.frames(); ++i) diff = std::max(diff, (double)std::fabs(dl.ch[0][i] - (o.ch[0][i] - two.ch[0][i])));
  check(diff < 1e-5, "Chord Fit: Only change is new minus old");

  // Snap keeps or takes the wobble of a sung note
  const Buf wob = played({65}, 3, 48000, 0.25);
  ChordFitSet keep = set;
  keep.snap = 0;
  Buf kept = wob, hard = wob;
  chordFit(kept, {{0, 3, Cmaj}}, keep);
  chordFit(hard, {{0, 3, Cmaj}}, set);
  check(toneAt(hard.ch[0], hz(64), a, z) > 0.14 && toneAt(kept.ch[0], hz(64), a, z) < 0.13 && toneAt(hard.ch[0], hz(64), a, z) > 1.15 * toneAt(kept.ch[0], hz(64), a, z),
        "Chord Fit: Snap holds a wobbling note flat (" + std::to_string(toneAt(hard.ch[0], hz(64), a, z)) + " against " + std::to_string(toneAt(kept.ch[0], hz(64), a, z)) + ")");

  // on a clip: off = the recording; on with chords = a render of its own for those chords
  Value cf = obj({{"on", Value::boolean(true)}});
  ClipJob j = parseClip(clipV("c", "b", 0, 4, 2, obj({{"cf", cf}})), 120);
  check(j.cf.on && !needsRender(j), "Chord Fit with no chords under the clip: it plays its recording");
  j.chords = {{0, 2, Cmaj}};
  const std::string k1 = renderKey(j);
  check(needsRender(j), "Chord Fit with a chord under the clip renders");
  j.chords = {{0, 2, Fmaj}};
  check(renderKey(j) != k1, "Another chord, another render");
  Buf ren = renderClip(j, played({64}, 2));
  check(toneAt(ren.ch[0], hz(65), 24000, 72000) > 0.1, "The render plays E as F over F major");
}

// ---------------------------------------------------------------------------------------------------- song + cache


std::unique_ptr<song::Song> makeSong(const std::string& dir) {
  Buf a = hits(4, 0.5);
  Buf q = sine(330, 4, 48000, 0.4f, 2);
  for (size_t i = 72000; i < 120000; ++i) q.ch[0][i] = q.ch[1][i] = 0;  // 1 s of silence in the middle
  writeWav(dir + "/b1.wav", a);
  writeWav(dir + "/b2.wav", q);
  Value t1 = obj({{"id", S("t1")}, {"kind", S("audio")}, {"name", S("Beat")}, {"color", S("#f72585")},
                  {"clips", fm::makeArr({clipV("c1", "b1", 0, 8, 4), clipV("c3", "b1", 8, 4, 4)})}});
  Value t2 = obj({{"id", S("t2")}, {"kind", S("audio")}, {"name", S("Tone")}, {"color", S("#4cc9f0")}, {"clips", fm::makeArr({clipV("c2", "b2", 0, 8, 4)})}});
  Value song = obj({{"bpm", N(120)}, {"tracks", fm::makeArr({t1, t2})}});
  auto s = std::make_unique<song::Song>();
  s->openValue(song, "clipfx test");
  s->setWav("b1", dir + "/b1.wav");
  s->setWav("b2", dir + "/b2.wav");
  return s;
}

void tempoKeepsEdits() {
  std::string d = gOut + "/tempo";
  fs::create_directories(d);
  auto song = makeSong(d);
  SongHooks h;
  h.song = [&] { return song.get(); };
  auto model = makeSongModel(h);
  fm::Value sp;
  std::string err;
  fm::json::read(R"({"edits":[{"id":"e","on":true,"op":"erase","k":"box","t0":2,"t1":3,"f0":0,"f1":24000},
    {"id":"g","on":true,"op":"att","db":6,"k":"sel","parts":[{"k":"brush","rt":0.5,"rf":0.2,"pts":[[4,500]]}]}]})", sp, err);
  model->setClip("c2", {{"off", N(1)}, {"cd", obj({{"sp", sp}, {"gl", fm::makeArr({obj({{"x", N(4)}, {"v", N(-6)}})})}})}}, "Edit");
  const Buf was = clipSound(*model, "c2", false);
  song->setBpm(60);
  const Value c = model->clip("c2"), e = c.get("cd").get("sp").get("edits");
  const Buf now = clipSound(*model, "c2", false);
  double diff = 0;
  for (size_t i = 0; i < std::min(was.frames(), now.frames()); ++i) diff = std::max(diff, (double)std::fabs(was.ch[0][i] - now.ch[0][i]));
  check(c.get("off").num() == .5 && e.at(0).get("t0").num() == 1 && e.at(0).get("t1").num() == 1.5 && e.at(1).get("parts").at(0).get("pts").at(0).at(0).num() == 2 &&
            e.at(1).get("parts").at(0).get("rt").num() == .25 && c.get("cd").get("gl").at(0).get("x").num() == 2 && diff < 1e-4,
        "Tempo change: edits and gain line stay on the sound they were made on (difference " + std::to_string(diff) + ")");
  song->undo();
}

void testSongCache() {
  tempoKeepsEdits();
  std::string d = gOut + "/song";
  fs::remove_all(d);
  fs::create_directories(d);
  auto song = makeSong(d);
  song::Song* S0 = song.get();
  int edits = 0, reloads = 0;
  SongHooks h;
  h.song = [S0] { return S0; };
  h.selection = [] { return std::vector<std::string>{"c1"}; };
  h.edited = [&](bool reload) { ++edits; if (reload) ++reloads; };
  auto model = makeSongModel(h);
  RenderCache cache(*model, d + "/cache");
  cache.changed(0);
  check(!cache.poll(0) && S0->playAs.empty(), "Cache: clips without devices play their recording");
  check(setCd(*model, "c1", {{"st", N(3)}}, "Transpose"), "Edit: c.cd.st = 3 (one undo step)");
  check(S0->value().get("tracks").at(0).get("clips").at(0).get("cd").get("st").num() == 3 && S0->canUndo(), "Edit: in the song value, undoable");
  cache.changed(1.0);
  check(cache.rendering("c1") && cache.nextDue() > 1.1, "Cache: the render waits 150 ms after the change");
  cache.poll(1.05);
  check(S0->playAs.empty(), "Cache: nothing plays the render before it is made");
  cache.poll(1.2);
  cache.waitIdle(1.2);
  auto st = cache.state("c1");
  check(st && !st->playing.empty() && S0->playAs.count("c1") && fs::exists(S0->playAs["c1"]), "Cache: rendered on the worker, the clip plays it");
  std::string scene = S0->sceneJson(48000, d);
  check(scene.find(fs::path(S0->playAs["c1"]).filename().string()) != std::string::npos && scene.find("b1.wav") != std::string::npos, "Scene: the engine plays the render (c1) and the recording (c3)");
  Buf rendered;
  readWav(S0->playAs["c1"], rendered);
  check(std::fabs(rendered.seconds() - 4) < 0.01, "Render: 8 beats at 120 BPM = 4 s");
  std::printf("     render of 4 s stereo, +3 st: %.1f ms\n", cache.lastMs);
  // a second change while it plays the old render
  std::string first = S0->playAs["c1"];
  setCd(*model, "c1", {{"rev", Value::boolean(true)}}, "Reverse");
  cache.changed(2.0);
  check(S0->playAs["c1"] == first, "Cache: the old render keeps playing while the new one is made");
  cache.waitIdle(2.0);
  check(S0->playAs["c1"] != first, "Cache: then the new render plays");
  // undo twice: the recording again; redo: found in the cache without rendering
  int before = cache.renders;
  S0->undo(); cache.changed(3); S0->undo(); cache.changed(3);
  check(!S0->playAs.count("c1"), "Undo: the clip plays its recording again");
  S0->redo(); cache.changed(4);
  check(S0->playAs.count("c1") && S0->playAs["c1"] == first && cache.hits >= 1 && cache.renders == before, "Redo: the earlier render comes from the cache file at once");
  // fades with shapes reach the engine
  model->setClip("c3", {{"fi", N(1)}, {"fic", N(-0.5)}, {"fos", Value::boolean(true)}, {"fo", N(1)}}, "Fade");
  scene = S0->sceneJson(48000, d);
  check(scene.find("\"ki\":2") != std::string::npos && scene.find("\"so\":1") != std::string::npos, "Scene: fade curve (ki) and S-shape (so) go to the engine");
  // Commit / Uncommit
  check(commit(*model, "c1", d), "Commit: the devices baked into new audio");
  Value c1 = model->clip("c1");
  check(c1.get("cdu").isObj() && !c1.get("cd").isObj() && std::string(c1.get("buf").str()).rfind("cmt", 0) == 0, "Commit: c.cdu keeps the old settings, the clip plays new audio");
  cache.changed(5);
  check(!S0->playAs.count("c1") && S0->sceneJson(48000, d).find(std::string(c1.get("buf").str()) + ".wav") != std::string::npos, "Commit: the engine plays the committed file");
  check(uncommit(*model, "c1") && model->clip("c1").get("cd").get("st").num() == 3, "Uncommit: the settings come back");
  silenceOnSong(*model, S0);
  // Bounce in place, Consolidate
  setCd(*model, "c3", {{"pol", Value::boolean(true)}}, "Polarity");
  check(bounce(*model, {"c3"}, d, BounceOpts{}) == 1, "Bounce in place: one clip");
  Value c3 = model->clip("c3");
  check(c3.isObj() && !c3.get("cd").isObj() && !c3.get("fi").isNum() && S0->peaks.count(std::string(c3.get("buf").str())), "Bounce: new audio, devices and fades baked in, a waveform for it");
  std::vector<std::string> two;
  for (auto& c : S0->tracks[1].clips) two.push_back(c.id);
  BounceOpts co;
  co.consolidate = true;
  check(bounce(*model, two, d, co) == 1 && S0->tracks[1].clips.size() == 1 && std::fabs(S0->tracks[1].clips[0].len - 8) < 0.05, "Consolidate: the two parts become one clip again");
  // To drum pads
  model->setClip("c1", {{"cd", obj({{"sl", sliceValue(SliceSet{true, "grid", 1, 1, {}, 1, 0})}})}}, "Slice");
  size_t tracks = S0->tracks.size();
  ClipJob j = parseClip(model->clip("c1"), 120);
  auto src = model->source("b1");
  Buf u = src->slice(0, 192000);
  auto cuts = sliceCuts(u, j.sl, 0.5);
  check(model->addTrack(drumPadsTrack(j, cuts, u.frames(), u.sr, "#f72585"), "To drum pads") && S0->tracks.size() == tracks + 1, "To drum pads: a new drum track");
  Value nt = S0->value().get("tracks").at(1);
  check(std::string(nt.get("inst").get("type").str()) == "drums" && nt.get("inst").get("pads").size() == 16 && nt.get("clips").at(0).get("notes").size() == 8,
        "To drum pads: 16 pads (8 slices) and a clip with 8 notes");
  check(edits > 5 && reloads > 0, "Model: the arrangement hears every edit");
}

// ---------------------------------------------------------------------------------------------------- the app

struct TestHost : Host {
  std::string clip, dir, save;
  void saveFileDialog(const std::string&, std::function<void(std::string)> done) override { done(save); }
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

struct Rig {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  double now = 0;
  int W = 1280, H = 800;
  Rig(const std::string& dir) {
    fs::create_directories(dir);
    host.dir = dir;
    app = std::make_unique<AppCore>(host, 50, false);
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
  }
  ui::Window& win() { return app->ui(); }
  void frame(double dt = 1 / 60.0) {
    now += dt;
    if (!app->needsFrame(now)) return;
    app->draw(surf->getCanvas(), W, H, 1, now);
    app->frameDone({2.0, -1, dt * 1000});
  }
  void settle(double s = 0.4) { for (double t = 0; t < s; t += 1 / 60.0) frame(); }
  void shot(const std::string& name) {
    settle(0.3);
    app->draw(surf->getCanvas(), W, H, 1, now, true);
    SkPixmap pm;
    surf->peekPixels(&pm);
    SkFILEWStream f((gOut + "/" + name + ".png").c_str());
    SkPngEncoder::Encode(&f, pm, {});
  }
  double ms(int n = 20) {  // full frames (everything redrawn), ms each
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < n; ++i) { now += 1 / 60.0; app->draw(surf->getCanvas(), W, H, 1, now, true); }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / n;
  }
  ui::View* find(ui::View* v, const std::string& t) {
    if (v->hidden()) return nullptr;
    if (v->describe() == t) return v;
    for (auto& k : v->children()) if (ui::View* f = find(k.get(), t)) return f;
    return nullptr;
  }
  ui::View* findAny(const std::string& t) {
    auto ls = win().layers();
    for (auto it = ls.rbegin(); it != ls.rend(); ++it) if (ui::View* f = find(*it, t)) return f;
    return find(win().root(), t);
  }
  void click(ui::View* v, int button = 0) {
    SkRect r = v->winRect();
    float x = r.centerX(), y = r.centerY();
    app->pointer({PointerEvent::Move, x, y});
    app->pointer({PointerEvent::Down, x, y, button, 1, 0});
    app->pointer({PointerEvent::Up, x, y, button, 1, 0});
    frame();
  }
  void untilRendered(ui::ArrangeScreen* A, const std::string& id) {
    for (int i = 0; i < 1500; ++i) {
      frame();
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      if (A->song()->playAs.count(id) && i > 15) break;
    }
  }
};

// in a song: the chord track reaches the clip, and editing it makes a new render
void chordFitSong() {
  const std::string d = gOut + "/chordfit";
  fs::create_directories(d);
  auto song = makeSong(d);
  SongHooks h;
  h.song = [&] { return song.get(); };
  auto m = makeSongModel(h);
  setCd(*m, "c2", {{"cf", obj({{"on", Value::boolean(true)}})}}, "Chord Fit");
  RenderCache cache(*m, d + "/cache");
  cache.changed(0);
  cache.waitIdle(0);
  check(cache.renders == 0, "Chord Fit: a song without chords renders nothing");
  song->setChords({{0, 4, 0, "maj"}, {4, 4, 5, "min"}});
  const ClipJob j = m->job(m->clip("c2"));
  check(j.chords.size() == 2 && j.chords[0].pcs == ((1u << 0) | (1u << 4) | (1u << 7)) && j.chords[1].pcs == ((1u << 5) | (1u << 8) | (1u << 0)) &&
            std::fabs(j.chords[1].a - 2) < 1e-9 && std::fabs(j.chords[1].b - 4) < 1e-9,
        "Chord Fit: C and Fm of the chord track lie over the clip in its own seconds");
  cache.changed(1);
  cache.waitIdle(1);
  check(cache.renders == 1 && song->playAs.count("c2"), "Chord Fit: the clip plays the fitted render");
  Buf out;
  check(readWav(song->playAs["c2"], out) && toneAt(out.ch[0], hz(64), 12000, 36000) > 0.25, "Chord Fit: the 330 Hz tone (E) is still E over C");
  song->setChords({{0, 8, 5, "maj"}});
  cache.changed(2);
  cache.waitIdle(2);
  check(cache.renders == 2 && readWav(song->playAs["c2"], out) && toneAt(out.ch[0], hz(65), 12000, 36000) > 0.25, "Chord Fit: over F the same tone plays F");
}

void testApp() {
  std::string d = gOut + "/app";
  fs::remove_all(d);
  fs::create_directories(d);
  Rig R(d + "/settings");
  R.app->showArrangement(true);
  ui::ArrangeScreen* A = R.app->arrangement();
  auto song = makeSong(d);
  A->openSong(std::move(song));
  R.settle();
  A->select({"c1"}, false);
  auto& cmds = R.app->frame().cmds;
  check(cmds.find("clip.device") && cmds.find("clip.stripSilence") && cmds.find("clip.consolidate") && cmds.find("clip.toDrumPads"),
        "Commands: clip.device, stripSilence, consolidate, toDrumPads in the registry");
  std::vector<ui::MenuItem> items;
  A->clipMenuExtra("c1", items);
  bool hasDev = false;
  for (auto& m : items) if (m.label == "Audio Clip device…") hasDev = true;
  check(hasDev, "Clip right-click: Audio Clip device… and Edit audio entries");
  check(cmds.run("clip.device"), "Command: the panel opens for the selected audio clip");
  R.settle();
  std::shared_ptr<ClipFx> F = lastInstalled().lock();
  check(F && F->panel() && R.findAny("Audio Clip device"), "Panel: shown");
  if (!F || !F->panel()) return;
  double msClip = R.ms();
  R.shot("clipfx_panel_clip");
  // the gain line by pointer: a click in the picture adds a dot, the drag moves it
  ui::View* pic = R.findAny("clip picture");
  SkRect pr = pic->winRect();
  R.app->pointer({PointerEvent::Move, pr.left() + pr.width() * 0.6f, pr.top() + pr.height() * 0.6f, 0, 1, 0});
  R.app->pointer({PointerEvent::Down, pr.left() + pr.width() * 0.6f, pr.top() + pr.height() * 0.6f, 0, 1, 0});
  R.app->pointer({PointerEvent::Move, pr.left() + pr.width() * 0.7f, pr.top() + pr.height() * 0.65f, 0, 1, 0});
  R.app->pointer({PointerEvent::Up, pr.left() + pr.width() * 0.7f, pr.top() + pr.height() * 0.65f, 0, 1, 0});
  R.frame();
  Value gl = A->song()->value().get("tracks").at(0).get("clips").at(0).get("cd").get("gl");
  check(gl.size() == 2 && gl.at(1).get("v").num() < -5, "Gain line: a click in the picture adds a dot (dragged to " + std::to_string((int)gl.at(1).get("v").num()) + " dB)");
  check(A->song()->undoLabel() == "Gain line", "Gain line: the click and drag are one undo step");
  R.untilRendered(A, "c1");
  check(A->song()->playAs.count("c1") > 0, "App: the gain line renders on the worker; the arrangement's scene plays the render");
  R.shot("clipfx_panel_gainline");
  {  // an export right after an edit waits for the clip's sound
    const std::string work = fs::path(A->song()->audioDir()).parent_path().string() + "/bounce.wav";
    fs::remove(work);
    // another place at every run: a sound made once is kept and would be there at once
    const float away = (float)(std::chrono::steady_clock::now().time_since_epoch().count() / 1000 % 997) / 997;
    const SkPoint dot{pr.left() + pr.width() * (0.25f + 0.1f * away), pr.top() + pr.height() * (0.5f + 0.2f * away)};
    for (auto k : {PointerEvent::Move, PointerEvent::Down, PointerEvent::Up}) R.app->pointer({k, dot.x(), dot.y(), 0, 1, 0});
    R.host.save = d + "/Right away.wav";
    const RenderCache::State* st = F->cache().state("c1");
    check(st && F->cache().pending(), "a new dot: the clip is rendered again");
    R.app->fileServices().quickExport(false);
    bool begun = false, whole = false;
    for (int i = 0; i < 1500 && !begun; ++i) {
      if ((begun = fs::exists(work))) { whole = st->key == st->playing && A->song()->playAs["c1"] == F->cache().fileFor(st->key); break; }
      R.frame();
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    check(begun && whole, "Export right after an edit: it waits for the clip's new sound");
    for (int i = 0; i < 500 && R.app->fileServices().exporter()->busy(); ++i) { R.frame(); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
    check(R.app->fileServices().exporter()->ok(), "and then the file is made: " + R.app->fileServices().exporter()->summary());
    R.settle();
  }
  // Clip FX tab: + Add effect opens the menu of devices; the panels are the ones of a track
  auto fxOf = [&] { return A->song()->value().get("tracks").at(0).get("clips").at(0).get("cd").get("fx"); };
  F->selectTab(4);
  R.settle();
  for (const char* b : {"EQ", "Compressor", "Reverb", "Delay", "Clear", "Copy chain", "Paste", "Commit"})
    check(R.findAny(b) != nullptr, std::string("Clip FX: the ") + b + " button is in its place");
  if (ui::View* b = R.findAny("Compressor")) R.click(b);
  R.settle();
  check(fxOf().size() == 1 && fxOf().at(0).get("type").str() == "comp", "Clip FX: Compressor adds a Compressor");
  if (ui::View* b = R.findAny("Clear")) R.click(b);
  R.settle();
  check(fxOf().size() == 0, "Clip FX: Clear takes every effect off");
  if (auto* add = static_cast<dev::AddSlot*>(R.findAny("\xEF\xBC\x8B Add effect"))) check(add->sketch() != nullptr, "Clip FX: + Add effect has the drawing of its track");
  if (ui::View* add = R.findAny("\xEF\xBC\x8B Add effect")) R.click(add);
  R.settle();
  check(R.win().layers().size() >= 2, "Clip FX: + Add effect opens the devices menu");
  R.shot("clipfx_panel_fx_menu");
  R.win().closeLayer(R.win().layers().back());
  F->model().setClip("c1", {{"cd", fm::objWith(F->model().clip("c1").get("cd"), fm::key("fx"), fxValue({makeFx("comp"), makeFx("reverb")}))}}, "Add Clip FX");
  F->songChanged();
  R.settle();
  auto* panel = static_cast<dev::DevicePanel*>(R.findAny("device comp"));
  check(panel && R.findAny("device reverb"), "Clip FX: a Compressor and a Space reverb panel, as on a track");
  if (panel) {
    ui::Dial* dl = panel->dial("ratio");
    SkRect r = dl->winRect();
    R.app->pointer({PointerEvent::Down, r.centerX(), r.centerY() - 6, 0, 1, 0});
    for (int i = 1; i <= 8; ++i) { R.app->pointer({PointerEvent::Move, r.centerX(), r.centerY() - 6 - i * 4.f, 0, 1, 0}); R.frame(); }
    R.app->pointer({PointerEvent::Up, r.centerX(), r.centerY() - 38, 0, 1, 0});
    R.settle(0.8);
    double now1 = fxOf().at(0).get("p").get("ratio").num();
    check(now1 > 4.5, "Clip FX: turning Ratio changes the clip (" + std::to_string(now1) + ":1)");
    A->song()->undo();
    A->edited(true);
    R.settle();
    check(fxOf().size() == 2 && fxOf().at(0).get("p").get("ratio").num() == 4 && std::fabs(panel->state().v.at("ratio") - 4) < 1e-6, "Clip FX: the whole turn is one undo step and the dial follows");
  }
  double msFx = R.ms();
  R.shot("clipfx_panel_fx");
  // Slices tab: Slice it, by grid, a tile picked and reversed
  F->selectTab(3);
  R.settle();
  if (ui::View* b = R.findAny("Slice it")) R.click(b);
  if (ui::View* b = R.findAny("Grid")) R.click(b);
  R.settle();
  ui::View* sp = R.findAny("slices picture");
  check(sp != nullptr && A->song()->value().get("tracks").at(0).get("clips").at(0).get("cd").get("sl").get("on").boolean(), "Slices: Slice it, by grid");
  if (sp) {
    SkRect r = sp->winRect();
    R.app->pointer({PointerEvent::Down, r.left() + 10, r.bottom() - 20, 0, 1, 0});
    R.app->pointer({PointerEvent::Up, r.left() + 10, r.bottom() - 20, 0, 1, 0});
    R.frame();
  }
  if (ui::View* b = R.findAny("Next slice")) R.click(b);
  if (ui::View* b = R.findAny("Reverse")) R.click(b);
  R.settle();
  Value p0 = A->song()->value().get("tracks").at(0).get("clips").at(0).get("cd").get("sl").get("p").at(0);
  check(p0.get("i").num() == 1 && p0.get("r").boolean(), "Slices: the first tile plays slice 2, reversed");
  if (ui::View* b = R.findAny("Shuffle")) R.click(b);
  R.settle();
  double msSl = R.ms();
  R.shot("clipfx_panel_slices");
  // the other tabs
  F->selectTab(1);
  R.settle();
  R.shot("clipfx_panel_fades");
  F->selectTab(2);
  R.settle();
  R.shot("clipfx_panel_warp");
  // the Consolidate window (Remove silence: silence_checks.h)
  A->song()->splitClips({"c2"}, 4);
  A->edited(true);
  R.settle();
  A->select({A->song()->tracks[1].clips[0].id, A->song()->tracks[1].clips[1].id}, false);
  check(cmds.run("clip.consolidate") && R.findAny("Consolidate"), "Consolidate opens its window");
  R.settle();
  double msB = R.ms();
  R.shot("clipfx_bounce");
  // the window's own button is the last button with that text: run it through the window instead
  for (ui::View* l : R.win().layers()) if (l->describe() == "Consolidate") {
    std::function<void(ui::View*)> walk = [&](ui::View* v) { for (auto& k : v->children()) { if (k->describe() == "Consolidate" && k.get() != l && k->canFocus()) { R.click(k.get()); return; } walk(k.get()); } };
    walk(l);
  }
  R.settle();
  check(A->song()->tracks[1].clips.size() == 1, "Consolidate: one clip");
  // the arrangement with the gain line on c1
  R.win().closeLayer(R.findAny("Audio Clip device"));
  R.settle();
  R.shot("clipfx_arrangement");
  // the Spectrum window over the song: the clip's part, an edit is rendered at once, undo reaches the open window
  {
    A->select({"c1"}, false);
    const song::Clip* c = &A->song()->tracks[0].clips[0];
    A->song()->setClipEdges("c1", c->start + 1, 2, false);
    A->edited(true);
    R.settle();
    check(cmds.run("audio.spectral") && spectral::currentEditor(), "Spectrum: opens for the selected clip");
    spectral::SpectralEditor* E = spectral::currentEditor();
    spectral::editorFlush(E);
    R.settle();
    c = &A->song()->tracks[0].clips[0];
    const SkRect pic = spectral::editorCanvas(E)->winRect();
    check(std::fabs(spectral::editorAt(E, c->off, 1000).x() - pic.left() - 46) < 1 && std::fabs(spectral::editorAt(E, c->off + c->len, 1000).x() - pic.right() + 6) < 1,
          "Spectrum: shows the clip's part of its recording");
    const std::string before = F->cache().state("c1") ? F->cache().state("c1")->key : "";
    spectral::Edit cut;
    cut.k = "box"; cut.t0 = c->off; cut.t1 = c->off + 1; cut.f0 = 100; cut.f1 = 8000;
    spectral::editorSelect(E, cut);
    check(spectral::editorApply(E, "erase"), "Spectrum: Erase");
    const clipfx::RenderCache::State* st = F->cache().state("c1");
    check(st && st->key != before, "Spectrum: the edit asks for a new render of the clip at once");
    spectral::editorFlush(E);
    R.settle();
    R.shot("clipfx_spectrum");
    A->undoRedo(false);
    R.settle();
    check(spectral::currentEditor() == E && spectral::parseEdits(spectral::editorSp(E), false).empty(), "Spectrum: undo takes the edit out of the open window");
    R.win().closeLayer(R.win().topLayer());
    R.settle();
  }
  {  // Unmix into layers: into the clip, the window shows them, off and a move are heard, saved and read back
    A->select({"c2"}, false);
    int ti, ci;
    std::string id = "c2";
    if (!A->song()->findClip(id, ti, ci)) { id = A->song()->tracks[1].clips[0].id; A->song()->findClip(id, ti, ci); A->select({id}, false); }
    Buf rec;
    readWav(A->song()->wavPath(A->song()->tracks[(size_t)ti].clips[(size_t)ci].buf), rec);
    rec.stereo();
    auto part = [&](const char* n, uint32_t col, const Buf& b) { return ai::StemPart{n, col, std::make_shared<const std::vector<float>>(b.ch[0]), std::make_shared<const std::vector<float>>(b.ch[1]), b.sr}; };
    Buf voc = rec, hat = rec;
    for (auto& c : voc.ch) for (float& v : c) v *= .6f;
    for (auto& c : hat.ch) for (size_t i = 0; i < c.size(); ++i) c[i] = .05f * (float)std::sin(2 * kPi * 6000 * i / rec.sr);
    std::string said;
    check(R.app->ai()->bridge.addLayers(id, part("Original", 0xffcccccc, rec), {part("Vocals", 0xffff5d8f, voc), part("Sax & Brass", 0xffffb13d, hat)}, said), "Unmix into layers: " + said);
    R.settle();
    spectral::SpectralEditor* E = spectral::currentEditor();
    check(E && A->song()->tracks.size() == 2, "Layers: the Spectrum view opens, no new tracks");
    if (E) {
      spectral::editorFlush(E);
      R.settle();
      R.shot("clipfx_layers");
      const spectral::Layers L = spectral::parseLayers(spectral::editorSp(E), A->song()->tracks[(size_t)ti].clips[(size_t)ci].buf);
      check(L.v.size() == 3 && L.v[1].key == "saxbrass" && L.v[2].name == "Other" && !A->song()->playAs.count(id), "Layers: what is in none of them is in Other, and the clip still plays its recording");
      F->cache().waitIdle(1e3);
      spectral::Edit e;
      e.k = "box"; e.t0 = 1; e.t1 = 3; e.f0 = 200; e.f1 = 900;
      spectral::editorSetLayer(E, "vocals");
      spectral::editorSelect(E, e);
      check(spectral::editorMove(E, "other") && !spectral::editorMove(E, "nobody"), "Layers: a move to Other");
      spectral::editorFlush(E);
      R.settle();
      R.shot("clipfx_layers_move");
      auto sp = R.app->arrangement()->song()->clipValue(id).get("cd").get("sp");
      check(sp.get("edits").size() == 1 && sp.get("edits").at(0).get("ly").str() == "vocals" && sp.get("edits").at(0).get("to").str() == "other", "Layers: the move is in the song");
      std::string err;
      const std::string file = gOut + "/layers.421";
      song::Song back;
      const bool kept = A->song()->saveCopy(file, err, false) && back.open(file, err);
      int bt, bc;
      check(kept && back.findClip(id, bt, bc), "Layers: saved and opened " + err);
      if (kept && back.findClip(id, bt, bc)) {
        back.writeAudio(gOut + "/layers-audio", err);
        bool all = true;
        for (auto& l : spectral::parseLayers(frame::Json::parse(fm::json::toText(back.clipValue(id).get("cd").get("sp"))), back.tracks[(size_t)bt].clips[(size_t)bc].buf).v) all = all && fs::exists(back.wavPath(l.buf));
        check(all && back.clipValue(id).get("cd").get("sp").get("ly").get("list").size() == 3, "Layers: their sounds are in the saved song");
      }
      {  // Find Instrument: what was found is taken out of Other, and the layers still add up to the recording
        const std::string rb = A->song()->tracks[(size_t)ti].clips[(size_t)ci].buf;
        auto layers = [&] { return spectral::parseLayers(frame::Json::parse(fm::json::toText(A->song()->clipValue(id).get("cd").get("sp"))), rb); };
        const spectral::Layers was = layers();
        auto sound = [&](const spectral::Layer& l) { Buf b; readWav(A->song()->wavPath(l.buf), b); return b; };
        const Buf other = sound(was.v[2]);
        auto now = spectral::installedModel()->layerSound(id)(was.v[2].buf);
        Buf fl = other;
        for (auto& c : fl.ch) for (float& v : c) v *= .25f;
        ai::StemPart whole = part("", 0, other);
        whole.L = std::shared_ptr<const std::vector<float>>(now, &(*now)[0]);
        whole.R = std::shared_ptr<const std::vector<float>>(now, &(*now)[1]);
        check(R.app->ai()->bridge.addLayer(id, "other", whole, part("Flute", 0xff4cd6e0, fl), said), "Find Instrument takes it out: " + said);
        A->song()->writeAudio(gOut + "/layers-find", err);
        const spectral::Layers L2 = layers();
        bool sum = L2.v.size() == 4 && L2.v[2].name == "Flute" && L2.v[3].key == "other";
        if (sum) {
          const Buf f2 = sound(L2.v[2]), o2 = sound(L2.v[3]);
          for (size_t i = 0; i < other.ch[0].size(); i += 97) sum = sum && std::fabs(f2.ch[0][i] + o2.ch[0][i] - other.ch[0][i]) < 1e-4;
        }
        check(sum, "a layer of its own beside Other, and together they are what Other was");
        check(!R.app->ai()->bridge.addLayer(id, "other", whole, part("Flute", 0xff4cd6e0, fl), said) && said.find("changed") != std::string::npos, "a layer that changed meanwhile is left alone: " + said);
        A->undoRedo(false);
        check(layers().v.size() == 3 && layers().v[2].buf == was.v[2].buf, "one undo brings Other back");
        R.settle();
      }
      R.win().closeLayer(R.win().topLayer());
      R.settle();
    }
  }
  std::printf("     UI ms per full frame (headless CPU raster, 1280x800): panel Clip %.2f, Clip FX %.2f, Slices %.2f, Bounce %.2f\n",
              msClip, msFx, msSl, msB);
}

#include "silence_checks.h"

}  // namespace

int main(int argc, char** argv) {
  gOut = "clipfx-out";
  for (int i = 1; i + 1 < argc; i += 2) if (std::string(argv[i]) == "--out") gOut = argv[i + 1];
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  fs::create_directories(gOut);
  gOut = fs::absolute(gOut).string();
  auto t0 = std::chrono::steady_clock::now();
  testDsp();
  chordFitChecks();
  chordFitSong();
  testSongCache();
  testApp();
  testSilence();
  std::printf("%.1f s\n%d failed\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), gFails);
  return gFails ? 1 : 0;
}
