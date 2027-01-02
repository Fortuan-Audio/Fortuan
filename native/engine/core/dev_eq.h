// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The Pro EQ ('eq', mkEQ2 in index.html) on the engine core's interface (task NB-N3e; SND-4 port, task NB run 34).
//
// Since SND-4 (v0.449, lane L) every band stage is a matched second-order filter (sndEqCore in index.html): the
// analog bell, shelf or cut with its poles matched (e^(sT)) and the magnitude matched at DC, at the centre and at
// Nyquist, so a 12 to 18 kHz bell no longer droops; pass filters are true Butterworth stages (the handle is the -3 dB
// point at 12, 24, 36 and 48 dB). Written fresh here in double precision (the user's N5/N6: it must work and sound
// good, no bit matching with the web version); a stage's coefficients glide over one block when they change.
//   stereo placement:  in -> [band stages ...] -> out gain
//   mid/side (any band placed on M or S): mid = (L + R) / 2, side = (L - R) / 2, each through its bands' stages,
//       L = mid + side, R = mid - side -> out gain
//   a band's stages: 1, a pass filter 1 per 12 dB/oct of slope, a tilt 2 shelves; a soloed band alone, as one
//   band-pass; bells and shelves at 0 dB are left out until they are first used (mkEQ2's `keep`), so the chain is
//   rebuilt only when its shape changes; at most 64 stages per chain (SNDEQ_N).
//   out gain = 10^((out + auto) / 20); auto (the 'auto' switch) from the stages' response at 48 points.
// Dynamic bands (task NB FX run 53, lane L's SND-5a): a band with 'dyn' (bell, shelf or tilt) measures its own band
// with a band-pass detector (constant 0 dB peak, Q at least 0.5) on the chain's input, or on the sidechain key when lane
// K's row (f.p.sc.src) names a track; mean square smoothed with 4 ms, level = 10 log10 + 3 dB; the move is
// range * clamp((level - threshold) / 8, 0, 1), approached once per block with the old 30 ms steps (fast 0.55 / slow
// 0.18 per 30 ms), added to the band's gain; the stage's coefficients glide over the block. Playback = bounce.
// Linear phase (task NB FX run 54, lane L's SND-5b, f.p.lin): the magnitude of a chain's stages (dynamic moves included)
// at 2049 points, as a zero-phase spectrum, becomes a symmetric 3841-tap FIR (Hann window, centre 1920), run by uniform
// partitioned FFT convolution in 128-frame partitions behind a 128-frame FIFO: exactly 2048 frames late at any rate and
// any call size, which addedLatency tells the graph (delay compensation). A changed shape is
// redesigned at most every 3 partitions and crossfaded over one partition; switching the mode fades the old path out
// over 128 frames (and the FIR's input in), so the switch does not click.
// Spectral bands (2 Jan 2027): a dynamic bell or shelf with 'spec' does not move as a whole. Its move (same detector, same
// Range and Threshold) goes only into the frequencies that stick out of their surroundings inside the band, measured on the
// key when there is one: SpecStage after the chain, one window (2048 frames at 48 kHz) late, which addedLatency tells.
#pragma once
#include <memory>
#include <algorithm>
#include <cmath>
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>
#include "../../dsp/al_biquad.h"
#include "../../dsp/al_fft.h"
#include "../../dsp/al_mix.h"
#include "dev_stft.h"
#include "device.h"
#include "eqs_spec.h"   // task EQS S1: the live spectrum (pre and post) for the page's display

namespace al {
namespace eq {

struct Band { bool on = false, dyn = false, solo = false, spec = false; std::string t, pl; double f = 1000, g = 0, q = 1, sl = 12; };
// one matched stage: type t (0 peaking, 1 lowshelf, 2 highshelf, 3 lowpass, 4 highpass, 5 bandpass, 6 notch, 7 allpass)
struct Matched {
    double c[5] = {1, 0, 0, 0, 0};   // b0 b1 b2 a1 a2 (a0 = 1)
    double nt[5] = {1, 0, 0, 0, 0};
    double kt = -1, kf = 0, kg = 0, kq = 0;
    double z[2][2] = {{0, 0}, {0, 0}};
    bool fresh = true, ramp = false;

    static void coef(int t, double fs, double f, double q, double g, double* o) {
        const double PI = 3.14159265358979323846;
        f = std::min(std::max(f, 5.0), fs * .49); q = std::max(q, .05);
        const double W = 2 * PI * f / fs, A = std::pow(10.0, (t <= 2 ? g : 0) / 40);
        double n2, n1, n0, d2, d1, d0;
        switch (t) {
            case 1: { const double r = std::sqrt(A) / .70710678118654752; n2 = A; n1 = A * r; n0 = A * A; d2 = A; d1 = r; d0 = 1; break; }
            case 2: { const double r = std::sqrt(A) / .70710678118654752; n2 = A * A; n1 = A * r; n0 = A; d2 = 1; d1 = r; d0 = A; break; }
            case 3: n2 = 0; n1 = 0; n0 = 1; d2 = 1; d1 = 1 / q; d0 = 1; break;
            case 4: n2 = 1; n1 = 0; n0 = 0; d2 = 1; d1 = 1 / q; d0 = 1; break;
            case 5: n2 = 0; n1 = 1 / q; n0 = 0; d2 = 1; d1 = 1 / q; d0 = 1; break;
            case 6: n2 = 1; n1 = 0; n0 = 1; d2 = 1; d1 = 1 / q; d0 = 1; break;
            case 7: n2 = 1; n1 = -1 / q; n0 = 1; d2 = 1; d1 = 1 / q; d0 = 1; break;
            default: n2 = 1; n1 = A / q; n0 = 1; d2 = 1; d1 = 1 / (A * q); d0 = 1;
        }
        const double wp = std::sqrt(d0 / d2), zz = d1 / (2 * std::sqrt(d0 * d2)), th = wp * W;
        double a1, a2;
        if (zz < 1) { const double e = std::exp(-zz * th); a1 = -2 * e * std::cos(th * std::sqrt(1 - zz * zz)); a2 = e * e; }
        else { const double sq = std::sqrt(zz * zz - 1), r1 = std::exp(-th * (zz - sq)), r2 = std::exp(-th * (zz + sq)); a1 = -(r1 + r2); a2 = r1 * r2; }
        auto mag2 = [&](double w) { const double w2 = w * w, nr = n0 - n2 * w2, ni = n1 * w, dr = d0 - d2 * w2, di = d1 * w; return (nr * nr + ni * ni) / (dr * dr + di * di); };
        const double M0 = mag2(0), M1 = mag2(1), M2 = mag2(PI / W), Ad0 = (1 + a1 + a2) * (1 + a1 + a2), Ad1 = (1 - a1 + a2) * (1 - a1 + a2), Ad2 = -4 * a2;
        const double sn = std::sin(W / 2), p1 = sn * sn, p0 = 1 - p1, p2 = 4 * p0 * p1, Dw = Ad0 * p0 + Ad1 * p1 + Ad2 * p2;
        const double A0 = M0 * Ad0, A1 = M2 * Ad1, A2 = (M1 * Dw - A0 * p0 - A1 * p1) / p2;
        const double R0 = std::sqrt(A0 > 0 ? A0 : 0), R1 = std::sqrt(A1 > 0 ? A1 : 0), S = (R0 + R1) / 2, disc = S * S + A2, c0 = (S + std::sqrt(disc > 0 ? disc : 0)) / 2;
        o[0] = c0; o[1] = (R0 - R1) / 2; o[2] = S - c0; o[3] = a1; o[4] = a2;
    }
    // Butterworth stage k (0-based) of n biquads (order 2n): its Q, the highest last
    static double butter(int k, int n) { return 1 / (2 * std::cos(3.14159265358979323846 * (2 * k + 1) / (4 * n))); }

