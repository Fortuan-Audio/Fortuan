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
// they outlive a new scene, and the app reads them there to keep them in the song ("mem", 144 letters a to p).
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
    static int pc(int m) { return ((m % 12) + 12) % 12; }
    int at(int from, int to) const { return c[pc(from) * 12 + pc(to)].load(std::memory_order_relaxed); }
    void clear() { for (auto& x : c) x.store(0, std::memory_order_relaxed); }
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
    std::string text() const { std::string s(N, 'a'); bool any = false; for (int i = 0; i < N; i++) { const int v = std::min(15, (int)c[i].load(std::memory_order_relaxed)); any |= v > 0; s[(size_t)i] = (char)('a' + v); } return any ? s : ""; }
    void take(const std::string& s) { for (int i = 0; i < N; i++) c[i].store(s.size() == (size_t)N && s[(size_t)i] >= 'a' && s[(size_t)i] <= 'p' ? (uint8_t)(s[(size_t)i] - 'a') : 0, std::memory_order_relaxed); }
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
