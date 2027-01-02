// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Grid in the whole app, with real clicks, heard through 421Thalamus.
//   fortuan_native_grid_test --out DIR     (exit 0 = every check passed)
// Knobs, words, cables, moving, adding, copying and deleting modules, undo; the big editor window, its map in the device,
// an edit while the dock shows another track; every preset drawn.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "frame/frame.h"
#include "devices/catalog.h"
#include "../../engine/core/device.h"
#include "devices/dock.h"
#include "devices/grid_front.h"
#include "devices/grid_help.h"
#include "devices/grid_patch.h"
#include "devices/grid_share.h"
#include "devices/grid_steps.h"
#include "devices/grid_view.h"
#include "devices/song_link.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "platform/fontmgr.h"
#include "rest/device_maker.h"
#include "rest/rest_util.h"
#include "song/engine.h"
#include "song/song.h"

namespace al { void registerCoreDevices(); }

namespace fs = std::filesystem;
using namespace fn;
using fm::Value;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  if (!ok) { std::printf("FAIL %s\n", what.c_str()); ++gFails; }
}
struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  std::string pick;  // what the user chooses in the file dialog
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done(pick.empty() ? std::vector<std::string>{} : std::vector<std::string>{pick}); }
  void saveFileDialog(const std::string&, std::function<void(std::string)> done) override { done(""); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};
Value parse(const std::string& t) { Value v; std::string e; if (!fm::json::read(t, v, e)) std::printf("json: %s\n", e.c_str()); return v; }
Value track(const char* id, const Value& inst) {
  return fm::objWith(parse(std::string("{\"id\":\"") + id + "\",\"name\":\"" + id + "\",\"kind\":\"inst\",\"color\":\"#7a8bff\",\"vol\":0.8,\"pan\":0,\"fx\":[],\"sends\":{},\"lanes\":[],\"clips\":[]}"),
                     fm::key("inst"), inst);
}
// The Grid as an effect, straight through the engine's device: every starting device against a test tone
void ownEffects(const dev::DeviceDef& d) {
  al::registerCoreDevices();
  const int N = 48000, Q = 128;
  std::vector<float> L(N), R(N);
  for (int i = 0; i < N; ++i) {  // a saw on the left, a sine on the right, in bursts so a follower has something to follow
    const float on = (i / 12000) % 2 ? .2f : 1.f;
    L[i] = on * .5f * (float)(2 * std::fmod(i * 110.0 / 48000, 1.0) - 1);
    R[i] = on * .5f * (float)std::sin(i * 6.283185307 * 220 / 48000);
  }
  auto run = [&](const Value& g, double mix, std::vector<float>& oL, std::vector<float>& oR, const std::string& turn = "", double to = 0) {
    fm::ObjBuilder p;
    p.set(fm::key("g"), g);
    p.set(fm::key("mix"), Value::num(mix));
    const Value M = g.get("mods");
    for (size_t i = 0; i < M.size(); ++i)
      for (const auto& q : dev::grid::kind(std::string(M.at(i).get("type").str()))->knobs)
        if (q.number()) p.set(fm::key("g" + std::to_string(i) + "_" + q.p.k), M.at(i).get("p").get(q.p.k).isNum() ? M.at(i).get("p").get(q.p.k) : Value::num(q.p.def));
    al::JValue j;
    std::string e;
    al::parseJson(fm::json::toText(p.build()), j, e);
    al::RenderContext c;
    c.sampleRate = 48000;
    auto dv = al::deviceRegistry().at("grfx")(c);
    dv->init(j);
    dv->ready();
    oL.assign(N, 0);
    oR.assign(N, 0);
    for (int at = 0; at < N; at += Q) {
      if (!turn.empty() && at == N / 2 / Q * Q) {
        al::JValue n;
        al::parseJson("{\"" + turn + "\":" + std::to_string(to) + "}", n, e);
        dv->set(n);
      }
      dv->process(L.data() + at, R.data() + at, oL.data() + at, oR.data() + at, std::min(Q, N - at));
    }
  };
  auto diff = [&](const std::vector<float>& a, const std::vector<float>& b, int from = 0) {
    double s = 0;
    for (int i = from; i < N; ++i) s += (a[i] - b[i]) * (double)(a[i] - b[i]);
    return std::sqrt(s / (N - from));
  };
  check(d.presets.size() >= 7, "Grid FX has its starting devices");
  for (const auto& pr : d.presets) {
    dev::DeviceState st = dev::DeviceState::fresh(d, "fx1");
    st.apply(d, pr);
    const Value g = st.nest["g"];
    std::vector<float> oL, oR, dL, dR;
    run(g, 100, oL, oR);
    double peak = 0;
    bool finite = true;
    for (int i = 0; i < N; ++i) {
      finite = finite && std::isfinite(oL[i]) && std::isfinite(oR[i]);
      peak = std::max({peak, std::fabs((double)oL[i]), std::fabs((double)oR[i])});
    }
    check(finite && peak > .02 && peak < 4, pr.name + ": sounds (peak " + std::to_string(peak) + ")");
    std::printf("  %-28s peak %.3f  change L %.4f R %.4f\n", pr.name.c_str(), peak, diff(oL, L), diff(oR, R));
    if (pr.id == "empty") check(diff(oL, L) < 1e-6 && diff(oR, R) < 1e-6, "Empty passes the track's sound as it is, left and right");
    else check(diff(oL, L) > .01, pr.name + ": changes the sound");
    run(g, 0, dL, dR);
    check(diff(dL, L) < 1e-6 && diff(dR, R) < 1e-6, pr.name + ": Effect amount 0 is the dry sound");
    for (const auto& f : dev::grid::Patch::read(g).frontItems()) check(!f.n.empty(), pr.name + ": front dial named");
    check(dev::grid::Patch::read(g).frontItems().size() == g.get("front").get("items").size(), pr.name + ": every front dial has its knob");
    if (pr.id != "empty") {
      const auto bad = dev::deviceProblems(g, dev::grid::Make::Effect);
      check(bad.empty(), pr.name + ": passes the check before sharing" + (bad.empty() ? std::string() : " (" + bad[0] + ")"));
    }
    if (pr.id == "wobble") {
      const Value none = parse("{\"mods\":[],\"cables\":[],\"v\":3}");
      const Value fixed = dev::deviceFix(none, dev::grid::Make::Effect);
      std::vector<float> fL, fR;
      check(!dev::deviceProblems(none, dev::grid::Make::Effect).empty() && dev::deviceProblems(fixed, dev::grid::Make::Effect).empty(), "the check mends an empty patch");
      run(fixed, 100, fL, fR);
      check(diff(fL, L) < 1.0 && diff(fL, L) >= 0, "the mended patch sounds");
      std::vector<float> tL, tR;
      run(g, 100, tL, tR, "g1_cut", 6000);
      check(diff(tL, oL, N / 2) > .01, "a knob turned while it plays changes the sound");
      const std::string file = dev::deviceText(g, dev::grid::Make::Effect);
      std::string why;
      const Value back = dev::deviceFrom(file, dev::grid::Make::Effect, &why), was = dev::grid::Patch::read(g).write();
      check(fm::equal(back.get("mods"), was.get("mods")) && fm::equal(back.get("cables"), was.get("cables")) && fm::equal(back.get("front").get("items"), was.get("front").get("items")), "a device file opens as it was saved");
      check(dev::deviceFrom(file, dev::grid::Make::Instrument, &why).isNull() && !why.empty(), "an effect's file is not opened as an instrument");
      check(dev::deviceFrom("{\"mods\":1}", dev::grid::Make::Effect, &why).isNull(), "another file is turned down");
    }
  }
}
// the steps: the same patch read as a row, and each edit of it (devices/grid_steps.h)
void steps() {
  using namespace dev::grid;
  auto add = [](Patch& p, const char* t, double x) { return p.mods[(size_t)p.add(t, x, 1)].id; };
  auto row = [](const Patch& p) {
    std::string s;
    for (auto& q : readSteps(p).steps) {
      s += (s.empty() ? "" : " ") + p.mods[(size_t)q.mod].type;
      for (auto& x : q.sides) s += (x.moves ? "<" : "+") + p.mods[(size_t)x.mod].type;
    }
    return s;
  };
  auto is = [&](const Patch& p, const std::string& want, const char* what) { check(row(p) == want, std::string(what) + ": " + row(p)); };
  Patch p;
  const std::string in = add(p, "in", 0), out = add(p, "out", 10);
  is(p, "out", "nothing plugged in");
  p.plug(in, 0, out, 0);
  is(p, "in out", "straight through");
  const std::string f = stepBefore(p, out, "filt"), d = stepBefore(p, out, "drive");
  is(p, "in filt drive out", "a step is added before another");
  check(stepBefore(p, out, "osc").empty() && stepBefore(p, out, "lfo").empty() && stepBefore(p, out, "ntrans").empty(), "what sound does not go through is not a step");
  const std::string l = stepMover(p, f, "lfo");
  is(p, "in filt<lfo drive out", "an LFO moves the filter");
  check(!canMove(p, f) && !canMove(p, d) && stepMover(p, f, "lfo").empty(), "one control input, one mover");
  check(stepSwap(p, f, d), "two steps change places");
  is(p, "in drive filt<lfo out", "with what moves them");
  check(!stepSwap(p, in, d) && !stepSwap(p, f, out), "the ways in and out stay where they are");
  for (size_t a = 0; a < p.mods.size(); ++a) for (size_t b = 0; b < a; ++b)
    check(!SkRect::Intersects(layout(p.mods[a], *kind(p.mods[a].type)).box, layout(p.mods[b], *kind(p.mods[b].type)).box), "no module lies on another");
  stepRemove(p, in);
  is(p, "in drive filt<lfo out", "the way in cannot be removed");
  stepRemove(p, f);
  is(p, "in drive out", "a step goes, its LFO goes with it");
  check(p.mods.size() == 3 && readSteps(p).loose == 0, "nothing is left over");
  const std::string m = stepBefore(p, out, "mix"), o = add(p, "noise", 5);
  p.plug(o, 0, m, 1);
  is(p, "in drive mix+noise out", "what is mixed in stands in the card");
  add(p, "verb", 20);
  check(readSteps(p).loose == 1, "a module on its own is counted");
  Patch round;
  round.mods = p.mods;
  round.plug(d, 0, d, 0);
  round.plug(d, 0, out, 0);
  is(round, "drive out", "a loop of cables ends");
  // notes: several may come together, a note cable fits no control input
  Patch n;
  const std::string ni = add(n, "nin", 0), no = add(n, "nout", 30), c = add(n, "nchance", 5), t = add(n, "ntrans", 12);
  n.plug(ni, 0, c, 0);
  n.plug(c, 0, no, 0);
  n.plug(c, 1, t, 0);
  n.plug(t, 0, no, 0);
  check(n.cables.size() == 4, "a note input takes as many cables as come");
  is(n, "nin nchance nout+ntrans", "the other way of the notes stands in the last card");
  check(!plugs(*kind("nin"), 0, *kind("ntrans"), 1) && !plugs(*kind("lfo"), 0, *kind("ntrans"), 0) && plugs(*kind("ndice"), 0, *kind("ntrans"), 1), "notes and controls keep to their own inputs");
}

