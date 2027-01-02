// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// for: task NB FX
// The Voice device (dev_voice.h, task NB FX run 46). Every preset of the page (the page's vp() defaults plus each
// preset's changes): finite, not silent, a sane level, no click at the start; Natural is the input exactly D frames late
// (D = vxLat: what the page's fxLat sends to delay compensation for 'voice'); hard tune moves a 227 Hz buzz to A#3 in
// Chromatic and to A3 in C major, Correct 0 leaves it; Pitch +7 and Giant move it; the choir and doubler widen the
// stereo; knobs turned while it plays make no click; blocks of 32 and 512 give the same bits as 128; two runs give the
// same bits; under ASan+UBSan too.
//   build/alvoicecheck
#include "../engine/core/dev_voice.h"
#include "../engine/core/json_value.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>

using namespace al;
static const double SR = 48000;
static int fails = 0, total = 0;
static void check(const std::string& name, bool ok, double v) { total++; if (!ok) fails++; printf("%s %-90s %.6g\n", ok ? "ok  " : "FAIL", name.c_str(), v); }
static JValue jv(const std::string& s) { JValue v; std::string e; if (!parseJson(s, v, e)) { fprintf(stderr, "bad json %s\n", s.c_str()); exit(2); } return v; }
static void run(const std::string& init, std::vector<float>& oL, std::vector<float>& oR, const std::vector<float>& in, int block,
                std::function<void(vox::Voice&, size_t)> hook = nullptr) {
    RenderContext c; c.sampleRate = SR; c.bpm = 120; vox::Voice d(c); d.set(jv(init));
    oL.assign(in.size(), 0); oR.assign(in.size(), 0);
    for (size_t i = 0; i < in.size(); i += block) {
        if (hook) hook(d, i);
        c.currentFrame = (double)i;
        const int m = (int)std::min<size_t>(block, in.size() - i);
        d.process(&in[i], &in[i], &oL[i], &oR[i], m);
    }
}
static bool finite(const std::vector<float>& x) { for (float v : x) if (!std::isfinite(v)) return false; return true; }
static double rms(const std::vector<float>& x, size_t a = 0, size_t b = 0) { if (!b) b = x.size(); double s = 0; for (size_t i = a; i < b; i++) s += (double)x[i] * x[i]; return std::sqrt(s / std::max<size_t>(1, b - a)); }
static double peak(const std::vector<float>& x) { double p = 0; for (float v : x) p = std::max(p, (double)std::fabs(v)); return p; }
static double db(double v) { return 20 * std::log10(std::max(v, 1e-12)); }
static double maxStep(const std::vector<float>& x, size_t a, size_t b) { double m = 0; for (size_t i = a + 1; i < b; i++) m = std::max(m, (double)std::fabs(x[i] - x[i - 1])); return m; }
static double diffSum(const std::vector<float>& a, const std::vector<float>& b) { double s = 0; for (size_t i = 0; i < a.size(); i++) s += std::fabs(a[i] - b[i]); return s; }
static double harm(const std::vector<float>& x, double hz, size_t a, size_t b) {
    const double w = 2 * M_PI * hz / SR, cw = 2 * std::cos(w); double s1 = 0, s2 = 0;
    for (size_t i = a; i < b; i++) { const double s = x[i] + cw * s1 - s2; s2 = s1; s1 = s; }
    return std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - cw * s1 * s2)) / ((b - a) / 2.0);
}
static double strongest(const std::vector<float>& x, double lo, double hi, size_t a, size_t b) {
    double bf = lo, bv = -1; for (double f = lo; f <= hi; f += .5) { const double v = harm(x, f, a, b); if (v > bv) { bv = v; bf = f; } } return bf;
}
// a sung vowel: a buzz with falling harmonics, a little breath noise
static std::vector<float> sung(double hz, double secs, double amp) {
    std::vector<float> t((size_t)(secs * SR)); uint32_t s = 777; double ph = 0;
    for (size_t i = 0; i < t.size(); i++) {
        ph += hz / SR; ph -= std::floor(ph);
        double b = 0; for (int h = 1; h <= 18; h++) b += std::sin(2 * M_PI * h * ph) / (h * (1 + (h > 3 ? (h - 3) * .3 : 0)));
        s ^= s << 13; s ^= s >> 17; s ^= s << 5; const double nz = (double)s / 4294967296.0 - .5;
        t[i] = (float)(amp * (b + .02 * nz) * std::min(1.0, i / (0.01 * SR)));
    }
    return t;
}
// the page's vp() defaults with a preset's changes (a tiny JSON merge: keys are replaced in order)
static std::string VP(const std::map<std::string, std::string>& o) {
    std::map<std::string, std::string> d = {{"ch", "\"none\""}, {"corr", "0"}, {"spd", "40"}, {"pitch", "0"}, {"fm", "0"}, {"nv", "1"}, {"spr", "0"}, {"det", "0"}, {"fsp", "0"},
        {"wd", "80"}, {"dbl", "0"}, {"mix", "100"}, {"tune", "0"}, {"harm", "\"uni\""}, {"keep", "true"}, {"key", "0"}, {"scaleN", "\"chrom\""}, {"rg", "\"n\""}};
    for (const auto& kv : o) d[kv.first] = kv.second;
    std::string s = "{"; bool f = true; for (const auto& kv : d) { if (!f) s += ","; f = false; s += "\"" + kv.first + "\":" + kv.second; } return s + "}";
}
int main() {
    std::vector<float> L, R, L2, R2;
    const int64_t D = vox::Voice::latOf(SR, "n");
    const auto v = sung(227, 3, .2);
    const size_t b0 = (size_t)(1.8 * SR), b1 = (size_t)(2.8 * SR);
    // ---- every preset of the page ----
    const std::vector<std::pair<std::string, std::map<std::string, std::string>>> PRE = {
        {"natural", {}}, {"gentle", {{"corr", "60"}, {"spd", "90"}}}, {"tuned", {{"corr", "100"}, {"spd", "25"}}}, {"hard", {{"corr", "100"}, {"spd", "0"}}}, {"rap", {{"corr", "100"}, {"spd", "5"}}},
        {"man", {{"ch", "\"man\""}}}, {"woman", {{"ch", "\"woman\""}}}, {"child", {{"ch", "\"child\""}}}, {"deep", {{"ch", "\"deep\""}}}, {"bright", {{"ch", "\"bright\""}}},
        {"giant", {{"ch", "\"giant\""}}}, {"small", {{"ch", "\"small\""}}}, {"robot", {{"ch", "\"robot\""}, {"corr", "100"}, {"spd", "0"}}},
        {"double", {{"dbl", "60"}, {"wd", "80"}}}, {"wide", {{"dbl", "100"}, {"wd", "100"}, {"corr", "70"}, {"spd", "40"}}},
        {"group", {{"nv", "3"}, {"spr", "25"}, {"det", "12"}, {"fsp", ".6"}, {"wd", "70"}}},
        {"choir", {{"nv", "8"}, {"spr", "45"}, {"det", "18"}, {"fsp", "1.2"}, {"wd", "100"}, {"corr", "80"}, {"spd", "40"}}},
        {"octave", {{"nv", "6"}, {"spr", "30"}, {"det", "10"}, {"fsp", ".8"}, {"wd", "100"}, {"harm", "\"oct\""}, {"corr", "100"}, {"spd", "20"}}},
        {"thirds", {{"nv", "2"}, {"spr", "12"}, {"det", "6"}, {"wd", "60"}, {"harm", "\"third\""}, {"corr", "100"}, {"spd", "20"}, {"scaleN", "\"major\""}}},
        {"chord", {{"nv", "6"}, {"spr", "20"}, {"det", "10"}, {"fsp", ".5"}, {"wd", "100"}, {"harm", "\"triad\""}, {"corr", "100"}, {"spd", "15"}, {"scaleN", "\"major\""}}},
        {"poplead", {{"corr", "100"}, {"spd", "25"}, {"dbl", "25"}, {"wd", "70"}}}, {"pophard", {{"corr", "100"}, {"spd", "0"}, {"dbl", "35"}, {"wd", "80"}}},
        {"popair", {{"corr", "80"}, {"spd", "45"}, {"dbl", "45"}, {"wd", "100"}, {"fm", ".5"}}},
        {"low_range", {{"rg", "\"l\""}, {"corr", "100"}, {"spd", "0"}}}, {"high_range", {{"rg", "\"h\""}, {"corr", "100"}, {"spd", "0"}}}};
    for (const auto& pr : PRE) {
        run(VP(pr.second), L, R, v, 128);
        const double lv = db(rms(L, b0, b1)) - db(rms(v, b0, b1)), lr = db(rms(R, b0, b1)) - db(rms(v, b0, b1));
        const bool ok = finite(L) && finite(R) && rms(L, b0, b1) > 1e-3 && lv > -9 && lv < 6 && lr > -9 && lr < 6 && peak(L) < 1.5 && peak(R) < 1.5 && maxStep(L, 0, D + 4000) < .25;
        check("voice preset " + pr.first + ": finite, sound, level (dB vs dry), no start click", ok, lv);
        if (!ok) printf("     L %.2f dB R %.2f dB, peak %.3f, start step %.3f\n", lv, lr, peak(L), maxStep(L, 0, D + 4000));
    }
    // ---- latency and what it does ----
    run(VP({}), L, R, v, 128);
    { double m = 0; for (size_t i = D; i < v.size(); i++) m = std::max(m, (double)std::fabs(L[i] - v[i - D])); check("natural: the input exactly D = " + std::to_string(D) + " frames late (max diff)", m < 1e-7, m); }
    check("the latency is the page's vxLat (2 x 48000 / 85, rounded)", D == 1129, (double)D);
    run(VP({{"corr", "100"}, {"spd", "0"}}), L, R, v, 128);
    { const double f = strongest(L, 210, 245, b0, b1); check("hard tune, chromatic: 227 Hz is moved to A#3 233.1 Hz (Hz)", std::fabs(f - 233.08) < 1.5, f); }
    run(VP({{"corr", "100"}, {"spd", "0"}, {"scaleN", "\"major\""}}), L, R, v, 128);
    { const double f = strongest(L, 210, 245, b0, b1); check("hard tune, C major: 227 Hz is moved to A3 220 Hz (Hz)", std::fabs(f - 220) < 1.5, f); }
    run(VP({{"corr", "100"}, {"spd", "0"}, {"tune", "-30"}}), L, R, v, 128);
    { const double f = strongest(L, 210, 245, b0, b1), w = 233.08 * std::exp2(-.3 / 12); check("tuning -30 ct: A#3 lands 30 cents low (Hz)", std::fabs(f - w) < 1.5, f); }
    run(VP({{"corr", "0"}, {"pitch", "7"}}), L, R, v, 128);
    { const double f = strongest(L, 300, 360, b0, b1), w = 227 * std::exp2(7.0 / 12); check("pitch +7: 227 Hz comes out a fifth up (Hz)", std::fabs(f - w) < 2, f); }
    run(VP({{"ch", "\"giant\""}}), L, R, v, 128);
    { const double f = strongest(L, 100, 130, b0, b1); check("giant: an octave down (Hz)", std::fabs(f - 113.5) < 1.5, f); }
    run(VP({{"fm", "6"}}), L, R, v, 128); run(VP({{"fm", "0"}, {"pitch", ".0001"}}), L2, R2, v, 128);
    check("formant +6 changes the tone (2.27 kHz harmonic dB, +6 minus 0)", std::fabs(db(harm(L, 2270, b0, b1)) - db(harm(L2, 2270, b0, b1))) > 1.5, db(harm(L, 2270, b0, b1)) - db(harm(L2, 2270, b0, b1)));
    run(VP({{"nv", "8"}, {"spr", "45"}, {"det", "18"}, {"fsp", "1.2"}, {"wd", "100"}}), L, R, v, 128);
    { double s = 0; for (size_t i = b0; i < b1; i++) s += std::fabs(L[i] - R[i]); s /= (b1 - b0); check("choir: left and right differ (mean |L-R|)", s > .005, s); }
    run(VP({{"dbl", "100"}, {"wd", "100"}}), L, R, v, 128);
    { double s = 0; for (size_t i = b0; i < b1; i++) s += std::fabs(L[i] - R[i]); s /= (b1 - b0); check("doubler: left and right differ (mean |L-R|)", s > .005, s); }
    run(VP({{"corr", "100"}, {"spd", "0"}, {"mix", "0"}}), L, R, v, 128);
    { double m = 0; for (size_t i = D; i < v.size(); i++) m = std::max(m, (double)std::fabs(L[i] - v[i - D])); check("mix 0: the input exactly D frames late (max diff)", m < 1e-6, m); }
    { std::vector<float> z(v.size(), 0.f); run(VP({{"nv", "8"}, {"corr", "100"}}), L, R, z, 128); check("silence in, silence out (peak)", peak(L) == 0 && peak(R) == 0, peak(L)); }
    // ---- knobs turned while it plays ----
    {
        const std::string from = VP({{"corr", "60"}, {"spd", "40"}});
        for (const auto& to : {VP({{"corr", "100"}, {"spd", "0"}}), VP({{"corr", "60"}, {"spd", "40"}, {"pitch", "7"}}), VP({{"corr", "60"}, {"spd", "40"}, {"nv", "6"}, {"spr", "30"}, {"det", "10"}}),
                               VP({{"corr", "60"}, {"spd", "40"}, {"mix", "30"}}), VP({}), VP({{"corr", "60"}, {"spd", "40"}, {"fm", "4"}})}) {
            run(from, L, R, v, 128); double base = maxStep(L, D + 4000, L.size());
            run(to, L2, R2, v, 128); base = std::max(base, maxStep(L2, D + 4000, L2.size()));
            run(from, L2, R2, v, 128, [&](vox::Voice& d, size_t i) { if (i == (size_t)(1.5 * SR) / 128 * 128) d.set(jv(to)); });
            const double st = maxStep(L2, D + 4000, L2.size());
            check("turned while playing, no click (largest step / plain): " + to.substr(0, 60), finite(L2) && st < base * 1.6 + .01, st / base);
        }
    }
    // ---- block sizes, repeatability ----
    const std::string cho = VP({{"nv", "6"}, {"spr", "30"}, {"det", "10"}, {"fsp", ".8"}, {"wd", "100"}, {"harm", "\"oct\""}, {"corr", "100"}, {"spd", "20"}, {"dbl", "40"}});
    run(cho, L, R, v, 128); run(cho, L2, R2, v, 128);
    check("two runs give the same bits (sum of differences)", diffSum(L, L2) == 0 && diffSum(R, R2) == 0, diffSum(L, L2));
    for (int bl : {32, 512}) { run(cho, L2, R2, v, bl); check("blocks of " + std::to_string(bl) + " give the same bits as 128", diffSum(L, L2) == 0 && diffSum(R, R2) == 0, diffSum(L, L2)); }
    {   // the graph's path: settings by init() only (no set() before the first block), as albus and the engine do
        RenderContext c; c.sampleRate = SR; vox::Voice d(c); d.init(jv(VP({{"corr", "100"}, {"spd", "0"}, {"nv", "3"}})));
        L.assign(v.size(), 0); R.assign(v.size(), 0);
        for (size_t i = 0; i < v.size(); i += 128) d.process(&v[i], &v[i], &L[i], &R[i], (int)std::min<size_t>(128, v.size() - i));
        const double f = strongest(L, 210, 245, b0, b1);
        check("settings from init() only: plays and corrects (Hz)", finite(L) && std::fabs(f - 233.08) < 1.5, f);
    }
    {   // ---- sing it once: the learned notes lead the correction, by the song's beat (120 bpm: beat 4 = 2 s) ----
        for (const char* live : {"false", "true"}) {
            const auto v3 = sung(227, 4, .2);
            run(VP({{"corr", "100"}, {"spd", "0"}, {"live", live}, {"part", "\"0,4,57;4,4,59\""}}), L, R, v3, 128);
            const double f1 = strongest(L, 205, 260, (size_t)(.8 * SR), (size_t)(1.6 * SR)), f2 = strongest(L, 205, 260, (size_t)(2.8 * SR), (size_t)(3.6 * SR));
            check(std::string("learned part, live ") + live + ": the first note leads (Hz)", std::fabs(f1 - 220) < 2, f1);
            check(std::string("learned part, live ") + live + ": the next one by its beat (Hz)", std::fabs(f2 - 246.94) < 2.5, f2);
        }
        run(VP({{"corr", "100"}, {"spd", "0"}, {"part", "\"40,4,57\""}}), L, R, v, 128);
        { const double f = strongest(L, 210, 245, b0, b1); check("learned part, outside its notes: the scale as before (Hz)", std::fabs(f - 233.08) < 1.5, f); }
        run(VP({{"ch", "\"woman\""}, {"amt", "0"}}), L, R, v, 128);
        { const double f = strongest(L, 210, 245, b0, b1); check("new voice at 0: the singer's own pitch (Hz)", std::fabs(f - 227) < 1.5, f); }
    }
    {   // ---- doubles say s and t with the lead ----
        std::vector<float> t((size_t)SR, 0.f); uint32_t sd = 9; const size_t from = 24000, to = 24000 + 2400;   // 50 ms of "s"
        float last = 0;
        for (size_t i = from; i < to; i++) { sd ^= sd << 13; sd ^= sd >> 17; sd ^= sd << 5; const float w = (float)(.2 * ((double)sd / 4294967296.0 - .5)); t[i] = w - last; last = w; }
        for (const char* live : {"false", "true"}) {
            run(VP({{"dbl", "100"}, {"wd", "100"}, {"live", live}}), L, R, t, 128);
            const size_t lat = live[0] == 't' ? (size_t)vox::Voice::fastLatOf(SR) : (size_t)D;
            size_t end = 0; for (size_t i = 0; i < t.size(); i++) if (std::fabs(L[i]) > .01 || std::fabs(R[i]) > .01) end = i;
            const double late = ((double)end - (double)(to - 1 + lat)) * 1000 / SR;
            check(std::string("doubles, live ") + live + ": an s ends with the lead's, not 11 to 19 ms after (ms)", finite(L) && end > from && late < 5, late);
            const double lv = db(rms(L, from + lat + 480, to + lat)) - db(rms(t, from + 480, to));
            check(std::string("doubles, live ") + live + ": an s keeps about its level (dB vs dry)", std::fabs(lv) < 4, lv);
        }
    }
    {   // ---- low delay (live) ----
        const auto q = VP({{"corr", "100"}, {"spd", "0"}, {"live", "true"}});
        for (double hz : {90.0, 227.0, 600.0}) {
            const auto u = sung(hz, 3, .2); run(q, L, R, u, 128);
            const double want = 440 * std::exp2((std::round(69 + 12 * std::log2(hz / 440)) - 69) / 12);
            const double f = strongest(L, want * .96, want * 1.04, b0, b1), lv = db(rms(L, b0, b1)) - db(rms(u, b0, b1));
            check("live: " + std::to_string((int)hz) + " Hz comes out on the note (Hz)", finite(L) && std::fabs(f - want) < want * .006, f);
            check("live: level kept at " + std::to_string((int)hz) + " Hz (dB vs dry)", std::fabs(lv) < 1.5, lv);
            check("live: no click at " + std::to_string((int)hz) + " Hz (largest step / input's)", maxStep(L, b0, b1) < 1.5 * maxStep(u, b0, b1), maxStep(L, b0, b1) / maxStep(u, b0, b1));
        }
        // how late a sound comes out: noise (no pitch, so the reading stays where it starts) against the input
        std::vector<float> nz((size_t)(SR)); uint32_t z = 5; for (auto& x : nz) { z ^= z << 13; z ^= z >> 17; z ^= z << 5; x = (float)(.2 * ((double)z / 4294967296.0 - .5)); }
        run(q, L, R, nz, 128);
        int lag = 0; double best = -1e9;
        for (int d = 0; d < 1500; d++) { double c = 0; for (size_t i = 24000; i < 36000; i++) c += (double)L[i] * nz[i - d]; if (c > best) { best = c; lag = d; } }
        check("live: noise comes out within 6 ms (ms)", lag * 1000.0 / SR < 6, lag * 1000.0 / SR);
        {   // while it shifts, the reading wanders: uneven loudness shows how late the voice really is (worst of a low and a middle voice)
            double worst = 0;
            for (double hz : {90.0, 110.0, 227.0}) for (const char* pitch : {"1", "-3", "5"}) {
                auto u = sung(hz, 6, .2); uint32_t sd = 7; double g = 1; size_t next = 0;
                for (size_t i = 0; i < u.size(); i++) { if (i >= next) { sd ^= sd << 13; sd ^= sd >> 17; sd ^= sd << 5; g = g > .6 ? .25 : 1; next = i + 2400 + sd % 4800; } u[i] *= (float)g; }
                run(VP({{"pitch", pitch}, {"live", "true"}}), L, R, u, 128);
                const size_t W = (size_t)(SR / hz), from = 48000, to = u.size() - 4800;
                auto env = [&](const std::vector<float>& x) { std::vector<double> e(x.size()); double s = 0; for (size_t i = 0; i < x.size(); i++) { s += std::fabs(x[i]); if (i >= W) s -= std::fabs(x[i - W]); e[i] = s / W; } double m = 0; for (size_t i = from; i < to; i++) m += e[i]; m /= to - from; for (double& v2 : e) v2 -= m; return e; };
                const auto a = env(u), b = env(L); int at = 0; double top = -1e30;
                for (int d = 0; d < 1500; d++) { double c = 0; for (size_t i = from; i < to; i++) c += b[i] * a[i - d]; if (c > top) { top = c; at = d; } }
                worst = std::max(worst, at * 1000.0 / SR);
            }
            check("live, shifting: the voice is at most 11 ms late (ms)", worst < 11, worst);
        }
        check("live: tells the graph 4 ms (samples)", vox::Voice::fastLatOf(SR) == 192, (double)vox::Voice::fastLatOf(SR));
        run(VP({{"live", "true"}}), L, R, v, 128); double md = 0; for (size_t i = 400; i < v.size(); i++) md = std::max(md, (double)std::fabs(L[i] - v[i - 192]));
        check("live, nothing to change: the input 4 ms late (max diff)", md == 0, md);
        // the voice's shape held apart: a vowel with one clear resonance at 1 kHz
        auto vowel = sung(150, 3, .12); { double y1 = 0, y2 = 0; const double rr = std::exp(-M_PI * 120 / SR), c = 2 * rr * std::cos(2 * M_PI * 1000 / SR);
            for (float& x : vowel) { const double y = x * .12 + c * y1 - rr * rr * y2; y2 = y1; y1 = y; x = (float)y; } }
        // the pitch heard and where the resonance is (the harmonics' weighted middle between 500 and 2500 Hz)
        auto shapeAt = [&](const std::vector<float>& x, double f0) { double s = 0, sw = 0; for (double f = f0 * std::ceil(500 / f0); f < 2500; f += f0) { const double a = harm(x, f, b0, b1); s += a * a * f; sw += a * a; } return s / std::max(1e-18, sw); };
        const double dryAt = shapeAt(vowel, 150);
        struct Case { const char* n; std::map<std::string, std::string> o; double ratio, lo, hi; };
        for (const Case& k : std::vector<Case>{{"pitch +12", {{"pitch", "12"}}, 2, .85, 1.2}, {"woman", {{"ch", "\"woman\""}}, 2, 1.07, 1.35},
                                               {"man", {{"ch", "\"man\""}}, 1, .9, 1.1}, {"deep", {{"ch", "\"deep\""}}, 1, .74, .93},
                                               {"formant +6", {{"fm", "6"}}, 1, 1.1, 1.6}, {"giant", {{"ch", "\"giant\""}}, .5, .65, .88}}) {
            auto o = k.o; o["live"] = "true"; run(VP(o), L, R, vowel, 128);
            const double f0 = 150 * k.ratio, f = strongest(L, f0 * .9, f0 * 1.1, b0, b1), at = shapeAt(L, f0) / dryAt, lv = db(rms(L, b0, b1)) - db(rms(vowel, b0, b1));
            const std::string n = std::string("live ") + k.n;
            check(n + ": on its pitch (Hz)", finite(L) && std::fabs(f - f0) < f0 * .012, f);
            check(n + ": the resonance where it belongs (times the dry)", at > k.lo && at < k.hi, at);
            check(n + ": level (dB vs dry)", std::fabs(lv) < 6, lv);
            check(n + ": no click (largest step / peak)", maxStep(L, b0, b1) < peak(L) * .8, maxStep(L, b0, b1) / peak(L));
        }
        { std::vector<float> noise((size_t)SR); uint32_t sd = 5; for (float& x : noise) { sd ^= sd << 13; sd ^= sd >> 17; sd ^= sd << 5; x = (float)((sd / 4294967296.0 - .5) * .2); }
          run(VP({{"ch", "\"woman\""}, {"live", "true"}}), L, R, noise, 128); const double lv = db(rms(L, 24000, 48000)) - db(rms(noise, 24000, 48000));
          check("live with a character: breath and s sounds keep their level (dB vs dry)", finite(L) && std::fabs(lv) < 4, lv); }
        run(VP({{"ch", "\"man\""}, {"live", "true"}, {"nv", "8"}, {"harm", "\"triad\""}, {"fsp", "1.2"}, {"corr", "100"}}), L, R, v, 128);
        check("live choir with a character: finite, sound, no burst when the voice starts (peak / input's)", finite(L) && finite(R) && rms(L, b0, b1) > 1e-3 && peak(L) < 2.6 * peak(v), peak(L) / peak(v));
        run(VP({{"pitch", "19"}}), L, R, v, 128); run(VP({{"pitch", "19"}, {"live", "true"}}), L2, R2, v, 128);
        check("live beyond an octave: the full voices, same bits", diffSum(L, L2) == 0, diffSum(L, L2));
        run(VP({{"corr", "100"}, {"spd", "20"}, {"nv", "4"}, {"det", "15"}, {"dbl", "60"}, {"live", "true"}}), L, R, v, 128);
        check("live with doubles: finite, left and right differ", finite(L) && finite(R) && diffSum(L, R) / L.size() > .01, diffSum(L, R) / L.size());
        run(VP({{"corr", "100"}, {"spd", "0"}}), L, R, v, 128, [&](vox::Voice& d, size_t i) { if (i == 72000 / 128 * 128) d.set(jv(q)); });
        check("live switched on while singing: no click (largest step)", maxStep(L, 70000, 76000) < 1.6 * maxStep(L, b0, b1), maxStep(L, 70000, 76000) / maxStep(L, b0, b1));
    }
    {   // ---- learns your notes: somebody sings a phrase again and again, off by up to 65 cents; which notes are they pulled to? ----
        static const int phrase[] = {57, 60, 62, 64, 62, 60, 57, 55, 57, 64, 67, 64}; const int NN = 12, ROUNDS = 8;
        struct Sung { std::vector<float> x; std::vector<int> note; std::vector<double> off; };
        auto take = [&](uint32_t seed, int rounds, double most) {
            Sung S; uint32_t r = seed; auto rnd = [&] { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return r / 4294967296.0; }; double ph = 0;
            for (int q = 0; q < rounds * NN; q++) {
                const double off = std::max(-most, std::min(most, .32 * std::sqrt(-2 * std::log(rnd() + 1e-9)) * std::cos(2 * M_PI * rnd()))), hz = 440 * std::exp2((phrase[q % NN] + off - 69) / 12); const int n = (int)(.28 * SR);
                for (int i = 0; i < n; i++) { ph += hz / SR; ph -= std::floor(ph); double b = 0; for (int h = 1; h <= 10; h++) b += std::sin(2 * M_PI * h * ph) / h; const double g = std::min(1.0, std::min(i, n - i) / (.008 * SR)); S.x.push_back((float)(.2 * g * b)); }
                S.note.push_back(phrase[q % NN]); S.off.push_back(off);
            }
            return S;
        };
        // wrong: how often the note it is pulled to is not the one that was meant, in rounds [from, to)
        auto wrong = [&](const Sung& S, const std::string& set, bool sung, const std::string& name, int from, int to, int block, std::vector<double>* seen = nullptr) {
            RenderContext c; c.sampleRate = SR; vox::Voice d(c); d.init(jv(set)); if (!name.empty()) d.named(name);
            std::vector<float> l((size_t)block), rr((size_t)block); const int n = (int)(.28 * SR); long bad = 0, all = 0; RenderContext::sung() = sung;
            for (size_t i = 0; i + (size_t)block <= S.x.size(); i += (size_t)block) {
                c.currentFrame = (double)i;
                d.process(&S.x[i], &S.x[i], l.data(), rr.data(), block); const size_t at = i + (size_t)block - 1; const int q = (int)(at / (size_t)n), in = (int)(at % (size_t)n);
                double m = 0; for (auto& k : d.meters()) if (k.first == "m") m = k.second;
                if (seen) seen->push_back(m);
                if (q < (int)S.note.size() && q / NN >= from && q / NN < to && in > .07 * SR && in < .26 * SR) { all++; bad += m != 0 && (int)m != S.note[(size_t)q]; }
            }
            RenderContext::sung() = false; return 100.0 * bad / std::max(1L, all);
        };
        const auto base = VP({{"corr", "100"}, {"spd", "0"}, {"live", "true"}}), on = base.substr(0, base.size() - 1) + ",\"sense\":true}";
        {   // ---- sing it once follows the singer: early, late, or with the song standing still (part_follow.h) ----
            const Sung S = take(4711, 4, .65);
            auto part = [&](double by, int up) { std::string p; char z[64]; for (size_t q = 0; q < S.note.size(); q++) { snprintf(z, sizeof z, "%s%.4f,%.4f,%d", q ? ";" : "", 4 + ((double)q * .28 + by) * 2, .56, S.note[q] + up); p += z; } return base.substr(0, base.size() - 1) + ",\"part\":\"" + p + "\"}"; };
            auto at = [&](const std::string& set, bool rolls, int block = 128, std::vector<double>* seen = nullptr, int from = 0) { RenderContext::rolling() = rolls; const double w = wrong(S, set, false, "", from, 4, block, seen); RenderContext::rolling() = true; return w; };
            const double none = at(base, true);
            auto early = [&](double by) { return part(by - 2, 0); };   // the song starts at beat 0, the part at beat 4: two seconds back
            const double on0 = at(early(0), true), late = at(early(-.15), true), ahead = at(early(.15), true);
            check("sing it once: on the beat (% wrong notes)", none > 3 && on0 < none / 3, on0);
            check("sing it once: the singer is .15 s late (% wrong)", late < none / 2, late);
            check("sing it once: the singer is .15 s early (% wrong)", ahead < none / 2, ahead);
            const double stands = at(part(0, 0), false, 128, nullptr, 1);
            check("sing it once: the song stands, by the voice alone (% wrong)", stands < none / 2, stands);
            std::vector<double> x, y; at(base, false, 128, &x); at(part(0, 6), false, 128, &y);   // a part that has nothing to do with it
            long other = 0; for (size_t i = 0; i < x.size(); i++) other += x[i] != y[i];
            {   // a dial moved and a tempo that breathes (pads) while the song stands: it does not lose its place
                RenderContext c; c.sampleRate = SR; c.bpm = 120; vox::Voice a(c), b(c); a.init(jv(part(0, 0))); b.init(jv(part(0, 0))); RenderContext::rolling() = false;
                long apart = 0, all = 0; std::vector<float> l(128), rr(128);
                auto note = [](vox::Voice& d) { for (auto& k : d.meters()) if (k.first == "m") return k.second; return 0.; };
                for (size_t i = 0; i + 128 <= S.x.size(); i += 128) {
                    c.currentFrame = (double)i; c.bpm = 120; a.process(&S.x[i], &S.x[i], l.data(), rr.data(), 128);
                    if (i % 4096 == 0) b.set(jv("{\"width\":" + std::to_string(50 + i / 4096 % 9) + "}"));
                    c.bpm = 118 + (double)(i / 128 % 5); b.process(&S.x[i], &S.x[i], l.data(), rr.data(), 128); all++; apart += note(a) != note(b);
                }
                RenderContext::rolling() = true; check("sing it once: a dial and a breathing tempo leave it its place (% apart)", 100. * apart / all < 3, 100. * apart / all);
            }
            check("sing it once: the song stands, something else is sung: as without (% changed)", 100. * other / x.size() < 3, 100. * other / x.size());
        }
        double plain = 0, first = 0, later = 0;
        for (uint32_t seed : {11u, 222u, 3333u, 44444u}) {
            const Sung S = take(seed * 7919, ROUNDS, .65);
            plain += wrong(S, base, true, "", 2, ROUNDS, 128) / 4; first += wrong(S, on, true, "a:" + std::to_string(seed), 0, 1, 128) / 4; later += wrong(S, on, true, "b:" + std::to_string(seed), 2, ROUNDS, 128) / 4;
        }
        printf("info sung off by up to 65 cents, pulled to a wrong note: without learning %.1f %%, first time %.1f %%, from the third time on %.1f %%\n", plain, first, later);
        check("learns your notes: from the third time on at most a third of the wrong notes (%)", plain > 3 && later < plain / 3, later);
        {   const Sung S = take(99, 2, .65); std::vector<double> a, b; wrong(S, base, false, "", 0, 2, 128, &a); wrong(S, on, false, "", 0, 2, 128, &b); check("learns your notes: a song that plays, nothing kept: as before", a == b, (double)a.size());
            auto s1 = noteSense("keep", true); wrong(S, on, false, "keep", 0, 2, 128); check("learns your notes: what plays from the song is not learned from", s1->empty(), 0);
            wrong(S, on, true, "keep", 0, 2, 128); const std::string mem = s1->text(); check("learns your notes: what is sung is", NoteSense::fits(mem.size()), (double)mem.size());
            const auto with = on.substr(0, on.size() - 1) + ",\"mem\":\"" + mem + "\"}"; std::vector<double> p1, p2, p3;
            wrong(S, with, false, "play", 0, 2, 128, &p1); wrong(S, with, false, "", 0, 2, 128, &p2); check("learns your notes: playback and an export take the same notes", p1 == p2, (double)p1.size());
            wrong(S, with, false, "", 0, 2, 32, &p3); long d = 0; for (size_t i = 0; i < p2.size() && i * 4 + 3 < p3.size(); i++) d += p2[i] != p3[i * 4 + 3]; check("learns your notes: the same at any buffer size", d == 0, (double)d); }
        {   // somebody who means another note gets it: clean notes, never sung in that order before
            auto s1 = noteSense("free", true); const Sung L1 = take(5, 6, .2); wrong(L1, on, true, "free", 0, 6, 128);
            Sung S; double ph = 0; static const int other[] = {57, 61, 63, 58, 56, 65, 66, 59}; const int n = (int)(.28 * SR);
            for (int q = 0; q < 8; q++) { const double hz = 440 * std::exp2((other[q] + (q & 1 ? .28 : -.28) - 69) / 12); for (int i = 0; i < n; i++) { ph += hz / SR; ph -= std::floor(ph); double b = 0; for (int h = 1; h <= 10; h++) b += std::sin(2 * M_PI * h * ph) / h; S.x.push_back((float)(.2 * b * std::min(1.0, std::min(i, n - i) / (.008 * SR)))); } S.note.push_back(other[q]); }
            const double w = wrong(S, on, true, "free", 0, 1, 128); check("learns your notes: a new note sung within 28 cents is never taken away (%)", w == 0, w); }
        {   // it has to help first
            const Sung S = take(7, 1, .65); std::vector<double> a, b; wrong(S, base, true, "", 0, 1, 128, &a); wrong(S, on, true, "new", 0, 1, 128, &b); check("learns your notes: until it has shown that it helps, as without", a == b && !noteSense("new", true)->helps, (double)a.size());
            NoteSense q; q.heard(60, 62); const std::string no = q.text(); q.trust(true); const std::string yes = q.text(); NoteSense u, w; u.take(no); w.take(yes); check("learns your notes: the song keeps whether it helps", no.size() == 145 && yes.size() == 144 && !u.helps && w.helps && u.text() == no && w.text() == yes, (double)no.size());
            q.trust(true); NoteJudge j; const auto near1 = [](double x) { return std::round(x); }; const auto any = [](int) { return true; };
            for (int n = 0; n < 6; n++) { for (int i = 0; i < 60; i++) j.at(q, 64.1, 5, 64, 65, 60, near1, any); j.end(q, near1, any); } check("learns your notes: a habit that takes notes away is no longer used", !q.helps, q.gain);
            for (int n = 0; n < 12; n++) { for (int i = 0; i < 60; i++) j.at(q, 64.1, 5, i % 2 ? 63 : 64, 64, 60, near1, any); j.end(q, near1, any); } check("learns your notes: one that holds them is used again", q.helps, q.gain); }
        {   NoteSense q; for (int i = 0; i < 1000; i++) q.heard(60, 62); check("learns your notes: counts stay small", q.at(60, 62) <= 15, q.at(60, 62)); double f[12], sum = 0; q.shares(60, f); for (double x : f) sum += x; check("learns your notes: what came after a note is likely there, and the shares are 1 in all", f[2] > .5 && std::fabs(sum - 1) < 1e-9, f[2]); q.take("zzz"); check("learns your notes: a damaged text is nothing", q.empty(), 0); }
    }
    // ---- notes you play: the choir sings the keys that are held, the voice is tuned to them ----
    {
        auto keys = [](std::vector<int> p) { Processor::HeldKeys h; for (int q : p) h.add(q); return h; };
        auto hz = [](double m) { return 440 * std::exp2((m - 69) / 12); };
        const size_t K0 = 48000, K1 = 96000;   // the keys go down after 1 s and up after 2 s
        for (const char* live : {"true", "false"}) {
            const std::string w = std::string("played voices, ") + (live[0] == 't' ? "low delay" : "usual") + ": ";
            const int64_t late = live[0] == 't' ? 192 : D;
            auto hook = [&](std::vector<int> p) { return [&, p](vox::Voice& d, size_t i) { d.keysHeld = i >= K0 && i < K1 ? keys(p) : Processor::HeldKeys(); }; };
            const std::string P = VP({{"harm", "\"played\""}, {"live", live}, {"wd", "0"}});
            run(P, L, R, v, 128, hook({60, 64, 67}));
            double md = 0; for (size_t i = (size_t)late + 480; i < K0; i++) md = std::max(md, (double)std::fabs(L[i] - v[i - late])); check(w + "no key held, the singer untouched (max diff)", md < 1e-6, md);
            md = 0; for (size_t i = 139000; i < v.size(); i++) md = std::max(md, (double)std::fabs(L[i] - v[i - late])); check(w + "keys let go, the singer alone again (max diff)", md < 1e-6, md);
            double lo = 1e9, own = harm(v, 227, 60000, 90000), pmax = 0;
            for (int q : {60, 64, 67}) { const double f = strongest(L, hz(q) * .97, hz(q) * 1.03, 60000, 90000), a = harm(L, f, 60000, 90000); pmax = std::max(pmax, std::fabs(1200 * std::log2(f / hz(q)))); lo = std::min(lo, a / own); }
            check(w + "C4 E4 G4 are sung, in tune (cents off)", pmax < 12, pmax); check(w + "each of them is heard (against the singer)", lo > (live[0] == 't' ? .2 : .08), lo);  // the usual grains lose a note moved up this far, in Pitch too
            check(w + "the singer goes on beside them (level of 227 Hz)", std::fabs(db(harm(L, 227, 60000, 90000) / own)) < 1, db(harm(L, 227, 60000, 90000) / own));
            check(w + "finite, no step at the keys", finite(L) && peak(L) < 1.5 && maxStep(L, K0 - 100, K0 + 9000) < 2.2 * maxStep(v, 60000, 90000), maxStep(L, K0 - 100, K0 + 9000) / maxStep(v, 60000, 90000));
            // how soon a key is heard: from the key to a tenth of its level, by what differs from the singer alone
            size_t at = K0; for (; at < K1; at++) if (std::fabs(L[at] - v[at - late]) > .02) break;
            check(w + "a key is heard at once (ms after the voice's own delay)", at - K0 < (size_t)late + 480, (at - K0 - (live[0] == 't' ? 0. : (double)late)) / 48.);
            run(P, L2, R2, v, 32, hook({60, 64, 67})); check(w + "blocks of 32 as 128", diffSum(L, L2) == 0, diffSum(L, L2));
            run(VP({{"harm", "\"played\""}, {"live", live}, {"wd", "0"}, {"plev", "100"}}), L, R, v, 128, hook({60}));
            check(w + "Played voices all the way up: silent without a key", rms(L, 20000, K0) < 1e-6, rms(L, 20000, K0)); { const double a = harm(L, 227, 60000, 90000) / own; check(w + "and with one only that key (227 Hz left)", a < .05, a); }
            run(P, L, R, v, 128, hook({36})); { const double f = strongest(L, 125, 140, 60000, 90000); check(w + "a key two octaves down comes an octave nearer (Hz)", std::fabs(f - hz(48)) < 1.5, f); }
            run(P, L, R, v, 128, hook({48, 50, 52, 53, 55, 57, 59, 60, 62, 64})); check(w + "ten keys at once: level (dB)", finite(L) && peak(L) < 1.5 && db(rms(L, 60000, 90000) / rms(v, 60000, 90000)) < 6, db(rms(L, 60000, 90000) / rms(v, 60000, 90000)));
            const std::string U = VP({{"scaleN", "\"played\""}, {"corr", "100"}, {"spd", "0"}, {"live", live}});
            run(U, L, R, v, 128, hook({64, 79})); { const double f = strongest(L, 180, 270, 60000, 90000); check(w + "tuned to the keys: 227 Hz goes to the nearer of E and G, G3 (Hz)", std::fabs(f - hz(55)) < 1.5, f); }
            { const double f = strongest(L, 180, 270, 20000, K0); check(w + "no key held: nothing is pulled (Hz)", std::fabs(f - 227) < .8, f); }
        }
        // a voice that swings 6 times a second by 50 cents: the played voice swings with it, and not when Correct is full
        std::vector<float> u(v.size()); { double ph = 0; for (size_t i = 0; i < u.size(); i++) { ph += 227 * std::exp2(.5 * std::sin(2 * M_PI * 6 * i / SR) / 12) / SR; double b = 0; for (int h = 1; h <= 12; h++) b += std::sin(2 * M_PI * h * ph) / h; u[i] = (float)(.15 * b); } }
        auto swing = [&](const char* corr) {
            run(VP({{"harm", "\"played\""}, {"live", "true"}, {"plev", "100"}, {"corr", corr}, {"spd", "0"}}), L, R, u, 128, [&](vox::Voice& d, size_t) { d.keysHeld = keys({60}); });
            return harm(L, hz(60), 60000, 108000) / (rms(L, 60000, 108000) + 1e-9);   // a steady tone keeps its strength in one place
        };
        const double soft = swing("0"), hard = swing("100"); check("played voices: the singer's vibrato is in them, Correct takes it out (steadiness, full against none)", hard > 1.15 * soft, hard / soft);
    }
    // ---- cost ----
    {
        const auto t0 = std::chrono::steady_clock::now(); run(VP({{"nv", "8"}, {"spr", "45"}, {"det", "18"}, {"fsp", "1.2"}, {"corr", "80"}, {"dbl", "100"}}), L, R, v, 128);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), x = 3.0 / std::max(s, 1e-9);
        printf("info choir of 8 + doubler: %.0f x real time\n", x);
    }
    printf("voice_check: %s %d/%d\n", fails ? "FAIL" : "PASS", total - fails, total);
    return fails ? 1 : 0;
}
