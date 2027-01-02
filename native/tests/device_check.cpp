// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The effects as the app builds them (deviceRegistry), one check per fault that was repaired: build/aldevicecheck
#include "../engine/core/device.h"
#include "../engine/core/graph.h"
#include "../engine/core/json_value.h"
#include "../engine/core/dev_dynamics.h"
#include "../engine/core/dev_md.h"
#include "../engine/core/limiter_char.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>

namespace al { void registerCoreDevices(); }
using namespace al;

static const double SR = 48000;
static int fails = 0, total = 0;
static void check(const std::string& name, bool ok, double v) { total++; if (!ok) fails++; printf("%s %-78s %.6g\n", ok ? "ok  " : "FAIL", name.c_str(), v); }
static JValue jv(const std::string& s) { JValue v; std::string e; if (!parseJson(s, v, e)) { fprintf(stderr, "bad json %s\n", s.c_str()); exit(2); } return v; }

struct Sound { std::vector<float> l, r; };
static Sound make(double sec, const std::function<double(double)>& f) {   // the same on both sides, f of the time in seconds
    Sound s; s.l.resize((size_t)(sec * SR)); for (size_t i = 0; i < s.l.size(); i++) s.l[i] = (float)f(i / SR); s.r = s.l; return s;
}
// `next`: other settings from frame `at` on
static Sound run(const char* type, const std::string& p, const Sound& in, const std::string& next = "", size_t at = 0, bool mono = false) {
    RenderContext c; c.sampleRate = SR; c.quantum = 128; c.bpm = 120;
    auto proc = deviceRegistry().at(type)(c); proc->init(jv(p)); proc->ready(); proc->monoIn = mono;
    WorkletShell sh(std::move(proc), c, Chain::jumps(type)); Sound o; o.l.resize(in.l.size()); o.r.resize(in.l.size());
    for (size_t i = 0; i + 128 <= in.l.size(); i += 128) {
        if (!next.empty() && i == at / 128 * 128) sh.set(jv(next));
        c.currentFrame = (double)i; sh.process(&in.l[i], &in.r[i], &o.l[i], &o.r[i], 128);
    }
    return o;
}
static double top(const std::vector<float>& x, double a, double b) { double m = 0; for (size_t i = (size_t)(a * SR); i < (size_t)(b * SR) && i < x.size(); i++) m = std::max(m, (double)std::fabs(x[i])); return m; }
static double dB(double v) { return 20 * std::log10(std::max(v, 1e-9)); }
// the loudest frame between two times, counted from `from`
static double where(const std::vector<float>& x, double a, double b, double from) {
    size_t k = (size_t)(a * SR); for (size_t i = k; i < (size_t)(b * SR) && i < x.size(); i++) if (std::fabs(x[i]) > std::fabs(x[k])) k = i;
    return (double)k - from * SR;
}
// how much a sound jumps: the strongest second difference of the output, against the strongest one of an undisturbed stretch
static double kink(const std::vector<float>& x, double a, double b) { double m = 0; for (size_t i = (size_t)(a * SR) + 2; i < (size_t)(b * SR); i++) m = std::max(m, (double)std::fabs(x[i] - 2 * x[i - 1] + x[i - 2])); return m; }

// two dials left their devices (Dial Lab, 31 Dec 2026) because another one did the same: presets carry their share over there
static void joinedDials() {
    const Sound in = make(3, [](double t) { const double w = std::fmod(t, .5); return .4 * std::exp(-w * 14) * std::sin(2 * M_PI * 220 * w); });
    auto apart = [&](const char* type, const std::string& a, const std::string& b) {
        const Sound x = run(type, a, in), y = run(type, b, in); double d = 0, m = 0;
        for (size_t i = 0; i < x.l.size(); i++) { d = std::max(d, (double)std::fabs(x.l[i] - y.l[i])); m = std::max(m, (double)std::fabs(x.l[i])); }
        return m < 1e-3 ? 1. : d / m;   // a silent device proves nothing
    };
    for (const char* w : {"Tape", "Tube", "Clip", "Pump", "Press", "Burn", "Bits"}) {
        const std::string rest = std::string(",\"blend\":100,\"rep\":60,\"wtype\":\"") + w + "\"}";
        const double d = apart("etape", "{\"warm\":60,\"lheat\":80" + rest, "{\"warm\":96,\"lheat\":50" + rest);
        check(std::string("Echo Tape: Loop heat 80 at Warmth 60 is Warmth 96, ") + w, d < 1e-4, d);
    }
    const double d = apart("rmat", "{\"mode\":\"Effect\",\"exc\":\"Audio\",\"knote\":\"C3\",\"size\":2,\"tune\":0}", "{\"mode\":\"Effect\",\"exc\":\"Audio\",\"knote\":\"C3\",\"size\":1,\"tune\":12}");
    check("Resonant Matter: Size 2 is Pitch 12", d < 1e-4, d);
}