// the Formula module, heard through Grid FX's engine
void formula() {
  auto out = [](const char* e, float in) {
    al::JValue j;
    std::string err;
    al::parseJson(std::string("{\"mix\":100,\"g\":{\"mods\":[{\"id\":\"i\",\"type\":\"in\",\"p\":{}},{\"id\":\"f\",\"type\":\"form\",\"p\":{\"e\":\"") + e +
                  "\"}},{\"id\":\"o\",\"type\":\"out\",\"p\":{}}],\"cables\":[{\"a\":\"i\",\"ao\":0,\"b\":\"f\",\"bi\":0},{\"a\":\"f\",\"ao\":0,\"b\":\"o\",\"bi\":0}]},\"g1_a\":2,\"g1_b\":1,\"g2_lvl\":1}", j, err);
    al::RenderContext c;
    c.sampleRate = 48000;
    auto dv = al::deviceRegistry().at("grfx")(c);
    dv->init(j);
    dv->ready();
    std::vector<float> L(128, in), R(128, -in), oL(128), oR(128);
    for (int k = 0; k < 40; ++k) dv->process(L.data(), R.data(), oL.data(), oR.data(), 128);
    return std::pair<float, float>{oL[127], oR[127]};
  };
  auto close3 = [](float a, double b) { return std::fabs(a - b) < 1e-3; };
  auto a = out("tanh(x*a)", .3f), b = out("x*b/2", .3f), c = out("broken(", .3f), d = out("x*1000", .3f);
  check(close3(a.first, std::tanh(.6)) && close3(a.second, -std::tanh(.6)), "a formula shapes left and right (" + std::to_string(a.first) + ")");
  check(close3(b.first, .15), "with its dials");
  check(close3(c.first, .3), "one that cannot be read lets the sound through");
  check(std::isfinite(d.first) && std::fabs(d.first) <= 4.01f, "and none is louder than 4");
}

// the Sample module, heard through Grid FX's engine: a 1 kHz tone that lasts a second
void samples() {
  auto tone = std::make_shared<std::vector<float>>(48000);
  for (int i = 0; i < 48000; ++i) (*tone)[(size_t)i] = .5f * (float)std::sin(i * 6.283185307 * 1003.3 / 48000);
  auto play = [&](const std::string& p, const std::string& more, int N, bool give = true) {
    al::JValue j;
    std::string err;
    al::parseJson("{\"mix\":100,\"g\":{\"mods\":[{\"id\":\"i\",\"type\":\"in\",\"p\":{}},{\"id\":\"s\",\"type\":\"samp\",\"p\":{\"buf\":\"b\"" + p +
                  "}},{\"id\":\"o\",\"type\":\"out\",\"p\":{}}],\"cables\":[{\"a\":\"i\",\"ao\":0,\"b\":\"s\",\"bi\":0},{\"a\":\"s\",\"ao\":0,\"b\":\"o\",\"bi\":0}]},\"g1_lvl\":100,\"g2_lvl\":1" + more + "}", j, err);
    al::RenderContext c;
    c.sampleRate = 48000;
    auto dv = al::deviceRegistry().at("grfx")(c);
    dv->init(j);
    dv->ready();
    std::vector<al::Processor::Run> runs(3);
    if (give) { runs[1].l = tone; runs[1].r = tone; }
    dv->giveRuns(runs);
    std::vector<float> in((size_t)N, 0.f), L((size_t)N), R((size_t)N);
    for (int i = 60000; i < std::min(N, 60400); ++i) in[(size_t)i] = 1;  // a trigger, after the tone has ended
    for (int at = 0; at < N; at += 128) dv->process(in.data() + at, in.data() + at, L.data() + at, R.data() + at, std::min(128, N - at));
    return L;
  };
  auto rms = [](const std::vector<float>& v, int a, int b) { double e = 0; for (int i = a; i < b; ++i) e += v[(size_t)i] * v[(size_t)i]; return std::sqrt(e / (b - a)); };
  auto rounds = [](const std::vector<float>& v, int a, int b) { int n = 0; for (int i = a + 1; i < b; ++i) n += v[(size_t)i - 1] < 0 && v[(size_t)i] >= 0; return n; };
  auto step = [](const std::vector<float>& v, int a, int b) { float m = 0; for (int i = a + 1; i < b; ++i) m = std::max(m, std::fabs(v[(size_t)i] - v[(size_t)i - 1])); return m; };
  const auto once = play("", "", 72000);
  double off = 0;
  for (int i = 100; i < 47000; ++i) off = std::max(off, (double)std::fabs(once[(size_t)i] - (*tone)[(size_t)i]));
  check(off < 1e-3, "a sound plays as it was recorded (" + std::to_string(off) + ")");
  check(rms(once, 49000, 59000) < 1e-6 && rms(once, 60500, 71000) > .3, "Once ends, and a trigger starts it again");
  const auto loop = play(",\"how\":\"loop\"", ",\"g1_start\":37.3", 144000);
  check(rms(loop, 100000, 140000) > .3 && step(loop, 200, 144000) < .09f, "Loop goes round without a click (" + std::to_string(step(loop, 200, 144000)) + ")");
  const auto up = play("", ",\"g1_semi\":12", 20000), high = play(",\"how\":\"loop\"", ",\"g1_semi\":24,\"g1_start\":100", 96000);
  check(std::abs(rounds(up, 1000, 13000) - 502) <= 2, "twelve up is twice as fast (" + std::to_string(rounds(up, 1000, 13000)) + ")");
  check(rms(high, 1000, 90000) < 1 && std::isfinite(rms(high, 1000, 90000)), "the dials at their ends stay sound");
  check(rms(play("", "", 9600, false), 0, 9600) == 0, "a Sample without a sound is silent");
}

