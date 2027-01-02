// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Audio time code (mix/np_ltc.h, parts/ltc.inc). The signal alone: every rate read back, quiet, upside down, noisy, with a clock
// that runs off. In the engine, whose device callback is called by hand with a made-up clock: the time code on its output stands
// under the song's own sound, goes on through a late block, and the song closes in on incoming time code without a click.
//   alltccheck [folder for its scene file]
#include <filesystem>
#include <random>
#include "../engine/thalamus/engine.cpp"

static int bad = 0, good = 0;
static void check(bool ok, const std::string& what, const std::string& more = "") {
    (ok ? good : bad)++; printf("%s %s%s%s\n", ok ? "ok  " : "FAIL", what.c_str(), more.empty() ? "" : "  ", more.c_str()); fflush(stdout);
}
namespace ltc = al::ltc;
static const int SR = 48000;

// seconds [from, from+len) of the signal, sampled at sr, read back: frames found, how many were wrong, the worst timing error
struct Read { int frames = 0, wrong = 0; double worst = 0, fps = 0; int rate = -1; };
static Read readBack(int rate, double sr, double from, double len, float amp, double noise, double ppm = 0) {
    ltc::Gen g; g.rate = rate; ltc::Reader r; r.reset(sr); Read out; std::mt19937 rnd(7); std::uniform_real_distribution<double> u(-1, 1);
    for (long i = 0, n = std::lround(len * sr); i < n; i++) {
        const double t = from + i * (1 + ppm * 1e-6) / sr;
        if (!r.feed((float)(amp * g.at(t) + noise * u(rnd) + 0.02))) continue;   // 0.02: an offset the input's capacitor would take out
        const double ended = from + ((double)(i + 1) - r.since - 1) * (1 + ppm * 1e-6) / sr;
        const long long n0 = ltc::numberOf(r.tc, rate);
        const double should = (double)(n0 + 1) / ltc::fpsOf(rate);
        out.frames++; if (std::fabs(ended - should) > 0.5 / ltc::fpsOf(rate)) out.wrong++; else out.worst = std::max(out.worst, std::fabs(ended - should));
        out.rate = r.rate; out.fps = r.fps;
    }
    return out;
}
static void signalChecks() {
    for (int rate = 0; rate < ltc::kRates; rate++)
        for (double sr : {44100.0, 48000.0, 96000.0}) {
            const Read r = readBack(rate, sr, 3599.0, 4, 0.25f, 0);
            const int want = (int)(4 * ltc::fpsOf(rate));
            char more[160]; snprintf(more, sizeof more, "%d of %d frames, %d wrong, worst %.1f us, rate read %s", r.frames, want, r.wrong, r.worst * 1e6, r.rate < 0 ? "-" : ltc::nameOf(r.rate));
            check(r.frames >= want - 3 && !r.wrong && r.worst < 60e-6 && r.rate == rate, std::string("read back: ") + ltc::nameOf(rate) + " fps at " + std::to_string((int)sr) + " Hz", more);
        }
    { const Read r = readBack(ltc::k25, SR, 10, 3, 0.012f, 0); check(r.frames >= 72 && !r.wrong, "very quiet (-38 dBFS)", std::to_string(r.frames)); }
    { const Read r = readBack(ltc::k25, SR, 10, 3, -0.3f, 0); check(r.frames >= 72 && !r.wrong, "polarity turned round", std::to_string(r.frames)); }
    { const Read r = readBack(ltc::k30, SR, 10, 3, 0.3f, 0.05); check(r.frames >= 85 && !r.wrong, "with noise 16 dB under it", std::to_string(r.frames)); }
    { const Read r = readBack(ltc::k24, SR, 10, 3, 0.3f, 0, 2000); check(r.frames >= 68 && !r.wrong, "a clock 0.2 % fast", std::to_string(r.frames)); }
    {   // drop frame: frame numbers 0 and 1 are left out at a minute, not at the tenth
        const ltc::Tc a = ltc::tcOf(1799, ltc::k2997df), b = ltc::tcOf(1800, ltc::k2997df), c = ltc::tcOf(17982, ltc::k2997df);
        check(a.ss == 59 && a.ff == 29 && b.mm == 1 && b.ss == 0 && b.ff == 2 && c.mm == 10 && c.ss == 0 && c.ff == 0, "drop frame counts as the standard says");
        bool round = true; for (long long n = 0; n < ltc::framesADay(ltc::k2997df); n += 977) round = round && ltc::numberOf(ltc::tcOf(n, ltc::k2997df), ltc::k2997df) == n;
        check(round, "drop frame: number to time and back over a day");
        check(std::fabs(ltc::secondsOf({1, 0, 0, 0}, ltc::k2997df) - 3600) < 0.005, "drop frame: one hour is one hour (within 4 ms)");
    }
    {   // the chase: locks after three frames, bridges a gap, gives up after it
        ltc::Gen g; g.rate = ltc::k25; ltc::Reader r; r.reset(SR); ltc::Chase c; c.freewheel = 0.4;
        double lockedAt = -1; long i = 0;
        for (; i < SR * 2; i++) if (r.feed(0.3f * g.at(100 + i / (double)SR))) { c.frame(r.tc, r.rate, (i - r.since) / SR); if (c.locked && lockedAt < 0) lockedAt = i / (double)SR; }
        check(lockedAt > 0 && lockedAt < 0.17, "locks within four frames", std::to_string(lockedAt));
        check(std::fabs(c.time(1.5) - 101.5) < 0.0002, "the time it tells is right", std::to_string(c.time(1.5)));
        check(c.running(2.3), "a gap of 0.3 s is bridged");
        check(!c.running(2.6), "gone for longer than the freewheel: stopped");
    }
}

