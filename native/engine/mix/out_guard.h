// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The output guard: the sound card gets silence when what Fortuan is about to play is plainly broken, not merely loud.
// It reads the mix before it is held at full scale (render.inc), on the device's thread, and never touches a sample while
// nothing is wrong. Exports, stems and bounces render elsewhere and never pass it.
// Three faults, each far outside anything a mix does on purpose:
//   Blast    32 samples past +24 dB within a tenth of a second (a filter or a plug-in blowing up)
//   Runaway  half of a whole half second past +9 dB (feedback that has grown into a howl); while a microphone or an
//            instrument is monitored, past -0.1 dB already (a howl through the room is held at full scale by the input)
//   Stuck    the output leaning more than 0.7 of full scale to one side for half a second (DC: a speaker pushed and held)
// It then fades to silence within 2 ms and holds it until release(): the button in the app, or the next Play.
// No look-ahead, so playing live is as quick as before; what comes before the trip is still held at full scale.
#pragma once
#include <atomic>
#include <cmath>

namespace al {
namespace np {

struct OutGuard {
    enum Why { Fine = 0, Blast, Runaway, Stuck };
    static constexpr float kBlast = 15.85f, kHot = 2.818f, kHotMic = 0.989f;   // +24 dB, +9 dB, -0.1 dB
    static constexpr int kBlastSamples = 32;
    std::atomic<bool> on{true};
    std::atomic<int> why{Fine};           // what it muted for; Fine = not muted
    std::atomic<uint32_t> trips{0};       // how often since the output opened
    void release() { wantRelease.store(true, std::memory_order_release); }
    bool muted() const { return why.load(std::memory_order_relaxed) != Fine; }
    static const char* name(int w) { return w == Blast ? "blast" : w == Runaway ? "runaway" : w == Stuck ? "stuck" : ""; }

    // the device's thread: L and R in place. Returns the gain the block ended on (1 = untouched, 0 = silent)
    float process(float* L, float* R, int n, double rate, bool mic = false) {
        const float hotAbove = mic ? kHotMic : kHot;
        if (wantRelease.exchange(false, std::memory_order_acquire) && muted()) { why.store(Fine, std::memory_order_relaxed); clear(); }
        const bool active = on.load(std::memory_order_relaxed);
        if (!active) { if (muted()) why.store(Fine, std::memory_order_relaxed); gain = 1; clear(); return 1; }
        if (rate != sr && rate > 0) { sr = rate; kDc = (float)(1 - std::exp(-6.283185307179586 * 5 / rate)); fade = (float)(1 / (0.002 * rate)); }
        const int blastSpan = (int)(0.1 * sr), hotSpan = (int)(0.5 * sr);
        int w = why.load(std::memory_order_relaxed);
        for (int i = 0; i < n; i++) {
            if (w == Fine) {
                const float l = std::isfinite(L[i]) ? L[i] : 0.f, r = std::isfinite(R[i]) ? R[i] : 0.f;   // broken numbers become silence further on
                const float a = std::fmax(std::fabs(l), std::fabs(r));
                if (a > kBlast && ++blasts >= kBlastSamples) w = Blast;
                if (++blastAt >= blastSpan) { blastAt = 0; blasts = 0; }
                if (a > hotAbove) hot++;
                if (++hotAt >= hotSpan) { if (w == Fine && hot * 2 > hotAt) w = Runaway; hotAt = 0; hot = 0; }
                // a 5 Hz low pass on each side: music swings around zero, a fault does not
                dcL += (clamp1(l) - dcL) * kDc; dcR += (clamp1(r) - dcR) * kDc;
                if (std::fabs(dcL) > 0.7f || std::fabs(dcR) > 0.7f) { if (++leaning >= hotSpan && w == Fine) w = Stuck; } else leaning = 0;
                if (w != Fine) { why.store(w, std::memory_order_relaxed); trips.fetch_add(1, std::memory_order_relaxed); }
            }
            if (w != Fine) gain = std::fmax(0.f, gain - fade);
            else if (gain < 1) gain = std::fmin(1.f, gain + fade);
            if (gain < 1) {
                L[i] = std::isfinite(L[i]) ? clamp1(L[i]) * gain : 0.f;
                R[i] = std::isfinite(R[i]) ? clamp1(R[i]) * gain : 0.f;
            }
        }
        return gain;
    }

private:
    static float clamp1(float x) { return x > 1 ? 1.f : x < -1 ? -1.f : x; }
    void clear() { blasts = blastAt = hot = hotAt = leaning = 0; dcL = dcR = 0; }
    std::atomic<bool> wantRelease{false};
    double sr = 0;
    float gain = 1, fade = 0.01f, kDc = 0, dcL = 0, dcR = 0;
    int blasts = 0, blastAt = 0, hot = 0, hotAt = 0, leaning = 0;
};

}  // namespace np
}  // namespace al
