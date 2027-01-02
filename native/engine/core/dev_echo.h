// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The Echo ('ech'), 28 Dec 2026, Ilja's pick EV1 CH1 TH3 RO1 CD1 GR1 PU1 PG1 LA1 EC1: an echo that knows the song.
//
// It plays Echo Tape (dev_echotape.h) as its sound and adds what a single machine cannot do:
//   throws      only chosen notes echo; the scene says when the way into the echo is open (model/scene.h echoLine)
//   room        the echoes go down while the dry sound is there and come up in its gaps
//   chords      echoes of notes that are not in the next chord step back when it comes, the others ring on
//   lamps       how much the echoes muddy the lows, cover the dry sound and lose in mono (drRead)
//
// Settings: beat (the time, in beats of the song: it follows the tempo), rep 0..100 %, lev -30..6 dB, room 0..100 %, mach (its sixteen machines), str 0..100 % (wobble), drive 0..100 % (without it: str)
// (warmth and wobble together), lowc, highc (Hz), dark 0..100 % (what each repeat loses on top), side 'Middle' | 'Bounce' | 'Wide',
// width 0..100 %, swing, lean -100..100 %, feed 'all' | 'ends' | 'own', hold 0/1 (Throw is held: the way in is open), minds 0/1 (chords)
//   ev (from the scene): [beat, bits, beat, bits, ...]: bit 0 the way in is open, bit 1 the notes there are not in the next chord,
//   bits 2 and 3 the chord's number, so that every change of it is seen
//
// Three machines side by side: `k = 0` takes the notes that may ring on, 1 and 2 take turns with those that may not. At a chord
// change the one that was filling steps back, the other one is emptied and fills next. One that is silent costs nothing.
#pragma once
#include <memory>
#include <vector>
#include "device.h"
#include "dev_echotape.h"

namespace al {
namespace ech {

struct Echo : Processor {
    static constexpr int kBlock = 128, kSteps = 8192;
    struct Glide {   // a gain on its way, in a straight line
        double v = 0, to = 0, by = 0;
        void go(double t, double frames) { if (t == to) return; to = t; by = std::fabs(t - v) / std::max(1.0, frames); }
        void snap(double t) { v = to = t; }
        double tick() { if (v != to) { v = v < to ? std::min(to, v + by) : std::max(to, v - by); } return v; }
    };
    struct Unit { std::unique_ptr<et::EchoTape> dev; Glide out; double quiet = 1e18; bool used = false; std::vector<float> in[2], wet[2]; };
    RenderContext& c; const double sr; Unit u[3]; int cur = 1;   // cur: which of 1 and 2 fills
    std::vector<double> at; std::vector<uint8_t> bits; int n = 0; std::vector<float> down;
    Glide gate, away, lev; double env = 0, top = 1e-3, emptyIn = -1; int chord = -1; bool first = true, dirty = true;
    const double aUp, aDn, aTop, aLow, aSum;

    explicit Echo(RenderContext& cx) : c(cx), sr(cx.sampleRate), at((size_t)kSteps), bits((size_t)kSteps), down((size_t)kBlock),
        aUp(1 - std::exp(-1 / (.004 * sr))), aDn(1 - std::exp(-1 / (.11 * sr))), aTop(std::exp(-1 / (6 * sr))), aLow(1 - std::exp(-dsp::kTau * 200 / sr)), aSum(1 - std::exp(-1 / (3 * sr))) {
        static const char* const T[][2] = {{"mode", "One"}, {"mach", "Reel"}, {"sync", "free"}, {"note", "1/8"}, {"noteR", "1/8"}, {"leanw", "row"}};
        static const struct { const char* k; double v; } N[] = {{"time", 300}, {"timeR", 300}, {"rep", 50}, {"blend", 100}, {"warm", 30}, {"drag", 20}, {"lowc", 180}, {"highc", 5200}, {"fade", 20}, {"eh", 0},
            {"swing", 0}, {"lean", 0}, {"spread", 80}, {"offset", 0}, {"duck", 0}, {"cfh", 3500}};
        JValue o; o.t = JValue::Object;
        for (auto& t : T) { JValue v; v.t = JValue::String; v.s = t[1]; o.o.emplace_back(t[0], v); }
        for (auto& t : N) { JValue v; v.t = JValue::Number; v.n = t.v; o.o.emplace_back(t.k, v); }
        for (Unit& q : u) { q.dev.reset(new et::EchoTape(cx)); q.dev->init(o); for (int k = 0; k < 2; k++) { q.in[k].assign((size_t)kBlock, 0.f); q.wet[k].assign((size_t)kBlock, 0.f); } q.out.snap(1); }
    }
    bool runsOnSilence() const override { return true; }
    double tailSleepSec() const override { return u[0].dev->tailSleepSec(); }
    void ready() override { line(); }
    void set(const JValue& np) override { Processor::set(np); dirty = true; if (np.t == JValue::Object) for (auto& kv : np.o) if (kv.first == "ev") { line(); break; } }
    void line() {
        n = 0; const JValue& e = p.at("ev"); if (e.t != JValue::Array) return;
        for (size_t i = 0; i + 1 < e.a.size() && n < kSteps; i += 2) { at[(size_t)n] = Params::toNumber(e.a[i]); bits[(size_t)n] = (uint8_t)(int)Params::toNumber(e.a[i + 1]); n++; }
    }
    double num(const char* k, double d, double lo, double hi) const { const double v = p.nnNum(k, d); return std::isfinite(v) ? dsp::clampd(v, lo, hi) : d; }