    void set(int t, double fs, double f, double q, double g) {
        if (t == kt && f == kf && g == kg && q == kq) return;
        kt = t; kf = f; kg = g; kq = q;
        coef(t, fs, f, q, g, nt);
        if (fresh) { std::copy(nt, nt + 5, c); fresh = false; ramp = false; } else ramp = true;
    }
    double mag(double fs, double fr) const {   // linear magnitude of the target coefficients
        const double w = 2 * 3.14159265358979323846 * fr / fs, c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2 * w), s2 = std::sin(2 * w);
        const double nr = nt[0] + nt[1] * c1 + nt[2] * c2, ni = -(nt[1] * s1 + nt[2] * s2), dr = 1 + nt[3] * c1 + nt[4] * c2, di = -(nt[3] * s1 + nt[4] * s2);
        return std::sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
    }
    // in place on y[0..chans), n samples; a change of coefficients glides over the block (no click)
    void run(float* const* y, int chans, int n) {
        double d[5] = {0, 0, 0, 0, 0};
        if (ramp) for (int m = 0; m < 5; m++) d[m] = (nt[m] - c[m]) / n;
        for (int ch = 0; ch < chans; ch++) {
            double z1 = z[ch][0], z2 = z[ch][1], b0 = c[0], b1 = c[1], b2 = c[2], a1 = c[3], a2 = c[4];
            float* v = y[ch];
            for (int j = 0; j < n; j++) {
                if (ramp) { b0 += d[0]; b1 += d[1]; b2 += d[2]; a1 += d[3]; a2 += d[4]; }
                const double x = v[j], o = b0 * x + z1;
                z1 = b1 * x - a1 * o + z2; z2 = b2 * x - a2 * o;
                v[j] = (float)o;
            }
            if (!(z1 > -1e30 && z1 < 1e30) || !(z2 > -1e30 && z2 < 1e30)) z1 = z2 = 0;   // NaN or runaway: start clean
            if (z1 < 1e-30 && z1 > -1e-30) z1 = 0;
            if (z2 < 1e-30 && z2 > -1e-30) z2 = 0;
            z[ch][0] = z1; z[ch][1] = z2;
        }
        if (ramp) { std::copy(nt, nt + 5, c); ramp = false; }
    }
};
struct Stage { int bi, k, n; char ch; std::unique_ptr<Matched> q; int t = 0; double f = 1000, qq = 1, g = 0; bool dyn = false;
    std::vector<double> lm; double lk[4] = {-1, 0, 0, 0}; };   // lm: log magnitude at LinFir's points (linear phase)
// one dynamic band's detector (per chain: stereo, mid or side)
struct Det {
    int bi = 0; char ch = 't'; double dr = -6, th = -24, f = 1000, q = 1;
    double bf = -1, bq = -1, b0 = 0, a1 = 0, a2 = 0, z[2][2] = {{0, 0}, {0, 0}}, ms = 0, nv = 0;
    void block(const float* x0, const float* x1, int n, double sr) {   // x1 null: one channel
        if (f != bf || q != bq) {
            bf = f; bq = q;
            const double ff = std::min(std::max(f, 20.0), sr * .49), qq = std::max(q, .5);
            const auto bp = dsp::Biquad::bandpass(ff, qq, sr); b0 = bp.b0; a1 = bp.a1; a2 = bp.a2;
        }
        const double ce = 1 - std::exp(-1 / (.004 * sr));
        const int nc = x1 ? 2 : 1;
        double m = ms;
        for (int j = 0; j < n; j++) {
            double acc = 0;
            for (int c = 0; c < nc; c++) {
                const double x = (c ? x1 : x0)[j], v = b0 * x + z[c][0];
                z[c][0] = -a1 * v + z[c][1]; z[c][1] = -b0 * x - a2 * v; acc += v * v;
            }
            m += (acc / nc - m) * ce;
        }
        if (!(m >= 0 && m < 1e30)) { m = 0; for (auto& r : z) r[0] = r[1] = 0; }
        if (m < 1e-30) m = 0;
        ms = m;
        for (auto& r : z) for (double& v : r) if (v < 1e-30 && v > -1e-30) v = 0;
        const double fa = 1 - std::exp(std::log(.45) * n / (.03 * sr)), sl = 1 - std::exp(std::log(.82) * n / (.03 * sr));
        const double lv = 4.342944819032518 * std::log(m + 1e-12) + 3, u = (lv - th) / 8, tg = dr * (u < 0 ? 0 : u > 1 ? 1 : u);
        const bool fast = (tg < nv) == (dr < 0);
        nv += (tg - nv) * (fast ? fa : sl);
        if (!std::isfinite(nv)) nv = 0;
    }
};

// one chain's linear-phase FIR (up to two channels)
struct LinFir {
    static constexpr int B = 128, F = 2 * B, N = 4096, NB = N / 2 + 1, C = N / 2 - B, TAPS = 2 * C + 1, P = (TAPS + B - 1) / B;
    dsp::ComplexFft<double> fb, fn;
    std::vector<double> hr, hi, pr, pi, xr[2], xi[2], re, im, r2, i2, sre, sim;
    std::vector<double> lm;     // the chain's summed log magnitude, NB points
    double pv[2][B]; float inb[2][B], outb[2][B];
    int pos = 0, idx = 0, since = 9, nst = -1; bool has = false, xf = false, dirty = true;
    LinFir() {
        fb.init(F); fn.init(N);
        hr.assign(P * F, 0); hi = hr; pr = hr; pi = hr; for (int c = 0; c < 2; c++) { xr[c] = hr; xi[c] = hr; }
        re.assign(F, 0); im = re; r2 = re; i2 = re; sre.assign(N, 0); sim = sre; lm.assign(NB, 0);
        clear();
    }
    void clear() {
        for (int c = 0; c < 2; c++) { std::fill(xr[c].begin(), xr[c].end(), 0.0); std::fill(xi[c].begin(), xi[c].end(), 0.0);
            std::fill(pv[c], pv[c] + B, 0.0); std::fill(inb[c], inb[c] + B, 0.f); std::fill(outb[c], outb[c] + B, 0.f); }
        pos = 0; idx = 0; has = false; xf = false; dirty = true; since = 9;
    }
    // zero-phase spectrum -> symmetric FIR around tap C -> partition spectra; the old ones kept for a crossfade
    void design() {
        if (has) { pr = hr; pi = hi; xf = true; }
        for (int j = 0; j < NB; j++) { const double v = std::exp(std::min(lm[j], 230.0)); sre[j] = v; if (j > 0 && j < N / 2) sre[N - j] = v; }
        std::fill(sim.begin(), sim.end(), 0.0);
        fn.run(sre.data(), sim.data(), true);
        for (int p = 0; p < P; p++) {
            std::fill(re.begin(), re.end(), 0.0); std::fill(im.begin(), im.end(), 0.0);
            for (int k = 0; k < B; k++) {
                const int t = p * B + k; if (t >= TAPS) break;
                const double w = .5 * (1 + std::cos(3.14159265358979323846 * (t - C) / (C + 1)));
                re[k] = sre[((t - C) % N + N) % N] * w;
            }
            fb.run(re.data(), im.data(), false);
            std::copy(re.begin(), re.end(), hr.begin() + p * F); std::copy(im.begin(), im.end(), hi.begin() + p * F);
        }
        has = true; dirty = false; since = 0;
    }
    void conv(int c, const float* x, float* y) {
        for (int k = 0; k < B; k++) { re[k] = pv[c][k]; re[B + k] = x[k]; pv[c][k] = x[k]; im[k] = im[B + k] = 0; }
        fb.run(re.data(), im.data(), false);
        std::copy(re.begin(), re.end(), xr[c].begin() + pos * F); std::copy(im.begin(), im.end(), xi[c].begin() + pos * F);
        auto one = [&](const std::vector<double>& HR, const std::vector<double>& HI, std::vector<double>& R, std::vector<double>& I) {
            std::fill(R.begin(), R.end(), 0.0); std::fill(I.begin(), I.end(), 0.0);
            const double *XR = xr[c].data(), *XI = xi[c].data();
            for (int p = 0; p < P; p++) {
                const int sl = ((pos - p + P) % P) * F, hb = p * F;
                for (int k = 0; k < F; k++) { const double a = XR[sl + k], b = XI[sl + k], cr = HR[hb + k], ci = HI[hb + k]; R[k] += a * cr - b * ci; I[k] += a * ci + b * cr; }
            }
            fb.run(R.data(), I.data(), true);
        };
        // the conv spectra share re/im: the input block's spectrum is already stored in xr/xi
        one(hr, hi, re, im);
        if (xf) { one(pr, pi, r2, i2); for (int k = 0; k < B; k++) { const double u = (k + .5) / B; y[k] = (float)(re[B + k] * u + r2[B + k] * (1 - u)); } }
        else for (int k = 0; k < B; k++) y[k] = (float)re[B + k];
        for (int k = 0; k < B; k++) if (!std::isfinite(y[k])) { y[k] = 0; }
    }
    void partition(int chans) {
        if (!has || (dirty && since >= 3)) design(); else since++;
        for (int c = 0; c < chans; c++) conv(c, inb[c], outb[c]);
        pos = (pos + 1) % P; xf = false;
    }
    // x in, y out (may be the same buffers), any n: the FIFO keeps the delay at C + B = 2048 frames
    void run(float* const* x, float* const* y, int chans, int n) {
        for (int j = 0; j < n; j++) {
            for (int c = 0; c < chans; c++) { const float v = x[c][j]; y[c][j] = outb[c][idx]; inb[c][idx] = v; }
            if (++idx == B) { partition(chans); idx = 0; }
        }
    }
};

inline double jnum(const JValue& x) { return Params::toNumber(x); }

// a band that works on single frequencies: on, dynamic, marked, and a shape with one place (no cut, no tilt)
inline bool isSpec(const Band& b) { return b.on && b.dyn && b.spec && (b.t == "peaking" || b.t == "lowshelf" || b.t == "highshelf"); }

// The spectral bands' stage: per bin, mid and side apart, how far the bin sticks out of its surroundings (a third of an
// octave either way, on a level smoothed over 30 ms) times the band's shape times the band's dynamic move.
struct SpecStage : stft::Stft {
    static constexpr int MAX = 32;
    struct Slot { int type = 0; double f = 1000, q = 1, m = 0, s = 0; };   // m, s: the move in dB now, on mid and on side (0: not there)
    Slot slot[MAX]; int used = 0;
    std::vector<double> kin[2], kre[2], kim[2], pw[2], sum[2], gdb[2];
    const float* kL = nullptr; const float* kR = nullptr; int ki = 0; bool kOn = false;
    int age = 0;   // frames since it started: the dry sound stands in until the first window is through
    explicit SpecStage(RenderContext& c) : stft::Stft(c) {
        for (int k = 0; k < 2; k++) { kin[k].assign(N, 0); kre[k].assign(N, 0); kim[k].assign(N, 0); pw[k].assign(NH, 0); sum[k].assign(NH + 1, 0); gdb[k].assign(NH, 0); }
    }
    void restart() {
        for (int k = 0; k < 2; k++) { std::fill(inb[k].begin(), inb[k].end(), 0.0); std::fill(outb[k].begin(), outb[k].end(), 0.0); std::fill(kin[k].begin(), kin[k].end(), 0.0);
            std::fill(pw[k].begin(), pw[k].end(), 0.0); std::fill(gdb[k].begin(), gdb[k].end(), 0.0); }
        wp = cnt = age = 0;
    }
    // in place; kl null: measured on the sound itself
    void run(float* l, float* r, const float* kl, const float* kr, int n) {
        kOn = kl != nullptr;
        for (int done = 0; done < n;) {
            const int m = std::min(n - done, 128);
            float dry[2][128];
            const bool young = age < N + 128;
            if (young) { std::copy(l + done, l + done + m, dry[0]); std::copy(r + done, r + done + m, dry[1]); }
            kL = kl ? kl + done : nullptr; kR = kr ? kr + done : kL; ki = 0;
            process(l + done, r + done, l + done, r + done, m);
            if (young) {
                for (int i = 0; i < m; i++) {
                    const float u = (float)dsp::clampd((age + i - N) / 128.0, 0, 1);
                    l[done + i] = dry[0][i] + (l[done + i] - dry[0][i]) * u;
                    if (r != l) r[done + i] = dry[1][i] + (r[done + i] - dry[1][i]) * u;
                }
                age += m;
            }
            done += m;
        }
    }
    void sample(double, double) override { if (kL) { kin[0][wp] = kL[ki]; kin[1][wp] = kR[ki]; ki++; } }
    void spectra() override {
        if (kOn) both(kin, kre, kim);
        std::vector<double>* xr = kOn ? kre : re; std::vector<double>* xi = kOn ? kim : im;
        const double hs = (double)H / sr, cp = 1 - std::exp(-hs / .03), att = 1 - std::exp(-hs / .01), rel = 1 - std::exp(-hs / .08);
        for (int c = 0; c < 2; c++) {
            const double sg = c ? -1 : 1;   // c 0 = mid, 1 = side
            for (int k = 0; k < NH; k++) {
                const double a = .5 * (xr[0][k] + sg * xr[1][k]), b = .5 * (xi[0][k] + sg * xi[1][k]);
                double v = pw[c][k] + (a * a + b * b - pw[c][k]) * cp;
                if (!(v >= 1e-30 && v < 1e30)) v = 0;
                pw[c][k] = v; sum[c][k + 1] = sum[c][k] + v;
            }
        }
        for (int k = 0; k < NH; k++) {
            const double fk = std::max(1, k) * sr / N;
            const int lo = std::max(0, std::min(k - 4, (int)(k * .8))), hi = std::min(NH - 1, std::max(k + 4, (int)(k * 1.25)));
            double g[2] = {1, 1};
            for (int c = 0; c < 2; c++) {
                const double mean = (sum[c][hi + 1] - sum[c][lo]) / (hi - lo + 1);
                const double over = mean > 1e-18 ? 10 * std::log10(pw[c][k] / mean + 1e-12) : 0;
                const double prot = dsp::clampd((over - 2) / 7, 0, 1);
                double tg = 0;
                if (prot > 0) for (int i = 0; i < used; i++) {
                    const Slot& s = slot[i]; const double mv = c ? s.s : s.m;
                    if (mv == 0) continue;
                    const double u = fk / s.f;
                    double w;
                    if (s.type == 1) w = 1 / (1 + u * u * u * u);
                    else if (s.type == 2) w = u * u * u * u / (1 + u * u * u * u);
                    else { const double x = s.q * (u - 1 / u); w = 1 / (1 + x * x); }
                    tg += mv * w * prot;
                }
                double& now = gdb[c][k];
                now += (tg - now) * (std::fabs(tg) > std::fabs(now) ? att : rel);
                if (std::fabs(now) < 1e-4) now = 0;
                else g[c] = std::pow(10, dsp::clampd(now, -30, 30) / 20);
            }
            if (g[0] == 1 && g[1] == 1) continue;
            const double mr = .5 * (re[0][k] + re[1][k]) * g[0], mi = .5 * (im[0][k] + im[1][k]) * g[0];
            const double sr_ = .5 * (re[0][k] - re[1][k]) * g[1], si = .5 * (im[0][k] - im[1][k]) * g[1];
            re[0][k] = mr + sr_; im[0][k] = mi + si; re[1][k] = mr - sr_; im[1][k] = mi - si;
        }
    }
};

struct ProEQ : Processor {
    double sr;
    std::vector<Band> bands;
    std::vector<uint8_t> keep;   // by band: it was used once
    std::string sig, sigNew;
    bool ms = false;
    std::vector<Stage> stages;
    std::vector<Det> dets, dets2;   // the dynamic bands' detectors (kept across rebuilds by band and chain)
    float outGain = 1.f;
    double ogCur = 1; bool ogOn = false;   // task NB knob glides
    double autoDb = 0;
    bool lin = false;                           // linear phase (f.p.lin)
    std::unique_ptr<LinFir> lfir[3];            // per chain: 't', 'm', 's'
    static constexpr int SW = 128;              // the mode switch's fade
    int swK = SW;                               // frames since the last mode switch
    bool applied = false;
    int drN = 0; uint32_t drSeq = 0;            // the display report's clock
    explicit ProEQ(RenderContext& ctx) : sr(ctx.sampleRate), eqsC(&ctx) {}
    // task EQS S1 (alengine 0.80): the live spectrum. The playing project's EQ with its page id (p._nbid) gets a ring (eqs_spec.h);
    // while the page shows its display, process() copies its input and output there (reads only: the sound is the same)
    RenderContext* eqsC = nullptr; std::shared_ptr<eqs::Ring> eqsR; eqs::Writer eqsW;
    void ready() override { room(); bring(p.v); if (!eqsC || !eqsC->taps || eqsR) return; const JValue& id = p.at("_nbid"); if (id.t == JValue::String && !id.s.empty()) eqsR = eqs::attach(id.s); }
    bool worklet() const override { return false; }
    // linear phase is 2048 frames late: the graph lines the other tracks up with it (the web page used to send that delay)
    // spectral bands add one window
    static bool wantsSpec(const JValue& bands) {
        for (const JValue& x : bands.a) {
            const std::string& t = x["t"].s;
            if (Params::truthy(x["on"]) && Params::truthy(x["dyn"]) && Params::truthy(x["spec"]) && (t == "peaking" || t == "lowshelf" || t == "highshelf")) return true;
        }
        return false;
    }
    int addedLatency() const override { return (Params::truthy(p.at("lin")) ? 2048 : 0) + (wantsSpec(p.at("bands")) ? 2048 * (sr > 128000 ? 4 : sr > 64000 ? 2 : 1) : 0); }
    int maxAddedLatency() const override { return addedLatency(); }
    int lookAhead() const override { return addedLatency(); }