static void timeless() {
    Sound hit = make(4, [](double t) { return t == 0 || std::fabs(t - 1.5) < 1e-9 ? .5 : 0; });
    const std::string base = "\"sync\":\"1/8\",\"feedback\":60,\"mix\":100,\"lowcut\":20,\"highcut\":20000,\"drive\":0,\"wow\":0,\"tape\":0,\"diff\":0,\"duck\":0";
    for (const char* q : {"", "clean", "eco"}) {
        const Sound o = run("tdelay", "{" + base + ",\"width\":0,\"ping\":false,\"_sq\":\"" + q + "\"}", hit); double worst = 0;
        for (int k = 1; k <= 5; k++) for (double t0 : {0., 1.5}) if (t0 > 0 || k <= 4) worst = std::max(worst, std::fabs(where(o.l, t0 + .25 * k - .02, t0 + .25 * k + .05, t0 + .25 * k)));
        check(std::string("Timeless Delay: every repeat on its beat, from the song's start (frames), quality '") + q + "'", worst <= 3, worst);
    }
    const Sound o = run("tdelay", "{" + base + ",\"width\":100,\"ping\":true}", hit);
    double right = -200, wrong = -200;
    for (int k = 1; k <= 4; k++) {
        const double a = 1.5 + .25 * k - .01, b = a + .05; const double l = top(o.l, a, b), r = top(o.r, a, b);
        if (k == 2) right = dB(r); wrong = std::max(wrong, dB(k & 1 ? r / l : l / r));
    }
    check("Timeless Delay: Ping-pong's second repeat is on the right (dB)", right > -30, right);
    check("Timeless Delay: Ping-pong's repeats change sides (dB on the other side)", wrong < -60, wrong);
}
static void sidechain() {
    const Sound flat = make(4, [](double) { return .25; });
    const Sound o = run("side", "{\"depth\":80,\"shape\":45,\"sync\":\"1/4\",\"punch\":0,\"sustain\":0}", flat);
    double d = 0; for (size_t i = 200; i < (size_t)(.5 * SR); i++) d = std::max(d, (double)std::fabs(o.l[i] - o.l[i + (size_t)(.5 * SR)]));
    check("Sidechain: the first beat pumps like the second", d < 1e-4, d);
    check("Sidechain: never louder than the sound that comes in", top(o.l, 0, 4) <= .25001, top(o.l, 0, 4) / .25);
    double step = 0; for (size_t i = (size_t)(.4 * SR); i < (size_t)(.6 * SR); i++) step = std::max(step, (double)std::fabs(o.l[i] - o.l[i - 1]) / .25);
    check("Sidechain: goes down smoothly (the largest step in one frame)", step < .08, step);
}
static std::string band(const char* t, double f, double g, const std::string& more = "") {
    return std::string("{\"on\":1,\"t\":\"") + t + "\",\"f\":" + std::to_string(f) + ",\"g\":" + std::to_string(g) + ",\"q\":0.7,\"sl\":24" + more + "}";
}
static void proEq() {
    const Sound tone = make(2, [](double t) { return .25 * std::sin(6.283185307179586 * 110 * t); });
    const std::string hp = band("highpass", 90, 0), bell = band("peaking", 300, -3), shelf = band("highshelf", 9000, 4);
    auto eq = [](const std::string& a) { return "{\"bands\":[" + a + "]}"; };
    const std::string from = eq(hp + "," + bell + "," + shelf);
    const struct { const char* n; std::string to; } T[] = {{"a high pass off", eq(band("highpass", 90, 0, ",\"on\":0") + "," + bell + "," + shelf)}, {"another slope", eq(band("highpass", 90, 0, ",\"sl\":48") + "," + bell + "," + shelf)},
        {"a band alone", eq(hp + "," + band("peaking", 300, -3, ",\"solo\":1") + "," + shelf)}, {"a band on the side only", eq(hp + "," + band("peaking", 300, -3, ",\"pl\":\"s\"") + "," + shelf)}};
    for (auto& t : T) {
        const Sound o = run("eq", from, tone, t.to, (size_t)SR); const double v = kink(o.l, .99, 1.05) / kink(tone.l, .5, .9);
        check(std::string("Pro EQ: no click, ") + t.n + " (times the tone's own bend)", v < 3, v);
    }
    const Sound o = run("eq", eq(band("highshelf", 7000, 3, ",\"pl\":\"s\"")), tone, "", 0, true);
    check("Pro EQ: a mono sound stays in the middle with a band on the sides (right to left)", std::fabs(top(o.r, .5, 1) / top(o.l, .5, 1) - 1) < 1e-3, top(o.r, .5, 1) / top(o.l, .5, 1));
}
// a mode, a type or a switch changed while the sound plays: the highs above 7 kHz of a low tone show a click
static double hiss(const std::vector<float>& x, double a, double b) {
    double z[3][2] = {}, m = 0; const double w = std::tan(3.141592653589793 * 7000 / SR);
    for (size_t i = (size_t)((a - .02) * SR); i < (size_t)(b * SR) && i < x.size(); i++) {
        double v = x[i];
        for (int k = 0; k < 3; k++) {
            const double q = 2 * std::cos(3.141592653589793 * (2 * k + 1) / 12), n = 1 / (1 + q * w + w * w), y = n * v + z[k][0];
            z[k][0] = -2 * n * v - 2 * (w * w - 1) * n * y + z[k][1]; z[k][1] = n * v - (1 - q * w + w * w) * n * y; v = y;
        }
        if (i > (size_t)(a * SR)) m = std::max(m, std::fabs(v));
    }
    return m;
}
static void choices() {
    const Sound tone = make(1.5, [](double t) { return .3 * std::sin(6.283185307179586 * 110 * t); });
    const struct { const char *type, *from, *to; } T[] = {{"filter2", "\"model\":\"svf24\",\"freq\":800", "\"model\":\"comb\""}, {"afilt", "\"type\":\"lp24\",\"freq\":900", "\"type\":\"hp12\""},
        {"limit", "\"style\":\"punchy\"", "\"style\":\"aggressive\""}, {"chorus", "\"mode\":\"chorus\"", "\"mode\":\"flanger\""}, {"clip", "\"os\":2", "\"ph\":\"lin\""},
        {"util", "\"bmf\":0", "\"bmf\":200"}, {"imager", "\"solo\":\"\"", "\"solo\":\"side\""}, {"fshift", "\"mode\":\"shift\",\"shift\":30", "\"mode\":\"both\""}};
    for (auto& t : T) {
        const std::string a = std::string("{") + t.from + "}", b = std::string("{") + t.to + "}", c = std::string("{") + t.from + "," + t.to + "}";
        const double v = dB(hiss(run(t.type, a, tone, b, (size_t)SR).l, .99, 1.08)), still = dB(std::max(hiss(run(t.type, a, tone).l, .9, 1), hiss(run(t.type, c, tone).l, 1, 1.1)));
        check(std::string("No click when a choice changes: ") + t.type + " (dB, highs)", v < std::max(-46., still + 6), v);
    }
}
// Swing and Lean of the simple echoes: 1/8 at 120 is 250 ms, Swing 60 % moves every second echo by 50 ms, Lean 40 % all by 50 ms
static void groove() {
    const Sound hit = make(4, [](double t) { return std::fabs(t - 1) < 1e-9 ? .5 : 0; }), tone = make(3, [](double t) { const double in = std::min(1., t / .2); return .3 * in * in * (3 - 2 * in) * std::sin(6.283185307179586 * 110 * t); });   // it fades in: a hard start would tick in every echo
    for (const char* d : {"delay", "tdelay"}) for (int ping : {0, 1}) {
        const std::string base = std::string("{\"sync\":\"1/8\",\"feedback\":70,\"mix\":100,\"lowcut\":20,\"highcut\":20000,\"drive\":0,\"wow\":0,\"width\":0,\"ping\":") + (ping ? "true" : "false");
        const std::string name = std::string(d) + (ping ? ", Ping-pong" : ""); const Sound plain = run(d, base + "}", hit);
        for (int swing : {0, 60, -60}) for (int lean : {0, 40, -40}) {
            if (!swing && !lean) continue;
            const Sound o = run(d, base + ",\"swing\":" + std::to_string(swing) + ",\"lean\":" + std::to_string(lean) + "}", hit); double late = 0, loud = 0;
            for (int k = 1; k <= 8; k++) {
                const bool even = k % 2 == 0; const double t0 = 1 + .25 * k, t = t0 + (even ? swing / 60. * .05 : 0) + lean / 40. * .05;
                const auto &x = ping && even ? o.r : o.l, &y = ping && even ? plain.r : plain.l;
                late = std::max(late, std::fabs(where(x, t - .02, t + .02, t) - where(y, t0 - .02, t0 + .02, t0))); loud = std::max(loud, std::fabs(dB(top(x, t - .02, t + .02) / top(y, t0 - .02, t0 + .02))));
            }
            check(name + ": Swing " + std::to_string(swing) + ", Lean " + std::to_string(lean) + ": eight echoes in place (frames)", late < .5, late);
            check(name + ": ... as loud as without (dB)", loud < .1, loud);
        }
        const std::string b0 = base.substr(0, base.find("\"highcut\":20000")) + "\"highcut\":6000" + base.substr(base.find("\"highcut\":20000") + 15);
        for (const char* s : {",\"swing\":70", ",\"lean\":-60", ",\"swing\":-50,\"lean\":80"}) {
            const double still = std::max(hiss(run(d, b0 + "}", tone).l, .8, 2.6), hiss(run(d, b0 + s + "}", tone).l, .8, 2.6));   // Drive bends the tone, so its own highs count
            const double on = hiss(run(d, b0 + "}", tone, std::string("{") + (s + 1) + "}", (size_t)SR).l, .99, 1.6), off = hiss(run(d, b0 + s + "}", tone, "{\"swing\":0,\"lean\":0}", (size_t)SR).l, .99, 1.6);
            check(name + ": no click, " + (s + 1) + " on and off (dB, highs)", dB(std::max(on, off)) < std::max(-60., dB(still) + 6), dB(std::max(on, off)));
        }
    }
}
// how strong one frequency is between two times (dB, 0 = a sine that fills the scale)
static double tone(const std::vector<float>& x, double f, double a, double b) {
    double c = 0, s = 0, w = 0;
    for (size_t i = (size_t)(a * SR); i < (size_t)(b * SR); i++) { const double t = (i / SR - a) / (b - a), h = .5 - .5 * std::cos(6.283185307179586 * t), p = 6.283185307179586 * f * i / SR; c += h * x[i] * std::cos(p); s += h * x[i] * std::sin(p); w += h; }
    return dB(2 * std::hypot(c, s) / w);
}
static Sound sine(double f, double level, bool against = false) {
    Sound s = make(2, [&](double t) { return level * std::sin(6.283185307179586 * f * t); }); if (against) for (float& v : s.r) v = -v; return s;
}
static void modulation() {
    for (double f : {50., 300., 9000.}) {
        const Sound o = run("fshift", "{\"shift\":20,\"mode\":\"shift\",\"mix\":100}", sine(f, .5)); const double up = tone(o.l, f + 20, 1, 2), down = tone(o.l, f - 20, 1, 2);
        check("Frequency Shifter: " + std::to_string((int)f) + " Hz up by 20, whole (dB lost)", std::fabs(up - dB(.5)) < .1, up - dB(.5));
        check("Frequency Shifter: " + std::to_string((int)f) + " Hz up by 20, nothing down there (dB)", down - up < -50, down - up);
    }
    // the second beat once more in the third one's place, an octave up
    const Sound two = make(2, [](double t) { return .5 * std::sin(6.283185307179586 * (t < .5 ? 300 : t < 1 ? 700 : 2000) * t); });
    const Sound o = run("tstop", "{\"fx\":\"double\",\"rate\":\"1/4\",\"slen\":\"1/16\",\"steps\":[0,0,1,0]}", two);
    check("Tape Stop: Double plays the last step at double speed (dB)", tone(o.l, 1400, 1.05, 1.2) > -9, tone(o.l, 1400, 1.05, 1.2));
    double d = 0; for (size_t i = (size_t)(1.51 * SR); i < (size_t)(1.9 * SR); i++) d = std::max(d, (double)std::fabs(o.l[i] - two.l[i]));
    check("Tape Stop: the song itself outside its steps", d == 0, d);
    const Sound hits = make(2, [](double t) { return std::fmod(t, .25) < 1e-9 ? .5 : 0; }), v = run("vocoder", "{\"mix\":0}", hits);
    check("Vocoder: the dry sound is as late as it says (frames)", std::fabs(where(v.l, .5, .7, .5) - std::lround(.00445 * SR)) < 1, where(v.l, .5, .7, .5));
}
// after a sound has ended nothing goes on by itself
static void silence() {
    Sound burst = make(16, [](double t) { return t < 1 ? .5 * std::sin(6.283185307179586 * 90 * t) * (.6 + .4 * std::sin(40 * t)) : 0; });
    const struct { const char *name, *type, *p; double at; } T[] = {
        {"Clouds with much feedback", "clouds", "{\"pos\":300,\"size\":300,\"dens\":60,\"scat\":20,\"smooth\":80,\"fb\":90,\"mix\":100}", 14},
        {"Synapse, drums with bright hats", "snps", "{\"m\":\"drums\",\"mix\":100,\"noise\":6,\"s1\":1.5}", 4},
        {"Filament's reed", "fila", "{\"body\":\"Tube (reed)\",\"mode\":\"Effect\",\"exc\":\"Audio\",\"mix\":100,\"sd\":1,\"kv\":1}", 4}};
    for (auto& t : T) { const double v = dB(top(run(t.type, t.p, burst).l, t.at, 16)); check(std::string("Silent again after the sound: ") + t.name + " (dB)", v < -80, v); }
    // what Mix leaves of the sound stays left and right
    Sound left = sine(300, .3); std::fill(left.r.begin(), left.r.end(), 0.f);
    const double r = dB(top(run("snps", "{\"m\":\"none\",\"mix\":50}", left).r, 1, 2));
    check("Synapse: the dry side of Mix stays on its side (dB on the other)", r < -80, r);
}
static void detectors() {
    const std::string g = "{\"thr\":-30,\"mode\":\"gate\",\"floor\":-80}", e = "{\"thr\":-40,\"mode\":\"wide\"}";
    const double a = top(run("gate", g, sine(200, .3)).l, 1, 2), b = top(run("gate", g, sine(200, .3, true)).l, 1, 2);
    check("Gate: opens for a sound whose sides cancel out", std::fabs(b / a - 1) < .01 && a > .2, b / a);
    const double c = top(run("deess", e, sine(6500, .3)).l, 1, 2), f = top(run("deess", e, sine(6500, .3, true)).l, 1, 2);
    check("De-Esser: hears an s whose sides cancel out", std::fabs(f / c - 1) < .01 && c < .2, f / c);
    const Sound low = sine(2000, .1); const std::string p = ",\"type\":\"lp24\",\"freq\":100,\"reso\":0,\"mix\":50,\"out\":0}";
    const double x = top(run("afilt", "{\"drive\":0" + p, low).l, 1, 2), y = top(run("afilt", "{\"drive\":60" + p, low).l, 1, 2);
    check("Auto Filter: Drive leaves the dry side of Mix alone (dB)", std::fabs(dB(y / x)) < .5, dB(y / x));
}
// the Master Limiter (`mlim`): ours with every switch, and each algorithm by others. The Limiter and the Clipper stay what they were
static void limiter() {
    const double P = 6.283185307179586;
    Sound beat = make(4, [&](double t) { const double k = std::fmod(t, .5), h = std::fmod(t + .25, .5); return .8 * std::sin(P * 52 * k) * std::exp(-k * 9) + .25 * std::sin(P * 110 * t) + .2 * std::sin(P * 7300 * h) * std::exp(-h * 40); });
    auto apart = [](const Sound& a, const Sound& b) { double d = 0; for (size_t i = 0; i < a.l.size(); i++) d = std::max(d, (double)std::max(std::fabs(a.l[i] - b.l[i]), std::fabs(a.r[i] - b.r[i]))); return d; };
    {   // `limit` and `clip` are the devices from before, and a `mode` (a song saved by the trial of 27 Dec) changes nothing in them
        RenderContext c; c.sampleRate = SR; auto li = deviceRegistry().at("limit")(c); auto cl = deviceRegistry().at("clip")(c);
        check("Limiter: `limit` is the Limiter from before", dynamic_cast<dyn::Lim*>(li.get()) != nullptr, 0); check("Limiter: `clip` is the Clipper from before", dynamic_cast<md::Clip*>(cl.get()) != nullptr, 0);
        const std::string si = "\"gain\":6,\"ceil\":-1,\"rel\":120,\"look\":3,\"style\":\"transparent\",\"tp\":true", ci = "\"gain\":6,\"ceil\":-1,\"knee\":25,\"mix\":100,\"out\":0,\"os\":\"4x\",\"ph\":\"lin\",\"tp\":true";
        double d = apart(run("limit", "{" + si + "}", beat), run("limit", "{\"mode\":\"master\",\"alg\":\"zita\"," + si + "}", beat)); check("Limiter: `limit` hears no mode and no algorithm, to the bit", d == 0, d);
        d = apart(run("clip", "{" + ci + "}", beat), run("clip", "{\"mode\":\"master\",\"alg\":\"zita\"," + ci + "}", beat)); check("Limiter: `clip` hears no mode and no algorithm, to the bit", d == 0, d);
    }
    // one run at any rate: the sound, how late it says it is, what it reports
    struct Out { std::vector<float> l, r; int late = 0, nums = 0; };
    auto at = [](double sr, const std::string& p, const std::function<double(double)>& f, double sec) {
        RenderContext c; c.sampleRate = sr; c.quantum = 128; c.bpm = 120; auto proc = deviceRegistry().at("mlim")(c); proc->init(jv(p)); proc->ready(); Processor* q = proc.get();
        Out o; o.late = q->lookAhead(); WorkletShell sh(std::move(proc), c, Chain::jumps("mlim")); const size_t n = (size_t)(sec * sr) / 128 * 128; std::vector<float> in(n); o.l.resize(n); o.r.resize(n);
        for (size_t i = 0; i < n; i++) in[i] = (float)f(i / sr);
        for (size_t i = 0; i < n; i += 128) { c.currentFrame = (double)i; sh.process(&in[i], &in[i], &o.l[i], &o.r[i], 128); }
        float d[Processor::DR_MAX]; uint32_t sq; o.nums = q->drRead(d, sq); return o;
    };
    auto most = [](const Out& o, size_t from = 0) { double m = 0; for (size_t i = from; i < o.l.size(); i++) m = std::max(m, (double)std::max(std::fabs(o.l[i]), std::fabs(o.r[i]))); return m; };
    // the highest point between the samples too (8 points, a windowed sinc of 64 samples)
    auto real = [](const Out& o, size_t from, size_t to) {
        double m = 0;
        for (const std::vector<float>* x : {&o.l, &o.r}) for (size_t i = from + 32; i + 33 < to; i++) for (int p = 0; p < 8; p++) {
            double v = 0; for (int k = -31; k <= 32; k++) { const double t = k - p / 8., w = .5 + .5 * std::cos(3.141592653589793 * t / 32.5); v += (*x)[i + (size_t)(k + 32) - 32] * (std::fabs(t) < 1e-9 ? 1 : std::sin(3.141592653589793 * t) / (3.141592653589793 * t)) * w; }
            m = std::max(m, std::fabs(v));
        }
        return m;
    };
    const char* const kinds[] = {"", ",\"live\":true", ",\"lvl\":false", ",\"tips\":false", ",\"pks\":false", ",\"lvl\":false,\"tips\":false,\"pks\":false", ",\"sty\":0", ",\"sty\":2", ",\"tp\":false", ",\"sub\":true",
        ",\"alg\":\"own\"", ",\"alg\":\"zita\"", ",\"alg\":\"adclip\"", ",\"alg\":\"calf\"", ",\"alg\":\"zita\",\"tp\":false", ",\"alg\":\"adclip\",\"tp\":false",
        // the characters: as they are meant, live, every dial at its ends, without true peak
        ",\"alg\":\"velvet\"", ",\"alg\":\"glass\"", ",\"alg\":\"ember\"", ",\"alg\":\"flint\"", ",\"alg\":\"velvet\",\"live\":true", ",\"alg\":\"flint\",\"live\":true",
        ",\"alg\":\"velvet\",\"smo\":100,\"snp\":100,\"wrm\":100,\"bdy\":100", ",\"alg\":\"flint\",\"smo\":100,\"snp\":100,\"wrm\":100,\"bdy\":100", ",\"alg\":\"ember\",\"smo\":0,\"snp\":0,\"wrm\":0,\"bdy\":0",
        ",\"alg\":\"glass\",\"tp\":false", ",\"alg\":\"ember\",\"sub\":true", ",\"alg\":\"velvet\",\"rls\":100"};
    for (const char* kind : kinds) for (double sr : {44100., 48000., 96000.}) {
        const std::string name = std::string("Master Limiter {") + (kind + (*kind ? 1 : 0)) + "} at " + std::to_string((int)sr) + ": ", p = std::string("{\"ceil\":-1") + kind;
        const bool tp = !std::strstr(kind, "\"tp\":false"), sub = std::strstr(kind, "sub") != nullptr;
        // pushed hard: a beat, then a tone at a quarter of the rate whose real height is 1.41 times its samples
        const Out o = at(sr, p + ",\"gain\":12}", [&](double t) { const double k = std::fmod(t, .5), h = std::fmod(t + .25, .5); return t < 2 ? .8 * std::sin(P * 52 * k) * std::exp(-k * 9) + .25 * std::sin(P * 110 * t) + .2 * std::sin(P * 7300 * h) * std::exp(-h * 40) : .9 * std::sin(P * sr / 4 * t + .785398163397448); }, 3);
        check(name + "no sample over the ceiling (dB)", dB(most(o)) <= -1 + 1e-6, dB(most(o)));
        if (tp) { const double v = dB(real(o, (size_t)(1.9 * sr), (size_t)(2.3 * sr))); check(name + "the true peak stays within 0.1 dB of it (dB)", v < -.9, v); }
        // a wild input: far too loud, a step, a gap
        const Out w = at(sr, p + ",\"gain\":24}", [&](double t) { return t < .2 ? 300 * std::sin(P * 31 * t) : t < .4 ? 0 : t < .6 ? 50. : -2 * std::sin(P * 9000 * t); }, 1); bool fine = true; for (size_t i = 0; i < w.l.size(); i++) fine = fine && std::isfinite(w.l[i]) && std::isfinite(w.r[i]);
        check(name + "a wild input leaves numbers, under the ceiling (dB)", fine && dB(most(w)) <= -1 + 1e-6, dB(most(w)));
        const Out z = at(sr, p + ",\"gain\":12}", [](double) { return 0.; }, .5); check(name + "silence stays silence", most(z) == 0, most(z));
        const size_t hitAt = (size_t)(.25 * sr); const Out h = at(sr, p + "}", [&](double t) { return (size_t)std::lround(t * sr) == hitAt ? .5 : 0; }, .5);
        size_t k = 0; for (size_t i = 0; i < h.l.size(); i++) if (std::fabs(h.l[i]) > std::fabs(h.l[k])) k = i;
        if (!sub) check(name + "as late as it says (frames)", (long)k - (long)hitAt == h.late, (double)k - (double)hitAt - h.late);
        check(name + "at most 10 ms late (2 ms live)", h.late <= sr * (std::strstr(kind, "live") ? .0021 : .0101), h.late * 1000 / sr);
        check(name + "reports in, out, gain, four stages, body and snap", h.nums == 10, h.nums);
    }
    const std::string ma = "{\"ceil\":-1";
    for (const char* live : {"false", "true"}) {
        RenderContext c; c.sampleRate = SR; auto proc = deviceRegistry().at("mlim")(c); proc->init(jv(ma + ",\"live\":" + live + "}")); proc->ready(); const int late = proc->lookAhead();
        double v = 0; const Sound soft = run("mlim", ma + ",\"live\":" + live + "}", sine(300, .5)); const Sound in = sine(300, .5);
        for (size_t i = (size_t)(.5 * SR); i < (size_t)(1.5 * SR); i++) v = std::max(v, (double)std::fabs(soft.l[i + (size_t)late] - in.l[i])); check(std::string("Master Limiter") + (live[0] == 't' ? ", live" : "") + ": under the ceiling nothing changes (dB)", dB(v) < -120, dB(v));
    }
    // what bass becomes: how much of the third overtone a pushed 50 Hz tone gets
    const Sound low = run("mlim", ma + ",\"gain\":8,\"sty\":0}", sine(50, .9)); const double dirt = tone(low.l, 150, 1, 1.9) - tone(low.l, 50, 1, 1.9); check("Master Limiter: a pushed bass tone stays clean (dB)", dirt < -90, dirt);
    // a steady tone stays one: what stands beside a pushed 997 Hz tone (the gain trembling with the waves), Clean
    const Sound mid = run("mlim", ma + ",\"gain\":6,\"sty\":0}", sine(997, .9)); const double beside = std::max(tone(mid.l, 853, 1, 1.9), tone(mid.l, 1141, 1, 1.9)) - tone(mid.l, 997, 1, 1.9); check("Master Limiter: a pushed steady tone stays a steady tone, Clean (dB beside it)", beside < -95, beside);
    // a high tone on a low wave: the low wave is not heard in the high tone (7 kHz on 60 Hz, what stands 120 Hz beside it), Clean
    const Sound two = run("mlim", ma + ",\"gain\":6,\"sty\":0}", make(2, [&](double t) { return .8 * std::sin(P * 60 * t) + .2 * std::sin(P * 7000 * t); })); const double rough = std::max(tone(two.l, 6880, 1, 1.9), tone(two.l, 7120, 1, 1.9)) - tone(two.l, 7000, 1, 1.9); check("Master Limiter: bass is not heard in a high tone, Clean (dB beside it)", rough < -55, rough);
    {   // how the big one is listened to: Dry is what came in, just as late, Match is as loud as that, and 0 is the limiter again
        const Sound in = make(6, [&](double t) { return .25 * std::sin(P * 440 * t) * (1 + .5 * std::sin(P * 2 * t)); }); RenderContext c; c.sampleRate = SR; auto proc = deviceRegistry().at("mlim")(c); const std::string m = "{\"gain\":9"; proc->init(jv(m + "}")); proc->ready(); const size_t late = (size_t)proc->lookAhead();
        auto rms = [&](const std::vector<float>& x, double a, double b) { double e = 0; for (size_t i = (size_t)(a * SR); i < (size_t)(b * SR); i++) e += (double)x[i] * x[i]; return 10 * std::log10(e / ((b - a) * SR) + 1e-30); };
        const Sound dry = run("mlim", m + ",\"ear\":2}", in), eq = run("mlim", m + ",\"ear\":1}", in), off = run("mlim", m + "}", in), back = run("mlim", m + ",\"ear\":1}", in, "{\"ear\":0}", (size_t)(3 * SR)); double v = 0;
        for (size_t i = (size_t)SR; i < (size_t)(5 * SR); i++) v = std::max(v, (double)std::fabs(dry.l[i + late] - in.l[i])); check("Limiter, Dry: exactly what came in (dB)", dB(v) < -120, dB(v));
        check("Limiter, Match: as loud as what came in (dB)", std::fabs(rms(eq.l, 4, 5.5) - rms(in.l, 4, 5.5)) < .5, rms(eq.l, 4, 5.5) - rms(in.l, 4, 5.5)); check("Limiter: it is louder without Match (dB)", rms(off.l, 4, 5.5) - rms(in.l, 4, 5.5) > 5, rms(off.l, 4, 5.5) - rms(in.l, 4, 5.5));
        v = 0; for (size_t i = (size_t)(5 * SR); i < (size_t)(5.9 * SR); i++) v = std::max(v, (double)std::fabs(back.l[i] - off.l[i])); check("Limiter: after Match it is the same sound again (dB)", dB(v) < -90, dB(v));
        for (const char* to : {"{\"ear\":2}", "{\"ear\":1}"}) { const double k = dB(hiss(run("mlim", "{\"gain\":6}", sine(110, .3), to, (size_t)SR).l, .99, 1.1)); check(std::string("Limiter: no click on ") + to + " (dB, highs)", k < -46, k); }
    }
    {   // the Simple Limiter: the ceiling (between the samples too), nothing under it, clean on bass, light, no click
        const std::string sl = "{\"ceil\":-1"; RenderContext c; c.sampleRate = SR; auto proc = deviceRegistry().at("slim")(c); proc->init(jv(sl + "}")); proc->ready(); const int late = proc->lookAhead();
        check("Simple Limiter: 2 ms late (frames)", late > 0 && late <= 96, late);
        const Sound soft = run("slim", sl + "}", sine(300, .5)), was = sine(300, .5); double v = 0;
        for (size_t i = (size_t)(.5 * SR); i < (size_t)(1.5 * SR); i++) v = std::max(v, (double)std::fabs(soft.l[i + (size_t)late] - was.l[i])); check("Simple Limiter: under the ceiling nothing changes (dB)", dB(v) < -120, dB(v));
        const Sound bass = run("slim", sl + ",\"gain\":8}", sine(50, .9)); const double dirt = tone(bass.l, 150, 1, 1.9) - tone(bass.l, 50, 1, 1.9); check("Simple Limiter: a pushed bass tone stays clean (dB)", dirt < -90, dirt);
        double top = 0; uint32_t z = 5; const Sound noise = run("slim", sl + ",\"gain\":12}", make(2, [&](double t) { z = z * 1664525u + 1013904223u; return .5 * std::sin(P * 11025.3 * t) + .4 * ((double)z / 2147483648. - 1); }));
        for (float q : noise.l) top = std::max(top, (double)std::fabs(q)); check("Simple Limiter: never above its ceiling (dB)", dB(top) <= -.99999, dB(top));
        for (const char* to : {"{\"gain\":4}", "{\"ceil\":-6}", "{\"rls\":100}", "{\"tp\":false}"}) { const double k = dB(hiss(run("slim", sl + ",\"gain\":2}", sine(110, .3), to, (size_t)SR).l, .99, 1.1)); check(std::string("Simple Limiter: no click on ") + to + " (dB, highs)", k < -46, k); }
    }
    // a switch while it plays: no click
    const Sound still = sine(110, .3); const std::string from = ma + ",\"gain\":2}";
    for (const char* to : {"{\"live\":true}", "{\"sub\":true}", "{\"sty\":2,\"gain\":4}", "{\"ease\":-6}", "{\"tp\":false}", "{\"lvl\":false}", "{\"tips\":false}", "{\"pks\":false}", "{\"lvl\":false,\"tips\":false,\"pks\":false}",
                           "{\"alg\":\"zita\"}", "{\"alg\":\"adclip\"}", "{\"alg\":\"calf\"}", "{\"alg\":\"velvet\"}", "{\"alg\":\"glass\"}", "{\"alg\":\"ember\"}", "{\"alg\":\"flint\"}"}) {
        const double v = dB(hiss(run("mlim", from, still, to, (size_t)SR).l, .99, 1.1)); check(std::string("Master Limiter: no click on ") + to + " (dB, highs)", v < -46, v);
    }
    for (const char* a : {"zita", "adclip", "calf", "velvet", "glass", "ember", "flint"}) {
        const double v = dB(hiss(run("mlim", ma + ",\"gain\":2,\"alg\":\"" + a + "\"}", still, "{\"alg\":\"own\"}", (size_t)SR).l, .99, 1.1)); check(std::string("Master Limiter: no click from ") + a + " back to ours (dB, highs)", v < -46, v);
    }
    // the characters (limiter_char.h): from one to another, a dial thrown from end to end, live on and off
    const std::string vel = ma + ",\"gain\":2,\"alg\":\"velvet\"";
    for (const char* to : {"{\"alg\":\"flint\"}", "{\"alg\":\"ember\"}", "{\"alg\":\"glass\"}", "{\"smo\":100}", "{\"smo\":0}", "{\"snp\":100}", "{\"snp\":0}", "{\"wrm\":100}", "{\"wrm\":0}", "{\"bdy\":100}", "{\"bdy\":0}",
                           "{\"smo\":100,\"snp\":100,\"wrm\":100,\"bdy\":100}", "{\"live\":true}", "{\"sub\":true}", "{\"tp\":false}", "{\"ease\":-6}"}) {
        const double v = dB(hiss(run("mlim", vel + "}", still, to, (size_t)SR).l, .99, 1.1)); check(std::string("Master Limiter, velvet: no click on ") + to + " (dB, highs)", v < -46, v);
    }
    {   // sections with different characters: both run, equally late, and a border does not click
        const std::string two = ma + ",\"gain\":2,\"both\":true,\"chr\":";
        for (const char* to : {"{\"chr\":1}", "{\"chr\":4}"}) { const double v = dB(hiss(run("mlim", two + "0}", still, to, (size_t)SR).l, .99, 1.1)); check(std::string("Master Limiter, sections: no click from ours to ") + to + " (dB, highs)", v < -46, v); }
        const double back = dB(hiss(run("mlim", two + "1}", still, "{\"chr\":0}", (size_t)SR).l, .99, 1.1)); check("Master Limiter, sections: no click back to ours (dB, highs)", back < -46, back);
        const Sound ours = run("mlim", ma + ",\"gain\":6}", still), same = run("mlim", ma + ",\"gain\":6,\"both\":true,\"chr\":0}", still), vel = run("mlim", ma + ",\"gain\":6,\"alg\":\"velvet\"}", still), num = run("mlim", ma + ",\"gain\":6,\"both\":true,\"chr\":1}", still), one = run("mlim", ma + ",\"gain\":6,\"chr\":1}", still);
        double a = 0, b = 0, c = 0; RenderContext cx; cx.sampleRate = SR; auto lateOf = [&](const char* q) { auto x = deviceRegistry().at("mlim")(cx); x->init(jv(q)); x->ready(); return (size_t)x->lookAhead(); };
        const size_t both = lateOf("{\"both\":true,\"chr\":0}"), dA = both - lateOf("{}"), dB_ = both - lateOf("{\"alg\":\"velvet\"}");   // the shorter way waits for the longer one
        for (size_t i = both; i < std::min(ours.l.size(), vel.l.size()); i++) { a = std::max(a, (double)std::fabs(ours.l[i - dA] - same.l[i])); b = std::max(b, (double)std::fabs(vel.l[i - dB_] - num.l[i])); c = std::max(c, (double)std::fabs(vel.l[i] - one.l[i])); }
        check("Master Limiter, sections: ours is ours, a character is that character", a < 1e-6 && b < 1e-6 && c == 0, std::max(a, std::max(b, c)));
    }
    {   // body and snap add up to the sound itself: with every amount at nothing, what leaves is what came, only later (to -180 dB)
        for (bool quick : {false, true}) for (double sr : {44100., 48000., 96000.}) {
            mlim::Char q(sr, quick); mlim::Tone t; const int n = (int)(sr * .5); std::vector<float> a((size_t)n), b((size_t)n), ya((size_t)n), yb((size_t)n), ce((size_t)n, .9f); uint32_t z = 7;
            for (int i = 0; i < n; i++) { z = z * 1664525u + 1013904223u; const double k = std::fmod(i / sr, .125); a[(size_t)i] = (float)(.5 * std::sin(P * 52 * i / sr) + .3 * std::sin(P * 3100 * k) * std::exp(-k * 300) + ((z >> 8) / 16777216. - .5) * .1); b[(size_t)i] = (float)(.4 * std::sin(P * 440 * i / sr) + .5 * (k < 2 / sr)); }
            const float* x[2] = {a.data(), b.data()}; float* y[2] = {ya.data(), yb.data()}; q.run(t, x, ce.data(), y, n);
            double d = 0; for (int i = q.delay; i < n; i++) d = std::max(d, (double)std::max(std::fabs(ya[(size_t)i] - a[(size_t)(i - q.delay)]), std::fabs(yb[(size_t)i] - b[(size_t)(i - q.delay)])));
            check(std::string("Characters") + (quick ? ", live" : "") + " at " + std::to_string((int)sr) + ": body and snap add up to the sound (the largest difference)", d < 1e-9 && q.share > .9, d);
        }
    }
    {   // what is a snap: a click on a tone is one, a soft one as well; a steady tone, a chord that beats, a bass and a hiss are none
        auto share = [&](const std::function<double(double)>& f) {
            mlim::Char q(SR, false); mlim::Tone t; const int n = (int)SR; std::vector<float> a((size_t)n), ya((size_t)n), yb((size_t)n), ce((size_t)n, .9f);
            for (int i = 0; i < n; i++) a[(size_t)i] = (float)f(i / SR);
            const float* x[2] = {a.data(), a.data()}; float* y[2] = {ya.data(), yb.data()}; q.run(t, x, ce.data(), y, n / 2); q.share = 0; const float* x2[2] = {a.data() + n / 2, a.data() + n / 2}; q.run(t, x2, ce.data(), y, n - n / 2); return (double)q.share;   // the second half: the start of a sound is new, too
        };
        auto click = [&](double t, double lv) { const double k = std::fmod(t, .25); return lv * std::sin(P * 6000 * k) * std::exp(-k * 1500); };
        uint32_t z = 3; double v = share([&](double t) { return .3 * std::sin(P * 220 * t) + click(t, .3); }); check("Characters: a click on a tone is a snap (share)", v > .9, v);
        v = share([&](double t) { return .003 * std::sin(P * 220 * t) + click(t, .003); }); check("Characters: a soft click, 40 dB lower, is a snap as well (share)", v > .9, v);
        v = share([&](double t) { return .5 * std::sin(P * 997 * t); }); check("Characters: a steady tone is no snap (share)", v < .01, v);
        v = share([&](double t) { return (std::sin(P * 220 * t) + std::sin(P * 277 * t) + std::sin(P * 330 * t)) / 2.6; }); check("Characters: a chord that beats is no snap (share)", v < .01, v);
        v = share([&](double t) { double s = 0; for (int h = 1; h < 40; h++) s += std::sin(P * 55 * h * t) / h; return .3 * s; }); check("Characters: a buzzing bass is no snap (share)", v < .01, v);
        v = share([&](double) { z = z * 1664525u + 1013904223u; return ((z >> 8) / 16777216. - .5) * .4; }); check("Characters: a hiss is no snap (share)", v < .05, v);
    }
    {   // what each is for, on clicks over a tone under the ceiling: flint lets the clicks through louder than ember, glass adds no overtone, ember does
        const Sound ticks = make(2, [&](double t) { const double k = std::fmod(t, .25); return .25 * std::sin(P * 110 * t) + .2 * std::sin(P * 6000 * k) * std::exp(-k * 1500); });
        auto tick = [&](const char* a) { return dB(hiss(run("mlim", ma + ",\"gain\":0,\"alg\":\"" + a + "\"}", ticks).l, 1, 1.9)); };
        const double fl = tick("flint"), em = tick("ember"); check("Characters: flint lets clicks through louder than ember (dB)", fl - em > 2, fl - em);
        const Sound low = sine(110, .4); auto over = [&](const char* a, const char* more) { const Sound o = run("mlim", ma + ",\"gain\":0,\"alg\":\"" + a + "\"" + more + "}", low); return std::max(tone(o.l, 220, 1, 1.9), tone(o.l, 330, 1, 1.9)) - tone(o.l, 110, 1, 1.9); };
        double v = over("glass", ""); check("Characters: glass adds no overtone to a tone under the ceiling (dB)", v < -90, v);
        v = over("ember", ""); check("Characters: ember adds low overtones (dB)", v > -50 && v < -25, v);
        v = over("ember", ",\"wrm\":0"); check("Characters: ember with Warmth at 0 adds none (dB)", v < -90, v);
        // the overtones are the body's: with Warmth full, a click train alone gets none below it
        const Sound hi = make(2, [&](double t) { const double k = std::fmod(t, .25); return .3 * std::sin(P * 700 * k) * std::exp(-k * 800); });
        const Sound o = run("mlim", ma + ",\"gain\":0,\"alg\":\"ember\",\"wrm\":100,\"smo\":0,\"bdy\":0,\"snp\":50}", hi), o0 = run("mlim", ma + ",\"gain\":0,\"alg\":\"ember\",\"wrm\":0,\"smo\":0,\"bdy\":0,\"snp\":50}", hi);
        double d = 0, m = 0; for (size_t i = (size_t)SR; i < (size_t)(1.01 * SR) + 600; i++) { d = std::max(d, (double)std::fabs(o.l[i] - o0.l[i])); m = std::max(m, (double)std::fabs(o0.l[i])); }
        check("Characters: Warmth leaves the first milliseconds of a hit alone (dB under it)", dB(d / m) < -40, dB(d / m));
    }
}
static void levels() {
    // a tone at a quarter of the rate whose samples all stand at 0.707 of its real height
    const Sound hot = make(1, [](double t) { return 1.4 * std::sin(6.283185307179586 * 12000 * t + .785398163397448); });
    for (const char* st : {"transparent", "punchy", "aggressive", "tp4"}) {
        const double v = dB(top(run("limit", std::string("{\"gain\":6,\"ceil\":-1,\"tp\":true,\"style\":\"") + st + "\"}", hot).l, .2, 1) * std::sqrt(2.0));
        check(std::string("Limiter: the true peak stays under a Ceiling of -1 dB, style ") + st + " (dB)", v < -.9, v);
    }
    int held[2] = {0, 0};
    for (int k = 0; k < 2; k++) {   // a rising line, 0.1 s of it: how many steps Downsample leaves
        RenderContext c; c.sampleRate = SR * (k + 1); c.quantum = 128; c.bpm = 120;
        auto proc = deviceRegistry().at("crush")(c); proc->init(jv("{\"bits\":24,\"rate\":8,\"mix\":100}")); proc->ready();
        float x[128], l[128], r[128], was = -1; const int n = (int)(.1 * c.sampleRate);
        for (int i = 0; i + 128 <= n; i += 128) { for (int j = 0; j < 128; j++) x[j] = (float)(i + j) / n * .5f; proc->process(x, x, l, r, 128); for (float v : l) { if (v != was) held[k]++; was = v; } }
    }
    check("Bitcrusher: Downsample leaves as many steps a second at 96 kHz as at 48", std::abs(held[0] - held[1]) < 12 && held[0] > 500, held[1] - held[0]);
}

