// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// One check per bug that the local and outside AIs claimed and that proved real (30 Dec 2026). Each is meant to be run under
// AddressSanitizer as well: several of them read freed or foreign memory without the fix.
//   build/alclaimcheck [name ...]      (no name: all, in one process)
#include "../engine/mix/scene_load.h"
#include "../engine/mix/np_room.h"
#include "../engine/mix/np_listen.h"
#include "../engine/mix/np_retro.h"
#include "../engine/sample_convert.h"
#include "../engine/mix/take_name.h"
#include "../engine/core/canvas_sound.h"
#include "../engine/jobs/ajob.h"
#include "../dsp/al_sat.h"
#include "../dsp/al_roomsolve.h"
#include "../dsp/al_widesinc.h"
#include "../engine/mix/np_retro.h"
#include "../model/pf421.h"
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>

using namespace al;
static int fails = 0;
static void ok(bool c, const std::string& what) { if (!c) fails++; printf("%s %s\n", c ? "ok  " : "FAIL", what.c_str()); fflush(stdout); }
static std::string dir;

static void put(std::string& b, uint64_t v, int n) { for (int i = 0; i < n; i++) b += (char)((v >> (8 * i)) & 255); }
// a song file whose directory puts a part 2^64 - 20 bytes into the file (a zip64 field)
static void zipFarPart() {
    std::string b, cd;
    put(cd, 0x02014b50, 4); put(cd, 45, 2); put(cd, 45, 2); put(cd, 0, 2); put(cd, 0, 2); put(cd, 0, 4); put(cd, 0, 4); put(cd, 0, 4); put(cd, 0, 4);
    put(cd, 1, 2); put(cd, 12, 2); put(cd, 0, 2); put(cd, 0, 2); put(cd, 0, 2); put(cd, 0, 4); put(cd, 0xFFFFFFFFu, 4); cd += "a";
    put(cd, 1, 2); put(cd, 8, 2); put(cd, ~0ull - 19, 8);
    b.assign(64, '\0'); b += cd; put(b, 0x06054b50, 4); put(b, 0, 2); put(b, 0, 2); put(b, 1, 2); put(b, 1, 2); put(b, cd.size(), 4); put(b, 64, 4); put(b, 0, 2);
    fm::zip::Reader r; std::string err;
    ok(!r.open(b, err), "a part placed outside the file is refused: " + err);
}

static void lostTrackKept() {
    const std::string song = dir + "/Set.421", copy = dir + "/Set damaged.421";
    auto write = [](const std::string& p, const char* t) { std::ofstream(p, std::ios::binary) << t; };
    auto read = [](const std::string& p) { std::ifstream f(p, std::ios::binary); std::string s((std::istreambuf_iterator<char>(f)), {}); return s; };
    write(song, "with the kick");
    fm::pf::Song s; s.lost = {"Kick"};
    ok(fm::pf::keepDamaged(song, s) == copy && read(copy) == "with the kick", "a song with a track that cannot be read gets a copy of its file");
    write(song, "saved without it"); fm::pf::keepDamaged(song, s);
    ok(read(copy) == "with the kick", "the first copy is never written over");
    s.lost.clear();
    ok(fm::pf::keepDamaged(dir + "/Other.421", s).empty(), "a whole song gets none");
}

static void wavHugeFormat() {
    std::string b = "RIFF"; put(b, 100, 4); b += "WAVEfmt "; put(b, 0xFFFFFFFFu, 4); b.append(40, '\0');
    const std::string p = dir + "/bad.wav"; std::ofstream(p, std::ios::binary) << b;
    std::vector<std::vector<float>> x; int sr = 0; std::string err;
    ok(!aj::readPlanar(p, x, sr, err), "a WAV with a 4 GB format chunk is refused: " + err);
}

static void listenShort() {
    std::string b = "RIFF"; const size_t n = 4096; put(b, 36 + n * 4, 4); b += "WAVEfmt "; put(b, 16, 4); put(b, 3, 2); put(b, 1, 2); put(b, 48000, 4); put(b, 192000, 4); put(b, 4, 2); put(b, 32, 2); b += "data"; put(b, n * 4, 4); b.append(n * 4, '\0');
    const std::string p = dir + "/short.wav"; std::ofstream(p, std::ios::binary) << b;
    Msg m; const bool read = parseMsg("{\"kind\":\"listen\",\"in\":\"" + p + "\",\"out\":\"" + dir + "/listen.bin\",\"len\":500000,\"chroma\":false,\"key\":false}", m);
    ok(read && aj::run(m).compare(0, 9, "\"ok\":true") == 0, "listen with a longer 'len' than the sound sent reads no further than the sound");
}

