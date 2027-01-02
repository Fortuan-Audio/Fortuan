// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Play live notes into the real engine callback and count them at the instrument.
#include "../engine/thalamus/engine.cpp"
#include <array>

namespace {
constexpr int quantum = 128;
constexpr int notesPerBatch = 100;
constexpr int totalNotes = 1'000'000;
constexpr int pitches = 128;
const std::array<std::string, 2> tracks = {"left", "right"};

struct NoteProbe : al::inst::Instrument {
    std::array<int, pitches> ons{}, offs{};
    std::array<bool, pitches> held{};

    const std::vector<al::inst::ParamInfo>& params() const override {
        static const std::vector<al::inst::ParamInfo> none;
        return none;
    }
    void onNoteOn(int pitch, double) override { ++ons.at(pitch); held.at(pitch) = true; }
    void onNoteOff(int pitch) override { ++offs.at(pitch); held.at(pitch) = false; }
    void onAllOff() override { held.fill(false); }
    void renderSpan(float* left, float* right, int frames) override {
        std::fill_n(left, frames, 0.f);
        std::fill_n(right, frames, 0.f);
    }
};

struct Counts {
    int lostOn = 0, lostOff = 0, extraOn = 0, extraOff = 0;
    int wentSilent = 0, stillHeld = 0;

