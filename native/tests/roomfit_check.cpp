// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Room correction (dsp/al_roomfit.h, al_roomsolve.h) in made-up rooms: a shoebox whose walls throw the sound back, two real-life
// speakers in it, a microphone that has its own clock, and noise. The measuring finds what is there, the correction helps at spots
// it has never heard, too, and it keeps its hands off what it can't put right.   build/alroomfitcheck [1 to 7: only that part]
// No real room yet: what only a real one can show is listed in docs/native-ui/room-correction.md.
#include "../dsp/al_biquad.h"
#include "../dsp/al_roomsolve.h"
#include "../engine/mix/np_room.h"
#include <cstdio>
#include <cstring>
#include <random>
using namespace al::room; using al::dsp::Biquad;
static int fails = 0;
static void check(const char* n, bool ok, double v) { fails += !ok; printf("%s %-92s %.4g\n", ok ? "ok  " : "FAIL", n, v); fflush(stdout); }
struct P { double x, y, z; };
struct RoomBox { P size; double keep, dull; };                                 // keep: what a wall gives back; dull: how much less of the highs (one pole, Hz)
struct Speaker { P at; double low = 45, gain = 1, tip = 0; bool cross = true; };   // low: its end; tip: dB of a bump at 1.5 kHz

// a speaker's own sound: closed at the bottom, a crossover at 400 Hz and one at 2.5 kHz (24 dB, the phase turns)
static std::vector<double> voice(const Speaker& s, double rate) {
    std::vector<double> x((size_t)(0.3 * rate), 0.0); x[0] = s.gain; const auto run = [](std::vector<double>& v, Biquad b) { for (double& i : v) i = b.run(i); };
    run(x, Biquad::highpass(s.low, 0.5412, rate)); run(x, Biquad::highpass(s.low, 1.3066, rate));
    if (s.cross) for (double hz : {400.0, 2500.0}) { std::vector<double> a = x, b = x; for (int i = 0; i < 2; i++) run(a, Biquad::lowpass(hz, 0.7071, rate)), run(b, Biquad::highpass(hz, 0.7071, rate)); for (size_t i = 0; i < x.size(); i++) x[i] = a[i] + b[i]; }
    if (s.tip != 0) run(x, Biquad::bell(1500, 1, s.tip, rate));
    return x;
}
static std::vector<double> fold(const std::vector<double>& a, const std::vector<double>& b, size_t len) {
    size_t n = 1; while (n < a.size() + b.size()) n *= 2; al::dsp::RealFft<double> f(n); std::vector<double> x(n, 0.0); std::vector<std::complex<double>> A(f.bins()), B(f.bins());
    std::copy(a.begin(), a.end(), x.begin()); f.forward(x.data(), A.data()); std::fill(x.begin(), x.end(), 0.0); std::copy(b.begin(), b.end(), x.begin()); f.forward(x.data(), B.data());
    for (size_t k = 0; k < A.size(); k++) A[k] *= B[k];
    f.inverse(A.data(), x.data()); x.resize(len, 0.0); return x;
}
// every mirror image of the speaker in the walls, up to 0.7 s
static std::vector<double> answer(const RoomBox& b, const Speaker& s, const P& m, double rate, const P& aim) {
    const size_t len = (size_t)(0.75 * rate); constexpr int G = 12; std::vector<std::vector<double>> by(G, std::vector<double>(len, 0.0));   // by how many walls
    const double reach = 0.7 * 343; const int nx = (int)(reach / b.size.x / 2) + 1, ny = (int)(reach / b.size.y / 2) + 1, nz = (int)(reach / b.size.z / 2) + 1;
    for (int i = -nx; i <= nx; i++) for (int j = -ny; j <= ny; j++) for (int k = -nz; k <= nz; k++) for (int q = 0; q < 8; q++) {
        const double x = (q & 1 ? -s.at.x : s.at.x) + 2 * i * b.size.x - m.x, y = (q & 2 ? -s.at.y : s.at.y) + 2 * j * b.size.y - m.y, z = (q & 4 ? -s.at.z : s.at.z) + 2 * k * b.size.z - m.z, d = std::sqrt(x * x + y * y + z * z);
        if (d > reach) continue;
        const int walls = std::abs(2 * i - (q & 1)) + std::abs(2 * j - !!(q & 2)) + std::abs(2 * k - !!(q & 4)); double g = std::pow(b.keep, walls) / d; if (g < 1e-6) continue;
        if (aim.x != 0 || aim.y != 0 || aim.z != 0) g *= 0.35 + 0.65 * (x * aim.x + y * aim.y + z * aim.z) / d;
        const double t = d / 343 * rate; const long a = (long)t; std::vector<double>& o = by[(size_t)std::min(G - 1, walls)];
        for (long n = a - 7; n <= a + 8; n++) if (n >= 0 && n < (long)len) o[(size_t)n] += g * detail::sinc(t - n) * detail::hump((t - n) / 8.5);
    }
    std::vector<double> sum(len, 0.0);
    for (int w = G; w-- > 0;) {                                                // each wall takes a little of the highs
        for (size_t i = 0; i < len; i++) sum[i] += by[(size_t)w][i];
        if (w > 0) { double z = 0; const double c = 1 - std::exp(-2 * kPi * b.dull / rate); for (double& v : sum) { z += c * (v - z); v = 0.8 * v + 0.2 * z; } }
    }
    return fold(sum, voice(s, rate), len);
}
struct Setup { RoomBox box; std::vector<Speaker> s; P aim{0, 0, 0}; };         // aim: where a microphone that hears one way points; all 0: it hears all round
struct Ears { double noise = 3e-5, gain = 0.5, ppm = 0, wait = 0.031; const Fit* fix = nullptr; double level = 0.1; };   // noise: loudness of the room's own
static void through(std::vector<double>& x, const Fit& f, int c, double rate) {   // what the engine does
    const FitSide& s = f.side[(size_t)c]; for (const Bell& b : s.bells) { Biquad q = Biquad::trueBell(b.hz, b.q, b.db, rate); for (double& v : x) v = q.run(v); }
    const double g = std::pow(10, (s.gain + f.trim) / 20); for (double& v : x) v *= g;
    const std::vector<float> h = phaseFir(s.phase, rate); if (!h.empty()) x = fold(x, std::vector<double>(h.begin(), h.end()), x.size());
    const size_t late = (size_t)std::llround(s.lateMs / 1000 * rate); x.insert(x.begin(), late, 0.0); x.resize(x.size() - late);
}
static std::vector<float> hear(const Setup& r, const P& m, double rate, const Plan& plan, const Ears& e, unsigned seed) {
    std::vector<double> all((size_t)std::llround(plan.length() * rate), 0.0);
    for (int c = 0; c < plan.speakers; c++) { const std::vector<float> p = plan.sound(rate, c, e.level); std::vector<double> x(p.begin(), p.end()); if (e.fix) through(x, *e.fix, c, rate); x = fold(x, answer(r.box, r.s[(size_t)c], m, rate, r.aim), all.size()); for (size_t i = 0; i < all.size(); i++) all[i] += x[i]; }
    std::vector<float> o(all.size()); for (size_t i = 0; i < o.size(); i++) o[i] = (float)(e.gain * all[i]);
    if (e.ppm != 0) o = detail::stretch(o, 1 - e.ppm * 1e-6);
    const size_t late = (size_t)(e.wait * rate); o.insert(o.begin(), late, 0.f); o.resize(all.size());
    std::mt19937 q(seed); std::normal_distribution<double> n(0, e.noise); double a = 0, b = 0; for (float& v : o) { const double w = n(q); a = 0.997 * a + 0.08 * w; b = 0.96 * b + 0.2 * w; v += (float)(4 * a + b + 0.2 * w); }
    return o;
}
// a microphone that evens the loudness out by itself, as phones, headsets and laptops do: up to 18 dB up, in 0.6 s
static std::vector<float> evened(std::vector<float> x, double rate) {
    double e = 0, g = 8; for (float& v : x) { e += (v * v - e) / (0.2 * rate); g += (std::clamp(0.05 / std::max(std::sqrt(e), 1e-6), 0.3, 8.0) - g) / (0.6 * rate); v = (float)std::clamp(v * g, -1.0, 1.0); }
    return x;
}
static double at(const std::vector<double>& v, double hz) { return v[(size_t)std::clamp(std::lround(pointOf(hz)), 0l, (long)kPoints - 1)]; }
static double off(const std::vector<double>& c, const std::vector<double>& t, double a, double b) { const double s = detail::middle([&](size_t k) { return c[k] - t[k]; }, 250, 4000); double q = 0; int n = 0; for (int k = 0; k < kPoints; k++) if (pointHz(k) > a && pointHz(k) < b) { const double e = c[(size_t)k] - t[(size_t)k] - s; q += std::pow(e < 0 ? std::max(-6.0, 0.7 * e) : e, 2); n++; } return std::sqrt(q / n); }
// how much the bass stands out over the target: what is heard as booming
static double boom(const std::vector<double>& c, const std::vector<double>& t) { const double s = detail::middle([&](size_t k) { return c[k] - t[k]; }, 250, 4000); double q = 0; int n = 0; for (int k = 0; k < kPoints; k++) if (pointHz(k) > 40 && pointHz(k) < 300) q += std::pow(std::max(0.0, c[(size_t)k] - t[(size_t)k] - s), 2), n++; return std::sqrt(q / n); }
static double most(const std::vector<double>& c, double a, double b) { double m = -99; for (int k = 0; k < kPoints; k++) if (pointHz(k) >= a && pointHz(k) <= b) m = std::max(m, c[(size_t)k]); return m; }
static void show(const Fit& f) { for (size_t c = 0; c < f.side.size(); c++) { printf("     %s gain %.1f late %.2f ms:", c ? "right" : "left ", f.side[c].gain, f.side[c].lateMs); for (const Bell& b : f.side[c].bells) printf(" %.0f/%.1f/%.1f", b.hz, b.db, b.q); printf("\n"); } printf("     trim %.1f, from %.0f to %.0f Hz, off target %.2f dB, now %.2f, elsewhere %.2f; louder by %.1f\n", f.trim, f.low, f.high, f.was, f.now, f.holds, f.loud); }