static void canvasHits() {
    std::vector<float> click(96000, 0.f), tone(96000);
    for (size_t at : {24000u, 48000u, 72000u}) for (int i = 0; i < 400; i++) click[at + i] = (i & 1 ? .8f : -.8f) * (1 - i / 400.f);
    for (size_t i = 0; i < tone.size(); i++) tone[i] = .3f * std::sin((float)i * .03f);
    auto a = canvas::Sound::make(click, nullptr, 48000), c = canvas::Sound::make(tone, nullptr, 48000);
    canvas::Sound b = *c; b.hits.clear();
    ok(!a->hits.empty(), "the clicks are found as hits");
    auto r = std::make_unique<canvas::Reader>(); r->start();
    std::vector<float> mask(128, 1.f), L(128, 0.f), R(128, 0.f); const double dt = 128 / 48000.;
    auto play = [&](const canvas::Sound& S, int blocks, double from) { for (int i = 0; i < blocks; i++) { const double dx = dt / S.sec; r->play(S, 1, from + i * dx, dx, dt, 128, 48000, 3, 20, 1, mask.data(), 0, L.data(), R.data()); } };
    play(*a, 700, 0);
    play(b, 4, .2);   // the sound is changed under a voice that goes on
    r->start(); play(b, 4, .2);
    bool fine = true; for (float v : L) fine = fine && std::isfinite(v);
    ok(fine, "a voice goes from a sound with hits to one without");
}

static void listenCeiling() {
    constexpr int rate = 48000, frames = 4800, taps = 512;
    const uint32_t small = np::listenPack(np::LM_SMALL, false, false, false, false, 0);
    auto prepare = [&](np::Listen& stage, int ceiling) {
        stage.want = small;
        stage.ceilWant = ceiling;
        std::vector<float> l(frames), r(frames);
        stage.process(l.data(), r.data(), frames, rate);
    };
    auto peak = [](const std::vector<float>& x) {
        float p = 0;
        for (float v : x) { if (!std::isfinite(v)) return INFINITY; p = std::max(p, std::fabs(v)); }
        return p;
    };
    for (int db : {-600, -30}) {
        np::Listen stage;
        prepare(stage, db);
        std::vector<float> l(frames), r(frames);
        for (int i = 0; i < frames; i++) l[i] = r[i] = .944f * (float)std::sin(2 * 3.141592653589793 * 1800 * i / rate);
        stage.process(l.data(), r.data(), frames, rate);
        const double ceiling = std::pow(10.0, db / 2000.0);
        ok(peak(l) > .85 * ceiling && peak(l) <= ceiling + 1e-6 && l == r,
           "Small Speaker keeps a loud 1.8 kHz tone under " + std::to_string(db / 100.0) + " dBFS");
    }

    // Reversing the signs of the impulse response makes its filter taps add at the same sample.
    // Every input sample is below the unfiltered limiter threshold, even though the filter output is above full scale.
    np::Listen flat, limited;
    prepare(flat, np::kCeilOff);
    prepare(limited, -600);
    std::vector<float> l(taps), r(taps);
    l[0] = r[0] = 1.f;
    flat.process(l.data(), r.data(), taps, rate);
    const float ceiling = (float)std::pow(10.0, -.3);
    std::vector<float> transient(taps);
    for (int i = 0; i < taps; i++) transient[i] = std::copysign(.94f * ceiling, l[taps - 1 - i]);
    flat.resetAll();
    l = r = transient;
    flat.process(l.data(), r.data(), taps, rate);
    ok(peak(l) == 1.f, "the transient drives the unprotected Small Speaker filter to full scale");
    l = r = transient;
    limited.process(l.data(), r.data(), taps, rate);
    ok(peak(l) > .8f * ceiling && peak(l) <= ceiling + 1e-6f && l == r,
       "a below-ceiling transient is limited after Small Speaker filtering");

    // Swapping two identical channels must give the same Match Loudness gain as plain stereo.
    auto matched = [&](bool swap) {
        np::Listen stage;
        stage.want = np::listenPack(np::LM_STEREO, false, swap, false, false, 0);
        stage.setCeiling(-600);
        stage.trimWant = -600;
        std::vector<float> left(frames), right(frames);
        stage.process(left.data(), right.data(), frames, rate);
        std::fill(left.begin(), left.end(), .8f);
        std::fill(right.begin(), right.end(), .8f);
        stage.process(left.data(), right.data(), frames, rate);
        return left.back();
    };
    const float plain = matched(false), swapped = matched(true);
    ok(plain > .2f && plain < .26f && std::fabs(plain - swapped) < 1e-6f,
       "Match Loudness applies the same trim after the limiter with or without Swap");
}