// a dial or a type that jumps in the middle of a sound (measured on 1.868): what rings on gets no louder and there is no step
static void jumps() {
    const Sound low = make(2, [](double t) { return .04 * std::sin(6.283185307179586 * 220 * t) * std::min(1.0, t / .05); });
    for (const char* b : {"75", "100"}) {
        const std::string p = "{\"mode\":\"Effect\",\"exc\":\"Audio\",\"mix\":100,\"bright\":"; const size_t at = (size_t)(SR / 128) * 128;
        const Sound a = run("rmat", p + "50}", low), o = run("rmat", p + "50}", low, std::string("{\"bright\":") + b + "}", at);
        const double v = dB(top(o.l, 1, 1.2) / top(a.l, .8, 1)); check(std::string("Resonant Matter: Brightness from 50 to ") + b + ", no burst (dB)", v < .5, v);
    }
    const Sound s = sine(220, .3); const std::string t = "{\"time\":0.05,\"feedback\":60,\"mix\":100,\"wow\":0,\"drive\":20,\"highcut\":";
    const Sound o = run("tdelay", t + "4500}", s, "{\"highcut\":18000}", 48000), a = run("tdelay", t + "4500}", s), b = run("tdelay", t + "18000}", s);
    const double k = dB(kink(o.l, .99, 1.1) / std::max(kink(a.l, .99, 1.1), kink(b.l, .99, 1.1))); check("Timeless Delay: High cut opened at once, no step (dB)", k < 12, k);   // 45 when it clicks
    const Sound n = make(3, [](double t) { return .3 * std::sin(6.283185307179586 * 220 * t); }); const std::string e = "{\"mach\":\"Loop\",\"time\":300,\"warm\":60,\"blend\":100,\"wtype\":";
    const Sound x = run("etape", e + "\"Tape\"}", n, "{\"wtype\":\"Press\"}", 96000), y = run("etape", e + "\"Tape\"}", n), z = run("etape", e + "\"Press\"}", n);
    const double q = dB(top(x.l, 2, 2.3) / std::max(top(y.l, 2, 2.3), top(z.l, 2, 2.3))); check("Echo Tape: the type to Press, the echoes on the tape get no louder (dB)", q < 1.5, q);
}