    static bool has(const std::string& s, const char* sub) { return s.find(sub) != std::string::npos; }
    static bool isPass(const std::string& t) { return has(t, "pass") && t != "bandpass"; }                 // /pass/.test(t)&&t!=='bandpass'
    static bool isShelfPeak(const std::string& t) { return has(t, "shelf") || has(t, "peak"); }            // /shelf|peak/
    static bool isShelfPeakTilt(const std::string& t) { return isShelfPeak(t) || has(t, "tilt"); }
    static int stagesOf(const Band& b) {                                                                  // eqStages
        if (b.t == "tilt") return 2;
        if (isPass(b.t)) return std::max(1, (int)js::round((b.sl ? b.sl : 12) / 12)); // Math.max(1,Math.round((b.sl||12)/12))
        return 1;
    }
    static bool idle(const Band& b) { return isShelfPeakTilt(b.t) && !b.dyn && js::abs(b.g ? b.g : 0) < 1e-4; }  // eqIdle (UI.eqAll off)

    void readBands() {
        bands.clear();
        const JValue& a = p.at("bands");
        for (const JValue& x : a.a) {
            Band b;
            b.on = Params::truthy(x["on"]); b.dyn = Params::truthy(x["dyn"]); b.solo = Params::truthy(x["solo"]); b.spec = Params::truthy(x["spec"]);
            b.t = x["t"].t == JValue::String ? x["t"].s : "";
            b.pl = Params::truthy(x["pl"]) && x["pl"].t == JValue::String ? x["pl"].s : "st";                     // b.pl||'st'
            const JValue& sl = x["sl"]; b.sl = Params::truthy(sl) ? jnum(sl) : 12;                                // b.sl||12
            // if(!isFinite(b.f))b.f=1000; if(!isFinite(b.g))b.g=0; if(!isFinite(b.q)||b.q<=0)b.q=1
            b.f = jnum(x["f"]); if (!std::isfinite(b.f)) b.f = 1000;
            b.g = jnum(x["g"]); if (!std::isfinite(b.g)) b.g = 0;
            b.q = jnum(x["q"]); if (!std::isfinite(b.q) || b.q <= 0) b.q = 1;
            bands.push_back(b);
        }
    }
    int soloIndex() const { for (size_t i = 0; i < bands.size(); i++) if (bands[i].on && bands[i].solo) return (int)i; return -1; }