static void outputCeiling() {
    constexpr float cap = .50002f;   // rounds up in 16-bit PCM unless the rounded code is bounded too
    const float samples[] = {2.f, -2.f, .125f, -0.f, NAN, INFINITY};
    float out[6] = {};
    SampleFormat format;
    writeChannel(samples, 6, (uint8_t*)out, sizeof(float), format, nullptr, cap);
    ok(out[0] == cap && out[1] == -cap && out[2] == .125f && std::signbit(out[3]) && out[4] == 0.f && out[5] == 0.f,
       "float device samples are finite, bounded, and untouched within the ceiling");

    uint8_t bytes[4] = {};
    format.isFloat = false; format.bits = 16; format.bytes = 2;
    writeChannel(samples, 2, bytes, 2, format, nullptr, cap);
    ok(bytes[0] == 0 && bytes[1] == 0x40 && bytes[2] == 0 && bytes[3] == 0xc0,
       "integer device samples round inside the ceiling at both polarities");
}

static void retroHeldRing() {
    using namespace std::chrono;
    np::Retro retro;
    if (!retro.set(1, 48000)) { ok(false, "Retro allocates a ring"); return; }
    // Pin the ring at the same point as feed(), with the device callback suspended.
    retro.inPush.fetch_add(1);
    np::Retro::Buf* const pinned = retro.cur.load();
    std::promise<void> finished;
    auto done = finished.get_future();
    std::thread stop([&] { retro.set(0, 48000); finished.set_value(); });
    const auto until = steady_clock::now() + seconds(2);
    while (retro.cur.load() == pinned && steady_clock::now() < until) std::this_thread::sleep_for(milliseconds(1));
    const bool closing = retro.cur.load() == nullptr;
    const bool held = done.wait_for(milliseconds(350)) == std::future_status::timeout;
    retro.inPush.fetch_sub(1);
    stop.join();
    ok(closing && held && retro.sec() == 0, "Retro waits for a callback held beyond the old retirement timeout");

    if (!retro.listen(1, 1, 48000)) { ok(false, "Retro selects the input"); return; }
    const float x[] = {.25f, -.25f};
    retro.feed(0, x, x, 2, 1);
    retro.feed(1, x, x, 2, 2);
    double beat = 0;
    ok(retro.at(beat) == 2 && beat == 2, "Retro writes the input block and its beat to the same ring");
}

static void roomGoneMidFade() {
    auto eq = std::make_unique<np::RoomEq>();
    np::RoomSet s; s.side.resize(1); s.side[0].bells.push_back({100, 2, -3});
    eq->set(s, 48000);
    std::vector<float> l(64, .1f), r(64, .1f); float* x[2] = {l.data(), r.data()};
    eq->process(x, 2, 64, 48000, 1);
    eq.reset();
    ok(true, "room correction is let go while it is still fading in");
}

static void roomShortPhase() {
    np::RoomEq eq; np::RoomSet s; s.side.resize(1); s.side[0].phase = {0.1, 0.2};
    eq.set(s, 48000);
    std::vector<float> l(2048, .1f), r(2048, .1f); float* x[2] = {l.data(), r.data()};
    for (int i = 0; i < 4; i++) eq.process(x, 2, 2048, 48000, 1);
    ok(std::isfinite(l.back()), "a timing filter of two angles is left out");
}