// The Echo that knows the song (dev_echo.h): four beats a second would be 240; at 120 a beat is half a second
static void echo() {
    const std::string base = "{\"beat\":1,\"mach\":\"Clean\",\"str\":0,\"lowc\":20,\"highc\":20000,\"dark\":0,\"rep\":50,\"lev\":0,\"room\":0,\"swing\":0,\"lean\":0,\"side\":\"Middle\",\"width\":0";
    Sound hit = make(6, [](double t) { const double x = std::fmod(t, 1.); return t < 3 && x < .02 ? .4 * std::sin(6.283185307179586 * 800 * x) * std::sin(3.141592653589793 * x / .02) : 0; });   // at 0, 1 and 2 s: beats 0, 2 and 4
    auto at = [&](const Sound& o, double t) { return dB(top(o.l, t - .005, t + .03)); };
    const Sound a = run("ech", base + ",\"feed\":\"all\",\"minds\":0}", hit);
    const double e1 = at(a, .5), e2 = at(a, 3.) , e3 = at(a, 3.5);
    check("Echo: the first echo is as loud as the sound at Level 0 (dB)", std::fabs(e1 - dB(.4)) < 1.5, e1 - dB(.4)); check("Echo: Repeats 50 % halves every echo (dB)", std::fabs(e2 - e3 - 6) < 1, e2 - e3);
    // only the second hit is a throw: the way in is open from beat 2 to beat 4
    const Sound b = run("ech", base + ",\"feed\":\"own\",\"minds\":0,\"ev\":[-1000000,0,2,1,4,0]}", hit);
    check("Echo: a note that is no throw leaves no echo (dB)", at(b, .5) < -80, at(b, .5)); check("Echo: a throw echoes (dB)", std::fabs(at(b, 1.5) - e1) < 1, at(b, 1.5) - e1);
    check("Echo: after the throw the way in is closed (dB)", at(b, 2.5) < at(b, 1.5) - 12, at(b, 2.5) - at(b, 1.5));
    const Sound h = run("ech", base + ",\"feed\":\"own\",\"minds\":0,\"hold\":1,\"ev\":[-1000000,0]}", hit); check("Echo: Throw held opens it (dB)", std::fabs(at(h, .5) - e1) < 1, at(h, .5) - e1);
    // the chord changes at beat 2.5 (1.25 s): the hit at 1 s does not fit the next chord, its echo at 1.5 s steps back; one that fits rings on
    const Sound f = run("ech", base + ",\"feed\":\"all\",\"minds\":1,\"ev\":[-1000000,1,1.5,3,2.5,5]}", hit), g = run("ech", base + ",\"feed\":\"all\",\"minds\":1,\"ev\":[-1000000,1,2.5,5]}", hit), z = run("ech", base + ",\"feed\":\"all\",\"minds\":0,\"ev\":[-1000000,1,2.5,5]}", hit);
    const double first = dB(top(z.l, 1.495, 1.53)), back = dB(top(f.l, 1.495, 1.53)), on = dB(top(g.l, 1.495, 1.53));
    check("Echo: a note that is not in the next chord steps back (dB)", back - first < -8 && back - first > -16, back - first); check("Echo: a note that is in it rings on (dB)", std::fabs(on - first) < .5, on - first);
    // Make room: a steady tone holds its echoes down by 20 dB, after it they come up
    const Sound tone = make(4, [](double t) { return t < 2 ? .3 * std::sin(6.283185307179586 * 300 * t) : 0; }); double most[2];
    for (int k = 0; k < 2; k++) { const Sound o = run("ech", base + ",\"feed\":\"all\",\"minds\":0,\"room\":" + (k ? "100}" : "0}"), tone); std::vector<float> w(o.l.size()); for (size_t i = 0; i < w.size(); i++) w[i] = o.l[i] - tone.l[i]; most[k] = dB(top(w, 1.2, 1.9)); if (k) { const double up = dB(top(w, 2.6, 2.95)); check("Echo: with Make room the echoes come up in the gap (dB over before)", up - most[1] > 8, up - most[1]); } }
    check("Echo: Make room 100 % holds the echoes down by 20 dB", std::fabs(most[1] - most[0] + 20) < 1.5, most[1] - most[0]);
    // no click: a throw in the middle of a tone, a chord change in the middle of an echo
    const Sound t2 = make(3, [](double t) { return .3 * std::sin(6.283185307179586 * 110 * t); }); const Sound c1 = run("ech", base + ",\"feed\":\"own\",\"minds\":1,\"ev\":[-1000000,0,1,3,2.6,5,3.3,8]}", t2);
    const double v = dB(hiss(c1.l, .4, 2.9)); check("Echo: no click when throws open, close and chords change (dB, highs)", v < -46, v);
}

