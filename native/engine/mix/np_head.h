// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The sound you match by ear for headphone correction (dsp/al_headfit.h): noise a third of an octave wide at 1 kHz, then at the band
// asked for, over and over. It stands in place of the song, before the corrections.
//
//   {"cmd":"headtone","on":true,"band":0..9,"gain":-30..30,"db":-60..-20}: db is the 1 kHz band's RMS, gain the other's over it.
//     Sent again while it plays, band and gain change without a break. "on":false ends it.
//
// The device's thread neither locks nor allocates: the sounds are made once, before it starts.
#pragma once
#include "../../dsp/al_headfit.h"
#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

namespace al {
namespace np {

struct HeadTone {
    // the command thread
    void start(double rate, int b, double gain, double db) {
        band.store(std::clamp(b, 0, head::kBands - 1)); lift.store((float)std::pow(10.0, std::clamp(gain, -30.0, 30.0) / 20)); level.store((float)std::pow(10.0, std::clamp(db, -60.0, -20.0) / 20));
        if (run.load() && rate == made) return;
        stop(); if (!(rate > 0)) return; if (rate != made) make(rate); at = 0; run.store(true);
    }
    void stop() { run.store(false); while (busy.load()) std::this_thread::yield(); }
    bool on() const { return run.load(std::memory_order_relaxed); }

    // the device's thread
    void out(float* const* x, int channels, int n, double rate) {
        if (!run.load(std::memory_order_relaxed)) return;
        busy.store(true);
        if (run.load()) {
            const size_t len = sound[0].size(), gap = len / 3, half = len + gap;
            const float ref = level.load(std::memory_order_relaxed), test = ref * lift.load(std::memory_order_relaxed);
            const int b = band.load(std::memory_order_relaxed);
            for (int i = 0; i < n; ++i) {
                const bool second = at >= half; const size_t p = second ? at - half : at;
                const float v = rate == made && p < len ? std::clamp(sound[(size_t)(second ? b : head::kRef)][p] * (second ? test : ref), -0.9f, 0.9f) : 0.f;
                for (int c = 0; c < channels; ++c) x[c][i] = v;
                if (++at >= 2 * half + gap) at = 0;
            }
        }
        busy.store(false);
    }

private:
    void make(double rate) {
        const size_t len = (size_t)(0.6 * rate), ramp = (size_t)(0.03 * rate);
        for (int b = 0; b < head::kBands; ++b) {
            std::vector<float>& s = sound[(size_t)b]; s.assign(len, 0.f);
            const double lo = head::kHz[b] * std::pow(2.0, -1.0 / 6), hi = head::kHz[b] * std::pow(2.0, 1.0 / 6); constexpr int K = 32; uint32_t r = 2463534242u + (uint32_t)b;
            for (int k = 0; k < K; ++k) {   // tones close together with chance phases: noise that is only as wide as the band
                r ^= r << 13; r ^= r >> 17; r ^= r << 5;
                const double w = 6.283185307179586 * (lo + (hi - lo) * (k + 0.5) / K) / rate, ph = 6.283185307179586 * (r / 4294967296.0);
                const std::complex<double> step = std::polar(1.0, w); std::complex<double> z = std::polar(1.0, ph);
                for (size_t i = 0; i < len; ++i) s[i] += (float)z.imag(), z *= step;
            }
            double e = 0; for (float v : s) e += v * v; const float k = (float)(1 / std::sqrt(std::max(1e-12, e / len)));
            for (size_t i = 0; i < len; ++i) { const size_t edge = std::min(i, len - 1 - i); s[i] *= k * (edge < ramp ? (float)(0.5 - 0.5 * std::cos(3.141592653589793 * edge / ramp)) : 1.f); }
        }
        made = rate;
    }
    std::atomic<bool> run{false}, busy{false}; std::atomic<int> band{0}; std::atomic<float> lift{1}, level{0.03f};
    std::vector<float> sound[head::kBands]; double made = 0; size_t at = 0;
};

}  // namespace np
}  // namespace al
