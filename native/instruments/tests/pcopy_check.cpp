// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The changeable copy (pcopy.cpp) against the instruments it was made of: records one of Fortuan's own synths the way the app does
// (native/app/copies/), plays the copy and compares. How near it is = the mean difference of the two sounds' band levels in dB.
//   pcopy_check          the checks
//   pcopy_check table    the numbers for every synth, for docs/native-ui/changeable-copies.md
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include "../instrument.h"
#include "../pcopy_map.h"

using namespace al;
using namespace al::inst;
using Vec = std::vector<float>;
static int bad = 0, all = 0;
static void ok(bool c, const std::string& what) { ++all; if (!c) { ++bad; std::printf("FAILED %s\n", what.c_str()); } }

constexpr double SR = 48000;
struct Snd { Vec L, R; };
struct Dial { std::string k; double lo, hi, def; bool log; double at(double x) const { return log ? lo * std::pow(hi / lo, x) : lo + (hi - lo) * x; } double place(double v) const { return log ? std::log(v / lo) / std::log(hi / lo) : (v - lo) / (hi - lo); } };
struct Synth { std::string preset; std::vector<Dial> d; };

static Snd play(Instrument& I, int pitch, double vel, double hold, double total, int block = 256) {
    Snd s; const long N = (long)(total * SR), off = (long)(hold * SR);
    s.L.resize((size_t)N); s.R.resize((size_t)N);
    I.noteOn(0, pitch, vel);
    for (long i = 0; i < N; i += block) {
        const int n = (int)std::min<long>(block, N - i);
        if (off >= i && off < i + n) I.noteOff((int)(off - i), pitch);
        I.process(&s.L[(size_t)i], &s.R[(size_t)i], n);
    }
    return s;
}
static Snd real(const Synth& y, const std::vector<double>& x, int pitch, double vel, double hold, double total) {
    auto I = makeInstrument(y.preset);
    I->prepare(SR); I->setTempo(120);
    for (size_t i = 0; i < y.d.size(); i++) I->set(y.d[i].k, y.d[i].at(x[i]));
    JValue o; o.t = JValue::Object; I->setJson(o);
    Vec a(256), b(256); for (int i = 0; i < 20; i++) I->process(a.data(), b.data(), 256);
    return play(*I, pitch, vel, hold, total);
}
// the mean difference in dB of the bands that can be heard
static double apart(const Snd& a, const Snd& b, double hold, double rel) {
    pcopy::Meter m(SR);
    std::vector<float> x(pcopy::kCell), y(pcopy::kCell);
    m.measure(a.L.data(), a.R.data(), a.L.size(), hold, rel, x.data()); m.measure(b.L.data(), b.R.data(), b.L.size(), hold, rel, y.data());
    double top = -200, s = 0; int n = 0;
    for (float v : x) top = std::max<double>(top, v);
    for (size_t i = 0; i < x.size(); i++) {
        const double u = std::max<double>(x[i], top - 60), v = std::max<double>(y[i], top - 60);
        if (u <= top - 60 && v <= top - 60) continue;
        s += std::fabs(u - v); n++;
    }
    return n ? s / n : 0;
}
static JValue num(double v) { JValue j; j.t = JValue::Number; j.n = v; return j; }
static JValue& at(JValue& j, const std::string& k) { for (auto& p : j.o) if (p.first == k) return p.second; j.o.push_back({k, JValue()}); return j.o.back().second; }
static JValue arr() { JValue j; j.t = JValue::Array; return j; }