    // the dials in the machines' own words
    void hand() {
        dirty = false;
        const std::string side = p.orStr("side", "Bounce"), mach = p.orStr("mach", "Reel"); bpm = double(c.bpm);
        const double w = num("width", 55, 0, 100), str = num("str", 45, 0, 100), dark = num("dark", 35, 0, 100), time = dsp::clampd(num("beat", .75, .01, 8) * 60000 / std::max(20.0, bpm), 1.5, 3000);
        for (Unit& q : u) {
            auto text = [&](const char* k, const std::string& v) { JValue& x = q.dev->p.v.o[(size_t)q.dev->numIdx(k)].second; if (x.s != v) x.s = v; };
            auto put = [&](const char* k, double v) { q.dev->p.v.o[(size_t)q.dev->numIdx(k)].second.n = v; };
            text("mode", side == "Bounce" ? "Bounce" : "One"); text("mach", mach);
            put("time", time); put("timeR", time); put("rep", num("rep", 50, 0, 100)); put("warm", num("drive", str, 0, 100)); put("drag", str * .8);
            put("lowc", num("lowc", 180, 20, 1000)); put("highc", num("highc", 5200, 1000, 20000)); put("fade", dark * .8); put("eh", -3.5 * dark / 100);
            put("swing", num("swing", 0, -100, 100)); put("lean", num("lean", 0, -100, 100));
            put("spread", side == "Bounce" ? w : side == "Wide" ? 100 : 0); put("offset", side == "Wide" ? .2 * w : 0);
        }
    }
    int stepAt(double beat) const { return (int)(std::upper_bound(at.begin(), at.begin() + n, beat + 1e-6) - at.begin()) - 1; }
    void turn() {   // the empty one fills from here on, the one that was filling steps back
        Unit& old = u[cur]; cur = 3 - cur; Unit& now = u[cur];
        if (now.used) { now.dev->emergency(); now.used = false; now.quiet = 1e18; }
        now.out.snap(1); old.out.go(.22, .04 * sr); emptyIn = -1;
    }