static std::string scenePath;
static int64_t clockNs = 1000000000000LL;   // the made-up steady clock
static std::vector<float> mainOut, tcOut;
// one callback of the card: its clock, what left output 1 (the song) and output 3 (the time code)
static void block(int n) {
    static std::vector<float> L(8192), R(8192); float* o[2] = {L.data(), R.data()};
    tlBlockNs = clockNs; render(nullptr, o, 2, n); tlBlockNs = 0;
    const float* t = leaderChannel(nullptr, 2, 8, n).samples;
    mainOut.insert(mainOut.end(), o[0], o[0] + n);
    if (t) tcOut.insert(tcOut.end(), t, t + n); else tcOut.insert(tcOut.end(), (size_t)n, 0.f);
    clockNs += (int64_t)(n * 1e9 / SR);
}
static void writeScene() {
    std::ofstream f(scenePath);
    f << "{\"sr\":48000,\"quantum\":128,\"bpm\":120,\"master\":0.8,\"nodes\":[{\"id\":\"kick\",\"kind\":\"inst\",\"vol\":0.6,\"pan\":0,\"inst\":{\"preset\":\"kick\"},\"clips\":[{\"s\":0,\"l\":400,\"off\":0,\"notes\":[{\"s\":4,\"l\":0.25,\"p\":36,\"v\":1}]}]}],\"inputs\":{\"@master\":[{\"from\":\"kick\"}]}}";
}
// frames read in tcOut: (sample where the frame ended, its number)
static std::vector<std::pair<double, long long>> frames(const std::vector<float>& x, int rate) {
    ltc::Reader r; r.reset(SR); std::vector<std::pair<double, long long>> v;
    for (size_t i = 0; i < x.size(); i++) if (r.feed(x[i])) v.push_back({(double)i - r.since, ltc::numberOf(r.tc, rate)});
    return v;
}
static void engineChecks() {
    E.rate = SR; SincTable::get();
    const std::string r = loadProject(scenePath);
    check(r.compare(0, 9, "\"ok\":true") == 0, "the scene loads", r.compare(0, 9, "\"ok\":true") ? r : "");
    // ---- send: output 3 (number 2), 25 fps, the song starts at 01:00:00:00
    thal::LtcWant w; w.send = true; w.out = 2; w.rate = ltc::k25; w.startSec = 3600; thal::ltcSet(w);
    for (int n : {128, 512, 100}) {
        stopNow(false); for (int i = 0; i < 100; i++) block(n);
        mainOut.clear(); tcOut.clear();
        playAt(0, 0); for (int i = 0; i < SR * 4 / n; i++) block(n);
        const auto f = frames(tcOut, ltc::k25);
        size_t first = 0; while (first < tcOut.size() && tcOut[first] == 0) first++;
        size_t kick = 0; while (kick < mainOut.size() && std::fabs(mainOut[kick]) < 1e-6f) kick++;
        // the kick is at beat 4 = 2 s: its sound and 01:00:02:00 leave in the same moment
        double worst = 0; for (auto& [at, num] : f) { const double should = (double)first + ((double)(num + 1) / 25 - 3600) * SR; worst = std::max(worst, std::fabs(at - should)); }
        const double off = (double)kick - ((double)first + 2.0 * SR);
        char more[160]; snprintf(more, sizeof more, "%zu frames, first number %lld, worst %.2f samples, the kick %.0f samples after 01:00:02:00", f.size(), f.empty() ? -1 : f[0].second - 90000, worst, off);
        check(f.size() >= 95 && f[0].second <= 90001 && worst < 3 && std::fabs(off) <= 64, std::string("sent: time code under the song's sound, ") + std::to_string(n) + " samples a block", more);
    }
    check(leaderChannel(nullptr, 3, 8, 128).samples == nullptr, "no other output is taken");
    stopNow(false); for (int i = 0; i < 100; i++) block(128);
    { tcOut.clear(); for (int i = 0; i < 100; i++) block(128); float m = 0; for (float v : tcOut) m = std::max(m, std::fabs(v)); check(m == 0, "stopped: silence on that output"); }
    {   // a block that comes too late: the time code runs on
        tcOut.clear(); playAt(0, 0); for (int i = 0; i < 200; i++) block(128);
        for (int i = 0; i < 3; i++) { ltcMake(nullptr, 128, SR, 0); tcOut.insert(tcOut.end(), LTC.buf.begin(), LTC.buf.begin() + 128); }
        const auto f = frames(tcOut, ltc::k25); bool steps = f.size() > 10; for (size_t i = 1; i < f.size(); i++) steps = steps && f[i].second == f[i - 1].second + 1;
        check(steps, "late blocks: the time code goes on without a gap");
        stopNow(false); for (int i = 0; i < 100; i++) block(128);
    }
    // ---- follow: time code 30 ms ahead of the song, from a machine whose clock runs 100 ppm fast
    w.send = false; w.follow = false; w.startSec = 0; thal::ltcSet(w);
    {
        LTC.follow = true; LTC.fresh = true; LTC.in = 1;   // the saved choice was input 2; this device has one
        ltc::Gen source;
        std::vector<float> mono(SR / 3);
        for (size_t i = 0; i < mono.size(); ++i) mono[i] = 0.3f * source.at(10 + i / (double)SR);
        const float* inputs[] = {mono.data()};
        ltcHear(inputs, 1, (int)mono.size(), clockNs, SR, (double)mono.size());
        check(LTC.inChans.load() == 1 && !ltcLocked(clockNs), "an unavailable input never follows time code from another channel");
    }
    LTC.follow = true; LTC.fresh = true; LTC.in = 0;
    ltc::Gen g; g.rate = ltc::k30; const double ppm = 100e-6; double tcAt0 = 0.030;
    const int64_t start = clockNs;
    mainOut.clear(); playAt(0, 0);
    std::vector<float> in(128); const float* ins[1] = {in.data()};
    double err1 = 0; bool locked = false;
    for (int i = 0; i < SR * 60 / 128; i++) {
        const int64_t now = clockNs + (int64_t)(128 * 1e9 / SR);   // the input's buffer that ends as this block begins to sound
        for (int k = 0; k < 128; k++) in[(size_t)k] = 0.3f * g.at(tcAt0 + ((double)(now - start) * 1e-9 - (128 - k) / (double)SR) * (1 + ppm));
        ltcHear(ins, 1, 128, now, SR, 128);
        block(128);
        if (i == 100) { err1 = LTC.errSec.load(); locked = LTC.locked.load(); }
    }
    const double err = LTC.errSec.load();
    char more[160]; snprintf(more, sizeof more, "behind by %.1f ms after 0.3 s, %.2f ms after a minute, %llu samples taken up", err1 * 1e3, err * 1e3, (unsigned long long)LTC.slips.load());
    check(locked && err1 > 0.015 && std::fabs(err) < 0.002, "followed: the song closes in and stays there", more);
    check(LTC.slips.load() > 1400 + 200 && LTC.slips.load() < 1400 + 800, "by the start's 30 ms and the clocks' 6 ms, no more", std::to_string(LTC.slips.load()));
    float step = 0; for (size_t i = 1; i < mainOut.size(); i++) step = std::max(step, std::fabs(mainOut[i] - mainOut[i - 1]));
    check(step < 0.3f, "no click while it gives way", std::to_string(step));
    LTC.follow = false; stopNow(false);
}

