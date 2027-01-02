// How much of a pure high tone an effect folds back (aliasing), for every effect, each knob at its top and each choice in turn.
// A sine of 4987.79 Hz (at -6 dBFS, 48 kHz) goes through the device as the engine runs it. Harmonics that the device makes above
// 24 kHz and that were not filtered off land at |k f - m 48000|: only those places are read (Blackman-Harris window, 2^16
// samples), below 20 kHz, and given in dB under the whole sound. Places within 60 Hz of a true harmonic are left out.
// Places between them, where nothing can fold, are read as well: a device that makes noise or moves reads high there, and the
// line says so ("noise"), for then the number says nothing about folding.
//   alias_bench CASES.json    lines {"type","what","p"}: one JSON object a case; prints type|what|alias dB|floor dB|level dB|ns
// Built and run by alias_bench.py.
#include "json_value.h"
#include "graph.h"
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
namespace al { void registerCoreDevices(); }
using namespace al;

static constexpr double kPi = 3.141592653589793;
static constexpr double SR = 48000, F0 = 4987.79;
static constexpr int N = 1 << 16, B = 128, PRE = 375 * B;   // a second to settle

static void fft(std::vector<std::complex<double>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; i++) { size_t b = n >> 1; for (; j & b; b >>= 1) j ^= b; j ^= b; if (i < j) std::swap(a[i], a[j]); }
    for (size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> w = std::polar(1.0, -2 * kPi / (double)len);
        for (size_t i = 0; i < n; i += len) { std::complex<double> c = 1; for (size_t k = 0; k < len / 2; k++) { const auto u = a[i + k], v = a[i + k + len / 2] * c; a[i + k] = u + v; a[i + k + len / 2] = u - v; c *= w; } }
    }
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    registerCoreDevices();
    std::vector<double> win(N);
    for (int i = 0; i < N; i++) { const double x = 2 * kPi * i / N; win[i] = .35875 - .48829 * std::cos(x) + .14128 * std::cos(2 * x) - .01168 * std::cos(3 * x); }
    // where folded harmonics land, and as many places halfway between such places and the true ones
    std::vector<double> truth, fold, calm;
    for (int k = 0; k * F0 < SR / 2 + 1; k++) truth.push_back(k * F0);
    auto far = [](const std::vector<double>& v, double f, double d) { for (double x : v) if (std::fabs(x - f) < d) return false; return true; };
    for (int k = 5; k <= 80; k++) { double f = std::fmod(k * F0, SR); if (f > SR / 2) f = SR - f; if (f > 40 && f < 20000 && far(truth, f, 60) && far(fold, f, 8)) fold.push_back(f); }
    for (size_t i = 0; i < 8000 && calm.size() < fold.size(); i++) { const double f = 50 + std::fmod(i * 1234.567, 19900); if (far(truth, f, 60) && far(fold, f, 20) && far(calm, f, 20)) calm.push_back(f); }
    std::ifstream f(argv[1]); std::string line, err;
    while (std::getline(f, line)) {
        JValue c; if (line.empty() || !parseJson(line, c, err)) continue;
        const std::string type = c["type"].s, what = c["what"].s;
        auto it = deviceRegistry().find(type); if (it == deviceRegistry().end()) continue;
        RenderContext ctx; ctx.sampleRate = SR; ctx.bpm = 120;
        Chain d(ctx); if (!d.add(type, c["p"], err)) continue;
        std::vector<std::complex<double>> a(N); std::vector<float> L(B), R(B); bool bad = false;
        const auto t0 = std::chrono::steady_clock::now();
        for (long fr = 0; fr < PRE + N; fr += B) {
            for (int i = 0; i < B; i++) L[i] = R[i] = (float)(.5 * std::sin(2 * kPi * F0 * (double)(fr + i) / SR));
            ctx.currentFrame = (double)fr; d.process(L.data(), R.data(), B);
            for (int i = 0; i < B; i++) { bad = bad || !std::isfinite(L[i]); if (fr >= PRE) a[fr - PRE + i] = L[i] * win[fr - PRE + i]; }
        }
        const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (PRE + N);
        if (bad) { std::printf("%s|%s|nan|nan|nan|0\n", type.c_str(), what.c_str()); continue; }
        fft(a);
        auto at = [&](double hz) { const int b = (int)std::lround(hz * N / SR); double s = 0; for (int i = std::max(0, b - 4); i <= b + 4; i++) s += std::norm(a[i]); return s; };
        double all = 1e-30, fo = 1e-30, ca = 1e-30;
        for (int i = 0; i < N / 2; i++) all += std::norm(a[i]);
        for (double h : fold) fo += at(h);
        for (double h : calm) ca += at(h);
        double w2 = 0; for (double v : win) w2 += v * v;
        std::printf("%s|%s|%.1f|%.1f|%.1f|%.0f\n", type.c_str(), what.c_str(), 10 * std::log10(fo / all), 10 * std::log10(ca / all), 10 * std::log10(2 * all / (w2 * N)), ns);
    }
}