static void roomLatestDuringFade() {
    np::RoomEq eq;
    np::RoomSet s;
    s.side.resize(1);
    auto run = [&](int frames) {
        std::vector<float> l(frames, .5f), r = l;
        float* x[] = {l.data(), r.data()};
        eq.process(x, 2, frames, 48000, 1);
        return l.back();
    };
    eq.set(s, 48000);
    run(1440);
    s.side[0].gainDb = -6;
    eq.set(s, 48000);
    run(240);
    s.side[0].gainDb = -12;
    eq.set(s, 48000);
    run(2400);
    const float sample = run(2400);
    ok(std::fabs(sample - .5 * std::pow(10.0, -.6)) < 1e-6,
       "Room EQ installs an update queued during a crossfade without another command");
}

static void rackStaleMacros() {
    auto shape = [](const char* fx, const char* mm) { JValue v; std::string err; parseJson(std::string("{\"m1\":20,\"out\":0,\"ch\":[{\"g\":0,\"fx\":[") + fx + "]}],\"mm\":[" + mm + "]}", v, err); return v; };
    const char* drive = "{\"id\":\"d\",\"type\":\"drive\",\"on\":true,\"p\":{\"drive\":2}}";
    registerCoreDevices();
    RenderContext ctx; Chain ch(ctx); std::string err;
    const JValue first = shape(drive, "{\"m\":1,\"d\":\"d\",\"k\":\"drive\",\"lo\":0,\"hi\":1,\"s\":[0,10]}");
    const bool made = ch.add("ftrack", first, err);
    ok(made, "a rack with a macro: " + err);
    if (!made) return;
    ch.slot(0).dev->set(shape("", ""));   // the device and its macro are taken out; the app has not reloaded yet
    JValue knob; parseJson("{\"m1\":80}", knob, err);
    ch.slot(0).dev->set(knob);
    ok(true, "a macro moved after the rack changed shape");
}

static void adaaNotANumber() {
    dsp::AdCurve c([](double u) { return std::tanh(u); }); dsp::AdState s; s.x = 0; s.F = c.ad(0);
    c.tick(s, .5); c.tick(s, std::nan("")); const double a = c.tick(s, .5); c.tick(s, INFINITY); const double b = c.tick(s, .2);
    ok(std::isfinite(a) && std::isfinite(b), "the saturation curve goes on after NaN and infinity");
}

// an edit while the song plays: a Rack with a sidechain inside must still know who it listens to, or its devices go on
// reading the sound of the graph that was just let go
static void rackSidechainEdit() {
    const std::string p = dir + "/side.json";
    std::ofstream(p) << R"({"sr":48000,"bpm":120,"frames":0,"quantum":128,"nodes":[{"id":"k","kind":"audio","fx":[]},{"id":"b","kind":"audio","fx":[{"type":"ftrack","id":"r","p":{"out":0,"ch":[{"g":0,"fx":[{"id":"c","type":"comp","on":true,"p":{"sc":{"src":"k"}}}]}]}}]}],"inputs":{"@master":[{"from":"k"},{"from":"b"}]}})";
    auto load = [&](BusGraph& g, const SceneKeep* keep) {
        size_t fr = 0; std::string err; SceneOpts o; o.quantum = 128; o.lenient = true; o.keep = keep;
        const bool good = loadScene(p, g, fr, {}, err, o); if (!good) ok(false, "load: " + err); return good;
    };
    BusGraph a, b; if (!load(a, nullptr)) return;
    SceneKeep keep; keep.old = &a; keep.live = true; keep.dirty.assign(3, 0); keep.same.assign(2, 1); keep.clips.assign(2, 1);
    if (!load(b, &keep)) return;
    ok(a.nodes[1].keyNames.size() == 1 && b.nodes[1].keyNames.size() == 1, "after an edit the graph knows the sidechain inside the Rack");
}

struct Held : inst::Instrument {
    const std::vector<inst::ParamInfo>& params() const override { static std::vector<inst::ParamInfo> none; return none; }
    int on = 0;
    void onNoteOn(int, double) override { on++; }
    void onNoteOff(int) override { on--; }
    void onAllOff() override { on = 0; }
    void renderSpan(float* L, float* R, int n) override { for (int i = 0; i < n; i++) L[i] = R[i] = 0; }
};
static void releaseKept() {
    Held h; std::vector<float> l(128), r(128);
    h.noteOn(0, 60, 1); h.process(l.data(), r.data(), 128);
    for (size_t i = 0; i < inst::Instrument::kMaxEvents; i++) h.noteOn(1, 61, 1);
    h.allNotesOff(100);
    h.process(l.data(), r.data(), 128);
    ok(h.on == 0, "all notes off gets through a full note queue");
}

