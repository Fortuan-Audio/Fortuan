// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// A changeable copy (preset "pcopy", docs/native-ui/changeable-copies.md): what the recorder (native/app/copies/) and the
// instrument that plays it (pcopy.cpp) share: where the map's points lie, how a recorded note is measured, where a held sound
// loops, and the weights of the recorded runs for any place of the dials.
//   run   every note of the copy recorded once, with the dials at one place. Some runs keep their sound, every run is in the map
//   map   per run and note: how loud each of kBands bands is (dB) at kHeld times while the key is held and kRel after it is let go
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "../dsp/al_fft.h"

namespace al {
namespace pcopy {

constexpr int kBands = 32, kHeld = 28, kRel = 12, kPts = kHeld + kRel, kCell = kPts * kBands;
constexpr int kFft = 1024, kHop = 256;
constexpr double kFloor = -100, kMapScale = 1.0 / 128;   // a number of the map is dB / 128, so it fits a 16-bit sound file
constexpr double kLoHz = 45, kHiHz = 17000;

inline double bandHz(double b) { return kLoHz * std::pow(kHiHz / kLoHz, b / (kBands - 1)); }
inline double bandOf(double hz) { return hz <= kLoHz ? 0 : std::min(kBands - 1.0, std::log(hz / kLoHz) / std::log(kHiHz / kLoHz) * (kBands - 1)); }
// close together at the start, where a sound changes fast
inline double pointSec(int i, int n, double len) { const double x = (double)i / (n - 1); return x * x * len; }
inline double pointAt(double sec, int n, double len) { return std::sqrt(std::max(0.0, std::min(1.0, sec / len))) * (n - 1); }

inline const std::vector<double>& hann() {   // periodic; its square at a hop of a quarter adds up to 1.5
    static const std::vector<double> w = [] { std::vector<double> v(kFft); for (int i = 0; i < kFft; i++) v[i] = .5 - .5 * std::cos(6.283185307179586 * i / kFft); return v; }();
    return w;
}

// one recorded note, from its key going down: n frames, let go after `held` seconds. out: kCell numbers in dB
class Meter {
public:
    explicit Meter(double sr) : sr_(sr), fft_(kFft), re_(kFft), im_(kFft), at_(kFft / 2 + 1) {
        for (int k = 0; k <= kFft / 2; k++) at_[k] = bandOf(k * sr / kFft);
    }
    void measure(const float* L, const float* R, size_t n, double held, double rel, float* out) {
        for (int i = 0; i < kPts; i++) {
            const bool h = i < kHeld;
            // the last held point ends before the key goes up, so it holds nothing of the release
            const double t = h ? std::min(pointSec(i, kHeld, held), held - .5 * kFft / sr_) : held + pointSec(i - kHeld, kRel, rel);
            frame(L, R, n, (long)std::lround(t * sr_) - kFft / 2, out + i * kBands);
        }
    }

private:
    void frame(const float* L, const float* R, size_t n, long from, float* o) {
        const auto& w = hann();
        double used = 0;
        for (int i = 0; i < kFft; i++) {
            const long k = from + i; const bool in = k >= 0 && k < (long)n;
            re_[i] = in ? L[k] * w[i] : 0; im_[i] = in ? R[k] * w[i] : 0;
            if (k >= 0) used += w[i] * w[i];
        }
        fft_.run(re_.data(), im_.data(), false);
        double e[kBands] = {}, ws[kBands] = {};
        for (int k = 1; k < kFft / 2; k++) {   // left and right in one transform: their power together is in k and its mirror
            const int m = kFft - k; const double p = re_[k] * re_[k] + im_[k] * im_[k] + re_[m] * re_[m] + im_[m] * im_[m];
            const int b = std::min(kBands - 2, (int)at_[k]); const double f = at_[k] - b;
            e[b] += p * (1 - f); e[b + 1] += p * f; ws[b] += 1 - f; ws[b + 1] += f;
        }
        constexpr float kNone = 999;
        const double norm = 1 / std::max(1.0, used * kFft / 4);
        for (int b = 0; b < kBands; b++) o[b] = ws[b] < 1e-6 ? kNone : (float)std::max(kFloor, 10 * std::log10(e[b] * norm + 1e-12));
        for (int b = 0; b < kBands; b++) if (o[b] == kNone) {   // narrower than a bin: from its neighbours
            int a = b, z = b; while (a >= 0 && o[a] == kNone) a--; while (z < kBands && o[z] == kNone) z++;
            o[b] = a < 0 ? (z < kBands ? o[z] : (float)kFloor) : z >= kBands ? o[a] : o[a] + (o[z] - o[a]) * (float)(b - a) / (float)(z - a);
        }
    }
    double sr_;
    dsp::ComplexFft<double> fft_;
    std::vector<double> re_, im_, at_;
};

// where a held note goes round, in frames: the place that sounds most like the one before `end`. {0, 0}: it has died away
struct Loop { long from = 0, to = 0; };
constexpr int kLoopFade = 1024;
inline Loop findLoop(const float* L, const float* R, size_t n) {
    Loop o;
    const long N = (long)n, W = 2048, D = 4;
    if (N < 6 * W) return o;
    auto power = [&](long a, long len) { double s = 0; for (long i = a; i < a + len; i++) s += (double)L[i] * L[i] + (double)R[i] * R[i]; return s / (double)len; };
    double loud = 0; for (long a = 0; a + W <= N; a += W) loud = std::max(loud, power(a, W));
    if (power(N - 2 * W, 2 * W) < std::max(1e-10, loud * 1e-6)) return o;
    std::vector<float> m((size_t)(N / D));   // both sides together, every fourth frame, for the first look
    for (size_t i = 0; i < m.size(); i++) { float s = 0; for (long k = 0; k < D; k++) s += L[(long)i * D + k] + .7f * R[(long)i * D + k]; m[i] = s; }
    const long to = N - 64, w = W / D, e = to / D - w;
    double ee = 1e-12; for (long i = 0; i < w; i++) ee += (double)m[e + i] * m[e + i];
    double best = -1e9; long at = 0;
    for (long a = std::max<long>(N * 2 / 5, kLoopFade + W) / D; a + w <= e - W / D; a++) {
        double c = 0, q = 1e-12;
        for (long i = 0; i < w; i++) { c += (double)m[a - w + i] * m[e + i]; q += (double)m[a - w + i] * m[a - w + i]; }
        const double score = c / std::sqrt(ee * q) + .02 * (double)(e - a) / (double)e;   // a longer round is heard less
        if (score > best) { best = score; at = a; }
    }
    if (!at) return o;
    double fine = -1e18; long f = at * D;
    for (long a = at * D - D; a <= at * D + D; a++) {
        double c = 0, q = 1e-12;
        for (long i = 1; i <= W; i++) { const double x = L[a - i], y = L[to - i], u = R[a - i], v = R[to - i]; c += x * y + u * v; q += x * x + u * u; }
        if (c / std::sqrt(q) > fine) { fine = c / std::sqrt(q); f = a; }
    }
    o.from = f; o.to = to;
    return o;
}

// How much each recorded run counts at a place of the dials: radial basis functions (the distance itself, and a constant), so a
// recorded place gives exactly its own run. Places are rows of `ax` numbers, 0 to 1 each. The last `nv` of them say how much of an own
// version of the sound is heard: what such a run has more or less than the others have at its place is laid over what the dials ask
// for, so its dial turned up is that sound, and the other dials go on from there. Several versions share 1 between them.
class Weights {
public:
    void init(const std::vector<double>& places, int ax, int nv = 0) {
        const int all = std::max(1, ax);
        rows_ = (int)places.size() / all; nv_ = std::max(0, std::min(nv, all - 1));
        x_.clear(); plain_.clear(); own_.clear();
        for (int r = 0; r < rows_; r++) {
            const double* q = &places[(size_t)r * all];
            int v = -1; for (int i = 0; i < nv_; i++) if (q[all - nv_ + i] > .5) v = i;
            if (v >= 0) { own_.push_back({r, v, std::vector<double>(q, q + all - nv_), {}}); continue; }
            plain_.push_back(r); x_.insert(x_.end(), q, q + all - nv_);
        }
        ax_ = all - nv_; n_ = (int)plain_.size();
        const int m = n_ + 1;
        std::vector<double> a((size_t)m * m, 0.0);
        inv_.assign((size_t)m * m, 0.0);
        for (int i = 0; i < m; i++) {
            inv_[(size_t)i * m + i] = 1;
            for (int j = 0; j < m; j++) a[(size_t)i * m + j] = i < n_ && j < n_ ? -dist(&x_[(size_t)i * ax_], &x_[(size_t)j * ax_]) : i == j ? 0 : 1;
        }
        for (int c = 0; c < m; c++) {   // Gauss-Jordan with row swaps
            int p = c; for (int r = c + 1; r < m; r++) if (std::fabs(a[(size_t)r * m + c]) > std::fabs(a[(size_t)p * m + c])) p = r;
            if (std::fabs(a[(size_t)p * m + c]) < 1e-9) { a[(size_t)p * m + c] = 1e-9; }
            if (p != c) for (int k = 0; k < m; k++) { std::swap(a[(size_t)p * m + k], a[(size_t)c * m + k]); std::swap(inv_[(size_t)p * m + k], inv_[(size_t)c * m + k]); }
            const double d = 1 / a[(size_t)c * m + c];
            for (int k = 0; k < m; k++) { a[(size_t)c * m + k] *= d; inv_[(size_t)c * m + k] *= d; }
            for (int r = 0; r < m; r++) if (r != c) { const double f = a[(size_t)r * m + c]; if (f != 0) for (int k = 0; k < m; k++) { a[(size_t)r * m + k] -= f * a[(size_t)c * m + k]; inv_[(size_t)r * m + k] -= f * inv_[(size_t)c * m + k]; } }
        }
        phi_.assign((size_t)m, 0.0); part_.assign((size_t)n_, 0.0);
        for (Own& o : own_) { dials(o.x.data()); o.under = part_; }
    }
    int runs() const { return rows_; }
    // w: runs() numbers that add up to 1. No allocation
    void at(const double* place, float* w) {
        dials(place);
        for (int r = 0; r < rows_; r++) w[r] = 0;
        double sum = 0; for (int i = 0; i < nv_; i++) sum += std::max(0.0, place[ax_ + i]);
        for (const Own& o : own_) {
            const double v = std::max(0.0, place[ax_ + o.v]) / std::max(1.0, sum);
            if (v <= 0) continue;
            w[o.run] += (float)v;
            for (int i = 0; i < n_; i++) part_[(size_t)i] -= v * o.under[(size_t)i];
        }
        for (int i = 0; i < n_; i++) w[plain_[(size_t)i]] = (float)part_[(size_t)i];
    }

private:
    struct Own { int run, v; std::vector<double> x, under; };   // a version's run, where it was recorded and what the others give there
    void dials(const double* place) {
        const int m = n_ + 1;
        for (int i = 0; i < n_; i++) phi_[(size_t)i] = -dist(place, &x_[(size_t)i * ax_]);
        phi_[(size_t)n_] = 1;
        for (int i = 0; i < n_; i++) { double s = 0; for (int j = 0; j < m; j++) s += inv_[(size_t)i * m + j] * phi_[(size_t)j]; part_[(size_t)i] = s; }
    }
    double dist(const double* a, const double* b) const { double s = 0; for (int i = 0; i < ax_; i++) s += (a[i] - b[i]) * (a[i] - b[i]); return std::sqrt(s); }
    int ax_ = 1, n_ = 0, nv_ = 0, rows_ = 0;
    std::vector<double> x_, inv_, phi_, part_;
    std::vector<int> plain_;
    std::vector<Own> own_;
};

// The places a song goes to first: of all `used` ones, at most `most`, each as far as can be from what is recorded (`have`) and from
// each other, until every one of them lies within `within` of a recording
inline std::vector<std::vector<double>> farthest(const std::vector<std::vector<double>>& have, const std::vector<std::vector<double>>& used, int most, double within) {
    std::vector<std::vector<double>> out;
    auto gap = [](const std::vector<double>& a, const std::vector<double>& b) { double s = 0; for (size_t i = 0; i < std::min(a.size(), b.size()); i++) s += (a[i] - b[i]) * (a[i] - b[i]); return std::sqrt(s); };
    std::vector<double> d(used.size(), 1e9);
    for (size_t i = 0; i < used.size(); i++) for (auto& h : have) d[i] = std::min(d[i], gap(used[i], h));
    while ((int)out.size() < most) {
        size_t at = 0;
        for (size_t i = 1; i < used.size(); i++) if (d[i] > d[at]) at = i;
        if (used.empty() || d[at] <= within) break;
        out.push_back(used[at]);
        for (size_t i = 0; i < used.size(); i++) d[i] = std::min(d[i], gap(used[i], out.back()));
    }
    return out;
}

// How far a copy is from its instrument with its dials turned, told from its own map: each run of `ask` is left out once and worked
// out from the others. The mean difference of the bands that can be heard, dB; -1: nothing to ask. places: as for Weights
inline double turnedOff(const float* map, int roots, const std::vector<double>& places, int ax, int nv, const std::vector<int>& ask) {
    const int all = std::max(1, ax), runs = (int)places.size() / all;
    double s = 0; long n = 0;
    std::vector<float> w((size_t)std::max(1, runs)), y((size_t)kCell);
    for (int out : ask) {
        if (out < 0 || out >= runs || runs < 3) continue;
        std::vector<double> rest = places; rest.erase(rest.begin() + out * all, rest.begin() + (out + 1) * all);
        Weights W; W.init(rest, all, nv); W.at(&places[(size_t)out * all], w.data());
        for (int r = 0; r < roots; r++) {
            const float* x = map + ((size_t)out * roots + (size_t)r) * kCell;
            std::fill(y.begin(), y.end(), 0.f);
            for (int q = 0, k = 0; q < runs; q++) { if (q == out) continue; const float g = w[(size_t)k++]; if (std::fabs(g) < 1e-5f) continue; const float* c = map + ((size_t)q * roots + (size_t)r) * kCell; for (int i = 0; i < kCell; i++) y[(size_t)i] += c[i] * g; }
            const double top = *std::max_element(x, x + kCell) / kMapScale - 60;
            for (int i = 0; i < kCell; i++) { const double u = std::max(x[i] / kMapScale, top), v = std::max(y[(size_t)i] / kMapScale, top); if (u > top || v > top) { s += std::fabs(u - v); n++; } }
        }
    }
    return n ? s / (double)n : -1;
}

}  // namespace pcopy
}  // namespace al