    // A band switched, another type, slope or place: new stages. Those that stay keep their state, and the old set plays on beside
    // the new one while they are crossfaded, so nothing clicks
    std::vector<Stage> was; bool wasMs = false; int xf = 0;   // the set before, and how many frames of the fade are left
    int fadeLen() const { return (int)(.02 * sr); }
    // Bands come and go while the sound plays, on the sound thread: what a stage needs waits here and comes back here.
    static constexpr size_t kSpare = 48;
    std::vector<std::unique_ptr<Matched>> spare; std::vector<std::vector<double>> spareLm; std::vector<int> act;
    bool kept(size_t i) const { return i < keep.size() && keep[i]; }
    std::unique_ptr<Matched> matched() { if (spare.empty()) return std::unique_ptr<Matched>(new Matched()); auto q = std::move(spare.back()); spare.pop_back(); *q = Matched(); return q; }
    void drop(std::vector<Stage>& s) {
        for (Stage& x : s) {
            if (spare.size() < spare.capacity()) spare.push_back(std::move(x.q));
            if (x.lm.capacity() && spareLm.size() < spareLm.capacity()) spareLm.push_back(std::move(x.lm));
        }
        s.clear();
    }
    void room() {
        keep.reserve(64); bands.reserve(32); stages.reserve(kSpare); was.reserve(kSpare); act.reserve(64); sig.reserve(1024); sigNew.reserve(1024); dets.reserve(32); dets2.reserve(32);
        spare.reserve(kSpare); while (spare.size() < kSpare) spare.emplace_back(new Matched());
        for (auto* v : {buf_, old_, xin_, xii_}) for (int c = 0; c < 2; c++) v[c].resize((size_t)std::max(128, eqsC ? eqsC->quantum : 128));
    }
    // linear phase: its filters are big, so they are made before the switch arrives
    struct Lin { std::unique_ptr<LinFir> fir[3]; std::vector<std::vector<double>> lm; };
    std::atomic<Lin*> brought{nullptr}; bool sentLin = false;   // sentLin: the sending thread's
    static Lin* makeLin() { Lin* l = new Lin(); for (auto& f : l->fir) f.reset(new LinFir()); l->lm.assign(16, std::vector<double>(LinFir::NB)); return l; }
    std::atomic<SpecStage*> broughtSpec{nullptr}; bool sentSpec = false;
    std::unique_ptr<SpecStage> spec; bool specOn = false;
    void bring(const JValue& np) override {
        if (!sentSpec && eqsC && wantsSpec(np["bands"])) { sentSpec = true; delete broughtSpec.exchange(new SpecStage(*eqsC), std::memory_order_acq_rel); }
        if (sentLin || !Params::truthy(np["lin"])) return;
        sentLin = true; delete brought.exchange(makeLin(), std::memory_order_acq_rel);
    }
    ~ProEQ() override { delete brought.load(); delete broughtSpec.load(); delete hold; }
    Lin* hold = nullptr;   // the emptied box: let go with the device
    void takeLin() {
        if (hold || lfir[0]) return;
        hold = brought.exchange(nullptr, std::memory_order_acq_rel);
        if (!hold) return;
        for (int i = 0; i < 3; i++) lfir[i] = std::move(hold->fir[i]);
        spareLm.swap(hold->lm);
    }
    void build() {
        drop(was); was.swap(stages); wasMs = ms;
        const int solo = soloIndex();
        act.clear();
        for (size_t i = 0; i < bands.size(); i++) {
            const Band& b = bands[i];
            if (b.on && (solo < 0 || (int)i == solo) && (solo == (int)i || !idle(b) || kept(i))) act.push_back((int)i);
        }
        ms = false;
        for (int i : act) if (bands[i].pl != "st") ms = true;
        auto chain = [&](char ch) {
            for (int i : act) {
                const Band& b = bands[i];
                const char pl = b.pl == "m" ? 'm' : b.pl == "s" ? 's' : (b.pl == "st" ? 't' : '?');
                if (ms && ch != 't' && pl != 't' && pl != ch) continue;
                const int n = solo == i ? 1 : stagesOf(b);
                for (int k = 0; k < n; k++) {
                    if ((int)std::count_if(stages.begin(), stages.end(), [&](const Stage& x) { return x.ch == ch; }) >= 64) break;
                    stages.push_back(Stage{i, k, n, ch, matched()});
                }
            }
        };
        if (!ms) chain('t'); else { chain('m'); chain('s'); }
        for (Stage& a : stages) for (const Stage& b : was) if (a.bi == b.bi && a.k == b.k && a.n == b.n && a.ch == b.ch) *a.q = *b.q;
        xf = applied && !lin ? fadeLen() : 0;
        if (!xf) drop(was);
    }