static void lowRoute() {
    struct LookAhead : midi::Pass {
        using midi::Pass::Pass;
        int lookAhead() const override { return 384; }
    };
    registerCoreDevices();
    deviceRegistry()["claimlook"] = [](RenderContext& ctx) { return std::make_unique<LookAhead>(ctx); };

    BusGraph g;
    g.nodes.resize(2);
    g.nodes[0].hasSrc = true;
    g.nodes[0].delay = 256;
    g.nodes[1].chain = std::make_unique<Chain>(g.ctx);
    std::string err;
    if (!g.nodes[1].chain->add("claimlook", JValue(), err)) { ok(false, err); return; }
    BusConn toGroup, toMaster, groupOut;
    toGroup.from = toMaster.from = 0;
    toGroup.send = true;
    groupOut.from = 1;
    g.nodes[1].in.push_back(std::move(toGroup));
    g.masterIn.push_back(std::move(toMaster));
    g.masterIn.push_back(std::move(groupOut));
    if (!g.prepare(err)) { ok(false, err); return; }
    ok(g.lowSkip(0) == 640, "reduced latency skips the track delay and the dry route delay, excluding sends");
    g.nodes[1].in[0].send = false;
    g.relatency();
    ok(g.lowSkip(0) == 256, "delay replanning picks the shortest dry route");

    // Keep the queried tracks identical and add unrelated routing. CPU time avoids counting a descheduled CI job.
    auto measure = [](int tracks) {
        BusGraph graph;
        graph.nodes.resize(tracks);
        for (int i = 8; i < tracks; i++) {
            BusConn route;
            route.from = 7;
            graph.nodes[i].in.assign(8, route);
        }
        graph.planDelays();
        volatile int total = 0;
        const auto start = std::clock();
        for (int i = 0; i < 8192; i++) total += graph.lowSkip(i % 7);
        return std::clock() - start;
    };
    const auto small = measure(8);
    const auto large = measure(512);
    ok(large < 12 * small + CLOCKS_PER_SEC / 500, "reduced latency lookup does not scale with unrelated routing");
}

static void monitorGain() {
    BusGraph g;
    g.quantum = 128;
    g.nodes.resize(1);
    std::string err;
    if (!g.prepare(err)) { ok(false, err); return; }
    BusNode& n = g.nodes[0];
    n.monOn = n.monAdd = true;
    std::vector<float> input(g.quantum, 0.5f), L(g.quantum), R(g.quantum);
    g.monIn = input.data();
    g.monCh = g.monStride = 1;
    g.renderQuantum(0, L.data(), R.data());
    ok(n.oL.back() == 0.5f, "additive monitoring reaches its initial gain");
    n.monGain = 0.25f;
    g.renderQuantum(g.quantum, L.data(), R.data());
    ok(n.oL.front() == 0.5f * (1.f - 0.75f / g.quantum) && n.oL.back() == 0.125f && n.oR == n.oL,
        "additive monitoring glides from its last gain to its new gain");
}

static void takeNames() {
    const std::string stem = dir + "/take-1-bass";
    ok(freshWav(stem) == stem + ".wav", "a free name is used as it is");
    std::ofstream(stem + ".wav") << "yesterday";
    ok(freshWav(stem) == stem + "_2.wav", "a take that is there is not written over");
    std::ofstream(stem + "_2.json") << "{}";
    ok(freshWav(stem) == stem + "_3.wav", "nor one whose note of recovery is there");
}

// a delay longer than the ring wraps round it: the kernel table is never read before its start
static void wideLongDelay() {
    std::vector<float> ring(512); for (size_t i = 0; i < ring.size(); i++) ring[i] = std::sin((float)i * .7f);
    const auto& k = dsp::WideKernel::get();
    ok(k.read(ring.data(), 511, 10, 1500.25) == k.read(ring.data(), 511, 10, 1500.25 - 1024), "a read further back than the ring is long wraps round");
}

