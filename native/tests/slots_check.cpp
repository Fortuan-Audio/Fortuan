// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Dials straight to the sound (engine/thalamus/parts/slots.inc, 31 Dec 2026). The engine is compiled into this program:
//   - a value from the hand is in the sound while the command thread is busy, and goes on in the scene that takes over;
//   - the newest value stays, whatever arrives late: scenes, lists, other values;
//   - effects by their id and by their place, tracks that are still to come, another song, the own value of a modulated knob;
//   - while a heavy song is made anew: how long a dial takes, beside the way over the command lock.
//   alslotcheck [folder for its scene files]
#include <array>
#include <cstring>
#include <filesystem>
#include "../engine/thalamus/engine.cpp"
#include "../engine/core/dev_cmb.h"
#include "../engine/core/dev_echotape.h"
#include "../engine/core/dev_fila.h"
#include "../engine/core/dev_latt.h"

namespace al::inst {
double phy2RmatProbe(Instrument*, int, int, int);
double phy2FilaProbe(Instrument*, int, int, int);
}

static int bad = 0, good = 0;
static void check(bool ok, const std::string& what, const std::string& more = "") { (ok ? good : bad)++; printf("%s %s%s%s\n", ok ? "ok  " : "FAIL", what.c_str(), more.empty() ? "" : "  ", more.c_str()); fflush(stdout); }
static std::string dir, notes = "\"l\":4000,\"off\":0,\"notes\":[{\"s\":0,\"l\":3999";
static void block(std::vector<float>* out = nullptr) { static std::vector<float> L(128), R(128); float* o[2] = {L.data(), R.data()}; render(nullptr, o, 2, 128); if (out) out->insert(out->end(), L.begin(), L.end()); }
static double level(double sec = .4) { std::vector<float> x; for (int i = 0; i < 150; i++) block(); for (int k = 0; k < sec * 375; k++) block(&x); double s = 0; for (float v : x) s += v * (double)v; return 10 * std::log10(s / (double)x.size() + 1e-20); }

struct Tr { std::string id; double vol = .5; std::vector<std::pair<std::string, double>> fx; };   // effects: id and the gain in dB
static SceneDoc scene(const std::vector<Tr>& t, double master = .8, const std::string& heavy = "") {
    std::string n, in;
    for (auto& x : t) {
        std::string fx; for (auto& f : x.fx) fx += (fx.empty() ? "" : ",") + std::string("{\"id\":\"") + f.first + "\",\"type\":\"util\",\"p\":{\"gain\":" + std::to_string(f.second) + "}}";
        fx += (fx.empty() || heavy.empty() ? "" : ",") + heavy;
        n += (n.empty() ? "" : ",") + std::string("{\"id\":\"") + x.id + "\",\"kind\":\"inst\",\"vol\":" + std::to_string(x.vol) + ",\"pan\":0,\"inst\":{\"preset\":\"acid\"},\"clips\":[{\"s\":0," + notes + ",\"p\":45,\"v\":0.9}]}],\"fx\":[" + fx + "]}";
        in += (in.empty() ? "" : ",") + std::string("{\"from\":\"") + x.id + "\"}";
    }
    const std::string p = dir + "/slots-scene.json";
    { std::ofstream f(p); f << "{\"sr\":48000,\"quantum\":128,\"bpm\":120,\"master\":" << master << ",\"masterFx\":[],\"nodes\":[" << n << "],\"inputs\":{\"@master\":[" << in << "]}}"; }
    SceneDoc d; std::string e; if (!readScene(p, d, e)) { printf("FAIL scene: %s\n", e.c_str()); exit(1); }
    return d;
}
static uint64_t stamp = 0;
static int dial(const std::string& list, uint32_t song = 1, bool places = true, uint64_t at = 0) { JValue v; std::string e; if (!parseJson(list, v, e)) { printf("FAIL list %s\n", e.c_str()); exit(1); } return thal::setValues(v.a, at ? at : ++stamp, song, places); }
static std::string take(SceneDoc d, uint64_t upto, uint32_t song = 1, bool whole = false, bool fresh = false) {
    static int k = 0; if (whole) d.dir = dir + "/" + std::to_string(++k);
    const std::string r = thal::applyScene(d, fresh, song, upto); if (r.compare(0, 9, "\"ok\":true")) { printf("FAIL apply: %s\n", r.c_str()); exit(1); }
    if (!E.playing) playAt(0, 0); return r;
}
static float vol(const char* id) { const int i = E.graph->find(id); return i < 0 ? -1 : E.graph->nodes[(size_t)i].vol; }
static void some() { for (int i = 0; i < 400; i++) block(); }
static std::string num(double v) { char s[40]; snprintf(s, sizeof s, "%.3f", v); return s; }
static bool near(double a, double b, double e = 1e-3) { return std::fabs(a - b) < e; }

struct PedalProbe : inst::Instrument {
    bool takesPedal = false, down = false;
    const std::vector<inst::ParamInfo>& params() const override {
        static const std::vector<inst::ParamInfo> none;
        return none;
    }
    bool control(int kind, int num, double v) override {
        if (!takesPedal || kind != 1 || num != 64) return false;
        down = v >= .5;
        return true;
    }
    void onNoteOn(int, double) override {}
    void onNoteOff(int) override {}
    void onAllOff() override {}
    void renderSpan(float*, float*, int) override {}
};

static void livePedalOverflow() {
    auto g = std::make_unique<BusGraph>();
    g->nodes.resize(2);
    auto& host = g->nodes[0];
    auto& owned = g->nodes[1];
    host.id = "host-pedal";
    host.inst = std::make_unique<PedalProbe>();
    owned.id = "instrument-pedal";
    auto main = std::make_unique<PedalProbe>();
    auto lane = std::make_unique<PedalProbe>();
    main->takesPedal = lane->takesPedal = true;
    const auto& mainProbe = *main;
    const auto& laneProbe = *lane;
    owned.inst = std::move(main);
    owned.npLv.resize(1);
    owned.npLv.front().inst = std::move(lane);

    auto event = [&](int node, int kind, int a, float v) {
        Eng::LiveEv e;
        e.ns = steadyNs(); e.kind = kind; e.a = a; e.v = v;
        applyLiveOne(g.get(), node, e, e.ns);
    };
    event(0, LV_CC, 64, 1);
    event(1, LV_CC, 64, 1);
    check(host.pedal && mainProbe.down && laneProbe.down && !host.heldKeys() && !owned.heldKeys(),
          "both sustain paths are down with no held keys");
    const bool queued = pushLive(host.id, LV_CC, 64, 0);
    applyLive(g.get(), g->quantum, g->quantum);
    check(queued && E.lvLaterN == 1, "pedal-up is waiting to sound");

    const size_t ccLimit = Eng::LIVEN / 8 * 7;
    for (size_t i = 0; i < ccLimit; ++i) pushLive("missing", LV_OFF, 60, 0);
    const bool pedalDownFits = pushLive("missing", LV_CC, 64, .5f);
    const bool pedalUpFits = pushLive("missing", LV_CC, 64, .49f);
    check(!pedalDownFits && pedalUpFits, "only pedal-up can use the live queue's release reserve");
    for (size_t i = ccLimit + pedalUpFits + pedalDownFits; i < Eng::LIVEN; ++i) pushLive("missing", LV_OFF, 60, 0);
    const bool dropped = !pushLive(owned.id, LV_CC, 64, 0);
    check(dropped && E.lvLost, "a pedal-up lost to a full queue requests recovery");
    check(!pushLive("missing", LV_OFF, 60, 0) && E.lvLost,
          "a lost note-off also requests recovery while the first pedal-up is waiting");
    applyLive(g.get(), g->quantum, g->quantum);
    check(E.lvLaterN == 0 && !host.pedal && !mainProbe.down && !laneProbe.down,
          "overflow releases both kinds of sustain even when no keys are held");
    event(0, LV_ON, 60, .8f);
    event(0, LV_OFF, 60, 0);
    check(host.heldKeys() == 0 && E.liveHeldN == 0, "a key played after the overflow releases normally");
}