    void apply() {
        readBands();
        for (size_t i = 0; i < bands.size(); i++) if (bands[i].on && !idle(bands[i])) { if (keep.size() <= i) keep.resize(i + 1, 0); keep[i] = 1; }
        std::string& s = sigNew; s.clear(); char num[32];
        for (size_t i = 0; i < bands.size(); i++) {
            const Band& b = bands[i];
            std::snprintf(num, sizeof num, "|%.6g|", b.sl);
            s += b.on ? "1" : "0"; s += b.t; s += num; s += b.pl; s += b.dyn ? "D" : "d"; s += b.solo ? "S" : "s"; s += kept(i) ? "K;" : "k;";
        }
        if (s != sig) { sig = s; build(); }
        const double ny = sr / 2 - 60, gs = p.nnNum("gs", 100) / 100;
        const int solo = soloIndex();
        static const char* TN[] = {"peaking", "lowshelf", "highshelf", "lowpass", "highpass", "bandpass", "notch", "allpass"};
        for (Stage& st : stages) {
            const Band& b = bands[st.bi];
            Matched& q = *st.q;
            const double fr = js::max(10, js::min(ny, b.f));
            st.dyn = false;
            if (solo == st.bi) { st.t = 5; st.f = fr; st.qq = js::max(.4, b.q); st.g = 0; continue; }
            const double gg = b.g * gs;                                                        // + the dynamic band's move (dets)
            st.dyn = b.dyn && solo < 0 && isShelfPeakTilt(b.t);
            if (b.t == "tilt") { st.t = st.k ? 2 : 1; st.f = fr; st.qq = .5; st.g = st.k ? gg / 2 : -gg / 2; continue; }
            int t = -1;
            for (int m = 0; m < 8; m++) if (b.t == TN[m]) t = m;
            if (t < 0) t = q.kt >= 0 ? (int)q.kt : 0;     // an unknown type keeps the old one
            const double qq = isPass(b.t) ? Matched::butter(st.k, st.n) * (st.k == st.n - 1 ? js::max(.3, b.q) / .70710678 : 1) : js::max(.1, b.q);
            st.t = t; st.f = fr; st.qq = qq; st.g = isShelfPeak(b.t) ? gg : 0;
        }
        // the detectors: one per dynamic band and chain; an existing one keeps its level
        std::vector<Det>& nd = dets2; nd.clear();
        for (const Stage& st : stages) {
            if (!st.dyn) continue;
            bool seen = false; for (const Det& d : nd) if (d.bi == st.bi && d.ch == st.ch) seen = true;
            if (seen) continue;
            Det d; for (const Det& o : dets) if (o.bi == st.bi && o.ch == st.ch) d = o;
            const Band& b = bands[st.bi];
            const JValue& bj = p.at("bands").a[st.bi];
            d.bi = st.bi; d.ch = st.ch;
            d.dr = bj["dr"].t == JValue::Number ? bj["dr"].n : -6; if (!std::isfinite(d.dr)) d.dr = 0;   // b.dr??-6
            d.th = bj["th"].t == JValue::Number ? bj["th"].n : -24; if (!std::isfinite(d.th)) d.th = -24;   // b.th??-24
            d.f = js::max(20, js::min(sr / 2 - 60, b.f)); d.q = js::max(.5, b.q);
            nd.push_back(d);
        }
        dets.swap(nd);
        setStages();
        bool sp = false; for (const Band& b : bands) sp = sp || isSpec(b);
        if (sp && !spec) spec.reset(broughtSpec.exchange(nullptr, std::memory_order_acq_rel));
        if (sp && !spec && eqsC) spec.reset(new SpecStage(*eqsC));   // not sent ahead
        if (sp && !specOn && spec) spec->restart();
        specOn = sp && spec;
        double au = 0;
        if (Params::truthy(p.at("auto")) && !stages.empty()) {
            const int n = 48;
            double T[n];
            for (int k = 0; k < n; k++) T[k] = 1;
            for (Stage& st : stages) for (int k = 0; k < n; k++) T[k] *= st.q->mag(sr, 40 * js::pow(400, (double)k / (n - 1)));
            double sum = 0;
            for (int k = 0; k < n; k++) sum += 20 * js::log10(js::max(1e-4, T[k]));
            au = -sum / n;
        }
        autoDb = au;
        const bool lv = Params::truthy(p.at("lin"));
        if (lv != lin) {
            lin = lv; swK = applied ? 0 : SW;   // the first settings: no fade (a song that starts in linear phase)
            if (lin) { takeLin(); for (auto& f : lfir) { if (!f) f.reset(new LinFir()); else f->clear(); } }
            else for (Stage& st : stages) { Matched& q = *st.q; std::copy(q.nt, q.nt + 5, q.c); q.ramp = false; for (auto& r : q.z) r[0] = r[1] = 0; }
        }
        applied = true;
        const JValue& o = p.at("out");
        outGain = (float)js::pow(10, ((Params::truthy(o) ? Params::toNumber(o) : 0) + au) / 20);   // (p.out||0)
    }

