// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The output guard (engine/mix/out_guard.h): what it must mute, what it must never touch.
#include "../engine/mix/out_guard.h"
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <vector>

using al::np::OutGuard;
static int failed = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) failed++; }
static constexpr double SR = 48000;

// runs `secs` of sig through a guard in blocks of 128; same = not one sample changed; late = loudest sample from 10 ms after the trip
struct Run { bool same = true; int why = 0; double tripAt = -1; float after = 0; };
static Run run(OutGuard& g, double secs, const std::function<float(int, int)>& sig) {
    Run res; float L[128], R[128], was[2][128]; long long at = 0;
    for (long long n = (long long)(secs * SR); at < n; at += 128) {
        for (int i = 0; i < 128; i++) { L[i] = sig((int)(at + i), 0); R[i] = sig((int)(at + i), 1); }
        std::memcpy(was[0], L, sizeof L); std::memcpy(was[1], R, sizeof R);
        g.process(L, R, 128, SR);
        if (std::memcmp(was[0], L, sizeof L) || std::memcmp(was[1], R, sizeof R)) res.same = false;
        if (g.muted() && res.tripAt < 0) res.tripAt = (double)at / SR;
        if (res.tripAt >= 0 && (double)at / SR > res.tripAt + 0.01) for (int i = 0; i < 128; i++) res.after = std::fmax(res.after, std::fmax(std::fabs(L[i]), std::fabs(R[i])));
    }
    res.why = g.why.load(); return res;
}
static float sine(int i, double hz, float a) { return a * (float)std::sin(6.283185307179586 * hz * i / SR); }

int main() {
    std::mt19937 rnd(1); std::uniform_real_distribution<float> u(-1, 1);
    { OutGuard g; Run r = run(g, 4, [](int i, int) { return sine(i, 30, 0.999f) ; }); check(r.same && !r.why, "a full-scale 30 Hz bass passes untouched"); }
    { OutGuard g; Run r = run(g, 4, [](int i, int) { return std::fmax(-1.f, std::fmin(1.f, sine(i, 55, 4.f))); }); check(r.same && !r.why, "a hard-clipped bass held at full scale passes untouched"); }
    { OutGuard g; Run r = run(g, 4, [&](int, int) { return u(rnd) * 1.6f; }); check(r.same && !r.why, "a mix 4 dB too hot passes (it is only clipped)"); }
    { OutGuard g; Run r = run(g, 2, [](int i, int) { return i % 4800 < 20 ? 30.f : sine(i, 200, 0.5f); }); check(r.same && !r.why, "short spikes, fewer than 32 in a tenth of a second, pass"); }
    { OutGuard g; Run r = run(g, 1, [](int i, int) { return i < 100 ? NAN : sine(i, 200, 0.5f); }); check(!r.why, "a few broken numbers do not mute"); }
    { OutGuard g; Run r = run(g, 1, [](int i, int) { return i > 4800 ? sine(i, 3000, 100.f) : sine(i, 200, 0.5f); });
      check(r.why == OutGuard::Blast && r.tripAt < 0.11 && r.after == 0, "a filter blowing up (+40 dB) is muted within milliseconds"); }
    { OutGuard g; Run r = run(g, 2, [](int i, int) { return sine(i, 1000, 0.01f * (float)std::exp(i / SR * 8)); });
      check(r.why == OutGuard::Runaway || r.why == OutGuard::Blast, "a growing howl is muted"); check(r.after == 0, "and stays silent"); }
    { OutGuard g; Run r = run(g, 2, [](int i, int) { return sine(i, 1000, 8.f); }); check(r.why == OutGuard::Runaway && r.tripAt <= 0.51 && r.after == 0, "a sustained howl +18 dB is muted after half a second"); }
    { OutGuard g; Run r = run(g, 2, [](int i, int) { return sine(i, 1000, 8.f); }); (void)r;
      OutGuard m; float L[128], R[128]; for (int k = 0; k < 375; k++) { for (int i = 0; i < 128; i++) L[i] = R[i] = std::fmax(-1.f, std::fmin(1.f, sine(k * 128 + i, 900, 20.f))); m.process(L, R, 128, SR, true); }
      check(m.why.load() == OutGuard::Runaway, "a howl held at full scale while monitoring is muted"); }
    { OutGuard g; Run r = run(g, 2, [](int, int) { return 0.95f; }); check(r.why == OutGuard::Stuck && r.after == 0, "an output stuck to one side is muted"); }
    { OutGuard g; run(g, 1, [](int i, int) { return sine(i, 1000, 100.f); }); g.release();
      Run r = run(g, 1, [](int i, int) { return sine(i, 200, 0.5f); }); check(!r.why, "release() lets the sound back");
      float L[256], R[256]; for (int i = 0; i < 256; i++) L[i] = R[i] = sine(i, 200, 0.5f); g.process(L, R, 256, SR); check(L[200] == sine(200, 200, 0.5f), "and then untouched again"); }
    { OutGuard g; g.on = false; Run r = run(g, 1, [](int i, int) { return sine(i, 1000, 100.f); }); check(r.same && !r.why, "switched off it touches nothing"); }
    std::printf("%d failed\n", failed); return failed ? 1 : 0;
}