static void magnetTimingAndOwnership() {
    auto d = scene({{"follow"}, {"lead"}});
    auto head = std::make_shared<JValue>(*d.head);
    auto follower = std::make_shared<JValue>(*d.nodes.front());
    auto leader = std::make_shared<JValue>(*d.nodes.back());
    JValue harmony, settings, oldClips, newClips, flag;
    std::string err;
    if (!parseJson(R"({"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]})", harmony, err) ||
        !parseJson(R"({"on":true,"mode":"chord","strength":"auto","source":"track","leader":"lead"})", settings, err) ||
        !parseJson(R"([{"s":0,"l":4,"notes":[{"p":60,"s":0,"l":4},{"p":64,"s":0,"l":4},{"p":67,"s":0,"l":4}]}])", oldClips, err) ||
        !parseJson(R"({"clips":[{"s":0,"l":4,"notes":[{"p":60,"s":0,"l":0.1},{"p":64,"s":0,"l":0.1},{"p":67,"s":0,"l":0.1},{"p":62,"s":0.1,"l":3},{"p":66,"s":0.1,"l":3},{"p":69,"s":0.1,"l":3}]}]})", newClips, err) ||
        !parseJson("true", flag, err)) {
        check(false, "Magnet timing fixture reads", err);
        return;
    }
    head->o.emplace_back("harmony", harmony);
    d.head = head;
    follower->o.emplace_back("kmag", settings);
    leader->o.emplace_back("magnetPitched", flag);
    for (auto& [key, value] : leader->o) if (key == "clips") value = oldClips;
    d.nodes = {follower, leader};
    auto load = [&](const SceneDoc& doc) {
        auto g = std::make_unique<BusGraph>();
        size_t frames = 0;
        if (!loadScene(doc, *g, frames, {}, err)) { check(false, "load Magnet timing graph", err); g.reset(); }
        return g;
    };
    auto g = load(d);
    if (!g) return;
    auto& n = g->nodes[0];
    n.kmag.pull.strength = magnet::Strength::Strict;
    auto queue = std::make_unique<Eng::ClipSwap>();
    const bool ready = clipsRead(g.get(), 1, newClips, d.dir, *queue).empty();
    check(ready, "prepare a leader's new clip index");
    if (!ready) return;
    queue->at = 2400;   // sample 48 of a quantum starting at frame 2352
    const auto* queuedIndex = queue->leaderClips.spans.data();
    clipsQueue(std::move(queue));
    g->beginMagnetBlock(2352);
    E.playing = true;
    E.lvT0 = steadyNs();
    Eng::LiveEv early{}, late{};
    std::strcpy(early.id, "follow");
    early.kind = LV_ON; early.a = 60; early.v = .8f; early.ns = E.lvT0;
    late = early;
    early.at = E.lvT0 + 500000; // sample 24
    late.at = E.lvT0 + 1500000; // sample 72
    early.player = 1; late.player = 2;
    keepLater(early);
    keepLater(late);
    applyQuantumInput(g.get(), 0, 2352, 0);
    check(n.keyPitch(60, 1) == 60 && n.keyPitch(60, 2) == 62 &&
          g->nodes[1].leaderClips.spans.data() == queuedIndex,
          "a live key on each side of a launch follows the corresponding leader clip");
    E.playing = false;
    E.liveHeldN = 0;
    E.clipQ.clear();

    // A prepared list survives an edit that makes a track a leader while its
    // launch is waiting, with the original storage used until the launch.
    auto unlinked = d;
    auto songFollower = std::make_shared<JValue>(*follower);
    songFollower->o.pop_back();
    unlinked.nodes[0] = songFollower;
    auto old = load(unlinked);
    auto next = load(d);
    if (!old || !next) return;
    const auto* playingIndex = old->nodes[1].leaderClips.spans.data();
    queue = std::make_unique<Eng::ClipSwap>();
    if (!clipsRead(old.get(), 1, newClips, d.dir, *queue).empty()) { check(false, "prepare pending clip before making its track a leader"); return; }
    const auto* pendingIndex = queue->leaderClips.spans.data();
    clipsQueue(std::move(queue));
    clipsMove(old.get(), next.get(), {1, 1});
    check(playingIndex && pendingIndex && next->nodes[1].leaderClips.spans.data() == playingIndex &&
          E.clipQ.front()->leaderClips.spans.data() == pendingIndex,
          "a graph swap transfers both prepared leader indexes without rebuilding either");
    E.clipQ.clear();
    E.clipPend = 0;

    const int packed = magnet::packVoicing(std::array<int, 3>{60, 64, 67});
    auto pushDoc = d;
    auto pushFollower = std::make_shared<JValue>(*follower);
    JValue source;
    if (!parseJson(R"({"on":true,"mode":"chord","strength":"auto","source":"track","leader":"@push-chords"})", source, err)) return;
    pushFollower->o.back().second = source;
    pushDoc.nodes[0] = pushFollower;
    g = load(pushDoc);
    if (!g) return;
    E.lvT0 = steadyNs();
    const int ni = g->find("follow");
    // Fill the inner queue, leaving one slot for a voicing on. The matching
    // off must not run ahead of that attack when the slot is taken.
    g->beginMagnetBlock(-1);
    Eng::LiveEv filler{};
    std::strcpy(filler.id, "absent");
    filler.kind = LV_CC; filler.at = E.lvT0 + 1000000000;
    for (size_t i = 1; i < sizeof(E.lvLater) / sizeof(E.lvLater[0]); ++i) keepLater(filler);
    pushLive(magnet::pushSource, LV_ON, packed, 1);
    pushLive(magnet::pushSource, LV_OFF, packed, 0);
    applyLive(g.get(), 128, 128);
    const bool cleared = E.lvLaterN == 0;
    applyLiveQuantum(g.get(), 48000);
    check(cleared && g->magnetSource(g->nodes[0], 0, 0, false, 0).leader == -2,
          "delayed queue overflow clears a queued Push attack before its release can overtake it");

    // Two learned players can make two different pitches with the same key.
    auto event = [&](int kind, uint32_t player, int ch, magnet::Strength strength, uint64_t take = 0) {
        Eng::LiveEv e{};
        e.kind = kind; e.a = 65; e.v = .8f; e.player = player; e.channel = ch;
        e.ns = steadyNs(); e.strength = strength; e.take = take;
        applyLiveOne(g.get(), ni, e, e.ns);
    };
    for (const uint32_t first : {11u, 22u}) {
        auto& keys = g->nodes[0];
        g->beginMagnetBlock(-1);
        g->pushVoicing(magnet::pushSource, packed, true, false, 0);
        event(LV_ON, 11, 2, magnet::Strength::Strict, 100 + first);
        event(LV_ON, 22, 3, magnet::Strength::Gentle, 200 + first);
        const bool both = keys.keyPitch(65, 11, 2) == 64 && keys.keyPitch(65, 22, 3) == 65;
        event(LV_OFF, first, first == 11 ? 2 : 3, magnet::Strength::Gentle);
        const bool remains = first == 11 ? keys.liveHeld[65] == 1 && !keys.liveHeld[64] : keys.liveHeld[64] == 1 && !keys.liveHeld[65];
        const uint32_t last = 33 - first;
        event(LV_OFF, last, last == 11 ? 2 : 3, magnet::Strength::Gentle);
        check(both && remains && !keys.heldKeys(), "two inputs own distinct corrections of the same original key through both release orders");
        check(thal::recordedPitch(100 + first) == 64 && thal::recordedPitch(200 + first) == 65,
              "the recorder can retrieve the original attack's actual Push and Auto pitch decision");
        g->pushVoicing(magnet::pushSource, packed, false, false, 0);
    }
}

struct HarmonyClockProbe : Processor {
    double firstD = -1;
    bool followsHarmony() const override { return true; }
    bool splitsHarmony() const override { return true; }
    void process(const float* l, const float* r, float* outL, float* outR, int n) override {
        if (firstD < 0 && effectChord().root == 2) firstD = winStart + winOff;
        std::copy_n(l, n, outL);
        std::copy_n(r, n, outR);
    }
    void flushTiny() override {}
};

