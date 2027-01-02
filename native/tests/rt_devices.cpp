// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Every effect and every instrument of the app, with its presets and all its dials moved, inside AL_RT_SCOPE: what waits is
// reported (tools/native-lab/rt_check.py runs it; it says nothing in a build without -DAL_RTSAN=ON).
//   rt_devices <catalog.json> <inst_presets.json> [one type, or - for all] [sums | check]
// sums: nothing is made beside the sound, and each type says how loud it was, to compare two versions of the program.
// check: settings handed over (Params::Give) sound as settings copied do, and a drum that makes its hits beside the sound plays the right key
#include "../common/rt_check.h"
#include "../engine/core/device.h"
#include "../engine/core/graph.h"
#include "../engine/core/json_value.h"
#include "../instruments/instrument.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>

namespace al { void registerCoreDevices(); }
using namespace al;

static const double SR = 48000;
static JValue readFile(const char* path) {
    std::ifstream f(path, std::ios::binary); std::stringstream s; s << f.rdbuf();
    JValue v; std::string e; if (!f || !parseJson(s.str(), v, e)) { std::fprintf(stderr, "cannot read %s %s\n", path, e.c_str()); std::exit(2); }
    return v;
}
static JValue number(double n) { JValue v; v.t = JValue::Number; v.n = n; return v; }
static void put(JValue& o, const std::string& k, const JValue& v) { o.t = JValue::Object; for (auto& kv : o.o) if (kv.first == k) { kv.second = v; return; } o.o.push_back({k, v}); }

struct Bed { std::vector<float> in; Bed() : in(9600) { uint32_t s = 1; for (size_t i = 0; i < in.size(); i++) { s = s * 1664525u + 1013904223u; in[i] = (i / 1200 % 2 ? .02f : .4f) * ((float)(s >> 8) / 8388608.f - 1) ; } } };
static Bed bed;
static bool sums = false, give = true, quiet = false; static std::vector<std::pair<std::string, double>> heard; static double loud = 0, shape = 0;
static void count(const float* l, const float* r) { if (sums) for (int i = 0; i < 128; i++) { loud += (double)l[i] * l[i] + (double)r[i] * r[i]; shape = shape * .999 + l[i] - .5 * r[i]; } }
static void say(const std::string& t) { if (sums) heard.push_back({t, loud + shape}); if (sums && !quiet) std::printf("%s %.6g %.5g\n", t.c_str(), loud, shape); loud = shape = 0; }

static void effect(const std::string& type, const JValue& card, const JValue* preset) {
    RenderContext c; c.sampleRate = SR; c.quantum = 128; c.bpm = 120; c.taps = !sums;
    JValue p; p.t = JValue::Object;
    if (preset) { for (auto& kv : (*preset)["v"].o) put(p, kv.first, kv.second); for (auto& kv : preset->o) if (kv.first != "v" && kv.first != "id" && kv.first != "name") put(p, kv.first, kv.second); }
    auto proc = deviceRegistry().at(type)(c); proc->init(p); proc->ready();
    WorkletShell sh(std::move(proc), c, Chain::jumps(type.c_str())); float l[128], r[128]; long at = 0;
    auto play = [&](int blocks) { for (int i = 0; i < blocks; i++, at += 128) { c.currentFrame = (double)at; const float* x = &bed.in[(size_t)(at % 9600)]; { AL_RT_SCOPE; sh.process(x, x, l, r, 128); } count(l, r); } };
    play(preset ? 40 : 190);
    for (const JValue& d : card["p"].a) for (const double v : {d["s"].a[1].n, d["s"].a[0].n, d["s"].a[2].n}) {
        JValue m; put(m, d["k"].s, number(v));
        sh.proc().bring(m); { Params::Give g(give); AL_RT_SCOPE; sh.set(m); }
        play(preset ? 1 : 4);
    }
    if (!preset) for (const JValue& d : card["sel"].a) {   // every choice of every menu, every box on and off
        const auto to = [&](const JValue& v) { JValue m; put(m, d["k"].s, v); sh.proc().bring(m); { Params::Give g(give); AL_RT_SCOPE; sh.set(m); } play(12); };
        if (d["chk"].b) for (const bool on : {true, false}) { JValue v; v.t = JValue::Bool; v.b = on; to(v); }
        for (const JValue& o : d["o"].a) if (!o.a.empty()) to(o.a[0]);
    }
    play(20);
}

