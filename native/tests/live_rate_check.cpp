// SPDX-License-Identifier: GPL-3.0-or-later
// live_rate_check (29 Dec 2026): upsampling of the live output and the way back for the inputs (native/common/live_rate.h), without
// a sound card. Exit code 1 when a check fails. Alone:
//   clang++ -std=c++17 -O3 native/tests/live_rate_check.cpp -o live_rate_check && ./live_rate_check
#include "../common/live_rate.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <random>
#include <string>

static std::atomic<long> allocs{0};
void* operator new(std::size_t n) { allocs++; if (void* p = std::malloc(n ? n : 1)) return p; throw std::bad_alloc(); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using al::UpStage; using al::DownStage; using al::dsp::HqPreset;
static int fails = 0;
static void check(const std::string& name, bool ok, double v) { printf("%s  %-74s %.6g\n", ok ? "ok  " : "FAIL", name.c_str(), v); if (!ok) fails++; }
static double db(double g) { return 20 * std::log10(std::max(g, 1e-20)); }
static const HqPreset LIVE[] = {HqPreset::reference, HqPreset::apodizing, HqPreset::intermediate, HqPreset::minimum, HqPreset::gentle};

// what the device gets on output `c`: left and right as two of `outs` outputs, block sizes from `size`
struct Song { std::vector<float> l, r; };
template <class Size> static std::vector<float> play(UpStage& u, const Song& s, int c, int outs, Size size, long total, long* engine = nullptr, long* made = nullptr) {
    std::vector<float> y; y.reserve((size_t)total); long at = 0; std::vector<float> ex; ex.reserve(20000); const long a0 = allocs;
    while ((long)y.size() < total) {
        const int N = (int)std::min<long>(size(), total - (long)y.size()), n = u.need(N); float** in = u.input();
        for (int i = 0; i < n; i++) { const size_t k = (size_t)(at + i); in[0][i] = k < s.l.size() ? s.l[k] : 0; in[1][i] = k < s.r.size() ? s.r[k] : 0; }
        ex.resize((size_t)n); for (int i = 0; i < n; i++) ex[(size_t)i] = 0.5f * (in[0][i] + in[1][i]);   // output 3: a feed of its own
        u.run(N, n, [&](int k) -> const float* { return k >= outs ? nullptr : k < 2 ? in[k] : k == 2 ? ex.data() : nullptr; });
        const float* o = u.out(c); y.insert(y.end(), o, o + N); at += n;
    }
    if (engine) *engine = at;
    if (made) *made = allocs - a0;
    return y;
}

int main() {
    std::mt19937 rnd(7); std::uniform_real_distribution<float> U(-0.5f, 0.5f);
    Song noise; for (int i = 0; i < 30000; i++) { noise.l.push_back(U(rnd)); noise.r.push_back(U(rnd)); }
    {
        UpStage u; check("off as it comes", !u.on() && u.factor() == 1 && u.latency() == 0, u.factor());
        u.begin(2, 512); check("off after begin() without ask()", !u.on(), 0);
        u.ask(4, HqPreset::reference); check("ask() alone changes nothing", !u.on(), 0);
    }
    {
        constexpr int f = 8;
        const auto preset = HqPreset::extreme;
        UpStage u;
        u.ask(f, preset);
        u.begin(2, 777);
        check("Extreme: active on the monitor output", u.on() && u.factor() == f, u.factor());
        if (u.on()) {
            al::dsp::HqUpsampler direct;
            direct.prepare(f, preset, 777);
            const int second = direct.tailFrames() + 2048;
            const int frames = second + direct.tailFrames();
            Song s;
            s.l.resize((size_t)frames);
            std::copy_n(noise.l.begin(), 700, s.l.begin());
            s.l[(size_t)second] = 0.5f;
            bool one = true;
            long allocations = 0, engineFrames = 0;
            const auto heard = play(u, s, 0, 2, [&] { one = !one; return one ? 1 : 777; },
                                    (long)frames * f, &engineFrames, &allocations);
            std::vector<float> expected(heard.size());
            for (int at = 0; at < frames; at += 777)
                direct.process(s.l.data() + at, expected.data() + (size_t)at * f, std::min(frames - at, 777));
            double error = 0;
            for (size_t i = 0; i < heard.size(); i++)
                error = std::max(error, (double)std::fabs(heard[i] - expected[i] * u.gain()));
            check("Extreme: irregular callbacks preserve the filtered signal and its tail", error < 1e-7, error);
            const float peak = heard[(size_t)second * f + u.latency()];
            check("Extreme: an impulse after a long pause resumes at the same delay", std::fabs(peak - 0.5 * u.gain()) < 2e-4, peak);
            check("Extreme: device callbacks allocate nothing", allocations == 0, allocations);
            check("Extreme: latency is reported in device frames", u.latency() == direct.latency() && u.latency() > 48000 * f / 2, u.latency());
            check("Extreme: engine frame count", engineFrames == frames, engineFrames);
        }
        u.ask(1, preset);
        u.begin(2, 777);
        check("Extreme: bypass restores the native rate, unity gain and zero delay",
              !u.on() && u.factor() == 1 && u.gain() == 1.f && u.latency() == 0, u.latency());
    }
    for (HqPreset p : {HqPreset::reference, HqPreset::extreme}) {
        const std::string name = std::string(al::dsp::hqPresetInfo(p).id) + ": panic ";
        constexpr int rate = 48000, f = 2, block = 257, fadeFrames = rate * f / 200;
        UpStage u;
        u.ask(f, p);
        u.begin(2, block);
        if (!u.on()) { check(name + "can run with upsampling", false, u.factor()); continue; }
        float in[2][(block + f - 1) / f];
        std::fill_n(in[0], (block + f - 1) / f, 0.5f);
        std::fill_n(in[1], (block + f - 1) / f, -0.25f);
        auto render = [&](int frames, bool sounding) {
            const int n = u.need(frames);
            u.run(frames, n, [&](int c) -> const float* { return sounding ? in[c] : nullptr; });
        };
        for (int i = 0; i < u.latency() + 8192; i += block - 1) render(block - 1, true);
        render(block, true);   // one filtered frame left over
        float prev[2] = {u.out(0)[block - 1], u.out(1)[block - 1]};
        const float level = std::min(std::fabs(prev[0]), std::fabs(prev[1]));
        float step = 0.f, tail = 0.f;
        u.discardPending(rate);
        for (int at = 0; at < fadeFrames + block;) {
            const int frames = at == 0 ? 1 : block;
            render(frames, at == 1);   // the first frame uses only the leftover, then the fade spans callbacks
            for (int c = 0; c < 2; c++) {
                const float* out = u.out(c);
                for (int i = 0; i < frames; i++) {
                    const float v = out[i];
                    step = std::max(step, std::fabs(v - prev[c]));
                    if (at + i >= fadeFrames - 1) tail = std::max(tail, std::fabs(v));
                    prev[c] = v;
                }
            }
            at += frames;
        }
        check(name + "keeps the sample step below 0.01 on both outputs", level > 0.1f && step < 0.01f, step);
        check(name + "clears the old sound within 5 ms", tail == 0.f, tail);
    }
    for (int f : {2, 4, 8}) for (HqPreset p : LIVE) {
        const std::string name = std::string(al::dsp::hqPresetInfo(p).id) + " " + std::to_string(f) + "x: ";
        const long total = 20000L * f; long eng = 0, made = 0;
        UpStage a, b; a.ask(f, p); b.ask(f, p); a.begin(4, 16384); b.begin(4, 16384);
        const auto one = play(a, noise, 0, 4, [] { return 512; }, total);
        std::uniform_int_distribution<int> any(1, 1500);
        const auto two = play(b, noise, 0, 4, [&] { return any(rnd); }, total, &eng, &made);
        size_t d = 0; for (size_t i = 0; i < one.size(); i++) if (one[i] != two[i]) d++;
        check(name + "any block sizes, 1 frame too: the same sound to the bit", d == 0, (double)d);
        check(name + "frames asked of the engine (one block's rest at most)", eng >= total / f && eng <= total / f + 1, (double)eng);
        check(name + "nothing allocated while it plays", made == 0, (double)made);
        // against the converter itself, with its latency
        al::dsp::HqUpsampler up; up.prepare(f, p, 30000); std::vector<float> ref((size_t)30000 * f); up.process(noise.l.data(), ref.data(), 30000);
        double e = 0; for (size_t i = 0; i < one.size(); i++) e = std::max(e, std::fabs((double)one[i] - std::max(-1.f, std::min(1.f, ref[i] * a.gain()))));
        check(name + "is the converter's own sound", e == 0 && a.latency() == up.latency(), a.latency());
    }
    {   // the delay it names is the one it has: a slow sine, straight-phase filter
        const int f = 4; UpStage u; u.ask(f, HqPreset::reference); u.begin(2, 4096); Song s; for (int i = 0; i < 30000; i++) { s.l.push_back(0.5f * (float)std::sin(i * 0.05)); s.r.push_back(0.f); }
        const auto y = play(u, s, 0, 2, [] { return 480; }, 80000); double e = 0;
        for (int i = 40000; i < 79000; i++) e = std::max(e, std::fabs(y[(size_t)i] - 0.5 * u.gain() * std::sin((i - u.latency()) * 0.05 / f)));
        check("a sine comes out latency() frames later (error, dB)", db(e) < -100, db(e));
    }
    {   // every output of its own; those without a sound are silent
        const int f = 2; long total = 20000; UpStage a, b, c, d;
        for (UpStage* u : {&a, &b, &c, &d}) { u->ask(f, HqPreset::minimum); u->begin(4, 1024); }
        auto sz = [] { return 333; }; const auto l = play(a, noise, 0, 4, sz, total), r = play(b, noise, 1, 4, sz, total), m = play(c, noise, 2, 4, sz, total), z = play(d, noise, 3, 4, sz, total);
        double e = 0, q = 0, x = 0; for (size_t i = 0; i < l.size(); i++) { if (std::fabs(l[i]) < 1 && std::fabs(r[i]) < 1) e = std::max(e, std::fabs(m[i] - 0.5 * (l[i] + r[i]))); q = std::max(q, (double)std::fabs(z[i])); x = std::max(x, (double)std::fabs(l[i] - r[i])); }
        check("a third output plays its own feed", e < 1e-6 && x > 0.1, e); check("an output without a sound is silent", q == 0, q);
        check("an output the card does not have", d.out(4) == nullptr && d.out(-1) == nullptr, 0);
    }
    {   // the shortcut for silence: a hit, a pause, a hit is the same as without the shortcut
        const int f = 4; Song s; s.l.assign(20000, 0.f); s.r = s.l; for (int i = 0; i < 40; i++) { s.l[(size_t)(100 + i)] = U(rnd); s.l[(size_t)(12000 + i)] = U(rnd); }
        for (HqPreset p : LIVE) {
            UpStage u; u.ask(f, p); u.begin(2, 4096); const auto y = play(u, s, 0, 2, [] { return 700; }, 80000);
            al::dsp::HqUpsampler up; up.prepare(f, p, 20000); std::vector<float> ref(80000); up.process(s.l.data(), ref.data(), 20000);
            double e = 0; for (size_t i = 0; i < y.size(); i++) e = std::max(e, (double)std::fabs(y[i] - ref[i] * u.gain()));
            check(std::string(al::dsp::hqPresetInfo(p).id) + ": silence is skipped only when the filter has rung out", e < 1e-7, e);
        }
    }
    {   // full-scale square: held at full scale and counted; not-a-number never reaches the card
        UpStage u; u.ask(2, HqPreset::reference); u.begin(2, 1024); Song s; for (int i = 0; i < 9000; i++) { s.l.push_back(i / 50 % 2 ? 1.f : -1.f); s.r.push_back(0.f); }
        double top = 0; for (float v : play(u, s, 0, 2, [] { return 512; }, 16000)) top = std::max(top, (double)std::fabs(v));
        check("peaks over full scale are held there", top == 1, top); check("and counted", u.over > 0, (double)u.over);
        UpStage w; w.ask(2, HqPreset::reference); w.begin(2, 1024); s.l[3000] = NAN; bool bad = false; for (float v : play(w, s, 0, 2, [] { return 512; }, 16000)) bad |= !(v == v);
        check("not-a-number never reaches the card", !bad, bad);
        UpStage inf; inf.ask(2, HqPreset::reference); inf.begin(2, 1024);
        Song corrupt; corrupt.l.assign(512, 0.f); corrupt.l[0] = INFINITY;
        bool silent = true; for (float v : play(inf, corrupt, 0, 2, [] { return 512; }, 1024)) silent &= v == 0.f;
        check("infinite filter output becomes silence", silent, silent);
        u.off(); check("off() while it runs", !u.on() && u.factor() == 1 && u.latency() == 0, 0);
        u.ask(1, HqPreset::reference); u.begin(2, 1024); check("asked for 1: off again", !u.on() && u.out(0) == nullptr, 0);
    }
    // ---- the inputs
    for (int f : {2, 4, 8}) {
        const std::string name = "input " + std::to_string(f) + "x: "; const double sr = 48000; const int N = 48000 * f;
        auto run = [&](double hz, auto size, long* made = nullptr) {
            DownStage d; d.ask(f, sr); if (d.begin(sr * f, 2, 4096) != f) return std::vector<float>();
            std::vector<float> x((size_t)N), y; y.reserve(50000); for (int i = 0; i < N; i++) x[(size_t)i] = 0.5f * (float)std::sin(2 * M_PI * hz * i / (sr * f));
            const long a0 = allocs; for (int at = 0; at < N;) { const int n = std::min<int>(size(), N - at); const float* in[2] = {x.data() + at, x.data()}; const int m = d.run(in, 2, n); y.insert(y.end(), d.out()[0], d.out()[0] + m); at += n; }
            if (made) *made = allocs - a0;
            return y;
        };
        long made = 0; std::uniform_int_distribution<int> any(1, 1500);
        const auto y = run(1000, [] { return 512; }), z = run(1000, [&] { return any(rnd); }, &made);
        check(name + "frames", (int)y.size() == N / f, (double)y.size()); check(name + "any block sizes: the same to the bit", y == z, 0); check(name + "nothing allocated", made == 0, (double)made);
        double e = 0; for (size_t i = 1000; i < y.size(); i++) e = std::max(e, std::fabs(y[i] - 0.5 * std::sin(2 * M_PI * 1000 * ((double)i - 36) / sr)));
        check(name + "1 kHz, 36 frames later (error, dB)", db(e) < -100, db(e));
        double top = 0; for (double hz : {5000., 15000., 20000., 21500.}) { const auto v = run(hz, [] { return 512; }); double w = 0; for (size_t i = 1000; i < v.size(); i++) w = std::max(w, std::fabs(v[i] - 0.5 * std::sin(2 * M_PI * hz * ((double)i - 36) / sr))); top = std::max(top, w); }
        check(name + "up to 21.5 kHz unchanged (error, dB)", db(top) < -90, db(top));
        double al = 0; for (double hz : {26500., 30000., 40000., 47000.}) { const auto v = run(hz, [] { return 512; }); for (size_t i = 1000; i < v.size(); i++) al = std::max(al, (double)std::fabs(v[i])); }
        check(name + "above 26.4 kHz gone, no ghost tones (dB)", db(al * 2) < -100, db(al * 2));
        DownStage o; o.ask(f, sr); check(name + "an input at another rate is left alone", o.begin(sr, 2, 4096) == 1 && !o.on() && o.delay() == 0, 0);
    }
    // ---- what it costs, 2 outputs, blocks of 256 frames of the engine
    for (int f : {2, 4, 8}) for (HqPreset p : LIVE) {
        UpStage u; u.ask(f, p); u.begin(2, 256 * f); const auto t = std::chrono::steady_clock::now(); play(u, noise, 0, 2, [&] { return 256 * f; }, 28800L * f);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
        check(std::string(al::dsp::hqPresetInfo(p).id) + " " + std::to_string(f) + "x: % of one core at 48 kHz (adds " + std::to_string(u.latency() * 1000.0 / (48000 * f)).substr(0, 5) + " ms)", s / 0.6 < 0.5, s / 0.6 * 100);
    }
    printf("%s\n", fails ? "live_rate_check: FAILED" : "live_rate_check: all ok");
    return fails ? 1 : 0;
}