static void harmonyDevices() {
    constexpr int Q = 128, frames = 49152;
    constexpr double sr = 48000, tau = 6.283185307179586;
    const double c = SongNotes::hz(60), d = SongNotes::hz(62);
    std::string err;
    JValue harmony;
    const int cMaj7 = (1 << 0) | (1 << 4) | (1 << 7) | (1 << 11);
    const int dMaj = (1 << 2) | (1 << 6) | (1 << 9);
    const auto packed = [](int root, int chord) { return ((root + 1) << 24) | (chord << 12) | chord; };
    const std::string line = R"({"src":"bass","kp":2741,"kr":5,"tl":[0,)" + std::to_string(packed(0, cMaj7)) +
                             ",0.5," + std::to_string(packed(2, dMaj)) + ",1,0]}";
    if (!parseJson(line, harmony, err)) { check(false, "Harmony devices fixture reads", err); return; }
    enum Route { Track, Master, Split, Pooled };
    auto make = [&](bool hasHarmony, Route route) {
        auto g = std::make_unique<BusGraph>();
        g->quantum = g->ctx.quantum = Q;
        g->sr = g->ctx.sampleRate = sr;
        g->master = 1;
        // The chord at song beat 0.5 begins at frame 24000, not 12000.
        g->tmW = {0, 1, 2}; g->tmB = {0, .5, 1}; g->tmT = {60, 60, 60};
        if (hasHarmony) g->readHarmony(harmony);
        g->nodes.resize(2);
        auto& source = g->nodes[0];
        source.id = "tone"; source.kind = "audio"; source.vol = 1;
        source.hasSrc = true;
        source.srcL.resize(frames);
        for (int i = 0; i < frames; ++i)
            source.srcL[i] = (float)(.05 * (std::sin(tau * c * i / sr) + std::sin(tau * d * i / sr)));
        source.srcR = source.srcL;
        g->nodes[1].id = "spare"; g->nodes[1].kind = "return";
        g->masterIn.emplace_back();
        g->masterIn.back().from = 0;
        auto& chain = route == Master ? g->masterChain : source.chain;
        chain = std::make_unique<Chain>(g->ctx);
        return g;
    };
    auto echo = [&](const std::string& setting, bool hasHarmony, Route route) {
        auto g = make(hasHarmony, route);
        auto& chain = route == Master ? g->masterChain : g->nodes[0].chain;
        JValue p;
        if (!parseJson(R"({"sync":"free","time":0.03,"feedback":0,"mix":100,"lowcut":10,"highcut":12000)" + setting + "}", p, err)
            || !chain->add("delay", p, err) || !g->prepare(err)) {
            check(false, "Prepare Echo delay harmony graph", err);
            return std::vector<float>{};
        }
        std::vector<float> left(frames), right(frames);
        auto pool = route == Pooled ? std::make_unique<NodePool>(2) : nullptr;
        const uint8_t live[] = {0, 1};
        for (int pos = 0; pos < frames; pos += Q) {
            if (route == Split) {
                g->renderPlayback(pos, live);
                g->renderLive(pos, live, g->ownL.data(), g->ownR.data(), left.data() + pos, right.data() + pos);
            } else g->renderQuantum(pos, left.data() + pos, right.data() + pos, pool.get(), 2);
        }
        return left;
    };
    const auto old = echo("", true, Track);
    const auto off = echo(R"(,"chordEcho":false)", true, Track);
    const auto withoutSource = echo(R"(,"chordEcho":true)", false, Track);
    const auto same = [&](const std::vector<float>& audio) {
        return !old.empty() && audio.size() == old.size() &&
               std::memcmp(old.data(), audio.data(), old.size() * sizeof(float)) == 0;
    };
    check(same(off) && same(withoutSource), "Echo delay is bit-identical when off or without harmony");
    for (const char* type : {"delay", "tdelay", "bdelay", "vdelay", "etape"}) {
        auto stereo = [&](const char* setting, bool source) {
            auto graph = make(source, Track);
            auto& track = graph->nodes[0];
            for (float& sample : track.srcR) sample *= -.7f;
            JValue p;
            std::vector<std::array<float, Q>> output;
            if (!parseJson(setting, p, err) || !track.chain->add(type, p, err) || !graph->prepare(err)) {
                check(false, std::string(type) + ": prepare off comparison", err);
                return output;
            }
            output.resize(2 * frames / Q);
            for (int i = 0; i < frames / Q; ++i)
                graph->renderQuantum(i * Q, output[2 * i].data(), output[2 * i + 1].data());
            return output;
        };
        const auto missing = stereo("{}", true);
        const auto disabled = stereo(R"({"chordEcho":false})", true);
        const auto noSource = stereo(R"({"chordEcho":true})", false);
        const auto matches = [&](const auto& audio) {
            return !missing.empty() && audio.size() == missing.size() &&
                std::equal(missing.begin(), missing.end(), audio.begin(), [](const auto& a, const auto& b) {
                    return std::memcmp(a.data(), b.data(), Q * sizeof(float)) == 0;
                });
        };
        check(matches(disabled) && matches(noSource), std::string(type) + ": both channels match with harmony omitted, off or unavailable");
    }
    for (Route route : {Track, Master, Split, Pooled}) {
        const auto on = echo(R"(,"chordEcho":true)", true, route);
        if (old.empty() || on.size() != old.size()) continue;
        auto changeAt = [&](double hz, int start, int end) {
            double x = 0, y = 0;
            for (int i = start; i < end; ++i) {
                const double change = on[i] - old[i], phase = tau * hz * i / sr;
                x += change * std::cos(phase); y += change * std::sin(phase);
            }
            return std::hypot(x, y);
        };
        check(changeAt(d, 16000, 23000) > 1.4 * changeAt(c, 16000, 23000) &&
              changeAt(c, 32000, 45000) > 1.4 * changeAt(d, 32000, 45000),
              route == Track ? "Track repeats follow chords on the tempo map" :
              route == Master ? "Master repeats read the same harmony" :
              route == Split ? "Split playback repeats read the same harmony" : "Pooled renders read the same harmony");
        check(std::equal(on.begin(), on.begin() + 1200, old.begin()), "Harmony preserves the dry lead-in to the first repeat");
    }

    auto g = make(true, Track);
    auto& chain = *g->nodes[0].chain;
    JValue comb, body;
    if (!parseJson(R"({"psrc":"harmony","freq":261.6256,"spread":0})", comb, err) ||
        !parseJson(R"({"ksrc":"Song harmony","knote":"C3","sd":1,"kv":1})", body, err) ||
        !chain.add("comb", comb, err) || !chain.add("fila", body, err) || !chain.add("rmat", body, err) ||
        !chain.add("latt", body, err) || !g->prepare(err)) {
        check(false, "Prepare resonator harmony graph", err);
        return;
    }
    auto& bank = static_cast<cmb::Comb&>(chain.slot(0).dev->proc());
    auto& filament = static_cast<filadev::Body&>(chain.slot(1).dev->proc());
    auto& matter = static_cast<filadev::Body&>(chain.slot(2).dev->proc());
    auto& lattice = static_cast<lattdev::Lattice&>(chain.slot(3).dev->proc());
    auto at = [&](int pos, int mask, int root, int note, int voices) {
        float left[Q], right[Q];
        g->renderQuantum(pos, left, right);
        return bank.songChord.notes == mask && bank.songChord.root == root && bank.tw[voices - 1] > 0 &&
               (voices == 4 || bank.tw[voices] == 0) && filament.note == note && matter.note == note &&
               lattice.core.keyNote() == note &&
               std::all_of(left, left + Q, [](float v) { return std::isfinite(v); }) &&
               std::all_of(right, right + Q, [](float v) { return std::isfinite(v); });
    };
    check(at(0, cMaj7, 0, 60, 4), "Resonators start on C major 7");
    check(at(24064, dMaj, 2, 62, 3), "Resonators retune when play jumps into D major");
    check(at(48000, 1 << 5, 5, 65, 1), "A chord gap falls back to the song tonic");
    check(at(0, cMaj7, 0, 60, 4), "Resonators follow a loop back to C");
    check(at(24064, dMaj, 2, 62, 3), "Resonators return to D after the loop");
    g->readHarmony(JValue{});
    check(at(24064, 0, -1, 60, 1), "Resonators return to their fixed settings without harmony");
    check(magnet::EffectHarmony::now().notes == 0, "Song harmony stays within its render scope");

    // Both changes fall inside a quantum. Observe the chord on each side of the
    // exact boundary, with and without the compressor's 480 frames of latency.
    for (const int route : {0, 1, 2, 3}) {
        auto timed = make(true, route == 2 ? Master : Track);
        auto& fx = route == 2 ? timed->masterChain : timed->nodes[0].chain;
        Processor* effect = nullptr;
        JValue comp, rack;
        parseJson(R"({"look":10})", comp, err);
        if (route == 3) {
            parseJson(R"({"ch":[{"fx":[{"id":"look","type":"comp","p":{"look":10}},{"id":"comb","type":"comb","p":{"psrc":"harmony"}}]}]})", rack, err);
            if (fx->add("ftrack", rack, err))
                if (auto* inner = fx->slot(0).dev->proc().inner(1).slot) effect = &inner->dev->proc();
        } else {
            bool added = true;
            if (route == 1) added = fx->add("comp", comp, err);
            if (route == 2) {
                timed->nodes[0].chain = std::make_unique<Chain>(timed->ctx);
                added = timed->nodes[0].chain->add("comp", comp, err);
            }
            if (added && fx->add("comb", comb, err)) effect = &fx->slot(fx->size() - 1).dev->proc();
        }
        auto clock = std::make_unique<HarmonyClockProbe>();
        auto* probe = clock.get();
        if (route != 3) fx->addMade("harmony-probe", JValue{}, std::move(clock));
        if (!effect || !timed->prepare(err)) { check(false, "Prepare timed harmony chain", err); continue; }
        auto& resonator = static_cast<cmb::Comb&>(*effect);
        const int boundary = 24000 + (route == 0 ? 0 : 480);
        float left[Q], right[Q];
        timed->renderQuantum(boundary - Q - 1, left, right);
        const bool previous = resonator.songChord.root == 0;
        // The chord changes in this call, after its first sample.
        timed->renderQuantum(boundary - 1, left, right);
        check(previous && resonator.songChord.root == 2 && (route == 3 || probe->firstD == boundary) &&
              resonator.songBehind == (route == 0 ? 0 : 480),
              route == 0 ? "Comb follows the exact in-quantum chord edge" :
              route == 1 ? "Comb follows chord edges after look-ahead" :
              route == 2 ? "Master Comb follows chord edges after track compensation" :
                           "Rack Comb follows chord edges after branch look-ahead");
    }

    // Both ninth chords keep their extension and the seventh that identifies them.
    const auto voicing = [&](int notes, std::array<int, 4> expected) {
        JValue h;
        parseJson(R"({"src":"bass","kp":2741,"kr":0,"tl":[0,)" + std::to_string(packed(0, notes)) + "]}", h, err);
        g->readHarmony(h);
        float left[Q], right[Q];
        g->renderQuantum(0, left, right);
        const double comp = (1 - bank.T.a) / bank.T.a;
        for (size_t i = 0; i < expected.size(); ++i)
            if (!near(sr / (bank.Db[0][i] + comp), SongNotes::hz(60 + expected[i]), 1e-3)) return false;
        return true;
    };
    const int ninth = 1 | (1 << 2) | (1 << 4) | (1 << 7);
    check(voicing(ninth | (1 << 10), {0, 2, 4, 10}) && voicing(ninth | (1 << 11), {0, 2, 4, 11}),
          "Comb distinguishes C9 from Cmaj9 and keeps the ninth");
    check(voicing(1 | (1 << 2) | (1 << 4) | (1 << 9) | (1 << 10), {0, 4, 9, 10}) &&
          voicing(1 | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 10), {0, 3, 5, 10}),
          "Comb keeps the seventh in C13 and Cm11");
    float reported[Processor::DR_MAX];
    uint32_t seq = 0;
    JValue reference;
    parseJson(R"({"freq":220})", reference, err);
    bank.set(reference);
    check(voicing(ninth | (1 << 11), {0, 2, 4, 11}) && bank.drRead(reported, seq) == 5 && seq && near(reported[1], SongNotes::hz(60), 1e-3) &&
              near(reported[4], SongNotes::hz(71), 1e-3),
          "Comb reports the snapped root and active voices with a 220 Hz reference");
    auto& lineHistory = bank.ch[0].ln[3];
    std::fill(lineHistory.b.begin(), lineHistory.b.end(), .5);
    lineHistory.valid = bank.M + 1;
    lineHistory.on = true;
    bank.W[3] = 0;
    g->readHarmony(harmony);
    float left[Q], right[Q];
    g->renderQuantum(48000, left, right);
    check(!lineHistory.on && lineHistory.valid == 0 && lineHistory.b.front() == .5 &&
              lineHistory.tap(1, bank.M) == 0 && lineHistory.tap(0, bank.M) == 0,
          "Comb retires a voice without clearing its delay buffer or reading its old samples");
}

