// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// task NB (8 Dec 2026, lane N's 'NB still needs SQRD'): a band-limited read of a sample at a pitched-up speed, after the
// page's SQRD (task SQ3b part b): a Kaiser-windowed sinc (beta 7; 16 zero crossings = 32 taps, twice the page's 8, so the
// cut-off is sharper and less of the top is dulled), 1024 phases with the taps in between worked out in a straight line
// (the nearest phase alone left noise at -64 dB under a 15 kHz tone), the cut-off lowered in quarter-octave
// bands for faster reads (speed 1 to 4: cut-off 1/speed rounded down a band, 9 bands). Each phase's taps sum to 1 (no level change). A read at speed 1 or slower keeps the instrument's 4-point cubic (nothing folds back there).
// The table (1.2 MB) is built once, off the audio thread: every instrument that uses it calls sincBank() in its constructor.
#pragma once
#include "al_same.h"
#include <cmath>
#include <cstring>
#include <vector>
#include "quick_floor.h"

namespace al {
namespace dsp {

struct SincBank {
    static constexpr int ZC = 16, TAPS = 2 * ZC, PH = 1024, BANDS = 9;
    std::vector<float> t;   // [band][phase 0..PH][tap]
    SincBank() : t((size_t)BANDS * (PH + 1) * TAPS) {
        auto i0 = [](double x) { double s = 1, d = 1; for (int k = 1; k < 40; k++) { d *= (x / 2) / k; s += d * d; } return s; };
        const double beta = 7, ib = 1 / i0(beta), PI = 3.141592653589793;
        for (int b = 0; b < BANDS; b++) {
            const double fc = al::smath::exp2(-b / 4.0);
            for (int p = 0; p <= PH; p++) {
                const double f = (double)p / PH;
                float* row = &t[((size_t)b * (PH + 1) + p) * TAPS];
                double sum = 0, h[TAPS];
                for (int k = 0; k < TAPS; k++) {
                    const double d = (k - (ZC - 1)) - f;   // tap k reads sample i - (ZC - 1) + k; x = i + f
                    const double u = d / ZC, w = std::fabs(u) >= 1 ? 0 : i0(beta * std::sqrt(1 - u * u)) * ib;
                    const double a = PI * fc * d, s = std::fabs(a) < 1e-12 ? 1 : al::smath::sin(a) / a;
                    h[k] = fc * s * w; sum += h[k];
                }
                for (int k = 0; k < TAPS; k++) row[k] = (float)(h[k] / sum);
            }
        }
    }
    // the band for a read speed: 0 up to speed 1, then one band per quarter octave (rounded up), at most 4x
    static int band(double speed) {
        constexpr double top[BANDS - 1] = {1.0000001732868102, 1.1892073210766285, 1.4142138074376522, 1.681793121939944, 2.0000003465736205, 2.3784146421532575, 2.8284276148753045, 3.363586243879888};   // the fastest read of each: 2^(b / 4), and a hair
        int b = 0; while (b < BANDS - 1 && speed > top[b]) b++;
        return b;
    }
    // nearest phase for readers that use one row of taps
    const float* taps(int b, double frac) const {
        int p = (int)(frac * PH + .5); if (p < 0) p = 0; if (p > PH) p = PH;
        return &t[((size_t)b * (PH + 1) + p) * TAPS];
    }
    // the two phases around frac (0 to 1); w: how far from the first to the second. The second's taps follow the first's
    const float* taps(int b, double frac, float& w) const {
        const double at = frac * PH; int p = (int)at; if (p < 0) p = 0; if (p > PH - 1) p = PH - 1;
        w = (float)(at - p);
        return &t[((size_t)b * (PH + 1) + p) * TAPS];
    }
};

inline const SincBank& sincBank() { static const SincBank b; return b; }

// read at x with the band for |speed|; at(k) returns sample k (the caller's edges: zero, loop or reverse). Where samples 0
// to n - 1 stand in a row at `row` (at(k) is row[k] there), giving them makes a read four times as quick.
template <class At> inline double sincRead(const SincBank& sb, At&& at, double x, double speed, const float* row = nullptr, long n = 0) {
    const double fl = quickFloor(x); const long i = (long)fl;
    float w; const float* h = sb.taps(SincBank::band(std::fabs(speed)), x - fl, w), *g = h + SincBank::TAPS;
    if (const long from = i - (SincBank::ZC - 1); row && from >= 0 && from + SincBank::TAPS <= n) {
        using F4 = float __attribute__((vector_size(16)));
        F4 a{}, b{}, u, n1, v;
        for (int k = 0; k < SincBank::TAPS; k += 8) {
            std::memcpy(&u, h + k, 16); std::memcpy(&n1, g + k, 16); std::memcpy(&v, row + from + k, 16); a += (u + (n1 - u) * w) * v;
            std::memcpy(&u, h + k + 4, 16); std::memcpy(&n1, g + k + 4, 16); std::memcpy(&v, row + from + k + 4, 16); b += (u + (n1 - u) * w) * v;
        }
        a += b;
        return (double)a[0] + a[1] + a[2] + a[3];
    }
    double y = 0;
    for (int k = 0; k < SincBank::TAPS; k++) y += (h[k] + (g[k] - h[k]) * w) * at(i - (SincBank::ZC - 1) + k);
    return y;
}

}  // namespace dsp
}  // namespace al