    double dynOf(const Stage& st) const { if (st.dyn && !isSpec(bands[st.bi])) for (const Det& d : dets) if (d.bi == st.bi && d.ch == st.ch) return d.nv; return 0; }
    void setStages() { for (Stage& st : stages) st.q->set(st.t, sr, st.f, st.qq, st.g + (st.t <= 2 ? dynOf(st) : 0)); }
    // measure the dynamic bands for this block on the key (when set) or on the chain's input, then move their stages
    void detect(char ch, const float* a, const float* b, int n) {
        bool any = false;
        const float* kL = keyL ? keyL + keyPos : nullptr; const float* kR = keyR ? keyR + keyPos : nullptr;
        for (Det& d : dets) if (d.ch == ch) { any = true; if (kL) d.block(kL, kR, n, sr); else d.block(a, b, n, sr); }
        if (any) for (Stage& st : stages) if (st.ch == ch && st.dyn) st.q->set(st.t, sr, st.f, st.qq, st.g + (st.t <= 2 ? dynOf(st) : 0));
    }
    bool runsOnSilence() const override { return keyL != nullptr && !dets.empty(); }   // a key reads on while this track is silent

    bool built = false;
    void ensure() { if (!built) { built = true; apply(); } }
    void set(const JValue& np) override { Processor::set(np); built = true; apply(); }