static void outputCeilingChecks() {
    constexpr int channels = 6, frames = 128;
    thal::LtcWant w; w.send = true; w.out = 2; w.levelDb = -12; thal::ltcSet(w);
    outb::hub().make();
    np::Listen listen;
    listen.setCeiling(-2400);
    OutputStream stream;
    stream.ceiling = &listen.outCeiling;
    stream.each = leaderChannel;
    stream.fn = [](void*, float** out, int, int n) {
        std::fill_n(out[0], n, .3f);
        std::fill_n(out[1], n, 0.f);
        LtcStamp stamp; stamp.playing = true;
        ltcMake(&stamp, n, SR, 0);
        auto& hub = outb::hub();
        hub.begin(n, clockNs, SR, nullptr, 0, 0, 0, 0);
        hub.quantum(0, n);
        hub.use(2, n);   // outputs 5 and 6
        for (int i = 0; i < n; i++) { hub.send(2, i, .3f, -.3f); hub.put(i, i, 1.f); }
    };
    float left[frames], right[frames]; float* stereo[] = {left, right};
    const float ceiling = stream.outputCeiling();
    auto peak = [&](int ch) {
        const auto source = stream.outputSource(false, stereo, ch, channels, frames, 0);
        float p = 0.f;
        if (source.samples) for (int i = 0; i < frames; i++) p = std::max(p, std::fabs(outputSample(source.samples[i], source.ceiling(ceiling))));
        return p;
    };
    stream.render(false, stereo, channels, frames);
    check(peak(0) == ceiling, "the -24 dB listening ceiling holds the speaker feed");
    check(peak(2) > .2f, "the -24 dB listening ceiling preserves the time code level");
    check(peak(4) == .3f && peak(5) == .3f, "the -24 dB listening ceiling preserves both Outboard sends");

    stream.up.ask(2, dsp::HqPreset::reference);
    stream.up.begin(channels, 2 * frames);
    if (!stream.up.on()) { check(false, "the test output upsamples"); return; }
    stream.render(true, stereo, channels, 2 * frames - 1);
    auto cap = [&](int ch) { return stream.outputSource(true, stereo, ch, channels, 1, 0).ceiling(ceiling); };
    check(cap(0) == ceiling && cap(2) == 1.f && cap(4) == 1.f && cap(5) == 1.f,
          "upsampling preserves the output ceilings for all routes");
    const int made = stream.render(true, stereo, channels, 1);
    check(made == 0 && cap(0) == ceiling && cap(2) == 1.f && cap(4) == 1.f && cap(5) == 1.f,
          "a carried upsampled frame keeps its output ceilings");
}

int main(int argc, char** argv) {
    if (argc > 1) std::filesystem::create_directories(argv[1]);
    scenePath = std::string(argc > 1 ? argv[1] : ".") + "/ltc-scene.json"; writeScene();
    thal::setSink([](const std::string&) {}, [] {});
    signalChecks();
    engineChecks();
    outputCeilingChecks();
    printf("%d ok, %d failed\n", good, bad);
    return bad ? 1 : 0;
}