// every device that can stand in a patch, with its own dials: heard, never late, the same whatever the block, silent at Effect amount 0
void devicesInside() {
  using namespace dev::grid;
  const int N = 24000;
  std::vector<float> x(N);
  for (int i = 0; i < N; ++i) x[(size_t)i] = (i / 6000) % 2 ? 0.f : .4f * (float)(2 * std::fmod(i * 110.0 / 48000, 1.0) - 1);
  int n = 0;
  for (const auto& k : kinds()) {
    if (!k.dev) continue;
    ++n;
    Patch p;
    const std::string in = p.mods[(size_t)p.add("in", 0, 1)].id, d = p.mods[(size_t)p.add(k.type, 5, 1)].id, out = p.mods[(size_t)p.add("out", 14, 1)].id;
    p.plug(in, 0, d, 0);
    p.plug(d, 0, out, 0);
    p.set(2, "lvl", Value::num(1));
    auto run = [&](double amount, int first) {
      fm::ObjBuilder o;
      o.set(fm::key("g"), p.write());
      o.set(fm::key("mix"), Value::num(100));
      if (amount < 100) o.set(fm::key("g1_omx"), Value::num(amount));
      al::JValue j;
      std::string e;
      al::parseJson(fm::json::toText(o.build()), j, e);
      al::RenderContext c;
      c.sampleRate = 48000;
      auto dv = al::deviceRegistry().at("grfx")(c);
      dv->init(j);
      dv->ready();
      {
        auto own = al::deviceRegistry().at(k.dev->type)(c);
        al::JValue none;
        al::parseJson("{}", none, e);
        own->init(none);
        own->ready();
        check(own->addedLatency() == 0, k.name + " by itself is not late");
      }
      check(dv->addedLatency() == 0, k.name + " is not late");
      std::vector<float> L((size_t)N), R((size_t)N);
      for (int at = 0, b = first; at < N; at += b, b = 128) { b = std::min(b, N - at); c.currentFrame = at; dv->process(x.data() + at, x.data() + at, L.data() + at, R.data() + at, b); }
      return L;
    };
    auto apart = [&](const std::vector<float>& a, const std::vector<float>& b) { double m = 0; for (size_t i = 0; i < a.size(); ++i) m = std::max(m, (double)std::fabs(a[i] - b[i])); return m; };
    const auto a = run(100, 128);
    double peak = 0;
    bool fine = true;
    for (float v : a) { fine = fine && std::isfinite(v); peak = std::max(peak, (double)std::fabs(v)); }
    check(fine && peak > 1e-4 && peak < 8, k.name + " sounds in a patch (peak " + std::to_string(peak) + ")");
    std::printf("  %-22s peak %.3f  change %.3f\n", k.name.c_str(), peak, apart(a, x));
    if (k.knob("omx")) { const auto dry = run(0, 128); double m = 0; for (int i = 2000; i < N; ++i) m = std::max(m, (double)std::fabs(dry[(size_t)i] - x[(size_t)i])); check(m < 1e-5, k.name + ": amount 0 is the dry sound"); }
    for (auto& pr : k.dev->presets) if (pr.twin < 0) { const Value v = devicePreset(*k.dev, pr); check(v.isObj(), k.name + " takes " + pr.name); break; }
    for (auto& q : k.knobs) if (q.list()) { const Value v = deviceWord(*k.dev, p.mods[1].raw.get("p"), q.p.k, q.opts.back()); dev::grid::Mod m = p.mods[1]; m.raw = fm::objWith(m.raw, fm::key("p"), v); check(m.word(q) == q.opts.back(), k.name + ": " + q.p.label + " can be set (" + m.word(q) + ")"); }
  }
  check(n >= 45, "the devices are there (" + std::to_string(n) + ")");
}
// the wishes: each adds modules that stand in the chain and are heard, with its dial on the front; asked again it is more of it
void wishing() {
  using namespace dev::grid;
  const int N = 24000;
  std::vector<float> x(N);
  for (int i = 0; i < N; ++i) x[(size_t)i] = (i / 6000) % 2 ? 0.f : .4f * (float)(2 * std::fmod(i * 110.0 / 48000, 1.0) - 1);
  auto run = [&](const Patch& p) {
    fm::ObjBuilder o;
    o.set(fm::key("g"), p.write());
    o.set(fm::key("mix"), Value::num(100));
    al::JValue j;
    std::string e;
    al::parseJson(fm::json::toText(o.build()), j, e);
    al::RenderContext c;
    c.sampleRate = 48000;
    auto dv = al::deviceRegistry().at("grfx")(c);
    dv->init(j);
    dv->ready();
    std::vector<float> L((size_t)N), R((size_t)N);
    for (int at = 0; at < N; at += 120) { c.currentFrame = at; dv->process(x.data() + at, x.data() + at, L.data() + at, R.data() + at, 120); }
    return L;
  };
  auto apart = [&](const std::vector<float>& a, const std::vector<float>& b) { double m = 0; for (size_t i = 0; i < a.size(); ++i) m = std::isfinite(a[i]) ? std::max(m, (double)std::fabs(a[i] - b[i])) : 1e9; return m; };
  auto right = [&](const Patch& p) {  // every cable fits, one cable per input that is no note input
    for (auto& c : p.cables) {
      const int a = p.find(c.a), b = p.find(c.b);
      if (a < 0 || b < 0 || !plugs(*kind(p.mods[(size_t)a].type), c.ao, *kind(p.mods[(size_t)b].type), c.bi)) return false;
    }
    for (auto& m : p.mods) for (auto& q : kind(m.type)->knobs) if (q.number() && (m.num(q) < q.p.lo || m.num(q) > q.p.hi)) return false;
    return readSteps(p).loose == 0;
  };
  for (bool notes : {false, true}) {
    Patch start;
    const std::string in = start.mods[(size_t)start.add(notes ? "nin" : "in", 0, 1)].id, out = start.mods[(size_t)start.add(notes ? "nout" : "out", 6, 1)].id;
    start.plug(in, 0, out, 0);
    if (!notes) start.set(1, "lvl", Value::num(1));
    Patch all = start;
    for (auto& w : wishes()) {
      if (w.notes != notes) continue;
      Patch p = start;
      const std::string says = grant(p, w.id);
      check(!says.empty() && p.mods.size() > start.mods.size() && right(p) && p.frontItems().size() == 1, std::string(w.name) + " adds modules and a dial (" + says + ")");
      check(says.size() < 60, std::string(w.name) + " says it in one short line");
      const size_t n = p.mods.size();
      const std::vector<float> once = notes ? x : run(p);
      if (!notes) check(apart(once, x) > .01 && apart(once, x) < 4, std::string(w.name) + " is heard (" + std::to_string(apart(once, x)) + ")");
      for (int i = 0; i < 12; ++i) grant(p, w.id);
      check(p.mods.size() == n && right(p) && p.frontItems().size() == 1, std::string(w.name) + " asked again is more of it, never another module");
      if (!notes) check(apart(run(p), once) > .001 && apart(run(p), x) < 4, std::string(w.name) + " at its end is heard");
      check(!grant(all, w.id).empty(), std::string(w.name) + " after the others");
      Patch none;
      none.add(notes ? "nin" : "in", 0, 0);
      check(grant(none, w.id).empty() && none.mods.size() == 1, std::string(w.name) + " without an Output leaves the patch alone");
    }
    check(right(all), notes ? "all note wishes together fit" : "all wishes together fit");
    if (!notes) {
      std::string order;
      for (auto& s : readSteps(all).steps) order += all.mods[(size_t)s.mod].type + " ";
      check(order.find("fx:widen") < order.find("fx:etape") && order.find("fx:etape") < order.find("fx:hall") && order.find("fx:hall") < order.find("fx:side") && order.find("drive") < order.find("fx:widen"), "tone, width, echo, reverb, pump: " + order);
      check(apart(run(all), x) < 6, "all of them together stay in bounds");
    }
  }
  // the filter's Cutoff is held by an envelope: the wobble brings its own filter
  Patch e;
  const std::string o = e.mods[(size_t)e.add("osc", 0, 0)].id, f = e.mods[(size_t)e.add("filt", 6, 0)].id, a = e.mods[(size_t)e.add("adsr", 6, 4)].id, z = e.mods[(size_t)e.add("out", 12, 0)].id;
  e.plug(o, 0, f, 0); e.plug(f, 0, z, 0); e.plug(a, 0, f, 1);
  check(!grant(e, "wobble").empty() && right(e) && e.mods.size() == 6, "an envelope keeps its filter");
}
// whose a device is: the first maker is never lost, a turned front dial is no remix, what a file brings is checked
void makers() {
  using namespace dev::grid;
  Patch p;
  const std::string in = p.mods[(size_t)p.add("in", 0, 1)].id, d = p.mods[(size_t)p.add("drive", 5, 1)].id, out = p.mods[(size_t)p.add("out", 10, 1)].id;
  p.plug(in, 0, d, 0);
  p.plug(d, 0, out, 0);
  p.toggleFront(d, "drive");
  auto text = [&](const char* k) { return std::string(p.front.get(k).str()); };
  auto put = [&](const char* k, const std::string& v) { p.front = fm::objWith(p.front, fm::key(k), Value::str(v)); };
  put("name", "Tide");
  put("scr", "rings");
  dev::claim(p, "Ana");
  check(text("maker") == "Ana" && dev::madeFrom(p.front).empty(), "a new device is its maker's");
  auto pass = [&](const char* to) {  // through a file to somebody else
    std::string why;
    const std::string file = dev::deviceText(p.write(), Make::Effect, {}, "AAAA");
    Value j;
    std::string err;
    check(fm::json::read(file, j, err) && j.get("name").str() == p.front.get("name").str() && j.get("maker").str() == p.front.get("maker").str() && j.get("demo").str() == "AAAA", std::string("the file says name, maker and sound: ") + to);
    check(!j.get("g").get("front").get("mark").isStr(), "and nothing that is only for this song");
    p = Patch::read(dev::deviceFrom(file, Make::Effect, &why));
  };
  pass("Bo");
  check(dev::isTheirs(p) && text("maker") == "Ana" && text("scr") == "rings", "opened: still Ana's");
  dev::claim(p, "Bo");
  check(text("maker") == "Ana", "an unchanged device cannot be claimed");
  p.set(1, "drive", Value::num(90));
  check(dev::isTheirs(p), "a dial on the front is for turning");
  p.set(2, "lvl", Value::num(.2));
  check(!dev::isTheirs(p), "a dial inside is a change");
  put("name", "Storm");
  dev::claim(p, "Bo");
  check(text("maker") == "Bo" && dev::madeFrom(p.front).size() == 1 && dev::madeFrom(p.front)[0].maker == "Ana" && dev::madeFrom(p.front)[0].name == "Tide", "a remix says what it was made from");
  dev::claim(p, "Bo");
  check(dev::madeFrom(p.front).size() == 1, "saved twice is one remix");
  for (int i = 0; i < 30; ++i) { pass("Cy"); p.set(2, "lvl", Value::num(.3 + i * .01)); dev::claim(p, "Cy" + std::to_string(i)); }
  const auto from = dev::madeFrom(p.front);
  check(from.size() <= 16 && from[0].maker == "Ana" && from[1].maker != "Bo", "after thirty remixes the first maker still stands first");
  // a file somebody wrote by hand
  fm::ObjBuilder bad;
  bad.set(fm::key("name"), Value::str(std::string(100000, 'x')));
  bad.set(fm::key("pic"), Value::str("photo"));
  bad.set(fm::key("photo"), Value::str("no picture at all"));
  bad.set(fm::key("scr"), Value::str("explode"));
  bad.set(fm::key("junk"), Value::str(std::string(100000, 'y')));
  const Value c = dev::cleanFront(bad.build());
  check(fm::json::toText(c).size() < 200 && c.get("pic").str().empty() && c.get("scr").str().empty(), "a damaged front is cleaned");
}

}  // namespace