// the Rack's split (rack_split.h): the parts are the sound again, each chain hears its own, and what nobody hears still passes
static double rms(const std::vector<float>& x, double a, double b) { double m = 0; size_t n = 0; for (size_t i = (size_t)(a * SR); i < (size_t)(b * SR) && i < x.size(); i++, n++) m += (double)x[i] * x[i]; return std::sqrt(m / std::max<size_t>(n, 1)); }
static Sound rackRun(const std::string& p, const Sound& in, const std::string& next = "", size_t at = 0) {   // as a track runs it
    RenderContext c; c.sampleRate = SR; c.quantum = 128; c.bpm = 120; Chain ch(c); std::string err; ch.add("ftrack", jv(p), err); Sound o = in;
    for (size_t i = 0; i + 128 <= o.l.size(); i += 128) {
        if (!next.empty() && i == at / 128 * 128) ch.slot(0).dev->set(jv(next));
        c.currentFrame = (double)i; ch.process(&o.l[i], &o.r[i], 128);
    }
    return o;
}
static void rackSplit() {
    uint32_t seed = 7; auto noise = [&seed](double) { seed = seed * 1664525u + 1013904223u; return .25 * ((double)seed / 4294967296. * 2 - 1); };
    Sound in = make(1.5, noise); { Sound o = make(1.5, noise); in.r = o.l; }
    auto rack = [](const std::string& split, const std::string& chains, const std::string& more = "") { return "{\"split\":\"" + split + "\",\"ch\":[" + chains + "]" + more + "}"; };
    const std::string A = "{\"id\":\"a\",\"g\":0,\"fx\":[]}", B = "{\"id\":\"b\",\"g\":0,\"fx\":[]}", C = "{\"id\":\"c\",\"g\":0,\"fx\":[]}";
    const std::string mA = "{\"id\":\"a\",\"g\":0,\"m\":true,\"fx\":[]}", mB = "{\"id\":\"b\",\"g\":0,\"m\":true,\"fx\":[]}";
    auto apart = [&](const Sound& o, size_t late, double from) { double m = 0; for (size_t i = (size_t)(from * SR); i < o.l.size() - 256; i++) m = std::max({m, (double)std::fabs(o.l[i] - in.l[i - late]), (double)std::fabs(o.r[i] - in.r[i - late])}); return m; };
    for (const char* how : {"ms", "lr", "hits"}) {
        const size_t late = std::string(how) == "hits" ? 96 : 0;
        const double two = apart(rackRun(rack(how, A + "," + B), in), late, .01), one = apart(rackRun(rack(how, A), in), late, .01);
        check(std::string("Rack split ") + how + ": two empty chains are the sound again", two < 1e-6, two);
        check(std::string("Rack split ") + how + ": a part without a chain passes untouched", one < 1e-6, one);
    }
    // crossovers: as loud as before at every frequency, whatever has a chain
    double off = 0;
    for (double f : {40., 120., 200., 330., 900., 2500., 4000., 12000.}) {
        const Sound s = make(1, [f](double t) { return .3 * std::sin(2 * M_PI * f * t); });
        for (const char* how : {"two", "three"}) for (const std::string& ch : {A, A + "," + B, how[1] == 'h' ? A + "," + B + "," + C : B}) off = std::max(off, std::fabs(dB(rms(rackRun(rack(how, ch), s).l, .5, .9) / rms(s.l, .5, .9))));
    }
    check("Rack split by pitch: every frequency as loud as before (dB off)", off < .1, off);
    const Sound low = make(1, [](double t) { return .3 * std::sin(2 * M_PI * 50 * t); }), high = make(1, [](double t) { return .3 * std::sin(2 * M_PI * 3000 * t); });
    const double lowLeft = dB(top(rackRun(rack("two", mA + "," + B), low).l, .5, .9) / .3), highLeft = dB(rms(rackRun(rack("two", mA + "," + B), high).l, .5, .9) / rms(high.l, .5, .9));
    check("Rack split lows and highs: the lows' chain muted takes the lows away (dB)", lowLeft < -40, lowLeft);
    check("Rack split lows and highs: and leaves the highs (dB)", std::fabs(highLeft) < .1, highLeft);
    const double swapped = dB(top(rackRun(rack("two", "{\"id\":\"a\",\"g\":0,\"to\":\"2\",\"m\":true,\"fx\":[]}"), high).l, .5, .9) / .3);
    check("Rack split: a chain hears the part it names (dB)", swapped < -40, swapped);
    // middle and sides
    Sound wide = make(1, [](double t) { return .3 * std::sin(2 * M_PI * 400 * t); }); for (float& v : wide.r) v = -v;
    const double noSides = top(rackRun(rack("ms", A + "," + mB), wide).l, .1, .9), noMiddle = top(rackRun(rack("ms", mA + "," + B), low).l, .1, .9);
    check("Rack split middle and sides: the sides' chain muted takes the sides away", noSides < 1e-6, noSides);
    check("Rack split middle and sides: the middle's chain muted leaves nothing of a mono sound", noMiddle < 1e-6, noMiddle);
    // hits and tails: a drum of a click and a long ring, twice a second
    const Sound drum = make(2, [](double t) { const double u = std::fmod(t, .5); return .8 * std::exp(-u / .12) * std::sin(2 * M_PI * 180 * u) + (u < .004 ? .5 * std::sin(2 * M_PI * 3500 * u) : 0); });
    const Sound hit = rackRun(rack("hits", A + "," + mB, ",\"len\":60"), drum), tail = rackRun(rack("hits", mA + "," + B, ",\"len\":60"), drum);
    const double edge = dB(top(hit.l, 1, 1.02) / top(drum.l, 1, 1.02)), ring = dB(top(hit.l, 1.2, 1.45) / top(drum.l, 1.2, 1.45)), kept = dB(top(tail.l, 1.2, 1.45) / top(drum.l, 1.2, 1.45)), leak = dB(top(tail.l, 1, 1.02) / top(drum.l, 1, 1.02));
    check("Rack split hits: the start of a drum is in the hits (dB)", edge > -.5, edge);
    check("Rack split hits: its ring is not (dB)", ring < -40, ring);
    check("Rack split tails: the ring is in the tails (dB)", kept > -.5, kept);
    check("Rack split tails: the start is not (dB)", leak < -20, leak);
    const double calm = top(rackRun(rack("hits", A + "," + mB), make(2, [](double t) { return .4 * std::sin(2 * M_PI * 45 * t); })).l, .5, 1.9);
    check("Rack split hits: a steady bass has no hits in it", calm < 1e-4, calm);
    // moved while it sounds: another part, another crossover, a mute
    const Sound tone = make(1, [](double t) { return .3 * std::sin(2 * M_PI * 300 * t); });
    const double still = kink(rackRun(rack("two", A + "," + mB), tone).l, .3, .7);
    for (const auto& n : {std::string("{\"x1\":1200}"), "{\"ch\":[{\"id\":\"a\",\"g\":0,\"to\":\"2\",\"fx\":[]}," + mB + "]}", "{\"ch\":[" + mA + "," + mB + "]}"}) {
        const double k = kink(rackRun(rack("two", A + "," + mB), tone, n, 24000).l, .3, .7);
        check("Rack split: a change while it sounds makes no click (" + n.substr(0, 14) + ")", k < still + .012, k / still);
    }
    // late devices: the untouched part waits for the chain
    const Sound tick = make(1, [](double t) { return t == .5 ? .5 : 0; });
    const Sound late = rackRun(rack("ms", "{\"id\":\"a\",\"g\":0,\"to\":\"2\",\"fx\":[{\"id\":\"q\",\"type\":\"eq\",\"p\":{\"lin\":true}}]}"), tick);
    RenderContext c; c.sampleRate = SR; c.quantum = 128; auto q = deviceRegistry().at("ftrack")(c); q->init(jv(rack("ms", "{\"id\":\"a\",\"g\":0,\"to\":\"2\",\"fx\":[{\"id\":\"q\",\"type\":\"eq\",\"p\":{\"lin\":true}}]}"))); q->ready();
    const double at = where(late.l, .5, .7, .5);
    check("Rack split: the untouched part comes as late as the Rack says (frames)", q->lookAhead() > 0 && at == q->lookAhead(), at - q->lookAhead());
    // an old Rack is what it was
    const double old = apart(rackRun("{\"ch\":[" + A + "]}", in), 0, 0);
    check("Rack without a split: the sound as it came", old < 1e-6, old);
}

