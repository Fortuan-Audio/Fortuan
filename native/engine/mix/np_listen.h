// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// task NP 15b (lane V, alengine 0.62): the listening stage on what 421Brain plays.
//
// In the web engine every sound passes two listening stages after the master: the monitor section (mkMon/monSet: DC blocker,
// Mono check, Swap, balance, Dim) and the Reference panel's modes (ftr2Stage: Stereo, Mono, Side, Sub only, Small speaker).
// With 421Brain playing, the mix never reaches them, so the master strip's Mono, Swap and Dim and the panel's modes did nothing.
// This stage does the same on the device's thread, at the very end of what the project plays (after the master's meter
// samples, as the web engine's meters read the mix before MON). Exports, stems and bounces never pass it (they render
// elsewhere). The page sets it with {"cmd":"listen","mode":"stereo|mono|side|sub|small","mono":b,"swap":b,"bal":-100..100,
// "dim":b,"dc":b}. Stereo with nothing else on returns at once and touches no sample (bit for bit as before).
// A change dips the sound out and back in over 5 ms each way (no click; filters start fresh at the bottom of the dip).
// Written fresh (streamline N5/N6): RBJ biquads in double, the web's corner frequencies.
//
// The safety limiter's ceiling (Settings > Audio: "ceil":dB in -24..0 with 'listen'; absent or null = off) runs after the modes
// and their filters, which can raise peaks (DC blocker +1.6 dB on a square wave, Small speaker +3.3 dB; 2 Jan 2027). What stays
// under 95 % of the ceiling passes untouched (the very same floats). A louder peak turns both sides down together within 0.5 ms;
// the level stays down for 15 ms (longer than half a wave of the deepest bass, so a held loud note is only quieter, not bent) and
// comes back within about 0.2 s. What the first half millisecond lets through is bent between 95.5 % and the ceiling, so nothing
// ever passes it. No look-ahead: playing live stays as quick as before, and a kick's start came out cleaner than with 1 ms of it.
// (Until alengine 1.95 a tanh curve bent everything above 82 % of the ceiling: with the usual -0.3 dB every master louder than
// -2 dB had up to 2.5 % distortion here that its export did not have.) A lower ceiling takes effect at once. Raising it glides
// there (5 ms; off = +12 dB). The monitor outputs also enforce the selected ceiling after routing and resampling.
//
// Mixer part 3 (24 Dec 2026, Match loudness in the compare bar): "trim":dB in -24..0 with 'listen' plays everything that many
// dB quieter, after the listening limiter and behind the master's effects and meters. This turns the louder mix down while you compare.
// Absent, null or 0 = unity. A change glides with a 5 ms time constant.
#pragma once
#include "../../dsp/al_biquad.h"
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace al {
namespace np {

// the settings packed in one word: bits 0-2 mode, 3 mono, 4 swap, 5 dim, 6 dc, 8-15 balance + 100
enum { LM_STEREO = 0, LM_MONO, LM_SIDE, LM_SUB, LM_SMALL };
inline int listenMode(const std::string& s) {
    static const char* N[] = {"stereo", "mono", "side", "sub", "small"};
    for (int i = 0; i < 5; i++) if (s == N[i]) return i;
    return -1;
}
inline uint32_t listenPack(int mode, bool mono, bool swap, bool dim, bool dc, int bal) {
    if (bal < -100) bal = -100; if (bal > 100) bal = 100;
    return (uint32_t)(mode & 7) | (mono ? 8u : 0u) | (swap ? 16u : 0u) | (dim ? 32u : 0u) | (dc ? 64u : 0u) | ((uint32_t)(bal + 100) << 8);
}
constexpr uint32_t kListenPlain = 100u << 8;   // stereo, nothing on, balance centre

// task NP 18: "ceil" of 'listen' as text (minijson keeps numbers as text): absent, null or false = off (NaN); else -24..0 dB
inline bool ceilParse(bool has, const std::string& t, double& out) {
    out = NAN; if (!has || t == "null" || t == "false") return true;
    char* e = nullptr; const double v = std::strtod(t.c_str(), &e);
    if (e == t.c_str() || *e || !(v >= -24 && v <= 0)) return false;
    out = v; return true;
}
constexpr int kCeilOff = 1;   // ceilWant: 1 = off, else the ceiling in hundredths of a dB (-2400..0)

// "trim" of 'listen' as text: absent, null or false = none (0); else -24..0 dB
inline bool trimParse(bool has, const std::string& t, double& out) {
    out = 0; if (!has || t == "null" || t == "false") return true;
    char* e = nullptr; const double v = std::strtod(t.c_str(), &e);
    if (e == t.c_str() || *e || !(v >= -24 && v <= 0)) return false;
    out = v; return true;
}

struct Listen {
    std::atomic<uint32_t> want{kListenPlain};
    std::atomic<int> ceilWant{kCeilOff};
    std::atomic<float> outCeiling{1.f};                // shared by monitor outputs, including follower cards
    void setCeiling(int hundredths) {
        const double level = hundredths == kCeilOff ? 1.0 : std::pow(10.0, hundredths / 2000.0);
        const float rounded = (float)level;
        outCeiling.store(rounded > level ? std::nextafter(rounded, 0.f) : rounded, std::memory_order_relaxed);
        ceilWant.store(hundredths, std::memory_order_relaxed);
    }
    static constexpr double kOffLvl = 4;               // "off" while gliding: +12 dB, far above anything that reaches the output
    int ceilCur = kCeilOff; bool lim = false;           // the device's thread only; lim: shaping (on, or gliding to off)
    double cc = kOffLvl, ccT = kOffLvl, rc = 0;         // the ceiling and its target, as linear levels
    double lg = 1, down = 0, back = 0; int held = 0, hold = 0;   // the limiter's gain, how quickly it goes down and comes back, how long it stays down
    inline void glide() { if (cc != ccT) { cc += (ccT - cc) * rc; if (std::fabs(cc - ccT) < 1e-7) cc = ccT; } }
    inline double bend(double x) const {   // the last 4.5 % under the ceiling
        const double k = .955 * cc, a = std::fabs(x); if (a <= k) return x;
        const double y = k + (cc - k) * std::tanh((a - k) / (cc - k)); return x < 0 ? -y : y;
    }
    template <class T> inline void limit(T& l, T& r) {
        const double a = std::fmax(std::fabs(l), std::fabs(r)), top = .95 * cc;
        if (a * lg > top) { if (a * lg > top * (1 + 1e-6)) lg += (top / a - lg) * down; held = hold; }
        else if (lg == 1) return;
        else if (a * lg > .98 * top) held = hold;   // the next wave is as loud: stay down
        else if (held > 0 && ceilCur != kCeilOff) held--;
        else if ((lg += (1 - lg) * (ceilCur == kCeilOff ? rc : back)) > .9999) { lg = 1; return; }
        l = (T)bend(l * lg); r = (T)bend(r * lg);
    }
    double ceilNow() const { return lim ? cc : 1; }    // the device's thread: what comes after this stage keeps under it, too
    std::atomic<int> trimWant{0};                      // hundredths of a dB, -2400..0 (0 = none)
    int trimCur = 0; bool trim = false;                 // the device's thread only; trim: turning down (or gliding back to none)
    double tg = 1, tgT = 1;                             // the gain and its target (it glides with the ceiling's rc)
    inline void trimGlide() { if (tg != tgT) { tg += (tgT - tg) * rc; if (std::fabs(tg - tgT) < 1e-7) tg = tgT; } }
    std::atomic<uint64_t> changes{0};
    uint32_t cur = kListenPlain, next = kListenPlain;   // the device's thread only
    double env = 1; int phase = 0;                      // 0 steady, 1 dipping out, 2 coming back
    double sr = 0;
    dsp::Biquad dcL, dcR, sub1, sub2, sm1, sm2, sm3, sm4, sm5;
    void setup(double rate) {
        sr = rate;
        using B = dsp::Biquad;
        dcL = dcR = B::highpass(4, .6, rate);
        sub1 = sub2 = B::lowpass(100, .7071, rate);
        sm1 = sm2 = B::highpass(300, .7071, rate);
        sm3 = sm4 = B::lowpass(4500, .7071, rate);
        sm5 = B::bell(1800, .9, 4, rate);
        resetAll();
    }
    void flushAll() { for (dsp::Biquad* b : {&dcL, &dcR, &sub1, &sub2, &sm1, &sm2, &sm3, &sm4, &sm5}) b->flushState(); }   // no denormal stalls
    void resetAll() { dcL.reset(); dcR.reset(); sub1.reset(); sub2.reset(); sm1.reset(); sm2.reset(); sm3.reset(); sm4.reset(); sm5.reset(); }
    // the device's thread, right after the project's block: L and R in place
    void process(float* L, float* R, int n, double rate) {
        const uint32_t w = want.load(std::memory_order_relaxed);
        if (w != next) { next = w; if (phase == 0 && w != cur) phase = 1; else if (phase == 2) phase = 1; }
        const int cw = ceilWant.load(std::memory_order_relaxed);
        if (cw != ceilCur) {
            ceilCur = cw; ccT = cw == kCeilOff ? kOffLvl : std::pow(10.0, cw / 2000.0);
            cc = std::fmin(cc, ccT); lim = true;
        }
        rc = 1 - std::exp(-1 / (0.005 * rate)); down = 1 - std::exp(-1 / (0.0005 * rate)); back = 1 - std::exp(-1 / (0.06 * rate)); hold = (int)(0.015 * rate);
        const int tw = trimWant.load(std::memory_order_relaxed);
        if (tw != trimCur) { trimCur = tw; tgT = std::pow(10.0, tw / 2000.0); trim = true; }
        if (phase == 0 && cur == kListenPlain) {   // nothing on: not one sample touched (with the ceiling: only around a peak above it)
            if (lim) {
                for (int i = 0; i < n; i++) {
                    glide();
                    limit(L[i], R[i]);
                }
                if (ceilCur == kCeilOff && cc == ccT && lg == 1) lim = false;
            }
            if (trim) {   // Match loudness: quieter, after the ceiling
                for (int i = 0; i < n; i++) { trimGlide(); L[i] = (float)(L[i] * tg); R[i] = (float)(R[i] * tg); }
                if (trimCur == 0 && tg == tgT) trim = false;
            }
            return;
        }
        if (rate != sr) setup(rate);
        const double step = 1.0 / (0.005 * rate);
        for (int i = 0; i < n; i++) {
            if (phase == 1) { env -= step; if (env <= 0) { env = 0; cur = next; resetAll(); phase = 2; } }
            else if (phase == 2) { if (next != cur) phase = 1; else { env += step; if (env >= 1) { env = 1; phase = 0; } } }
            double l = L[i], r = R[i];
            const uint32_t c = cur; const int mode = (int)(c & 7);
            if (c & 64) { l = dcL.run(l); r = dcR.run(r); }
            const double bal = ((int)((c >> 8) & 255) - 100) / 100.0, gl = std::fmin(1.0, 1 - bal), gr = std::fmin(1.0, 1 + bal);
            if (c & 8) { const double m = .5 * (l + r); l = gl * m; r = gr * m; }
            else if (c & 16) { const double t = l; l = gl * r; r = gr * t; }
            else { l *= gl; r *= gr; }
            if (c & 32) { l *= .178; r *= .178; }
            if (mode == LM_MONO) { l = r = .5 * (l + r); }
            else if (mode == LM_SIDE) { l = r = .5 * (l - r); }
            else if (mode == LM_SUB) { l = r = sub2.run(sub1.run(.5 * (l + r))); }
            else if (mode == LM_SMALL) { l = r = sm5.run(sm4.run(sm3.run(sm2.run(sm1.run(.5 * (l + r)))))); }
            if (phase) { l *= env; r *= env; }
            if (lim) { glide(); limit(l, r); }   // the safety ceiling after every filter and mode: they can raise peaks
            if (trim) { trimGlide(); l *= tg; r *= tg; }
            L[i] = (float)(l > 1 ? 1 : l < -1 ? -1 : l); R[i] = (float)(r > 1 ? 1 : r < -1 ? -1 : r);
        }
        flushAll();
        if (lim && ceilCur == kCeilOff && cc == ccT && lg == 1) lim = false;
        if (trim && trimCur == 0 && tg == tgT) trim = false;
    }
};

}  // namespace np
}  // namespace al