static void instrument(const std::string& type, const JValue& json, bool longer, const JValue* card) {
    auto I = al::inst::instrumentRegistry().at(type)();
    I->prepare(SR); I->setTempo(120); I->setJson(json); I->keyNotes(json); I->places(); I->setLive(!sums);
    float l[128], r[128];
    auto play = [&](int blocks) { for (int i = 0; i < blocks; i++) { { AL_RT_SCOPE; I->process(l, r, 128); } count(l, r); } };
    auto on = [&](int n) { AL_RT_SCOPE; I->noteOn(5, n, .8, 9000); };
    auto off = [&](int n) { AL_RT_SCOPE; I->noteOff(9, n); };
    for (int n : {36, 38, 48, 55, 60, 64}) { on(n); play(longer ? 12 : 6); }
    for (const auto& q : I->params()) for (const double v : {q.max, q.min, q.def}) { { AL_RT_SCOPE; I->set(q.key, v); } if (longer) play(1); }
    if (card) for (const JValue& d : (*card)["sel"].a) for (const JValue& o : d["o"].a) if (!o.a.empty() && o.a[0].t == JValue::String) {
        const std::string k = d["k"].s, v = o.a[0].s; if (!I->liveText(k, v)) continue;   // the others come with new settings, not on the sound thread
        { AL_RT_SCOPE; I->setText(k, v); } on(50); play(4); off(50);
    }
    for (int n = 40; n < 64; n++) on(n);   // more than most have voices
    play(20); for (int n = 36; n < 65; n++) off(n); play(longer ? 120 : 30);
}

// devices inside a Rack and a Serpent, changed while they play: a number, a menu, a mute, a macro's list. say: on the way to the sound thread
static std::string inText() {
    static const char* const kMsg[] = {
        R"({"out":0,"ch":[{"id":"a","g":0,"fx":[{"id":"q","type":"sat","p":{"d1":35,"route":"bands"}},{"id":"w","type":"vdelay","p":{"fb":30}}]},{"id":"b","g":-3,"fx":[{"id":"e","type":"drive","p":{"drive":20}}]}],"mm":[{"d":"e","k":"drive","m":1,"s":[0,100],"lo":0,"hi":0.5}],"m1":10})",
        R"({"ch":[{"id":"a","g":0,"fx":[{"id":"q","type":"sat","p":{"d1":60,"route":"row"}},{"id":"w","type":"vdelay","p":{"fb":30,"psc":"minor pentatonic"}}]},{"id":"b","g":-3,"fx":[{"id":"e","type":"drive","p":{"drive":20,"amp":"clean"}}]}]})",
        R"({"ch":[{"id":"a","g":-6,"m":true,"fx":[{"id":"q","type":"sat","p":{"d1":10,"route":"side"}},{"id":"w","type":"vdelay","p":{"fb":50}}]},{"id":"b","g":2,"fx":[{"id":"e","type":"drive","p":{"drive":70}}]}]})",
        R"({"m1":80})",
        R"({"ch":[{"id":"a","g":-6,"fx":[{"id":"q","type":"sat","p":{"d1":10,"route":"ms"}},{"id":"w","type":"vdelay","p":{"fb":5}}]},{"id":"b","g":2,"fx":[{"id":"e","type":"drive","p":{"drive":5}}]}]})"};
    std::string o; for (const char* m : kMsg) o += (o.empty() ? "[" : ",") + std::string(m); return o + "]";
}
static double nested(const std::string& type, bool brought, bool twoAtOnce) {
    JValue all; std::string e; if (!parseJson(inText(), all, e)) { std::printf("FAIL %s\n", e.c_str()); std::exit(2); }
    RenderContext c; c.sampleRate = SR; c.quantum = 128; c.bpm = 120; c.taps = false;
    auto proc = deviceRegistry().at(type)(c); proc->init(all.a[0]); proc->ready(); WorkletShell sh(std::move(proc), c, Chain::jumps(type.c_str()));
    float l[128], r[128]; long at = 0; double sum = 0;
    const auto play = [&](int n) { for (int i = 0; i < n; i++, at += 128) { c.currentFrame = (double)at; const float* x = &bed.in[(size_t)(at % 9600)]; { AL_RT_SCOPE; sh.process(x, x, l, r, 128); } for (int k = 0; k < 128; k++) sum += l[k] * l[k] + .5 * r[k] * r[k]; } };
    play(100);
    for (int turn = 0; turn < 3; turn++) for (size_t i = 1; i < all.a.size(); i++) {
        JValue m = all.a[i], two = all.a[1 + i % (all.a.size() - 1)];
const auto send = [&](JValue& x) { AL_RT_SCOPE; sh.set(x); };
        if (brought) { sh.proc().bring(m); if (twoAtOnce) sh.proc().bring(two); Params::Give g; send(m); if (twoAtOnce) send(two); } else { sh.set(m); }
        play(60);
    }
    return sum;
}

