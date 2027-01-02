// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// What a singer tends to sing next (Voice Effects, 2 Jan 2027): how often each note of the twelve came after each other one,
// counted while they sing. NoteBelief weighs at every mark of the voice which note is meant: how near each is, what it was a moment
// ago, and how likely it is here. Measured on 40 real singers (docs/live/one-instrument.md, J5).
// The counts are small (0 to 15) and halve when one is full, so what was sung lately counts most. Learning a note is one sum:
// it is known at the next mark of the voice, and costs the voice no delay.
//
// The app and the engine are one program: a device finds its counts by its name ("track:device") on the thread that makes it, so
// they outlive a new scene, and the app reads them there to keep them in the song ("mem", 144 letters a to p; an n behind them: it has not yet shown that it helps, so the song plays without it).
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace al {

struct NoteSense {
    static constexpr int N = 144;
    std::atomic<uint8_t> c[N] = {};
    std::atomic<float> gain{0}, guess{0}; std::atomic<bool> helps{false};   // whether it helps this singer (NoteJudge)
    static bool fits(size_t n) { return n == (size_t)N || n == (size_t)N + 1; }
    void trust(bool on) { gain.store(on ? 500.f : 0.f, std::memory_order_relaxed); guess.store(0.f, std::memory_order_relaxed); helps.store(on, std::memory_order_relaxed); }
    static int pc(int m) { return ((m % 12) + 12) % 12; }
    int at(int from, int to) const { return c[pc(from) * 12 + pc(to)].load(std::memory_order_relaxed); }
    void clear() { for (auto& x : c) x.store(0, std::memory_order_relaxed); trust(false); }
    bool empty() const { for (auto& x : c) if (x.load(std::memory_order_relaxed)) return false; return true; }
    void heard(int from, int to) {
        auto& x = c[pc(from) * 12 + pc(to)];
        if (x.load(std::memory_order_relaxed) >= 15) for (int i = 0; i < 12; i++) { auto& y = c[pc(from) * 12 + i]; y.store(y.load(std::memory_order_relaxed) / 2, std::memory_order_relaxed); }
        x.store((uint8_t)(x.load(std::memory_order_relaxed) + 1), std::memory_order_relaxed);
    }
    // how likely each of the twelve is after note `from` (-1: nothing sung yet), 1 in all: what came after it, and where that is
    // little, how often each was sung at all. Nothing learned: all alike
    void shares(int from, double* out) const {
        double one[12] = {}, all = 0, row = 0; const int a = from >= 0 ? pc(from) : -1;
        for (int i = 0; i < N; i++) { const int v = c[i].load(std::memory_order_relaxed); one[i % 12] += v; all += v; if (i / 12 == a) row += v; }
        for (int t = 0; t < 12; t++) { const double u = (one[t] + 1) / (all + 12); out[t] = a < 0 ? u : (c[a * 12 + t].load(std::memory_order_relaxed) + 3.6 * u) / (row + 3.6); }
    }
    std::string text() const { std::string s(N, 'a'); bool any = false; for (int i = 0; i < N; i++) { const int v = std::min(15, (int)c[i].load(std::memory_order_relaxed)); any |= v > 0; s[(size_t)i] = (char)('a' + v); } if (!any) return ""; if (!helps.load(std::memory_order_relaxed)) s += 'n'; return s; }
    void take(const std::string& s) { for (int i = 0; i < N; i++) c[i].store(fits(s.size()) && s[(size_t)i] >= 'a' && s[(size_t)i] <= 'p' ? (uint8_t)(s[(size_t)i] - 'a') : 0, std::memory_order_relaxed); trust(s.size() == (size_t)N); }
};
struct NoteBelief {
    static constexpr double WIDE = .38, STRAY = .005, MOVES = 20, MARK = 20, LEAST = .02;   // how far off a voice sings (semitones), what fits none; ms: how fast the note can be another one, how much sound is one piece of evidence; the share the unlikeliest note keeps beside the likeliest
    double b[128] = {}; double gap = 1e9; int is = 0;
    void rest(double ms) { gap += ms; is = 0; }
    // the voice stands at m (a note number) for ms; `share`: NoteSense::shares; ok(note): the scale has it
    template <class F> int at(double m, double ms, const double* share, F ok) {
        const int c = std::max(5, std::min(122, (int)std::lround(m))); const bool fresh = gap > 60; gap = 0;
        double nb[9], pr[9], ps = 0, t = 0; const double go = 1 - std::exp(-ms / MOVES);
        for (int k = 0; k < 9; k++) { const int i = c - 4 + k; pr[k] = ok(i) ? share[i % 12] : 0; ps += pr[k]; }
        if (ps <= 0) { is = 0; return -1; }
        const double top = *std::max_element(pr, pr + 9) * LEAST; ps = 0;
        for (int k = 0; k < 9; k++) { if (pr[k] > 0) pr[k] = std::max(pr[k], top); ps += pr[k]; }   // who means a new note gets it
        for (int k = 0; k < 9; k++) {
            const double d = (m - (c - 4 + k)) / WIDE, was = fresh ? pr[k] / ps : (1 - go) * b[c - 4 + k] + go * pr[k] / ps;
            nb[k] = was * std::pow(std::exp(-.5 * d * d) + STRAY, ms / MARK); t += nb[k];
        }
        std::fill(b, b + 128, 0.0); int best = 0;
        for (int k = 0; k < 9; k++) { b[c - 4 + k] = nb[k] / t; if (nb[k] > nb[best]) best = k; }
        return is = c - 4 + best;
    }
};
// Does it help this singer? What was sung between two pauses or two clear steps of the pitch is one note; where its mean stands
// near a note, that note was meant. gain: the ms by which the learned way held it longer than the nearest note would have.
// guess: how much better than chance (0; at most 1.1) what was learned told it from its two neighbours, over about the last five.
// Until one of them is clear, and again when both are gone, the voice goes to the nearest note, as without learning. Nobody has to notice a bad habit by ear.
struct NoteJudge {
    static constexpr double CLEAN = .3, LONG = 150, STEP = .7, STEPMS = 50, GAIN = 500, GUESS = .9;
    double sum = 0, ms = 0, out = 0, aside = 0; float direct[128] = {}, learned[128] = {}; int before = -1;
    template <class F, class O> void end(NoteSense& S, F nearest, O ok) {   // nearest(pitch): the note of the scale
        if (ms <= 0) return;
        if (ms >= LONG) {
            const double mean = sum / ms; const int t = (int)nearest(mean);
            if (std::fabs(mean - t) < CLEAN && t > 0 && t < 127) {
                double h[12], all = 0; int n = 0; S.shares(before, h);
                for (int k = t - 1; k <= t + 1; k++) if (ok(k)) { all += h[k % 12]; n++; }
                const double g = std::max(-GAIN, std::min(6 * GAIN, S.gain.load(std::memory_order_relaxed) + (double)learned[t] - direct[t]));
                const double w = S.guess.load(std::memory_order_relaxed), q = all > 0 && ok(t) ? w + (std::log(n * h[t % 12] / all) - w) * .2 : w;
                S.gain.store((float)g, std::memory_order_relaxed); S.guess.store((float)q, std::memory_order_relaxed);
                if (g > GAIN || q > GUESS) S.helps.store(true, std::memory_order_relaxed);
                else if (g < 0 && q < .8 * GUESS) S.helps.store(false, std::memory_order_relaxed);
            }
        }
        sum = ms = out = aside = 0; std::fill(direct, direct + 128, 0.f); std::fill(learned, learned + 128, 0.f);
    }
    // the voice stands at m for dt ms; the nearest note is a, the learned way says b; was: the note before this one
    template <class F, class O> void at(NoteSense& S, double m, double dt, int a, int b, int was, F nearest, O ok) {
        if (ms > 60 && std::fabs(m - sum / ms) > STEP) {   // off to the next note, or only a slip: it counts for neither until that is clear
            out += dt; aside += m * dt; if (out <= STEPMS) return;
            const double o = out, a2 = aside; end(S, nearest, ok); before = was; sum = a2; ms = o; return;
        }
        out = aside = 0; if (ms == 0) before = was;
        sum += m * dt; ms += dt; direct[a & 127] += (float)dt; learned[b & 127] += (float)dt;
    }
};
struct NoteSenses { std::mutex m; std::map<std::string, std::weak_ptr<NoteSense>> list; };
inline NoteSenses& noteSenses() { static NoteSenses s; return s; }
inline std::shared_ptr<NoteSense> noteSense(const std::string& name, bool make) {   // not on an audio thread
    NoteSenses& S = noteSenses(); std::lock_guard<std::mutex> l(S.m);
    if (auto it = S.list.find(name); it != S.list.end()) if (auto p = it->second.lock()) return p;
    if (!make) return nullptr;
    for (auto i = S.list.begin(); i != S.list.end();) i = i->second.expired() ? S.list.erase(i) : std::next(i);
    auto p = std::make_shared<NoteSense>(); S.list[name] = p; return p;
}

}  // namespace al
