// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// One moment of sound that stands still, as the picture of a stopped film does (docs/native-ui/stand-still.md).
// The moment's spectrum is read from a third of a second of sound. Every peak in it becomes a tone that goes round a whole number of
// times in the loop, so the loop has no seam and nothing in it swells: one inverse transform makes it. A chord is as clear as it was;
// what has no pitch becomes as many close tones as it has peaks and stays a rustle. Not for the sound thread: about 20 ms of work.
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

#include "al_fft.h"

namespace al::dsp {

struct HeldSound { std::vector<float> L, R; };  // goes round

// l, r: n samples each; at: the moment, a place in them. Empty = silence there
inline HeldSound holdSound(const float* l, const float* r, size_t n, double rate, size_t at) {
    HeldSound h;
    size_t N = 1; while (N < rate * 0.3) N <<= 1;
    if (n < 64 || !(rate > 0)) return h;
    RealFft<double> fft(N);
    using Cpx = std::complex<double>;
    const size_t B = fft.bins();
    std::vector<double> w(N), x(N);
    double sum = 0;
    for (size_t i = 0; i < N; i++) { const double p = 2 * 3.14159265358979323846 * (double)i / (double)N; w[i] = .42 - .5 * std::cos(p) + .08 * std::cos(2 * p); sum += w[i]; }
    auto read = [&](const float* s, long from, size_t len, std::vector<Cpx>& X) {   // the len samples in the middle of a frame
        const size_t step = N / len;
        for (size_t i = 0; i < N; i++) { const long q = from + (long)i; x[i] = i < len && q >= 0 && q < (long)n ? s[q] * w[i * step] : 0; }
        fft.forward(x.data(), X.data());
    };
    std::vector<Cpx> a(B), b(B), c(B), d(B);
    // just before, around or just after the moment: where the sound changes least, so a chord that comes or goes is not mixed in
    long best = 0; double least = 1e300;
    for (const double k : {.5, .25, 0., .75, 1.}) {
        const long from = (long)at - (long)(k * (double)N);
        if (from < 0 || from + (long)N > (long)n) continue;
        read(l, from, N / 2, a); read(r, from, N / 2, b); read(l, from + (long)N / 2, N / 2, c); read(r, from + (long)N / 2, N / 2, d);
        double diff = 0, all = 0;
        for (size_t i = 1; i < B; i++) {
            const double u = std::sqrt(std::norm(a[i]) + std::norm(b[i])), v = std::sqrt(std::norm(c[i]) + std::norm(d[i]));
            diff += std::fabs(u - v); all += u + v;
        }
        const double s = all > 0 ? diff / all + std::fabs(k - .5) * .1 : 1e200;
        if (s < least) { least = s; best = from; }
    }
    if (least > 1e100) best = std::max(0L, std::min((long)at - (long)N / 2, (long)n - (long)N));
    read(l, best, N, a); read(r, best, N, b);
    const size_t M = N * 16;   // the loop: 5 s and more
    std::vector<Cpx> A(M / 2 + 1), C(M / 2 + 1);
    std::vector<double> m(B);
    double top = 0;
    for (size_t i = 0; i < B; i++) { m[i] = std::norm(a[i]) + std::norm(b[i]); top = std::max(top, m[i]); }
    if (top < 1e-6) return h;
    bool any = false;
    for (size_t i = 2; i + 2 < B; i++) {
        if (!(m[i] > m[i - 1] && m[i] >= m[i + 1]) || m[i] < top * 1e-10) continue;
        // between the bins: a parabola through the three levels (the window's peak is one, near enough)
        const double y0 = std::log(m[i - 1] + 1e-30), y1 = std::log(m[i]), y2 = std::log(m[i + 1] + 1e-30), q = y0 - 2 * y1 + y2;
        const double off = q < 0 ? std::clamp(.5 * (y0 - y2) / q, -.5, .5) : 0, up = std::exp(-.125 * (y0 - y2) * off);   // amplitude at the top of it
        const size_t k = (size_t)std::llround(((double)i + off) * (double)M / (double)N);
        if (k < 1 || k >= M / 2) continue;
        A[k] += a[i] * up; C[k] += b[i] * up; any = true;
    }
    if (!any) return h;
    RealFft<double> big(M);
    std::vector<double> o(M);
    // as loud as the moment was: peaks leave out what lies between them
    double was = 0, now = 0, ww = 0;
    for (size_t i = 0; i < B; i++) was += m[i];
    for (size_t i = 0; i < N; i++) ww += w[i] * w[i];
    for (size_t k = 0; k < A.size(); k++) now += std::norm(A[k]) + std::norm(C[k]);
    const double g = (double)M / sum * std::min(2.0, std::sqrt(was / ((double)N * ww) / std::max(1e-30, now / (sum * sum))));
    auto make = [&](std::vector<Cpx>& S, std::vector<float>& out) { big.inverse(S.data(), o.data()); out.resize(M); for (size_t i = 0; i < M; i++) out[i] = (float)(o[i] * g); };
    make(A, h.L); make(C, h.R);
    return h;
}

}  // namespace al::dsp
