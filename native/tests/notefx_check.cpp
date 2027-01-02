// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The note effects inside 421Thalamus (engine/core/dev_midifx.h): Arpeggiator, MIDI Toolkit, Bouncy Notes, with the Chord.
// A test instrument ('nrec', registered only here) writes down every note it gets, at its frame. Checks: the patterns of
// each device from clip notes and from live keys, the order of the chain, a start in the middle and other block sizes give
// the same notes, every note that starts also ends, and a live setting acts without a reload.
//   build/alnotefxcheck
#include "../engine/mix/scene_load.h"
#include "../engine/core/song_notes.h"
#include "key_magnet_checks.h"
#include "../common/formula.h"
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <utility>

using namespace al;
static int fails = 0, oks = 0;
static void ok(bool c, const std::string& what) { if (c) { oks++; printf("ok   %s\n", what.c_str()); } else { fails++; printf("FAIL %s\n", what.c_str()); } }

struct Got { long f; int p; double v; bool on; };
static std::vector<Got> LOG; static long CLK = 0;
struct Ctl { long f; int kind, num; double v; };
static std::vector<Ctl> CTL;
struct Rec : inst::Instrument {
    const std::vector<inst::ParamInfo>& params() const override { static std::vector<inst::ParamInfo> none; return none; }
    long at = 0;
    bool chase = false, log = true, logAllOff = false;
    std::array<bool, 128> held{};
    bool chases() const override { return chase; }
    void onNoteOn(int p, double v) override { held[p] = true; if (log) LOG.push_back({CLK + at, p, v, true}); }
    void onNoteOff(int p) override { held[p] = false; if (log) LOG.push_back({CLK + at, p, 0, false}); }
    void onAllOff() override {
        if (logAllOff) for (int p = 0; p < 128; ++p) if (held[p]) onNoteOff(p);
        held.fill(false);
    }
    bool control(int kind, int num, double v) override { CTL.push_back({CLK, kind, num, v}); return true; }   // what a Bend or a Note LFO sends
    void renderSpan(float* L, float* R, int n) override { for (int i = 0; i < n; i++) L[i] = R[i] = 0; at += n; }
};
static std::string dir;
static std::string scene(const std::string& fx, const std::string& notes, double len = 16,
                         const std::string& song = "", const std::string& track = "") {
    const std::string f = dir + "/s.json"; std::ofstream o(f);
    o << "{\"sr\":48000,\"bpm\":120,\"frames\":0,\"quantum\":128," << song << "\"nodes\":[{" << track << "\"id\":\"a\",\"kind\":\"midi\",\"inst\":{\"preset\":\"nrec\"},\"fx\":[" << fx
      << "],\"clips\":[{\"s\":0,\"l\":" << len << ",\"off\":0,\"notes\":[" << notes << "]}]}],\"inputs\":{\"@master\":[{\"from\":\"a\"}]}}";
    return f;
}
static std::unique_ptr<BusGraph> load(const std::string& fx, const std::string& notes, int Q = 128,
                                      const std::string& song = "", const std::string& track = "") {
    std::unique_ptr<BusGraph> g(new BusGraph()); size_t fr = 0; std::string err; SceneOpts o; o.quantum = Q; o.lenient = true;
    if (!loadScene(scene(fx, notes, 16, song, track), *g, fr, {}, err, o)) { printf("FAIL load: %s\n", err.c_str()); fails++; }
    return g;
}
static void play(BusGraph& g, long from, long to) {
    std::vector<float> l((size_t)g.quantum), r((size_t)g.quantum);
    auto& n = g.nodes[0];
    for (long f = from; f < to; f += g.quantum) {
        static_cast<Rec*>(n.inst.get())->at = 0;
        for (auto& x : n.nx) static_cast<Rec*>(x.inst.get())->at = 0;
        CLK = f;
        g.renderQuantum((size_t)f, l.data(), r.data());
    }
}
static const double FPB = 24000;   // 120 bpm at 48 kHz
static std::vector<Got> run(const std::string& fx, const std::string& notes, double beats, double from = 0, int Q = 128) {
    auto g = load(fx, notes, Q); LOG.clear(); const long a = (long)(from * FPB); if (a) g->seek((size_t)a); play(*g, a, (long)(beats * FPB)); return LOG;
}
static std::vector<Got> ons(const std::vector<Got>& v, double from = 0) { std::vector<Got> o; for (auto& x : v) if (x.on && x.f >= from * FPB) o.push_back(x); return o; }
static bool balanced(const std::vector<Got>& v) {   // one voice per pitch, and every note ends
    std::map<int, int> n; for (auto& x : v) { int& c = n[x.p]; if (x.on) { if (c) return false; c = 1; } else c = 0; } for (auto& x : n) if (x.second) return false; return true;
}
static std::string line(const std::vector<Got>& v, size_t max = 40) { std::string s; for (size_t i = 0; i < v.size() && i < max; i++) { char b[48]; snprintf(b, sizeof b, "%s%d@%.3f", i ? " " : "", v[i].p, v[i].f / FPB); s += b; } return s; }
static bool same(const std::vector<Got>& a, const std::vector<Got>& b, long tol) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) if (a[i].on != b[i].on || a[i].p != b[i].p || std::labs(a[i].f - b[i].f) > tol || std::fabs(a[i].v - b[i].v) > 1e-9) return false;
    return true;
}
static std::string fx(const std::string& t, const std::string& p) { return "{\"id\":\"" + t + "\",\"type\":\"" + t + "\",\"on\":true,\"p\":{" + p + "}}"; }
static std::string N(int p, double s, double l, double v = .8) { char b[96]; snprintf(b, sizeof b, "{\"p\":%d,\"s\":%g,\"l\":%g,\"v\":%g}", p, s, l, v); return b; }
static void expect(const std::string& what, const std::vector<Got>& v, const std::string& want) { const std::string g = line(v); ok(g == want, what + (g == want ? "" : "\n     got  " + g + "\n     want " + want)); }

static void magnetLeaderClips() {
    const std::string harmony = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]},)";
    const std::string magnet = R"("kmag":{"on":true,"mode":"chord","strength":"strict","source":"auto","leader":"lead"},)";
    const std::string notes = N(61, 0, .001) + "," + N(61, .002, .001) + "," + N(61, .004, .001)
        + "," + N(61, .006, .001) + "," + N(61, .008, .001);
    auto leader = std::make_shared<JValue>();
    auto graph = std::make_unique<BusGraph>();
    SceneDoc doc;
    std::string err;
    size_t frames = 0;
    const bool ready = readScene(scene("", notes, 16, harmony, magnet), doc, err) &&
        parseJson(R"({"id":"lead","kind":"midi","inst":{"preset":"nrec"},"magnetPitched":true,"fx":[],
                    "clips":[{"s":0,"l":1,"notes":[{"p":61,"s":0.002,"l":0.004},
                     {"p":49,"s":0.004,"l":0.004,"nex":{"pp":[[0,0.5]]}},{"p":70,"s":0,"l":1,"ch":0}]}]})",
                  *leader, err);
    if (ready) doc.nodes.push_back(leader);   // follower renders before the unconnected leader
    const bool loaded = ready && loadScene(doc, *graph, frames, {}, err);
    ok(loaded, "prepare clip leader and follower " + err);
    if (!loaded) return;
    LOG.clear();
    play(*graph, 0, 256);
    std::vector<int> heard;
    for (const auto& event : graph->nodes[0].notes) if (event.on == 1) heard.push_back(event.heard);
    ok(heard == std::vector<int>{60, 61, 61, 61, 60},
       "follow clip attacks and releases at their own samples, including overlap, expression and chance");
    const uint8_t want[2]{}, expected[2]{1, 1};
    uint8_t actual[2]{};
    graph->liveClosure(want, actual, true);
    ok(actual[0] == expected[0] && actual[1] == expected[1], "the playback queue leaves both live harmony participants on the callback");
}

static void magnetLoopOrder() {
    const std::string harmony = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]},)";
    const std::string magnet = R"("kmag":{"on":true,"mode":"chord","strength":"strict","source":"track","leader":"lead"},)";
    SceneDoc d;
    std::string err;
    auto leader = std::make_shared<JValue>();
    const auto json = R"({"id":"lead","kind":"midi","inst":{"preset":"nrec"},"magnetPitched":true,"fx":[],
                       "clips":[{"s":0,"l":1,"notes":[)" +
        N(60, 1900 / FPB, 212 / FPB) + "," + N(64, 1900 / FPB, 212 / FPB) + "," + N(67, 1900 / FPB, 212 / FPB) + "]}]}";
    if (!readScene(scene("", N(61, 2064 / FPB, 16 / FPB), 16, harmony, magnet), d, err) ||
        !parseJson(json, *leader, err)) {
        ok(false, "loop leader fixture reads " + err);
        return;
    }
    d.nodes.push_back(leader);
    auto atCut = [&](bool reversed) {
        auto doc = d;
        if (reversed) std::swap(doc.nodes[0], doc.nodes[1]);
        auto g = std::make_unique<BusGraph>();
        size_t frames = 0;
        if (!loadScene(doc, *g, frames, {}, err)) return -1;
        PartCfg cfg;
        PartNow now;
        now.pos = 2048;
        partClock(now, cfg, 128, 1024, 2112);
        g->seek(2048);
        g->beginMagnetBlock((long)now.pos);
        g->partNodes(now, cfg, nullptr, 0);
        return g->nodes[reversed ? 1 : 0].notes.front().heard;
    };
    ok(atCut(false) == 60 && atCut(true) == 60, "a pre-cut follower attack uses the old loop side in either track order");
}

static void magnetHeldClips() {
    // Chord edge inside a quantum. The old C moves to C-sharp.
    const std::string harmony = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281,0.0125,34742562]},)";
    auto settings = [](const char* held, const char* mode = "chord") {
        return std::string(R"("kmag":{"on":true,"strength":"strict","mode":")") + mode +
               R"(","held":")" + held + R"("},)";
    };
    const std::vector<Got> ring{{0, 60, .8, true}, {600, 60, 0, false}};
    const std::vector<Got> move{{0, 60, .8, true}, {300, 60, 0, false},
                                 {300, 61, .8, true}, {600, 61, 0, false}};
    const std::vector<Got> stop{{0, 60, .8, true}, {300, 60, 0, false}};
    auto render = [&](const std::string& clips, const std::string& track, const char* effect = "") {
        auto g = load(effect, clips, 128, harmony, track);
        LOG.clear();
        play(*g, 0, 1024);
        return LOG;
    };
    const std::string note = N(60, 0, .025);
    ok(same(render(note, settings("ring")), ring, 0) &&
       same(render(note, R"("kmag":{"on":true,"mode":"chord","strength":"strict"},)"), ring, 0),
       "held clips ring through the edge by default and with Keep Ringing");
    ok(same(render(note, settings("move")), move, 0),
       "Move to Fit restrikes a held clip at the exact chord edge and releases its new pitch");
    ok(same(render(note, settings("stop")), stop, 0),
       "Stop releases a held clip at the chord edge and its later off is silent");
    ok(same(render(note, settings("stop", "guide")), ring, 0),
       "Guide clip notes keep sounding at a chord edge");
    const std::string express = R"({"p":60,"s":0,"l":0.025,"nex":{"pp":[[0,0.5]]}})";
    ok(same(render(express, settings("move")), move, 0), "an expression lane owns its restruck clip pitch");

    const std::string overlap = note + "," + N(61, .005, .025, .9);
    // the C-sharp lands just before its chord, so it is let through as an approach; the held C then joins it
    const std::vector<Got> shared{{0, 60, .8, true}, {120, 61, .9, true}, {300, 60, 0, false}, {720, 61, 0, false}};
    ok(same(render(overlap, settings("move")), shared, 0),
       "two held clip notes move to one destination and only the last release ends it");
    const std::vector<Got> endsAtEdge{{0, 60, .8, true}, {300, 60, 0, false}};
    ok(same(render(N(60, 0, .0125), settings("move")), endsAtEdge, 0),
       "a clip ending on the chord edge never restrikes");

    auto chases = [&](const char* policy) {
        auto g = load("", note, 128, harmony, settings(policy));
        static_cast<Rec&>(*g->nodes[0].inst).chase = true;
        g->fullClipReplay = true;
        LOG.clear();
        g->seek(512);
        play(*g, 512, 1024);
        return LOG;
    };
    const std::vector<Got> chased{{512, 61, .8, true}, {600, 61, 0, false}};
    ok(same(chases("move"), chased, 0) && chases("stop").empty(),
       "chasing clips after a chord edge starts the moved pitch and leaves stopped notes silent");

    SceneDoc doc;
    std::string err;
    size_t frames = 0;
    bool loaded = readScene(scene("", N(60, 0, .005), 16, harmony, settings("stop")), doc, err);
    auto graph = std::make_unique<BusGraph>();
    if (loaded) {
        auto node = std::make_shared<JValue>(*doc.nodes.front());
        JValue pedal;
        loaded = parseJson(R"({"64":[{"b":0,"v":1},{"b":0.025,"v":0}]})", pedal, err);
        for (auto& [key, value] : node->o) if (key == "clips") value.a.front().o.emplace_back("cc", pedal);
        doc.nodes[0] = node;
        loaded = loaded && loadScene(doc, *graph, frames, {}, err);
    }
    if (loaded) { LOG.clear(); play(*graph, 0, 1024); }
    ok(loaded && same(LOG, ring, 0), "recorded clip sustain keeps the pedal tail at its original pitch");
}

static const std::string reviewStop = R"("kmag":{"on":true,"mode":"chord","strength":"strict","held":"stop"},)";
static const std::string reviewMove = R"("kmag":{"on":true,"mode":"chord","strength":"strict","held":"move"},)";
static const std::string reviewTrack = R"("kmag":{"on":true,"mode":"chord","source":"track","leader":"lead","strength":"strict","held":")";

static std::unique_ptr<BusGraph> reviewLeader(const std::string& leaderNotes, const std::string& followerNotes, const char* policy) {
    SceneDoc doc;
    std::string err;
    auto leader = std::make_shared<JValue>();
    const bool ready = readScene(scene("", followerNotes, 16, "", reviewTrack + policy + R"("},)"), doc, err) &&
        parseJson(R"({"id":"lead","kind":"midi","inst":{"preset":"nrec"},"magnetPitched":true,"clips":[{"s":0,"l":16,"notes":[)" +
                    leaderNotes + "]}]}", *leader, err);
    if (!ready) { ok(false, "build Key Magnet leader fixture " + err); return {}; }
    doc.nodes.push_back(leader);
    auto g = std::make_unique<BusGraph>();
    size_t frames = 0;
    if (!loadScene(doc, *g, frames, {}, err)) { ok(false, "load Key Magnet leader fixture " + err); return {}; }
    static_cast<Rec&>(*g->nodes[1].inst).log = false;
    return g;
}