static void harmonyRetunes() {
    constexpr int Q = 128;
    constexpr double sr = 48000;
    RenderContext c;
    c.sampleRate = sr;
    int root = 0;
    const auto read = [](const void* at, double) -> magnet::EffectHarmony::Span {
        const int pc = *static_cast<const int*>(at);
        return {{static_cast<uint16_t>(1u << pc), 0, pc}, INFINITY};
    };
    std::string err;
    auto params = [&](const char* json) { JValue p; if (!parseJson(json, p, err)) check(false, "Read retune settings", err); return p; };
    float input[Q], left[Q], right[Q];
    int frame = 0;
    auto play = [&](Processor& p, int blocks, double hz, double level) {
        double peak = 0;
        for (int b = 0; b < blocks; b++) {
            for (int i = 0; i < Q; ++i) input[i] = (float)(level * std::sin(6.283185307179586 * hz * (frame + i) / sr));
            magnet::EffectHarmony at(&root, frame, read);
            p.winStart = frame;
            p.process(input, input, left, right, Q);
            for (int i = 0; i < Q; ++i) peak = std::max({peak, std::abs((double)left[i]), std::abs((double)right[i])});
            frame += Q;
        }
        return peak;
    };
    {
        HarmonyClockProbe input;
        input.init(params(R"({"chordEcho":true})"));
        input.songBehind = 5;
        ChordEcho reference, changed;
        const auto timed = [](const void*, double at) -> magnet::EffectHarmony::Span {
            return at < 10 ? magnet::EffectHarmony::Span{{1, 0, 0}, 10}
                           : magnet::EffectHarmony::Span{{1u << 2, 0, 2}, INFINITY};
        };
        bool matches[Q];
        double l0[Q], r0[Q];
        {
            magnet::EffectHarmony at(&root, 0, read);
            reference.prepare(input, sr, Q);
            for (int i = 0; i < Q; ++i) {
                l0[i] = r0[i] = .05;
                reference.colourAt(input, sr, i, l0[i], r0[i]);
            }
        }
        {
            magnet::EffectHarmony at(&root, 0, timed);
            changed.prepare(input, sr, Q);
            for (int i = 0; i < Q; ++i) {
                double l = .05, r = .05;
                changed.colourAt(input, sr, i, l, r);
                matches[i] = l == l0[i] && r == r0[i];
            }
        }
        check(std::all_of(matches, matches + 15, [](bool x) { return x; }) && !matches[15],
              "Repeat colouring changes on the compensated sample inside an unchanged delay block");
    }
    {
        filadev::Body p(c, "rmat");
        p.init(params(R"({"ksrc":"Song harmony","shape":"Membrane","modes":64,"knote":60,"sd":1})"));
        p.ready();
        if (!p.I) { check(false, "Resonant Matter is available"); return; }
        play(p, 8, 262, .03);
        const double builds = inst::phy2RmatProbe(p.I.get(), 9, 0, 0);
        bool reused = builds > 0;
        for (int pc : {2, 0, 2, 0}) {
            root = pc;
            play(p, 1, 262, .03);
            reused &= p.note == 60 + pc && inst::phy2RmatProbe(p.I.get(), 9, 0, 0) == builds;
        }
        check(reused, "Membrane root changes reuse all 64 mode tables");
    }
    {
        filadev::Body p(c, "rmat");
        p.init(params(R"({"ksrc":"Song harmony","shape":"Tube","knote":96,"sd":1,"tune":36,"glide":100,"mix":100})"));
        p.ready();
        root = 5;
        play(p, 84, SongNotes::hz(132), .03);
        const bool outOfRange = inst::phy2RmatProbe(p.I.get(), 0, 0, 0) == 0;
        root = 0;
        play(p, 84, SongNotes::hz(132), .03);
        const bool restored = inst::phy2RmatProbe(p.I.get(), 0, 0, 0) == 1;
        check(outOfRange && restored && play(p, 4, SongNotes::hz(132), .03) > 1e-3,
              "Resonant Matter restores its fundamental and sounds after a downward glide");
    }
    {
        filadev::Body p(c, "fila");
        p.init(params(R"({"ksrc":"Song harmony","body":"String","knote":60,"sd":1,"glide":1,"loss":20,"mix":100})"));
        p.ready();
        root = 5;
        const double ringing = play(p, 80, SongNotes::hz(65), .02);
        root = 6;
        play(p, 1, 0, 0);
        check(ringing > 1e-4 && p.note == 54 && inst::phy2FilaProbe(p.I.get(), 12, 0, 0) > 0,
              "A one millisecond Filament glide crossfades its ringing taps");
    }
    {
        lattdev::Lattice p(c);
        p.init(params(R"({"ksrc":"Song harmony","grid":"12x12","edge":"Fixed","hifi":"Off","stiff":50,"knote":84,"loss":10,"sd":1,"mix":100})"));
        p.ready();
        root = 6;
        const double ringing = play(p, 40, SongNotes::hz(78), .03);
        const auto& voice = p.core.effectVoice();
        const double gain = voice.pickupGain, last = voice.pickup[0];
        const int oldSub = voice.sub;
        root = 5;
        float zero = 0, l = 0, r = 0;
        {
            magnet::EffectHarmony at(&root, frame, read);
            p.process(&zero, &zero, &l, &r, 1);
        }
        const bool history = std::any_of(voice.dec[0], voice.dec[0] + latt::kDecN * voice.sub,
                                         [](double x) { return x != 0; });
        check(ringing > 1e-4 && oldSub == 1 && voice.sub == 2 && voice.note == 89 && history &&
              near(voice.pickupGain * oldSub / voice.sub, gain, .015 * gain) && near(voice.pickup[0], last, 1e-10),
              "Lattice keeps its pickup history and level through a ringing step-rate change");
    }
    {
        et::EchoTape p(c);
        p.init(params(R"({"kill":0,"chordEcho":true})"));
        p.ready();
        root = 0;
        play(p, 1, 0, 0);   // read the initial Empty Loop counter
        double residualL = 0, residualR = 0;
        for (int i = 0; i < 8192; ++i) {
            residualL = residualR = .1 * std::sin(6.283185307179586 * SongNotes::hz(60) * i / sr);
            p.chordEcho.colour(residualL, residualR);
        }
        residualL = residualR = 0;
        p.chordEcho.colour(residualL, residualR);
        const bool ringing = std::abs(residualL) > 1e-3;
        p.set(params(R"({"kill":1})"));
        play(p, 4, 0, 0);   // cross the instant at which the loop is emptied
        residualL = residualR = 0;
        p.chordEcho.colour(residualL, residualR);
        check(ringing && residualL == 0 && residualR == 0, "Empty Loop clears Echo Tape's ringing chord filters");
    }
}