    void process(const float* L, const float* R, float* oL, float* oR, int len) override {
        if (dirty || bpm != double(c.bpm)) hand();
        const bool roll = RenderContext::performedRolling(), minds = num("minds", 1, 0, 1) >= .5, held = num("hold", 0, 0, 1) >= .5;
        const bool open = p.orStr("feed", "all") == "all" || !roll || held || !n;
        const double room = num("room", 55, 0, 100) / 100, level = dsp::dbToGain(num("lev", -7, -60, 12)), bpf = std::max(20.0, double(c.bpm)) / 60 / sr;
        const double beat0 = double(c.beat0) + (winStart + winOff) * bpf, ramp = .003 * sr, fade = .012 * sr;
        for (int from = 0; from < len;) {
            int m = std::min(kBlock, len - from); const double beat = beat0 + from * bpf;
            const int i = roll ? stepAt(beat) : -1; const uint8_t b = i >= 0 ? bits[(size_t)i] : (uint8_t)0;
            if (roll && i + 1 < n) { const double left = (at[(size_t)i + 1] - beat) / bpf; if (left < m) m = std::max(1, (int)std::ceil(left - 1e-6)); }
            if (minds && i >= 0) {
                const int now = b >> 2 & 3;
                if (chord >= 0 && now != chord) turn();
                chord = now;
                // a little before the chord changes the one that stepped back last time goes silent, so that it can be emptied
                if (emptyIn < 0) for (int k = i + 1; k < n && at[(size_t)k] < beat + (fade + kBlock) * bpf; k++) if ((bits[(size_t)k] >> 2 & 3) != now) { u[3 - cur].out.go(0, fade * .5); emptyIn = 1; break; }
            }
            gate.go(open || (b & 1) ? 1 : 0, ramp); away.go(minds && i >= 0 && (b & 2) ? 1 : 0, ramp); lev.go(level, .02 * sr);
            if (first) { gate.snap(gate.to); away.snap(away.to); lev.snap(lev.to); first = false; }
            Unit &A = u[0], &B = u[cur]; bool into[3] = {};
            for (int j = 0; j < m; j++) {
                const double l = L[from + j], r = R[from + j], a = std::max(std::fabs(l), std::fabs(r)), g = gate.tick(), w = away.tick();
                env += (a - env) * (a > env ? aUp : aDn); top = std::max(std::max(env, 1e-3), top * aTop);
                down[(size_t)j] = (float)(room * std::min(1.0, env / top * 1.5));
                const double x = g * (1 - w), y = g * w;
                A.in[0][(size_t)j] = (float)(l * x); A.in[1][(size_t)j] = (float)(r * x); B.in[0][(size_t)j] = (float)(l * y); B.in[1][(size_t)j] = (float)(r * y);
                into[0] |= x * a > 1e-6; into[cur] |= y * a > 1e-6;
            }
            float wl[kBlock] = {}, wr[kBlock] = {};
            for (int k = 0; k < 3; k++) {
                Unit& q = u[k]; if (k && k != cur) { std::fill_n(q.in[0].begin(), m, 0.f); std::fill_n(q.in[1].begin(), m, 0.f); }
                if (into[k]) { q.quiet = 0; q.used = true; }
                else if (q.quiet > sr * q.dev->tailSleepSec()) { if (q.out.v != q.out.to) q.out.snap(q.out.to); continue; }   // nothing in it any more
                q.dev->process(q.in[0].data(), q.in[1].data(), q.wet[0].data(), q.wet[1].data(), m);
                float peak = 0;
                for (int j = 0; j < m; j++) { const float g = (float)q.out.tick(), a = q.wet[0][(size_t)j], b2 = q.wet[1][(size_t)j]; peak = std::max(peak, std::max(std::fabs(a), std::fabs(b2))); wl[j] += a * g; wr[j] += b2 * g; }
                if (!into[k]) q.quiet = peak > 1e-6f ? 0 : q.quiet + m;
            }
            for (int j = 0; j < m; j++) {
                const double d = down[(size_t)j], g = lev.tick() * (d > 0 ? std::exp(-2.302585093 * d) : 1);   // up to 20 dB down
                const double l = wl[j] * g, r = wr[j] * g, x = L[from + j], y = R[from + j], mid = .5 * (l + r), dry = .5 * (x * x + y * y);
                low1 += (mid - low1) * aLow; low2 += (low1 - low2) * aLow;
                sLow += (low2 * low2 - sLow) * aSum; sDry += (dry - sDry) * aSum; sMid += (mid * mid - sMid) * aSum; sAll += (.5 * (l * l + r * r) - sAll) * aSum;
                sOver += ((env > .23 * top ? mid * mid : 0) - sOver) * aSum;
                pkWet = std::max(pkWet, (float)std::max(std::fabs(l), std::fabs(r))); pkIn = std::max(pkIn, (float)std::max(std::fabs(x), std::fabs(y)));
                oL[from + j] = (float)(x + l); oR[from + j] = (float)(y + r);
            }
            from += m;
        }
        if ((cnt += len) >= 1024) {
            cnt = 0; seq++; rep[0] = pkWet; rep[1] = pkIn; pkWet = pkIn = 0;
            auto db = [](double a, double b) { return 10 * std::log10((a + 1e-12) / (b + 1e-12)); };
            const bool some = sDry > 1e-8 && sAll > 1e-10;   // 1: to be heard
            rep[2] = some ? (float)std::max(0.0, (db(sLow, sDry) + 34) / 10) : 0; rep[3] = some ? (float)std::max(0.0, (db(sOver, sDry) + 17) / 9) : 0;
            rep[4] = some ? (float)std::max(0.0, -db(sMid, sAll) / 2.2) : 0; rep[5] = down[0];
        }
    }
    int drRead(float* o, uint32_t& sq) const override { sq = seq; std::copy(rep, rep + 6, o); return 6; }   // what it adds, what goes in (peaks), Mud, Crowded, Mono (1: warn), how far Make room holds it down 0..1
    std::vector<std::pair<std::string, double>> meters() const override { return {{"mud", rep[2]}, {"crowd", rep[3]}, {"mono", rep[4]}}; }
    void flushTiny() override { for (Unit& q : u) q.dev->flushTiny(); for (double* v : {&env, &low1, &low2, &sLow, &sDry, &sMid, &sAll, &sOver}) z(*v); }
private:
    double low1 = 0, low2 = 0, sLow = 0, sDry = 0, sMid = 0, sAll = 0, sOver = 0; float pkWet = 0, pkIn = 0, rep[6] = {}; int cnt = 0; uint32_t seq = 0; double bpm = 0;
};

}  // namespace ech
}  // namespace al