    void check(NoteProbe& probe, int pitch, bool expectedOn, bool expectedOff, bool expectedHeld) {
        const int onDiff = probe.ons[pitch] - expectedOn;
        const int offDiff = probe.offs[pitch] - expectedOff;
        lostOn += std::max(0, -onDiff);
        lostOff += std::max(0, -offDiff);
        extraOn += std::max(0, onDiff);
        extraOff += std::max(0, offDiff);
        wentSilent += expectedHeld && !probe.held[pitch];
        stillHeld += !expectedHeld && probe.held[pitch];
        probe.ons[pitch] = probe.offs[pitch] = 0;
    }
};

std::unique_ptr<BusGraph> reviewLiveGraph(const char* clips = "[]") {
    auto head = std::make_shared<JValue>();
    auto follower = std::make_shared<JValue>();
    auto leader = std::make_shared<JValue>();
    std::string err;
    if (!parseJson(R"({"sr":48000,"quantum":128,"bpm":120,"inputs":{"@master":[{"from":"follower"},{"from":"leader"}]}})", *head, err) ||
        !parseJson(std::string(R"({"id":"follower","kind":"midi","inst":{"preset":"million-notes-probe"},
            "kmag":{"on":true,"mode":"chord","source":"track","leader":"leader","strength":"strict","held":"move"},"clips":)") + clips + "}", *follower, err) ||
        !parseJson(R"({"id":"leader","kind":"midi","magnetPitched":true,"inst":{"preset":"million-notes-probe"},"clips":[]})", *leader, err)) {
        std::printf("FAIL Key Magnet fixture: %s\n", err.c_str());
        return {};
    }
    auto graph = std::make_unique<BusGraph>();
    size_t frames = 0;
    if (loadScene(SceneDoc{head, {follower, leader}, {}}, *graph, frames, {}, err)) return graph;
    std::printf("FAIL Key Magnet graph: %s\n", err.c_str());
    return {};
}

Eng::LiveEv liveReviewEvent(const char* track, int kind, int pitch, int off, float velocity = .8f) {
    Eng::LiveEv e{};
    std::strncpy(e.id, track, sizeof e.id - 1);
    e.kind = kind;
    e.a = pitch;
    e.v = velocity;
    e.player = 1;
    e.at = (int64_t)std::ceil(off * 1e9 / 48000);
    e.ns = e.at;
    return e;
}

void liveReviewQuantum(BusGraph& g, long frame, std::initializer_list<Eng::LiveEv> events) {
    std::copy(events.begin(), events.end(), E.lvLater);
    E.lvT0 = 0;
    E.lvLaterN.store((int)events.size());
    g.beginMagnetBlock(frame);
    applyLiveQuantum(&g, 0, frame);
}

bool magnetControllerBeforeKey() {
    auto g = reviewLiveGraph();
    if (!g) return false;
    g->costsInit();
    std::array<std::atomic<uint8_t>, 2> selected{};
    selected[0].store(1); // selected after Play and never armed
    selected[1].store(0);
    g->played = selected.data();
    g->playedN = 2;
    g->nodes[0].delay = 4096;
    liveReviewQuantum(*g, 8192, {liveReviewEvent("follower", LV_CC, 1, 16), liveReviewEvent("follower", LV_ON, 60, 80)});
    const bool passed = g->isLow(0) && g->nodes[0].heldPlace == 4096 && g->nodes[0].liveKeyCount == 1;
    float l[quantum], r[quantum];
    g->renderQuantum(8192, l, r);
    liveReviewQuantum(*g, 8320, {liveReviewEvent("follower", LV_OFF, 60, 0)});
    g->renderQuantum(8320, l, r);
    std::printf("%s controller before first key still engages reduced latency for the quantum\n", passed ? "PASS" : "FAIL");
    return passed;
}

bool magnetSimultaneousKeys() {
    bool passed = true;
    for (int off : {0, 64}) for (bool followerFirst : {false, true}) {
        auto g = reviewLiveGraph();
        if (!g) return false;
        float l[quantum], r[quantum];
        liveReviewQuantum(*g, 0, {liveReviewEvent("leader", LV_ON, 60, 0)});
        g->renderQuantum(0, l, r);
        const auto up = liveReviewEvent("leader", LV_OFF, 60, off);
        const auto lead = liveReviewEvent("leader", LV_ON, 62, off);
        const auto follow = liveReviewEvent("follower", LV_ON, 61, off);
        if (followerFirst) liveReviewQuantum(*g, 128, {follow, up, lead});
        else liveReviewQuantum(*g, 128, {up, lead, follow});
        g->renderQuantum(128, l, r);
        passed &= g->nodes[0].keyPitch(61, 1) == 62;
        liveReviewQuantum(*g, 256, {liveReviewEvent("leader", LV_OFF, 62, 0), liveReviewEvent("follower", LV_OFF, 61, 0)});
        g->renderQuantum(256, l, r);
        passed &= !static_cast<NoteProbe&>(*g->nodes[0].inst).held[62];
    }
    std::printf("%s simultaneous leader and follower strikes use final harmony in both orders at sample 0 and 64\n", passed ? "PASS" : "FAIL");
    return passed;
}

bool magnetClipModulation() {
    auto g = reviewLiveGraph(R"([{"s":0,"l":1,"notes":[{"s":0.000416667,"l":0.005,"p":60}]}])");
    if (!g) return false;
    Eng::AutoSet mod;
    mod.g = g.get();
    mod.lanes.resize(1);
    mod.lanes[0].node = 0;
    mod.src.resize(2);
    mod.src[0].node = mod.src[1].node = 0;
    mod.src[0].rt = 1;
    mod.src[1].type = ModGraph::ENV;
    mod.ss = std::make_unique<ModGraph::SrcSt[]>(2);
    mod.ls = std::make_unique<ModGraph::LaneSt[]>(1);
    liveReviewQuantum(*g, 0, {liveReviewEvent("follower", LV_CC, 1, 80)});
    const bool advanced = g->nodes[0].notePos == 1;
    applyAutoSet(&mod, g.get(), 0, false);
    const double trigger = mod.ss[0].trig.load();
    const bool first = std::abs(trigger - 10. / 48000) < 1e-9 && mod.ss[1].gate.load() == 130;
    float l[quantum], r[quantum];
    g->renderQuantum(0, l, r);
    applyAutoSet(&mod, g.get(), 128, false);
    const bool passed = advanced && first && mod.ss[0].trig.load() == trigger && mod.ss[1].gate.load() == 130;
    std::printf("%s note LFO and envelope see a clip attack consumed before modulation and see it once\n", passed ? "PASS" : "FAIL");
    return passed;
}

bool magnetHeldNotes() {
    auto head = std::make_shared<al::JValue>();
    auto track = std::make_shared<al::JValue>();
    std::string err;
    if (!al::parseJson(R"({"sr":48000,"quantum":128,"bpm":120,
        "harmony":{"src":"bass","kp":2741,"kr":0,"tl":[0,17371281,0.0125,34742562]},
        "inputs":{"@master":[{"from":"held"}]}})", *head, err) ||
        !al::parseJson(R"({"id":"held","kind":"midi","inst":{"preset":"million-notes-probe"},"clips":[],
        "kmag":{"on":true,"mode":"chord","strength":"strict","source":"auto","leader":"@push-chords"}})", *track, err)) {
        std::fprintf(stderr, "FAIL held-note scene: %s\n", err.c_str());
        return false;
    }
    al::SceneDoc doc{head, {track}, {}};
    auto graph = std::make_unique<al::BusGraph>();
    size_t frames = 0;
    if (!loadScene(doc, *graph, frames, {}, err)) {
        std::fprintf(stderr, "FAIL held-note graph: %s\n", err.c_str());
        return false;
    }
    auto& node = graph->nodes.front();
    auto& probe = static_cast<NoteProbe&>(*node.inst);
    const auto playing = E.playing.exchange(true);
    long frame = 0;
    float l[quantum], r[quantum];
    auto event = [&](int kind, int pitch, int off, uint32_t player = 1, float value = .75f) {
        Eng::LiveEv e{};
        e.kind = kind; e.a = pitch; e.v = value; e.player = player;
        e.ns = frame * 20833 + off * 20833;
        applyLiveOne(graph.get(), 0, e, e.ns, off, frame);
    };
    auto begin = [&] { graph->beginMagnetBlock(frame); };
    auto render = [&] { graph->renderQuantum(frame, l, r); frame += quantum; };
    auto soundingMatchesOwners = [&] {
        for (int p = 0; p < pitches; ++p)
            if (probe.held[p] != node.liveSounds(p)) return false;
        return true;
    };
    auto silent = [&] {
        return !std::any_of(probe.held.begin(), probe.held.end(), [](bool down) { return down; }) &&
               node.heldKeys() == 0 && E.liveHeldN == 0 && soundingMatchesOwners();
    };

    using al::magnet::Held;
    constexpr Held policies[]{Held::Hold, Held::Restrike, Held::Stop};
    bool choices = true;
    for (const Held policy : policies) {
        frame = 0;
        node.kmag.pull.held = policy;
        begin();
        event(LV_ON, 60, 16);
        render();
        begin(); render();
        begin(); render(); // sample 44 of this block is the chord edge
        const int expected = policy == Held::Hold ? 60 : policy == Held::Restrike ? 61 : -1;
        choices &= node.keyPitch(60, 1) == expected && soundingMatchesOwners();
        if (expected >= 0) choices &= probe.held[expected];
        begin();
        event(LV_OFF, 60, 87);
        render();
        choices &= silent();
    }
    std::printf("%s all three live held-note choices and their key-ups\n", choices ? "PASS" : "FAIL");

    frame = 0;
    node.kmag.pull.held = Held::Restrike;
    begin();
    event(LV_ON, 60, 16, 1);
    event(LV_ON, 61, 32, 2);
    event(LV_CC, 64, 40, 1, 1);
    event(LV_OFF, 60, 50, 1);
    render();
    begin(); render();
    begin(); render();
    const bool separate = probe.held[60] && probe.held[61] &&
                          node.keyPitch(60, 1) == 60 && node.keyPitch(61, 2) == 61;
    node.kmag.pull.mode = al::magnet::Mode::Off;
    begin();
    event(LV_CC, 64, 50, 1, 0);
    render();
    const bool raised = !probe.held[60] && probe.held[61];
    begin();
    event(LV_OFF, 61, 87, 2);
    render();
    const bool pedal = separate && raised && silent();
    node.kmag.pull.mode = al::magnet::Mode::Chord;
    std::printf("%s a pedal tail stays put and a mode edit preserves the moved release\n", pedal ? "PASS" : "FAIL");

    frame = 0;
    node.kmag.pull.held = Held::Stop;
    begin();
    event(LV_MAGNET_BYPASS, 0, 0, 1, 1);
    event(LV_ON, 61, 16);
    event(LV_MAGNET_BYPASS, 0, 33, 1, 0);
    render();
    begin(); render();
    begin();
    event(LV_ON, 65, 44, 2); // a new key at the same sample as the chord change
    render();
    const bool untouched = probe.held[61] && probe.held[65];
    begin();
    event(LV_OFF, 61, 64);
    event(LV_OFF, 65, 72, 2);
    render();
    const bool bypass = untouched && silent();
    std::printf("%s a bypassed note and a new key at the edge keep sounding\n", bypass ? "PASS" : "FAIL");

    const auto& push = al::magnet::pushSource;
    const int c = al::magnet::packVoicing(std::array{60});
    const int db = al::magnet::packVoicing(std::array{61});
    const int d = al::magnet::packVoicing(std::array{62});
    int drifts = 0, stuck = 0;
    constexpr int half = notesPerBatch / 2;
    for (int batch = 0; batch < totalNotes / notesPerBatch; ++batch) {
        node.kmag.pull.held = policies[batch % 3];
        const auto played = [batch](int key) { return 36 + (batch + key / 2) % 48; };
        begin();
        graph->pushVoicing(push, c, true, false, 0);
        for (int key = 0; key < half; ++key) event(LV_ON, played(key), key + 1, key + 1);
        render();
        drifts += !soundingMatchesOwners();

        begin();
        event(LV_CC, 64, 0, 1, 1);
        for (int key = 0; key < half / 2; ++key) event(LV_OFF, played(key), key + 1, key + 1);
        // Change the same leader, fall back to the song, then take the leader again.
        graph->pushVoicing(push, db, true, false, 40);
        graph->pushVoicing(push, c, false, false, 40);
        graph->pushVoicing(push, db, false, false, 71);
        graph->pushVoicing(push, d, true, false, 93);
        render();
        drifts += !soundingMatchesOwners();

        begin();
        event(LV_CC, 64, 1, 1, 0);
        if (batch % 2 == 0) event(LV_PANIC, 0, 9); // panic with half the keys down
        for (int key = half / 2; key < half; ++key) event(LV_OFF, played(key), key + 1, key + 1);
        graph->pushVoicing(push, d, false, false, 120);
        render();
        stuck += !silent();
    }
    E.playing = playing;
    std::printf("%s %d held-note events: %d instrument/owner disagreements, %d batches with stuck notes\n",
                drifts || stuck ? "FAIL" : "PASS", totalNotes, drifts, stuck);
    return choices && pedal && bypass && !drifts && !stuck;
}
}  // namespace

