// SPDX-License-Identifier: GPL-3.0-or-later
// hqsrc_test (29 Dec 2026): measures the high quality sample rate converter (native/dsp/al_hqsrc.h). Prints a table per
// filter, then every check; exit code 1 when any check fails. Alone:
//   clang++ -std=c++17 -O3 native/tests/hqsrc_test.cpp -o hqsrc_test && ./hqsrc_test
#include "../dsp/al_hqsrc.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <new>

static std::atomic<long> allocs{0};
void* operator new(std::size_t n) { allocs++; if (void* p = std::malloc(n ? n : 1)) return p; throw std::bad_alloc(); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using namespace al::dsp;
using Clock = std::chrono::steady_clock;
static double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
static int fails = 0;
static void check(const std::string& name, bool ok, double v) { printf("%s  %-62s %.6g\n", ok ? "ok  " : "FAIL", name.c_str(), v); if (!ok) fails++; }
static double db(double g) { return 20 * std::log10(std::max(g, 1e-20)); }

// |spectrum| of h (its sum = 1 at DC) on a grid of N / 2 + 1 points
static std::vector<double> spectrum(const std::vector<double>& h, size_t N) {
    RealFft<double> f(N); std::vector<double> x(N, 0.0); std::copy(h.begin(), h.end(), x.begin());
    std::vector<std::complex<double>> X(N / 2 + 1); f.forward(x.data(), X.data());
    std::vector<double> m(N / 2 + 1); for (size_t k = 0; k <= N / 2; k++) m[k] = std::sqrt(power(X[k]));
    return m;
}
struct Band { double ripple, at20k, stop; };
// h: impulse response at rate * L, gain L; edges in parts of rate / 2
static Band band(std::vector<double> h, int L, const HqPresetInfo& p, double rate = 44100) {
    size_t N = 1; while (N < h.size() * 4) N *= 2;
    for (double& v : h) v /= L;
    const auto m = spectrum(h, N); Band b{0, 0, -400};
    for (size_t k = 0; k < m.size(); k++) {
        const double nyq = (double)k / (double)N * L * 2;    // 1 = the source's Nyquist
        if (nyq <= p.pass) b.ripple = std::max(b.ripple, std::fabs(db(m[k])));
        if (nyq >= p.stop * (p.preset == HqPreset::extreme ? 1.0 : 1.0001)) b.stop = std::max(b.stop, db(m[k]));
    }
    b.at20k = db(m[(size_t)std::lround(20000.0 / (rate * L) * (double)N)]);
    return b;
}
// what is left of y (rate sr) after the best-fitting sine at hz is taken out, in dB below that sine; Blackman-Harris weighted
static double thdn(const std::vector<double>& y, size_t a, size_t n, double hz, double sr, double* gain = nullptr) {
    double M[3][4] = {};                                     // least squares: sin, cos, constant
    auto row = [&](size_t i, double* r) { const double t = kTau * std::fmod(hz * (double)(a + i) / sr, 1.0); r[0] = std::sin(t); r[1] = std::cos(t); r[2] = 1; };
    double r[3];
    for (size_t i = 0; i < n; i++) { row(i, r); for (int j = 0; j < 3; j++) { for (int k = 0; k < 3; k++) M[j][k] += r[j] * r[k]; M[j][3] += r[j] * y[a + i]; } }
    for (int j = 0; j < 3; j++) for (int k = 0; k < 3; k++) if (k != j) { const double f = M[k][j] / M[j][j]; for (int l = j; l < 4; l++) M[k][l] -= f * M[j][l]; }
    const double c[3] = {M[0][3] / M[0][0], M[1][3] / M[1][1], M[2][3] / M[2][2]}, amp = std::hypot(c[0], c[1]);
    double e = 0; for (size_t i = 0; i < n; i++) { row(i, r); const double d = y[a + i] - c[0] * r[0] - c[1] * r[1] - c[2]; e += d * d; }
    if (gain) *gain = amp;
    return db(std::sqrt(2 * e / (double)n) / amp);
}
static std::vector<double> sine(double hz, double sr, size_t n, double amp = 1) { std::vector<double> x(n); for (size_t i = 0; i < n; i++) x[i] = amp * std::sin(kTau * std::fmod(hz * (double)i / sr, 1.0)); return x; }

int main(int argc, char** argv) {
    const bool quick = argc > 1 && std::string(argv[1]) == "quick";
    printf("preset        design ms  ripple dB   at 20k dB  images dB  live img dB  THD+N dB  dip before  ms before  overshoot  ms after  live delay (2x, ms at 48k)\n");
    for (int pi = 0; pi < kHqPresets; pi++) {
        const HqPreset P = (HqPreset)pi; const auto& I = hqPresetInfo(P); const std::string id = I.id;
        auto t0 = Clock::now(); const auto F = HqFilter::get(P); const double ms = since(t0) * 1e3;
        // offline: an impulse through 44.1 to 352.8 kHz, not on a block's edge
        const int L = 8; const size_t half = (size_t)I.taps + 50, n = 2 * half;
        std::vector<double> x(n, 0.0), y; x[half] = 1; HqConverter c(44100, 44100 * L, P);
        y.resize(c.frames(n)); c.convert(x.data(), n, 1, y.data());
        const Band off = band(y, L, I);
        // the step response tells how much a filter rings before and after a jump
        double s = 0, after = 0;
        for (size_t i = 0; i < y.size(); i++) { s += y[i] / L; after = std::max(after, s - 1); }
        // ringing around a jump: the deepest dip before it, and how long it stays off by over 0.1% before and after
        const size_t top = (size_t)(std::max_element(y.begin(), y.end()) - y.begin());
        double dip = 0, pre = 0, ring = 0, run = 0; for (size_t i = 0; i < top; i++) { run += y[i] / L; dip = std::max(dip, -run); if (pre == 0 && std::fabs(run) > 1e-3) pre = (double)(top - i) / (44.1 * L); }
        run = s; for (size_t i = y.size(); i-- > top;) { if (std::fabs(run - s) > 1e-3) { ring = (double)(i - top) / (44.1 * L); break; } run -= y[i] / L; }
        check(id + ": offline passband ripple (dB)", off.ripple < 1e-5, off.ripple);
        check(id + ": offline images (dB)", off.stop < -170, off.stop);
        check(id + ": DC gain", std::fabs(s - 1) < 1e-8, s - 1);
        // THD+N, 1 kHz, double in and out, away from the ends
        double g = 0, dist;
        { const size_t m = 2 * (size_t)I.taps + 44100; HqConverter d(44100, 96000, P); const auto a = sine(1000, 44100, m); std::vector<double> o(d.frames(m)); d.convert(a.data(), m, 1, o.data());
          const size_t skip = (size_t)(I.taps * 96000.0 / 44100) + 100; dist = thdn(o, skip, o.size() - 2 * skip, 1000, 96000, &g); }
        check(id + ": THD+N 1 kHz, 44.1 to 96 kHz (dB)", dist < -165, dist);
        check(id + ": level of 1 kHz (dB)", std::fabs(db(g)) < 1e-6, db(g));
        // live
        double live = 0, delay = 0;
        HqUpsampler u;
        if (P == HqPreset::extreme) check("extreme: selectable on the monitor output", I.live, I.live);
        if (I.live) {
            for (int f : {2, 4, 8, 16}) {
                const bool ready = u.prepare(f, P, 512);
                check(id + ": prepare " + std::to_string(f) + "x", ready, u.latency());
                if (!ready) continue;
                const size_t total = P == HqPreset::extreme ? (size_t)u.tailFrames() + 21 : 3 * (size_t)I.taps + 200;
                std::vector<float> in(total, 0.f); in[20] = 1;
                std::vector<double> o(total * f);
                const long first = allocs;
                for (size_t at = 0; at < total;) { const int k = (int)std::min<size_t>(64, total - at); u.process(&in[at], &o[at * f], k); at += k; }
                const long impulseAllocs = allocs - first;
                const Band b = band(o, f, I); if (f == 8) live = b.stop; if (f == 2) delay = u.latency() / 96.0;
                check(id + ": live images " + std::to_string(f) + "x (dB)", b.stop < -170, b.stop);
                check(id + ": live ripple " + std::to_string(f) + "x (dB)", b.ripple < 1e-5, b.ripple);
                if (P == HqPreset::extreme) {
                    check(id + ": live path allocations " + std::to_string(f) + "x", impulseAllocs == 0, (double)impulseAllocs);
                    if (f == L) {
                        // Align the offline and monitor impulses using the reported delay.
                        const auto peak = std::max_element(o.begin(), o.end());
                        const size_t liveAt = 20 * (size_t)f + (size_t)u.latency();
                        check(id + ": impulse peak at the reported live delay", (size_t)(peak - o.begin()) == liveAt, u.latency());
                        double worst = 0;
                        for (size_t i = 0; i < o.size(); i++) {
                            const auto j = (int64_t)i - (int64_t)liveAt + (int64_t)(half * L);
                            const double v = j >= 0 && (size_t)j < y.size() ? y[(size_t)j] : 0.0;
                            worst = std::max(worst, std::fabs(o[i] - v));
                        }
                        check(id + ": live impulse matches export (dB)", db(worst) < -165, db(worst));
                    }
                    continue;
                }
                // against the offline one: noise, random block sizes, float out, no allocation
                const size_t m = 6000; std::vector<float> nx(m); Noise r; for (auto& v : nx) v = (float)(r.next() * 0.5);
                HqConverter d(44100, 44100 * f, P); std::vector<double> want(d.frames(m)); d.convert(nx.data(), m, 1, want.data());
                std::vector<float> got(m * f); u.reset(); const long a0 = allocs; uint32_t q = 7;
                for (size_t at = 0; at < m;) { q = q * 1664525u + 1013904223u; const int k = (int)std::min<size_t>(q % 9 ? 1 + (q >> 8) % 512 : 1, m - at); u.process(&nx[at], &got[at * f], k); at += k; }
                const long used = allocs - a0;
                check(id + ": live path allocations " + std::to_string(f) + "x", used == 0, (double)used);
                double worst = 0; const size_t lat = (size_t)u.latency(); for (size_t i = lat; i < got.size(); i++) worst = std::max(worst, std::fabs(got[i] - want[i - lat]));
                check(id + ": live = offline " + std::to_string(f) + "x (largest difference, dB)", db(worst) < -140, db(worst));
            }
        }
        printf("%-13s %9.1f  %9.2e  %9.3f  %9.1f  %11.1f  %8.1f  %9.2f%%  %9.2f  %8.1f%%  %8.2f  %.2f\n\n", I.id, ms, off.ripple, off.at20k, off.stop, live, dist, dip * 100, pre, after * 100, ring, delay);
    }

    // aliases on the way down, in time with the input, and lengths
    const int pairs[][2] = {{96000, 44100}, {192000, 48000}, {768000, 44100}, {48000, 44100}, {44100, 48000}, {44100, 768000}, {88200, 96000}, {44100, 47999}, {48000, 44101}, {352800, 48000}, {22050, 44100}, {96001, 44100}};
    for (const auto& pr : pairs) for (int pi = 0; pi < kHqPresets; pi++) {
        const HqPreset P = (HqPreset)pi; const auto& I = hqPresetInfo(P); const int a = pr[0], b = pr[1], low = std::min(a, b);
        if (P == HqPreset::extreme && (quick || a > 200000 || b > 200000)) continue;
        const std::string name = std::string(I.id) + " " + std::to_string(a) + " to " + std::to_string(b);
        HqConverter c(a, b, P); const double edge = (double)I.taps / low;
        const size_t n = (size_t)((2.2 * edge + 0.05) * a);
        if (a > b * 1.3) {                                   // a tone the lower rate cannot hold must vanish
            const double hz = std::min(low * 0.5 * I.stop * 1.02, a * 0.49);
            auto x = sine(hz, a, n); std::vector<double> y(c.frames(n)); c.convert(x.data(), n, 1, y.data());
            double e = 0; size_t k = 0; for (size_t i = (size_t)(edge * b) + 8; i + (size_t)(edge * b) + 8 < y.size(); i++, k++) e += y[i] * y[i];
            const double d = db(std::sqrt(2 * e / (double)std::max<size_t>(k, 1))); check(name + ": alias (dB)", k > 100 && d < -170, d);
        }
        // a slow sine must come out at the same moment: compare with the ideal
        const double hz = 100; auto x = sine(hz, a, n); std::vector<double> y(c.frames(n)); c.convert(x.data(), n, 1, y.data());
        double w = 0; for (size_t i = (size_t)(edge * b) + 8; i + (size_t)(edge * b) + 8 < y.size(); i++) w = std::max(w, std::fabs(y[i] - std::sin(kTau * hz * (double)i / b)));
        check(name + ": 100 Hz on time (largest error, dB)", db(w) < (I.phase > 0 ? -90 : -165), db(w));
        // distortion near the top of the band
        const double top = low * 0.5 * I.pass * 0.97; x = sine(top, a, n); c.convert(x.data(), n, 1, y.data());
        const size_t skip = (size_t)(edge * b) + 8; const double t = thdn(y, skip, y.size() - 2 * skip, top, b); check(name + ": THD+N at the top (dB)", t < -165, t);
    }
    {
        HqConverter c(44100, 48000, HqPreset::gentle), d(48000, 44100, HqPreset::gentle), w(44100, 47999, HqPreset::gentle); bool ok = true;
        for (size_t n : {0, 1, 2, 146, 147, 148, 1000, 44100, 100001}) {
            ok = ok && c.frames(n) == (size_t)std::llround(n * 48000.0 / 44100) && d.frames(n) == (size_t)std::llround(n * 44100.0 / 48000) && w.frames(n) == (size_t)std::llround(n * 47999.0 / 44100);
            for (HqConverter* k : {&c, &d, &w}) { std::vector<float> x(n * 2 + 1, 0.5f), y(k->frames(n) * 2 + 2, 9.f); k->convert(x.data(), n, 2, y.data(), 2);
                for (size_t i = 0; i < k->frames(n); i++) ok = ok && y[2 * i] != 9.f && y[2 * i + 1] == 9.f; ok = ok && y[2 * k->frames(n)] == 9.f; }
        }
        check("frame counts, strides, nothing written past the end", ok, 0);
        std::vector<float> x(400000, 0.1f), y(c.frames(x.size())); int calls = 0; double last = 0;
        const bool stopped = !c.convert(x.data(), x.size(), 1, y.data(), 1, [&](double) { return ++calls < 3; });
        const bool whole = c.convert(x.data(), x.size(), 1, y.data(), 1, [&](double p) { last = p; return true; });
        check("progress and cancel", stopped && calls == 3 && whole && last == 1, last);
    }

    // speed
    printf("\noffline, one channel, times faster than playback\n");
    for (int pi = 0; pi < kHqPresets; pi++) for (auto pr : {std::pair<int, int>{44100, 96000}, {44100, 705600}, {384000, 48000}, {44100, 47999}}) {
        const double sec = quick ? 5 : 30; auto t0 = Clock::now(); HqConverter c(pr.first, pr.second, (HqPreset)pi); const double set = since(t0);
        std::vector<float> x((size_t)(sec * pr.first), 0.1f), y(c.frames(x.size())); t0 = Clock::now(); c.convert(x.data(), x.size(), 1, y.data()); const double t = since(t0);
        printf("  %-13s %6d to %6d  %8.0fx   set-up %.0f ms   %lld taps\n", hqPresetInfo((HqPreset)pi).id, pr.first, pr.second, sec / t, set * 1e3, (long long)c.tapCount());
    }
    // other programs disturb single timings, so every block is timed 25 times from the same state and the best one counts:
    // what is left of 'slowest' is the filter's own
    printf("\nlive, stereo from 48 kHz in blocks of 64 (a block lasts 1333 us): part of one core, middle and slowest block in us\n");
    for (int pi = 0; pi < kHqPresets; pi++) if (hqPresetInfo((HqPreset)pi).live) for (int f : {2, 4, 8, 16}) {
        HqUpsampler l, r; l.prepare(f, (HqPreset)pi, 64); r.prepare(f, (HqPreset)pi, 64);
        std::vector<float> x(64), y((size_t)64 * f); Noise z; std::vector<double> t(1000, 1.0); double cpu = 0;
        const int repeats = quick && pi == (int)HqPreset::extreme ? 3 : 25;
        for (int rep = 0; rep < repeats; rep++) {
            l.reset(); r.reset(); const std::clock_t c0 = std::clock();
            for (auto& v : t) { for (auto& s : x) s = (float)z.next(); const auto t0 = Clock::now(); l.process(x.data(), y.data(), 64); r.process(x.data(), y.data(), 64); v = std::min(v, since(t0)); }
            cpu += (double)(std::clock() - c0) / CLOCKS_PER_SEC;
        }
        std::sort(t.begin(), t.end()); const double part = cpu / (repeats * 1000 * 64 / 48000.0) * 100;
        printf("  %-13s %2dx  %.2f%%   middle %.1f  slowest %.1f\n", hqPresetInfo((HqPreset)pi).id, f, part, t[500] * 1e6, t.back() * 1e6);
        if (f == 8 && pi != (int)HqPreset::extreme) check(std::string(hqPresetInfo((HqPreset)pi).id) + ": live 8x under 10% of a core", part < 10, part);
    }
    printf("\n%s (%d failed)\n", fails ? "FAILED" : "all fine", fails);
    return fails ? 1 : 0;
}
