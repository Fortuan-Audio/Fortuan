// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// task NP 29 (alengine, 7 Dec): the count-in's clicks played by the engine, in the head start of a Play.
// Before: with a count-in, 'play' got the head start ("inMs") and the page's web engine clicked the count-in on its own output,
// so the clicks and the song's first beat came out of two devices (two latencies), and the web engine had to wake for them.
// Now the page sends the count-in just before its 'play':
//   {"cmd":"cin","hi":"<base64 float32 LE>","lo":"<base64 float32 LE>","before":"<sec>:<1|2>,...","gain":0.5}
// Each click sounds <sec> seconds before the song's first sound (2 is the accent; the sounds are the metronome's own, rendered
// by the page as for 'click'). The set is for the NEXT 'play' only: 'play' takes it (a 'play' without one clears what is left),
// turns the seconds into frames of its head start and hands it to the device's thread. A click earlier than the head start is
// not played (counted as missed). {"cmd":"cin","on":false} drops a set not yet taken; {"cmd":"cin"} answers the counts.
// The clicks are added where the metronome's are (after the meters' samples and the listening stage), never in an export.
// No set, or none taken: the output is bit for bit as before.
// alengine 1.78: levels 3 and 4 with the sounds "s3" and "s4", as the metronome's (pw_click.h).
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include "pw_click.h"

namespace al { namespace np {

struct CinSet { std::vector<float> s[4]; std::vector<double> sec; std::vector<long long> fr; std::vector<uint8_t> lv; float gain = 0.5f; };

// "sec:l,sec:l,..." each sec in (0, 60], levels 1 or 2; any order (sorted here, the earliest click first)
inline bool cinBefore(const std::string& s, CinSet& c, std::string& err) {
    size_t i = 0; std::vector<std::pair<double, uint8_t>> v;
    while (i < s.size()) {
        size_t j = s.find(',', i); if (j == std::string::npos) j = s.size();
        const std::string t = s.substr(i, j - i); const size_t k = t.find(':');
        char* e = nullptr; const double b = std::strtod(t.c_str(), &e);
        if (k == std::string::npos || e != t.c_str() + k || !std::isfinite(b) || b <= 0 || b > 60) { err = "before is sec:level,... with sec over 0 and at most 60"; return false; }
        const int lv = std::atoi(t.c_str() + k + 1); if (lv < 1 || lv > 4) { err = "level is 1 to 4"; return false; }
        v.push_back({b, (uint8_t)lv}); i = j + 1;
        if (v.size() > 1024) { err = "at most 1024 clicks"; return false; }
    }
    if (v.empty()) { err = "before names no click"; return false; }
    std::sort(v.begin(), v.end(), [](const std::pair<double, uint8_t>& a, const std::pair<double, uint8_t>& b) { return a.first > b.first; });
    for (auto& x : v) { c.sec.push_back(x.first); c.lv.push_back(x.second); }
    return true;
}

struct CountIn {
    std::atomic<CinSet*> next{nullptr}, old{nullptr};
    std::atomic<uint64_t> fired{0}, missed{0}, sets{0}, taken{0};
    std::atomic<CinSet*> pending{nullptr};   // command thread owns the set; Play can check whether one is armed
    // the device's thread only
    CinSet* cur = nullptr; size_t idx = 0; int lead = 0; al::pw::ClickVoices v;

    // command thread: 'cin'
    void put(CinSet* s) { delete pending.exchange(s); if (s) sets++; }
    // command thread: 'play' with a head start of wait frames at rate: the set (or an empty one) goes to the device's thread
    void play(long long wait, double rate) {
        CinSet* s = pending.exchange(nullptr);
        if (!s) s = new CinSet();
        for (double x : s->sec) { const long long f = (long long)std::llround(x * rate); s->fr.push_back(f); if (f > wait) missed++; }
        if (!s->sec.empty()) taken++;
        delete old.exchange(nullptr); delete next.exchange(s);
    }
    // device thread, once per callback (before the per-sample calls)
    void begin(int songLead) {
        lead = songLead;
        if (CinSet* nx = next.exchange(nullptr)) { CinSet* o = old.exchange(cur); (void)o; cur = nx; idx = 0; v = {}; }   // o is null: 'play' cleared it first (nothing freed here)
    }
    // Device thread: a Play without a count-in ends any clicks left from the previous start.
    void skip() { if (cur) idx = cur->fr.size(); v = {}; }
    // device thread: sample i of this callback is in the head start, w frames before the song's first sound
    inline void at(int i, long long w) {
        const CinSet* c = cur; if (!c) return;
        while (idx < c->fr.size() && c->fr[idx] >= w) { if (c->fr[idx] == w) v.put(c->lv[idx], i + lead); idx++; }
    }
    // device thread: after the meters' samples and the listening stage
    void mix(float* L, float* R, int frames, bool rolling) { if (!rolling) v.drop(); if (cur) fired += (uint64_t)v.mix(cur->s, cur->gain, L, R, frames); }
};

} }
