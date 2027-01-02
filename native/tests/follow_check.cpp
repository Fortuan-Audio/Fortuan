// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Several sound cards in step (dsp/al_follow.h, al_lineup.h) in pretend time: two crystals that differ, callbacks that come early and
// late, other rates, a card that stops; then the lining up. What counts is when a sound leaves each card, not when it was read.
#include "../dsp/al_lineup.h"
#include <cstdio>
#include <random>

using namespace al::follow;
static int bad = 0;
static void check(bool ok, const char* what, double a = 0, double b = 0) { printf("%s %s  %g %g\n", ok ? "ok  " : "FAIL", what, a, b); bad += !ok; }
static const double PI2 = 6.283185307179586;

struct Out { double worst = 0, noise = 0, speed = 0, ppm = 0; int gaps = 0, state = 0; };
// the leader plays 200 Hz; its output sounds `lagWanted` seconds after it is made; how far beside that does the follower's sound come?
static Out run(double rateA, double rateB, double ppm, int nA, int nB, double jitterMs, double seconds, double from, double hz = 200) {
    Feed* f = new Feed; Follower* w = new Follower; std::mt19937 g(7); std::uniform_real_distribution<double> J(0, jitterMs / 1000);
    const double own = rateB * (1 + ppm * 1e-6), lag = nB / rateB + .012; w->lag = lag;
    std::vector<float> a((size_t)nA), L((size_t)nB), R((size_t)nB); int64_t ka = 0, kb = 0; Out o; double re = 0, im = 0, phase0 = 0; bool have = false; double last = 0, err2 = 0, all = 0;
    while (kb / own < seconds) {
        const double ta = ka / rateA, tb = kb / own;
        if (ta <= tb) { for (int i = 0; i < nA; i++) a[(size_t)i] = (float)(.5 * std::sin(PI2 * hz * (ka + i) / rateA)); f->push(a.data(), a.data(), nA, ta + J(g), rateA); ka += nA; }
        else {
            w->pull(*f, L.data(), R.data(), nB, tb + J(g), rateB, [](int64_t) { return true; });
            if (tb > from) for (int i = 0; i < nB; i++) {              // against the leader's own sine, `lag` later
                const double t = (kb + i) / own - lag, ph = PI2 * hz * t; re += L[(size_t)i] * std::sin(ph); im += L[(size_t)i] * std::cos(ph);
                const double e = L[(size_t)i] - .5 * std::sin(ph + last); err2 += e * e; all++;
            }
            const double block = 20;                                   // look every 20 blocks
            if (tb > from && (kb / nB) % (int)block == 0) { const double p = std::atan2(im, re); if (have) { o.worst = std::max(o.worst, std::fabs(p) / (PI2 * hz)); (void)phase0; } last = p; have = true; re = im = 0; }
            kb += nB;
        }
    }
    o.ppm = w->ppm; o.gaps = (int)w->gaps.load(); o.state = w->state; o.noise = std::sqrt(err2 / std::max(1.0, all)); delete f; delete w; return o;
}

