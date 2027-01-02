// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Room correction, first half: what a loudspeaker does in a room, measured with a microphone. Plain sums on numbers: no sound
// card, no threads. Not for the sound thread. The second half, what to do about it: al_roomsolve.h. Why it is made this way,
// with the sources: docs/native-ui/room-correction.md.
//   room::Plan p; p.speakers = 2;                         what is played: silence, a tick, a sweep from each speaker in turn, a tick
//   std::vector<float> l = p.sound(rate, 0, .1), r = p.sound(rate, 1, .1);      play them together, record as long as p.length()
//   room::Spot a = room::measure(recorded, rate, p);      a.fault says in one word why a spot can't be used
//   a.add(b);                                             the same spot once more: averaged in, less noise
//   (two sound cards at two rates: give both plans the same top, the lower one's topHz)
// The two ticks tell how far the clocks of microphone and speakers run apart (a USB microphone has its own), and that is taken
// out: without it 0.5 ms creeps in between left and right.
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <random>
#include <string>
#include <vector>
#include "al_fft.h"

namespace al {
namespace room {

constexpr double kLow = 20, kFrom = 16, kPi = 3.14159265358979323846;          // shown from 20 Hz; the sweep begins below that
constexpr int kPoints = 241;                                                   // 20 Hz to 20 kHz, 24 to an octave
constexpr double kLowRate = 4000, kLowPre = 0.05;                              // the answer below 1.6 kHz is kept as sound: 0.7 s, 50 ms of it before the arrival
constexpr double kMostPpm = 250;                                                // no two clocks run further apart: more than that is a lost piece (3 ms are)
constexpr int kLowLen = 2800, kMostSpeakers = 8;
inline double pointHz(int i) { return kLow * std::pow(1000.0, i / (double)(kPoints - 1)); }
inline double pointOf(double hz) { return std::log(std::max(1e-3, hz) / kLow) / std::log(1000.0) * (kPoints - 1); }
inline double topHz(double rate) { return std::min(21000.0, rate * 0.455); }
std::vector<double> pinkNoise(double rate, size_t n);                           // below
inline double smoothstep(double a, double b, double x) { const double t = std::clamp((x - a) / (b - a), 0.0, 1.0); return t * t * (3 - 2 * t); }

struct Plan {
    double seconds = 4, top = 0; int speakers = 2;                             // one sweep; its end (0 = what the rate can); how many speakers, 1 to kMostSpeakers
    // Noise in place of the sweep, for a microphone that changes its loudness by itself (phones, headsets, laptops): it would turn
    // up and down along the sweep, which bends the curve by 7 to 9 dB, and only by half a dB with a sound that has all pitches at once.
    bool noise = false;
    double tickRate = 0;                                                      // lowest rate in the probe's path, or 0 for the local rate
    double partFrom = 0, partTo = 0;                                          // Hz: a driver that plays only a part (al_band.h): its ticks and its loudness are looked for there
    static constexpr double kTick = 0.6, kTickLen = 0.1, kLeft = 1.0;          // every time is a multiple of 0.05 s: a whole sample at any usual rate
    double start(int side) const { return kLeft + side * (seconds + 0.35); }
    double tick2() const { return start(speakers - 1) + seconds + 0.3; }
    double length() const { return tick2() + 1.2; }
    double topOf(double rate) const { return top > 0 ? top : topHz(rate); }
    double hzAt(double t, double rate) const { return kFrom * std::pow(topOf(rate) / kFrom, std::clamp(t / seconds, 0.0, 1.0)); }
    double timeOf(double hz, double rate) const { return seconds * std::log(hz / kFrom) / std::log(topOf(rate) / kFrom); }
    double phase(double t, double rate) const { const double L = std::log(topOf(rate) / kFrom); return 2 * kPi * kFrom * seconds / L * (std::exp(t / seconds * L) - 1); }
    // each octave equally long, the ends faded
    std::vector<double> sweep(double rate) const {
        const size_t n = (size_t)std::llround(seconds * rate); std::vector<double> s(n); const double in = rate * 0.1, out = rate * 0.012;
        for (size_t i = 0; i < n; i++) {
            const double a = std::min(1.0, i / in), b = std::min(1.0, (n - 1 - i) / out);
            s[i] = std::sin(phase(i / rate, rate)) * (0.5 - 0.5 * std::cos(kPi * a)) * (0.5 - 0.5 * std::cos(kPi * b));
        }
        return s;
    }
    std::vector<double> body(double rate) const {                              // what measures: the sweep or the noise
        if (!noise) return sweep(rate);
        std::vector<double> s = pinkNoise(rate, (size_t)std::llround(seconds * rate)); const size_t in = (size_t)(rate * 0.02);
        for (size_t i = 0; i < in && i < s.size(); i++) { const double w = 0.5 - 0.5 * std::cos(kPi * i / in); s[i] *= w; s[s.size() - 1 - i] *= w; }
        return s;
    }
    static std::vector<double> tick(double rate, double limit = 0, double lo = 1000, double top = 8000) {   // 1 to 8 kHz in 0.1 s
        const size_t n = (size_t)std::llround(kTickLen * rate); std::vector<double> s(n); const double hi = std::min(top, (limit > 0 ? std::min(rate, limit) : rate) * 0.4);
        for (size_t i = 0; i < n; i++) { const double t = i / rate; s[i] = std::sin(2 * kPi * (lo * t + (hi - lo) * t * t / (2 * kTickLen))) * std::pow(std::sin(kPi * i / n), 2); }
        return s;
    }
    std::vector<double> ticks(double rate) const {
        if (partFrom <= 0 && partTo <= 0) return tick(rate, tickRate);
        const double hi = partTo > 0 ? std::min(8000.0, partTo / 1.1) : std::max(8000.0, partFrom * 2);
        return tick(rate, tickRate, std::max(partFrom * 1.1, std::min(1000.0, hi * 0.3)), hi);
    }
    std::vector<float> sound(double rate, int side, double level) const {      // quiet on purpose: the sums lift it out of the noise
        std::vector<float> o((size_t)std::llround(length() * rate), 0.f);
        const auto put = [&](const std::vector<double>& s, double at) { const size_t a = (size_t)std::llround(at * rate); for (size_t i = 0; i < s.size() && a + i < o.size(); i++) o[a + i] = (float)(level * s[i]); };
        put(body(rate), start(side)); if (!side) { put(ticks(rate), kTick); put(ticks(rate), tick2()); }
        return o;
    }
};

enum class Fault { none, silent, quiet, clipped, side, gap };                  // nothing came in, too much noise, too loud, one speaker is not heard, a piece of the recording is lost
struct Side {
    std::vector<double> db, clean;                                             // what arrives, as the ear takes it (see measure); dB over the noise
    std::vector<float> low;                                                    // the answer itself below 1.6 kHz, the arrival at kLowPre
    double arriveMs = 0, clear = 0, dirt = -99;                                // since the tick (only the difference between the two means something); dB over the noise, in the middle; distortion, dB
};
struct Spot {
    Fault fault = Fault::silent; std::vector<Side> side; std::vector<double> noise;   // one for each speaker; noise: the room alone, dB for each point
    double lateMs = 0, clear = 0, ppm = 0, moved = 0, sway = 0; int takes = 0, missing = -1;   // moved: dB by which the takes of this spot differ; sway: dB by which the microphone turned itself up or down; missing: the speaker that is not heard
    double tickMatch = 0, tickLateMs = 0;                                    // repeatability of the two measured reference ticks
    bool ok() const { return fault == Fault::none; }
    double nearerCm() const { return side.size() != 2 ? 0 : (side[1].arriveMs - side[0].arriveMs) * 34.3; }   // above 0: the microphone is so much nearer to the left speaker
    // another take of the same spot: each weighs as much as it is clear
    void add(const Spot& b) {
        if (!b.ok()) return;
        if (!ok()) { *this = b; return; }
        double off = 0; int n = 0;
        for (size_t c = 0; c < side.size() && c < b.side.size(); c++) {
            Side& x = side[c]; const Side& y = b.side[c]; const double wx = takes, wy = b.takes;
            for (size_t k = 0; k < x.db.size() && k < y.db.size(); k++) {
                const double hz = pointHz((int)k); if (hz > 60 && hz < 4000) off += std::pow(x.db[k] - y.db[k], 2), n++;
                const double px = std::pow(10, x.db[k] / 10), py = std::pow(10, y.db[k] / 10), nx = px * std::pow(10, -x.clean[k] / 10), ny = py * std::pow(10, -y.clean[k] / 10);
                const double a = wx / (nx + 1e-4 * px), z = wy / (ny + 1e-4 * py), p = (a * px + z * py) / (a + z), q = (a * a * nx + z * z * ny) / ((a + z) * (a + z));
                x.db[k] = 10 * std::log10(p); x.clean[k] = std::min(99.0, 10 * std::log10(p / (q + 1e-9 * p)));
            }
            for (size_t i = 0; i < x.low.size() && i < y.low.size(); i++) x.low[i] = (float)((wx * x.low[i] + wy * y.low[i]) / (wx + wy));
            x.arriveMs = (wx * x.arriveMs + wy * y.arriveMs) / (wx + wy); x.clear = std::min(99.0, 10 * std::log10(std::pow(10, x.clear / 10) + std::pow(10, y.clear / 10))); x.dirt = std::max(x.dirt, y.dirt);
        }
        moved = std::max(moved, n ? std::sqrt(off / n) : 0); clear = 99; for (const Side& x : side) clear = std::min(clear, x.clear); takes += b.takes;
        if (std::fabs(b.sway) > std::fabs(sway)) sway = b.sway;
    }
};

namespace detail {
inline double sinc(double x) { return std::fabs(x) < 1e-9 ? 1 : std::sin(kPi * x) / (kPi * x); }
inline double hump(double x) { return std::fabs(x) >= 1 ? 0 : 0.42 + 0.5 * std::cos(kPi * x) + 0.08 * std::cos(2 * kPi * x); }   // Blackman, 1 in the middle
inline double top3(double a, double b, double c) { const double d = a - 2 * b + c; return std::fabs(d) < 1e-30 ? 0 : std::clamp(0.5 * (a - c) / d, -0.5, 0.5); }
// where b lies in a, in samples (from 0 on); strong: how far that stands out
inline size_t find(const std::vector<double>& a, const std::vector<double>& b, double* strong) {
    size_t n = 1; while (n < a.size() + b.size()) n *= 2;
    dsp::RealFft<double> f(n); std::vector<double> x(n, 0.0); std::vector<std::complex<double>> A(f.bins()), B(f.bins());
    std::copy(a.begin(), a.end(), x.begin()); f.forward(x.data(), A.data()); std::fill(x.begin(), x.end(), 0.0); std::copy(b.begin(), b.end(), x.begin()); f.forward(x.data(), B.data());
    for (size_t k = 0; k < A.size(); k++) A[k] *= std::conj(B[k]);
    f.inverse(A.data(), x.data()); size_t at = 0; double all = 0;
    for (size_t i = 0; i < a.size(); i++) { all += x[i] * x[i]; if (std::fabs(x[i]) > std::fabs(x[at])) at = i; }
    if (strong) *strong = std::fabs(x[at]) / std::sqrt(all / std::max<size_t>(1, a.size()) + 1e-300);
    return at;
}
// how much later b is than a, in parts of a sample (both the same sound in the same room)
inline double shift(const std::vector<double>& a, const std::vector<double>& b) {
    size_t n = 1; while (n < 2 * a.size()) n *= 2;
    const size_t up = 8; dsp::RealFft<double> f(n), g(n * up); std::vector<double> x(n, 0.0), y(n * up); std::vector<std::complex<double>> A(f.bins()), B(f.bins()), C(g.bins(), 0.0);
    std::copy(a.begin(), a.end(), x.begin()); f.forward(x.data(), A.data()); std::fill(x.begin(), x.end(), 0.0); std::copy(b.begin(), b.end(), x.begin()); f.forward(x.data(), B.data());
    for (size_t k = 0; k < A.size(); k++) C[k] = B[k] * std::conj(A[k]);
    g.inverse(C.data(), y.data()); size_t at = 0; for (size_t i = 0; i < y.size(); i++) if (y[i] > y[at]) at = i;
    const size_t m = y.size(); double p = (double)at + top3(y[(at + m - 1) % m], y[at], y[(at + 1) % m]); if (at > m / 2) p -= (double)m;
    return p / (double)up;
}
// the recording as it would be with the speakers' clock: sample i is read at i * ratio
inline std::vector<float> stretch(const std::vector<float>& x, double ratio) {
    constexpr int H = 16, P = 512; std::vector<double> t((P + 1) * 2 * H);
    for (int p = 0; p <= P; p++) for (int j = 0; j < 2 * H; j++) { const double d = j - H + 1 - p / (double)P; t[(size_t)(p * 2 * H + j)] = sinc(d) * hump(d / H); }
    std::vector<float> y(x.size(), 0.f); const long n = (long)x.size();
    for (long i = 0; i < n; i++) {
        const double q = i * ratio; const long a = (long)std::floor(q); const double u = (q - a) * P; const int p = (int)u; const double f = u - p; double s = 0;
        for (int j = 0; j < 2 * H; j++) { const long k = a + j - H + 1; if (k >= 0 && k < n) s += x[(size_t)k] * (t[(size_t)(p * 2 * H + j)] * (1 - f) + t[(size_t)((p + 1) * 2 * H + j)] * f); }
        y[(size_t)i] = (float)s;
    }
    return y;
}
inline double widthOf(double hz) { return 1 / (hz < 200 ? 24.0 : hz > 2000 ? 6.0 : 24 - 18 * std::log(hz / 200) / std::log(10.0)); }   // smoothed so many octaves to each side
}  // namespace detail

// The same noise at every rate, each octave equally loud, its peaks held down (about 9 dB over its loudness): made once at 48 kHz
inline std::vector<double> pinkNoise(double rate, size_t n) {
    constexpr size_t N = 1u << 19; constexpr double at = 48000;                // 10.9 s, longer than that it begins again
    static const std::vector<float> one = [] {
        dsp::RealFft<double> f(N); std::vector<double> x(N); std::vector<std::complex<double>> X(f.bins()); std::mt19937 q(421);
        const auto want = [](size_t k) { const double hz = k * at / N; return hz < kFrom || hz > 21000 ? 0 : 1 / std::sqrt(hz); };
        for (size_t k = 0; k < X.size(); k++) X[k] = std::polar(want(k), 2 * kPi * (q() / 4294967296.0));
        for (int turn = 0; turn < 12; turn++) {
            f.inverse(X.data(), x.data()); double e = 0; for (double v : x) e += v * v; const double top = 2.6 * std::sqrt(e / N);
            for (double& v : x) v = std::clamp(v, -top, top);
            f.forward(x.data(), X.data()); for (size_t k = 0; k < X.size(); k++) { const double a = std::abs(X[k]); X[k] = a > 0 ? X[k] * (want(k) / a) : 0; }
        }
        f.inverse(X.data(), x.data()); double top = 0; for (double v : x) top = std::max(top, std::fabs(v));
        std::vector<float> o(N); for (size_t i = 0; i < N; i++) o[i] = (float)(x[i] / top);
        return o;
    }();
    std::vector<float> s(one.begin(), one.begin() + (long)std::min(N, (size_t)(std::max(n / rate, (double)n / at) * at) + 64));
    if (std::fabs(rate - at) > 1) s.resize(std::max(s.size(), n), 0.f), s = detail::stretch(s, at / rate);
    std::vector<double> o(n); for (size_t i = 0; i < n; i++) o[i] = i < s.size() ? s[i] : 0;
    return o;
}

// What the room alone sounds like: what lies in each point's band, as the level of one tone, dB of full scale
inline std::vector<double> noiseOf(const float* x, size_t n, double rate) {
    size_t m = 1; while (m * 2 <= n) m *= 2;
    std::vector<double> o(kPoints, -120.0); if (m < 256) return o;
    dsp::RealFft<double> f(m); std::vector<double> y(m); std::vector<std::complex<double>> Y(f.bins()); double all = 0;
    for (size_t i = 0; i < m; i++) { const double w = 0.5 - 0.5 * std::cos(2 * kPi * i / m); y[i] = x[i] * w; all += w * w; }
    f.forward(y.data(), Y.data());
    for (int k = 0; k < kPoints; k++) {
        const double w = std::max(detail::widthOf(pointHz(k)), 1.0 / 12), a = pointHz(k) * std::pow(2, -w) * m / rate, b = pointHz(k) * std::pow(2, w) * m / rate; double s = 0;
        for (size_t j = (size_t)std::max(0.0, std::floor(a)); j <= b + 1 && j < Y.size(); j++) s += std::max(0.0, std::min(b, j + 0.5) - std::max(a, j - 0.5)) * dsp::power(Y[j]);
        o[(size_t)k] = s > 0 ? 10 * std::log10(4 * s / (all * m) + 1e-12) : -120;
    }
    return o;
}

// The curve grows while the sweep still plays: each point as soon as the sweep has gone past it, by listening only to the
// frequency that plays just then. Much like the finished curve, which takes its place at the end: 3 to 4 dB rougher.
struct Live {
    Plan plan; double rate = 48000; double late = -1; std::vector<int> next; std::vector<std::vector<double>> db; std::vector<double> noise; std::vector<double> made; double looked = 0; int looks = 0;   // looks: how often noise was looked at, each time the whole curve anew
    void begin(const Plan& p, double r) { plan = p; rate = r; late = -1; next.assign((size_t)p.speakers, 0); db.assign((size_t)p.speakers, std::vector<double>(kPoints, NAN)); noise.clear(); made = p.noise ? p.body(r) : std::vector<double>(); looked = 0; looks = 0; }
    // x: all that was recorded so far. true = there is something new
    bool feed(const float* x, size_t n) {
        const double now = n / rate; bool more = false;
        if (noise.empty() && now >= Plan::kTick) { const size_t a = (size_t)(0.05 * rate); noise = noiseOf(x + a, (size_t)(Plan::kTick * rate) - a, rate); more = true; }
        if (late < 0) {
            const double until = Plan::kTick + Plan::kTickLen + 0.3; if (now < until) return more;
            const size_t a = (size_t)(Plan::kTick * rate); double strong = 0;
            const size_t at = detail::find(std::vector<double>(x + a, x + n), plan.ticks(rate), &strong);
            if (strong < 12 && now < Plan::kLeft + plan.seconds * 0.5) return more;
            late = strong < 12 ? 0 : at / rate;
        }
        if (plan.noise) return look(x, n) || more;
        for (size_t c = 0; c < next.size(); c++) for (; next[c] < kPoints; next[c]++) {
            const double hz = pointHz(next[c]); if (hz > plan.topOf(rate) * 0.97) { next[c] = kPoints; break; }
            const double w = std::max(1.0 / 24, detail::widthOf(hz)), t0 = plan.timeOf(hz * std::pow(2, -w), rate), t1 = std::min(plan.seconds, plan.timeOf(hz * std::pow(2, w), rate)), at = plan.start((int)c) + late;
            if (now < at + t1 + 0.005) break;
            // short looks one after another, as short as lets in the echoes the finished curve counts, and their powers averaged
            const double a = at + std::max(0.0, t0), b = at + t1, look = std::min(b - a, std::max(plan.seconds / std::log(plan.topOf(rate) / kFrom) / 24, 4 / hz)); const int parts = std::max(1, (int)std::ceil(2 * (b - a) / look) - 1); double power = 0;
            for (int part = 0; part < parts; part++) {
                const long i0 = (long)std::ceil((a + (parts > 1 ? part * (b - a - look) / (parts - 1) : 0)) * rate), len = (long)(look * rate); double re = 0, im = 0, all = 0;
                for (long i = std::max(0l, i0); i < i0 + len && i < (long)n; i++) { const double p = plan.phase(i / rate - at, rate), h = 0.5 - 0.5 * std::cos(2 * kPi * (i - i0) / (double)len); re += h * x[i] * std::cos(p); im += h * x[i] * std::sin(p); all += h; }
                if (all > 0) power += 4 * (re * re + im * im) / (all * all) / parts;
            }
            db[c][(size_t)next[c]] = 10 * std::log10(power + 1e-18); more = true;
        }
        return more;
    }
    // Noise has every pitch at once: the whole curve is there early and gets calmer. Three times a second, what came in against what was played
    bool look(const float* x, size_t n) {
        const double now = n / rate; size_t c = next.size(); while (c-- > 0) if (now > plan.start((int)c) + late + 0.4) break;
        if (c >= next.size() || now < looked + 0.33 || next[c] < 0) return false;
        const size_t a = (size_t)((plan.start((int)c) + late) * rate), len = std::min({n - a, made.size()}); size_t m = 1; while (m < len) m *= 2;
        looked = now; dsp::RealFft<double> f(m); std::vector<double> y(m); std::vector<std::complex<double>> A(f.bins()), B(f.bins());
        const auto put = [&](auto* v, auto& to) { for (size_t i = 0; i < m; i++) y[i] = i < len ? v[i] * (0.5 - 0.5 * std::cos(2 * kPi * i / len)) : 0; f.forward(y.data(), to.data()); };
        put(x + a, A); put(made.data(), B);
        for (int k = 0; k < kPoints; k++) {
            const double hz = pointHz(k); if (hz > plan.topOf(rate) * 0.97) break;
            const double w = std::max(1.0 / 12, detail::widthOf(hz)), p = hz * std::pow(2, -w) * m / rate, q = std::max(p + 1, hz * std::pow(2, w) * m / rate); double in = 0, out = 1e-30;
            for (size_t j = (size_t)p; j <= (size_t)q && j < A.size(); j++) in += dsp::power(A[j]), out += dsp::power(B[j]);
            db[c][(size_t)k] = 10 * std::log10(in / out + 1e-18);
        }
        looks++; if (len == made.size()) next[c] = -1;                         // all of it heard
        return true;
    }
};

// The curve of a side is not the whole echo at every frequency. In the bass, where a room rings and the ear hears all of it, 0.6 s
// count; from there on fewer and fewer cycles, down to 4 ms in the highs, where the ear tells the speaker from the room.
inline Spot measure(const std::vector<float>& heard, double rate, const Plan& plan = {}) {
    Spot r; const double topOf = plan.topOf(rate); const size_t want = (size_t)std::llround(plan.length() * rate);
    if (heard.size() + (size_t)(0.6 * rate) < want) return r;
    double most = 0; size_t full = 0;
    for (float v : heard) { most = std::max(most, (double)std::fabs(v)); full += std::fabs(v) >= 0.999f; }
    if (most < 1e-5) return r;
    if (full > 8) { r.fault = Fault::clipped; return r; }
    { const size_t a = (size_t)(0.05 * rate); r.noise = noiseOf(heard.data() + a, (size_t)(Plan::kTick * rate) - a, rate); }
    // ---- the ticks: when sound arrives at all, and how far the two clocks run apart
    const std::vector<double> tick = plan.ticks(rate); std::vector<float> made; const std::vector<float>* rec = &heard;
    const size_t t1 = (size_t)std::llround(Plan::kTick * rate), t2 = (size_t)std::llround(plan.tick2() * rate); double strong = 0;
    const size_t late = detail::find(std::vector<double>(heard.begin() + (long)t1, heard.begin() + (long)std::min(heard.size(), t1 + (size_t)(1.1 * rate))), tick, &strong);
    if (strong > 12) {
        r.tickLateMs = late / rate * 1000;
        const size_t pre = std::min(late + t1, (size_t)(0.02 * rate)), len = (size_t)(0.25 * rate); std::vector<double> a, b;
        for (size_t i = 0; i < len; i++) { const size_t p = t1 + late - pre + i, q = t2 + late - pre + i; a.push_back(p < heard.size() ? heard[p] : 0); b.push_back(q < heard.size() ? heard[q] : 0); }
        double aa = 0, bb = 0, ab = 0; const double by = detail::shift(a, b); const long s = std::lround(by);
        for (long i = 0; i < (long)len; i++) if (i + s >= 0 && i + s < (long)len) aa += a[(size_t)i] * a[(size_t)i], bb += b[(size_t)(i + s)] * b[(size_t)(i + s)], ab += a[(size_t)i] * b[(size_t)(i + s)];
        r.sway = 10 * std::log10((bb + 1e-30) / (aa + 1e-30)); const double ppm = by / (double)(t2 - t1) * 1e6;
        r.tickMatch = ab / std::sqrt((aa + 1e-30) * (bb + 1e-30));
        if (r.tickMatch > 0.5) {
            if (std::fabs(ppm) > kMostPpm) { r.fault = Fault::gap; r.ppm = ppm; return r; }
            r.ppm = ppm; if (std::fabs(ppm) > 1) { made = detail::stretch(heard, 1 + ppm * 1e-6); rec = &made; }
        } else {                                                               // not where it should be: is it somewhere else?
            const size_t from = t2 + late - std::min(t2 + late, (size_t)rate); double there = 0;
            if (from < heard.size()) { const size_t at = from + detail::find(std::vector<double>(heard.begin() + (long)from, heard.end()), tick, &there); if (there > 12 && std::fabs((double)at - (double)(t2 + late)) > 0.05 * rate) { r.fault = Fault::gap; return r; } }
        }
    }
    // ---- the room's answer to one click, every speaker in one go: they lie a sweep apart
    const std::vector<double> s = plan.body(rate); size_t n = 1; while (n < rec->size() + s.size()) n *= 2;
    dsp::RealFft<double> f(n); std::vector<double> x(n, 0.0); std::vector<std::complex<double>> S(f.bins()), R(f.bins());
    std::copy(s.begin(), s.end(), x.begin()); f.forward(x.data(), S.data());
    std::fill(x.begin(), x.end(), 0.0); std::copy(rec->begin(), rec->end(), x.begin()); f.forward(x.data(), R.data());
    const double lo = kFrom * n / rate, hi = topOf * n / rate; double top = 0;
    for (size_t k = (size_t)lo; k < hi; k++) top = std::max(top, dsp::power(S[k]));
    for (size_t k = 0; k < R.size(); k++) {
        const double edge = smoothstep(lo * 0.6, lo, (double)k) * (1 - smoothstep(hi * 0.96, hi * 1.02, (double)k));
        R[k] = edge <= 0 ? 0 : R[k] * std::conj(S[k]) / (dsp::power(S[k]) + top * 1e-6) * edge;
    }
    f.inverse(R.data(), x.data());
    const auto X = [&](long i) { const long m = (long)n; return x[(size_t)(((i % m) + m) % m)]; };
    size_t m = 1; while (m < (size_t)(0.61 * rate)) m *= 2;
    dsp::RealFft<double> g(m); std::vector<double> y(m); std::vector<std::complex<double>> Y(g.bins());
    constexpr int kWins = 9; const auto winSec = [](int j) { return 0.6 / std::pow(2.0, kWins - 1 - j); };   // 2.3 ms to 0.6 s
    const auto spectrum = [&](long from) {                                     // power at every point, each with the piece of time that is its own
        std::vector<std::vector<double>> all;
        for (int j = 0; j < kWins; j++) {
            const long len = (long)(winSec(j) * rate), pre = (long)(std::min(0.004, winSec(j) / 3) * rate); std::fill(y.begin(), y.end(), 0.0);
            for (long i = -pre; i < len; i++) y[(size_t)(i + pre)] = X(from + i) * (i < 0 ? 0.5 + 0.5 * std::cos(kPi * i / pre) : i > len / 2 ? 0.5 + 0.5 * std::cos(kPi * (i - len / 2.0) / (len / 2.0)) : 1);
            g.forward(y.data(), Y.data()); std::vector<double> p(kPoints);
            for (int k = 0; k < kPoints; k++) {
                const double hz = pointHz(k), wide = detail::widthOf(hz), a = hz * std::pow(2, -wide) * m / rate, b = hz * std::pow(2, wide) * m / rate; double sum = 0, weight = 0;
                for (size_t q = (size_t)std::max(0.0, std::floor(a)); q <= b + 1 && q < Y.size(); q++) { const double w = std::max(0.0, std::min(b, q + 0.5) - std::max(a, q - 0.5)); sum += w * dsp::power(Y[q]); weight += w; }
                p[(size_t)k] = weight > 0 ? sum / weight : 0;
            }
            all.push_back(std::move(p));
        }
        std::vector<double> o(kPoints);
        for (int k = 0; k < kPoints; k++) {
            const double t = std::clamp(24 / pointHz(k), 0.004, 0.6), j = std::clamp(kWins - 1 + std::log2(t / 0.6), 0.0, kWins - 1.0); const int a = std::min(kWins - 2, (int)j); const double u = j - a;
            o[(size_t)k] = all[(size_t)a][(size_t)k] * (1 - u) + all[(size_t)a + 1][(size_t)k] * u;
        }
        return o;
    };
    const auto energy = [&](long a, long len) { double e = 0; for (long i = a; i < a + len; i++) e += X(i) * X(i); return e; };
    const double octave = plan.seconds / std::log(topOf / kFrom); std::vector<double> hush;
    r.side.resize((size_t)plan.speakers);
    for (int c = 0; c < plan.speakers; c++) {
        const long nominal = (long)std::llround(plan.start(c) * rate) + (strong > 12 ? (long)late : 0), a = nominal - (long)(strong > 12 ? 0.02 * rate : 0), b = nominal + (long)((strong > 12 ? 0.25 : 1.0) * rate); long p = a;
        for (long i = a; i < b; i++) if (std::fabs(X(i)) > std::fabs(X(p))) p = i;
        for (long i = a; i < p; i++) if (std::fabs(X(i)) > 0.5 * std::fabs(X(p))) { const long e = std::min(p, i + (long)(0.0004 * rate)); long q = i; for (long j = i; j <= e; j++) if (std::fabs(X(j)) > std::fabs(X(q))) q = j; p = q; break; }   // the direct sound, not a stronger reflection
        Side& o = r.side[(size_t)c];
        const double exact = p + detail::top3(std::fabs(X(p - 1)), std::fabs(X(p)), std::fabs(X(p + 1)));
        o.arriveMs = (exact - std::llround(plan.start(c) * rate)) / rate * 1000;
        // the bass and the middle as sound, at 4 kHz
        const double fc = 1800, reach = 0.012;
        for (int i = 0; i < kLowLen; i++) {
            const double t = exact / rate - kLowPre + i / kLowRate; double sum = 0; const double fade = i > kLowLen - 400 ? 0.5 + 0.5 * std::cos(kPi * (i - kLowLen + 400) / 400.0) : i < 40 ? i / 40.0 : 1;
            for (long q = (long)std::ceil((t - reach) * rate), e = (long)((t + reach) * rate); q <= e; q++) { const double d = t - q / rate; sum += X(q) * detail::sinc(2 * fc * d) * detail::hump(d / reach); }
            o.low.push_back((float)(sum * 2 * fc / kLowRate * fade));
        }
        // noise: the same piece of time 1.7 s before the last speaker's answer, where nothing of it can be
        if (hush.empty()) hush = spectrum((long)std::llround(plan.start(plan.speakers - 1) * rate) + (long)late - (long)(std::min(1.7, plan.seconds * 0.45) * rate));
        const std::vector<double> pw = spectrum(p); std::vector<double> mid;
        for (int k = 0; k < kPoints; k++) {
            const double hz = pointHz(k), noise = hush[(size_t)k], net = std::max(pw[(size_t)k] - noise, 0.05 * pw[(size_t)k]);
            o.db.push_back(10 * std::log10(net + 1e-20)); o.clean.push_back(hz > topOf * 0.97 ? 0 : std::min(99.0, 10 * std::log10((pw[(size_t)k] + 1e-20) / (noise + 1e-20))));
            if (hz > std::max(100.0, plan.partFrom * 1.2) && hz < (plan.partTo > 0 ? std::min(8000.0, std::max(150.0, plan.partTo / 1.2)) : std::max(8000.0, plan.partFrom * 2))) mid.push_back(o.clean.back());
        }
        std::nth_element(mid.begin(), mid.begin() + (long)mid.size() / 2, mid.end()); o.clear = mid[mid.size() / 2];
        // distortion: the second and third harmonic arrive before the sound itself
        const long len = (long)(0.08 * rate), pre = (long)(0.004 * rate); const double none = energy(p - (long)(octave * std::log(6.0) * rate) - pre, len), e1 = energy(p - pre, len);
        double e = 0; for (double h : {2.0, 3.0}) e += std::max(0.0, energy(p - (long)(octave * std::log(h) * rate) - pre, len) - none);
        if (!plan.noise) o.dirt = std::max(-99.0, 10 * std::log10(e / (e1 + 1e-30) + 1e-12));
    }
    r.lateMs = 1e9; r.clear = 99; r.takes = 1; double best = -99;
    for (size_t c = 0; c < r.side.size(); c++) { r.lateMs = std::min(r.lateMs, r.side[c].arriveMs); best = std::max(best, r.side[c].clear); if (r.side[c].clear < r.clear) r.clear = r.side[c].clear, r.missing = (int)c; }
    r.fault = best < 12 ? Fault::quiet : r.clear < 9 ? Fault::side : Fault::none; if (r.fault != Fault::side) r.missing = -1;
    return r;
}

// A microphone's own curve, as its maker gives it: lines of "Hz dB", with commas or blanks, anything else is passed over
struct Mic {
    std::vector<std::pair<double, double>> at;                                 // Hz, dB that the microphone adds
    bool ok() const { return at.size() > 3; }
    double db(double hz) const {
        if (at.empty()) return 0;
        if (hz <= at.front().first) return at.front().second;
        for (size_t i = 1; i < at.size(); i++) if (hz <= at[i].first) { const double u = std::log(hz / at[i - 1].first) / std::log(at[i].first / at[i - 1].first); return at[i - 1].second * (1 - u) + at[i].second * u; }
        return at.back().second;
    }
    static Mic read(const std::string& text) {
        Mic m; size_t p = 0;
        while (p < text.size()) {
            size_t e = text.find_first_of("\r\n", p); if (e == std::string::npos) e = text.size();
            double v[2] = {0, 0}; int n = 0; size_t i = p; bool good = true;
            while (i < e && n < 2 && good) {                                   // by hand: strtod reads a decimal comma in some languages
                while (i < e && (text[i] == ' ' || text[i] == '\t' || text[i] == ',' || text[i] == ';')) i++;
                if (i >= e) break;
                double sign = 1, x = 0, unit = 1; bool dot = false, any = false; if (text[i] == '-' || text[i] == '+') sign = text[i++] == '-' ? -1 : 1;
                for (; i < e && ((text[i] >= '0' && text[i] <= '9') || (text[i] == '.' && !dot)); i++) { if (text[i] == '.') { dot = true; continue; } any = true; if (dot) x += (text[i] - '0') * (unit /= 10); else x = x * 10 + (text[i] - '0'); }
                if (any && i + 1 < e && (text[i] == 'e' || text[i] == 'E')) { i++; double es = 1; int q = 0; if (text[i] == '-' || text[i] == '+') es = text[i++] == '-' ? -1 : 1; for (; i < e && text[i] >= '0' && text[i] <= '9'; i++) q = std::min(99, q * 10 + (text[i] - '0')); x *= std::pow(10, es * q); }
                good = any && (i >= e || text[i] == ' ' || text[i] == '\t' || text[i] == ',' || text[i] == ';'); if (good) v[n++] = sign * x;
            }
            if (good && n == 2 && v[0] >= 1 && v[0] < 100000 && std::fabs(v[1]) < 60 && (m.at.empty() || v[0] > m.at.back().first)) m.at.push_back({v[0], v[1]});
            p = e + 1;
        }
        if (!m.ok()) { m.at.clear(); return m; }
        double mid = 0; int n = 0; for (int k = 0; k < kPoints; k++) if (pointHz(k) > 500 && pointHz(k) < 2000) mid += m.db(pointHz(k)), n++;
        for (auto& a : m.at) a.second -= mid / n;                              // some files hold the sensitivity in it: only the shape counts
        return m;
    }
};

// The usual kinds of microphone. Their curves are typical ones, not anybody's own: good enough to not take the microphone's
// shape for the room's, and outside from..to nothing is corrected at all. trust: how much its highs count (Options::mic);
// strength: how much of the correction such a microphone is good for.
struct MicKind { const char* id; double from, to, trust, strength; std::vector<std::pair<double, double>> curve; bool sways = false; };   // sways: it changes its loudness by itself, so it is measured with noise
inline const std::vector<MicKind>& micKinds() {
    static const std::vector<MicKind> all = {
        {"measure", 20, 20000, 0.8, 1, {}},
        {"omni", 25, 18000, 0.7, 1, {}},                                       // a small condenser that hears all round
        {"studio", 80, 12000, 0.5, 1, {{50, -3}, {80, -1.5}, {200, 0}, {4000, 0}, {8000, 3}, {12000, 3}}},
        {"stage", 100, 8000, 0.4, 1, {{60, -8}, {100, -4}, {200, -1}, {400, 0}, {1000, 0}, {2000, 2}, {4000, 5}, {6000, 5}, {8000, 3}, {10000, 2}}},
        {"shotgun", 100, 10000, 0.4, 1, {{80, -4}, {150, -1}, {300, 0}, {10000, 0}}},
        {"lavalier", 50, 10000, 0.4, 1, {{50, 0}, {2000, 0}, {5000, 2}, {8000, 4}, {12000, 4}}},
        {"phone", 100, 8000, 0.4, 1, {}, true},
        {"computer", 200, 6000, 0.3, 0.5, {}, true},
        {"headset", 300, 5000, 0.3, 0.5, {}, true},
    };
    return all;
}
inline const MicKind& micKind(const std::string& id) { for (const MicKind& m : micKinds()) if (id == m.id) return m; return micKinds()[1]; }

// A microphone that hears one way only (shotgun, most stage and studio ones), aimed at the speakers and then away from them at
// the same spot. What such a one hears is a + b * cos(angle), so the two sounds added are 2a from every side: in the bass it has
// become one that hears all round. Up to 500 Hz that sound counts, up to 2 kHz the power of all takes, above it only the first,
// because there nothing but the way it is aimed at tells the speaker from the room. up: a third take, aimed at the ceiling.
inline Spot joined(const Spot& at, const Spot& away, const Spot& up = {}) {
    if (!at.ok() || !away.ok() || at.side.size() != away.side.size()) return at;
    Spot r = at; const bool third = up.ok() && up.side.size() == at.side.size();
    for (size_t c = 0; c < r.side.size(); c++) {
        Side& s = r.side[c]; const Side &a = at.side[c], &b = away.side[c]; if (a.low.size() != (size_t)kLowLen || b.low.size() != (size_t)kLowLen) continue;
        std::vector<float> sum((size_t)kLowLen); for (size_t i = 0; i < sum.size(); i++) sum[i] = a.low[i] + b.low[i];
        std::vector<double> all(kPoints), power(kPoints); double by = 0, bp = 0; int n = 0, np = 0;
        for (int k = 0; k < kPoints; k++) {
            const double hz = pointHz(k); double p = std::pow(10, a.db[(size_t)k] / 10) + std::pow(10, b.db[(size_t)k] / 10); if (third) p += std::pow(10, up.side[c].db[(size_t)k] / 10);
            power[(size_t)k] = 10 * std::log10(p / (third ? 3 : 2)); if (hz > 1500 && hz < 3000) bp += a.db[(size_t)k] - power[(size_t)k], np++;
            if (hz > 1200) continue;
            double pa = 0, ps = 0; const double wide = detail::widthOf(hz);
            for (int j = -2; j <= 2; j++) { const double q = 2 * kPi * hz * std::pow(2, j * wide / 3) / kLowRate; std::complex<double> za(0, 0), zs(0, 0); const std::complex<double> turn = std::polar(1.0, -q); const size_t len = (size_t)((kLowPre + std::clamp(24 / hz, 0.03, 0.6)) * kLowRate); for (size_t i = len; i-- > 0;) za = za * turn + (double)a.low[i], zs = zs * turn + (double)sum[i]; pa += dsp::power(za), ps += dsp::power(zs); }
            all[(size_t)k] = a.db[(size_t)k] + 10 * std::log10((ps + 1e-30) / (pa + 1e-30));
            if (hz > 300 && hz < 700) by += power[(size_t)k] - all[(size_t)k], n++;
        }
        bp /= np; by = by / n + bp;                                            // each part level with the next
        for (int k = 0; k < kPoints; k++) {
            const double hz = pointHz(k), u = smoothstep(std::log(350.0), std::log(700.0), std::log(hz)), v = smoothstep(std::log(1500.0), std::log(3000.0), std::log(hz));
            s.db[(size_t)k] = (hz > 1200 ? 0 : (all[(size_t)k] + by) * (1 - u)) + (power[(size_t)k] + bp) * u * (1 - v) + a.db[(size_t)k] * v;
            s.clean[(size_t)k] = std::min(a.clean[(size_t)k], 99.0);
        }
        s.low = sum;
    }
    r.takes = at.takes + away.takes + (third ? up.takes : 0); return r;
}

}  // namespace room
}  // namespace al