    static void runSet(std::vector<Stage>& set, char ch, const float* const* in, float* const* out, int chans, int n) {
        for (int c = 0; c < chans; c++) if (out[c] != in[c]) std::copy(in[c], in[c] + n, out[c]);
        for (Stage& st : set) if (st.ch == ch) st.q->run(out, chans, n);
    }
    void runIir(char ch, const float* const* in, float* const* out, int chans, int n) { runSet(stages, ch, in, out, chans, n); }
    // the set before a change, on the same input, into old_
    void runWas(const float* L, const float* R, int n) {
        for (auto& v : old_) if ((int)v.size() < n) v.resize(n);
        float* o[2] = {old_[0].data(), old_[1].data()};
        if (!wasMs) { const float* in[2] = {L, R}; runSet(was, 't', in, o, 2, n); return; }
        for (int i = 0; i < n; i++) { const float m = .5f * (L[i] + R[i]); o[1][i] = .5f * (L[i] - R[i]); o[0][i] = m; }
        for (int k = 0; k < 2; k++) { float* y[1] = {o[k]}; const float* in[1] = {o[k]}; runSet(was, k ? 's' : 'm', in, y, 1, n); }
        for (int i = 0; i < n; i++) { const float m = o[0][i], q = o[1][i]; o[0][i] = m + q; o[1][i] = m - q; }
    }
    // the chain's summed log magnitude from its stages' targets; only changed stages are measured again
    void linSync(char ch, LinFir& F) {
        bool ch_ = false;
        for (Stage& st : stages) {
            if (st.ch != ch) continue;
            Matched& q = *st.q;
            if ((int)st.lm.size() == LinFir::NB && st.lk[0] == q.kt && st.lk[1] == q.kf && st.lk[2] == q.kg && st.lk[3] == q.kq) continue;
            st.lk[0] = q.kt; st.lk[1] = q.kf; st.lk[2] = q.kg; st.lk[3] = q.kq; if (st.lm.empty() && !spareLm.empty()) { st.lm = std::move(spareLm.back()); spareLm.pop_back(); } st.lm.resize(LinFir::NB);
            for (int j = 0; j < LinFir::NB; j++) st.lm[j] = std::log(q.mag(sr, j * sr / LinFir::N) + 1e-12);
            ch_ = true;
        }
        int cnt = 0; for (Stage& st : stages) if (st.ch == ch) cnt++;
        if (cnt != F.nst) { F.nst = cnt; ch_ = true; }
        if (!ch_) return;
        std::fill(F.lm.begin(), F.lm.end(), 0.0);
        for (Stage& st : stages) if (st.ch == ch) for (int j = 0; j < LinFir::NB; j++) F.lm[j] += st.lm[j];
        F.dirty = true;
    }
    void runChain(char ch, const float* const* in, float* const* out, int chans, int n) {
        const bool fading = swK < SW;
        if (!lin && !fading) { runIir(ch, in, out, chans, n); return; }
        LinFir& F = *lfir[ch == 't' ? 0 : ch == 'm' ? 1 : 2];
        for (int c = 0; c < chans; c++) { if ((int)xin_[c].size() < n) xin_[c].resize(n); if ((int)xii_[c].size() < n) xii_[c].resize(n); std::copy(in[c], in[c] + n, xin_[c].data()); }
        float* xi[2] = {xin_[0].data(), xin_[1].data()};
        float* ii[2] = {xii_[0].data(), xii_[1].data()};
        if (fading) runIir(ch, xi, ii, chans, n);
        if (lin && fading) for (int c = 0; c < chans; c++) for (int j = 0; j < n; j++) xi[c][j] *= (float)std::min(1.0, (swK + j + 1.0) / SW);   // the FIR's input fades in
        linSync(ch, F);
        F.run(xi, out, chans, n);
        if (fading) for (int c = 0; c < chans; c++) for (int j = 0; j < n; j++) {
            const float u = (float)std::min(1.0, (swK + j + 1.0) / SW);
            out[c][j] = lin ? out[c][j] + ii[c][j] * (1 - u) : out[c][j] * (1 - u) + ii[c][j] * u;
        }
    }