int main() {
    thal::setSink([](const std::string&) {}, [] {});
    E.rate = 48000;
    SincTable::get();
    al::inst::instrumentRegistry()["million-notes-probe"] = [] { return std::make_unique<NoteProbe>(); };

    auto head = std::make_shared<al::JValue>();
    std::string error;
    if (!al::parseJson(R"({"sr":48000,"quantum":128,"bpm":120,"masterFx":[],
        "inputs":{"@master":[{"from":"left"},{"from":"right"}]}})", *head, error)) {
        std::fprintf(stderr, "FAIL scene: %s\n", error.c_str());
        return 1;
    }
    al::SceneDoc scene{head, {}, {}};
    for (const auto& track : tracks) {
        auto node = std::make_shared<al::JValue>();
        if (!al::parseJson("{\"id\":\"" + track + "\",\"kind\":\"inst\","
                           "\"inst\":{\"preset\":\"million-notes-probe\"},\"clips\":[]}", *node, error)) {
            std::fprintf(stderr, "FAIL track %s: %s\n", track.c_str(), error.c_str());
            return 1;
        }
        scene.nodes.push_back(node);
    }
    const std::string loaded = thal::applyScene(scene, true);
    if (loaded.compare(0, 9, "\"ok\":true") != 0 || !E.graph) {
        std::fprintf(stderr, "FAIL load: %s\n", loaded.c_str());
        return 1;
    }
    std::array<NoteProbe*, tracks.size()> probes{};
    for (size_t t = 0; t < tracks.size(); ++t) {
        const int node = E.graph->find(tracks[t]);
        if (node >= 0) probes[t] = dynamic_cast<NoteProbe*>(E.graph->nodes[node].inst.get());
        if (!probes[t]) {
            std::fprintf(stderr, "FAIL missing instrument on %s\n", tracks[t].c_str());
            return 1;
        }
    }

    Counts counts;
    float left[quantum], right[quantum];
    float* output[] = {left, right};
    // Each phase is due at the next callback. Using the scheduled live API keeps
    // note delivery deterministic even when CI pauses between callbacks.
    const int64_t due = steadyNs() - 1'000'000'000;
    for (int batch = 0; batch < totalNotes / notesPerBatch; ++batch) {
        // The tracks share pitches. Release one track per callback and verify that
        // the other still holds its own keys. Alternate which track releases first.
        std::array<int, tracks.size()> releasePhase{};
        for (size_t t = 0; t < tracks.size(); ++t)
            releasePhase[t] = 1 + (batch + static_cast<int>(t)) % static_cast<int>(tracks.size());
        for (int phase = 0; phase <= static_cast<int>(tracks.size()); ++phase) {
            const bool strike = phase == 0;
            const auto kind = strike ? thal::Live::On : thal::Live::Off;
            for (size_t t = 0; t < tracks.size(); ++t) {
                if (!strike && phase != releasePhase[t]) continue;
                const int firstPitch = (batch + 37 * static_cast<int>(t)) % pitches;
                for (int key = 0; key < notesPerBatch / 2; ++key)
                    thal::live(tracks[t], kind, (firstPitch + key) % pitches, strike ? 0.75f : 0.f, 0, due);
            }
            render(nullptr, output, 2, quantum);
            for (size_t t = 0; t < tracks.size(); ++t) {
                const int firstPitch = (batch + 37 * static_cast<int>(t)) % pitches;
                for (int pitch = 0; pitch < pitches; ++pitch) {
                    const int key = (pitch - firstPitch + pitches) % pitches;
                    const bool played = key < notesPerBatch / 2;
                    counts.check(*probes[t], pitch, played && strike, played && phase == releasePhase[t],
                                 played && phase < releasePhase[t]);
                }
            }
        }
    }
    render(nullptr, output, 2, quantum);
    for (auto* probe : probes)
        for (int pitch = 0; pitch < pitches; ++pitch)
            counts.check(*probe, pitch, false, false, false);

    const bool failed = counts.lostOn || counts.lostOff || counts.extraOn || counts.extraOff ||
                        counts.wentSilent || counts.stillHeld || E.liveHeldN != 0 || E.liveDropped != 0;
    std::printf("%s %d live notes: %d missing ons, %d missing offs, %d extra ons, %d extra offs, "
                "%d unexpectedly silent, %d unexpectedly held, %d held in engine at end, "
                "%llu dropped by engine\n",
                failed ? "FAIL" : "PASS", totalNotes, counts.lostOn, counts.lostOff,
                counts.extraOn, counts.extraOff, counts.wentSilent, counts.stillHeld, E.liveHeldN,
                static_cast<unsigned long long>(E.liveDropped.load()));
    const bool magnetPassed = magnetHeldNotes();
    const bool playing = E.playing.exchange(true);
    const bool controller = magnetControllerBeforeKey();
    const bool simultaneous = magnetSimultaneousKeys();
    const bool modulation = magnetClipModulation();
    E.playing = playing;
    std::fflush(stdout);
    std::_Exit(failed || !magnetPassed || !controller || !simultaneous || !modulation ? 1 : 0);
}