static void magnetToolkitSeam() {
    const std::string harmony = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281,0.007,34742562]},)";
    bool passed = true;
    for (bool move : {false, true}) {
        auto g = load(fx("mutil", ""), "", 128, harmony, move ? reviewMove : reviewStop);
        auto& n = g->nodes[0];
        auto& rec = static_cast<Rec&>(*n.inst);
        rec.logAllOff = true;
        n.strikeKey(60, 60, 0, .8, 128, 48000, 1, 0, true);
        g->beginMagnetBlock(0);
        LOG.clear();
        play(*g, 0, 128);
        PartNow loop;
        PartCfg cfg;
        loop.pos = 128;
        partClock(loop, cfg, 128, 0, 208);
        g->beginMagnetBlock((long)loop.pos);
        g->partNodes(loop, cfg, nullptr, 0);
        n.advanceHeld(n.partPos, true, false, 101);
        n.releaseKey(60, 101, 128, 1);
        play(*g, 128, 256);
        passed &= !rec.held[60] && !rec.held[61] && n.liveKeyCount == 0 && !n.noteFxBusy();
        const std::vector<Got> stopped{{0, 60, .8, true}, {168, 60, 0, false}};
        const std::vector<Got> moved{{0, 60, .8, true}, {168, 60, 0, false}, {168, 61, .8, true},
                                     {208, 61, 0, false}, {208, 60, .8, true}, {229, 60, 0, false}};
        passed &= same(LOG, move ? moved : stopped, 0);
    }
    ok(passed, "MIDI Toolkit stops or moves a live key before an interior seam and releases the surviving pitch");
}

static void magnetFollowerClock() {
    const auto at = [](long f) { return f / FPB; };
    // The early section changes at 4136. The late section changes at 8252.
    auto round = [](std::string note, const char* played) {
        note.pop_back();
        return note + R"(,"cd":")" + played + R"("})";
    };
    const std::string lead = N(60, 0, at(4136)) + "," + round(N(61, at(4136), at(864)), "first") + "," +
        round(N(64, at(4136), at(864)), "!first") + "," + N(60, at(7000), at(1252)) + "," + N(62, at(8252), at(512));
    bool passed = true;
    for (bool followerLow : {false, true}) {
        auto g = reviewLeader(lead, "", "move");
        if (!g) return;
        g->costsInit();
        const int low = followerLow ? 0 : 1;
        g->lowSay[low].store(1);
        g->nodes[low].delay = g->nodes[low].lowShift = 4096;
        auto& n = g->nodes[0];
        n.strikeKey(60, 60, 0, .8, 128, 48000, 1, 0, true);
        PartCfg cfg;
        PartNow loop;
        auto block = [&](long f) {
            loop.pos = f;
            partClock(loop, cfg, 128, 4096, 8272);
            g->beginMagnetBlock((long)loop.pos);
            g->partNodes(loop, cfg, nullptr, 0);
            play(*g, f, f + 128);
        };
        block(8064);
        LOG.clear();
        block(8192);
        const std::vector<Got> early{{8232, 60, 0, false}, {8232, 61, .8, true}};
        const std::vector<Got> late{{8252, 60, 0, false}, {8252, 62, .8, true}, {8272, 62, 0, false},
            {8272, 60, .8, true}, {8312, 60, 0, false}, {8312, 64, .8, true}};
        passed &= same(LOG, followerLow ? early : late, 0);
    }
    ok(passed, "4,096 samples of reduced-latency shift on either track keep the follower's harmony on its own side of the loop");
}

static void magnetStopFullQueue() {
    const std::string harmony = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281,0.007,34742562]},)";
    bool passed = true;
    for (const auto& effect : {std::string{}, fx("mutil", "")}) for (bool fillReserve : {false, true}) {
        auto g = load(effect, "", 128, harmony, reviewStop);
        auto& n = g->nodes[0];
        n.strikeKey(60, 60, 0, .8, 128, 48000, 1, 0, true);
        play(*g, 0, 128);
        const size_t limit = n.noteBus ? midi::NoteList::kAttackCap : inst::Instrument::kMaxEvents;
        for (size_t i = 0; i + 1 < limit; ++i) n.nOn(1, 70, .8, -1, 128, 48000);
        if (fillReserve) {
            const size_t room = n.noteBus ? midi::NoteList::kCap - limit : inst::Instrument::kReleaseRoom;
            for (size_t i = 0; i <= room; ++i) n.nOff(2, 70, 128);
        }
        LOG.clear();
        play(*g, 128, 256);
        passed &= n.keyPitch(60, 1) == -1 && !static_cast<Rec&>(*n.inst).held[60] &&
            std::any_of(LOG.begin(), LOG.end(), [](const Got& e) { return e.p == 60 && !e.on && e.f == 168; });
    }
    auto expression = load("", R"({"p":60,"s":0,"l":0.05,"nex":{"pp":[[0,0.5]]}})", 128, harmony, reviewStop);
    if (expression->nodes[0].nx.empty()) passed = false;
    else {
        auto& lane = expression->nodes[0].nx[0];
        play(*expression, 0, 128);
        for (size_t i = 1; i < inst::Instrument::kMaxEvents; ++i) lane.inst->noteOn(1, 70, .8);
        LOG.clear();
        play(*expression, 128, 256);
        passed &= !static_cast<Rec&>(*lane.inst).held[60] &&
            std::any_of(LOG.begin(), LOG.end(), [](const Got& e) { return e.p == 60 && !e.on && e.f == 168; });
    }
    ok(passed, "Stop uses the release reserve of full instrument, expression lane and MIDI Toolkit attack queues");
}

static void magnetIndexedChase() {
    const auto at = [](long f) { return f / FPB; };
    std::string lead = N(60, 0, at(16000)) + "," + N(61, at(16000), at(16000));
    for (int i = 0; i < 400; ++i) lead += "," + N(60, at(32 * i), at(64));
    bool passed = true;
    for (const char* policy : {"stop", "move"}) for (bool offline : {false, true}) {
        auto g = reviewLeader(lead, N(60, 0, at(20000)), policy);
        if (!g) return;
        static_cast<Rec&>(*g->nodes[0].inst).chase = true;
        g->fullClipReplay = offline;
        LOG.clear();
        g->seek(16640);
        play(*g, 16640, 16768);
        const auto& rec = static_cast<const Rec&>(*g->nodes[0].inst);
        passed &= !rec.held[60] && rec.held[61] == (std::string_view(policy) == "move");
    }
    ok(passed, "live and export chase cross 400 leader boundaries without reviving stopped notes");
}

static void magnetDenseBlock() {
    const auto at = [](long f) { return f / FPB; };
    std::string notes, lead = N(60, 0, at(256));
    for (int i = 0; i < 4096; ++i) {
        if (i) notes += ',';
        notes += N(60 + 12 * (i % 3), at(i / 16), at(1024));
        lead += "," + N(60, 0, at(256));
    }
    for (int i = 0; i < 16; ++i) lead += "," + N(61 + i % 2, at(256 + 8 * i), at(8));
    auto g = reviewLeader(lead, notes, "move");
    if (!g) return;
    auto& n = g->nodes[0];
    LOG.reserve(20000);
    LOG.clear();
    float l[128], r[128];
    auto maximum = std::chrono::steady_clock::duration::zero();
    auto time = [&](const auto& block) {
        const auto start = std::chrono::steady_clock::now();
        block();
        maximum = std::max(maximum, std::chrono::steady_clock::now() - start);
    };
    bool exhausted = false;
    for (long f = 0; f < 1536; f += 128) time([&] {
        g->beginMagnetBlock(f);
        n.advanceHeld(f, true, false, 128);
        exhausted |= f == 256 && n.heldWork == 0;
        g->renderQuantum(f, l, r);
    });
    auto& rec = static_cast<Rec&>(*n.inst);
    const auto silent = [&] {
        return n.clipPhrase.keyed == 0 && std::none_of(n.clipOwners.begin(), n.clipOwners.end(), [](size_t count) { return count != 0; }) &&
               std::none_of(rec.held.begin(), rec.held.end(), [](bool held) { return held; });
    };
    const bool released = silent();
    rec.chase = true;
    time([&] { g->seek(512); g->renderQuantum(512, l, r); });
    time([&] {
        PartNow loop;
        PartCfg cfg;
        loop.pos = 640;
        partClock(loop, cfg, 128, 0, 720);
        g->beginMagnetBlock((long)loop.pos);
        g->partNodes(loop, cfg, nullptr, 0);
        g->renderQuantum((size_t)loop.pos, l, r);
    });
    g->seek(1536);
    g->renderQuantum(1536, l, r);
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(maximum).count();
    ok(exhausted && released && silent(),
        "4,096 overlapping clips exhaust optional work and still release every pitch (max render quantum " + std::to_string(us) + " us)");
}