    void process(const float* L, const float* R, float* oL, float* oR, int n) override {
        NodeFloatState fz;   // denormals flushed
        eqsW.pre(eqsR.get(), L, R, monoIn, n);   // task EQS S1
        ensure();
        for (auto& v : buf_) if ((int)v.size() < n) v.resize(n);
        const int chans = monoIn ? 1 : 2, fade = std::min(xf, n);
        if (fade) runWas(L, monoIn ? L : R, fade);   // before the new set: the output may be the input's own memory
        if (!ms) {
            const float* in[2] = {L, R};
            float* out[2] = {oL, oR};
            if (!dets.empty()) detect('t', L, chans > 1 ? R : nullptr, n);
            runChain('t', in, out, chans, n);
            monoOut = monoIn;
        } else {
            float *m = buf_[0].data(), *s = buf_[1].data();
            for (int i = 0; i < n; i++) { const float l = L[i], r = monoIn ? l : R[i]; m[i] = .5f * (l + r); s[i] = .5f * (l - r); }
            if (!dets.empty()) { detect('m', m, nullptr, n); detect('s', s, nullptr, n); }
            const float* im[1] = {m}; float* om[1] = {m}; runChain('m', im, om, 1, n);
            const float* is[1] = {s}; float* os[1] = {s}; runChain('s', is, os, 1, n);
            for (int i = 0; i < n; i++) { oL[i] = m[i] + s[i]; oR[i] = m[i] - s[i]; }
            monoOut = false;
        }
        if (fade) {
            const float len = (float)fadeLen(); const float* o[2] = {old_[0].data(), old_[1].data()}; float* y[2] = {oL, oR};
            for (int c = 0; c < (monoOut ? 1 : 2); c++) for (int i = 0; i < fade; i++) { const float u = (xf - i) / len; y[c][i] += (o[c][i] - y[c][i]) * u * u * (3 - 2 * u); }
            if ((xf -= fade) <= 0) { xf = 0; drop(was); }
        }
        // GainNode at exactly 1 copies (measured: tiny values pass it untouched, where a multiply under the
        // flushing state would make them zero); any other value multiplies
        if (swK < SW) swK = std::min(SW, swK + n);
        // task NB knob glides: a changed Out (or auto gain) glides about 10 ms instead of stepping
        if (!ogOn) { ogOn = true; ogCur = outGain; }
        if (ogCur != outGain) {
            const double k = 1 - std::exp(-1000.0 / (10 * sr));
            for (int i = 0; i < n; i++) {
                const double d = (double)outGain - ogCur;
                ogCur = (d > 1e-7 || d < -1e-7) ? ogCur + k * d : outGain;
                oL[i] = (float)(oL[i] * ogCur); if (!monoOut) oR[i] = (float)(oR[i] * ogCur);
            }
        } else if (outGain != 1.f) { gainFixed(outGain, oL, oL, n); if (!monoOut) gainFixed(outGain, oR, oR, n); }
        if (monoOut) std::copy(oL, oL + n, oR);
        if (specOn) {
            spec->used = 0;
            const int solo = soloIndex();
            for (size_t i = 0; i < bands.size() && spec->used < SpecStage::MAX && solo < 0; i++) {
                const Band& b = bands[i];
                if (!isSpec(b)) continue;
                SpecStage::Slot& s = spec->slot[spec->used++];
                s.type = b.t == "lowshelf" ? 1 : b.t == "highshelf" ? 2 : 0; s.f = std::max(10.0, b.f); s.q = std::max(.1, b.q); s.m = s.s = 0;
                for (const Det& d : dets) if (d.bi == (int)i) { if (d.ch != 's') s.m = d.nv; if (d.ch != 'm') s.s = d.nv; }
            }
            spec->run(oL, monoOut ? oL : oR, keyL ? keyL + keyPos : nullptr, keyR ? keyR + keyPos : nullptr, n);
            if (monoOut) std::copy(oL, oL + n, oR);
        }
        eqsW.post(eqsR.get(), oL, oR, n);   // task EQS S1
        if (!dets.empty() && (drN += n) >= 1024) { drN = 0; drSeq++; }
    }
    void flushTiny() override {}
    // the display report: how far each reacting band moves now (dB, by band), one per 1024 frames
    int drRead(float* o, uint32_t& seq) const override {
        seq = drSeq;
        const int k = drSeq ? (int)std::min<size_t>(bands.size(), DR_MAX) : 0;
        for (int i = 0; i < k; i++) o[i] = 0;
        for (const Det& d : dets) if (d.bi < k) o[d.bi] = (float)d.nv;
        return k;
    }
    std::vector<std::pair<std::string, double>> meters() const override { std::vector<std::pair<std::string, double>> r{{"auto", autoDb}, {"stages", (double)stages.size()}, {"lin", lin ? 1.0 : 0.0}};
        for (const Det& d : dets) r.push_back({"dyn" + std::to_string(d.bi), d.nv});
        return r; }

private:
    std::vector<float> buf_[2], old_[2], xin_[2], xii_[2];
};

}  // namespace eq
}  // namespace al