int main() {
    for (double ppm : {0.0, 40.0, -120.0, 300.0}) {
        const Out o = run(48000, 48000, ppm, 256, 512, 2, 40, 25);
        check(o.state == Follower::inStep && o.gaps == 0 && o.worst < .0004, "the same rate, its crystal off by this many ppm: worst ms beside its place", ppm, o.worst * 1000);
        check(std::fabs(o.ppm + ppm) < 40, "it knows how far off", o.ppm);
    }
    { const Out o = run(44100, 48000, 60, 512, 480, 1, 40, 25); check(o.state == Follower::inStep && o.gaps == 0 && o.worst < .0004, "44.1 kHz on a 48 kHz card, ms", o.worst * 1000); }
    { const Out o = run(96000, 44100, -60, 1024, 441, 3, 40, 25); check(o.state == Follower::inStep && o.gaps == 0 && o.worst < .0006, "96 kHz on a 44.1 kHz card, ms", o.worst * 1000); }
    { const Out o = run(48000, 48000, 50, 256, 256, 0, 40, 25, 1000); check(o.noise < .004, "a clean 1 kHz comes through clean", o.noise); }

    {   // the leader stops for a second and goes on; another place meanwhile
        Feed* f = new Feed; Follower* w = new Follower; std::vector<float> a(256, .25f), L(256), R(256); w->lag = .03; bool silent = true, finite = true; double jump = 0, was = 0;
        for (int k = 0; k < 48000 * 8 / 256; k++) {
            const double t = k * 256 / 48000.0; const bool stop = t > 3 && t < 4;
            if (!stop) f->push(a.data(), a.data(), 256, t, 48000);
            if (k == 48000 * 6 / 256) w->lag = .05;
            w->pull(*f, L.data(), R.data(), 256, t + .001, 48000, [](int64_t) { return true; });
            for (float v : L) { finite = finite && std::isfinite(v); if (t > 3.4 && t < 4) silent = silent && v == 0; if (!(t > 2.9 && t < 3.4) && !(t > 5.99 && t < 6.01)) jump = std::max(jump, std::fabs((double)v - was)); was = v; }
        }
        check(finite && silent, "the leader stops: silence, not the same second again"); check(w->state == Follower::inStep && std::fabs(L[200] - .25f) < .001, "it finds its place again", L[200]);
        check(jump < .002, "and fades in", jump); delete f; delete w;
    }
    {   // lining up: three cards, echoes, noise, a microphone with a crystal of its own
        const double rate = 48000, micPpm = 80e-6, late[3] = {.021, .0333, .1475}; std::mt19937 g(3); std::normal_distribution<double> N(0, .0015);
        std::vector<float> rec((size_t)(rate * (kSlot * 4 + .5))); const std::vector<float> c = chirp(rate, .05);
        for (auto& v : rec) v = (float)N(g);
        for (int k = 0; k < 4; k++) for (double e : {0.0, .004, .0171}) {
            const double t0 = k * kSlot + late[k % 3] + e;
            for (size_t i = 0; i < rec.size(); i++) { const double t = i / rate * (1 + micPpm) - t0, p = t * rate; if (p >= 0 && p < c.size() - 1) { const size_t q = (size_t)p; rec[i] += (float)((e == 0 ? 1 : .7) * (c[q] + (c[q + 1] - c[q]) * (p - q))); } }
        }
        std::vector<double> loud; const std::vector<double> t = lineUp(rec, rate, 3, nullptr, &loud);
        check(t.size() == 3 && std::fabs(t[1] - .0123) < .0001 && std::fabs(t[2] - .1265) < .0001, "three cards: when each arrives, ms after the first", t.size() == 3 ? t[1] * 1000 : -1, t.size() == 3 ? t[2] * 1000 : -1);
        check(loud.size() == 3 && std::fabs(loud[0] - loud[1]) < .3 && std::fabs(loud[0] - loud[2]) < .3, "and how loud each arrives, dB", loud.size() == 3 ? loud[0] : 0, loud.size() == 3 ? loud[1] : 0);
        for (size_t i = (size_t)(kSlot * rate); i < (size_t)(2 * kSlot * rate); i++) rec[i] = -rec[i];   // the second one's cable the wrong way round
        std::vector<int> sign; lineUp(rec, rate, 3, nullptr, nullptr, &sign); check(sign == std::vector<int>{1, -1, 1}, "and which one pulls first where the others push", sign.size() == 3 ? sign[1] : 0);
        for (size_t i = (size_t)(kSlot * rate); i < (size_t)(2 * kSlot * rate); i++) rec[i] = (float)N(g);
        int which = -1; const bool none = lineUp(rec, rate, 3, &which).empty(); check(none && which == 1, "a card that is not heard is named", which);
    }
    {   // the three drivers of one speaker, each its part: the filter's own delay and missing notes are not theirs
        const double rate = 48000, late[3] = {.0100, .0095, .0104}, gain[3] = {1, .5, -.7}; const std::vector<al::dsp::Band> part = {{0, 400}, {400, 3000}, {3000, 0}};
        std::mt19937 g(5); std::normal_distribution<double> N(0, .0003); std::vector<float> rec((size_t)(rate * (kSlot * 4 + .5)));
        for (auto& v : rec) v = (float)N(g);
        for (int k = 0; k < 4; k++) {
            std::vector<float> c((size_t)(rate * .05), 0.f); for (float v : chirp(rate, .05)) c.push_back(v);
            c.resize(c.size() + 4800, 0.f); al::dsp::BandPass f; f.run(c.data(), (int)c.size(), part[(size_t)(k % 3)], rate);
            const size_t at = (size_t)std::llround((k * kSlot + late[k % 3]) * rate);
            for (size_t i = 2400; i < c.size(); i++) { rec[at + i - 2400] += (float)(gain[k % 3] * c[i]); rec[at + i - 2400 + 400] += (float)(.5 * gain[k % 3] * c[i]); }   // and a wall behind it
        }
        std::vector<double> db; std::vector<int> sign; const auto t = lineUp(rec, rate, 3, nullptr, &db, &sign, part);
        check(t.size() == 3 && std::fabs(t[1] + .0005) < .0001 && std::fabs(t[2] - .0004) < .0001, "woofer, mid and tweeter: when each arrives, ms after the woofer", t.size() == 3 ? t[1] * 1000 : -1, t.size() == 3 ? t[2] * 1000 : -1);
        check(db.size() == 3 && std::fabs(db[1] - db[0] + 6.02) < 1 && std::fabs(db[2] - db[0] + 3.1) < 1, "and how loud each is in its own part, dB", db.size() == 3 ? db[1] - db[0] : 0, db.size() == 3 ? db[2] - db[0] : 0);
        check(sign == std::vector<int>{1, 1, -1}, "and the tweeter with its cable the wrong way round", sign.size() == 3 ? sign[2] : 0);
        const auto plain = lineUp(rec, rate, 3, nullptr, &db, &sign); printf("     without knowing the parts: %s\n", plain.size() == 3 ? (std::to_string(plain[1] * 1000) + " " + std::to_string(plain[2] * 1000) + " ms, " + std::to_string(db[1] - db[0]) + " " + std::to_string(db[2] - db[0]) + " dB").c_str() : "one is not heard");
    }
    printf("%d failed\n", bad); return bad != 0;
}