static void magnetWired() {
    // C major from zero, D-flat major from beat one. The key stays C major.
    const std::string harmony = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281,1,34742562]},)";
    const std::string magnet = R"("kmag":{"on":true,"mode":"chord","strength":"strict","role":"melody"},)";
    const std::string raw = N(61, 0, .5) + "," + N(60, .25, 1.25) + "," + N(61, 2, .5);
    const std::string expressive = R"({"p":61,"s":0,"l":1.5,"nex":{"pp":[[0,0.5],[1,1]]}})";
    {
        const std::string chord = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]},)";
        struct Range { std::string device, notes; const char* label; };
        const std::string phrase = N(60, 0, .25) + "," + N(62, 1, .25);
        for (const Range& r : {
                 Range{"", phrase, "range starts with the same pitches as continuous playback"},
                 Range{"", R"({"p":60,"s":0,"l":0.25,"nex":{"pp":[[0,0.5]]}},
                               {"p":62,"s":1,"l":0.25,"nex":{"pp":[[0,0.5]]}})", "range restores the expression lane's phrase"},
                 Range{fx("mutil", "\"trans\":1"), phrase, "range restores the phrase before note effects"}}) {
            const long from = (long)FPB, to = 2 * from;
            auto full = load(r.device, r.notes, 128, chord, magnet);
            LOG.clear();
            play(*full, 0, to);
            const auto continuous = ons(LOG, 1);
            auto range = load(r.device, r.notes, 128, chord, magnet);
            range->endSources(to);
            LOG.clear();
            range->seek(from);
            play(*range, from, to);
            const auto attacks = ons(LOG);
            const int expected = r.device.empty() ? 64 : 65;
            ok(continuous.size() == 1 && continuous[0].p == expected && same(continuous, attacks, 0), r.label);
        }
        auto g = load("", N(60, 0, .25) + "," + N(62, 1, 1) + "," + N(63, 1.25, .125) +
                         "," + N(62, 1.75, .125), 128, chord, magnet);
        static_cast<Rec&>(*g->nodes[0].inst).chase = true;
        const long from = (long)(1.5 * FPB);
        LOG.clear();
        g->seek(from);
        play(*g, from, 3 * FPB);
        expect("seek chases the held pitch and remembers the more recent finished note",
               ons(LOG), "64@1.500 60@1.750");
    }
    {
        const std::string off = R"("kmag":{"on":false},)";
        const std::string overlap = N(60, 0, 1, .4) + "," + N(60, .5, 1, .9);
        auto events = [&](const std::string& settings) {
            auto g = load("", overlap, 128, harmony, settings);
            LOG.clear();
            play(*g, 0, 2 * FPB);
            return LOG;
        };
        const std::vector<Got> want{{0, 60, .4, true}, {12000, 60, .9, true},
                                    {24000, 60, 0, false}, {36000, 60, 0, false}};
        const auto absent = events("");
        ok(same(absent, want, 0) && same(events(off), absent, 0),
           "disabled Key Magnet keeps both attacks, velocities and scheduled releases of overlapping notes");

        const std::string sharedPitch = N(61, 0, 1) + "," + N(60, .5, 1, .9);
        auto g = load("", sharedPitch, 128, harmony, magnet);
        auto replacement = load("", sharedPitch, 128, harmony, off);
        auto& n = g->nodes[0];
        LOG.clear();
        play(*g, 0, 128);
        n.kmag = replacement->nodes[0].kmag;
        BusGraph::swapClips(n, &replacement->nodes[0].notes, nullptr, 128, 128, g->sr);
        play(*g, 128, 2 * FPB);
        const std::vector<Got> shared{{0, 60, .8, true}, {12000, 60, 0, false},
                                      {12000, 60, .9, true}, {36000, 60, 0, false}};
        ok(same(LOG, shared, 0) && balanced(LOG), "turning Key Magnet off balances attacks and releases at a shared pitch");
    }
    {
        const long from = (long)(2 * FPB);
        const auto spanning = N(60, 0, 8);
        auto g = load("", spanning, 128, harmony, R"("kmag":{"on":false},)");
        auto next = load("", spanning, 128, harmony, magnet);
        auto& n = g->nodes[0];
        g->seek(from);
        n.kmag = next->nodes[0].kmag;
        const auto ended = BusGraph::carryClips(n, n.notes, next->nodes[0].notes, from, 128, false, true);
        n.notes.swap(next->nodes[0].notes);
        LOG.clear();
        n.strikeKey(60, 60, 0, .8, 128, g->sr);
        n.releaseKey(60, 20, 128);
        play(*g, from, from + 128);
        ok(!ended && !n.clipOwners[60] && LOG.size() == 2 && LOG[0].on && !LOG[1].on,
           "enabling after a seek gives a skipped clip note no claim on the live release");
    }
    {
        const std::string chord = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]},)";
        const auto notes = N(60, 0, 5) + "," + N(62, 3, .5);
        auto full = load("", notes, 128, chord, magnet);
        LOG.clear();
        play(*full, 0, 6 * FPB);
        const auto continuous = ons(LOG, 2);
        auto range = load("", notes, 128, chord, magnet);
        range->endSources(6 * FPB);
        range->fullClipReplay = true;
        LOG.clear();
        range->seek(2 * FPB);
        play(*range, 2 * FPB, 6 * FPB);
        ok(continuous.size() == 1 && continuous[0].p == 64 && same(continuous, ons(LOG), 0) &&
           LOG.size() == 2 && balanced(LOG), "a silent non-chased clip note still breaks pitch ties in a range export");
    }
    {
        const std::string chord = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]},)";
        std::string repeated;
        for (int i = 0; i < 512; ++i) repeated += (i ? "," : "") + N(61, i / 64., 1 / 64.);
        auto g = load("", repeated, 128, chord, magnet);
        const auto jumped = (long)(8 * FPB);
        g->seek(jumped);
        const auto& n = g->nodes[0];
        const auto replayed = [&] {
            return std::count_if(n.notes.begin(), n.notes.end(), [&](const NoteEv& e) { return e.replayed == n.clipEpoch; });
        };
        const auto live = replayed();
        g->fullClipReplay = true;
        g->seek(jumped);
        ok(live > 0 && live <= (long)BusNode::clipReplayLimit && replayed() == 512,
           "live seek bounds the pitch replay in a continuous phrase, while export replays all attacks");
    }
    {
        const std::string chord = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]},)";
        auto g = load("", "", 128, chord, magnet);
        auto& n = g->nodes[0];
        n.notes = {{2136000L, 1, 60, .8, 2400}, {2138400L, 0, 60}, {2160000L, 1, 62, .8, 2400}};
        n.notes[0].pair = n.notes[1].pair = 1;
        n.notes[2].pair = 2;
        BusGraph::sortNotes(n.notes);
        g->seek(2160000L);
        LOG.clear();
        play(*g, 2160000L, 2160128L);
        ok(clipTimeMs(int32_t{2160000}, 48000) == 45000 && ons(LOG).size() == 1 && ons(LOG)[0].p == 64,
           "frame-to-millisecond conversion preserves ascending phrase direction beyond the Windows long limit");
    }
    {
        auto g = load("", raw, 128, harmony, magnet);
        LOG.clear();
        play(*g, 0, 3 * FPB);
        auto& n = g->nodes[0];
        expect("Key Magnet corrects clip notes at their attack and keeps the raw notes", ons(LOG), "60@0.000 60@0.250 61@2.000");
        ok(LOG.size() == 6 && balanced(LOG) && !LOG[1].on && LOG[1].p == 60 && LOG[1].f == 6000 &&
           !LOG[3].on && LOG[3].p == 60 && LOG[3].f == 36000 &&
           !LOG[5].on && LOG[5].p == 61 && n.notes.front().pitch == 61,
           "clip collisions retrigger and release after the last owner, across a chord change");
    }
    {
        auto g = load("", raw, 128, harmony);
        LOG.clear();
        play(*g, 0, 3 * FPB);
        expect("a scene from an old song plays its original pitches", ons(LOG), "61@0.000 60@0.250 61@2.000");
    }
    {
        auto g = load("", expressive, 128, harmony, magnet);
        LOG.clear();
        play(*g, 0, 2 * FPB);
        ok(g->nodes[0].nx.size() == 1 && LOG.size() == 2 && LOG[0].on && LOG[0].p == 60 &&
           !LOG[1].on && LOG[1].p == 60, "an expression lane releases its own corrected pitch across a chord change");
    }
    {
        auto old = load("", expressive, 128, harmony);
        auto next = load("", expressive, 128, harmony, magnet);
        LOG.clear();
        play(*old, 0, 128);
        std::swap(next->nodes[0].nx, old->nodes[0].nx);  // the scene edit keeps the playing lane and its cursor
        play(*next, 128, 2 * FPB);
        ok(LOG.size() == 2 && LOG[0].on && LOG[0].p == 61 && !LOG[1].on && LOG[1].p == 61 &&
           LOG[1].f == 36000, "enabling Key Magnet mid-note releases the expression lane at its original pitch");
    }
    {
        auto g = load("", N(61, 0, 2), 128, harmony, magnet);
        auto replacement = load("", N(61, 0, 1.5), 128, harmony, magnet);
        auto& n = g->nodes[0];
        LOG.clear();
        play(*g, 0, 24576);
        BusGraph::swapClips(n, &replacement->nodes[0].notes, nullptr, 24576, 128, g->sr);
        play(*g, 24576, 2 * FPB);
        ok(LOG.size() == 2 && LOG[0].on && LOG[0].p == 60 && !LOG[1].on && LOG[1].p == 60 &&
           LOG[1].f == 36000 && !n.clipOwners[60], "live clip replacement hands the held note to its new end");
    }
    {
        auto g = load("", "", 128, harmony, magnet);
        auto& n = g->nodes[0];
        const int pulled = n.liveAttack(61, 0, 0, false);
        const int natural = n.liveAttack(60, 0, 1, false);
        LOG.clear();
        n.strikeKey(61, pulled, 0, .8, 128, g->sr);
        n.strikeKey(60, natural, 1, .8, 128, g->sr);
        n.pedal = true;
        n.sustainKey(61);
        n.magnetBypass = true;
        const int bypassed = n.liveAttack(61, 0, 2, false);
        n.releaseKey(60, 2, 128);
        ok(pulled == 60 && natural == 60 && bypassed == 61 && n.liveHeld[60] == 1 &&
           n.pedalUp(3, 128) == 1 && n.heldKeys() == 0,
           "bypass only affects new live attacks and the pedal holds the original release mapping");
        play(*g, 0, 128);
        ok(LOG.size() == 4 && balanced(LOG) && LOG[0].on && LOG[0].p == 60 && LOG[0].f == 0 &&
           !LOG[1].on && LOG[1].p == 60 && LOG[1].f == 1 && LOG[2].on && LOG[2].p == 60 && LOG[2].f == 1 &&
           !LOG[3].on && LOG[3].p == 60 && LOG[3].f == 3,
           "live keys retrigger a shared pitch and the pedal releases the last owner");
    }
    {
        auto interleave = [&](const std::string& settings) {
            auto g = load("", N(60, 0, .5) + "," + N(60, .625, .125) + "," + N(60, .875, .125), 128, harmony, settings);
            auto& n = g->nodes[0];
            LOG.clear();
            play(*g, 0, 128);
            n.strikeKey(60, 60, 7, .8, 128, g->sr);
            n.npOn(2, 60, .7, 128, g->sr, 15);   // falls back to the main instrument
            n.npOff(2, 128, 20);
            play(*g, 128, 28672);
            n.releaseKey(60, 9, 128);
            play(*g, 28672, 28800);
            return LOG;
        };
        const auto enabled = interleave(magnet);
        const auto absent = interleave("");
        const auto disabled = interleave(R"("kmag":{"on":false},)");
        const std::vector<std::pair<long, bool>> want{{0, true}, {135, false}, {135, true}, {143, false}, {143, true},
            {15000, false}, {15000, true}, {21000, false}, {21000, true}, {28681, false}};
        std::vector<std::pair<long, bool>> got;
        for (const Got& e : enabled) if (e.p == 60) got.emplace_back(e.f, e.on);
        ok(got == want && got.size() == enabled.size(), "live keys and clips retrigger each other with Key Magnet on");
        ok(same(disabled, absent, 0), "disabled Key Magnet keeps the ordinary clip, keyboard and MPE event sequence");
    }
    {
        const std::string tempo = R"("tmap":[[0,0,120],[0.999,0.999,120],[1,1,240]],
                                     "harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281,1.2,34742562]},)";
        auto g = load("", "", 128, tempo, magnet);
        auto& n = g->nodes[0];
        ok(n.liveAttack(61, .8 * FPB, 100, true) == 60 && n.liveAttack(61, .9 * FPB, 150, true) == 61,
           "the anticipation window uses elapsed time across a tempo change");
        n.kmag.layout = magnet::Layout::ChordSteps;
        auto single = g->harmonyAt(0, 0);
        single.now.notes = 1;
        ok(n.kmag.key(127, single) == 120, "a white key mapped up several octaves stays in the MIDI range");
    }
    {
        const int dm = (3 << 24) | (0x224 << 12) | 0x224;
        const std::string song = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,)" + std::to_string(dm) + "]},";
        const std::string scale = R"("kmag":{"on":true,"mode":"scale","strength":"strict"},)";
        auto g = load("", N(61, 0, .125), 128, song, scale);
        const int live = g->nodes[0].liveAttack(61, 0, 0, true);
        LOG.clear();
        play(*g, 0, 128);
        ok(live == 60 && LOG.size() == 1 && LOG.front().on && LOG.front().p == 60,
           "Scale breaks a C-sharp tie the same way for live keys and clips over D minor in C major");
    }
    {
        const std::string song = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281,4,34742562]},"tmap":)";
        struct Jump { const char* map; double line; double bpm; int pitch; const char* label; };
        // The chord at beat 4 comes 150 ms after both attacks. Using the tempo
        // at the attack for the whole interval would give 100 ms and 200 ms.
        for (const Jump& jump : {
                 Jump{R"([[0,0,120],[3.899999,3.9,120],[3.9,3.9,60]])", 3.8, 120, 60,
                      "a tempo drop puts the next chord outside the anticipation window"},
                 Jump{R"([[0,0,120],[1.999999,1.999999,120],[2,2,60],[5.799998,3.9,60],[5.8,3.9,120]])", 5.6, 60, 61,
                      "a tempo rise brings the next chord inside the anticipation window"}}) {
            auto g = load("", N(61, jump.line, .125), 128, song + jump.map + ",", magnet);
            const long frame = std::lround(jump.line * FPB);
            double beat, bpm;
            g->tempoAt(frame, beat, bpm);
            const auto src = g->harmonyAt(beat, frame);
            const int live = g->nodes[0].liveAttack(61, frame, 0, true);
            LOG.clear();
            play(*g, frame, frame + 128);
            ok(bpm == jump.bpm && std::fabs(src.untilMs - 150) < 1e-6 && live == jump.pitch &&
               LOG.size() == 1 && LOG.front().on && LOG.front().p == jump.pitch, jump.label);
        }
    }
}

static void magnetLearning() {
    const std::string chord = R"("harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]},)";
    auto graph = load("", N(65, 0, .25), 128, chord, R"("kmag":{"on":true,"mode":"chord","strength":"auto"},)");
    auto& node = graph->nodes[0];
    using S = magnet::Strength;
    const auto attack = [&](int p, double ms, uint32_t player, S preference) {
        return node.liveAttack(p, 0, ms, false, 0, player, preference);
    };
    const int held = attack(60, 10, 1, S::Gentle);
    node.strikeKey(60, held, 0, .8, graph->quantum, graph->sr, 1);
    ok(attack(65, 1500, 1, S::Strict) == 65 && attack(65, 1510, 2, S::Strict) == 64,
       "Auto keeps a held player's strength and gives another input its own preference");
    node.pedal = true;
    ok(node.sustainKey(60, 1), "learning keeps the held attack's release mapping under sustain");
    ok(attack(65, 2600, 1, S::Strict) == 65, "sustain holds the learned strength through a gap");
    node.pedalUp(0, graph->quantum);
    ok(attack(65, 3200, 1, S::Strict) == 65 && attack(65, 4300, 1, S::Strict) == 64,
       "Auto takes the queued strength only after a gap with all keys and sustain up");
    ok(attack(65, 4310, 1, S::Gentle) == 64, "reset waits for the next phrase too");
    node.kmag.pull.strength = S::Gentle;
    ok(attack(65, 4320, 1, S::Strict) == 65, "manual strength overrides learning");
    node.kmag.pull.strength = S::Auto;
    LOG.clear();
    play(*graph, 0, 128);
    const auto clips = ons(LOG);
    // the struck and released live 60 is still queued, then the clip's own note
    ok(clips.size() == 2 && clips[0].p == 60 && clips[1].p == 65, "clip playback uses the song's Auto default without a live input");
    for (const auto& take : {
             std::make_pair(R"("kmag":{"on":true,"mode":"chord","strength":"strict","source":"track","leader":"@push-chords"},)",
                            R"({"p":61,"s":0,"l":0.25,"kmPlayed":[61,60]})"),
             std::make_pair(R"("kmag":{"on":true,"mode":"chord","strength":"auto"},)",
                            R"({"p":65,"s":0,"l":0.25,"kmPlayed":[65,64]})")}) {
        auto g = load("", take.second, 128, chord, take.first);
        LOG.clear();
        play(*g, 0, FPB);
        const auto& original = g->nodes[0].notes.front();
        ok(LOG.size() == 2 && LOG[0].on && !LOG[1].on && LOG[0].p == original.pitch - 1 &&
           LOG[1].p == LOG[0].p, "a take recalls its heard pitch and release with Push idle or Auto at Gentle");
    }
    {
        auto g = load("", "", 128, chord, R"("kmag":{"on":true,"mode":"chord","strength":"auto"},)");
        auto& n = g->nodes[0];
        n.liveAttack(64, 0, 0, false, 0, 1, S::Strict);
        n.liveAttack(60, 0, 200, false, 0, 2, S::Strict);
        ok(n.liveAttack(62, 0, 400, false, 0, 1, S::Strict) == 60,
           "another player's attacks do not reverse the direction of a melody");
        for (int ms = 500; ms < 10000; ms += 500) n.liveAttack(60, 0, ms, false, 0, 2, S::Gentle);
        ok(n.liveAttack(65, 0, 10000, false, 0, 1, S::Gentle) == 65,
           "another player cannot postpone an idle input's learning reset");
        auto isolated = load("", "", 128, chord, R"("kmag":{"on":true,"mode":"chord","strength":"auto"},)");
        auto& melody = isolated->nodes[0];
        melody.liveAttack(60, 0, 0, false, 0, 2, S::Gentle);
        ok(melody.liveAttack(65, 0, 100, false, 0, 1, S::Firm) == 64,
           "another player's recent attack does not turn an isolated note into a passing note");
    }
}