// one hit, 0.2 s of it; live: as while the song plays
static std::vector<float> hit(al::inst::Instrument& I, int note) {
    std::vector<float> o; float l[128], r[128]; I.noteOn(0, note, .8, 9000);
    for (int i = 0; i < 75; i++) { { AL_RT_SCOPE; I.process(l, r, 128); } o.insert(o.end(), l, l + 128); }
    for (int i = 0; i < 800; i++) I.process(l, r, 128);
    return o;
}
static double turns(const std::vector<float>& x) { int n = 0; for (size_t i = 3001; i < x.size(); i++) n += (x[i - 1] < 0) != (x[i] < 0); return n; }   // of the body: how high it is
static double apart(const std::vector<float>& a, const std::vector<float>& b) { double d = 0; for (size_t i = 0; i < a.size(); i++) d = std::max(d, (double)std::fabs(a[i] - b[i])); return d; }
// Cortex on a track, a steady tone into it; a dial that is not heard (Body is at 0) moves in the middle, or nothing does
static std::vector<float> cortexTone(bool turned) {
    RenderContext c; c.sampleRate = SR; c.quantum = 128; c.bpm = 120;
    auto d = deviceRegistry().at("cortex")(c); JValue none; none.t = JValue::Object; d->init(none); d->ready();
    std::vector<float> o; float x[128], l[128], r[128];
    for (int i = 0; i < 400; i++) {
        for (int k = 0; k < 128; k++) x[k] = (float)(.3 * std::sin(2 * M_PI * 220 * (i * 128 + k) / SR));
        if (turned && i == 250) { JValue m; put(m, "bdec", number(3)); d->bring(m); d->set(m); }
        d->winStart = (double)i * 128; d->winOff = 0; d->process(x, x, l, r, 128); o.insert(o.end(), l, l + 128);
    }
    return o;
}
static int check(const JValue& cat, const JValue& ip) {
    int bad = 0; const auto say = [&](const std::string& what, bool ok, double x) { std::printf("%s %s   (%g)\n", ok ? "ok  " : "FAIL", what.c_str(), x); bad += !ok; };
    sums = quiet = true; std::vector<std::pair<std::string, double>> was;
    for (const bool g : {false, true}) {
        give = g; was.swap(heard); heard.clear();
        for (const JValue& card : cat["fx"].a) if (deviceRegistry().count(card["type"].s)) { effect(card["type"].s, card, nullptr); ::say(card["type"].s); }
    }
    for (size_t i = 0; i < heard.size(); i++) if (was[i].second != heard[i].second) say(heard[i].first + ": settings handed over sound as copied ones", false, heard[i].second - was[i].second);
    say("settings handed over sound as copied ones, effects", heard.size() > 90, (double)heard.size());
    for (const char* t : {"ftrack", "serp"}) { const double a = nested(t, false, false), b = nested(t, true, false); say(std::string("devices inside ") + t + ", changed while it plays, sound as they should", a > 0 && a == b, b / a - 1); }
    for (const char* t : {"ztom", "kick"}) {
        JValue p; for (const JValue& e : ip[t]["list"].a) { p = e["p"]; break; }
        if (std::string(t) == "kick") { put(p, "kt", number(1)); put(p, "len", number(.5)); }
        const auto made = [&](bool live) { auto I = al::inst::instrumentRegistry().at(t)(); I->prepare(SR); I->setTempo(120); I->setJson(p); I->places(); I->setLive(live); return I; };
        auto A = made(false), B = made(true); const int k = std::string(t) == "kick" ? 43 : 67;
        const auto want = hit(*A, k), first = hit(*B, k); std::this_thread::sleep_for(std::chrono::milliseconds(400)); hit(*B, k); const auto then = hit(*B, k);
        say(std::string(t) + ": the first hit of a new key has its pitch", std::fabs(turns(first) / turns(want) - 1) < .06 && turns(want) > 10, turns(first) / turns(want));
        say(std::string(t) + ": and the next one is exactly it", apart(want, then) < 1e-3, apart(want, then));
    }
    if (deviceRegistry().count("cortex")) {
        const auto still = cortexTone(false), moved = cortexTone(true); double top = 0; for (size_t i = 24000; i < still.size(); i++) top = std::max(top, (double)std::fabs(still[i]));
        say("cortex: it sounds", top > .01, top); say("cortex: a dial leaves no hole in the sound", apart(still, moved) < 1e-6, apart(still, moved));
    }
    return bad ? 1 : 0;
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    registerCoreDevices();
    const JValue cat = readFile(argv[1]), ip = readFile(argv[2]); const std::string only = argc > 3 && argv[3][0] != '-' ? argv[3] : ""; if (argc > 4 && std::string(argv[4]) == "check") return check(cat, ip);
    sums = argc > 4;
    int fx = 0, in = 0, sounds = 0;
    for (const JValue& card : cat["fx"].a) {
        const std::string t = card["type"].s; if ((!only.empty() && t != only) || !deviceRegistry().count(t)) { if (only.empty()) std::printf("     no sound of its own: %s\n", t.c_str()); continue; }
        std::fprintf(stderr, "== %s\n", t.c_str()); fx++; effect(t, card, nullptr);
        for (const JValue& p : card["presets"].a) { effect(t, card, &p); sounds++; }
        say(t);
    }
    if (only.empty() && !sums) for (const char* t : {"ftrack", "serp"}) { std::fprintf(stderr, "== in %s\n", t); nested(t, true, true); nested(t, true, false); }
    for (auto& kv : al::inst::instrumentRegistry()) {
        if (!only.empty() && kv.first != only) continue;
        std::fprintf(stderr, "== %s\n", kv.first.c_str()); in++; JValue none; none.t = JValue::Object; const JValue* card = nullptr; for (const JValue& c : cat["inst"].a) if (c["type"].s == kv.first) card = &c;
        instrument(kv.first, none, true, card);
        for (const JValue& p : ip[kv.first.c_str()]["list"].a) { instrument(kv.first, p["p"], false, nullptr); sounds++; }
        say(kv.first);
    }
    std::printf("%d effects, %d instruments, %d presets played\n", fx, in, sounds);
    return fx + in ? 0 : 1;
}
