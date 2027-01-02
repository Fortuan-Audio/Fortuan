// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// key_delay.h with made-up rooms: known delays, two sample rates, noise, an echo louder than the first arrival, a quiet key, a voice.
#include "../common/cycle_use.h"
#include "../engine/mix/key_delay.h"
#include <cstdio>
#include <random>
using al::np::KeyDelay;
static int bad = 0;
static void check(bool ok, const char* w, const KeyDelay::Result& r) { bad += !ok; printf("%s %s  (%.2f ms, %.2f to %.2f, %d of %d, %s)\n", ok ? "ok  " : "FAIL", w, r.ms, r.lo, r.hi, r.found, r.played, r.why.c_str()); }
struct Room { double outR = 48000, inR = 48000, delayMs = 12, wayMs = 9, noise = .0005, click = .05, sound = .2, echo = 0, jitterMs = 0, bumpMs = 0, filterDelay = 0; int keys = 6, buf = 128; bool self = false, voice = false; };
// one clock: outputs heard wayMs after their callback, the microphone's samples handed over 7 ms late
static KeyDelay::Result run(const Room& o) {
    static KeyDelay K; std::mt19937 g(3); std::normal_distribution<float> no(0, 1); std::uniform_real_distribution<double> un(0, 1);
    const double S = .5 + o.keys * .6 + .5; const int64_t T0 = 5000000000LL; const double late = .007;
    K.arm(o.outR, o.inR, S, o.self, late * 1000, o.filterDelay);
    std::vector<double> keyAt; for (int k = 0; k < o.keys; k++) keyAt.push_back(.5 + k * .6 + un(g) * .01);
    std::vector<float> air((size_t)((S + o.filterDelay + 1) * o.inR));
    for (float& v : air) v = (float)(o.noise * no(g));
    if (o.voice) for (size_t i = 0; i < air.size(); i++) air[i] += (float)(.03 * std::sin(2 * M_PI * 180 * i / o.inR));
    std::vector<float> L((size_t)o.buf), R(L); size_t next = 0;
    for (double t = 0; t < S; t += o.buf / o.outR) {   // the sound starts exactly delayMs after the hit: the note is applied where that asks for it
        if (next < keyAt.size()) {
            const double start = keyAt[next] + (o.delayMs + ((int)(next % 3) - 1) * o.jitterMs - o.wayMs) * 1e-3, off = (start - t) * o.outR;
            if (off < o.buf) { K.note(T0 + (int64_t)((o.self ? keyAt[next] : start - .001) * 1e9), (int)std::lround(std::max(0.0, off))); next++; }
        }
        K.out(L.data(), R.data(), o.buf, T0 + (int64_t)(t * 1e9));
        for (int i = 0; i < o.buf; i++) if (L[i] != 0) for (int e = 0; e < (o.echo > 0 ? 2 : 1); e++) {   // into the air, a straight line between samples
            const double p = (t + i / o.outR + o.wayMs * 1e-3 + o.filterDelay + e * .004) * o.inR; const size_t a = (size_t)p; const double f = p - a, v = L[i] / .35 * o.sound * (e ? o.echo : 1) * o.inR / o.outR;
            if (a + 1 < air.size()) { air[a] += (float)(v * (1 - f)); air[a + 1] += (float)(v * f); }
        }
    }
    if (!o.self) for (double k : keyAt) for (int e = o.bumpMs > 0 ? 0 : 1; e < 2; e++) {   // a finger that lands (soft), then the key's hit
        const size_t a = (size_t)((k - (e ? 0 : o.bumpMs * 1e-3)) * o.inR); for (size_t i = 0; i < (size_t)(.004 * o.inR); i++) air[a + i] += (float)((e ? 1 : .12) * o.click * no(g) * std::exp(-(double)i / (.0012 * o.inR)));
    }
    for (size_t i = 0; i + 256 <= (size_t)((S + o.filterDelay) * o.inR) + 256; i += 256) { const float* x[1] = {air.data() + i}; K.in(x, 1, 256, T0 + (int64_t)((i / o.inR + late) * 1e9)); }
    K.disarm(); return K.measure();
}
int main() {
    auto near = [](const KeyDelay::Result& r, double ms, double by) { return r.ok && std::fabs(r.ms - ms) < by; };
    for (double d : {10.0, 14.3, 25.0, 60.0, 130.0}) { Room o; o.delayMs = d; const auto r = run(o); char w[60]; snprintf(w, sizeof w, "a key %.1f ms before its sound", d); check(near(r, d, .6) && r.found == 6, w, r); }
    { Room o; o.outR = 96000; o.inR = 44100; const auto r = run(o); check(near(r, 12, .6), "96 kHz out, a 44.1 kHz microphone", r); }
    { Room o; o.echo = 1.6; const auto r = run(o); check(near(r, 12, .6), "an echo louder than the first arrival", r); }
    { Room o; o.bumpMs = 8; o.delayMs = 20; const auto r = run(o); check(near(r, 20, .6), "the finger lands 8 ms before the key's hit", r); }
    { Room o; o.voice = true; o.noise = .002; const auto r = run(o); check(near(r, 12, .8), "a low hum and noise", r); }
    { Room o; o.jitterMs = 2; o.delayMs = 15; const auto r = run(o); check(near(r, 15, .7) && r.hi - r.lo > 3, "uneven keys: the middle, and how far apart", r); }
    { Room o; o.self = true; o.delayMs = 11; const auto r = run(o); check(near(r, 11, .3) && r.found == 6, "by itself, through a cable", r); }
    for (bool self : {false, true}) {
        Room o; o.self = self; o.filterDelay = .72;
        const auto r = run(o);
        check(near(r, 732, .6) && r.found == 6, self ? "long filter through a cable" : "long filter, with the key heard by the microphone", r);
    }
    { Room o; o.click = 0; const auto r = run(o); check(!r.ok && r.why == "nohits", "keys that cannot be heard are said so", r); }
    { Room o; o.sound = 0; const auto r = run(o); check(!r.ok && r.why == "nosound", "a sound that cannot be heard too", r); }
    { Room o; o.sound = o.click = o.noise = 0; const auto r = run(o); check(!r.ok && r.why == "silent", "a silent microphone", r); }
    { Room o; o.keys = 0; const auto r = run(o); check(!r.ok && r.why == "nokeys", "nothing played", r); }
    {   // how much of a buffer's time the card gives us (cycle_use.h), four times a second
        al::CycleUse c; int64_t t = 0; auto go = [&](double sec, bool want, double busy, uint64_t drops, bool quiet = true) { double u = 1; for (int i = 0; i < sec * 4; i++) u = c.next(t += al::CycleUse::SEC / 4, want, busy, drops, quiet); return u; };
        auto say = [](bool ok, const char* w) { bad += !ok; printf("%s cycle: %s\n", ok ? "ok  " : "FAIL", w); };
        say(go(10, false, .1, 0) == 1, "nobody plays: all of the time"); say(go(60, true, .1, 0, false) == 1, "somebody plays, but something sounds: it waits"); say(go(.25, true, .1, 0) == .5, "in the first quiet moment: half");
        say(go(.5, true, .1, 1) == .5 && go(5, true, .1, 1) == .5, "the change's own skip is no dropout"); say(go(5, true, .6, 1, false) == .5, "a heavier song that sounds: nothing changes in the middle of it");
        say(go(.25, true, .3, 1) == 1, "it stops: what it needs"); say(go(60, true, .1, 1) == .5, "light again: half again");
        say(go(9, true, .1, 2, false) == .5, "one dropout while it sounds: not a second click for it"); say(go(.25, true, .1, 3, false) == 1, "a second one: all of the time, at once");
        say(go(115, true, .1, 3) == 1 && go(8, true, .1, 3) == .5, "after two minutes once more");
        go(2, true, .1, 3); say(go(.25, true, .1, 4) == 1 && go(230, true, .1, 4) == 1 && go(12, true, .1, 4) == .5, "a dropout, then quiet: four minutes");
        go(2, true, .1, 4); say(go(.25, true, .1, 9) == 1 && go(9999, true, .1, 9) == 1, "the third time: no more on this card");
        c.reset(); say(go(1, true, .1, 7) == .5, "a new card starts anew, whatever its count says"); go(3, true, .1, 7); say(go(1, true, .1, 0) == .5, "a count that was set back is no dropout");
        go(3, false, .1, 0); say(c.use == 1, "nobody plays any more: all of the time");
    }
    printf("%d failed\n", bad); return bad != 0;
}