int main() {
    inst::instrumentRegistry()["nrec"] = [] { return std::unique_ptr<inst::Instrument>(new Rec()); };
    dir = (std::filesystem::temp_directory_path() / "alnotefx").string(); std::filesystem::create_directories(dir);
    magnetWired();
    magnetToolkitSeam();
    magnetFollowerClock();
    magnetStopFullQueue();
    magnetIndexedChase();
    magnetDenseBlock();
    magnetHeldClips();
    magnetLeaderClips();
    magnetLoopOrder();
    magnetLearning();
    const std::string chord = N(60, 0, 1) + "," + N(64, 0, 1) + "," + N(67, 0, 1), chords = N(60, 0, 2) + "," + N(64, 0, 2) + "," + N(67, 0, 2) + "," + N(57, 2, 2) + "," + N(60, 2, 2);

    {
        auto g = load(fx("arp", "\"rate\":\"1/4\""), N(60, 0, 4));
        if (!g->nodes.empty() && g->nodes[0].noteBus) {
            BusNode& n = g->nodes[0];
            g->tmW = {0, 1, 2};
            g->tmB = {0, 1, 2.5};
            g->tmT = {90, 90, 150};
            const long from = 2 * (long)FPB;
            const long to = (long)FPB;
            g->songAt(from);
            const double bpm = g->ctx.bpm, beat0 = g->ctx.beat0;
            g->partSeam(n, from, 0, to, true, 1);
            ok(g->ctx.tempoMapped() && g->ctx.bpm == bpm && g->ctx.beat0 == beat0 && g->ctx.currentFrame == from,
                "note effects warming at a part seam preserve the caller's tempo and frame");
            g->placeNode(n, (size_t)to);
            ok(g->ctx.tempoMapped() && g->ctx.bpm == bpm && g->ctx.beat0 == beat0,
                "placing a track with note effects preserves the render tempo");
            g->ctx.tempoOff();
            RenderContext::bars() = nullptr;
        } else ok(false, "tempo test scene has a track with note effects");
    }

    // ---- Arpeggiator
    expect("arp up 1/16", ons(run(fx("arp", "\"style\":\"up\",\"rate\":\"1/16\""), chord, 2)), "60@0.000 64@0.250 67@0.500 60@0.750");
    expect("arp down 1/8", ons(run(fx("arp", "\"style\":\"down\",\"rate\":\"1/8\",\"oct\":2"), N(60, 0, 2) + "," + N(64, 0, 2), 3)), "76@0.000 72@0.500 64@1.000 60@1.500");
    expect("arp up-down (no repeat)", ons(run(fx("arp", "\"style\":\"updownx\""), N(60, 0, 1.5) + "," + N(64, 0, 1.5) + "," + N(67, 0, 1.5), 2)), "60@0.000 64@0.250 67@0.500 64@0.750 60@1.000 64@1.250");
    expect("arp converge", ons(run(fx("arp", "\"style\":\"conv\""), chord, 2)), "60@0.000 67@0.250 64@0.500 60@0.750");
    expect("arp diverge", ons(run(fx("arp", "\"style\":\"div\""), chord, 2)), "64@0.000 67@0.250 60@0.500 64@0.750");
    expect("arp chord style", ons(run(fx("arp", "\"style\":\"chord\",\"rate\":\"1/4\""), N(60, 0, 2) + "," + N(64, 0, 2), 3)), "60@0.000 64@0.000 60@1.000 64@1.000");
    expect("arp starts again on a new chord", ons(run(fx("arp", "\"rate\":\"1/4 dotted\""), chords, 4)), "60@0.000 64@1.500 57@3.000");
    expect("arp swing and transpose steps", ons(run(fx("arp", "\"swing\":50,\"len\":2,\"steps\":[{\"v\":0.8,\"tr\":0},{\"v\":0.8,\"tr\":12}]"), N(60, 0, 1), 2)), "60@0.000 72@0.313 60@0.500 72@0.813");
    expect("arp silent step", ons(run(fx("arp", "\"len\":2,\"steps\":[{\"v\":0.8,\"tr\":0},{\"v\":0,\"tr\":0}]"), chord, 2)), "60@0.000 67@0.500");
    { auto v = run(fx("arp", "\"gate\":50"), N(60, 0, 1), 2); ok(v.size() == 8 && std::labs(v[1].f - v[0].f - 3000) <= 1, "arp gate 50 % of a 1/16"); }
    for (const char* st : {"up", "down", "updown", "downup", "updownx", "conv", "div", "rand", "order", "chord", "thumb", "pinky"}) {
        const std::string f = fx("arp", "\"style\":\"" + std::string(st) + "\",\"oct\":2,\"gate\":150,\"swing\":30");
        auto a = run(f, chords, 5), b = ons(run(f, chords, 5, 1.1)), c = run(f, chords, 5, 0, 512);
        ok(balanced(a) && ons(a).size() >= 15, std::string("arp ") + st + ": every note ends");
        ok(same(ons(a, 1.1), b, 0), std::string("arp ") + st + ": a start at beat 1.1 plays the same"); ok(same(ons(a), ons(c), 1), std::string("arp ") + st + ": the same in blocks of 512");
    }

    // ---- MIDI Toolkit
    expect("toolkit transpose and scale", ons(run(fx("mutil", "\"trans\":1,\"scale\":\"major\",\"root\":0"), N(60, 0, 1) + "," + N(62, 1, 1) + "," + N(64, 2, 1), 4)), "60@0.000 62@1.000 65@2.000");
    expect("toolkit harmonies in the scale", ons(run(fx("mutil", "\"h1\":4,\"h2\":7,\"scale\":\"minor\",\"root\":0"), N(60, 0, 1), 2)), "60@0.000 63@0.000 67@0.000");
    expect("toolkit fold", ons(run(fx("mutil", "\"lo\":60,\"hi\":71"), N(48, 0, 1) + "," + N(75, 1, 1), 3)), "60@0.000 63@1.000");
    expect("toolkit drop", ons(run(fx("mutil", "\"lo\":60,\"hi\":71,\"rmode\":\"drop\""), N(48, 0, 1) + "," + N(65, 1, 1), 3)), "65@1.000");
    expect("toolkit strum", ons(run(fx("mutil", "\"h1\":4,\"h2\":7,\"strum\":125"), N(60, 0, 1), 3)), "60@0.000 64@0.250 67@0.500");
    { auto v = run(fx("mutil", "\"echo\":3,\"edel\":\"1/8\",\"efb\":50,\"etr\":12"), N(60, 0, .25), 4); expect("toolkit echo", ons(v), "60@0.000 72@0.500 84@1.000 96@1.500"); ok(balanced(v) && std::fabs(ons(v)[1].v - .4) < 1e-9, "toolkit echo: softer, and every note ends"); }
    { auto v = run(fx("mutil", "\"vfix\":127"), N(60, 0, 1, .3), 2); ok(ons(v).size() == 1 && ons(v)[0].v == 1, "toolkit fixed velocity"); }
    ok(ons(run(fx("mutil", "\"chance\":0"), chords, 5)).empty(), "toolkit probability 0 %: silent");
    { std::string many; for (int i = 0; i < 200; i++) many += (i ? "," : "") + N(60 + i % 12, i * .05, .05); const auto n = ons(run(fx("mutil", "\"chance\":50"), many, 11)).size(); ok(n > 70 && n < 130, "toolkit probability 50 %: " + std::to_string(n) + " of 200"); }
    { const std::string f = fx("mutil", "\"hum\":30,\"humlen\":40,\"vrnd\":20,\"echo\":4,\"etr\":2,\"h1\":3,\"chance\":80"); auto a = run(f, chords, 8), b = run(f, chords, 8, 1.3); ok(balanced(a), "toolkit humanize: every note ends"); ok(same(ons(a, 1.3), ons(b, 1.3), 0), "toolkit: a start at beat 1.3 plays the same echoes"); }

    // ---- Bouncy Notes
    { auto v = run(fx("bnotes", "\"fric\":20"), N(60, 0, 1), 24); auto o = ons(v); bool sooner = o.size() > 6, softer = sooner;
      for (size_t i = 2; i < o.size(); i++) { sooner &= o[i].f - o[i - 1].f < o[i - 1].f - o[i - 2].f; softer &= o[i].v < o[i - 1].v; }
      ok(sooner && softer && balanced(v), "bouncy: " + std::to_string(o.size()) + " bounces, each sooner and softer"); }
    expect("bouncy in rhythm, steady, up the scale", ons(run(fx("bnotes", "\"sync\":\"1/8\",\"bmode\":\"steady\",\"life\":1.1,\"walk\":\"up\",\"scale\":\"major\""), N(60, 0, 1), 6)), "60@0.000 62@0.500 64@1.000 65@1.500 67@2.000");
    expect("bouncy thru off by text", ons(run(fx("bnotes", "\"thru\":\"0\",\"auto\":\"0\",\"sync\":\"1/4\",\"bmode\":\"steady\",\"life\":0.6"), N(60, 0, 4), 6)), "60@0.000 60@1.000");
    ok(ons(run(fx("bnotes", "\"auto\":\"1\",\"ivl\":\"1/4\",\"sync\":\"1/4\",\"bmode\":\"steady\",\"life\":0.2"), N(60, 0, 4), 8)).size() == 4, "bouncy auto: a ball every beat while the key is down");
    { const std::string f = fx("bnotes", "\"rdir\":80,\"rlen\":50,\"harm\":\"triad\",\"scale\":\"dorian\",\"auto\":true,\"ivl\":\"1/2\",\"voices\":16,\"quant\":\"1/16\",\"pg0\":\"1\",\"pg1\":\"4\""); auto a = run(f, chords, 30), b = run(f, chords, 30, 3.3), c = run(f, chords, 30, 0, 512);
      ok(balanced(a) && ons(a).size() > 40, "bouncy everything on: every note ends"); ok(same(ons(a, 3.4), ons(b, 3.4), 1), "bouncy: a start at beat 3.3 plays the same bounces"); ok(same(ons(a), ons(c), 1), "bouncy: the same in blocks of 512"); }


    // ---- the note effects of 23 Dec 2026 (dev_notefx2.h)
    const std::string one = N(60, 0, 1), up3 = N(67, 0, 1) + "," + N(60, 0, 1) + "," + N(64, 0, 1);
    expect("note delay by a note value", ons(run(fx("ndelay", "\"sync\":\"1/8\""), one + "," + N(62, 1, 1), 4)), "60@0.500 62@1.500");
    { auto v = run(fx("ndelay", "\"ms\":250"), one, 4); expect("note delay in ms", ons(v), "60@0.500"); ok(balanced(v) && v.size() == 2 && std::labs(v[1].f - v[0].f - 24000) <= 2, "note delay keeps the length"); }
    { auto v = run(fx("nlen", "\"sync\":\"1/16\""), N(60, 0, 2), 4); ok(v.size() == 2 && std::labs(v[1].f - v[0].f - 6000) <= 1, "note length: a long note becomes a 1/16"); }
    { auto v = run(fx("nlen", "\"ms\":100,\"trig\":\"release\",\"vel\":127"), one, 4); expect("note length from the release", ons(v), "60@1.000"); ok(balanced(v) && ons(v)[0].v == 1, "note length: fixed velocity, and it ends"); }
    { auto v = run(fx("nlatch", ""), N(60, 0, .5) + "," + N(64, 0, .5) + "," + N(62, 2, .5), 4); std::string s; for (auto& x : v) { char b[40]; snprintf(b, sizeof b, "%s%d@%.3f ", x.on ? "+" : "-", x.p, x.f / FPB); s += b; }
      ok(s == "+60@0.000 +64@0.000 +62@2.000 -60@2.000 -64@2.000 " || s == "+60@0.000 +64@0.000 -60@2.000 -64@2.000 +62@2.000 ", "latch hold: the chord rings until the next note: " + s); }
    { auto v = run(fx("nlatch", "\"mode\":\"toggle\""), N(60, 0, .25) + "," + N(60, 2, .25), 4); ok(v.size() == 2 && v[0].on && !v[1].on && std::labs(v[1].f - 48000) <= 1, "latch toggle: the same key again ends it"); }
    expect("strum up", ons(run(fx("nstrum", "\"ms\":125"), up3, 3)), "60@0.000 64@0.250 67@0.500");
    expect("strum down by a note value", ons(run(fx("nstrum", "\"sync\":\"1/16\",\"dir\":\"down\""), up3, 3)), "67@0.000 64@0.250 60@0.500");
    expect("strum to and fro", ons(run(fx("nstrum", "\"ms\":125,\"dir\":\"alt\""), up3 + "," + N(60, 2, 1) + "," + N(64, 2, 1), 4)), "60@0.000 64@0.250 67@0.500 64@2.000 60@2.250");
    { auto v = run(fx("nstrum", "\"ms\":125,\"tilt\":100"), up3, 3); auto o = ons(v); ok(balanced(v) && o.size() == 3 && o[0].v < o[1].v && o[1].v < o[2].v, "strum tilt: later notes harder, every note ends"); }
    expect("quantize to the next 1/8", ons(run(fx("nquant", "\"grid\":\"1/8\",\"forg\":0"), N(60, .1, .3) + "," + N(62, 1, .3) + "," + N(64, 1.3, .3), 4)), "60@0.500 62@1.000 64@1.500");
    expect("quantize half way, a hair late is left", ons(run(fx("nquant", "\"grid\":\"1/4\",\"amt\":50,\"forg\":10"), N(60, .5, .25) + "," + N(62, 1.05, .25), 4)), "60@0.750 62@1.050");
    expect("quantize with swing", ons(run(fx("nquant", "\"grid\":\"1/8\",\"swing\":50,\"forg\":0"), N(60, .3, .2) + "," + N(62, .9, .2), 4)), "60@0.625 62@1.000");
    { auto o = ons(run(fx("nvel", "\"olo\":64,\"ohi\":127"), N(60, 0, .5, 1.0 / 127) + "," + N(62, 1, .5, 1), 3)); ok(o.size() == 2 && std::fabs(o[0].v - 64.0 / 127) < 1e-6 && o[1].v == 1, "velocity: the range out"); }
    { auto o = ons(run(fx("nvel", "\"drive\":100"), N(60, 0, .5, .5), 3)), q = ons(run(fx("nvel", "\"drive\":-100"), N(60, 0, .5, .5), 3)); ok(o.size() == 1 && q.size() == 1 && o[0].v > .8 && q[0].v < .1, "velocity: the curve bends up and down"); }
    expect("velocity gate: only hard notes", ons(run(fx("nvel", "\"lo\":100,\"mode\":\"gate\""), N(60, 0, .5, .5) + "," + N(62, 1, .5, .9), 3)), "62@1.000");
    expect("note filter keeps a key range", ons(run(fx("nfilt", "\"lo\":60,\"hi\":64"), N(48, 0, .5) + "," + N(62, 1, .5) + "," + N(72, 2, .5), 4)), "62@1.000");
    expect("note filter removes soft notes' range", ons(run(fx("nfilt", "\"vhi\":60,\"mode\":\"remove\""), N(60, 0, .5, .3) + "," + N(62, 1, .5, .9), 3)), "62@1.000");
    expect("note filter plays one picked note", ons(run(fx("nfilt", "\"scale\":\"own\",\"notes\":256"), N(56, 0, .5) + "," + N(62, 1, .5) + "," + N(68, 2, .5), 4)), "56@0.000 68@2.000");
    expect("note filter keeps a scale from its root", ons(run(fx("nfilt", "\"scale\":\"major\",\"root\":2"), N(60, 0, .5) + "," + N(61, 1, .5), 3)), "61@1.000");
    expect("note filter moves a blocked note to the nearest one, the lower first", ons(run(fx("nfilt", "\"scale\":\"major\",\"out\":\"move\""), N(61, 0, .5) + "," + N(66, 1, .5), 3)), "60@0.000 65@1.000");
    { auto v = run(fx("nmono", ""), N(60, 0, 2) + "," + N(64, .5, .5), 4); std::string s; for (auto& x : v) { char b[40]; snprintf(b, sizeof b, "%s%d@%.3f ", x.on ? "+" : "-", x.p, x.f / FPB); s += b; }
      ok(balanced(v) && (s == "+60@0.000 +64@0.500 -60@0.500 +60@1.000 -64@1.000 -60@2.000 " || s == "+60@0.000 +64@0.500 -60@0.500 -64@1.000 +60@1.000 -60@2.000 "), "mono last: the new key takes over, the old one comes back: " + s); }
    expect("mono lowest", ons(run(fx("nmono", "\"prio\":\"low\",\"back\":false"), N(60, 0, 2) + "," + N(64, .5, .5) + "," + N(55, 1, .5), 4)), "60@0.000 55@1.000");
    { std::string many; for (int i = 0; i < 100; i++) many += (i ? "," : "") + N(60, i * .1, .05); auto a = run(fx("nrand", "\"chance\":50,\"range\":7,\"scale\":\"minor\",\"root\":0"), many, 11), b = run(fx("nrand", "\"chance\":50,\"range\":7,\"scale\":\"minor\",\"root\":0"), many, 11, 2.05);
      int moved = 0; bool in = true; for (auto& x : ons(a)) { moved += x.p != 60; in &= midi::inScale(x.p, 0x5AD, 0) && std::abs(x.p - 60) <= 8; }
      ok(balanced(a) && in && moved > 25 && moved < 75, "randomize: " + std::to_string(moved) + " of 100 moved, all in the scale"); ok(same(ons(a, 2.1), ons(b, 2.1), 0), "randomize: a start in the middle makes the same choices"); }
    expect("randomize only up", ons(run(fx("nrand", "\"chance\":100,\"range\":1,\"dir\":\"up\""), one, 2)), "61@0.000");
    expect("note repeats while the key is down", ons(run(fx("nrep", "\"rate\":\"1/8\""), N(60, 0, 2), 4)), "60@0.000 60@0.500 60@1.000 60@1.500");
    { auto v = run(fx("nrep", "\"rate\":\"1/16\",\"count\":3,\"decay\":50"), N(60, 0, 2), 4); auto o = ons(v); expect("note repeats: a burst of three", o, "60@0.000 60@0.250 60@0.500"); ok(balanced(v) && std::fabs(o[1].v - .4) < 1e-9 && std::fabs(o[2].v - .2) < 1e-9, "note repeats: each softer, every note ends"); }
    expect("note repeats: Euclid 3 of 8", ons(run(fx("nrep", "\"rate\":\"1/16\",\"pat\":\"euclid\",\"steps\":8,\"fills\":3"), N(60, 0, 2), 4)), "60@0.000 60@0.750 60@1.500");
    expect("accent on the beat", ons(run(fx("nacc", "\"cycle\":\"1/4\",\"depth\":100"), N(60, 0, .2) + "," + N(62, .5, .2), 2)), "60@0.000 62@0.500");
    { auto o = ons(run(fx("nacc", "\"cycle\":\"1/4\",\"depth\":50"), N(60, 0, .2) + "," + N(62, .5, .2) + "," + N(64, 1, .2), 2)); ok(o.size() == 3 && std::fabs(o[0].v - .8) < 1e-9 && std::fabs(o[1].v - .4) < 1e-9 && std::fabs(o[2].v - .8) < 1e-9, "accent: the off-beat is softer"); }
    for (const char* ty : {"ndelay", "nlen", "nlatch", "nstrum", "nquant", "nvel", "nfilt", "nmono", "nrand", "nrep", "nacc"}) {
        const std::string f = fx(ty, ty == std::string("nlatch") ? "\"mode\":\"toggle\"" : ""), song = chords + "," + N(60, 4, .5) + "," + N(64, 4, .5) + "," + N(67, 4.5, .5) + "," + N(57, 5, 1) + "," + N(60, 5, 1);
        auto a = run(f, song, 8), c2 = run(f, song, 8, 0, 512);
        ok(balanced(a) && !ons(a).empty(), std::string(ty) + ": every note ends"); ok(same(ons(a), ons(c2), 1), std::string(ty) + ": the same in blocks of 512");
        auto g = load(f, ""); g->liveOnly = true; LOG.clear(); BusNode& n = g->nodes[0]; n.nOn(0, 60, .8, -1, 128, 48000); n.nOn(0, 64, .8, -1, 128, 48000); play(*g, 0, 12800); n.nOff(0, 60, 128); n.nOff(0, 64, 128); play(*g, 12800, 25600);
        n.nOn(0, 60, .8, -1, 128, 48000); n.nOn(0, 64, .8, -1, 128, 48000); play(*g, 25600, 38400); n.nOff(0, 60, 128); n.nOff(0, 64, 128); play(*g, 38400, 96000);
        ok(!ons(LOG).empty() && balanced(LOG) && !n.noteFxBusy(), std::string(ty) + ": live keys play and end");
    }
    expect("a strummed chord, then repeated", ons(run(fx("chord", "\"notes\":[0,7]") + "," + fx("nstrum", "\"ms\":250") + "," + fx("nlen", "\"sync\":\"1/16\""), N(60, 0, 2), 3)), "60@0.000 67@0.500");

    // ---- part 2 (dev_notefx3.h): Harmonize, Step Sequencer, Bend, Note LFO
    {   const std::string lane = "\"hcl\":\"0,4,145;4,4,529\"";   // C major (C E G), then A minor (A C E)
        expect("harmonize: notes move to the chord", ons(run(fx("nharm", lane), N(62, 0, .5) + "," + N(65, 1, .5) + "," + N(62, 4, .5) + "," + N(67, 5, .5) + "," + N(61, 9, .5), 10)), "60@0.000 64@1.000 60@4.000 69@5.000 61@9.000");
        expect("harmonize: only up, only down", ons(run(fx("nharm", lane + ",\"snap\":\"up\"") , N(62, 0, .5), 2)), "64@0.000");
        expect("harmonize down", ons(run(fx("nharm", lane + ",\"snap\":\"down\""), N(63, 0, .5), 2)), "60@0.000");
        { auto v = run(fx("nharm", lane + ",\"add\":2"), N(60, 0, 1), 3); auto o = ons(v); expect("harmonize: two more chord notes above", o, "60@0.000 64@0.000 67@0.000"); ok(balanced(v) && std::fabs(o[1].v - .64) < 1e-9, "harmonize: the added notes are softer, all end"); }
        { auto v = run(fx("nharm", lane + ",\"add\":1"), N(67, 2, 4), 8); std::string t; for (auto& x : v) { char b[40]; snprintf(b, sizeof b, "%s%d@%.3f ", x.on ? "+" : "-", x.p, x.f / FPB); t += b; }
          ok(balanced(v) && t == "+67@2.000 +72@2.000 -67@4.000 +69@4.000 -69@6.000 -72@6.000 ", "harmonize: a held note moves on when the chord changes: " + t); }
        expect("harmonize: follow off, the note stays", ons(run(fx("nharm", lane + ",\"follow\":false"), N(67, 2, 4), 8)), "67@2.000");
        { auto b = run(fx("nharm", lane + ",\"add\":1"), N(67, 2, 4), 8, 1.5); std::string t; for (auto& x : b) { char q[40]; snprintf(q, sizeof q, "%s%d@%.3f ", x.on ? "+" : "-", x.p, x.f / FPB); t += q; }
          ok(t == "+67@2.000 +72@2.000 -67@4.000 +69@4.000 -69@6.000 -72@6.000 ", "harmonize: the same after a start in the middle: " + t); }
        expect("harmonize: no chord lane, nothing changes", ons(run(fx("nharm", ""), N(61, 0, .5), 2)), "61@0.000");
    }
    expect("step sequencer: a held key plays the row", ons(run(fx("nseq", "\"rate\":\"1/8\",\"steps\":4,\"n1\":0,\"n2\":3,\"n3\":7,\"n4\":12"), N(60, 0, 2.4), 4)), "60@0.000 63@0.500 67@1.000 72@1.500 60@2.000");
    expect("step sequencer: a step at level 0 rests", ons(run(fx("nseq", "\"rate\":\"1/8\",\"steps\":4,\"n2\":3,\"v2\":0,\"n3\":7,\"n4\":0"), N(60, 0, 1.9), 4)), "60@0.000 67@1.000 60@1.500");
    expect("step sequencer backward", ons(run(fx("nseq", "\"rate\":\"1/8\",\"steps\":3,\"n1\":0,\"n2\":2,\"n3\":4,\"dir\":\"back\""), N(60, 0, 1.4), 4)), "64@0.000 62@0.500 60@1.000");
    expect("step sequencer to and fro", ons(run(fx("nseq", "\"rate\":\"1/8\",\"steps\":3,\"n1\":0,\"n2\":2,\"n3\":4,\"dir\":\"pend\""), N(60, 0, 2.9), 4)), "60@0.000 62@0.500 64@1.000 62@1.500 60@2.000 62@2.500");
    expect("step sequencer in a scale", ons(run(fx("nseq", "\"rate\":\"1/8\",\"steps\":2,\"n1\":1,\"n2\":6,\"scale\":\"major\",\"root\":0"), N(60, 0, .9), 2)), "60@0.000 65@0.500");
    { auto a = run(fx("nseq", "\"rate\":\"1/16\",\"steps\":5,\"n2\":3,\"n3\":7,\"n4\":10,\"n5\":12,\"dir\":\"rand\",\"swing\":40"), N(60, 0, 8), 9), b = run(fx("nseq", "\"rate\":\"1/16\",\"steps\":5,\"n2\":3,\"n3\":7,\"n4\":10,\"n5\":12,\"dir\":\"rand\",\"swing\":40"), N(60, 0, 8), 9, 3.1);
      ok(balanced(a) && ons(a).size() == 32 && same(ons(a, 3.2), ons(b, 3.2), 1), "step sequencer by chance: the same steps after a start in the middle"); }
    {   CTL.clear(); auto v = run(fx("nbend", "\"from\":-12,\"ms\":250,\"curve\":\"line\""), N(60, 1, 1), 3);
        expect("bend: the note itself is as played", ons(v), "60@1.000");
        bool rise = !CTL.empty(), kinds = true; double first = 0, last = 0; long firstF = 0, lastNon0 = 0; for (size_t i = 0; i < CTL.size(); i++) { kinds &= CTL[i].kind == 4; if (i == 0) { first = CTL[i].v; firstF = CTL[i].f; } if (i && CTL[i].v < CTL[i - 1].v - 1e-9) rise = false; if (CTL[i].v != 0) lastNon0 = CTL[i].f; last = CTL[i].v; }
        ok(rise && kinds && std::fabs(first + 12) < 1e-9 && std::labs(firstF - 24000) <= 128 && last == 0 && std::labs(lastNon0 - 36000) <= 256, "bend: from an octave below up to the pitch in 250 ms, then back at 0 (" + std::to_string(CTL.size()) + " values)");
        CTL.clear(); run(fx("nbend", "\"mode\":\"glide\",\"ms\":100"), N(60, 0, 1) + "," + N(67, 1, 1), 3);
        ok(!CTL.empty() && std::fabs(CTL[0].v + 7) < 1e-9 && std::labs(CTL[0].f - 24000) <= 128 && CTL.back().v == 0, "bend as a glide: the second note comes in from the first");
        CTL.clear(); run(fx("nbend", "\"when\":\"legato\",\"from\":-5,\"ms\":100"), N(60, 0, 1) + "," + N(67, 2, 2) + "," + N(69, 3, .5), 5);
        ok(!CTL.empty() && std::labs(CTL[0].f - 72000) <= 128 && std::fabs(CTL[0].v + 5) < 1e-9, "bend only on tied notes: the first two stay straight");
        CTL.clear(); run(fx("nbend", "\"from\":-12,\"ms\":250") + "," + fx("ndelay", "\"ms\":0") , N(60, 0, 1), 2); ok(!CTL.empty() && std::fabs(CTL[0].v + 12) < 1e-9, "a bend passes through a device after it");
        CTL.clear(); { auto g = load(fx("nbend", "\"from\":-12,\"ms\":2000"), N(60, 0, 1)); LOG.clear(); play(*g, 0, 12800); JValue s; std::string e; parseJson("{\"from\":-12,\"ms\":2000}", s, e); g->nodes[0].chain->slot(0).on = false; play(*g, 12800, 14080); }
        ok(!CTL.empty() && CTL.back().v == 0, "a bend that is switched off leaves the pitch at 0");
    }
    // the notes' own glides (nex.ps, the note editor): every point is reached, straight between them or eased into one with a third value
    {   auto lane = [](const std::string& ps) {
            const std::string n = "{\"p\":60,\"s\":0,\"l\":2,\"v\":0.8,\"nex\":{\"ps\":" + ps + "}}";
            auto g = load("", n); std::map<long, double> v;
            if (!g->nodes.empty() && !g->nodes[0].nx.empty()) for (auto& e : g->nodes[0].nx[0].notes) if (e.on == 2 && e.ctl == 4) v[e.frame] = e.vel;
            return v; };
        auto at = [](const std::map<long, double>& v, double beat) { auto i = v.lower_bound(std::lround(beat * FPB)); return i == v.end() ? 99.0 : i->second; };
        auto v = lane("[[0,-2],[0.1,0],[0.3,0],[0.4,4],[0.5,4],[0.75,-3],[1,7]]");
        ok(std::fabs(at(v, 0) + 2) < .02 && std::fabs(at(v, .2)) < .03 && std::fabs(at(v, .5)) < .02 && std::fabs(at(v, .8) - 4) < .06 && std::fabs(at(v, .9) - 4) < .02 && std::fabs(at(v, 1.5) + 3) < .06 && std::fabs(at(v, 2) - 7) < .02, "a note's glide passes all its points");
        ok(std::fabs(at(v, .7) - 2) < .06, "straight between two points");
        auto s = lane("[[0,0],[0.5,0],[1,8,1]]");
        ok(std::fabs(at(s, 1.5) - 4) < .06 && std::fabs(at(s, 1.25) - 8 * .15625) < .06 && std::fabs(at(s, 2) - 8) < .02, "eased into a point with a third value"); }
    {   CTL.clear(); run(fx("nlfo", "\"hz\":5,\"depth\":100"), N(60, 0, 1), 6);
        double mx = 0, mn = 0; bool k = !CTL.empty(); for (auto& c : CTL) { k &= c.kind == 4; mx = std::max(mx, c.v); mn = std::min(mn, c.v); }
        ok(k && mx > 1.9 && mx <= 2.0 + 1e-9 && mn < -1.9 && CTL.back().v == 0, "note lfo on the pitch: two semitones each way while the note sounds, then 0");
        CTL.clear(); run(fx("nlfo", "\"to\":\"wheel\",\"sync\":\"1/4\",\"shape\":\"up\",\"depth\":50,\"delay\":250,\"fade\":250"), N(60, 0, 2), 3);
        bool w = !CTL.empty(); double atQ = -1, at1 = -1, top = 0; for (auto& c : CTL) { w &= c.kind == 1 && c.num == 1 && c.v >= 0; if (c.f <= 6000) atQ = std::max(atQ, c.v); if (c.f >= 47000 && c.f < 47900) at1 = c.v; top = std::max(top, c.v); }
        ok(w && atQ == 0 && top <= .5 + 1e-9 && at1 > .45, "note lfo on the wheel: waits, fades in, a ramp in time, never over its depth");
        CTL.clear(); auto a = run(fx("nlfo", "\"to\":\"press\",\"shape\":\"rand\",\"sync\":\"1/8\",\"start\":\"free\""), N(60, 0, 4), 4); auto c1 = CTL; CTL.clear(); run(fx("nlfo", "\"to\":\"press\",\"shape\":\"rand\",\"sync\":\"1/8\",\"start\":\"free\""), N(60, 0, 4), 4, 2); 
        bool eq = !CTL.empty(); for (auto& c : CTL) { bool f = false; for (auto& d : c1) if (d.f == c.f) { f = true; eq &= std::fabs(d.v - c.v) < 1e-12 && d.kind == 3; } eq &= f; }
        ok(eq, "note lfo by chance on the song's beat: the same steps after a start in the middle");
    }
    {   // Tide Notes
        const std::string sea = "\"rate\":\"1/16\",\"sync\":\"1 bar\",\"psync\":\"2 bars\",\"floats\":8,\"most\":2,\"kp\":2741";
        const auto a = ons(run(fx("ntide", sea), N(60, 0, 15.9), 17)); bool key = !a.empty(); int lo = 127, hi = 0; double soft = 1, loud = 0;
        for (auto& x : a) { key &= (2741 >> (x.p % 12)) & 1; lo = std::min(lo, x.p); hi = std::max(hi, x.p); soft = std::min(soft, x.v); loud = std::max(loud, x.v); }
        ok(a.size() > 20 && key && hi - lo >= 7, "tide notes: a held key becomes a melody in C major (" + std::to_string(a.size()) + " notes, " + std::to_string(lo) + " to " + std::to_string(hi) + ")");
        ok(loud - soft > .08, "tide notes: higher water plays louder");
        std::vector<Got> b1, b2; for (auto& x : a) { if (x.f < 8 * FPB) b1.push_back(x); else if (x.f < 16 * FPB) { Got y = x; y.f -= (long)(8 * FPB); b2.push_back(y); } }
        ok(same(b1, b2, 2), "tide notes: after both waves are round, the same notes again");
        const auto all = run(fx("ntide", sea + ",\"hold\":0"), N(60, 0, 15.9), 17), small = run(fx("ntide", sea), N(60, 0, 15.9), 17, 0, 32);
        ok(balanced(all) && same(ons(small), a, 2), "tide notes: every note ends, and blocks of 32 play the same");
        ok(same(ons(run(fx("ntide", sea), N(60, 0, 15.9), 17, 6), 6.5), ons(run(fx("ntide", sea), N(60, 0, 15.9), 17), 6.5), 2), "tide notes: a start in the middle plays the same notes");
        ok(ons(run(fx("ntide", sea), "", 8)).empty() && ons(run(fx("ntide", sea + ",\"alone\":true"), "", 8)).size() > 10, "tide notes: silent without a key, unless it plays by itself");
        const auto dry = ons(run(fx("ntide", sea + ",\"level\":-100"), N(60, 0, 15.9), 16)), wet = ons(run(fx("ntide", sea + ",\"level\":-100,\"stones\":100,\"calm\":4"), N(60, 0, 15.9), 16));
        ok(dry.empty() && !wet.empty(), "tide notes: a key's stone wakes calm water (" + std::to_string(wet.size()) + " notes)");
        const auto ch = ons(run(fx("ntide", sea + ",\"src\":\"chords\",\"tl\":[0,145,8,548]"), N(60, 0, 15.9), 16)); bool c1 = true, c2 = true;
        for (auto& x : ch) (x.f < 8 * FPB - 4 ? c1 : c2) &= ((x.f < 8 * FPB - 4 ? 145 : 548) >> (x.p % 12)) & 1;
        ok(c1 && c2 && !ch.empty(), "tide notes: they follow the chord lane");
        const auto held = ons(run(fx("ntide", sea + ",\"src\":\"held\""), N(60, 0, 7.9) + "," + N(63, 0, 7.9) + "," + N(67, 0, 7.9), 8)); bool in = !held.empty();
        for (auto& x : held) in &= x.p % 12 == 0 || x.p % 12 == 3 || x.p % 12 == 7;
        ok(in, "tide notes: on held notes, only those, in every octave");
    }
    for (const char* ty : {"nharm", "nseq", "nbend", "nlfo"}) {
        const std::string f = fx(ty, ty == std::string("nharm") ? "\"hcl\":\"0,8,145;8,8,529\",\"add\":2" : ""), song = chords + "," + N(60, 4, .5) + "," + N(64, 4, .5) + "," + N(67, 4.5, .5) + "," + N(57, 5, 1) + "," + N(60, 5, 1);
        auto a = run(f, song, 8), c2 = run(f, song, 8, 0, 512);
        ok(balanced(a) && !ons(a).empty(), std::string(ty) + ": every note ends"); ok(same(ons(a), ons(c2), 1), std::string(ty) + ": the same in blocks of 512");
        auto g = load(f, ""); g->liveOnly = true; LOG.clear(); BusNode& n = g->nodes[0]; n.nOn(0, 60, .8, -1, 128, 48000); n.nOn(0, 64, .8, -1, 128, 48000); play(*g, 0, 12800); n.nOff(0, 60, 128); n.nOff(0, 64, 128); play(*g, 12800, 25600);
        n.nOn(0, 60, .8, -1, 128, 48000); n.nOn(0, 64, .8, -1, 128, 48000); play(*g, 25600, 38400); n.nOff(0, 60, 128); n.nOff(0, 64, 128); play(*g, 38400, 140000);
        ok(!ons(LOG).empty() && balanced(LOG) && !n.noteFxBusy(), std::string(ty) + ": live keys play and end");
    }

    // ---- the chain's order
    const std::string ch = fx("chord", "\"notes\":[0,4,7]"), ar = fx("arp", "\"style\":\"up\"");
    expect("chord before arp: the chord is arpeggiated", ons(run(ch + "," + ar, N(60, 0, 1), 2)), "60@0.000 64@0.250 67@0.500 60@0.750");
    expect("arp before chord: every step is a chord", ons(run(ar + "," + ch, N(60, 0, .5), 2)), "60@0.000 64@0.000 67@0.000 60@0.250 64@0.250 67@0.250");
    expect("the chord alone, as before", ons(run(ch, N(60, 0, .5), 2)), "60@0.000 64@0.000 67@0.000");
    expect("a device that is off changes nothing", ons(run("{\"id\":\"x\",\"type\":\"arp\",\"on\":false,\"p\":{}}", N(60, 0, 1), 2)), "60@0.000");

    // ---- live keys: the song stands, then keys over a playing song, a live setting
    { auto g = load(ar, ""); g->liveOnly = true; LOG.clear(); play(*g, 0, 12800);
      BusNode& n = g->nodes[0]; n.nOn(0, 60, .8, -1, 128, 48000); n.nOn(0, 64, .8, -1, 128, 48000); play(*g, 12800, 12800 + 23040); n.nOff(0, 60, 128); n.nOff(0, 64, 128); play(*g, 35840, 60000);
      auto o = ons(LOG); ok(o.size() == 4 && o[0].f - 12800 < 4 && std::labs(o[1].f - o[0].f - 6000) <= 1 && o[0].p == 60 && o[1].p == 64, "live arp while the song stands: starts at the key, then in time: " + line(LOG)); ok(balanced(LOG) && !n.noteFxBusy(), "live arp ends with the keys"); }
    { auto g = load(ar, ""); LOG.clear(); play(*g, 0, 1280); BusNode& n = g->nodes[0]; n.nOn(0, 60, .8, -1, 128, 48000); play(*g, 1280, 24000);
      auto o = ons(LOG); ok(!o.empty() && std::labs(o[0].f - 6000) <= 1, "live arp while the song plays: on the song's grid");
      JValue s; std::string e; parseJson("{\"rate\":\"1/8\"}", s, e); LOG.clear(); n.chain->slot(0).dev->proc().set(s); play(*g, 24064, 72000); o = ons(LOG); ok(o.size() >= 3 && std::labs(o[1].f - o[0].f - 12000) <= 1, "a new rate acts at once"); }
    { auto g = load(fx("mutil", "\"echo\":2,\"edel\":\"1/4\""), ""); g->liveOnly = true; LOG.clear(); BusNode& n = g->nodes[0]; n.nOn(0, 60, .8, -1, 128, 48000); play(*g, 0, 2400); n.nOff(0, 60, 128); play(*g, 2400, 4800); ok(n.noteFxBusy(), "live echo: still busy after the key"); play(*g, 4800, 96000); ok(ons(LOG).size() == 3 && balanced(LOG) && !n.noteFxBusy(), "live echo: plays on after the key, then ends"); }
    { auto g = load(ar + "," + fx("mutil", "\"echo\":8,\"efb\":100,\"edel\":\"1/16\",\"etr\":1") + "," + fx("bnotes", "\"auto\":true,\"ivl\":\"1/16\",\"voices\":16,\"harm\":\"7th\""), chords); LOG.clear();
      const auto t0 = std::chrono::steady_clock::now(); play(*g, 0, 960000); const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); printf("     the heaviest chain: %.2f %% of real time, %zu notes\n", s / 20 * 100, LOG.size());
      const auto t1 = std::chrono::steady_clock::now(); g->seek(190000); const double k = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count(); printf("     its jump: %.2f ms\n", k * 1000); ok(balanced(LOG) || LOG.size() > 100, "all three together stay within their limits"); }
    // ---- sidechain: a muted track still drives a device that listens before its fader
    { auto level = [&](const char* sc) { const std::string f = dir + "/k.json"; std::ofstream o(f);
        o << "{\"sr\":48000,\"bpm\":120,\"quantum\":128,\"nodes\":[{\"id\":\"k\",\"kind\":\"audio\",\"vol\":0,\"fx\":[]},{\"id\":\"b\",\"kind\":\"audio\",\"vol\":1,\"fx\":[{\"id\":\"c\",\"type\":\"comp\",\"on\":true,\"p\":{\"thr\":-40,\"ratio\":20,\"att\":1,\"rel\":50" << sc << "}}]}],\"inputs\":{\"@master\":[{\"from\":\"k\"},{\"from\":\"b\"}]}}"; o.close();
        BusGraph g; size_t fr = 0; std::string err; SceneOpts so; so.quantum = 128; so.lenient = true; if (!loadScene(f, g, fr, {}, err, so)) { printf("%s\n", err.c_str()); return -1.0; }
        for (int i = 0; i < 2; i++) { BusNode& n = g.nodes[(size_t)i]; n.hasSrc = true; n.srcMono = false; n.srcL.resize(48000); for (size_t j = 0; j < 48000; j++) n.srcL[j] = (float)((i ? .005 : .8) * std::sin(j * .05)); n.srcR = n.srcL; }
        std::vector<float> l(48000), r(48000); if (!g.prepare(err)) return -1.0; g.render(48000, l.data(), r.data()); double e = 0; for (size_t j = 24000; j < 48000; j++) e = std::max(e, (double)std::fabs(l[j])); return e; };
      const double own = level(""), post = level(",\"sc\":{\"src\":\"k\"}"), pre = level(",\"sc\":{\"src\":\"k\",\"tap\":\"fx\"}"); printf("     levels: own %.5f, after the fader %.5f, before it %.5f\n", own, post, pre);
      ok(own > 0 && std::fabs(post - own) < own * .2 && pre < own * .3, "sidechain before the fader: a muted kick still ducks"); }
    // ---- the Canon (core/dev_canon.h). A phrase of 2 beats, C D E G in eighths, played three times one after the other
    {
        const std::string cn = "\"cn\":{\"ph\":[[2, 0,0.5,60,0.8, 0.5,0.5,62,0.8, 1,0.5,64,0.8, 1.5,0.5,67,0.8]],\"sg\":[0,6,0]},", no = "\"thru\":\"0\",", key = "\"src\":\"song\",\"kp\":2741,\"kr\":0,";
        auto can = [&](const std::string& q, double b, double from = 0, int Q = 128) { return run(fx("ncan", cn + no + q), "", b, from, Q); };
        expect("canon: half as fast, an octave down", ons(can("\"on2\":\"1\",\"sp2\":\"1/2\",\"up2\":-12", 4.9)), "48@0.000 50@1.000 52@2.000 55@3.000 48@4.000");
        expect("canon: a slow head goes on through the repeats and stops with them", ons(can("\"on2\":\"1\",\"sp2\":\"1/4\"", 8)), "60@0.000 62@2.000 64@4.000");
        expect("canon: backward, twice as fast", ons(can("\"on2\":\"1\",\"sp2\":\"2\",\"dir2\":\"back\"", 1.2)), "67@0.000 64@0.250 62@0.500 60@0.750 67@1.000");
        expect("canon: to and fro", ons(can("\"on2\":\"1\",\"dir2\":\"pend\"", 4.9)), "60@0.000 62@0.500 64@1.000 67@1.500 67@2.000 64@2.500 62@3.000 60@3.500 60@4.000 62@4.500");
        expect("canon: a round, the voice that starts later ends later", ons(can("\"on2\":\"1\",\"wait2\":\"1/2\"", 12)), "60@2.000 62@2.500 64@3.000 67@3.500 60@4.000 62@4.500 64@5.000 67@5.500 60@6.000 62@6.500 64@7.000 67@7.500");
        expect("canon: upside down, in the song's key", ons(can(key + "\"on2\":\"1\",\"mir2\":\"1\"", 2)), "60@0.000 57@0.500 55@1.000 53@1.500");
        expect("canon: a fifth higher, in the song's key", ons(can(key + "\"on2\":\"1\",\"up2\":6", 2)), "65@0.000 67@0.500 69@1.000 72@1.500");
        const std::string all = key + "\"on2\":\"1\",\"sp2\":\"1/2\",\"up2\":-12,\"on3\":\"1\",\"dir3\":\"back\",\"sp3\":\"3/2\",\"up3\":7,\"on4\":\"1\",\"sp4\":\"4/3\",\"up4\":12,\"wait4\":\"1/4\",\"drift\":1.5";
        auto a = can(all, 9), b = can(all, 9, 0, 512); ok(ons(a).size() > 30 && balanced(a) && same(ons(a), ons(b), 1), "canon: four heads, every note ends, the same in blocks of 512");
        auto m = can(all, 9, 2.3); std::vector<Got> w; for (auto& x : ons(a)) if (x.f >= (long)(2.3 * FPB) + 256) w.push_back(x); auto mm = ons(m, 2.3 + 256 / FPB); ok(!w.empty() && same(w, mm, 129), "canon: a start in the middle gives the same notes");
        expect("canon: the clip itself goes on as written", ons(run(fx("ncan", cn + "\"on2\":\"1\",\"up2\":12,\"wait2\":\"1/8\""), N(60, 0, .5) + "," + N(62, .5, .5), 1.2)), "60@0.000 62@0.500 72@0.500 74@1.000");
        // live: what was played in one bar comes back from the heads in the next two, then it ends
        const std::string lv = fx("ncan", "\"phrase\":\"1 bar\",\"on2\":\"1\",\"up2\":12");
        auto g = load(lv, ""); g->liveOnly = true; LOG.clear(); BusNode& n = g->nodes[0]; const long q = 12032;
        n.nOn(0, 60, .8, -1, 128, 48000); play(*g, 0, q); n.nOff(0, 60, 128); n.nOn(0, 64, .8, -1, 128, 48000); play(*g, q, 2 * q); n.nOff(0, 64, 128); play(*g, 2 * q, 2 * q + 128 * 2400);
        expect("canon: played live, it comes back twice", ons(LOG), "60@0.000 64@0.501 72@4.000 76@4.501 72@8.000 76@8.501"); ok(balanced(LOG) && !n.noteFxBusy(), "canon: and then it is quiet");
    }
    // ---- the devices that make their own notes (core/dev_notefx5.h)
    {
        const std::string key = "\"src\":\"song\",\"kp\":2741,\"kr\":0,";
        const std::string blinker = key + "\"by\":1,\"cells\":[0,16,16,16,0,0,0,0,0,0,0,0,0,0,0,0],";   // three cells in a row: they turn a quarter every generation
        {   // led by the chords ("fit"): F major against the key of A minor
            const std::string led = "\"src\":\"fit\",\"kp\":2741,\"kr\":9,\"tl\":[0," + std::to_string(0xAB5 | 0x221 << 12) + "],\"life\":\"off\",\"rate\":\"1/8\",\"by\":\"1\",\"cells\":[8,8,64,64]";
            expect("led by the chords: on the beat the chord, between the beats the key", ons(run(fx("colny", led), "", 4)), "60@0.000 59@0.500 65@1.000 64@1.500");
            expect("five notes that fit: A minor without B and F, and no whole tone at once", ons(run(fx("colny", "\"kp\":2741,\"kr\":9,\"life\":\"off\",\"by\":\"0\",\"cells\":[56,64,128,256,512]"), "", 2)), "57@0.000 60@0.000 64@0.250 67@0.500 69@0.750 72@1.000");
        }
        {   // "bass": where a bar or a chord begins the chord's root, on the other beats any of its notes; the answer lands on the chords too
            const std::string low = "\"src\":\"bass\",\"kp\":2741,\"kr\":9,\"tl\":[0," + std::to_string(0xAB5 | 0x221 << 12 | 6 << 24) + "],";
            expect("for a bass: the root on the first beat, the chord on the next, the key between", ons(run(fx("colny", low + "\"life\":\"off\",\"rate\":\"1/8\",\"by\":\"1\",\"cells\":[8,8,64,64]"), "", 4)), "53@0.000 59@0.500 65@1.000 64@1.500");
            expect("answer: led by the chords it lands on them, also when it only repeats", ons(run(fx("nans", "\"src\":\"fit\",\"kp\":2741,\"kr\":9,\"tl\":[0,0,4," + std::to_string(0xAB5 | 0x221 << 12) + "],\"free\":0"), N(59, 0, .5) + "," + N(64, .5, .5) + "," + N(67, 2, 1), 8)), "59@0.000 64@0.500 67@2.000 60@4.000 64@4.500 65@6.000");
        }
        { auto v = run(fx("colny", key + "\"by\":1,\"life\":\"off\",\"acc\":100,\"cells\":[16,16,16,0,16,0,0,0,0,0,0,0,0,0,0,0]"), "", 4), w = run(fx("colny", key + "\"by\":1,\"life\":\"off\",\"cells\":[16,16,16,0,16,0,0,0,0,0,0,0,0,0,0,0]"), "", 4); auto a = ons(v), b = ons(w);
          ok(a.size() == 4 && b.size() == 4 && a[0].v == b[0].v && a[3].v < a[0].v && a[2].v < a[3].v && a[1].v < a[2].v && b[1].v == b[0].v, "accents: the first beat full, then the beat, the eighth and the sixteenth; at 0 all alike"); }
        expect("colony: asleep, it plays the drawing", ons(run(fx("colny", blinker + "\"life\":\"off\""), "", 4)), "60@0.250 60@0.500 60@0.750");
        expect("colony: a generation later the line stands upright", ons(run(fx("colny", blinker + "\"life\":\"slow\",\"ret\":\"never\""), "", 8)), "60@0.250 60@0.500 60@0.750 59@4.500 62@4.500 60@4.500");
        expect("colony: back to the drawing every round", ons(run(fx("colny", blinker + "\"life\":\"slow\",\"ret\":\"1\""), "", 8)), "60@0.250 60@0.500 60@0.750 60@4.250 60@4.500 60@4.750");
        expect("colony: cells beside each other as one note, moved to the key that is held", ons(run(fx("colny", blinker + "\"life\":\"off\",\"tie\":true"), N(67, 0, 3), 4)), "67@0.250");
        { midi::Colony::Cells g{}; g[5] = 0b01000; g[4] = 0b10000; g[3] = 0b11100; midi::Colony::Cells a = g; for (int i = 0; i < 4; i++) a = midi::Colony::life(a); bool moved = false; for (int dx : {15, 1}) for (int dy : {11, 1}) { bool m = true; for (int y = 0; y < 12; y++) { const uint16_t r = g[(size_t)((y + dy) % 12)]; m &= a[(size_t)y] == (uint16_t)(r << dx | r >> (16 - dx)); } moved |= m; } ok(moved, "colony: a glider has moved one cell after four generations"); }
        auto pitches = [](const std::vector<Got>& v, double a, double b) { std::string s; for (auto& x : v) if (x.on && x.f >= a * FPB && x.f < b * FPB) s += std::to_string(x.p) + "@" + std::to_string(std::lround((x.f / FPB - a) * 100)) + " "; return s; };
        const std::string hab = key + "\"steps\":8,\"rests\":20,\"habit\":";
        { auto a = run(fx("nhab", hab + "100"), "", 8); ok(!ons(a).empty() && pitches(a, 0, 2) == pitches(a, 2, 4) && pitches(a, 0, 2) == pitches(a, 6, 8), "habit: locked, every round is the same: " + pitches(a, 0, 2)); }
        { auto a = run(fx("nhab", hab + "0"), "", 8); ok(pitches(a, 0, 2) != pitches(a, 2, 4) && pitches(a, 2, 4) != pitches(a, 4, 6), "habit: at 0 every round is new"); }
        { auto a = run(fx("nhab", hab + "0,\"rests\":0,\"pins\":[207,0,999]"), "", 8); bool h = true; for (int r = 0; r < 4; r++) { bool on0 = false, on2 = false; for (auto& x : ons(a)) { on0 |= std::labs(x.f - (long)(r * 2 * FPB)) < 3 && x.p == 72; on2 |= std::labs(x.f - (long)((r * 2 + .5) * FPB)) < 3; } h &= on0 && !on2; } ok(h, "habit: a note and a rest that were kept stay, whatever the dial says"); }
        ok(midi::Metro::ways(.1, .5, .5, .5) == 4 && midi::Metro::ways(.1, .5, .1, .5) == 1, "metro: the way as steps");
        const std::string map = "\"stations\":[0.1,0.5,0,0.5,0.5,2,0.9,0.5,4],\"lines\":[0,1,0,1,2,0],";
        expect("metro: one train to and fro", ons(run(fx("nmet", key + map + "\"trains\":1"), "", 6)), "60@0.000 64@1.000 67@2.000 64@3.000 60@4.000 64@5.000");
        expect("metro: a closed line, nothing moves", ons(run(fx("nmet", key + map + "\"trains\":1,\"l1\":false"), "", 6)), "60@0.000");
        { auto a = ons(run(fx("nffl", "\"tog\":100,\"num\":8,\"place\":\"one\",\"rate\":\"1/4\""), "", 16, 8)); int late = 0; for (auto& x : a) { const double b = x.f / FPB; if (b > 10 && std::fabs(b - std::round(b)) > .02) late++; } ok(a.size() > 40 && !late, "fireflies: all together they blink on the beat (" + std::to_string(late) + " of " + std::to_string(a.size()) + " beside it)"); }
        expect("fireflies: a drummer's beat, whole from its first bar on", ons(run(fx("nffl", "\"tog\":100,\"num\":4,\"place\":\"back\",\"rate\":\"1/2\""), "", 3.9)), "36@0.000 42@0.500 38@1.000 42@1.500 36@2.000 42@2.500 38@3.000 42@3.500");
        { auto a = ons(run(fx("nffl", "\"tog\":0,\"num\":8,\"diff\":80,\"rate\":\"1/4\""), "", 16)); int off = 0; for (auto& x : a) { const double b = x.f / FPB; off += std::fabs(b * 4 - std::round(b * 4)) > .1; } ok(a.size() > 80 && off > (int)a.size() / 2, "fireflies: apart they blink anywhere (" + std::to_string(off) + " of " + std::to_string(a.size()) + ")"); }
        const std::string q = N(60, 0, .5) + "," + N(64, 1, .5) + "," + N(67, 2, 1);
        expect("answer: no freedom, it says the same a bar later", ons(run(fx("nans", key + "\"free\":0"), q, 8)), "60@0.000 64@1.000 67@2.000 60@4.000 64@5.000 67@6.000");
        { bool in = true, ends = true; std::set<std::string> all; for (int s = 1; s < 60; s++) { auto a = ons(run(fx("nans", key + "\"free\":80,\"more\":" + std::to_string(s * 3 - 90) + ",\"thru\":false,\"seed\":" + std::to_string(s)), q, 9)); for (auto& x : a) in &= SongNotes::in(2741, x.p) && x.f >= 4 * FPB - 2 && x.f < 8 * FPB; ends &= !a.empty() && (a.back().p % 12 == 0 || a.back().p % 12 == 7); all.insert(line(a)); }
          ok(in && ends && all.size() > 40, "answer: free, in the key and in its bar, ends on C or G (" + std::to_string(all.size()) + " different ones of 59)"); }
        expect("answer: another track's question", ons(run(fx("nans", key + "\"free\":0,\"from\":\"track\",\"cn\":{\"ph\":[[2,0,0.5,60,0.8,1,0.5,62,0.8]],\"sg\":[0,6,0]}"), "", 14)), "60@4.000 62@5.000 60@6.000 62@7.000");
        { auto g = load(fx("nans", key + "\"free\":0,\"when\":\"pause\""), ""); g->liveOnly = true; LOG.clear(); BusNode& n = g->nodes[0]; const long h = 12032; n.nOn(0, 60, .8, -1, 128, 48000); play(*g, 0, h); n.nOff(0, 60, 128); n.nOn(0, 64, .8, -1, 128, 48000); play(*g, h, 2 * h); n.nOff(0, 64, 128); play(*g, 2 * h, 2 * h + 128 * 1600);
          expect("answer: after a pause it takes its turn", ons(LOG), "60@0.000 64@0.501 60@2.000 64@2.501"); ok(balanced(LOG) && !n.noteFxBusy(), "answer: and then it listens again"); }
        const std::string cells = "\"cells\":[0,2,4,7,0,0,48,48,0,256,256,256,0,6,5,2],", metro = "\"stations\":[0.1,0.28,5,0.34,0.2,7,0.62,0.2,8,0.88,0.36,10,0.8,0.78,6,0.5,0.56,3,0.24,0.8,0,0.54,0.86,2],\"lines\":[0,1,0,1,2,0,2,3,0,3,4,0,0,6,1,6,5,1,5,2,1,6,7,2,7,4,2,5,4,2,1,5,1],";
        for (auto& [ty, set] : std::vector<std::pair<std::string, std::string>>{{"colny", cells + "\"life\":\"fast\",\"ret\":\"never\",\"swing\":30"}, {"nhab", "\"steps\":7,\"habit\":70,\"long\":40"}, {"nmet", metro + "\"trains\":4,\"chg\":60,\"spread\":1"}, {"nffl", "\"tog\":100"}, {"nans", "\"free\":70,\"more\":60"}}) {
            const std::string f = fx(ty, key + set), song = q + "," + N(65, 8, .5) + "," + N(62, 9.5, 1.5);
            auto a = run(f, song, 15), b = run(f, song, 15, 0, 512); auto cut = a; { std::map<int, long> open; for (auto& x : a) { if (x.on) open[x.p] = x.f; else open.erase(x.p); } for (auto& x : open) if (x.second > (long)(12 * FPB)) cut.push_back({(long)(15 * FPB), x.first, 0, false}); } ok(balanced(cut) && ons(a).size() > 8, ty + ": every note ends (" + std::to_string(ons(a).size()) + " notes)"); ok(same(ons(a), ons(b), 2), ty + ": the same in blocks of 512");
            const double at = ty == "nffl" ? 12.3 : 6.3; std::vector<Got> w; for (auto& x : ons(a)) if (x.f >= (long)(at * FPB) + 512) w.push_back(x); auto m = ons(run(f, song, 15, at), at + 512 / FPB); ok(!w.empty() && same(w, m, 130), ty + ": a start in the middle gives the same notes");
            auto g = load(fx(ty, key + set + ",\"play\":\"keys\""), ""); g->liveOnly = true; LOG.clear(); BusNode& n = g->nodes[0]; play(*g, 0, 12800); const size_t none = LOG.size(); n.nOn(0, 60, .8, -1, 128, 48000); play(*g, 12800, 12800 + 128 * 800); n.nOff(0, 60, 128); play(*g, 12800 + 128 * 800, 12800 + 128 * 5200);
            ok(!none && !ons(LOG).empty() && balanced(LOG) && !n.noteFxBusy(), ty + ": live keys play and end");
        }
    }
    // ---- the Grid as a note effect (core/dev_grid_notes.h)
    {
        struct Mo { std::string id; const char* ty; const char* p; };
        auto patch = [](const std::vector<Mo>& m, const std::vector<std::array<std::string, 4>>& c, const std::string& more = "") {
            std::string s = "\"g\":{\"mods\":[";
            for (size_t i = 0; i < m.size(); i++) s += std::string(i ? "," : "") + "{\"id\":\"" + m[i].id + "\",\"type\":\"" + m[i].ty + "\",\"p\":{" + m[i].p + "}}";
            s += "],\"cables\":[";
            for (size_t i = 0; i < c.size(); i++) s += std::string(i ? "," : "") + "{\"a\":\"" + c[i][0] + "\",\"ao\":" + c[i][1] + ",\"b\":\"" + c[i][2] + "\",\"bi\":" + c[i][3] + "}";
            return fx("grnt", s + "]}" + (more.empty() ? "" : "," + more));
        };
        auto one = [&](const char* ty, const char* p, const std::string& more = "") { return patch({{"i", "nin", ""}, {"m", ty, p}, {"o", "nout", ""}}, {{"i", "0", "m", "0"}, {"m", "0", "o", "0"}}, more); };
        const std::string two = N(60, 0, .5) + "," + N(61, 1, 1);
        expect("grid notes: straight through", ons(run(patch({{"i", "nin", ""}, {"o", "nout", ""}}, {{"i", "0", "o", "0"}}), two, 4)), "60@0.000 61@1.000");
        ok(ons(run(patch({{"i", "nin", ""}, {"o", "nout", ""}}, {}), two, 4)).empty(), "grid notes: no cable, no notes");
        expect("grid notes: transpose, and its dial from the song", ons(run(one("ntrans", "\"semi\":5", "\"g1_semi\":7"), two, 4)), "67@0.000 68@1.000");
        { auto v = run(one("nwait", "\"time\":0.5"), two, 4); expect("grid notes: later by half a beat", ons(v), "60@0.500 61@1.500"); ok(balanced(v) && std::labs(v[1].f - (long)FPB) < 3, "grid notes: a later note keeps its length"); }
        { auto v = run(one("nlength", "\"len\":0.125"), two, 4); ok(balanced(v) && std::labs(v[1].f - 3000) < 3 && std::labs(v[3].f - 27000) < 3, "grid notes: every note as long as the dial says"); }
        { auto v = run(one("nrepeat", "\"time\":0.25,\"n\":3,\"fade\":50,\"semi\":2"), N(60, 0, 1), 3); expect("grid notes: three times, each higher", ons(v), "60@0.000 62@0.250 64@0.500"); auto o = ons(v); ok(balanced(v) && o.size() == 3 && std::fabs(o[1].v / o[0].v - .5) < .02, "grid notes: and each softer"); }
        { auto v = run(one("nrepeat", "\"time\":0.25,\"fade\":0,\"how\":\"held\""), N(60, 0, 1), 3); expect("grid notes: repeats while the key is held", ons(v), "60@0.000 60@0.250 60@0.500 60@0.750"); ok(balanced(v), "grid notes: and they end with it"); }
        {
            const char* held = "\"time\":0.25,\"fade\":0,\"how\":\"held\"";
            const std::vector<Mo> modules = {{"i", "nin", ""}, {"w", "nwait", "\"time\":0.5"},
                                            {"a", "nrepeat", held}, {"b", "nrepeat", held}, {"o", "nout", ""}};
            const std::vector<std::array<std::string, 4>> cables = {
                {"i", "0", "w", "0"}, {"w", "0", "a", "0"}, {"a", "0", "b", "0"}, {"b", "0", "o", "0"}};
            const std::string note = N(60, 0, .125);
            const auto v = run(patch(modules, cables), note, 2);
            expect("grid notes: a held repeat fed after key-up ends with its input note", ons(v), "60@0.500");
            ok(balanced(v), "grid notes: the delayed repeat releases its output");

            auto loop = cables;
            loop.push_back({"b", "0", "w", "0"});
            const auto feedback = run(patch(modules, loop), note, 5);
            ok(ons(feedback).size() > 1 && ons(feedback, 4).empty() && balanced(feedback),
               "grid notes: a delayed held repeat loop plays and then stops");

            std::vector<Mo> chain = {{"i", "nin", ""}};
            std::vector<std::array<std::string, 4>> links;
            constexpr int transposesPerSide = 12;
            for (int i = 0; i < 2 * transposesPerSide + 1; ++i) {
                const std::string id = "m" + std::to_string(i);
                links.push_back({chain.back().id, "0", id, "0"});
                chain.push_back(i == transposesPerSide ? Mo{id, "nrepeat", held} : Mo{id, "ntrans", "\"semi\":1"});
            }
            links.push_back({chain.back().id, "0", "o", "0"});
            chain.push_back({"o", "nout", ""});
            const auto across = run(patch(chain, links), N(60, 0, 1), 2);
            expect("grid notes: a held repeat connects two long chains of transpose modules", ons(across), "84@0.000 84@0.250 84@0.500 84@0.750");
            ok(balanced(across), "grid notes: the long chain releases its output");
        }
        expect("grid notes: the song's key", ons(run(one("nkey", "", "\"kp\":2741"), two, 4)), "60@0.000 60@1.000");
        expect("grid notes: a key of its own", ons(run(one("nkey", "\"scale\":\"major\",\"root\":1"), two, 4)), "60@0.000 61@1.000");
        expect("grid notes: a chord", ons(run(one("nchord", "\"a\":4,\"b\":7"), N(60, 0, 1), 2)), "60@0.000 64@0.000 67@0.000");
        expect("grid notes: steps follow the song", ons(run(one("nsteps", "\"rate\":1,\"n\":2,\"s2\":12"), two, 4)), "60@0.000 73@1.000");
        expect("grid notes: split, the low ones an octave down", ons(run(patch({{"i", "nin", ""}, {"s", "nsplit", "\"key\":61"}, {"t", "ntrans", "\"semi\":-12"}, {"o", "nout", ""}}, {{"i", "0", "s", "0"}, {"s", "0", "t", "0"}, {"s", "1", "o", "0"}, {"t", "0", "o", "0"}}), two, 4)), "48@0.000 61@1.000");
        expect("grid notes: a formula moves the pitch", ons(run(patch({{"i", "nin", ""}, {"v", "vel", ""}, {"f", "form", "\"e\":\"x*0+a\",\"a\":1"}, {"t", "ntrans", "\"mod\":3"}, {"o", "nout", ""}}, {{"i", "0", "t", "0"}, {"v", "0", "f", "0"}, {"f", "0", "t", "1"}, {"t", "0", "o", "0"}}), two, 4)), "63@0.000 64@1.000");
        ok(ons(run(patch({{"i", "nin", ""}, {"v", "vel", ""}, {"o", "nout", ""}}, {{"v", "0", "o", "0"}}), two, 4)).empty(), "grid notes: a control cable is not a note");
        { std::string many; for (int i = 0; i < 64; i++) many += (i ? "," : "") + N(48 + i % 24, i * .25, .2);
          auto dice = patch({{"i", "nin", ""}, {"c", "nchance", "\"amt\":50"}, {"d", "ndice", ""}, {"l", "nlevel", ""}, {"w", "nwait", "\"time\":0.0625"}, {"r", "nrepeat", "\"time\":0.125,\"n\":2"}, {"o", "nout", ""}},
              {{"i", "0", "c", "0"}, {"c", "0", "l", "0"}, {"d", "0", "l", "1"}, {"l", "0", "o", "0"}, {"c", "1", "w", "0"}, {"d", "0", "w", "1"}, {"w", "0", "r", "0"}, {"r", "0", "o", "0"}});
          auto a = run(dice, many, 18), b = run(dice, many, 18, 0, 512); ok(balanced(a) && ons(a).size() > 70 && ons(a).size() < 125, "grid notes: chance sends notes two ways (" + std::to_string(ons(a).size()) + ")"); ok(same(ons(a), ons(b), 2), "grid notes: the same in blocks of 512");
          std::vector<Got> w; for (auto& x : ons(a)) if (x.f >= (long)(6.3 * FPB) + 512) w.push_back(x); ok(same(w, ons(run(dice, many, 18, 6.3), 6.3 + 512 / FPB), 130), "grid notes: a start in the middle gives the same notes");
          auto g = load(dice, ""); auto h = load(one("nrepeat", "\"how\":\"held\",\"fade\":0"), "");
          for (auto* x : {g.get(), h.get()}) { x->liveOnly = true; LOG.clear(); BusNode& n = x->nodes[0]; n.nOn(0, 60, .8, -1, 128, 48000); play(*x, 0, 128 * 800); const size_t held = ons(LOG).size(); n.nOff(0, 60, 128); play(*x, 128 * 800, 128 * 2400); ok(held >= (x == h.get() ? 16u : 1u) && ons(LOG).size() <= held + 1 && balanced(LOG) && !n.noteFxBusy(), "grid notes: live keys play and end"); } }
        { auto loop = patch({{"i", "nin", ""}, {"t", "ntrans", "\"semi\":1"}, {"o", "nout", ""}}, {{"i", "0", "t", "0"}, {"t", "0", "t", "0"}, {"t", "0", "o", "0"}}); auto v = run(loop, N(60, 0, 1), 2); ok(balanced(v) && ons(v).size() < 65, "grid notes: a loop of cables ends by itself (" + std::to_string(ons(v).size()) + ")");
          auto wild = patch({{"i", "nin", ""}, {"r", "nrepeat", "\"n\":1e9,\"time\":-5"}, {"r2", "nrepeat", "\"n\":16"}, {"r3", "nrepeat", "\"n\":16"}, {"o", "nout", ""}}, {{"i", "0", "r", "0"}, {"r", "0", "r2", "0"}, {"r2", "0", "r3", "0"}, {"r3", "0", "o", "0"}, {"x", "0", "o", "9"}}); ok(balanced(run(wild, two, 40)), "grid notes: extreme numbers, and every note ends"); }
    }
    // ---- a formula (common/formula.h)
    {
        auto f = [](const char* t, double x = .5, double m = .25, double a = 2, double b = 1, double y = 0) { Formula q; std::string w; return q.compile(t, &w) ? q.run(x, m, a, b, y) : -99; };
        auto near = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
        ok(near(f("tanh(x * a)"), std::tanh(1.0)) && near(f("x+m*b-1/a"), .25) && near(f("-x^2"), -.25) && near(f("2^3^0"), 2) && near(f("(1+2)*.5"), 1.5), "formula: sums, signs, brackets");
        ok(near(f("x > m"), 1) && near(f("min(x, m) + max(x, m)"), .75) && near(f("round(x*a+.4)"), 1) && near(f("sin(pi)"), 0) && near(f("y+x", .5, 0, 0, 0, 1), 1.5), "formula: its words");
        ok(f("1/0") == 0 && f("exp(1000)") == 4 && f("-exp(9)") == -4 && f("log(0)*0") == 0 && f("0^-1") == 0, "formula: never louder than 4, never not a number");
        bool bad = true; for (const char* t : {"", "x+", "x x", "foo(x)", "min(x)", "(x", "x)", "sin x", "x;1", "1..2", "system(1)"}) bad &= f(t) == -99;
        ok(bad && f((std::string(300, '(') + "x").c_str()) == -99 && f((std::string(60, '-') + "x").c_str()) == -99, "formula: anything else is refused");
        std::string deep = "x"; for (int i = 0; i < 30; i++) deep = "1+(" + deep + ")"; ok(f(deep.c_str()) == -99, "formula: too deep is refused");
        Formula q; q.compile("x*2"); std::string w; ok(!q.compile("x*", &w) && !w.empty() && q.run(1, 0, 0, 0, 0) == 2, "formula: a wrong one leaves the last");
    }
    // ---- the song's notes for any device (core/song_notes.h)
    magnet::test::rules(ok);
    {
        SceneDoc doc;
        std::string err;
        size_t frames = 0;
        auto g = std::make_unique<BusGraph>();
        auto head = std::make_shared<JValue>();
        doc.head = head;
        const int major = (1 << 24) | (0x091 << 12) | 0x295; // C, C E G, plus D and A
        const bool ready = parseJson(R"({"sr":48000,"quantum":128,"inputs":{"@master":[]},"harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,)"
            + std::to_string(major) + ",4,0]}}", *head, err)
            && loadScene(doc, *g, frames, {}, err);
        const auto first = g->harmonyAt(0, 0), gap = g->harmonyAt(4, 4 * FPB);
        ok(ready && first.now.notes == 0x091 && first.now.colours == 0x204 && first.now.root == 0 && !gap.now.notes && gap.key.notes == 0xAB5,
           "Key Magnet: the graph receives one chord table with the scene " + err);
    }
    { JValue j; std::string e; parseJson("{\"src\":\"chords\",\"kp\":2741,\"kr\":0,\"tl\":[0,529,4,0,8,2180]}", j, e); Params p; p.v = j;
        auto n = std::make_unique<SongNotes>(); n->read(p);
        ok(n->root == 0 && n->at(0) == 529 && n->at(3.9) == 529 && n->at(5) == 2741 && n->at(8) == 2180 && n->at(-1) == 2741, "song notes: a chord while it lasts, the key in a gap");
        ok(n->next(0) == 4 && n->next(4) == 8 && n->next(8) == 1e18, "song notes: when they change");
        ok(SongNotes::snap(61, 2741) == 60 && SongNotes::snap(61, 2741, 1) == 62 && SongNotes::snap(-2, 2741, 1) == -1 && SongNotes::snap(61, 0) == 61, "song notes: the nearest allowed note, up, down");
        ok(SongNotes::walk(60, 7, 2741) == 72 && SongNotes::walk(60, -1, 2741) == 59 && SongNotes::walk(61, 2, 2741) == 64, "song notes: steps along the scale");
        j = JValue(); parseJson("{\"src\":\"song\",\"kp\":2741,\"tl\":[0,529]}", j, e); p.v = j; n->read(p); ok(n->n == 0 && n->at(1) == 2741, "song notes: a list of an earlier source is not used"); }
    printf("%d ok, %d failed\n%s\n", oks, fails, fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