static void harmonySceneEdits() {
    const auto harmony = [](SceneDoc d, const char* json) {
        auto head = std::make_shared<JValue>(*d.head);
        JValue h;
        std::string err;
        if (!parseJson(json, h, err)) check(false, "Read edited harmony", err);
        head->o.emplace_back("harmony", std::move(h));
        d.head = std::move(head);
        return d;
    };
    const char* inC = R"({"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]})";
    const char* inD = R"({"src":"bass","kp":2774,"kr":2,"tl":[0,52707908]})";
    const std::vector<Tr> one = {{"harmony-edit"}};
    for (const char* type : {"comb", "ftrack", "util"}) {
        const std::string settings = std::string(type) == "ftrack"
            ? R"({"ch":[{"fx":[{"id":"comb","type":"comb","p":{"psrc":"harmony"}}]}]})"
            : std::string(type) == "comb" ? R"({"psrc":"harmony"})" : "{}";
        const SceneDoc doc = scene(one, .8, R"({"id":"fx","type":")" + std::string(type) + R"(","p":)" + settings + "}");
        take(harmony(doc, inC), ++stamp, 1, false, true);
        auto& frozen = E.graph->nodes[0];
        frozen.frz = std::make_shared<FrzTake>();
        frozen.frzNext = 128;
        E.graph->frzSet(frozen, BusNode::FRZ_ON);
        take(harmony(doc, inD), ++stamp);
        const bool dependent = std::string_view(type) != "util";
        const auto& carried = E.graph->nodes[0];
        check(!carried.kmag.on && (dependent ? carried.frzM == BusNode::FRZ_WARM && carried.frzLeft == 0
                                            : carried.frzM == BusNode::FRZ_ON),
              std::string(type) + ": a live harmony edit thaws only dependent frozen audio");
    }
    for (const char* type : {"delay", "tdelay", "bdelay", "vdelay", "etape"}) {
        const std::string fx = R"({"id":"delay","type":")" + std::string(type) + R"(","p":)";
        const SceneDoc off = harmony(scene(one, .8, fx + "{}}"), inC);
        const SceneDoc on = harmony(scene(one, .8, fx + R"({"chordEcho":true}})"), inC);
        take(off, ++stamp, 1, false, true);
        const auto current = [] { return &E.graph->nodes[0].chain->slot(0).dev->proc(); };
        const Processor* before = current();
        take(on, ++stamp); block();
        const bool enabled = current() == before && current()->p.num("chordEcho") == 1;
        take(off, ++stamp); block();
        check(enabled && current() == before && current()->p.num("chordEcho") == 0,
              std::string(type) + ": live undo clears an omitted Chord-shaped repeats setting in the reused processor");
    }
    const auto rack = [&](const char* p) {
        return harmony(scene(one, .8, R"({"id":"rack","type":"ftrack","p":{"ch":[{"fx":[{"id":"delay","type":"delay","p":)" +
                                     std::string(p) + "}] }]}}"), inC);
    };
    const SceneDoc oldRack = rack("{}");
    const SceneDoc newRack = rack(R"({"chordEcho":true})");
    take(oldRack, ++stamp, 1, false, true);
    const auto inner = []() -> Processor* {
        auto* slot = E.graph->nodes[0].chain->slot(0).dev->proc().inner(0).slot;
        return slot ? &slot->dev->proc() : nullptr;
    };
    const auto* before = inner();
    take(newRack, ++stamp); block();
    const bool enabled = before && inner() == before && before->p.num("chordEcho") == 1;
    take(oldRack, ++stamp); block();
    check(enabled && inner() == before && before->p.num("chordEcho") == 0,
          "Live undo clears Chord-shaped repeats in a reused Rack delay");
}