struct Copy { JValue json; std::vector<std::shared_ptr<Vec>> L, R; std::shared_ptr<Vec> map; std::vector<std::vector<double>> places; double bytes = 0; };
static Copy record(const Synth& y, const std::vector<int>& roots, int steps, int extra, bool full, const std::vector<std::vector<double>>& used = {}, double held = 2.5, double rel = 1.5) {
    Copy c; const int D = (int)y.d.size();
    std::vector<double> base; for (auto& d : y.d) base.push_back(d.place(d.def));
    std::vector<char> keeps;
    auto run = [&](std::vector<double> x, double vel, bool keep) { x.push_back(vel); c.places.push_back(x); keeps.push_back(keep); };
    run(base, .8, true); run(base, .3, false);
    for (int i = 0; i < D; i++) for (int s = 0; s < steps; s++) {
        auto x = base; x[(size_t)i] = (double)s / (steps - 1);
        if (std::fabs(x[(size_t)i] - base[(size_t)i]) > .06) run(x, .8, full || s == 0 || s == steps - 1);
    }
    std::mt19937 g(7); std::uniform_real_distribution<double> u(0, 1);
    for (const auto& x : pcopy::farthest(c.places, used, extra - 4, .05)) { run({x.begin(), x.end() - 1}, x.back(), full); extra--; }   // the places a song goes to, and at least four spread over all
    for (int i = 0; i < extra && D > 1; i++) { std::vector<double> x; for (int k = 0; k < D; k++) x.push_back(u(g)); run(x, .3 + .6 * u(g), full); }
    c.map = std::make_shared<Vec>();
    JValue cp; cp.t = JValue::Object;
    at(cp, "held") = num(held); at(cp, "rel") = num(rel); at(cp, "vel") = num(1);
    JValue rs = arr(); for (int r : roots) rs.a.push_back(num(r)); at(cp, "roots") = rs;
    JValue ds = arr(); for (auto& d : y.d) { JValue o; o.t = JValue::Object; at(o, "k").t = JValue::String; at(o, "k").s = d.k; at(o, "lo") = num(d.lo); at(o, "hi") = num(d.hi); at(o, "def") = num(d.def); at(o, "log").t = JValue::Bool; at(o, "log").b = d.log; ds.a.push_back(o); } at(cp, "d") = ds;
    JValue runs = arr(); pcopy::Meter m(SR);
    for (size_t r = 0; r < c.places.size(); r++) {
        auto L = std::make_shared<Vec>(), R = std::make_shared<Vec>(); JValue lp = arr();
        for (int root : roots) {
            const Snd s = real(y, c.places[r], root, c.places[r].back(), held, held + rel);
            std::vector<float> cell(pcopy::kCell); m.measure(s.L.data(), s.R.data(), s.L.size(), held, rel, cell.data());
            for (float v : cell) c.map->push_back((float)std::lround(v * pcopy::kMapScale * 32768) / 32768.f);
            if (!keeps[r]) continue;
            const size_t n = (size_t)(held * SR);
            const pcopy::Loop q = pcopy::findLoop(s.L.data(), s.R.data(), n);
            lp.a.push_back(num(q.from / SR)); lp.a.push_back(num(q.to / SR));
            L->insert(L->end(), s.L.begin(), s.L.begin() + (long)n); R->insert(R->end(), s.R.begin(), s.R.begin() + (long)n);
        }
        JValue o; o.t = JValue::Object; JValue x = arr(); for (double v : c.places[r]) x.a.push_back(num(v)); at(o, "x") = x; at(o, "g") = num(1); at(o, "lp") = lp; runs.a.push_back(o);
        c.L.push_back(keeps[r] ? L : nullptr); c.R.push_back(keeps[r] ? R : nullptr); if (keeps[r]) c.bytes += L->size() * 4.0;
    }
    at(cp, "runs") = runs;
    c.json.t = JValue::Object; at(c.json, "cp") = cp;
    return c;
}
static std::unique_ptr<Instrument> open(const Copy& c, const Synth& y, const std::vector<double>& x) {
    auto I = makeInstrument("pcopy"); I->prepare(SR);
    JValue j = c.json; for (size_t i = 0; i < y.d.size(); i++) at(j, y.d[i].k) = num(y.d[i].at(x[i]));
    I->setJson(j);
    for (size_t i = 0; i < c.L.size(); i++) if (c.L[i]) I->setZoneSample(i, c.L[i], c.R[i]);
    I->setSample(c.map, c.map);
    return I;
}

