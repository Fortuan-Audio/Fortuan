// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Room correction, second half: from what was heard at a few spots (al_roomfit.h) to what the speakers get. Not for the sound
// thread. What it does, in this order (reasons and sources: docs/native-ui/room-correction.md):
//   1. the spots' average for each speaker, by power; spot 1 may count more; a spot weighs less where noise covers it
//   2. below 80 Hz all speakers together: there music is mono, and what counts is what they make of the room in common
//   3. the way to the target sound, held back where the spots disagree: what differs from spot to spot is no fault of the speaker
//   4. peaks are cut, holes hardly filled: only wide ones that are there at every spot, never below the speaker's own end
//   5. above the room's own range (Options::detail) broad strokes only, nearly alike for left and right, so the picture stands still
//   6. how fine it follows the curve is tried out: worked out from all spots but one, judged at that one, for each spot in turn
//   7. bells (no delay at all), a level and a delay for each speaker so that all arrive alike at spot 1
//   8. on wish the timing: the part of the phase that bells can't reach and all spots share, by a filter that costs kPhaseMs of
//      delay; checked at every spot for sound before the sound, and taken back until there is none
#pragma once
#include "al_roomfit.h"

namespace al {
namespace room {

struct Bell { double hz, db, q; int type = 0; };   // type: 0 bell, 1 low shelf, 2 high shelf (a headphone's curve)
constexpr int kMostBells = 24;
constexpr double kPhaseMs = 20;                                                // the timing filter's own delay
constexpr int kPhasePoints = 145;                                              // it ends at pointHz(144), about 1.2 kHz

// A bell as it is on paper, at any rate: the engine's come within 0.1 dB of it up to 16 kHz (dsp::Biquad::trueBell)
inline double bellDb(const Bell& b, double hz) {
    const double x = hz / b.hz, A = std::pow(10, b.db / 40), u = (1 - x * x) * (1 - x * x), v = x * x / (b.q * b.q);
    return 10 * std::log10((u + v * A * A) / (u + v / (A * A)));
}

struct Options {
    double bass = 3, tilt = -0.8;                                              // target: dB more below 105 Hz; dB an octave above 200 Hz, as the whole room is heard
    double more = 0;                                                           // dB more below 105 Hz on top, as a matter of taste: no hole to fill, so none of the limits for holes
    double boost = 4, cut = 12;                                                // the most a hole is lifted and a peak is cut, dB
    double from = 20, to = 20000;                                              // correct only here
    double detail = 300;                                                       // up to here the room is followed closely
    double first = 2;                                                          // what spot 1 counts against the others
    double mic = 0.5;                                                          // trust in the microphone's highs: 0.5 any, 0.8 a measuring one, 1 with its own curve
    bool align = true, timing = false;                                         // one arrival and one level for both speakers; the phase
    double strength = 1;                                                       // how much of the correction at all
    Mic curve; int bells = 18;
    // the microphone: its kind, and its own curve where there is a file
    void use(const MicKind& m, const Mic& own = {}) {
        if (own.ok()) { from = std::max(from, own.at.front().first), to = std::min(to, own.at.back().first), mic = 1, curve = own; return; }
        from = std::max(from, m.from); to = std::min(to, m.to); mic = m.trust; strength = m.strength; curve.at = m.curve;
    }
};
struct FitSide {
    std::vector<Bell> bells; double gain = 0, lateMs = 0;                      // dB (never above 0) and delay, for one level and one arrival
    std::vector<double> before, after, spread, correction, phase;              // dB round 0; phase in radians up to kPhasePoints, empty = none
};
struct Ring { double hz, before, after; };                                     // how long the bass takes to die away by 60 dB, ms
struct Fit {
    bool ok = false; std::vector<FitSide> side; double trim = 0, low = 20, high = 20000, loud = 0;   // trim: dB before everything, so nothing goes over; loud: what music gets louder by, with it all
    std::vector<double> target; std::vector<Ring> ring;
    double was = 0, holds = 0, now = 0;                                        // dB off the target in the middle of the way: before; at a place it was not measured at; at the spots
    double timedMs = 0, timedWasMs = 0;                                        // how far bass and middle arrive apart, with and without the timing filter
    double guard = 0;                                                          // a small speaker: what lies below (Hz) it can't play, and only gets hot from; 0 = none
};

namespace detail {
struct Table {                                                                 // log-frequency smoothing: a triangle of so many octaves to each side
    static std::vector<double> smooth(const std::vector<double>& v, double oct) {
        const int h = (int)std::lround(oct * 24), n = (int)v.size(); if (h < 1) return v; std::vector<double> o(v.size());
        for (int k = 0; k < n; k++) { double s = 0, w = 0; for (int j = std::max(0, k - h); j <= std::min(n - 1, k + h); j++) { const double q = h + 1 - std::abs(j - k); s += q * v[(size_t)j]; w += q; } o[(size_t)k] = s / w; }
        return o;
    }
};
template <class F> double middle(F value, double a, double b) { std::vector<double> v; for (int k = 0; k < kPoints; k++) if (pointHz(k) >= a && pointHz(k) <= b) v.push_back(value((size_t)k)); if (v.empty()) return 0; std::nth_element(v.begin(), v.begin() + (long)v.size() / 2, v.end()); return v[v.size() / 2]; }

// the best few bells for a wanted curve: the largest thing first, then all of them moved a little until nothing gets better
inline std::vector<Bell> bellsFor(const std::vector<double>& want, const std::vector<double>& weight, int most, double low, double high, double boost, double cut, double stop) {
    const size_t N = kPoints; std::vector<Bell> bells; std::vector<std::vector<double>> part; std::vector<double> have(N, 0), c(N);
    std::vector<double> hz(N); for (size_t k = 0; k < N; k++) hz[k] = pointHz((int)k);
    if (low > high) return bells;   // a calibration that covers only a narrow low band leaves no room for a bell here
    const auto curve = [&](const Bell& b, std::vector<double>& o) { for (size_t k = 0; k < N; k++) o[k] = bellDb(b, hz[k]); };
    const auto cost = [&](size_t i, const std::vector<double>& mine) { double s = 0; for (size_t k = 0; k < N; k++) { const double d = want[k] - (have[k] - part[i][k] + mine[k]); s += weight[k] * d * d; } return s; };
    const auto improve = [&](size_t i, double step) {
        double best = cost(i, part[i]);
        for (int way = 0; way < 6; way++) {
            Bell b = bells[i]; const double up = way & 1 ? 1 : -1;
            if (way < 2) b.hz *= std::pow(2, up * step / 3); else if (way < 4) b.db += up * step * 2; else b.q *= std::pow(2, up * step);
            b.hz = std::clamp(b.hz, low, high); b.db = std::clamp(b.db, -cut, boost); b.q = std::clamp(b.q, 0.4, b.db > 0 ? 3.0 : 12.0);
            curve(b, c); const double now = cost(i, c); if (now >= best) continue;
            best = now; for (size_t k = 0; k < N; k++) have[k] += c[k] - part[i][k];
            part[i] = c; bells[i] = b;
        }
    };
    boost += 2; double left = 1e30;                                            // together they never go higher than wanted
    for (int n = 0; n < most; n++) {
        size_t at = 0; double top = 0;                                         // the largest thing left, over an eighth of an octave
        for (size_t k = 1; k + 1 < N; k++) { const double e = std::fabs(want[k - 1] - have[k - 1] + want[k] - have[k] + want[k + 1] - have[k + 1]) / 3 * weight[k]; if (e > top) top = e, at = k; }
        if (top < stop) break;
        const double e = want[at] - have[at]; size_t a = at, b = at;
        while (a > 0 && (want[a] - have[a]) / e > 0.5) a--;
        while (b + 1 < N && (want[b] - have[b]) / e > 0.5) b++;
        bells.push_back({std::clamp(hz[at], low, high), std::clamp(e, -cut, boost), std::clamp(1.4 / std::max(0.08, (double)(b - a) / 24), 0.4, e > 0 ? 3.0 : 12.0)});
        part.emplace_back(N); curve(bells.back(), part.back()); for (size_t k = 0; k < N; k++) have[k] += part.back()[k];
        for (double step = 0.5; step > 0.03; step *= 0.6) for (size_t i = 0; i < bells.size(); i++) improve(i, step);
        const double now = cost(0, part[0]); if (now > left * 0.985) break;     // more of them change nothing
        left = now;
    }
    for (double step = 0.25; step > 0.01; step *= 0.7) for (size_t i = 0; i < bells.size(); i++) improve(i, step);
    bells.erase(std::remove_if(bells.begin(), bells.end(), [](const Bell& b) { return std::fabs(b.db) < 0.3; }), bells.end());
    std::sort(bells.begin(), bells.end(), [](const Bell& a, const Bell& b) { return a.hz < b.hz; });
    return bells;
}
inline double bellsDb(const std::vector<Bell>& v, double hz) { double e = 0; for (const Bell& b : v) e += bellDb(b, hz); return e; }
// one bell on a sound at any rate, by the cookbook; only for the bass at 4 kHz, where it is exact enough
inline void ringBell(std::vector<double>& x, const Bell& b, double rate) {
    const double w = 2 * kPi * b.hz / rate, c = std::cos(w), al = std::sin(w) / (2 * b.q), A = std::pow(10, b.db / 40), a0 = 1 + al / A; double u = 0, v = 0;
    for (double& i : x) { const double y = ((1 + al * A) * i + u) / a0; u = -2 * c * i + 2 * c * y + v; v = (1 - al * A) * i - (1 - al / A) * y; i = y; }
}
inline double decayMs(std::vector<double> x, double hz, double rate) {         // a third of an octave wide, how long until 60 dB down, from the first 20 of them
    const double w = 2 * kPi * hz / rate, c = std::cos(w), al = std::sin(w) / (2 * 4.3); double u = 0, v = 0;
    for (double& i : x) { const double y = (al * i + u) / (1 + al); u = 2 * c * y + v; v = -al * i - (1 - al) * y; i = y; }
    const size_t n = x.size(), end = n - 500; double all = 0; std::vector<double> e(end); for (size_t i = end; i-- > 0;) e[i] = all += x[i] * x[i];
    size_t from = 0; while (from + 1 < end && e[from] > all * 0.6) from++;
    size_t a = from, b = from; while (a + 1 < end && e[a] > all * 0.316) a++; while (b + 1 < end && e[b] > all * 0.0316) b++;   // -5 to -15 dB
    return (double)(b - a) / rate * 1000 * 6;
}
}  // namespace detail

// the timing filter at a rate: what kPhaseMs of delay buys. n samples, its middle at kPhaseMs
inline std::vector<float> phaseFir(const std::vector<double>& phase, double rate) {
    if (phase.size() < 3) return {};
    size_t n = 1; while (n < (size_t)(0.35 * rate)) n *= 2;
    dsp::RealFft<double> f(n); std::vector<std::complex<double>> H(f.bins()); std::vector<double> x(n); const double last = pointHz((int)phase.size() - 1);
    for (size_t k = 0; k < H.size(); k++) {
        const double hz = k * rate / n; double p = 0;
        if (hz > 0 && hz < last) { const double q = pointOf(hz); if (q <= 0) p = phase[0] * hz / kLow; else { const size_t i = std::min(phase.size() - 2, (size_t)q); p = phase[i] + (phase[i + 1] - phase[i]) * (q - (double)i); } }
        H[k] = std::polar(1.0, p);
    }
    f.inverse(H.data(), x.data()); const long mid = std::lround(kPhaseMs / 1000 * rate), len = 2 * mid + 1; std::vector<float> o((size_t)len);
    for (long i = 0; i < len; i++) { const double u = i < mid ? (double)(mid - i) / (mid + 1) : (double)(i - mid) / (len - mid), w = u < 0.6 ? 1 : 0.5 + 0.5 * std::cos(kPi * (u - 0.6) / 0.4); o[(size_t)i] = (float)(x[(size_t)((i - mid + (long)n) % (long)n)] * w); }
    return o;
}

inline Fit fit(const std::vector<Spot>& spots, const Options& o = {}) {
    using detail::Table; Fit r; const size_t N = kPoints; std::vector<const Spot*> use; std::vector<double> base; size_t S = 0;
    for (size_t i = 0; i < spots.size(); i++) {
        const Spot& s = spots[i]; bool good = s.ok() && !s.side.empty() && (S == 0 || s.side.size() == S); for (const Side& x : s.side) good = good && x.db.size() == N && x.clean.size() == N;
        if (good) { S = s.side.size(); use.push_back(&s); base.push_back(i == 0 ? std::max(1.0, o.first) : 1); }
    }
    if (use.empty()) return r;
    const size_t M = use.size(); std::vector<double> mic(N); for (size_t k = 0; k < N; k++) mic[k] = o.curve.db(pointHz((int)k));
    r.side.resize(S);
    // ---- how much each speaker is ahead and louder at spot 1
    const auto level = [&](const Spot& s, size_t c) { double p = 0; int n = 0; for (size_t k = 0; k < N; k++) if (pointHz((int)k) > 300 && pointHz((int)k) < 4000) p += s.side[c].db[k] - mic[k], n++; return p / n; };
    double last = -1e9, soon = 1e9; for (const Side& x : use[0]->side) last = std::max(last, x.arriveMs), soon = std::min(soon, x.arriveMs);
    if (o.align && last - soon > 0.1 && last - soon < 60) for (size_t c = 0; c < S; c++) r.side[c].lateMs = last - use[0]->side[c].arriveMs;   // less than 3.5 cm is the microphone standing a little aside
    // ---- each spot, each speaker, and all of them together in the bass: dB round the spot's own level
    std::vector<std::vector<std::vector<double>>> d(S + 1), w(S + 1);           // [speaker][spot][point]; the last: all together
    for (size_t i = 0; i < M; i++) {
        const Spot& s = *use[i]; std::vector<double> l(S), v(N), g(N), least(N, 1e9); double ref = 0, loudest = -1e9;
        for (size_t c = 0; c < S; c++) l[c] = level(s, c), ref += std::pow(10, l[c] / 10) / (double)S, loudest = std::max(loudest, l[c]);
        ref = 10 * std::log10(ref);
        for (size_t c = 0; c < S; c++) {
            const double shade = o.first > 1 ? 1 : std::clamp(std::pow(10, (l[c] - loudest + 6) / 10), 0.05, 1.0);   // an audience: who sits far off this speaker's way hears another one
            for (size_t k = 0; k < N; k++) { v[k] = s.side[c].db[k] - mic[k] - l[c]; g[k] = base[i] * shade * smoothstep(3, 14, s.side[c].clean[k]) + 1e-6; least[k] = std::min(least[k], g[k]); }
            d[c].push_back(v); w[c].push_back(g);
        }
        // all together: their sounds added, as far as they are kept (below 200 Hz it is used)
        bool sound = S > 1; for (const Side& x : s.side) sound = sound && x.low.size() == (size_t)kLowLen;
        for (size_t k = 0; k < N; k++) {
            const double hz = pointHz((int)k); double p = 0; for (size_t c = 0; c < S; c++) p += std::pow(10, (d[c][i][k] + l[c] - ref) / 10) / (double)S;
            if (hz < 250 && sound) {
                double both = 0, alone = 0;
                for (int j = -1; j <= 1; j++) {
                    const double q = 2 * kPi * hz * std::pow(2, j / 36.0); std::complex<double> sum(0, 0); const std::complex<double> turn = std::polar(1.0, -q / kLowRate);
                    for (size_t c = 0; c < S; c++) { std::complex<double> z(0, 0); const std::vector<float>& x = s.side[c].low; for (size_t n = x.size(); n-- > 0;) z = z * turn + (double)x[n]; alone += dsp::power(z) * (double)S; sum += z * std::polar(1.0, -q * (s.side[c].arriveMs + r.side[c].lateMs) / 1000); }
                    both += dsp::power(sum);
                }
                p *= 0.5 + 0.5 * both / (alone + 1e-30);                       // 1 = they add up entirely
            }
            v[k] = 10 * std::log10(p + 1e-20);
        }
        d[S].push_back(v); w[S].push_back(least);
    }
    // ---- the target: more bass, a gentle fall. Half the slope, because the curves leave the late echo of the highs out
    std::vector<double> wish; for (size_t k = 0; k < N; k++) { const double hz = pointHz((int)k); const double taste = o.more / (1 + std::pow(hz / 125, 3)); wish.push_back(taste); r.target.push_back(taste + o.bass / (1 + std::pow(hz / 125, 3)) + 0.5 * o.tilt * std::max(0.0, std::log2(hz / 200)) - 0.5 * o.tilt * std::log2(1000 / 200.0)); }
    struct Mean { std::vector<double> avg, var, n; };
    const auto mean = [&](size_t c, long skip) {
        Mean m; m.avg.assign(N, 0); m.var.assign(N, 0); m.n.assign(N, 0);
        for (size_t k = 0; k < N; k++) {
            double p = 0, a = 0, all = 0, sq = 0;
            for (size_t i = 0; i < M; i++) { if ((long)i == skip) continue; const double g = w[c][i][k]; p += g * std::pow(10, d[c][i][k] / 10); a += g * d[c][i][k]; all += g; sq += g * g; }
            a /= all; double v = 0; for (size_t i = 0; i < M; i++) { if ((long)i == skip) continue; v += w[c][i][k] * std::pow(d[c][i][k] - a, 2); }
            const double n = all * all / sq, prior = pointHz((int)k) < o.detail ? 9 : 4;   // before anything is known, spots differ by 3 dB in the bass, 2 above
            m.avg[k] = 10 * std::log10(p / all); m.var[k] = (2 * prior + n * v / all) / (2 + n); m.n[k] = n;
        }
        const double shift = detail::middle([&](size_t k) { return m.avg[k] - r.target[k]; }, 250, 4000);
        for (double& x : m.avg) x -= shift;
        return m;
    };
    const auto means = [&](long skip) { std::vector<Mean> m; for (size_t c = 0; c <= S; c++) m.push_back(mean(c, skip)); return m; };
    // where the speakers end. A room's own hole is no end: the lowest stretch of a sixth of an octave that still comes near the target; the same at the top
    const std::vector<Mean> all = means(-1);
    { const std::vector<double> c = Table::smooth(all[S].avg, 0.17); size_t low = 0; for (size_t k = 0, over = 0; k < 120; k++) { over = c[k] > r.target[k] - 8 ? over + 1 : 0; if (over == 4) { low = k - 3; break; } } r.low = pointHz((int)low); }
    { size_t high = N - 1; for (size_t k = 160, under = 0; k < N; k++) { double a = 0; for (size_t c = 0; c < S; c++) a += all[c].avg[k] / (double)S; under = a < r.target[k] - 9 ? under + 1 : 0; if (under == 6) { high = k - 6; break; } } r.high = pointHz((int)high); }
    if (r.low > 55 && o.from < r.low * 0.8) r.guard = r.low * 0.7;                                  // else it may be the microphone that ends there
    const double most = r.low > 55 ? std::min(3.0, o.boost) : o.boost, lo = std::max(o.from, r.low), hi = std::min({o.to, r.high, 18000.0});
    // the wanted change for one average; fine: how closely it follows (1 = as measured, more = smoother); doubt: how much it minds that the spots disagree
    const auto wanted = [&](const Mean& m, double fine, double doubt) {
        std::vector<double> e(N);
        for (size_t k = 0; k < N; k++) {
            double q = r.target[k] - wish[k] - m.avg[k];
            if (q > 0) for (size_t j = k > 8 ? k - 8 : 0; j <= std::min(N - 1, k + 8); j++) q = std::min(q, std::max(0.0, r.target[j] - wish[j] - m.avg[j] + 1.5));   // a hole: only what is missing over a wide stretch
            const double v = m.var[k]; q *= q * q / (q * q + doubt * v / m.n[k] + 1e-9);   // the mean itself is not certain: less where the spots disagree
            if (q > 0) q = std::min(q, most) * std::max(0.0, 1 - std::sqrt(v) / 10);
            e[k] = std::max(q, -o.cut);
        }
        const std::vector<double> close = Table::smooth(e, fine > 1 ? (fine - 1) / 12 : 0), broad = Table::smooth(e, 0.33 * fine), wide = Table::smooth(e, 0.6);
        for (size_t k = 0; k < N; k++) {
            const double hz = pointHz((int)k), a = smoothstep(std::log(o.detail * 0.7), std::log(o.detail * 1.4), std::log(hz)), b = smoothstep(std::log(2000.0), std::log(6000.0), std::log(hz));
            double q = close[k] * (1 - a) + (broad[k] * (1 - b) + wide[k] * b) * a;
            q *= 1 - a * 0.25; q *= 1 + (o.mic - 1) * b; if (o.mic < 0.7) q = std::clamp(q, -12 + 8 * b, 6 - 3 * b);   // any microphone: its own highs are not the room's
            const double edge = smoothstep(std::log(lo * 0.84), std::log(lo), std::log(hz)) * (1 - smoothstep(std::log(hi), std::log(hi * 1.12), std::log(hz)));
            if (q > 0) q *= smoothstep(std::log(r.low), std::log(r.low * 1.6), std::log(hz));   // a speaker works hard just above its end, a small one most of all
            q *= o.strength; e[k] = q > 0 ? q * edge : q * (hz < lo ? smoothstep(std::log(lo * 0.6), std::log(lo), std::log(hz)) : edge);
            e[k] += wish[k] * o.strength * edge * (r.low > 55 ? 0.5 : 1) * smoothstep(std::log(r.low), std::log(r.low * 1.4), std::log(hz));
        }
        return e;
    };
    const auto shared = [](double hz) { return 1 - smoothstep(std::log(80.0), std::log(160.0), std::log(hz)); };   // 1 where both get the same
    const auto both = [&](const std::vector<Mean>& m, double fine, double doubt) {           // what each speaker gets
        const std::vector<double> t = wanted(m[S], fine, doubt); std::vector<std::vector<double>> own; std::vector<double> mid(N, 0), diff(N);
        for (size_t c = 0; c < S; c++) { own.push_back(wanted(m[c], fine, doubt)); for (size_t k = 0; k < N; k++) mid[k] += own[c][k] / (double)S; }
        for (std::vector<double>& v : own) {
            for (size_t k = 0; k < N; k++) diff[k] = v[k] - mid[k];
            const std::vector<double> calm = Table::smooth(diff, 0.25);
            for (size_t k = 0; k < N; k++) { const double hz = pointHz((int)k), s = S > 1 ? shared(hz) : 0, a = smoothstep(std::log(o.detail), std::log(o.detail * 2), std::log(hz)); v[k] = t[k] * s + (mid[k] + diff[k] * (1 - a) + 0.85 * calm[k] * a) * (1 - s); }
        }
        return own;
    };
    // how far a curve lies off the target, in the range that is corrected: more weight below, where rooms
    // do most, and less on holes, which the ear hardly hears and nobody can fill
    const auto off = [&](const std::vector<double>& c) {
        const double shift = detail::middle([&](size_t k) { return c[k] - r.target[k]; }, 250, 4000); double s = 0, n = 0;
        for (size_t k = 0; k < N; k++) { const double hz = pointHz((int)k); if (hz < std::max(lo, 25.0) || hz > std::min(hi, 10000.0)) continue; const double g = hz < 500 ? 1 : 0.4; const double e = c[k] - shift - r.target[k]; s += g * std::pow(e < 0 ? std::max(-6.0, 0.7 * e) : e, 2); n += g; }
        return n > 0 ? std::sqrt(s / n) : 0;
    };
    double fine = 1.5, doubt = 1, best = 1e9;
    if (M >= 3) for (double u : {1.0, 0.3}) for (double f : {1.0, 1.5, 2.2, 3.2}) {                        // tried at the spot that was left out
        double s = 0, n = 0;
        for (size_t i = 0; i < M; i++) {
            const std::vector<std::vector<double>> own = both(means((long)i), f, u);
            for (size_t c = 0; c < S; c++) { std::vector<double> x(N); for (size_t k = 0; k < N; k++) x[k] = d[c][i][k] + own[c][k]; s += base[i] * std::pow(off(x), 2); n += base[i]; }
        }
        if (std::sqrt(s / n) < best - 0.02) best = std::sqrt(s / n), fine = f, doubt = u;
    }
    const std::vector<std::vector<double>> want = both(all, fine, doubt);
    // ---- bells: first the ones all speakers share, then each its own
    std::vector<double> weight(N), common(N); for (size_t k = 0; k < N; k++) { const double hz = pointHz((int)k); weight[k] = hz < lo * 0.7 || hz > hi * 1.15 ? 0.4 : 1; common[k] = 0; if (S > 1) for (size_t c = 0; c < S; c++) common[k] += want[c][k] / (double)S * shared(hz); }
    const int first = std::max(2, o.bells * 4 / 10); const double top = std::min(17000.0, hi);
    const std::vector<Bell> same = detail::bellsFor(common, weight, first, std::max(16.0, lo * 0.8), 200, most + o.more, o.cut, 0.5);
    for (size_t c = 0; c < S; c++) {
        std::vector<double> rest(N); for (size_t k = 0; k < N; k++) rest[k] = want[c][k] - detail::bellsDb(same, pointHz((int)k));
        std::vector<Bell>& b = r.side[c].bells; b = detail::bellsFor(rest, weight, o.bells - (int)same.size(), std::max(16.0, lo * 0.8), top, most + o.more, o.cut, 0.5);
        b.insert(b.end(), same.begin(), same.end()); std::sort(b.begin(), b.end(), [](const Bell& x, const Bell& y) { return x.hz < y.hz; });
    }
    // ---- level, the curves to look at, and how much room the lifts need
    std::vector<double> middleDb(S);
    for (size_t c = 0; c < S; c++) {
        FitSide& s = r.side[c]; s.before = all[c].avg; s.after = s.before; s.correction.resize(N); s.spread.resize(N);
        for (size_t k = 0; k < N; k++) {
            const double e = detail::bellsDb(s.bells, pointHz((int)k)); s.correction[k] = e; s.after[k] += e;
            double a = 0, g = 0, v = 0; for (size_t i = 0; i < M; i++) a += w[c][i][k] * d[c][i][k], g += w[c][i][k];
            for (size_t i = 0; i < M; i++) v += w[c][i][k] * std::pow(d[c][i][k] - a / g, 2);
            s.spread[k] = std::sqrt(v / g);
        }
        double l = 0; int n = 0; for (size_t k = 0; k < N; k++) if (pointHz((int)k) > 300 && pointHz((int)k) < 4000) l += s.correction[k], n++;
        middleDb[c] = level(*use[0], c) + l / n;
    }
    if (o.align) { const double least = *std::min_element(middleDb.begin(), middleDb.end()); for (size_t c = 0; c < S; c++) if (middleDb[c] - least > 0.2) r.side[c].gain = -std::min(8.0, middleDb[c] - least); }
    r.trim = 0; for (size_t c = 0; c < S; c++) { double t = 0; for (double e : r.side[c].correction) t = std::max(t, e); r.trim = std::min(r.trim, -(t + r.side[c].gain)); }
    // what a bass-heavy song gets louder by: pink noise, the highest octaves and the lowest count less, as in loudness meters
    { double p = 0, q = 0; for (size_t c = 0; c < S; c++) for (size_t k = 0; k < N; k++) { const double hz = pointHz((int)k), g = smoothstep(std::log(40.0), std::log(150.0), std::log(hz)) * (hz > 1500 ? 1.6 : 1) * (hz > 10000 ? 0.3 : 1); p += g; q += g * std::pow(10, (r.side[c].correction[k] + r.side[c].gain + r.trim) / 10); } r.loud = 10 * std::log10(q / p); }
    { double a = 0, b = 0, n = 0; for (size_t c = 0; c < S; c++) for (size_t i = 0; i < M; i++) { std::vector<double> x = d[c][i]; a += base[i] * std::pow(off(x), 2); for (size_t k = 0; k < N; k++) x[k] += r.side[c].correction[k]; b += base[i] * std::pow(off(x), 2); n += base[i]; } r.was = std::sqrt(a / n); r.now = std::sqrt(b / n); r.holds = M >= 3 ? std::max(best, r.now) : 0; }
    // ---- the timing: what of the phase is neither the bells' nor a plain delay, and the same at every spot
    std::vector<std::vector<std::vector<double>>> lows(S);                                   // the answers with the bells on
    for (size_t c = 0; c < S; c++) for (const Spot* s : use) { std::vector<double> x(s->side[c].low.begin(), s->side[c].low.end()); if (x.size() != (size_t)kLowLen) x.assign((size_t)kLowLen, 0); lows[c].push_back(std::move(x)); }
    if (o.timing) for (size_t c = 0; c < S; c++) {
        // Heard for three swings of each tone, the direct sound and little else: there all spots agree, and what is left besides
        // the least phase such a curve can have is the speaker's own, its crossovers above all.
        constexpr size_t n = 32768; constexpr double rate = 48000; dsp::RealFft<double> f(n); std::vector<std::vector<double>> each; std::vector<double> count;
        for (size_t i = 0; i < M; i++) {
            const std::vector<double>& x = lows[c][i]; double e = 0; for (double v : x) e += v * v;
            if (!(e > 0)) continue;
            constexpr int K = kPhasePoints + 9; std::vector<std::complex<double>> z(K), H(f.bins()); std::vector<double> cep(n), ph(kPhasePoints);
            for (int k = 0; k < K; k++) { const double hz = pointHz(k), len = std::clamp(3 / hz, 0.004, 0.15); for (size_t j = 0; j < x.size(); j++) { const double t = j / kLowRate - kLowPre, g = t < 0 ? detail::hump(t / 0.02) : detail::hump(t / len); if (g > 0) z[(size_t)k] += x[j] * g * std::polar(1.0, -2 * kPi * hz * t); } }
            const auto size = [&](size_t k) { return std::log(std::abs(z[k]) + 1e-15); };
            for (size_t k = 0; k < H.size(); k++) { const double hz = std::max(5.0, k * rate / n), q = pointOf(hz); if (q <= 0) H[k] = size(0) + 4 * std::log(hz / kLow); else if (q >= K - 1) H[k] = size(K - 1); else { const size_t j = (size_t)q; H[k] = size(j) + (size(j + 1) - size(j)) * (q - (double)j); } }
            f.inverse(H.data(), cep.data()); for (size_t k = 1; k < n / 2; k++) cep[k] *= 2;
            for (size_t k = n / 2 + 1; k < n; k++) cep[k] = 0;
            f.forward(cep.data(), H.data());
            for (int k = kPhasePoints; k-- > 0;) { double& p = ph[(size_t)k]; p = std::arg(z[(size_t)k]) - H[(size_t)std::max(1l, std::lround(pointHz(k) * n / rate))].imag(); if (k + 1 < kPhasePoints) p -= 2 * kPi * std::round((p - ph[(size_t)k + 1]) / (2 * kPi)); }
            const double end = ph.back(); for (double& p : ph) p -= end;
            each.push_back(std::move(ph)); count.push_back(base[i]);
        }
        if (each.empty()) continue;
        std::vector<double> ph(kPhasePoints), apartBy(kPhasePoints); double sum = 0; for (double g : count) sum += g;
        for (size_t k = 0; k < ph.size(); k++) { for (size_t i = 0; i < each.size(); i++) ph[k] += count[i] * each[i][k] / sum; for (size_t i = 0; i < each.size(); i++) apartBy[k] += count[i] * std::pow(each[i][k] - ph[k], 2) / sum; }
        // down to where the spots still agree; from there on it runs out into whole turns, which are none
        const double least = std::max(150.0, r.low * 1.5); int stop = kPhasePoints - 1; while (stop > 0 && pointHz(stop) > least && apartBy[(size_t)stop] < 0.12) stop--;
        std::vector<double> p(kPhasePoints); const double turn = 2 * kPi * std::round(ph[(size_t)stop] / (2 * kPi));
        for (int k = 0; k < kPhasePoints; k++) p[(size_t)k] = k >= stop ? -ph[(size_t)k] : -(turn + (ph[(size_t)stop] - turn) * smoothstep(-48, 0, k - stop));
        p = Table::smooth(p, 0.1); const double end = p.back(); for (double& q : p) q -= end;
        // how far apart the sounds from there up to 1 kHz arrive, what the ear takes for one hit
        const auto apart = [&](const std::vector<double>& q) { double a = 1e9, b = -1e9; for (size_t k = (size_t)stop + 2; k + 3 < ph.size(); k++) { const double t = -(ph[k + 2] - ph[k - 2] + (q.empty() ? 0 : q[k + 2] - q[k - 2])) / (2 * kPi * (pointHz((int)k + 2) - pointHz((int)k - 2))) * 1000; a = std::min(a, t), b = std::max(b, t); } return b > a ? b - a : 0.0; };
        // heard at every spot: what comes before the sound, band by band, against the loudest of that band
        const auto early = [&](const std::vector<double>& q) {
            const std::vector<float> h = phaseFir(q, kLowRate); const long mid = std::lround(kPhaseMs / 1000 * kLowRate), pad = 240; double worst = -99;
            for (const std::vector<double>& x : lows[c]) {
                std::vector<double> y((size_t)(pad + 900), 0.0); for (size_t i = 0; i < y.size(); i++) { double v = 0; if (h.empty()) v = (long)i >= pad ? x[i - (size_t)pad] : 0; else for (size_t j = 0; j < h.size(); j++) { const long m = (long)i - pad + mid - (long)j; if (m >= 0 && m < (long)x.size()) v += h[j] * x[(size_t)m]; } y[i] = v; }
                for (double hz = 800; hz > 100; hz /= 2) {
                    const double w0 = 2 * kPi * hz / kLowRate, cs = std::cos(w0), al = std::sin(w0) / 2.8; double u = 0, v = 0, top = 0, pre = 0; const size_t before = (size_t)(pad + (kLowPre - 0.003 - 0.7 / hz) * kLowRate);
                    for (size_t i = 0; i < y.size(); i++) { const double z = (al * y[i] + u) / (1 + al); u = 2 * cs * z + v; v = -al * y[i] - (1 - al) * z; top = std::max(top, std::fabs(z)); if (i < before) pre = std::max(pre, std::fabs(z)); }
                    worst = std::max(worst, 20 * std::log10(pre / (top + 1e-30) + 1e-9));
                }
            }
            return worst;
        };
        const double was = apart({}); const bool better = was > 0.3 && apart(p) < was * 0.6 && early(p) < std::max(-30.0, early({}) + 3); if (better) r.side[c].phase = p;
        r.timedWasMs = std::max(r.timedWasMs, was); r.timedMs = std::max(r.timedMs, better ? apart(p) : was);
    }
    // ---- how long the bass rings, before and after: at spot 1, the slowest speaker
    for (double hz = 31.5; hz < 330; hz *= std::pow(2, 1 / 3.0)) {
        if (hz < r.low * 0.9) continue;
        Ring g{hz, 0, 0};
        for (size_t c = 0; c < S; c++) { std::vector<double> x = lows[c][0]; g.before = std::max(g.before, detail::decayMs(x, hz, kLowRate)); for (const Bell& b : r.side[c].bells) if (b.hz < 1200) detail::ringBell(x, b, kLowRate); g.after = std::max(g.after, detail::decayMs(x, hz, kLowRate)); }
        r.ring.push_back(g);
    }
    r.ok = true;
    return r;
}

// the bells at a part of their strength (the app's Amount): the same shape, half as much
inline std::vector<Bell> scaled(const std::vector<Bell>& v, double amount) { std::vector<Bell> o = v; for (Bell& b : o) b.db *= amount; return o; }

}  // namespace room
}  // namespace al
