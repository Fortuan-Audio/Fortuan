// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// What a singer tends to sing next (Voice Effects, 2 Jan 2027): how often each note of the twelve came after each other one,
// counted while they sing. A note sung between two others goes to the one that is likely here, never one that is far from it.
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
    static constexpr double PULL = .4;       // the most a likely note gains, in semitones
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
    // how much nearer note `to` counts after `from` (-1: nothing sung yet), in semitones
    double pull(int from, int to) const {
        double all = 0, one = 0, row = 0, hit = 0;
        for (int a = 0; a < 12; a++) for (int b = 0; b < 12; b++) { const int v = c[a * 12 + b].load(std::memory_order_relaxed); all += v; if (b == pc(to)) one += v; if (from >= 0 && a == pc(from)) { row += v; if (b == pc(to)) hit += v; } }
        // seen after this note: nearly all of it for one that comes a third of the time or more; seen in the song at all: two thirds
        const double next = row > 0 ? row / (row + .5) * std::min(1.0, 3 * hit / row) : 0, any = all > 0 ? all / (all + 4) * std::min(1.0, 8 * one / all) : 0;
        return PULL * std::max(next, .67 * any);
    }
    std::string text() const { std::string s(N, 'a'); bool any = false; for (int i = 0; i < N; i++) { const int v = std::min(15, (int)c[i].load(std::memory_order_relaxed)); any |= v > 0; s[(size_t)i] = (char)('a' + v); } return any ? s : ""; }
    void take(const std::string& s) { for (int i = 0; i < N; i++) c[i].store(s.size() == (size_t)N && s[(size_t)i] >= 'a' && s[(size_t)i] <= 'p' ? (uint8_t)(s[(size_t)i] - 'a') : 0, std::memory_order_relaxed); }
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
