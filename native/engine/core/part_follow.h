// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Sing it once, at the singer's own pace (Voice Effects, 2 Jan 2027): while the song stands there is no beat to read the learned
// notes by, so the voice itself tells where in the part it is. At every mark of the voice each note of the part holds a share of the
// belief: it stays, moves on to the next one (after a breath more readily), now and then skips one; after a pause a phrase may start
// again or another one begin. One more share belongs to "sings something else". A note is only given where the part holds most of the
// belief and the note is near the voice; else the voice goes to the nearest note of the scale, as without a part.
// No look ahead, so no delay. Nothing is allocated after reserve(). Measured on 40 real singers: docs/live/one-instrument.md.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace al {

struct PartFollow {
    static constexpr double TOL = 400, TAU = 400, HOLD = .8, BMARK = 45, PASS = .03;
    static constexpr double WIDE = .5, STRAY = .01, MARK = 45, SURE = .85, NEAR = 1.6, SKIP = .06, LOST = .002, FOUND = .02, BREATH = 250, AGAIN = .25, BACK = .1, MOVE = 250;
    struct Note { int pc; bool starts; double b, l; };   // a phrase begins here; where it is in the song and how long (beats)
    std::vector<Note> N; std::vector<float> p, q; float off[12] = {}; double gap = 1e9; int starts = 0; bool byBeat = false;
    void reserve(size_t n) { N.reserve(n); p.reserve(n); q.reserve(n); }
    void clear() { N.clear(); p.clear(); q.clear(); starts = 0; again(); }
    void add(double b, double l, int m, bool first) { if (!N.empty()) N.back().l = std::min(N.back().l, std::max(0., b - N.back().b)); N.push_back({((m % 12) + 12) % 12, first, b, l}); p.push_back(0); q.push_back(0); starts += first; }
    void again() { std::fill(p.begin(), p.end(), 0.f); std::fill(off, off + 12, 1 / 12.f); gap = 1e9; }   // from anywhere: it listens anew
    void rest(double ms) { gap += ms; }
    // the voice stands at m (a note number) for ms; the learned note it means, in its own octave, or -1
    int at(double m, double ms, double msBeat) {
        const int n = (int)N.size(); if (!n) return -1;
        if (byBeat) { again(); byBeat = false; }   // the song just stopped
        const bool pause = gap > BREATH; const double on = gap > 40 ? .5 : 0; gap = 0;
        double e[12];   // how well each of the twelve fits what is heard
        for (int k = 0; k < 12; k++) { double d = m - k; d -= 12 * std::round(d / 12); e[k] = std::pow(std::exp(-.5 * d * d / WIDE / WIDE) + STRAY, ms / MARK); }
        const double lose = pause ? .1 : LOST * ms / MARK, find = FOUND * ms / MARK;
        double part = 0, o = 0; for (float x : p) part += x; for (float x : off) o += x;
        const double jump = pause ? AGAIN : 0, back = pause ? BACK : 0;   // after a pause: this phrase again, or another one
        double all = 0, toNext = 0, toAfter = 0;
        for (int j = 0; j < n; j++) {
            const double go = std::min(.9, on + ms / std::max(60., N[j].l * msBeat)), x = p[j] * (1 - lose) * (1 - jump);
            double v = x * (1 - go) + toNext + o * find / n;
            if (N[j].starts) v += (part * (1 - lose) * jump + o * back) / starts;
            toNext = toAfter + x * go * (1 - SKIP); toAfter = x * go * SKIP;
            all += v *= e[N[j].pc]; q[j] = (float)v;
        }
        // something else: a melody too, one note after the other, but any of the twelve may come next
        double of[12]; const double go = std::min(.9, on + ms / MOVE);
        for (int k = 0; k < 12; k++) all += of[k] = (off[k] * (1 - go) + o * go / 12) * std::max(0., 1 - find - back) * e[k] + part * lose / 12 * e[k];
        if (!(all > 1e-30)) { again(); gap = 0; return -1; }
        double s[12] = {}; for (int j = 0; j < n; j++) { p[j] = (float)(q[j] / all); if (p[j] < 1e-12f) p[j] = 0; s[N[j].pc] += p[j]; }
        for (int k = 0; k < 12; k++) off[k] = (float)(of[k] / all);
        const int k = (int)(std::max_element(s, s + 12) - s); double d = m - k; d -= 12 * std::round(d / 12);
        return s[k] > SURE && std::fabs(d) < NEAR ? (int)std::lround(m - d) : -1;
    }
    // While the song plays: the learned note that is meant at this beat. The beat says where about, the voice says whether the singer
    // is already on the next note or still on the last one: early or late by up to TOL ms they stay with their own note
    int atBeat(double beat, double msBeat, double m, double ms) {
        const int n = (int)N.size(); if (!n || msBeat <= 0) return -1;
        const double tol = TOL / msBeat; gap = 0; byBeat = true;
        int a = (int)(std::upper_bound(N.begin(), N.end(), beat - tol, [](double x, const Note& k) { return x < k.b + k.l; }) - N.begin()), z = a;
        while (z < n && N[z].b < beat + tol && z - a < MOST) z++;
        if (z == a) { from = to = 0; return -1; }
        double v[MOST], all = 0, sum = 0; const double go = 1 - std::exp(-ms / 30);
        for (int j = a; j < z; j++) sum += v[j - a] = j >= from && j < to ? w[j - from] : 0;
        int best = a;
        for (int j = a; j < z; j++) {
            const Note& k = N[j]; double d = m - k.pc; d -= 12 * std::round(d / 12);
            const double away = std::max(0., std::max(k.b - beat, beat - k.b - k.l)) * msBeat, e = std::exp(-.5 * d * d / WIDE / WIDE) + PASS;
            const double x = sum > 0 ? v[j - a] / sum * (1 - go) + go / (z - a) : 1. / (z - a);
            all += v[j - a] = x * std::pow(e * std::exp(-away / TAU), ms / BMARK);
            if (v[j - a] > v[best - a]) best = j;
        }
        for (int j = a; j < z; j++) w[j - a] = all > 0 ? v[j - a] / all : 1. / (z - a);
        from = a; to = z;
        const Note& k = N[best]; double d = m - k.pc; d -= 12 * std::round(d / 12);
        const double away = std::max(k.b - .12 - beat, beat - k.b - k.l - .1);
        return away > 0 && std::fabs(d) > HOLD ? -1 : (int)std::lround(m - d);   // between its notes: only a note that is clearly meant
    }
private:
    static constexpr int MOST = 24; double w[MOST] = {}; int from = 0, to = 0;
};

}  // namespace al