// Inner rate (inner_rate.h, 2 Jan 2027): an effect at 2, 4 or 8 times the song's rate
static double toneAt(const std::vector<float>& x, double hz, double sr) {   // how loud one tone is from 0.5 s on, dB
    double re = 0, im = 0, w = 0; const size_t a = (size_t)(.5 * sr), n = x.size() - a;
    for (size_t i = 0; i < n; i++) { const double h = .5 - .5 * std::cos(2 * M_PI * i / n); re += h * x[a + i] * std::cos(2 * M_PI * hz * i / sr); im += h * x[a + i] * std::sin(2 * M_PI * hz * i / sr); w += h; }
    return dB(2 * std::hypot(re, im) / w);
}
struct Ran { Sound s; int late = 0; double inner = 0; };
static Ran chainRun(const char* type, const std::string& p, const Sound& in, double sr, int block = 128, const std::string& next = "") {
    RenderContext c; c.sampleRate = sr; c.quantum = 128; c.bpm = 120; Chain ch(c); std::string e; ch.add(type, jv(p), e); Ran o; o.s = in;
    for (size_t i = 0; i < in.l.size(); i += (size_t)block) {
        const int n = (int)std::min((size_t)block, in.l.size() - i); c.currentFrame = (double)i;
        if (!next.empty() && i >= in.l.size() / 2 && i < in.l.size() / 2 + (size_t)block) ch.slot(0).take(jv(next));
        ch.process(&o.s.l[i], &o.s.r[i], n);
    }
    o.late = ch.slot(0).dev->proc().lookAhead(); for (auto& m : ch.slot(0).dev->proc().meters()) if (m.first == "inner") o.inner = m.second;
    return o;
}
static void innerRate() {
    auto at = [](double sr, double sec, const std::function<double(double)>& f) { Sound s; s.l.resize((size_t)(sec * sr)); for (size_t i = 0; i < s.l.size(); i++) s.l[i] = (float)f(i / sr); s.r = s.l; return s; };
    const std::pair<const char*, int> ks[] = {{"2x", 83}, {"4x", 92}, {"8x", 95}};
    for (double sr : {44100., 48000., 96000.}) for (auto& k : ks) {   // the sound that goes past the curve comes back as it was, so many frames later
        const double want = k.first[0] - '0'; if (sr * want > 400000) continue;
        const Sound in = at(sr, 1, [](double t) { double v = 0; for (double f : {31., 440., 3001., 9007., 15013., 19001.}) v += .1 * std::sin(2 * M_PI * f * t); return v; });
        const Ran o = chainRun("drive", std::string("{\"mix\":0,\"_sq\":\"eco\",\"irt\":\"") + k.first + "\"}", in, sr); double d = 0;
        for (size_t i = 4000; i < in.l.size(); i++) d = std::max(d, (double)std::fabs(o.s.l[i] - in.l[i - (size_t)k.second]));
        check("Inner rate " + std::string(k.first) + " at " + std::to_string((int)sr) + ": untouched sound comes through whole (dB)", o.late == k.second && o.inner == want && dB(d) < -95, dB(d));
    }
    const double f0 = 4987.79; std::vector<double> folds;   // where a 4988 Hz tone's overtones land at 48 kHz, away from the true ones
    for (int k = 5; k < 40; k++) { double f = std::fmod(k * f0, SR); if (f > SR / 2) f = SR - f; if (f < 20000 && std::fabs(f - f0 * std::round(f / f0)) > 60) folds.push_back(f); }
    const Sound high = at(SR, 1.5, [&](double t) { return .5 * std::sin(2 * M_PI * f0 * t); });
    const std::pair<const char*, const char*> hard[] = {{"drive", "\"mode\":\"rectify\",\"drive\":30"}, {"afilt", "\"drive\":100,\"freq\":12000"}, {"filter2", "\"drive\":100,\"freq\":12000"}, {"dbus", "\"drive\":100,\"shape\":\"hard\""}, {"heat", "\"heat\":100,\"metal\":\"iron\",\"soft\":0"}};
    for (auto& h : hard) {
        double loud[2]; for (int i = 0; i < 2; i++) { const Ran o = chainRun(h.first, std::string("{") + h.second + (i ? ",\"irt\":\"8x\"}" : "}"), high, SR); loud[i] = -200; for (double f : folds) loud[i] = std::max(loud[i], toneAt(o.s.l, f, SR)); }
        check(std::string("Inner rate 8x, ") + h.first + ": tones that were folded back fall by (dB)", loud[0] - loud[1] > 25, loud[0] - loud[1]);
    }
    // the same effect, only cleaner: as loud, every echo in its place
    const Sound mid = at(SR, 1.5, [](double t) { return .25 * std::sin(2 * M_PI * 220 * t) + .1 * std::sin(2 * M_PI * 1330 * t); });
    for (const char* t : {"drive", "sat", "heat", "dbus", "afilt", "filter2", "comb"}) {
        auto loud = [&](const char* q) { const Ran o = chainRun(t, std::string("{\"irt\":\"") + q + "\"}", mid, SR); double s = 0; for (size_t i = 24000; i < o.s.l.size(); i++) s += o.s.l[i] * o.s.l[i]; return 10 * std::log10(s); };
        const double a = loud(""); double w = 0; for (const char* q : {"2x", "4x", "8x"}) w = std::max(w, std::fabs(loud(q) - a));
        check(std::string("Inner rate, ") + t + ": as loud as at the song's rate (dB)", w < .5, w);
    }
    const Sound tick = at(SR, 1, [](double t) { return t == 0 ? .5 : 0; });
    for (const auto& e : {std::pair<const char*, const char*>{"tdelay", "\"sync\":\"1/8\",\"feedback\":0,\"mix\":100,\"wow\":0,\"diff\":0,\"width\":0,\"ping\":false"}, {"etape", "\"time\":250,\"rep\":0,\"blend\":100,\"wowd\":0"}}) {
        const Ran a = chainRun(e.first, std::string("{") + e.second + "}", tick, SR), b = chainRun(e.first, std::string("{") + e.second + ",\"irt\":\"4x\"}", tick, SR);
        const double d = where(b.s.l, .1, .9, 0) - b.late - where(a.s.l, .1, .9, 0);
        check(std::string("Inner rate, ") + e.first + ": echo where it was (frames)", std::fabs(d) <= 3, d);
    }
    {   // any buffer, dials that turn, and no more than there is room for
        const std::string p = "{\"drive\":60,\"irt\":\"4x\"}"; const Ran a = chainRun("drive", p, mid, SR); double d = 0;
        for (int b : {32, 64, 100, 1024}) { const Ran o = chainRun("drive", p, mid, SR, b); for (size_t i = 0; i < o.s.l.size(); i++) d = std::max(d, (double)std::fabs(o.s.l[i] - a.s.l[i])); }
        check("Inner rate: the same sound at every buffer size", d < 1e-6, d);
        const Ran o = chainRun("drive", p, mid, SR, 128, "{\"out\":-20}"); const double fall = dB(top(o.s.l, 1, 1.5) / top(a.s.l, 1, 1.5));
        check("Inner rate: a dial turned while it plays is heard (dB)", std::fabs(fall + 20) < .1, fall);
        check("Inner rate: 8x at 192 kHz runs at 2x", chainRun("drive", "{\"irt\":\"8x\"}", tick, 192000).inner == 2, 0);
        const Ran r = chainRun("ftrack", "{\"ch\":[{\"id\":\"a\",\"g\":0,\"fx\":[{\"id\":\"d\",\"type\":\"drive\",\"p\":{\"irt\":\"4x\"}}]}]}", mid, SR);
        check("Inner rate inside a Rack: the Rack says how late it is", r.late == 92, r.late);
        const Ran n = chainRun("gate", "{\"irt\":\"4x\"}", mid, SR), m = chainRun("gate", "{}", mid, SR); check("Inner rate: an effect that does not take it stays as it is", n.s.l == m.s.l && n.late == m.late, n.late);
    }
}

int main() {
    registerCoreDevices(); if (getenv("ONLY_RACK")) { rackSplit(); return fails; }
    if (getenv("ONLY_INNER")) { innerRate(); return fails; }
    echo();
    timeless(); joinedDials(); groove(); sidechain(); proEq(); choices(); modulation(); detectors(); silence(); limiter(); levels(); jumps(); rackSplit(); innerRate();
    printf("device_check: %d of %d passed\n", total - fails, total);
    return fails ? 1 : 0;
}