static void wavNoRate() {
    const std::string p = dir + "/norate.wav";
    std::string b = "RIFF"; put(b, 36 + 16, 4); b += "WAVEfmt "; put(b, 16, 4); put(b, 3, 2); put(b, 1, 2); put(b, 0, 4); put(b, 0, 4); put(b, 4, 2); put(b, 32, 2); b += "data"; put(b, 16, 4); b.append(16, '\0');
    std::ofstream(p, std::ios::binary) << b;
    Wav w; std::string err;
    ok(!wavRead(p, w, err), "a WAV that says 0 samples a second is refused: " + err);
}

static void bellsNoRoom() {
    std::vector<double> want(room::kPoints, 6.0), weight(room::kPoints, 1.0);
    ok(room::detail::bellsFor(want, weight, 4, 300, 200, 6, 12, .5).empty(), "no bell is placed when the lowest place is above the highest");
}

static void bendTooClose() {
    const double map[] = {0, 0, 0, 48000}; std::vector<double> snaps;
    auto m = wsh::bend(map, 2, {}, 48000, snaps);
    ok(m.n() >= 2, "warp markers on one spot still give a map with two ends");
}

static void followerSamePath() {
    const std::string p = dir + "/follow.json";
    std::ofstream(p) << R"({"sr":48000,"bpm":120,"frames":0,"quantum":128,"nodes":[{"id":"a","kind":"audio","fx":[]},{"id":"b","kind":"audio","fx":[],"inst":{"ksrc":"MIDI track","ksrcT":"a"}}],"inputs":{"@master":[{"from":"a"},{"from":"b"}]}})";
    BusGraph g; size_t fr = 0; std::string err; SceneOpts o; o.quantum = 128; o.lenient = true;
    if (!loadScene(p, g, fr, {}, err, o)) { ok(false, "load: " + err); return; }
    for (int wanted = 0; wanted < 2; wanted++) {
        std::vector<uint8_t> want(g.nodes.size(), 0), live(g.nodes.size(), 0); want[(size_t)wanted] = 1;
        g.liveClosure(want.data(), live.data());
        ok(live[0] && live[1], std::string(wanted ? "a playing follower" : "a played source") + " brings the other onto the live path");
    }
}

// the Capture ring is set from the command thread and from the thread that reopens a lost device
static void retroTwoThreads() {
    auto r = std::make_unique<np::Retro>();
    auto turn = [&](int first) { for (int i = 0; i < 600; i++) r->set(1 + (first + i) % 2, 8000); };
    std::thread a(turn, 0), b(turn, 1); a.join(); b.join();
    ok(r->sec() > 0, "two threads set the Capture ring at once");
}

int main(int argc, char** argv) {
    dir = (std::filesystem::temp_directory_path() / ("alclaim-" + std::to_string((long)time(nullptr)) + (argc > 1 ? argv[1] : ""))).string();
    std::filesystem::create_directories(dir);
    const std::pair<const char*, void (*)()> all[] = {{"lowroute", lowRoute}, {"mongain", monitorGain},
        {"monitorceil", listenCeiling}, {"outputceil", outputCeiling}, {"retroheld", retroHeldRing}, {"roomlatest", roomLatestDuringFade},
        {"zip", zipFarPart}, {"lost", lostTrackKept}, {"wavfmt", wavHugeFormat}, {"listen", listenShort}, {"canvas", canvasHits},
        {"roomfade", roomGoneMidFade}, {"roomphase", roomShortPhase}, {"rack", rackStaleMacros}, {"nan", adaaNotANumber}, {"release", releaseKept}, {"takes", takeNames}, {"sidechain", rackSidechainEdit},
        {"wide", wideLongDelay}, {"wavrate", wavNoRate}, {"bells", bellsNoRoom}, {"bend", bendTooClose}, {"follow", followerSamePath}, {"retro", retroTwoThreads}};
    for (auto& t : all) {
        bool want = argc < 2; for (int i = 1; i < argc; i++) want = want || std::string(argv[i]) == t.first;
        if (want) t.second();
    }
    std::error_code ec; std::filesystem::remove_all(dir, ec);
    printf("%s\n", fails ? "claim checks FAILED" : "claim checks passed");
    return fails ? 1 : 0;
}