static void monitorSceneSwap() {
    constexpr int Q = 128;
    auto old = std::make_shared<BusGraph>();
    BusGraph next;
    std::vector<float> input(Q, 0.5f), L(Q), R(Q);
    for (BusGraph* g : {old.get(), &next}) {
        g->quantum = Q;
        g->nodes.resize(1);
        g->nodes[0].id = "monitor";
        std::string err;
        if (!g->prepare(err)) { check(false, "monitor scene prepares", err); return; }
        g->monIn = input.data();
        g->monCh = g->monStride = 1;
    }
    BusNode& before = old->nodes[0];
    before.monAdd = before.monOn = true;
    old->renderQuantum(0, L.data(), R.data());

    std::vector<StPlan> plan;
    std::vector<int> master;
    if (!stPlan(old.get(), &next, plan, master, false, {}) || plan.size() != 1) {
        check(false, "monitor track is matched across the scene edit");
        RenderContext::bars() = nullptr;
        return;
    }
    std::vector<Eng::ParMsg> messages;
    stCarry(old.get(), &next, plan, master, Q, old, SC_EDIT, {}, messages);

    BusNode& after = next.nodes[0];
    after.monAdd = after.monOn = true;
    after.monGain = 0.25f;
    next.renderQuantum(Q, L.data(), R.data());
    // the gain glides inside the input stage, and the scene swap's own seam may smooth the step further: from the old level down to the new, never up
    check(after.oL.front() <= 0.5f && after.oL.front() > 0.49f && std::fabs(after.oL.back() - 0.125f) < 0.005f && std::is_sorted(after.oL.rbegin(), after.oL.rend()) && after.oR == after.oL,
          "additive monitoring glides from its last gain across a scene edit");
    RenderContext::bars() = nullptr;
}

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "."; std::filesystem::create_directories(dir);
    thal::setSink([](const std::string&) {}, [] {});
    E.rate = 48000; SincTable::get();
    livePedalOverflow();
    magnetTimingAndOwnership();
    harmonyDevices();
    harmonyRetunes();
    harmonySceneEdits();
    monitorSceneSwap();
    const std::vector<Tr> two = {{"a", .5, {{"x", 0}}}, {"b", 0}};
    take(scene(two), ++stamp, 1, false, true);
    // The scene load keeps the running playhead. Start at the note-on for the level checks.
    playAt(0, 0);
    some();

    {   // the command thread is busy: it has its lock all the while
        std::lock_guard<std::mutex> busy(E.cmdM);
        const int n = dial("[{\"n\":\"a\",\"k\":\"vol\",\"v\":0.3}]"); block();
        check(n == 1 && near(vol("a"), .3), "a dial is in the next block while the command thread is busy", num(vol("a")));
    }
    for (const bool whole : {false, true}) {
        const std::string w = whole ? ", all made anew" : ", an edit";
        take(scene(two), ++stamp, 1, whole); some(); check(near(vol("a"), .5), "a scene that has the value wins" + w, num(vol("a")));
        const uint64_t made = ++stamp; dial("[{\"n\":\"a\",\"k\":\"vol\",\"v\":0.2}]");
        take(scene(two, whole ? .8 : .7), made, 1, whole); block(); check(near(vol("a"), .2), "a value newer than the scene stays" + w, num(vol("a")));
        some(); check(near(vol("a"), .2), "and goes on staying" + w);
        dial("[{\"n\":\"a\",\"k\":\"vol\",\"v\":0.9}]", 1, true, made - 1); some(); check(near(vol("a"), .2), "an older value that comes late changes nothing" + w, num(vol("a")));
        auto t = two; t[0].vol = .6; take(scene(t), ++stamp, 1, whole); some(); check(near(vol("a"), .6) && VS.at.empty(), "the next scene has it again, no slot is left" + w, num(vol("a")) + ", " + std::to_string(VS.at.size()) + " slots");
    }
    {   // a track that is only in the scene to come
        const uint64_t made = ++stamp; const int n = dial("[{\"n\":\"c\",\"k\":\"vol\",\"v\":0.25}]"); auto t = two; t.push_back({"c", 0});
        take(scene(t), made); some(); check(n == 0 && near(vol("c"), .25), "a value for a track that is still to come", num(vol("c")));
    }
    {   // effects: heard by their level. "y" stands before "x" in the scene to come
        take(scene(two), ++stamp, 1, true); const double l0 = level();
        dial("[{\"n\":\"a\",\"k\":\"fx\",\"i\":0,\"p\":{\"gain\":-20}}]"); const double l1 = level(); check(near(l1 - l0, -20, .5), "an effect's knob by its place", num(l1 - l0) + " dB");
        dial("[{\"n\":\"a\",\"k\":\"fx\",\"i\":0,\"d\":\"x\",\"p\":{\"gain\":0}}]"); const double l2 = level(); check(near(l2 - l0, 0, .5), "and by its id", num(l2 - l0) + " dB");
        for (const bool whole : {false, true}) {
            take(scene(two), ++stamp, 1, true); auto t = two; t[0].fx = {{"y", -6}, {"x", 0}}; const uint64_t made = ++stamp;
            const int byId = dial("[{\"n\":\"a\",\"k\":\"fx\",\"i\":1,\"d\":\"x\",\"p\":{\"gain\":-20}}]", 1, false);
            const double a = level(); take(scene(t), made, 1, whole); const double b = level();
            check(byId == 1 && near(a - l0, -20, .5) && near(b - l0, -26, .5), std::string("an effect by its id, before and after another comes in front of it") + (whole ? ", all made anew" : ""), num(a - l0) + ", " + num(b - l0) + " dB");
            take(scene(two), ++stamp, 1, true); const uint64_t made2 = ++stamp;
            const int place = dial("[{\"n\":\"a\",\"k\":\"fx\",\"i\":0,\"p\":{\"gain\":-14}}]", 1, false);
            const double c = level(); take(scene(t), made2, 1, whole); const double d = level();
            check(place == 0 && near(c - l0, 0, .5) && near(d - l0, -14, .5), std::string("an effect by a place of the coming scene waits for it") + (whole ? ", all made anew" : ""), num(c - l0) + ", " + num(d - l0) + " dB");
        }
    }
    {   // a modulated knob's own value, and lists of lanes
        take(scene(two), ++stamp, 1, true); const std::string lanes = "[{\"n\":\"@master\",\"k\":\"gain\",\"pts\":[],\"b\":1,\"map\":[0,1],\"mods\":[{\"t\":\"lfo\",\"sh\":\"sine\",\"rt\":1,\"amt\":0,\"d\":0}]}]";
        std::string r = thal::setAuto(lanes, ++stamp); const double l0 = level();
        JValue e; std::string err; parseJson("{\"n\":\"@master\",\"k\":\"gain\",\"b\":0.1}", e, err);
        const uint64_t made = ++stamp; { std::lock_guard<std::mutex> busy(E.cmdM); thal::setBase(e, ++stamp, 1); level(.05); }
        const double l1 = level(); check(near(l1 - l0, -20, .5), "a modulated knob's own value while the command thread is busy", num(l1 - l0) + " dB; " + r);
        take(scene(two), made, 1, true); const double l2 = level(); check(near(l2 - l0, -20, .5), "it goes on in a song made anew", num(l2 - l0) + " dB");
        thal::setAuto(lanes, made); const double l3 = level(); check(near(l3 - l0, -20, .5), "a list of lanes made before it does not undo it", num(l3 - l0) + " dB");
        thal::setAuto(lanes, ++stamp); const double l4 = level(); check(near(l4 - l0, 0, .5), "one made after it does", num(l4 - l0) + " dB");
        thal::setAuto("[]", ++stamp);
    }
    {   // another song with a track of the same name
        take(scene(two), ++stamp); const uint64_t made = ++stamp; const int n = dial("[{\"n\":\"a\",\"k\":\"vol\",\"v\":0.11}]", 2); some();
        check(n == 0 && near(vol("a"), .5), "a value for the song that is being opened leaves this one alone", num(vol("a")));
        take(scene(two), made, 2, false, true); some(); check(near(vol("a"), .11), "and is there when that song is", num(vol("a")));
        dial("[{\"n\":\"a\",\"k\":\"vol\",\"v\":0.9}]", 1); some(); check(near(vol("a"), .11), "a late one for the song before changes nothing", num(vol("a")));
    }
    {   // Detail plays a render of what reaches it: a dial in front of it takes that away at once, and only a scene that has the dial's value may bring it back
        stopNow(true); notes = "\"l\":8,\"off\":0,\"notes\":[{\"s\":0,\"l\":7"; const std::string dt = "{\"id\":\"D\",\"type\":\"detail\",\"p\":{\"_nbid\":\"D\",\"cla\":50}}";
        const std::vector<Tr> one = {{"a", .5, {{"x", 0}}}}; const SceneDoc d = scene(one, .8, dt); take(d, ++stamp, 2, true); stopNow(true); some();
        for (int k = 0; k < 40 && dtlAll(E.graph).size() == 1 && !dtlAll(E.graph)[0].dev->st->playing(); k++) { commandLine("{\"cmd\":\"detail\",\"maxMB\":200}"); for (int w = 0; w < 200 && E.bouncing; w++) std::this_thread::sleep_for(std::chrono::milliseconds(20)); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
        auto plays = [] { const auto v = dtlAll(E.graph); return v.size() == 1 && v[0].dev->st->playing(); };
        check(plays(), "Detail is recorded");
        for (const bool whole : {false, true}) {
            const uint64_t made = ++stamp; { std::lock_guard<std::mutex> busy(E.cmdM); dial("[{\"n\":\"a\",\"k\":\"fx\",\"i\":0,\"p\":{\"gain\":-9}}]", 2); check(!plays(), "a dial in front of it takes the render away while the command thread is busy"); }
            thal::setAuto("[]", ++stamp); check(!plays(), "a new list of lanes does not bring it back");
            take(d, made, 2, whole); check(!plays(), std::string("nor does a scene from before the dial") + (whole ? ", all made anew" : ""));
            take(d, ++stamp, 2); check(plays(), "one from after it, with the old value again, does");
        }
        thal::setAuto("[]", ++stamp); check(plays(), "and it stays"); notes = "\"l\":4000,\"off\":0,\"notes\":[{\"s\":0,\"l\":3999";
    }
    {   // a heavy song made anew while it plays: a dial every 3 ms, straight and over the command lock
        std::vector<Tr> t; for (int i = 0; i < 80; i++) t.push_back({"t" + std::to_string(i), .01, {{"g", 0}}});
        const std::string rv = "{\"id\":\"r\",\"type\":\"reverb\",\"p\":{}},{\"id\":\"d\",\"type\":\"delay\",\"p\":{}}"; const SceneDoc d = scene(t, .8, rv);
        take(d, ++stamp, 3, false, true);
        std::atomic<bool> stop{false}; std::thread sound([&] { while (!stop) { block(); std::this_thread::sleep_for(std::chrono::microseconds(300)); } });
        double worst[2] = {}, load[2] = {}; bool stays = true; int moves[2] = {};
        for (const int old : {1, 0}) for (int round = 0; round < 4; round++) {
            std::atomic<bool> done{false}; const uint64_t made = ++stamp; double ms = 0;
            std::thread cmd([&] { const auto a = std::chrono::steady_clock::now(); take(d, made, 3, true); ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); done = true; });
            std::this_thread::sleep_for(std::chrono::milliseconds(2)); double v = .02;
            while (!done) {
                v = v >= .9 ? .02 : v + .001; const std::string l = "[{\"n\":\"t7\",\"k\":\"vol\",\"v\":" + std::to_string(v) + "}]";
                const auto a = std::chrono::steady_clock::now(); if (old) thal::setValues(l); else dial(l, 3);
                worst[old] = std::max(worst[old], std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count()); moves[old]++;
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            cmd.join(); load[old] = std::max(load[old], ms); std::this_thread::sleep_for(std::chrono::milliseconds(60));
            auto is = [&] { std::lock_guard<std::mutex> l(valM); std::lock_guard<std::mutex> p(E.parM); return near(vol("t7"), v, 2e-3); };
            if (!old) { for (int k = 0; k < 400 && !is(); k++) std::this_thread::sleep_for(std::chrono::milliseconds(25)); std::this_thread::sleep_for(std::chrono::milliseconds(100)); stays = stays && is(); }   // (a sanitizer's block takes long: it may still be on its way)
        }
        stop = true; sound.join();
        check(stays, "the last value of a dial that moved during the load is the one that stays");
        check(moves[0] >= 8 && worst[0] < load[0] / 4, "a dial does not wait for the load", "80 tracks, load " + num(load[0]) + " ms: longest wait " + num(worst[0]) + " ms in " + std::to_string(moves[0]) + " moves; over the command lock " + num(worst[1]) + " ms");
    }
    {
        stopNow(true);
        some();
        auto d = scene({{"magnet"}});
        auto head = std::make_shared<JValue>(*d.head);
        auto track = std::make_shared<JValue>(*d.nodes.front());
        JValue harmony, settings;
        std::string err;
        check(parseJson(R"({"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]})", harmony, err) &&
              parseJson(R"({"on":true,"mode":"chord","strength":"strict"})", settings, err), "live magnet fixture reads");
        head->o.emplace_back("harmony", harmony);
        track->o.emplace_back("kmag", settings);
        d.head = head;
        d.nodes.front() = track;
        check(thal::applyScene(d, true, 4, ++stamp).compare(0, 9, "\"ok\":true") == 0, "load the live Key Magnet scene");
        auto event = [](int kind, int p, float v) {
            BusGraph* g = E.graph;
            Eng::LiveEv e;
            e.ns = steadyNs(); e.kind = kind; e.a = p; e.v = v;
            applyLiveOne(g, g->find("magnet"), e, e.ns, 0, 0);
        };
        auto trackNow = []() -> const BusNode& { return E.graph->nodes[(size_t)E.graph->find("magnet")]; };
        event(LV_ON, 61, .8);
        event(LV_MAGNET_BYPASS, 0, 1);
        event(LV_MON, 66 | 2 << 8, .8);
        check(trackNow().liveHeld[60] == 1 && trackNow().npMainP[2] == 66 && trackNow().heldKeys() == 2,
              "plain keys and MPE use the engine's live path, with momentary bypass");
        event(LV_MAGNET_BYPASS, 0, 0);
        auto off = std::make_shared<JValue>(*track);
        for (auto& [key, value] : off->o.back().second.o) if (key == "on") value.b = false;
        d.nodes.front() = off;
        check(thal::applyScene(d, false, 4, ++stamp).compare(0, 9, "\"ok\":true") == 0, "publish Key Magnet off");
        check(trackNow().keyPitch(61) == 60 && trackNow().npMainP[2] == 66 && !trackNow().kmag.on,
              "changing the track setting keeps each held key at its sounding pitch");
        event(LV_OFF, 61, 0);
        event(LV_MOFF, 66 | 2 << 8, 0);
        check(trackNow().heldKeys() == 0, "live releases still address their original voices after a settings edit");
        event(LV_ON, 61, .8);
        thal::live("magnet", thal::Live::On, 64, .8f);
        E.lvLost = true;
        applyLive(E.graph, E.graph->quantum, E.graph->quantum);
        applyLiveDeferred(E.graph);
        check(E.lvLaterN == 0 && trackNow().heldKeys() == 0, "lost input clears both pending attacks and sounding keys");

        auto& learned = E.graph->nodes[(size_t)E.graph->find("magnet")];
        using S = magnet::Strength;
        learned.kmag.on = true;
        learned.kmag.pull.strength = S::Auto;
        thal::magnetStrength("magnet", 11, (int)S::Strict);
        thal::watchNotes("magnet");
        const auto first = E.lvW.load();
        thal::live("magnet", thal::Live::On, 65, .8f, 0, 0, 11);
        thal::live("magnet", thal::Live::FingerOn, 65, .8f, 2, 0, 22);
        const bool queued = E.lvW.load() == first + 2;
        check(queued && E.liveQ[first % Eng::LIVEN].strength == S::Strict &&
              E.liveQ[(first + 1) % Eng::LIVEN].strength == S::Gentle,
              "plain and MPE attacks carry their own input's local Auto strength");
        if (queued) {
            const auto one = E.liveQ[first % Eng::LIVEN];
            const auto two = E.liveQ[(first + 1) % Eng::LIVEN];
            const int node = E.graph->find("magnet");
            applyLiveOne(E.graph, node, one, one.ns, 0, 0);
            event(LV_MAGNET_BYPASS, 19, 1);
            applyLiveOne(E.graph, node, two, two.ns, 0, 0);
            std::vector<thal::PlayedNote> notes;
            thal::playedNotes(notes);
            const auto correction = std::find_if(notes.begin(), notes.end(), [](const auto& n) { return n.player == 11; });
            const auto bypass = std::find_if(notes.begin(), notes.end(), [](const auto& n) { return n.player == 22; });
            check(correction != notes.end() && correction->original == 65 && correction->pitch == 64 && correction->corrected &&
                  bypass != notes.end() && bypass->pitch == 65 && bypass->bypassGesture == 19 && !bypass->corrected,
                  "note reports distinguish a correction and a bypassed note and retain the correct player");
        }
        thal::watchNotes("");
        thal::magnetStrength("magnet", 11, 0);
        E.lvLost = true;
        applyLive(E.graph, E.graph->quantum, E.graph->quantum); // clear the test attacks and release both voices
        applyLiveDeferred(E.graph);
    }
    {
        stopNow(true);
        some();
        auto d = scene({{"lead"}, {"middle"}, {"follow"}});
        auto head = std::make_shared<JValue>(*d.head);
        JValue harmony;
        std::string err;
        check(parseJson(R"({"src":"bass","kp":2741,"kr":0,"tl":[0,17371281]})", harmony, err), "leader harmony fixture reads");
        head->o.emplace_back("harmony", harmony);
        d.head = head;
        auto follow = [&](size_t track, const char* source, const char* leader) {
            JValue settings;
            const std::string json = std::string(R"({"on":true,"mode":"chord","strength":"strict","source":")") +
                source + R"(","leader":")" + leader + "\"}";
            check(parseJson(json, settings, err), "leader settings read");
            auto node = std::make_shared<JValue>(*d.nodes[track]);
            if (node->get("kmag")) {
                for (auto& field : node->o) if (field.first == "kmag") field.second = settings;
            } else node->o.emplace_back("kmag", settings);
            d.nodes[track] = node;
        };
        auto publish = [&](bool fresh) {
            return thal::applyScene(d, fresh, 5, ++stamp).compare(0, 9, "\"ok\":true") == 0;
        };
        follow(0, "song", "");
        follow(1, "auto", "lead");
        follow(2, "auto", "middle");
        if (const bool loaded = publish(true); loaded) {
            auto node = [](const char* id) -> BusNode& { return E.graph->nodes[(size_t)E.graph->find(id)]; };
            auto event = [](const char* id, int kind, int p, int sample = 0, uint32_t player = 0, int channel = 0, float val = .8f) {
                Eng::LiveEv e;
                std::strcpy(e.id, id);
                e.ns = steadyNs(); e.kind = kind; e.a = p; e.v = val; e.player = player; e.channel = channel;
                applyLiveTo(E.graph, e, e.ns, sample, 0);
            };
            E.graph->beginMagnetBlock(0);
            event("lead", LV_MON, 61 | 2 << 8);
            event("follow", LV_ON, 61);
            check(node("lead").liveLast == 60 && node("follow").keyPitch(61) == 61,
                  "a silent intermediate leader inherits the upstream player's original MPE pitch");
            event("middle", LV_ON, 65);
            event("follow", LV_ON, 64);
            check(node("follow").keyPitch(64) == 65, "the closest held leader wins");
            event("middle", LV_OFF, 65);
            event("lead", LV_MOFF, 2 << 8);
            event("follow", LV_ON, 63);
            check(node("follow").keyPitch(63) == 64 && node("follow").keyPitch(64) == 65,
                  "Auto returns to the written chord on a new attack while the earlier pitch stays held");
            follow(2, "track", magnet::pushSource);
            check(publish(false), "switch the follower to Push only");
            event("follow", LV_OFF, 64);
            check(!node("follow").liveHeld[65] && node("follow").keyPitch(61) == 61,
                  "a source edit carries the original release mapping");
            event("follow", LV_ON, 66);
            check(node("follow").keyPitch(66) == 66, "an idle Push-only cable passes the input pitch");
            const int packed = magnet::packVoicing(std::array<int, 2>{61, 68});
            E.graph->beginMagnetBlock(0);
            event(magnet::pushSource, LV_ON, packed, 24);
            event(magnet::pushSource, LV_ON, packed, 28);
            event(magnet::pushSource, LV_OFF, packed, 32);
            event("follow", LV_ON, 67, 36);
            check(node("follow").keyPitch(67) == 68 &&
                  E.graph->magnetSource(node("follow"), 0, 0, false, 8).leader == -2,
                  "one Push pad can release a shared voicing and an earlier sample sees no future chord");
            event(magnet::pushSource, LV_OFF, packed, 40);
            event("follow", LV_ON, 64, 44);
            check(node("follow").keyPitch(64) == 64 && node("follow").keyPitch(67) == 68,
                  "the last Push release removes the voicing and leaves follower notes held");

            const auto pushA = magnet::pushSourceFor("push-a"), pushB = magnet::pushSourceFor("push-b");
            follow(1, "track", pushB.c_str());
            follow(2, "track", pushA.c_str());
            check(publish(false), "attach two distinct Push harmony sources");
            E.graph->beginMagnetBlock(0);
            event(pushA.c_str(), LV_ON, magnet::packVoicing(std::array<int, 3>{60, 64, 67}));
            event(pushB.c_str(), LV_ON, magnet::packVoicing(std::array<int, 3>{66, 70, 73}));
            event("follow", LV_ON, 66);
            event("middle", LV_ON, 66);
            check(node("follow").keyPitch(66) == 67 && node("middle").keyPitch(66) == 66,
                  "Push B cannot add notes to Push A's harmony");
            event(pushA.c_str(), LV_PANIC, 0);
            check(E.graph->magnetSource(node("follow"), 0, 0, false, 0).leader == -2 &&
                  E.graph->magnetSource(node("middle"), 0, 0, false, 0).active().notes == 0x442,
                  "unplugging one Push leaves the other source available");

            follow(2, "auto", "lead");
            check(publish(false), "return the follower to an ordinary keyboard leader");
            E.graph->beginMagnetBlock(0);
            event("lead", LV_ON, 61, 0, 11);
            event("lead", LV_ON, 61, 0, 22);
            event("lead", LV_OFF, 61, 0, 11);
            event("follow", LV_ON, 60);
            check(node("lead").keyPitch(61, 22) == 60 && node("follow").keyPitch(60) == 61,
                  "a second keyboard remains a leader when the first releases the same key");
            event("lead", LV_CC, 64, 0, 22, 0, 1);
            event("lead", LV_OFF, 61, 0, 22);
            const auto pedal = E.graph->magnetSource(node("follow"), 0, 0, false, 0);
            event("lead", LV_CC, 64, 0, 22, 0, 0);
            const auto raised = E.graph->magnetSource(node("follow"), 0, 0, false, 0);
            JValue clip;
            const bool read = parseJson(R"([{"s":0,"l":4,"notes":[{"p":61,"s":0,"l":1}],
                                             "cc":{"64":[{"b":0.5,"v":1},{"b":3,"v":0}]}}])", clip, err);
            std::vector<NoteEv> notes;
            sceneClipNotes(clip, 24000, false, notes, nullptr);
            LeaderClips playback;
            playback.add(notes);
            playback.prepare();
            uint16_t pedalClip = 0, raisedClip = 0;
            int low = 128;
            playback.held(48000, 0, pedalClip, low);
            playback.held(72000, 0, raisedClip, low);
            check(read && pedal.active().notes == (1 << 1) && pedalClip == pedal.active().notes &&
                  raised.active().notes == 0x091 && !raisedClip,
                  "live and clip leader harmony agree before and after pedal-up");

            follow(2, "chord", "lead");
            check(publish(false), "use interpreted leader chords");
            E.graph->beginMagnetBlock(0);
            for (int p : {60, 64, 67}) event("lead", LV_ON, p);
            for (int i = 0; i < 20; ++i) E.graph->beginMagnetBlock(0);
            for (int p : {60, 64, 67}) event("lead", LV_OFF, p);
            event("lead", LV_ON, 65);
            event("follow", LV_ON, 60, 16);
            check(node("follow").keyPitch(60) == 60, "the first finger of a new chord keeps the settled harmony");
            event("lead", LV_ON, 69, 32);
            event("lead", LV_ON, 72, 48);
            for (int i = 0; i < 20; ++i) E.graph->beginMagnetBlock(0);
            check(E.graph->magnetSource(node("follow"), 0, 0, false, 0).active().notes == 0x221,
                  "a complete new chord takes over after the recognition window");
        } else check(false, "load the leader chain");
    }
    printf("%d checks, %d failed\n", good + bad, bad); fflush(stdout);
    std::_Exit(bad ? 1 : 0);
}