int main(int argc, char** argv) {
  std::string out = "grid-out";
  for (int i = 1; i + 1 < argc; i += 2) if (std::string(argv[i]) == "--out") out = argv[i + 1];
  fs::remove_all(out + "/state");   // what an earlier run in the same folder learned (first steps, maker) does not count
  fs::create_directories(out + "/state");
  song::useThalamus(argv[0]);
  const auto& cat = dev::Catalog::get();
  TestHost host;
  host.dir = out + "/state";
  auto app = std::make_unique<AppCore>(host, 0, false);
  const int W = 1600, H = 1000;
  auto surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
  double now = 0;
  auto settle = [&](double s) {
    for (double t = 0; t < s; t += 1 / 60.0) {
      now += 1 / 60.0;
      if (app->arrangement()) app->arrangement()->engine().poll();
      if (app->needsFrame(now)) app->draw(surf->getCanvas(), W, H, 1, now);
      app->frameDone({2.0, -1, 16.7});
      std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
  };
  auto png = [&](const std::string& n) { settle(0.1); SkPixmap pm; SkFILEWStream f((out + "/" + n).c_str()); if (surf->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {}); };
  settle(0.2);
  {
    song::Song s;
    s.openValue(fm::objWith(parse("{\"bpm\":120,\"master\":0}"), fm::key("tracks"),
                            fm::makeArr({track("t1", dev::newInst(*cat.inst("grid"))), track("t2", dev::newInst(*cat.inst("saw")))})), "Grid");
    std::string err;
    check(s.save(out + "/grid.421", err), "the song is saved " + err);
  }
  check(app->openSong(out + "/grid.421"), "the app opens it");
  app->showArrangement(true);
  app->showDevices(true);
  app->arrangement()->selectTrack(0);
  ownEffects(*cat.fx("grfx"));
  steps();
  formula();
  samples();
  devicesInside();
  wishing();
  makers();
  auto* D = app->devicesDock();
  auto* S = app->arrangement()->song();
  auto& E = app->arrangement()->engine();
  auto ready = [&] { settle(0.7); for (int i = 0; i < 400 && E.loading(); ++i) settle(0.02); };
  ready();
  auto g = [&] { return S->value().get("tracks").at(0).get("inst").get("g"); };
  auto mods = [&] { return g().get("mods"); };
  auto cables = [&] { return (int)g().get("cables").size(); };
  auto inDevice = [&]() -> dev::GridView* { auto* p = D->chain()->panel("inst"); return p ? p->grid() : nullptr; };
  check(inDevice() != nullptr, "the patch shows in the device");
  if (!inDevice()) return 1;

  dev::GridView* V = inDevice();
  auto L = [&](const char* type, int nth = 0) {  // where a module's parts are
    for (auto& m : V->patch().mods) if (m.type == type && nth-- == 0) return dev::grid::layout(m, *dev::grid::kind(m.type));
    std::printf("no module %s\n", type);
    return dev::grid::Layout();
  };
  auto win = [&](SkPoint world) { const SkPoint q = V->toView(world); const SkRect r = V->winRect(); return SkPoint{r.left() + q.x(), r.top() + q.y()}; };
  auto ctl = [&](const char* type, const char* k, const char* word = "") {
    for (auto& c : L(type).ctls) if (c.k->p.k == k && c.word == word) return win({c.x, c.y});
    check(false, std::string("no knob ") + k);
    return SkPoint{0, 0};
  };
  auto num = [&](const char* type, const char* k) { for (size_t i = 0; i < mods().size(); ++i) if (mods().at(i).get("type").str() == type) return mods().at(i).get("p").get(k).num(); return -1.0; };
  auto press = [&](SkPoint a, int button = 0, int clicks = 1, uint32_t m = 0) { app->pointer({PointerEvent::Move, a.x(), a.y()}); app->pointer({PointerEvent::Down, a.x(), a.y(), button, clicks, m}); };
  auto drag = [&](SkPoint a, SkPoint b, uint32_t m = 0) {
    press(a, 0, 1, m);
    for (int i = 1; i <= 6; ++i) { app->pointer({PointerEvent::Move, a.x() + (b.x() - a.x()) * i / 6, a.y() + (b.y() - a.y()) * i / 6, 0, 1, m}); settle(0.02); }
    app->pointer({PointerEvent::Up, b.x(), b.y(), 0, 1, m});
  };
  auto click = [&](SkPoint a, int button = 0, int clicks = 1) { press(a, button, clicks); app->pointer({PointerEvent::Up, a.x(), a.y(), button, clicks, 0}); };
  auto level = [&] {  // the loudest the track gets in the next half second
    std::vector<std::pair<std::string, song::Meter>> m;
    float peak = 0;
    for (int i = 0; i < 50; ++i) {
      E.poll();
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      m.clear();
      if (E.meters(m)) for (auto& [id, k] : m) if (id == "t1") peak = std::max({peak, (float)k.l, (float)k.r});
    }
    return peak;
  };
  std::function<ui::View*(ui::View*, const std::string&)> under = [&](ui::View* v, const std::string& what) -> ui::View* {
    if (v->hidden()) return nullptr;
    if (v->describe() == what) return v;
    for (auto& k : v->children()) if (auto* f = under(k.get(), what)) return f;
    return nullptr;
  };
  auto find = [&](const std::string& what) -> ui::View* {
    auto ls = app->ui().layers();
    for (size_t i = ls.size(); i-- > 0;) if (auto* f = under(ls[i], what)) return f;
    return under(D, what);
  };
  auto clickOn = [&](const std::string& what) {
    ui::View* v = find(what);
    check(v != nullptr, "'" + what + "' is there");
    if (!v) return;
    const SkRect r = v->winRect();
    click({r.centerX(), r.centerY()});
    settle(0.1);
  };
  auto button = [&](ui::View* in, const std::string& what) {
    ui::View* v = under(in, what);
    check(v != nullptr, "the button '" + what + "' is there");
    if (v) { const SkRect r = v->winRect(); click({r.centerX(), r.centerY()}); settle(0.1); }
  };
  png("grid-device.png");

  // every module can be seen at first
  const SkRect all = V->patch().bounds(), vb = V->winRect();
  check(vb.contains(win({all.left(), all.top()}).x(), win({all.left(), all.top()}).y()) && vb.contains(win({all.right(), all.bottom()}).x(), win({all.right(), all.bottom()}).y()), "the whole patch fits");
  check(V->patch().mods.size() == 6 && cables() == 5, "the start patch: 6 modules, 5 cables");

  // the cables lie behind the modules: inside a module nothing changes when they are all pulled (24 Dec 2026, they ran over
  // names and dials). The sockets at its edges are left out
  {
    auto grab = [&] {
      settle(0.3);
      SkPixmap pm;
      surf->peekPixels(&pm);
      std::vector<SkColor> px;
      for (auto& m : V->patch().mods) {
        const SkRect b = dev::grid::layout(m, *dev::grid::kind(m.type)).box.makeInset(11, 3);
        const SkPoint p = win({b.left(), b.top()}), q = win({b.right(), b.bottom()});
        for (int y = (int)p.y(); y < (int)q.y(); ++y) for (int x = (int)p.x(); x < (int)q.x(); ++x) px.push_back(pm.getColor(x, y));
      }
      return px;
    };
    const Value inst = S->value().get("tracks").at(0).get("inst"), patch = inst.get("g");
    // a cable from the first module's output to the last one's input goes right through what stands between
    auto with = [&](const char* cables) {
      D->write(0, "inst", fm::objWith(inst, fm::key("g"), fm::objWith(patch, fm::key("cables"), parse(cables))), true);
      D->setTracks(S->value().get("tracks"));
      ready();
      V = inDevice();
    };
    std::string across = "[";
    const auto& ms = V->patch().mods;
    for (size_t i = 1; i < ms.size(); ++i)
      if (!dev::grid::kind(ms[i].type)->ins.empty() && !dev::grid::kind(ms[0].type)->outs.empty())
        across += std::string(across.size() > 1 ? "," : "") + "{\"a\":\"" + ms[0].id + "\",\"ao\":0,\"b\":\"" + ms[i].id + "\",\"bi\":0}";
    with((across + "]").c_str());
    check(cables() >= 3, "cables from the first module to all the others (" + std::to_string(cables()) + ")");
    png("grid-cables-behind.png");
    const auto all1 = grab();
    const auto plug = win(L(V->patch().mods[0].type.c_str()).outs[0]);
    app->pointer({PointerEvent::Move, plug.x(), plug.y()});
    const auto lifted = grab();
    png("grid-cables-front.png");
    size_t up = 0;
    for (size_t i = 0; i < std::min(all1.size(), lifted.size()); ++i) up += all1[i] != lifted[i];
    check(up > 200, "with the pointer on a socket its cables come to the front (" + std::to_string(up) + " pixels)");
    app->pointer({PointerEvent::Move, 700, 400});
    check(grab() == all1, "and go back behind the modules");
    with("[]");
    const auto none = grab();
    size_t off = 0;
    for (size_t i = 0; i < std::min(all1.size(), none.size()); ++i) off += all1[i] != none[i];
    check(all1.size() == none.size() && all1.size() > 5000 && off == 0, "no cable runs over a module (" + std::to_string(off) + " of " + std::to_string(all1.size()) + " pixels)");
    D->write(0, "inst", inst, true);
    D->setTracks(S->value().get("tracks"));
    ready();
    V = inDevice();
    check(V && cables() == 5, "the start patch is back");
  }

  // a click on empty space plays it
  const SkPoint empty = win({all.right() + 12, all.bottom() - 10});
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  click(empty);
  check(level() > 0.002f, "a click on empty space is heard");

  // a knob: live, without a new scene; one undo step
  const double cut = num("filt", "cut");
  const uint64_t sent = D->paramsSent;
  const SkPoint k = ctl("filt", "cut");
  drag(k, {k.x(), k.y() - 40});
  check(D->paramsSent > sent, "a turned knob goes to the engine live");
  settle(0.7);
  check(num("filt", "cut") > cut * 2, "Cutoff went up (" + std::to_string(num("filt", "cut")) + ")");
  app->arrangement()->undo();
  ready();
  check(std::fabs(num("filt", "cut") - cut) < 1e-6, "one undo brings it back");
  click(ctl("filt", "res"), 0, 1);
  click(ctl("filt", "res"), 0, 2);
  settle(0.7);
  check(num("filt", "res") == 4, "a double-click sets the default");
  // turned right down, the filter is heard closing
  auto tone = [&] { std::this_thread::sleep_for(std::chrono::milliseconds(700)); level(); click(empty); return level(); };
  const float before = tone();
  { const SkPoint q = ctl("out", "lvl"); drag(q, {q.x(), q.y() + 160}); }
  const float after = tone();
  check(after < before * .1f, "Level at 0 is silent at once (" + std::to_string(before) + " -> " + std::to_string(after) + ")");
  settle(0.7);
  app->arrangement()->undo();
  ready();

  // a word
  click(ctl("osc", "wave", "square"));
  ready();
  check(mods().at(0).get("p").get("wave").str() == "square", "a click chooses the wave");

  // cables: off, on, onto another input
  drag(win(L("out").ins[0]), empty);
  ready();
  check(cables() == 4, "a cable pulled off its input is gone");
  std::this_thread::sleep_for(std::chrono::milliseconds(700));
  level();
  click(empty);
  check(level() < 0.001f, "unplugged, it is silent");
  drag(win(L("vca").outs[0]), win(L("out").ins[0]));
  ready();
  check(cables() == 5, "a cable from an output to an input");
  check(tone() > 0.002f, "plugged in, it sounds again");
  drag(win(L("lfo").outs[0]), win(L("filt").ins[1]));
  ready();
  check(cables() == 5, "an input takes one cable: the new one replaces the old one");

  // move a module; nothing you hear changes
  const auto place = [&](size_t i) { return SkPoint{(float)mods().at(i).get("x").num(), (float)mods().at(i).get("y").num()}; };
  const SkPoint p0 = place(5);
  const SkRect ob = L("out").box;
  drag(win({ob.centerX() + 30, ob.top() + 8}), win({ob.centerX() + 60, ob.top() + 38}));
  settle(0.7);
  check(std::fabs(place(5).x() - p0.x() - 1) < 0.6 && std::fabs(place(5).y() - p0.y() - 1) < 0.6 && place(5) != p0, "a module moves");
  app->arrangement()->undo();
  ready();

  // add, copy, delete
  clickOn("Add");
  png("grid-add.png");
  clickOn("add Reverb");
  ready();
  check(mods().size() == 7 && mods().at(6).get("type").str() == "verb" && mods().at(6).get("p").get("size").num() == 1.8, "+ Add adds a module with its settings");
  button(V, "Fit");
  click(win({L("verb").box.centerX(), L("verb").box.top() + 8}), 1);
  settle(0.1);
  png("grid-module-menu.png");
  clickOn("Duplicate");
  ready();
  check(mods().size() == 8 && mods().at(7).get("id").str() != mods().at(6).get("id").str(), "Duplicate");
  click(win({L("filt").box.centerX(), L("filt").box.top() + 8}), 1);
  settle(0.1);
  clickOn("Delete module");
  ready();
  check(mods().size() == 7 && cables() == 2, "Delete takes its cables with it (" + std::to_string(cables()) + ")");
  app->arrangement()->undo();
  ready();
  check(mods().size() == 8 && cables() == 5, "undo brings them back");
  click(empty, 1);  // the right button on empty space
  settle(0.1);
  check(find("add LFO") != nullptr, "a right-click opens the list of modules");
  app->ui().closeLayersAbove(nullptr);

  // look around
  const auto look = V->look();
  button(V, "Zoom in");
  check(V->look().z > look.z, "zoom in");
  drag(empty, {empty.x() - 60, empty.y()});
  check(V->look().x > look.x, "a drag on empty space moves the view");
  const float x1 = V->look().x;
  app->scroll({empty.x(), empty.y(), 0, -30, true});
  app->scroll({empty.x(), empty.y(), -30, 0, true});
  check(V->look().x > x1, "scrolling moves it");
  button(V, "?");
  png("grid-help.png");
  check(find("grid help") != nullptr, "the help card");
  app->ui().closeLayersAbove(nullptr);
  button(V, "Fit");
  const auto mine = V->look();

  // the big editor
  button(V, "Editor");
  settle(0.3);
  auto* B = D->gridWindow();
  check(B != nullptr, "Editor opens the big window");
  if (B) {
    png("grid-editor.png");
    check(B->link().on, "two lines lead from the window to the device");
    V = B->view();
    const double lv = num("out", "lvl");
    const SkPoint q = ctl("out", "lvl");
    drag(q, {q.x(), q.y() - 60});
    settle(0.7);
    check(num("out", "lvl") > lv, "a knob in the window");
    check(inDevice()->patch().mods[5].num(*dev::grid::kind("out")->knob("lvl")) == num("out", "lvl"), "the device shows it too");
    const float z = V->look().z;
    const SkRect r = V->winRect();
    app->scroll({r.centerX(), r.centerY(), 0, 20, true, Phase::None, false, kPrimary});
    check(V->look().z > z, "the zoom key and the wheel zoom");
    const float zp = V->look().z;
    app->pinch({r.centerX(), r.centerY(), 0.8f});
    check(V->look().z < zp, "fingers together zoom out, as on a touch screen");
    app->pinch({r.centerX(), r.centerY(), 1.25f});
    check(std::fabs(V->look().z - zp) < 0.01f, "fingers apart zoom in");
    settle(0.1);
    png("grid-editor-zoomed.png");
    clickOn("+ Module");
    clickOn("add Drive");
    ready();
    check(mods().size() == 9, "+ Module in the window");
    // moved: nothing of it stays behind
    const SkRect wr = B->winRect();
    drag({wr.left() + 200, wr.bottom() - 3}, {wr.left() + 260, wr.bottom() + 17});
    settle(0.1);
    std::vector<uint32_t> a(W * H), b(W * H);
    const auto info = SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB());
    surf->readPixels(info, a.data(), W * 4, 0, 0);
    app->ui().invalidateAll();
    settle(0.1);
    surf->readPixels(info, b.data(), W * 4, 0, 0);
    size_t off = 0;
    // (the glass panels are kept as finished pictures: blending one again may round a colour one step differently)
    auto apart = [](uint32_t p, uint32_t q) { for (int k = 0; k < 32; k += 8) if (std::abs((int)(p >> k & 255) - (int)(q >> k & 255)) > 2) return true; return false; };
    for (size_t i = 0; i < a.size(); ++i) off += apart(a[i], b[i]);
    check(B->winRect() != wr && off < 200, "the moved window leaves nothing behind (" + std::to_string(off) + " points)");
    // another track in the dock: the window goes on with its own
    app->arrangement()->selectTrack(1);
    ready();
    check(D->gridWindow() == B && !inDevice(), "the window stays while another track shows");
    const double l2 = num("out", "lvl");
    const SkPoint q2 = ctl("out", "lvl");
    drag(q2, {q2.x(), q2.y() + 40});
    ready();
    check(num("out", "lvl") < l2 && S->value().get("tracks").at(1).get("inst").get("preset").str() == "saw" && !S->value().get("tracks").at(1).get("inst").find("g"), "an edit goes to its own track");
    click(ctl("osc", "wave", "sine"));
    ready();
    check(mods().at(0).get("p").get("wave").str() == "sine" && D->track() == 1, "also a word");
    app->arrangement()->selectTrack(0);
    ready();
    V = inDevice();
    check(V != nullptr, "the patch shows again");
    button(V, "Editor");
    settle(0.3);
    check(!D->gridWindow(), "Editor again closes the window");
    check(std::fabs(V->look().z - mine.z) < 1e-4, "the device shows what it showed before");
    // its instrument is taken away
    button(V, "Editor");
    settle(0.2);
    check(D->gridWindow() != nullptr, "open again");
  }

  // ---- own devices: a Grid FX on the other track, its patch, its front
  {
    app->arrangement()->selectTrack(1);
    ready();
    check(app->frame().cmds.run("fx.grfx.add"), "Add Grid FX");
    ready();
    auto fx = [&] { return S->value().get("tracks").at(1).get("fx").at(0); };
    check(fx().get("type").str() == "grfx" && fx().get("p").get("g").get("mods").size() >= 4, "the track has a Grid FX with its first patch");
    const std::string id(fx().get("id").str());
    auto* panel = D->chain()->panel(id);
    check(panel && panel->grid(), "the effect shows in the device dock");
    png("own-effect-device.png");
    D->gridEditor(id);
    ready();
    check(D->gridWindow() != nullptr, "the big editor opens for the effect");
    check(!D->gridWindow()->steps()->hidden() && D->gridWindow()->view()->hidden(), "an own effect starts as steps");
    png("own-effect-steps.png");
    {  // a step more and away again, by hand
      dev::StepsView* T = D->gridWindow()->steps();
      std::vector<ui::View*> plus;
      std::function<void(ui::View*)> all = [&](ui::View* v) { if (v->describe() == "+" && !v->children().empty()) plus.push_back(v); for (auto& k : v->children()) all(k.get()); };
      all(T);
      check(plus.size() == 2, "a + before each step that takes sound");
      if (!plus.empty()) {
        const SkRect r = plus.back()->winRect();
        click({r.centerX(), r.centerY()});
        settle(0.2);
        png("own-effect-steps-add.png");
        app->ui().closeLayersAbove(D->gridWindow());
      }
    }
    {  // the Share window: its picture, ten seconds, the level, the file
      const Value was = fx().get("p").get("g");
      for (auto [name, mods] : {std::pair{"loud", 1}, {"quiet", 0}}) {  // what is rendered is what is measured
        std::shared_ptr<dev::DeviceSound> d;
        dev::grid::Patch q = dev::grid::Patch::read(was);
        if (mods) for (size_t i = 0; i < q.mods.size(); ++i) if (q.mods[i].type == "filt") { dev::grid::grant(q, "dirty"); break; }
        rest::renderDevice(*app, q.write(), dev::grid::Make::Effect, [&](std::shared_ptr<dev::DeviceSound> s) { d = s; });
        for (int i = 0; i < 200 && !d; ++i) settle(0.05);
        check(d && d->why.empty(), std::string("ten seconds are rendered: ") + (d ? d->why : "no answer"));
        if (d) { std::printf("  %s: %.1f LUFS, %.1f dBTP, %zu bytes\n", name, d->lufs, d->peak, d->flac.size()); check(std::fabs(d->L.size() / d->sr - 10) < .05 && d->lufs > -50 && d->flac.size() > 10000, "they are ten seconds and sound"); }
      }
      dev::grid::Patch q = dev::grid::Patch::read(was);
      q.front = fm::objWith(fm::objWith(q.front, fm::key("pic"), Value::str("dunes")), fm::key("scr"), Value::str("wave"));
      D->chain()->panel(id)->editGrid(q.write(), "gpos");
      ready();
      D->gridWindow()->refresh();
      settle(0.2);
      png("front-picture.png");
      clickOn("Device\xE2\x80\xA6");
      settle(0.1);
      png("front-menu.png");
      clickOn("Share Device\xE2\x80\xA6");
      settle(0.3);
      check(find("share window") != nullptr, "Share Device opens its window");
      for (int i = 0; i < 100 && find("Rendering 10 seconds\xE2\x80\xA6"); ++i) settle(0.05);
      settle(0.1);
      png("share.png");
      if (ui::View* w = find("share window")) { KeyEvent e; e.key = Key::Escape; w->key(e); }
      settle(0.1);
      check(!find("share window"), "Esc closes it");
      D->chain()->panel(id)->editGrid(was, "g");
      ready();
      D->gridWindow()->refresh();
      settle(0.1);
    }
    {  // the first steps and a wish, by hand
      dev::HelpBar* H = D->gridWindow()->help();
      check(H->guiding(), "the axolotl shows the first steps");
      const Value was = fx().get("p").get("g");
      clickOn("Wider");
      settle(0.2);
      check(fx().get("p").get("g").get("mods").size() == was.get("mods").size() + 1 && H->says() == "Widen added", "Wider adds a module: " + H->says());
      png("wish-wider.png");
      clickOn("Wider");
      settle(0.1);
      png("wish-again.png");
      check(app->frame().prefs.text("grid.firstSteps").find('m') != std::string::npos, "a new module ticks its step off");
      H->guide(false);
      settle(0.1);
      check(!H->guiding(), "the steps can go");
      png("wish-no-steps.png");
      app->arrangement()->undo();
      app->arrangement()->undo();
      ready();
      check(fm::json::toText(fx().get("p").get("g").get("mods")) == fm::json::toText(was.get("mods")), "undo takes the wish back");
    }
    D->gridWindow()->showSteps(false);
    ready();
    check(D->gridWindow()->steps()->hidden() && !D->gridWindow()->view()->hidden() && fx().get("p").get("g").get("look").str() == "cables", "the switch shows the cables, and the song keeps it");
    png("own-effect-editor.png");
    dev::GridView* W = D->gridWindow()->view();
    auto at = [&](SkPoint world) { const SkPoint q = W->toView(world); const SkRect r = W->winRect(); return SkPoint{r.left() + q.x(), r.top() + q.y()}; };
    auto knobAt = [&](const char* type, const char* k) {
      for (auto& m : W->patch().mods)
        if (m.type == type)
          for (auto& c : dev::grid::layout(m, *dev::grid::kind(m.type)).ctls) if (c.k->p.k == k) return at({c.x, c.y});
      check(false, std::string("no knob ") + k);
      return SkPoint{0, 0};
    };
    auto p = [&](const char* type, const char* k) {
      const Value M = fx().get("p").get("g").get("mods");
      for (size_t i = 0; i < M.size(); ++i) if (M.at(i).get("type").str() == type) return M.at(i).get("p").get(k).num();
      return -1.0;
    };
    const auto front = [&] { return (int)fx().get("p").get("g").get("front").get("items").size(); };
    const int had = front();
    const double cut = p("filt", "cut");
    const SkPoint a = knobAt("filt", "cut");
    drag(a, {a.x(), a.y() - 40});
    ready();
    check(p("filt", "cut") > cut, "a knob in the effect's patch turns (" + std::to_string(p("filt", "cut")) + ")");
    // drag a dial up out of the patch: onto the front, its value as it was
    const double fb = p("lfo", "rate"), vol = p("out", "lvl");
    const SkPoint b = knobAt("out", "lvl");
    const SkRect fr = under(D->gridWindow(), "device front")->winRect();
    drag(b, {b.x(), fr.bottom() + 20});
    ready();
    check(front() == had, "a dial let go above the patch but beside the front is only turned");
    app->arrangement()->undo();
    ready();
    drag(b, {b.x(), fr.centerY()});
    ready();
    check(front() == had + 1 && std::fabs(p("out", "lvl") - vol) < 1e-6, "a dial dragged up goes onto the front and keeps its value");
    check(std::fabs(p("lfo", "rate") - fb) < 1e-9, "nothing else moved");
    png("own-effect-front.png");
    D->gridEditor(id);
    ready();
    check(!D->gridWindow(), "the editor closes again");
    png("own-effect-device-front.png");
    // the same as a note effect
    check(app->frame().cmds.run("fx.grnt.add"), "Add Grid Notes");
    ready();
    const Value F = S->value().get("tracks").at(1).get("fx");
    std::string note;
    for (size_t i = 0; i < F.size(); ++i) if (F.at(i).get("type").str() == "grnt") note = std::string(F.at(i).get("id").str());
    check(!note.empty() && D->chain()->panel(note) && D->chain()->panel(note)->grid(), "the note effect shows in the device dock");
    png("own-notes-device.png");
    D->gridEditor(note);
    ready();
    check(D->gridWindow() && !D->gridWindow()->steps()->hidden(), "and opens as steps");
    png("own-notes-steps.png");
    if (D->gridWindow()) {
      D->gridWindow()->showSteps(false);
      ready();
      png("own-notes-cables.png");
      clickOn("+ Module");
      check(find("add Chance") && find("add Formula") && !find("add Filter") && !find("add Reverb"), "only what works on notes is offered");
      png("own-notes-add.png");
      app->ui().closeLayersAbove(nullptr);
    }
    D->gridEditor(note);
    for (const auto& pr : cat.fx("grnt")->presets) {
      dev::DeviceState st = dev::DeviceState::fresh(*cat.fx("grnt"), "n");
      st.apply(*cat.fx("grnt"), pr);
      const auto q = dev::grid::Patch::read(st.nest["g"]);
      const auto bad = dev::deviceProblems(st.nest["g"], dev::grid::Make::Notes);
      check(pr.id == "empty" || bad.empty(), pr.name + ": passes the check" + (bad.empty() ? std::string() : " (" + bad[0] + ")"));
      check(q.frontItems().size() == st.nest["g"].get("front").get("items").size(), pr.name + ": every front dial has its knob");
      for (auto& cb : q.cables) check(dev::grid::plugs(*dev::grid::kind(q.mods[q.find(cb.a)].type), cb.ao, *dev::grid::kind(q.mods[q.find(cb.b)].type), cb.bi), pr.name + ": every cable fits");
      for (auto& m : q.mods) check(dev::grid::kind(m.type)->fits(dev::grid::Make::Notes), pr.name + ": every module works on notes");
    }
    const Value none = parse("{\"mods\":[],\"cables\":[],\"v\":3}");
    check(dev::deviceProblems(dev::deviceFix(none, dev::grid::Make::Notes), dev::grid::Make::Notes).size() <= 1, "the check mends an empty note effect");
    std::string why;
    check(dev::deviceFrom(dev::deviceText(none, dev::grid::Make::Notes), dev::grid::Make::Effect, &why).isNull() && why.find("Grid Notes") != std::string::npos, "a note effect's file says where it belongs");
    app->arrangement()->selectTrack(0);
    ready();
  }

  // ---- a sound of the user's own: chosen by hand, heard, kept in the device file
  {
    std::vector<float> x(48000);
    for (int i = 0; i < 48000; ++i) x[(size_t)i] = .5f * (float)std::sin(i * 6.283185307 * 440 / 48000);
    host.pick = out + "/tone.wav";
    check(song::writeSound(host.pick, x, x, 48000), "the test sound");
    const Value before = g();
    dev::grid::Patch q;
    const std::string sm = q.mods[(size_t)q.add("samp", 0, 1)].id, ou = q.mods[(size_t)q.add("out", 8, 1)].id;
    q.plug(sm, 0, ou, 0);
    check(dev::deviceProblems(q.write(), dev::grid::Make::Instrument)[0] == "Sample has no sound", "the check says that a Sample has none");
    D->chain()->panel("inst")->editGrid(q.write(), "g");
    ready();
    V = inDevice();
    if (V) V->fit();
    settle(0.2);
    click(ctl("samp", "buf"));
    settle(0.1);
    png("sample-menu.png");
    clickOn("Load a File\xE2\x80\xA6");
    ready();
    const std::string id(mods().at(0).get("p").get("buf").str());
    check(!id.empty() && S->audio.count(id), "the file is in the song and in the module");
    check(S->sceneJson(48000, S->audioDir()).find("\"file\"") != std::string::npos, "the engine is told where it is");
    png("sample-device.png");
    D->gridEditor("inst");
    ready();
    png("sample-editor.png");
    D->gridWindow()->showSteps(true);
    ready();
    png("sample-steps.png");
    D->gridEditor("inst");
    ready();
    E.note("t1", true, 60, 0.9f);
    check(level() > .02f, "and heard when a note plays");
    E.note("t1", false, 60, 0);
    const std::string file = dev::deviceText(g(), dev::grid::Make::Instrument, D->soundOut);
    std::string why;
    const Value back = dev::deviceFrom(file, dev::grid::Make::Instrument, &why, D->soundIn);
    const std::string id2(back.get("mods").at(0).get("p").get("buf").str());
    check(!id2.empty() && id2 != id && S->audio.count(id2) && S->audio[id2].len == 48000, "the device file brings the sound along (" + std::to_string(file.size()) + " bytes)");
    const size_t had = S->audio.size();
    dev::deviceFrom(file, dev::grid::Make::Instrument, &why, D->soundIn);
    check(S->audio.size() == had, "opened twice, the sound is there once");
    check(dev::deviceFrom(dev::deviceText(g(), dev::grid::Make::Instrument), dev::grid::Make::Instrument, &why, D->soundIn).get("mods").at(0).get("p").get("buf").str().empty(), "a file without its sound asks for one");
    for (int i = 0; i < 3; ++i) { app->arrangement()->undo(); ready(); }  // Cables, Steps, the file
    check(mods().at(0).get("p").get("buf").str().empty(), "undo takes it out of the module");
    D->chain()->panel("inst")->editGrid(before, "g");
    ready();
    host.pick.clear();
    V = inDevice();
  }

  // ---- a whole device behind the voices: Echo Tape in an instrument, its card, its dials
  {
    const Value before = g();
    dev::grid::Patch q;
    const std::string o1 = q.mods[(size_t)q.add("osc", 0, 1)].id, tp = q.mods[(size_t)q.add("fx:etape", 6, 1)].id, ou = q.mods[(size_t)q.add("out", 13, 1)].id;
    q.plug(o1, 0, tp, 0);
    q.plug(tp, 0, ou, 0);
    D->chain()->panel("inst")->editGrid(q.write(), "g");
    ready();
    V = inDevice();
    if (V) V->fit();
    E.note("t1", true, 60, 0.9f);
    check(level() > .01f, "an instrument with Echo Tape in it is heard");
    E.note("t1", false, 60, 0);
    settle(0.3);
    png("device-inside.png");
    const SkRect box = L("fx:etape").box;
    click(win({box.centerX(), box.top() + 8}), 1);
    settle(0.1);
    png("device-inside-menu.png");
    clickOn("All Dials\xE2\x80\xA6");
    settle(0.2);
    check(find("all dials") != nullptr, "all its dials open in a card");
    png("device-inside-dials.png");
    app->ui().closeLayersAbove(nullptr);
    D->gridEditor("inst");
    ready();
    D->gridWindow()->showSteps(true);
    ready();
    png("device-inside-steps.png");
    D->gridWindow()->showSteps(false);
    ready();
    clickOn("+ Module");
    settle(0.1);
    png("device-inside-add.png");
    app->ui().closeLayersAbove(nullptr);
    D->gridEditor("inst");
    D->chain()->panel("inst")->editGrid(before, "g");
    ready();
    V = inDevice();
  }

  // every preset: drawn, all modules and cables known
  auto* P = D->chain()->panel("inst");
  int bad = 0;
  for (int i = 0; i < (int)P->def().presets.size(); ++i) {
    P->applyPreset(i);
    settle(0.03);
    V = inDevice();
    const auto& p = V->patch();
    for (auto& m : p.mods) if (!dev::grid::kind(m.type)) ++bad;
    for (auto& cb : p.cables) {
      const int a = p.find(cb.a), b = p.find(cb.b);
      if (a < 0 || b < 0 || cb.ao >= (int)dev::grid::kind(p.mods[a].type)->outs.size() || cb.bi >= (int)dev::grid::kind(p.mods[b].type)->ins.size()) ++bad;
    }
    for (size_t a = 0; a < p.mods.size(); ++a)
      for (size_t b = 0; b < a; ++b)
        if (SkRect::Intersects(dev::grid::layout(p.mods[a], *dev::grid::kind(p.mods[a].type)).box, dev::grid::layout(p.mods[b], *dev::grid::kind(p.mods[b].type)).box)) ++bad;
  }
  check(P->def().presets.size() > 60 && bad == 0, "every preset's patch is whole (" + std::to_string(bad) + " wrong)");
  ready();
  png("grid-preset.png");
  if (D->gridWindow()) {
    app->arrangement()->selectTrack(0);
    D->write(0, "inst", dev::newInst(*cat.inst("saw")), true);
    D->setTracks(S->value().get("tracks"));
    ready();
    check(!D->gridWindow(), "the window closes when its Grid is gone");
  }
  // ---- the Device Workshop: every kind from one window, note steps inside an instrument, files of any kind, My Devices
  {
    namespace gr = dev::grid;
    auto* A = app->arrangement();
    auto tracks = [&] { return S->value().get("tracks"); };
    auto lastFx = [&](size_t t) { const Value F = tracks().at(t).get("fx"); return F.size() ? F.at(F.size() - 1) : Value(); };
    auto shut = [&] { if (D->gridWindow()) D->gridWindow()->close(); ready(); };
    auto open = [&] { check(app->frame().cmds.run("device.workshop"), "the Device Workshop is a command"); ready(); };
    auto gone = [&] { if (auto* w = rest::findSheet("workshop")) w->close(); ready(); };
    shut();
    A->selectTrack(0);
    open();
    png("workshop-instrument.png");
    const size_t had = tracks().size();
    clickOn("Notes, sound, effect");
    ready();
    check(tracks().size() == had + 1 && A->selTrack == 1, "an instrument comes on a new track after the selected one");
    const Value g1 = tracks().at(1).get("inst").get("g");
    check(g1.get("mods").size() == 9, "with its whole patch");
    check(D->chain()->panel("inst")->presetIndex() < 0, "and not under a preset's name that is not its own");
    check(D->gridWindow() && !D->gridWindow()->steps()->hidden(), "and its editor opens as steps");
    gone();
    png("workshop-all-in-one.png");
    check(find("step Chord") && find("step Supersaw") && find("step Delay"), "note steps, sound and effect stand in one device");
    check(dev::deviceProblems(g1, gr::Make::Instrument).size() == 1, "only its name is missing");
    check(S->sceneJson(48000, S->audioDir()).find("\"@notes\"") != std::string::npos, "the engine gets its note steps");
    // a dial of a note step: live, and in the song
    const uint64_t sent = D->paramsSent;
    if (auto* fr = under(D->gridWindow(), "device front")) {
      ui::View* q = under(fr, "dial");
      check(q != nullptr, "the front has the note step's dial");
      if (q) { const SkRect b = q->winRect(); drag({b.centerX(), b.top() + 20}, {b.centerX(), b.top() - 15}); }
    }
    check(D->paramsSent > sent, "a note step's dial goes to the engine live");
    ready();
    check(tracks().at(1).get("inst").get("g").get("mods").at(1).get("p").get("a").num() > 4, "and into the song");
    shut();
    A->undo();
    A->undo();
    ready();
    check(tracks().size() == had, "undo takes the device away again");

    // what the note steps do to the sound: an octave up is twice the frequency; cut off, the notes go straight through
    auto pitch = [&](const Value& g) {
      std::shared_ptr<dev::DeviceSound> got;
      rest::renderDevice(*app, g, gr::Make::Instrument, [&](std::shared_ptr<dev::DeviceSound> d) { got = std::move(d); });
      for (int i = 0; i < 3000 && !got; ++i) settle(0.02);
      if (!got || !got->why.empty() || got->L.size() < 48000) { check(false, "rendered: " + (got ? got->why : std::string("no answer"))); return 0; }
      int n = 0;
      for (size_t i = 1; i < got->L.size(); ++i) n += got->L[i - 1] < 0 && got->L[i] >= 0;
      return n;
    };
    gr::Patch q;
    auto add = [&](const char* t, double x) { return q.mods[(size_t)q.add(t, x, 4)].id; };
    const std::string osc = add("osc", 0), env = add("adsr", 0), amp = add("vca", 8), o = add("out", 12);
    q.set(q.find(osc), "wave", Value::str("sine"));
    q.plug(osc, 0, amp, 0);
    q.plug(env, 0, amp, 1);
    q.plug(amp, 0, o, 0);
    const int plain = pitch(q.write());
    const std::string tr = gr::noteStep(q, "ntrans");
    check(!tr.empty() && gr::readSteps(q).notes.size() == 3 && gr::readSteps(q).steps.size() == 3 && gr::readSteps(q).loose == 0, "a first note step comes wired, in a row of its own");
    q.set(q.find(tr), "semi", Value::num(12));
    const int up = pitch(q.write());
    const std::string ch = gr::noteStep(q, "nlevel");
    check(!ch.empty() && gr::readSteps(q).notes.size() == 4 && gr::stepSwap(q, tr, ch), "a second one goes behind it, and they change places");
    gr::Patch off = q;
    std::erase_if(off.cables, [&](const gr::Cable& c) { return off.find(c.b) >= 0 && off.mods[(size_t)off.find(c.b)].type == "nout"; });
    const int cut = pitch(off.write());
    std::printf("  upward crossings: plain %d, an octave up %d, cut off %d\n", plain, up, cut);
    check(plain > 500 && std::fabs(up / (double)std::max(1, plain) - 2) < .05, "a Transpose inside an instrument plays an octave up");
    check(std::abs(cut - plain) <= plain / 100, "note steps that lead nowhere leave the notes alone");

    // the other two kinds, onto the selected track
    A->selectTrack(0);
    ready();
    open();
    clickOn("Sound Effect");
    png("workshop-effect.png");
    clickOn("Empty");
    ready();
    check(lastFx(0).get("type").str() == "grfx" && D->gridWindow(), "a sound effect goes onto the selected track, its editor opens");
    shut();
    open();
    clickOn("Note Effect");
    png("workshop-notes.png");
    clickOn("Stutter");
    ready();
    check(lastFx(0).get("type").str() == "grnt" && D->gridWindow(), "a note effect too");
    // kept, and back again from the list
    dev::deviceMaker().keep("My Stutter: 1", dev::deviceText(lastFx(0).get("p").get("g"), gr::Make::Notes));
    shut();
    check(fs::exists(out + "/state/devices/My Stutter- 1.421d"), "Keep in My Devices writes a device file, under a name every system takes");
    const size_t n0 = tracks().at(0).get("fx").size();
    png("workshop-kept.png");
    clickOn("Add");
    ready();
    check(tracks().at(0).get("fx").size() == n0 + 1 && lastFx(0).get("type").str() == "grnt", "Add puts it into the song");
    shut();
    clickOn("Delete\xE2\x80\xA6");
    clickOn("Cancel");
    check(fs::exists(out + "/state/devices/My Stutter- 1.421d"), "Delete asks, and Cancel keeps it");
    clickOn("Delete\xE2\x80\xA6");
    clickOn("Delete");
    ready();
    check(!fs::exists(out + "/state/devices/My Stutter- 1.421d"), "Delete takes the file away");
    gone();

    // a file of any kind, dropped on the app
    const std::string file = out + "/state/dropped.421d";
    std::ofstream(file, std::ios::binary) << dev::deviceText(q.write(), gr::Make::Instrument);
    const size_t t0 = tracks().size();
    app->filesDropped({file}, 700, 300);
    ready();
    check(tracks().size() == t0 + 1 && tracks().at((size_t)A->selTrack).get("inst").get("g").get("mods").size() == q.mods.size(), "an instrument's file opens on a new track");
    shut();
    std::string why = rest::openDeviceText(*app, "{\"mods\":1}");
    check(!why.empty() && tracks().size() == t0 + 1, "another file is turned down: " + why);
  }
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