int main(int argc, char** argv) {
    const std::vector<Synth> S = {
        {"analog", {{"cutoff", 0, 0, 2400, true}, {"res", 0, 100, 20, false}, {"a", .001, 2, .005, true}, {"r", .01, 3, .2, true}}},
        {"wtab", {{"pos", 0, 1, .3, false}, {"cut", 60, 18000, 6000, true}, {"a", .001, 2, .005, true}, {"r", .01, 3, .2, true}}},
        {"fm6", {{"l2", 0, 0, 55, false}, {"ei", 0, 0, 60, false}, {"fb", 0, 0, 20, false}, {"rel", 0, 0, .3, true}}}};
    const bool table = argc > 1 && !std::strcmp(argv[1], "table");
    for (size_t si = 0; si < (table ? S.size() : 1); si++) {
        Synth y = S[si];
        {   // the dials this synth has, with its own ranges
            auto I = makeInstrument(y.preset); std::vector<Dial> d;
            for (auto& q : y.d) for (auto& p : I->params()) if (p.key == q.k) { q.lo = p.min; q.hi = p.max; if (q.lo <= 0) q.log = false; d.push_back(q); }
            if (table && d.size() < y.d.size()) { std::printf("%s has:", y.preset.c_str()); for (auto& p : I->params()) std::printf(" %s", p.key.c_str()); std::puts(""); }
            y.d = d;
        }
        ok(!y.d.empty(), y.preset + " has dials");
        for (int full = 0; full < (table ? 2 : 1); full++) {
            const Copy c = record(y, {36, 60}, 5, 16, full);
            std::vector<double> base(c.places[0].begin(), c.places[0].end() - 1);
            const double same = apart(real(y, base, 60, .8, 2.5, 4), play(*open(c, y, base), 60, .8, 2.5, 4), 2.5, 1.5);
            double one = 0, four = 0, none = 0, soft = 0; std::mt19937 g(11); std::uniform_real_distribution<double> u(.03, .97);
            for (size_t i = 0; i < y.d.size(); i++) { auto x = base; x[i] = u(g); one += apart(real(y, x, 60, .8, 2.5, 4), play(*open(c, y, x), 60, .8, 2.5, 4), 2.5, 1.5) / (double)y.d.size(); }
            const int T = 8; const Snd b0 = real(y, base, 60, .8, 2.5, 4);
            for (int i = 0; i < T; i++) { auto x = base; for (double& v : x) v = u(g); const Snd t = real(y, x, 60, .8, 2.5, 4); none += apart(t, b0, 2.5, 1.5) / T; four += apart(t, play(*open(c, y, x), 60, .8, 2.5, 4), 2.5, 1.5) / T; }
            soft = apart(real(y, base, 60, .5, 1.2, 3), play(*open(c, y, base), 60, .5, 1.2, 3), 1.2, 1.5);
            std::printf("%-8s %s  untouched %.2f  one dial %.2f  all four %.2f (dials ignored: %.2f)  softer and shorter %.2f dB   %zu runs, %.0f MB unpacked\n", y.preset.c_str(), full ? "full " : "small", same, one, four, none, soft, c.places.size(), c.bytes / 1e6);
            if (full) continue;
            ok(same < 1.2, y.preset + ": untouched it sounds as recorded");
            ok(four < none * .75, y.preset + ": the dials change it as they do the real one");
            const Snd p = play(*open(c, y, base), 60, .8, 2.5, 4, 256), q = play(*open(c, y, base), 60, .8, 2.5, 4, 61);
            double d = 0; for (size_t i = 0; i < p.L.size(); i++) d = std::max<double>(d, std::fabs(p.L[i] - q.L[i]));
            ok(d < 1e-6, "the block size changes nothing");
            // held far longer than it was recorded: it goes on, about as loud, and is silent after the key
            const Snd far_ = play(*open(c, y, base), 60, .8, 9, 13);
            auto rms = [&](double a, double b) { double s = 0; long n = 0; for (long i = (long)(a * SR); i < (long)(b * SR); i++, n++) s += far_.L[(size_t)i] * far_.L[(size_t)i]; return std::sqrt(s / (double)n); };
            const Snd rr = real(y, base, 60, .8, 9, 13); double rs = 0; long rn = 0; for (long i = (long)(8 * SR); i < (long)(8.9 * SR); i++, rn++) rs += rr.L[(size_t)i] * rr.L[(size_t)i]; rs = std::sqrt(rs / (double)rn);
            ok(std::fabs(20 * std::log10((rms(8, 8.9) + 1e-6) / (rs + 1e-6))) < 3, "a long note stays as loud as the real one");
            ok(rms(12.5, 13) < 1e-4, "after the key it ends");
            // a dial turned while it sounds does not click
            auto I = open(c, y, base); I->noteOn(0, 60, .8); Vec a(64), b(64); float last = 0, jump = 0, still = 0; bool fine = true;
            for (int k = 0; k < 3000; k++) {
                if (k == 300 || k == 600) I->set(y.d[0].k, y.d[0].at(k == 300 ? 0 : 1));   // how steep the sound itself is there
                if (k > 1000) I->set(y.d[0].k, y.d[0].at(.5 + .5 * std::sin(k * .02)));
                I->process(a.data(), b.data(), 64);
                for (float v : a) { fine = fine && std::isfinite(v); if (k > 100) (k > 1000 ? jump : still) = std::max(k > 1000 ? jump : still, std::fabs(v - last)); last = v; }
            }
            ok(fine, "every sample is a number");
            ok(jump < still * 4 + .05f, "a turning dial does not click");
            auto M = open(c, y, base); std::vector<std::pair<const char*, double>> own = {{"cpcut", 400}, {"cpdrv", 60}, {"cpspc", 50}};
            for (auto& o : own) { auto Z = open(c, y, base); Z->set(o.first, o.second); const Snd z = play(*Z, 60, .8, 1, 2); double df = 0; const Snd z0 = play(*open(c, y, base), 60, .8, 1, 2); for (size_t i = 0; i < z.L.size(); i++) df = std::max<double>(df, std::fabs(z.L[i] - z0.L[i])); ok(df > .001, std::string("its own dial works: ") + o.first); }
        }
    }
    for (size_t si = 0; si < (table ? S.size() : 1); si++) {   // a song that moves two dials at once: its own places first, and as many runs as before
        Synth y = S[si]; { auto I = makeInstrument(y.preset); for (auto& q : y.d) for (auto& p : I->params()) if (p.key == q.k) { q.lo = p.min; q.hi = p.max; if (q.lo <= 0) q.log = false; } }
        std::vector<double> base; for (auto& d : y.d) base.push_back(d.place(d.def));
        std::vector<std::vector<double>> used;
        for (int i = 0; i < 64; i++) { auto x = base; x[0] = .2 + .7 * i / 63; x[1] = .5 + .4 * std::sin(i * .2); x.push_back(.8); used.push_back(x); }
        const Copy even = record(y, {60}, 5, 16, false), own = record(y, {60}, 5, 16, false, used);
        double a = 0, b = 0, g[2]; int n = 0;
        for (int i = 5; i < 64; i += 7, n++) { const std::vector<double> x(used[(size_t)i].begin(), used[(size_t)i].end() - 1); const Snd t = real(y, x, 60, .8, 2.5, 4); a += apart(t, play(*open(even, y, x), 60, .8, 2.5, 4), 2.5, 1.5); b += apart(t, play(*open(own, y, x), 60, .8, 2.5, 4), 2.5, 1.5); }
        double wa = 0, wb = 0; { std::mt19937 h(11); std::uniform_real_distribution<double> u(.03, .97); for (int i = 0; i < 8; i++) { auto x = base; for (double& v : x) v = u(h); const Snd t = real(y, x, 60, .8, 2.5, 4); wa += apart(t, play(*open(even, y, x), 60, .8, 2.5, 4), 2.5, 1.5) / 8; wb += apart(t, play(*open(own, y, x), 60, .8, 2.5, 4), 2.5, 1.5) / 8; } }
        int k = 0; for (const Copy* c : {&even, &own}) { std::vector<double> flat; std::vector<int> ask; for (auto& p : c->places) flat.insert(flat.end(), p.begin(), p.end()); for (int i = (int)c->places.size() - 16; i < (int)c->places.size(); i++) ask.push_back(i); g[k++] = pcopy::turnedOff(c->map->data(), 1, flat, (int)y.d.size() + 1, 0, ask); }
        std::printf("%-8s where a song moves two dials: runs spread %.2f dB, its own places first %.2f dB (%zu and %zu runs); elsewhere %.2f and %.2f; told from the map alone %.1f and %.1f\n", y.preset.c_str(), a / n, b / n, even.places.size(), own.places.size(), wa, wb, g[0], g[1]);
        ok(even.places.size() == own.places.size(), y.preset + ": no more runs than before");
        ok(b < a * .9, y.preset + ": closer where the song goes");
        ok(g[0] > 0 && g[0] < 40, y.preset + ": the map tells how far it is off");
    }
    if (table) {   // how long ten held notes take, on a recorded place and beside it
        Synth y = S[0]; auto I = makeInstrument(y.preset); for (auto& q : y.d) for (auto& p : I->params()) if (p.key == q.k) { q.lo = p.min; q.hi = p.max; }
        const Copy c = record(y, {36, 60}, 5, 16, false);
        for (double x : {-1., .37}) {
            std::vector<double> b(c.places[0].begin(), c.places[0].end() - 1); if (x > 0) for (double& v : b) v = x;
            auto Z = open(c, y, b); for (int k = 0; k < 10; k++) Z->noteOn(0, 48 + k * 2, x > 0 ? .6 : .8);
            Vec l(256), r(256); const auto t0 = std::chrono::steady_clock::now(); for (int k = 0; k < 1875; k++) Z->process(l.data(), r.data(), 256);
            std::printf("ten notes, %s: %.1f %% of one core\n", x > 0 ? "dials moved" : "untouched", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() * 10);
        }
    }
    std::printf("%d checks, %d failed\n", all, bad);
    return bad ? 1 : 0;
}