int main(int argc, char** argv) {
    const int only = argc > 1 ? std::atoi(argv[1]) : 0; const auto part = [&](int n) { return only == 0 || only == n; };
    const RoomBox bed{{4.1, 3.4, 2.5}, 0.9, 300};                              // a small room with little in it: walls keep 0.9 of the bass, 0.72 of the highs
    const Setup home{bed, {{{0.9, 0.5, 1.15}, 45, 1, 0}, {{2.9, 0.5, 1.15}, 45, 1, 0}}}; const P seat{1.9, 2.1, 1.2};
    const auto spotAt = [&](double x, double y, double z) { return P{seat.x + x, seat.y - y, seat.z + z}; };
    const P spots[7] = {seat, spotAt(-.35, 0, 0), spotAt(.35, 0, 0), spotAt(-.3, .35, .1), spotAt(.3, .35, -.1), spotAt(0, .45, .15), spotAt(-.55, -.15, -.1)};
    Plan plan;
    if (part(1)) for (double rate : {44100.0, 48000.0, 96000.0}) {                 // measuring: against the arithmetic itself
        printf("     %g Hz\n", rate); Ears e; e.ppm = rate == 48000 ? 80 : 0; const std::vector<float> rec = hear(home, seat, rate, plan, e, 1); const Spot s = measure(rec, rate, plan);
        check("the measuring works (dB over the noise)", s.ok() && s.clear > 25, s.clear); check("it finds how far the clocks are apart (ppm)", std::fabs(s.ppm - e.ppm) < 1.5, s.ppm);
        const double want = (std::hypot(1.0, 1.6, .05) - std::hypot(1.0, 1.6, .05)) / .343; check("left and right arrive as far apart as they stand (ms)", std::fabs(s.side[1].arriveMs - s.side[0].arriveMs - want) < 0.02, s.side[1].arriveMs - s.side[0].arriveMs - want);
        Ears quiet; quiet.noise = 0; const Spot t = measure(hear(home, seat, rate, plan, quiet, 1), rate, plan); double d = 0; int n = 0; for (int k = 0; k < kPoints; k++) if (pointHz(k) > 35 && pointHz(k) < 16000) d += std::pow(t.side[0].db[(size_t)k] - s.side[0].db[(size_t)k], 2), n++;
        check("noise and a clock of its own change the curve by less than 0.7 dB", std::sqrt(d / n) < 0.7, std::sqrt(d / n));
        Live l; l.begin(plan, rate); int news = 0; for (size_t i = 0; i < rec.size(); i += (size_t)(rate / 30)) news += l.feed(rec.data(), i);
        double off1 = 0, m1 = 0; n = 0; for (int c = 0; c < 2; c++) for (int k = 0; k < kPoints; k++) if (pointHz(k) > 40 && pointHz(k) < 15000) off1 += std::pow(l.db[c][(size_t)k] - s.side[c].db[(size_t)k], 2), m1 += l.db[c][(size_t)k] - s.side[c].db[(size_t)k], n++;
        check("the curve that grows while it plays is much like the finished one (dB off)", news > 150 && std::sqrt(off1 / n) < 4.2 && std::fabs(m1 / n) < 1.5, std::sqrt(off1 / n)); check("and it knows the room's noise", l.noise.size() == kPoints && at(l.noise, 1000) < -60, l.noise.empty() ? 0 : at(l.noise, 1000));
    }
    if (part(1)) for (double rate : {44100.0, 48000.0}) {                      // noise in place of the sweep, for a microphone that changes its loudness by itself
        Plan rush; rush.noise = true; Ears quiet, e; quiet.noise = 0; e.ppm = 80; const Spot t = measure(hear(home, seat, rate, plan, quiet, 1), rate, plan); double w[4]; Spot s[4];
        for (int i = 0; i < 4; i++) {
            const Plan& p = i & 1 ? rush : plan; std::vector<float> rec = hear(home, seat, rate, p, e, 3); if (i > 1) rec = evened(rec, rate);
            s[i] = measure(rec, rate, p); w[i] = s[i].ok() ? off(s[i].side[0].db, t.side[0].db, 40, 12000) : 99;
            if (i != 3) continue;
            Live l; l.begin(p, rate); for (size_t n = 0; n < rec.size(); n += (size_t)(rate / 25)) l.feed(rec.data(), n);
            check("noise: the curve is there while it plays, and gets calmer (dB off)", l.looks > 15 && off(l.db[1], s[i].side[1].db, 40, 12000) < 3.5, off(l.db[1], s[i].side[1].db, 40, 12000));
        }
        check("noise measures as well as the sweep (dB off)", w[1] < 0.2, w[1]); check("a microphone that evens the loudness out bends the sweep (dB)", w[2] > 2, w[2]); check("but hardly the noise (dB)", w[3] < 0.7, w[3]);
        check("and it is caught by the two ticks (dB)", std::fabs(s[2].sway) > 6 && std::fabs(s[3].sway) > 3 && std::fabs(s[0].sway) < 0.5 && std::fabs(s[1].sway) < 0.5, s[2].sway);
    }
    const double R = 48000; std::vector<Spot> heard; if (part(2) || part(3) || part(4)) for (int i = 0; i < 5; i++) heard.push_back(measure(hear(home, spots[i], R, plan, {}, 10 + (unsigned)i), R, plan));
    if (part(2)) {   // ---- several takes, faults
        Ears loud; loud.noise = 1.5e-2; const Spot a = measure(hear(home, seat, R, plan, loud, 2), R, plan); Spot four = a; for (unsigned i = 3; i < 6; i++) four.add(measure(hear(home, seat, R, plan, loud, i), R, plan));
        const auto wrong = [&](const Spot& s) { double d = 0; int n = 0; for (int c = 0; c < 2; c++) for (int k = 0; k < kPoints; k++) if (pointHz(k) > 40 && pointHz(k) < 10000) d += std::pow(s.side[c].db[(size_t)k] - heard[0].side[c].db[(size_t)k], 2), n++; return std::sqrt(d / n); };
        check("four takes in a noisy room are nearer to the truth than one", a.ok() && four.takes == 4 && wrong(four) < 0.75 * wrong(a), wrong(four) / wrong(a));
        Ears e; e.noise = .02; e.gain = .01; check("too much noise is said", measure(hear(home, seat, R, plan, e, 4), R, plan).fault == Fault::quiet, 0);
        check("no microphone is said", measure(std::vector<float>((size_t)(R * 12)), R, plan).fault == Fault::silent && measure({}, R, plan).fault == Fault::silent, 0);
        Ears c; c.gain = 60; std::vector<float> x = hear(home, seat, R, plan, c, 5); for (float& v : x) v = std::clamp(v, -1.f, 1.f); check("too loud is said", measure(x, R, plan).fault == Fault::clipped, 0);
        Setup one = home; one.s[1].gain = 0; check("a speaker that is off is said", measure(hear(one, seat, R, plan, {}, 6), R, plan).fault == Fault::side, 0);
        for (double ms : {4.0, 60.0, 400.0}) { std::vector<float> g = hear(home, seat, R, plan, {}, 8); const long a = (long)(3.1 * R), n = (long)(ms * R / 1000); g.erase(g.begin() + a, g.begin() + a + n); g.resize(g.size() + (size_t)n); check("a piece of the recording that is lost is said (ms)", measure(g, R, plan).fault == Fault::gap, ms); }
        P aside = seat; aside.x -= .1; const Spot s = measure(hear(home, aside, R, plan, {}, 7), R, plan); check("10 cm to the left is seen as nearer to the left speaker (cm)", s.nearerCm() > 6 && s.nearerCm() < 14, s.nearerCm());
        const Mic m = Mic::read("\"Sens Factor =-1.7dB, SERNO: 1\"\r\n* a note\n20.0\t-3.0\r\n100, 0.5\n1000 0.5 90\n5e3;0,5\n20000\t6.5\n"); check("a microphone's file is read", m.ok() && std::fabs(m.db(20) + 3.5) < .1 && std::fabs(m.db(1000)) < .1 && std::fabs(m.db(20000) - 6) < .1, m.db(20000)); check("and what is no such file is not", !Mic::read("hello\n1 2 3").ok(), 0);
    }
    // ---- a small room, five spots; judged at places that were not measured, by measuring there through the correction
    const P fresh[4] = {spotAt(.12, .2, .05), spotAt(-.18, .1, -.05), spotAt(.2, -.12, .08), spotAt(-.05, -.25, 0)}; const std::vector<Spot> five = heard; Options o; const Fit f = fit(five, o); if (part(3) || part(4)) show(f);
    Ears fixed; fixed.fix = &f;
    if (part(3)) {
    check("nearer to the target than before, at the spots (dB)", f.ok && f.now < 0.92 * f.was, f.now / f.was);
    std::vector<double> meanA(kPoints, 0), meanB(kPoints, 0); double was = 0, now = 0, bassWas = 0, bassNow = 0, peakWas = 0, peakNow = 0, spreadWas = 0, spreadNow = 0;
    for (int i = 0; i < 4; i++) { const Spot a = measure(hear(home, fresh[i], R, plan, {}, 40 + (unsigned)i), R, plan), b = measure(hear(home, fresh[i], R, plan, fixed, 50 + (unsigned)i), R, plan); for (int c = 0; c < 2; c++) for (int k = 0; k < kPoints; k++) meanA[(size_t)k] += std::pow(10, a.side[c].db[(size_t)k] / 10), meanB[(size_t)k] += std::pow(10, b.side[c].db[(size_t)k] / 10); for (int c = 0; c < 2; c++) { was += off(a.side[c].db, f.target, 50, 10000) / 8; now += off(b.side[c].db, f.target, 50, 10000) / 8; bassWas += off(a.side[c].db, f.target, 50, 250) / 8; bassNow += off(b.side[c].db, f.target, 50, 250) / 8; peakWas += boom(a.side[c].db, f.target) / 8; peakNow += boom(b.side[c].db, f.target) / 8; } for (int k = 0; k < kPoints; k++) if (pointHz(k) > 50 && pointHz(k) < 5000) spreadWas += std::fabs(a.side[0].db[(size_t)k] - a.side[1].db[(size_t)k]), spreadNow += std::fabs(b.side[0].db[(size_t)k] - b.side[1].db[(size_t)k]); }
    printf("     at 4 places it never heard: %.2f dB off, was %.2f; the bass %.2f, was %.2f; what booms there %.2f, was %.2f\n", now, was, bassNow, bassWas, peakNow, peakWas);
    for (int k = 0; k < kPoints; k++) meanA[(size_t)k] = 10 * std::log10(meanA[(size_t)k]), meanB[(size_t)k] = 10 * std::log10(meanB[(size_t)k]);
    const double ma = off(meanA, f.target, 40, 10000), mb = off(meanB, f.target, 40, 10000), la = off(meanA, f.target, 40, 250), lb = off(meanB, f.target, 40, 250); printf("     all of them together: %.2f dB off, was %.2f; the bass %.2f, was %.2f\n", mb, ma, lb, la);
    check("what those places have in common is put right (dB off)", mb < 0.85 * ma, mb / ma); check("it helps at each of them", now < 0.92 * was, now / was); check("most of all in the bass", bassNow < 0.9 * bassWas, bassNow / bassWas); check("what booms there is less than two thirds of what it was", peakNow < 0.67 * peakWas, peakNow / peakWas); check("what it promised for other places is what is measured there (dB off the promise)", std::fabs(f.holds - now) < 1.2, now - f.holds);
    check("left and right are no further apart than before", spreadNow < 1.05 * spreadWas, spreadNow / spreadWas);
    double top = -99; for (int c = 0; c < 2; c++) top = std::max(top, most(f.side[c].correction, 20, 20000) + f.side[c].gain + f.trim); check("nothing goes over: the trim takes back every lift", top < 0.01 && f.trim > -9, f.trim);
    check("nothing is lifted below the speaker's end", f.low > 28 && f.low < 55 && std::max(most(f.side[0].correction, 20, f.low * .8), most(f.side[1].correction, 20, f.low * .8)) < 1, f.low); check("no more bells than asked for", f.side[0].bells.size() <= 18 && f.side[1].bells.size() <= 18, (double)f.side[0].bells.size());
    double rb = 0, ra = 0; for (const Ring& r : f.ring) rb = std::max(rb, r.before), ra = std::max(ra, r.after); check("the bass rings no longer than before (ms)", ra < rb * 1.05 && rb > 200, ra - rb); printf("     the longest ring %.0f ms, was %.0f\n", ra, rb);
    { Options q = o; q.first = 1; Fit alone = fit({heard[0]}, q); double a1 = 0; Ears e; e.fix = &alone; for (int i = 0; i < 4; i++) { const Spot b = measure(hear(home, fresh[i], R, plan, e, 60 + (unsigned)i), R, plan); for (int c = 0; c < 2; c++) a1 += off(b.side[c].db, f.target, 50, 10000) / 8; } printf("     from one spot only: %.2f dB off there\n", a1); check("five spots are better than one", now < a1 + 0.05, now - a1); }
    }
    if (part(4)) {
    // ---- a hole at one spot is left alone; a straight speaker in a dead room, too
    { std::vector<Spot> h = five; const double hz[5] = {150, 175, 205, 240, 0}; for (int i = 0; i < 4; i++) for (int c = 0; c < 2; c++) for (int k = 0; k < kPoints; k++) h[(size_t)i].side[c].db[(size_t)k] += bellDb({hz[i], -16, 5}, pointHz(k)); const Fit g = fit(h, o); check("a hole that wanders from spot to spot is not filled (dB more than without)", most(g.side[0].correction, 140, 260) < most(f.side[0].correction, 140, 260) + 1.5, most(g.side[0].correction, 140, 260)); }
    { const Setup dead{{{30, 30, 20}, 0.02, 6000}, {{{13, 10, 10}, 20, 1, 0, false}, {{17, 10, 10}, 20, 1, 0, false}}}; std::vector<Spot> s; for (int i = 0; i < 3; i++) s.push_back(measure(hear(dead, {15 + .3 * i, 13, 10}, R, plan, {2e-6, .5}, 70 + (unsigned)i), R, plan)); Options q; q.bass = 0; q.tilt = 0; const Fit g = fit(s, q); double bent = 0; for (int c = 0; c < 2; c++) for (int k = 0; k < kPoints; k++) if (pointHz(k) > 40) bent = std::max(bent, std::fabs(g.side[c].correction[(size_t)k])); check("what is straight already stays as it is (dB)", g.ok && bent < 1, bent); if (bent >= 1) show(g); }
    }
    if (part(5)) {
    // ---- a crooked pair: the right one further off, 4 dB quieter and with a bump
    { Setup w = home; w.s[1].at.x = 3.3; w.s[1].at.y = 0.3; w.s[1].gain = 0.63; w.s[1].tip = 5; std::vector<Spot> s; for (int i = 0; i < 5; i++) s.push_back(measure(hear(w, spots[i], R, plan, {}, 80 + (unsigned)i), R, plan)); const Fit g = fit(s, o); show(g); Ears e; e.fix = &g; const Spot b = measure(hear(w, seat, R, plan, e, 90), R, plan);
      check("both arrive together at spot 1 (ms)", std::fabs(b.side[0].arriveMs - b.side[1].arriveMs) < 0.05 && g.side[0].lateMs > 0.5, b.side[1].arriveMs - b.side[0].arriveMs); double l = 0; int n = 0; for (int k = 0; k < kPoints; k++) if (pointHz(k) > 300 && pointHz(k) < 4000) l += b.side[0].db[(size_t)k] - b.side[1].db[(size_t)k], n++; check("and equally loud (dB)", std::fabs(l / n) < 0.8, l / n);
      check("the bump is one speaker's own, and there it is cut", at(g.side[1].correction, 1500) - at(g.side[0].correction, 1500) < -1, at(g.side[1].correction, 1500) - at(g.side[0].correction, 1500)); }
    }
    if (part(4)) {
    // ---- the target, the range, the microphone
    { Options q = o; q.more = 3; const Fit g = fit(five, q); double more = 0; int n = 0; for (int k = 0; k < kPoints; k++) if (pointHz(k) > 45 && pointHz(k) < 125) more += g.side[0].correction[(size_t)k] - f.side[0].correction[(size_t)k], n++; check("more bass is more bass (dB)", more / n > 2 && more / n < 3.2, more / n); Options r = o; r.to = 300; const Fit h = fit(five, r); check("only up to 300 Hz: above it nothing", std::max(most(h.side[0].correction, 700, 20000), -most(h.side[0].correction, 700, 20000)) < 0.6, most(h.side[0].correction, 700, 20000));
      Mic m = Mic::read("20 0\n1000 0\n2000 0\n6000 -5\n20000 -5\n"); Options c = o; c.curve = m; c.mic = 1; Options d = o; d.mic = 1; const double a = at(fit(five, c).side[0].correction, 7000) - at(fit(five, d).side[0].correction, 7000); check("a microphone that hears 5 dB less highs: they are not lifted for it", a < -1.5 && a > -6.5, a); }
    // ---- the timing filter: it brings the low ones together, and nothing is heard before the sound
    { Options q = o; q.timing = true; const Fit g = fit(five, q); printf("     timing %.1f ms apart, was %.1f\n", g.timedMs, g.timedWasMs); check("the timing filter brings bass and middle together", !g.side[0].phase.empty() && g.timedMs < 0.5 * g.timedWasMs, g.timedMs / g.timedWasMs);
      const std::vector<float> h = phaseFir(g.side[0].phase, R); double dev = 0; for (double hz = 40; hz < 16000; hz *= 1.1) { std::complex<double> z(0, 0); for (size_t i = 0; i < h.size(); i++) z += (double)h[i] * std::polar(1.0, -2 * kPi * hz * i / R); dev = std::max(dev, std::fabs(20 * std::log10(std::abs(z)))); } check("it leaves the levels alone (dB)", !h.empty() && dev < 1.2, dev);
      Ears e; e.fix = &g; const Spot a = measure(hear(home, fresh[0], R, plan, e, 95), R, plan), b = measure(hear(home, fresh[0], R, plan, fixed, 95), R, plan); double early = 0, pk = 0, eb = 0; for (int i = 0; i < kLowLen; i++) pk = std::max(pk, (double)std::fabs(a.side[0].low[(size_t)i])); for (int i = 0; i < 160; i++) early = std::max(early, (double)std::fabs(a.side[0].low[(size_t)i])), eb = std::max(eb, (double)std::fabs(b.side[0].low[(size_t)i])); check("10 ms before the sound there is next to nothing, at a new place (dB)", 20 * std::log10(early / pk) < -20, 20 * std::log10(early / pk)); (void)eb; }
    }
    if (part(5)) {
    // ---- an audience in a hall
    { const Setup hall{{{16, 24, 7}, 0.83, 4000}, {{{4, 2, 3.5}, 40, 6, 0}, {{12, 2, 3.5}, 40, 6, 0}}}; std::vector<Spot> s; const P w[7] = {{8.2, 12, 1.7}, {6, 10, 1.7}, {10.5, 10.6, 1.7}, {7, 8.5, 1.8}, {9.6, 8.2, 1.6}, {5.3, 13, 1.6}, {11.2, 13.6, 1.8}}; for (int i = 0; i < 7; i++) s.push_back(measure(hear(hall, w[i], R, plan, {}, 100 + (unsigned)i), R, plan)); Options q; q.first = 1; q.align = false; q.detail = 200; q.bass = 6; const Fit g = fit(s, q); show(g); check("a hall is measured", s[0].ok() && s[6].ok(), s[0].clear); check("a hall, seven spots", g.ok && g.now < 0.92 * g.was, g.now / g.was); check("nobody is delayed for an audience", g.side[0].lateMs == 0 && g.side[1].lateMs == 0, 0); }
    // ---- one small box, low behind a screen: its bass ends at 75 Hz, and nobody asks it for more
    { Setup box{bed, {{{2.0, 0.25, 0.85}, 75, 1, 0, false}}}; Plan one; one.speakers = 1; std::vector<Spot> s; for (int i = 0; i < 3; i++) s.push_back(measure(hear(box, spots[i], R, one, {}, 120 + (unsigned)i), R, one)); Options q; q.first = 1; const Fit g = fit(s, q); show(g);
      check("one speaker alone works, in a take half as long", g.ok && g.side.size() == 1 && one.length() < 0.7 * plan.length(), one.length()); check("a small box gets no bass it can't play", g.low > 50 && most(g.side[0].correction, 20, g.low) < 0.8 && most(g.side[0].correction, 20, 20000) < 3.6, most(g.side[0].correction, 20, 20000)); check("and what lies below its end is kept from it (Hz)", g.guard > 35 && g.guard < g.low, g.guard);
      const Fit h = fit({s[0]}, q); check("one spot is enough to correct", h.ok && h.now < h.was, h.now / h.was); Options phone = q; phone.use(micKind("phone")); const Fit t = fit(s, phone); check("through a phone nothing is done below 100 Hz and above 8 kHz", t.ok && std::max(most(t.side[0].correction, 20, 60), most(t.side[0].correction, 12000, 20000)) < 0.6 && t.guard == 0, t.guard); }
    }
    if (part(6)) {
    // ---- four speakers round the seat, each measured by itself
    { Setup ring{bed, {{{0.9, 0.5, 1.15}, 45}, {{2.9, 0.5, 1.15}, 45}, {{0.6, 3.0, 1.3}, 60, 0.7}, {{3.4, 2.9, 1.3}, 60, 0.7}}}; Plan p; p.speakers = 4; p.seconds = 3; std::vector<Spot> s; for (int i = 0; i < 3; i++) s.push_back(measure(hear(ring, spots[i], R, p, {}, 130 + (unsigned)i), R, p)); const Fit g = fit(s); Ears e; e.fix = &g; const Spot b = measure(hear(ring, seat, R, p, e, 140), R, p); double a = 1e9, z = -1e9; for (const Side& x : b.side) a = std::min(a, x.arriveMs), z = std::max(z, x.arriveMs);
      check("four speakers: all arrive together (ms)", g.ok && b.ok() && z - a < 0.06, z - a); check("and each has its own correction", g.side.size() == 4 && g.now < g.was, g.now / g.was); }
    // ---- a microphone that hears one way: at the speakers and away from them add up to one that hears all round
    { const auto aimed = [&](double x, double y, double z, unsigned seed) { Setup t = home; t.aim = {x, y, z}; return measure(hear(t, seat, R, plan, {}, seed), R, plan); }; const Spot round = measure(hear(home, seat, R, plan, {}, 150), R, plan), at = aimed(0, -1, 0, 151), away = aimed(0, 1, 0, 152), up = aimed(0, 0, 1, 153), j = joined(at, away, up);
      const auto wrong = [&](const Spot& s, double a, double b) { double q = 0; int n = 0; for (int c = 0; c < 2; c++) { const double m = detail::middle([&](size_t k) { return s.side[c].db[k] - round.side[c].db[k]; }, 250, 2000); for (int k = 0; k < kPoints; k++) if (pointHz(k) > a && pointHz(k) < b) q += std::pow(s.side[c].db[(size_t)k] - round.side[c].db[(size_t)k] - m, 2), n++; } return std::sqrt(q / n); };
      printf("     40 to 350 Hz: %.2f dB off one that hears all round, with one take %.2f\n", wrong(j, 40, 350), wrong(at, 40, 350)); check("two aims together hear the bass from all round", wrong(j, 40, 350) < 0.5 * wrong(at, 40, 350), wrong(j, 40, 350)); check("a joined spot can be used like any other", j.ok() && j.takes == 3 && fit({j}).ok, j.takes); }
    }
    // ---- the engine's end of it (engine/mix/np_room.h)
    if (part(7)) {
        using al::np::RoomEq; using al::np::RoomSet; const int N = 96000; const auto run = [&](RoomEq& q, std::vector<float>& l, std::vector<float>& r, int from, int to, double ceil) { for (int i = from; i < to; i += 300) { float* x[2] = {l.data() + i, r.data() + i}; q.process(x, 2, std::min(300, to - i), R, ceil); } };
        const auto tone = [&](double hz, double a) { std::vector<float> v((size_t)N); for (int i = 0; i < N; i++) v[(size_t)i] = (float)(a * std::sin(2 * kPi * hz * i / R)); return v; };
        { RoomEq q; std::vector<float> l = tone(100, 1.2), r = l; const std::vector<float> was = l; run(q, l, r, 0, N, 1); check("no correction: not one sample changes", l == was && r == was && !q.on(), 0); }
        { RoomEq q; RoomSet s; s.side.resize(1); q.set(s, R); std::vector<float> l = tone(100, 0.99), r = l; const std::vector<float> was = l; run(q, l, r, 0, N, 1); const size_t D = (size_t)q.leadFrames(); double d = 0; for (size_t i = 4800; i < (size_t)N; i++) d = std::max(d, (double)std::fabs(l[i] - was[i - D])); check("full-scale music under the ceiling goes through as it is", d == 0 && D < 100, d); }
        { RoomEq q; RoomSet s; s.side.resize(1); s.side[0].bells.push_back({100, 6, 0.7}); q.set(s, R); std::vector<float> l = tone(100, 0.95), r = tone(300, 0.1); run(q, l, r, 0, N, 1); double top = 0; std::complex<double> a(0, 0), b(0, 0); for (int i = N / 2; i < N; i++) { top = std::max(top, (double)std::fabs(l[(size_t)i])); a += (double)l[(size_t)i] * std::polar(1.0, -2 * kPi * 100 * i / R); b += (double)l[(size_t)i] * std::polar(1.0, -2 * kPi * 300 * i / R); }
          check("6 dB too much is held under the ceiling", top <= 1 && top > 0.9, top); check("without bending the wave (third harmonic, dB)", 20 * std::log10(std::abs(b) / std::abs(a)) < -45, 20 * std::log10(std::abs(b) / std::abs(a))); }
        { RoomEq q; RoomSet s; s.side.resize(2); s.side[0].phase = std::vector<double>((size_t)kPhasePoints, 0.0); s.side[1].lateMs = 2; q.set(s, R); std::vector<float> l((size_t)N, 0.f), r = l; l[30000] = r[30000] = 0.5f; for (size_t i = 0; i < 20000; i += 100) l[i] = r[i] = 1e-4f; run(q, l, r, 0, N, 1); size_t a = 25000, b = 25000; for (size_t i = 25000; i < 60000; i++) { if (std::fabs(l[i]) > std::fabs(l[a])) a = i; if (std::fabs(r[i]) > std::fabs(r[b])) b = i; }
          check("the timing filter comes as late as it says", (double)a - 30000 == q.leadFrames(), (double)a - 30000 - q.leadFrames()); check("and a speaker without one waits for it, plus its own 2 ms", b - a == 96, (double)b - (double)a); }
        { RoomEq q; std::vector<float> l = tone(200, 0.5), r = l; RoomSet s; for (int k = 0; k < 40; k++) { s.side.assign(k % 3 ? 2 : 0, {}); if (k % 3) s.side[0].bells = {{200, k % 2 ? 6.0 : -9.0, 1}, {80, 3, 1}}; q.set(s, R); run(q, l, r, k * 2400, (k + 1) * 2400, 1); } double step = 0, top = 0; for (size_t i = 1; i < l.size(); i++) step = std::max(step, (double)std::fabs(l[i] - l[i - 1])), top = std::max(top, (double)std::fabs(l[i])); check("changed forty times while it plays: no click", step < 2.4 * 2 * kPi * 200 / R * 0.5 && top <= 1, step); }
        {   // crossfeed for headphones
            RoomSet s; s.cross = 0.334; const auto level = [&](const std::vector<float>& v) { double p = 0; for (int i = N / 2; i < N; i++) p += v[(size_t)i] * v[(size_t)i]; return 10 * std::log10(p / (N / 2) + 1e-20); };
            { RoomEq q; q.set(s, R); std::vector<float> l = tone(100, 0.5), r = l; const std::vector<float> was = l; run(q, l, r, 0, N, 1); const size_t D = (size_t)q.leadFrames(); double d = 0; for (size_t i = 4800; i < (size_t)N; i++) d = std::max({d, (double)std::fabs(l[i] - was[i - D]), (double)std::fabs(r[i] - was[i - D])}); check("crossfeed: the middle is not touched", q.on() && d == 0, d); }
            double apart[2]; for (int k = 0; k < 2; k++) { RoomEq q; q.set(s, R); std::vector<float> l = tone(k ? 8000 : 60, 0.5), r((size_t)N, 0.f); run(q, l, r, 0, N, 1); apart[k] = level(l) - level(r); }
            check("crossfeed: bass of one side is 6 dB quieter in the other ear", std::fabs(apart[0] - 6) < 0.3, apart[0]); check("crossfeed: and its high notes far more", apart[1] > 25, apart[1]);
            { RoomEq q; q.set(s, 44100); q.prepare(R); std::vector<float> l = tone(60, 0.5), r((size_t)N, 0.f); run(q, l, r, 0, N, 1); check("crossfeed: made again for another rate", std::fabs(level(l) - level(r) - 6) < 0.3, level(r)); }
            { RoomEq q; std::vector<float> l = tone(200, 0.5), r = tone(200, -0.5); for (int k = 0; k < 40; k++) { s.cross = k % 2 ? 0.4 : 0; q.set(s, R); run(q, l, r, k * 2400, (k + 1) * 2400, 1); } double step = 0; for (size_t i = 1; i < l.size(); i++) step = std::max(step, (double)std::fabs(l[i] - l[i - 1])); check("crossfeed on and off while it plays: no click", step < 2.4 * kPi * 200 / R * 0.5 * 1.5, step); }
        }
        { RoomEq q; RoomSet s; s.side.resize(1); s.side[0].bells.push_back({1000, -12, 1}); q.set(s, 44100); std::vector<float> l = tone(1000, 0.5), r = l; const std::vector<float> was = l; run(q, l, r, 0, 48000, 1); const bool same = std::equal(l.begin(), l.begin() + 48000, was.begin()); q.prepare(R); run(q, l, r, 48000, N, 1); double top = 0; for (int i = N - 9600; i < N; i++) top = std::max(top, (double)std::fabs(l[(size_t)i])); check("another rate: nothing until it is made for that one, then the same", same && std::fabs(20 * std::log10(top / 0.5) + 12) < 0.1, top); }
    }
    check("nothing usable gives nothing", !fit({Spot{}}).ok && !fit({}).ok, 0);
    printf("%d failed\n", fails); return fails > 0;
}
