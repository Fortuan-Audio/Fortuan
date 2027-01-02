// The mixer's buses (task NB-N3d): tracks, groups, returns, sends, delay compensation and the master's chain,
// with the core's devices (native/engine/core) on every track, group, return and on the master.
// Portable C++; every check runs on Linux and on the Mac (tools/native-lab/run_bus.py).
//
// The shape is the web engine's export (renderMix in index.html), node for node:
//   a node (track, group or return): input -> devices -> delay (delay compensation) -> volume -> pan
//   a track's pan goes into its group's input, or the master's; each send is a gain from the track's pan into the
//   return's input; the master: gain -> devices -> out.
// Chromium's arithmetic for these (found by comparing with the app's own render, tools/native-lab/run_bus.py):
//   - an input with one connection passes that connection's samples on untouched; with two or more it starts from
//     zero and adds each in turn (AudioNodeInput::SumAllConnections), a mono connection into a stereo input to both
//     sides; with none it is one channel of silence;
//   - the delay compensation's DelayNode, at a whole number of samples, is an exact copy (measured: a delay of
//     d/48000 s with d = 1, 7, 96, 240, 2048 gives the input d samples later, bit for bit, at 128 and 512);
//   - gains and pans as in al_mix.h (N3b).
// The order in which a bus adds its connections is the order the export connects them, but with three or more
// Chromium keeps them in a hash set and its order changes between renders (N3b): `order` per bus reproduces one.
#pragma once
#include <atomic>
#include <chrono>
#include <climits>
#include "../../common/rt_check.h"
#include "ears.h"   // sidechain keys and notes from other tracks
#include "harmony.h"
#include "../core/effect_harmony.h"
#include "../core/magnet_learning.h"
#include "seam.h"
#include "stand_in.h"
#include "../../dsp/al_mix.h"
#include "../../dsp/al_fade.h"
#include "../core/graph.h"
#include "../core/chance.h"
#include "../core/eqs_spec.h"   // task RST-A: a track's live spectrum
#include "../core/delay_ring.h"
#include "../core/dev_midi.h"   // task NB FX run 48: the Chord device
#include "../core/spec_taps.h"   // the app's analyser: single tracks' sound
#include "channel_loudness.h"   // the Mixer's LUFS and True peak of a channel
#include "note_tap.h"
#include "part_clock.h"   // Live with parts
#include "node_pool.h"   // the tracks over all cores
#include "clip_env.h"   // task NB 1.25: clip envelopes
#include "../plug/fingers.h"   // MPE on plug-ins
#include "../../instruments/instrument.h"   // task NB2's instruments, linked as the object library al_instruments
#include <algorithm>
#include <limits>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace al {

// a note for a track's instrument, in frames from the start of the render (task NB: the instruments in the engine)
// on: 1 a note on, 0 a note off, 2 a clip controller (ctl is its kind, pitch its number, vel its value),
// 3 physical key-up before a recorded pedal tail ends.
struct NoteEv {
    long frame = 0; int on = 1; int pitch = 60; double vel = 0.8; long len = -1; int ctl = 0;
    int8_t finger = 0;   // a plug-in's note with its own bend, pressure or slide: 1 + FingerCtl's finger (engine/plug/fingers.h); 0: a plain note
    NoteChance luck;   // Chance and "Plays on" (core/chance.h)
    size_t pair = 0, attack = SIZE_MAX; // scene note ID and index of its attack after sorting
    mutable uint64_t owned = 0;
    mutable int heard = -1;
    mutable bool plain = false; // an attack sent without pitch-wide ownership
    mutable uint64_t replayed = 0;
    mutable int replayPitch = -1;
    mutable bool replaySilent = false;
    mutable bool adapts = false, keyed = false;
    mutable uint64_t heldGeneration = 0;
    mutable const NoteEv *heldPrev = nullptr, *heldNext = nullptr;
    int takePitch = -1;
    long prefixEnd = LONG_MIN; // latest note end through this event, for bounded chase candidate scans
    long keyEnd = LONG_MAX; // clip key-up before a recorded sustain pedal extends the note
    bool always() const { return luck.always(); }
    bool plays(uint32_t round) const { return luck.plays(round); }
    bool pairedPitch() const { return pair && pitch >= 0 && pitch < 128; }
};

// A jump reads the last point per MIDI controller without walking preceding notes.
struct ClipControls {
    struct Lane { int kind, number; std::vector<std::pair<long, double>> points; };
    std::vector<Lane> lanes;
    void prepare(const std::vector<NoteEv>& notes) {
        lanes.clear();
        std::map<std::pair<int, int>, size_t> byControl;
        for (const auto& e : notes) if (e.on == 2) {
            const auto [it, added] = byControl.try_emplace({e.ctl, e.pitch}, lanes.size());
            if (added) lanes.push_back({e.ctl, e.pitch, {}});
            lanes[it->second].points.emplace_back(e.frame, e.vel);
        }
    }
    void set(inst::Instrument& inst, long frame, bool lane) const {
        if (lane) { inst.ctl(4, 0, 0); inst.ctl(1, 1, 0); }
        if (lanes.empty()) return;
        bool bend = false, wheel = false;
        for (const auto& ctl : lanes) {
            const auto at = std::lower_bound(ctl.points.begin(), ctl.points.end(), frame,
                [](const auto& point, long f) { return point.first < f; });
            if (at == ctl.points.begin()) continue;
            inst.ctl(ctl.kind, ctl.number, (at - 1)->second);
            bend |= ctl.kind == 2;
            wheel |= ctl.kind == 1 && ctl.number == 1;
        }
        if (!lane && !bend) inst.ctl(2, 0, 0);
        if (!lane && !wheel) inst.ctl(1, 1, 0);
    }
};

// An index of raw note intervals, prepared with the clip lists. It answers
// at the follower's attack even when the leader renders later in the block.
struct LeaderClips {
    struct Span { long start, end, latest; int pitch; NoteChance luck; };
    struct ChordAt { long frame; uint16_t notes; int bass; };
    std::vector<Span> spans;
    std::vector<long> edges;
    std::array<std::vector<ChordAt>, 3> chords; // first two rounds, then notes present in every round
    bool allRounds = true;
    size_t conditional = 0;

    void add(const std::vector<NoteEv>& events) {
        for (const auto& e : events)
            if (e.on == 1 && e.len > 0 && e.vel > 0 && e.pitch >= 0 && e.pitch < 128 && e.luck.chance > 0)
                spans.push_back({e.frame, e.frame + e.len, 0, e.pitch, e.luck});
    }
    void prepare() {
        struct Edge { long frame; int pitch, delta; };
        allRounds = std::all_of(spans.begin(), spans.end(), [](const Span& s) { return s.luck.always(); });
        for (size_t r = 0; r < chords.size(); ++r) {
            auto& out = chords[r];
            out.clear();
            if (r && allRounds) continue;
            std::vector<Edge> line;
            line.reserve(spans.size() * 2);
            for (const auto& s : spans) if (r == 2 ? s.luck.always() : s.luck.plays((uint32_t)r)) {
                line.push_back({s.start, s.pitch, 1});
                line.push_back({s.end, s.pitch, -1});
            }
            std::sort(line.begin(), line.end(), [](const Edge& a, const Edge& b) { return a.frame < b.frame; });
            int counts[128] = {};
            for (size_t i = 0; i < line.size();) {
                const long frame = line[i].frame;
                do { counts[line[i].pitch] += line[i].delta; ++i; } while (i < line.size() && line[i].frame == frame);
                ChordAt at{frame, 0, 128};
                for (int p = 0; p < 128; ++p) if (counts[p]) {
                    at.notes |= 1u << (p % 12);
                    at.bass = std::min(p, at.bass);
                }
                if (out.empty() || out.back().notes != at.notes || out.back().bass != at.bass) out.push_back(at);
            }
        }
        // Only conditional notes need individual evaluation in later rounds.
        const auto end = std::partition(spans.begin(), spans.end(), [](const Span& s) { return !s.luck.always(); });
        conditional = (size_t)(end - spans.begin());
        std::sort(spans.begin(), end, [](const Span& a, const Span& b) { return a.start < b.start; });
        index(0, conditional);
        edges.clear();
        edges.reserve(conditional * 2);
        for (auto it = spans.begin(); it != end; ++it) { edges.push_back(it->start); edges.push_back(it->end); }
        std::sort(edges.begin(), edges.end());
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    }
    const std::vector<ChordAt>& line(uint32_t round) const { return chords[allRounds ? 0 : std::min(round, 2u)]; }
    long next(long frame, uint32_t round) const {
        const auto& c = line(round);
        const auto it = std::upper_bound(c.begin(), c.end(), frame, [](long f, const ChordAt& x) { return f < x.frame; });
        long at = it == c.end() ? LONG_MAX : it->frame;
        if (!allRounds && round >= 2) {
            const auto e = std::upper_bound(edges.begin(), edges.end(), frame);
            if (e != edges.end()) at = std::min(at, *e);
        }
        return at;
    }
    void held(long frame, uint32_t round, uint16_t& notes, int& bass) const {
        unsigned work = UINT_MAX;
        held(frame, round, notes, bass, work);
    }
    bool held(long frame, uint32_t round, uint16_t& notes, int& bass, unsigned& work) const {
        const auto& c = line(round);
        const auto it = std::upper_bound(c.begin(), c.end(), frame, [](long f, const ChordAt& x) { return f < x.frame; });
        if (it != c.begin()) { notes |= (it - 1)->notes; bass = std::min(bass, (it - 1)->bass); }
        return allRounds || round < 2 || held(0, conditional, frame, round, notes, bass, work);
    }

private:
    long index(size_t first, size_t end) {
        if (first == end) return LONG_MIN;
        const size_t mid = first + (end - first) / 2;
        Span& s = spans[mid];
        return s.latest = std::max({s.end, index(first, mid), index(mid + 1, end)});
    }
    bool held(size_t first, size_t end, long frame, uint32_t round, uint16_t& notes, int& bass, unsigned& work) const {
        if (first == end || spans[first].start > frame || (notes == 0xFFF && bass == 0)) return true;
        const size_t mid = first + (end - first) / 2;
        const Span& s = spans[mid];
        if (s.latest <= frame) return true;
        if (!work) return false;
        --work;
        if (s.start <= frame && s.end > frame && s.luck.plays(round)) {
            notes |= 1u << (s.pitch % 12);
            bass = std::min(bass, s.pitch);
        }
        return held(first, mid, frame, round, notes, bass, work) && held(mid + 1, end, frame, round, notes, bass, work);
    }
};

// A seek composes the pitch transformations for all crossed harmony edges with a range query.
struct HeldPitchIndex {
    using Map = std::array<int8_t, 128>;
    std::vector<long> edges;
    std::vector<Map> tree;
    size_t base = 0;

    void build(const std::vector<Map>& maps) {
        if (maps.empty()) return;
        base = 1;
        while (base < maps.size()) base *= 2;
        Map identity;
        for (int p = 0; p < 128; ++p) identity[p] = (int8_t)p;
        tree.assign(base * 2, identity);
        std::copy(maps.begin(), maps.end(), tree.begin() + base);
        for (size_t n = base; --n;) for (int p = 0; p < 128; ++p)
            tree[n][p] = tree[n * 2 + 1][tree[n * 2][p]];
    }
    int chase(int pitch, long start, long end) const {
        size_t a = std::upper_bound(edges.begin(), edges.end(), start) - edges.begin();
        size_t b = std::upper_bound(edges.begin(), edges.end(), end) - edges.begin();
        if (a >= b) return pitch;
        if (!base) return -1; // Stop ends at the first qualifying edge.
        a += base;
        b += base;
        size_t right[std::numeric_limits<size_t>::digits], n = 0;
        while (a < b) {
            if (a & 1) pitch = tree[a++][pitch];
            if (b & 1) right[n++] = --b;
            a /= 2;
            b /= 2;
        }
        while (n) pitch = tree[right[--n]][pitch];
        return pitch;
    }
};

// an audio clip on a track (task NB, the bridge): a decoded buffer placed at a frame, from an offset, for a length
// The automatic background freeze (22 Dec 2026): what a track's instrument and devices play, recorded before the delay
// compensation and the fader, from the song's first frame on (silent past the end). With a loop also the loop's second pass
// (wL/wR, from the frame before wrapA on, one quantum past wrapB): there the tails of the pass before ring into the loop's start.
struct FrzTake {
    std::vector<float> L, R, wL, wR; long wrapA = -1, wrapB = -1;
    std::string sig, autoSig;   // the track, its loop and its automation it was made from (parts/freeze.inc)
    size_t bytes() const { return (L.size() + R.size() + wL.size() + wR.size()) * sizeof(float); }
    void at(bool wrap, long p, float& l, float& r) const {
        const std::vector<float>&a = wrap ? wL : L, &b = wrap ? wR : R; const long i = wrap ? p - wrapA + 1 : p;
        if (i >= 0 && i < (long)a.size()) { l = a[(size_t)i]; r = b[(size_t)i]; } else l = r = 0.f;
    }
};
struct AClip { long at = 0, off = 0, len = 0; float gain = 1; std::shared_ptr<const std::vector<float>> L, R;
    std::string src;   // task ARA stage 2: the sound file's name (an ARA audio source's id)
    int join = 0;      // where it joins the track: before the devices (0), behind them (1), behind the fader and the pan (2): a bounce that has them in its sound
    std::string id;    // task ARA: the clip's id in the song ("id" in the scene), for ARA selection and notes; may be empty
    std::shared_ptr<ClipEnv> env;   // task NB 1.25: the clip's envelopes (mix/clip_env.h), null when none drawn
    long fi = 0, fo = 0; float ki = 1, ko = 1;   // task NB, clip fades: lengths in frames, curve exponents (the page's fadeK)
    al::FadeS si, so;   // task CDS: the shape of the fade in / out (dsp/al_fade.h, then the curve exponent; the page's cdsF)
    // the clip's level at frame r from its start: the fade in and the fade out, the lower one wins (as the web engine)
    float level(long r) const {
        float g = 1.f;
        if (fi > 0 && r < fi) { float x = (float)r / (float)fi; if (si) x = si.at(x); g = ki == 1.f ? x : std::pow(x, ki); }
        if (fo > 0 && r > len - fo) { float x = std::max(0.f, (float)(len - r) / (float)fo); if (so) x = so.at(x); const float h = ko == 1.f ? x : std::pow(x, ko); if (h < g) g = h; }
        return g * gain;
    }
};

// task NB, live knobs: a gain that moves from a to b over n frames (a straight line, reaching b on the last frame)
inline void gainGlide(float a, float b, const float* in, float* out, int n) { for (int i = 0; i < n; i++) out[i] = in[i] * (a + (b - a) * (float)(i + 1) / n); }

struct BusConn { int from = -1; bool send = false; float level = 1; mutable float levelNow = -1.f; int aux = -1; std::string auxDev; bool pre = false;
    int late = 0; mutable DelayRing dl;      // late: the frames this connection waits (delay compensation, planDelays())
    mutable float end[2][2] = {};            // left and right of what it gave in the last two frames (mix/seam.h: it may be taken away)
    bool stage = false; };                   // the Stage's room: a send whose level the source's 'stage' device gives (BusGraph::stageLevel)
// task NB 1.24: pre = a send taken before the fader (the source's preL/preR)   // task NB 0.84: aux >= 0: the source's second output aux[aux] (a device's, by its page fx id auxDev), not its pan   // a node's pan, directly or through a send gain
// task NB send lanes (alengine 0.45): a send's level changed by the page or a lane glides over one quantum (levelNow: the level the
// last quantum ended on, -1 before the first), so a throw or a drawn step never clicks

// task MWV: up to three tracks the page's spectrum shows over the master ("watched"): their sound (mono, after the fader and
// pan) goes on without gaps into a ring the meter thread reads. One writer (the thread that runs the node), no lock.
struct WatchRing { static constexpr size_t N = 1u << 13; std::atomic<float> v[N] = {}; std::atomic<uint64_t> w{0}; };
inline constexpr int WATCHN = 3;
inline WatchRing gWatch[WATCHN];
// task W2-C: what each slot of a chain was made from (scene_load.h: sceneDevSig; "" = never handed over), the slot of the
// playing chain it stands in for while a graph is made (-1: a device of its own), and its latency when the delays were planned
struct ChainMade { std::vector<std::string> sig; std::vector<int> from; std::vector<std::pair<int, int>> lat; };
struct BusGraph;

struct BusNode : Ears {
    std::string id, kind;                    // kind: "audio", "group", "return"
    int8_t tap = -1;                         // 0..3 = a copy of it goes over the network (BusGraph::tapQ)
    int8_t spk = -1;                         // speaker setups: 0..3 = its sound into the master leaves the master's sum for this bus (BusGraph::spkQ)
    uint32_t tapId = 0;                      // set in the graph that plays: its instrument's notes go to the app's picture (note_tap.h)
    std::vector<float> srcL, srcR; bool hasSrc = false, srcMono = false;
    std::unique_ptr<Chain> chain;
    // task SM: what the scene built the instrument and the chain from, numbers and on/off knobs left out (those go as live
    // values); two graphs with the same signature for a track can hand the playing instrument and devices over. Empty: never.
    // task W2-C: per device (ChainMade), so a device added or moved leaves the others of its track playing.
    std::string instSig; std::shared_ptr<const JValue> src;   // src: the scene's node
    ChainMade made; bool instKept = false, lanesKept = false, wasSource = false, planSource = false; int instLat = 0;   // kept: a stand-in, the playing one takes its place in the swap
    const JValue& instCfg() const { static const JValue none; return src ? (*src)["inst"] : none; }
    // audio clips that already hold the track's effects (AClip::join 1: they join in front of the slot joinAt, the track's own
    // Width and place in the room) or its fader and pan too (2: behind them; a muted track still mutes them). Each waits as
    // long as the track's own sound is late there; rest: frames until its line is empty
    struct Joined { DelayRing dl; int late = 0, rest = 0; float dcL = 0, dcR = 0; int dcK = 0; bool used = false; } joined[2];
    size_t joinAt = (size_t)-1;
    void joinsSeen() { for (int j = 0; j < 2; j++) { joined[j].used = false; for (auto& c : aclips) if (c.join == j + 1) joined[j].used = true; } }
    int delay = 0;                           // delay compensation in samples
    DelayRing dl;                            // its line
    // delay compensation for look-ahead devices (planDelays()): a source track waits `head` frames before its devices when a key it
    // listens to arrives late (a key that arrives early waits by itself: Ears::keyLines)
    int head = 0; DelayRing headDl;
    int arrive = 0;                          // the frame of the node's clock on which the song's first frame is at its instrument or its inputs, without head (a bus: what feeds it was late)
    DelayRing clipDl; int clipRest = 0;      // an instrument track's audio clips: they wait as long as the instrument is late (instLat), so both start together; clipRest: frames until the line is empty
    bool clipsIn = false;                    // the scene's "ain": the instrument listens to the track's audio clips instead of playing beside them (Effect mode)
    float vol = 1, pan = 0;
    bool hush = false;                       // silent by Mute, or by another track's Solo: its sends before the fader rest too
    float panL = -1, panR = 1;               // split stereo pan: where its left and its right channel sit (al_mix.h, splitGains); -1 and 1 = off
    bool staged = false;                     // the Stage's room: its chain ends with a 'stage' device (scene_load.h), so its pan is not used
    // task NB, live knobs: the values the last quantum played; a change (the 'params' command) glides over one quantum
    float volNow = 1, panNow = 0, panLNow = -1, panRNow = 1;
    std::vector<int> fxMap;                  // the scene's fx index -> this chain's slot (-1: left out)
    std::vector<BusConn> in;                 // the connections into this node's input, in summing order
    // an instrument track (task NB): the instrument makes the source; its notes, sorted (offs before ons on one frame)
    std::unique_ptr<inst::Instrument> inst;
    bool instByp = false;          // task NB, item 5: a bypassed instrument stays loaded but plays nothing
    std::vector<NoteEv> notes; size_t notePos = 0;
    ClipControls clipControls;
    BusGraph* magnetGraph = nullptr;
    magnet::TrackSettings kmag;
    bool magnetPitched = false, magnetLive = false, magnetLeader = false;
    LeaderClips leaderClips;
    std::array<HeldPitchIndex, 2> heldIndex;
    bool heldIndexAllRounds = true, heldIndexValid = true;
    std::vector<size_t> heldIndexFollowers;
    struct PartSeam { long old, to; int sample; bool chase; uint32_t round; };
    std::array<PartSeam, 2> partSeams{};
    unsigned partSeamCount = 0;
    magnet::HeldInput leaderKeys, leaderPreview;
    magnet::HeldInput::State leaderBeforeGroup;
    std::array<int, 16> leaderPreviewFingers{};
    size_t leaderPreviewKeyCount = 0;
    int leaderSample = -1;
    bool leaderPreviewReady = false;
    std::array<int, 16> leaderFingers{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    std::array<bool, 16> leaderFingerUp{};
    std::array<uint32_t, 16> fingerPlayer{};
    std::array<bool, 16> fingerAdapts{};
    std::array<double, 16> fingerVelocity{};
    struct KeyStart {
        uint64_t block = 0;
        int sample = 0;
        bool at(uint64_t current, int off) const { return block == current && sample >= off; }
    };
    std::array<KeyStart, 16> fingerStart{};
    struct ClipPhrase : magnet::History {
        magnet::Counts silent{};
        size_t silentCount = 0;
        struct HeldPitch {
            const NoteEv* head = nullptr;
            size_t count = 0;
            uint64_t generation = 0;
        };
        std::array<HeldPitch, 128> held;
        size_t keyed = 0;
        magnet::HeldHarmony harmony;

        bool stopped(const NoteEv& e) const {
            return e.keyed && e.heldGeneration != held[e.heard].generation;
        }
        void addHeld(const NoteEv& e) {
            auto& pitch = held[e.heard];
            e.keyed = true;
            e.heldGeneration = pitch.generation;
            e.heldPrev = nullptr;
            e.heldNext = pitch.head;
            if (pitch.head) pitch.head->heldPrev = &e;
            pitch.head = &e;
            ++pitch.count;
            ++keyed;
        }
        void removeHeld(const NoteEv& e) {
            if (!e.keyed || stopped(e)) return;
            auto& pitch = held[e.heard];
            if (e.heldPrev) e.heldPrev->heldNext = e.heldNext;
            else pitch.head = e.heldNext;
            if (e.heldNext) e.heldNext->heldPrev = e.heldPrev;
            e.heldPrev = e.heldNext = nullptr;
            e.keyed = false;
            --pitch.count;
            --keyed;
        }
        size_t stop(int p) {
            auto& pitch = held[p];
            ++pitch.generation;
            pitch.head = nullptr;
            keyed -= pitch.count;
            return std::exchange(pitch.count, 0);
        }
    };
    ClipPhrase clipPhrase;
    magnet::LivePlayers livePlayers;
    uint64_t clipEpoch = 1;
    magnet::Counts clipOwners{};
    bool magnetBypass = false;
    uint16_t bypassGesture = 0;
    int heldCursor = 0; // next sample on the main instrument's input clock
    static constexpr unsigned heldWorkPerBlock = 256;
    mutable unsigned heldWork = heldWorkPerBlock;
    unsigned heldWorkLimit = heldWorkPerBlock;
    bool spendHeldWork();
    unsigned nextPartSeam = 0;
    int noteFxStart = 0;
    long heldPlace = LONG_MIN; // reduced-latency position prepared before live input advances the clips
    uint64_t heldBlock = 1;
    magnet::HeldHarmony heldHarmony;
    // ---- task NP 3 (lane V): per-note slides and pressure (FT-F14a, note.nex). A note with a slide (ps) or a pressure shape (pp)
    // plays on an expression lane: a second copy of the track's instrument (same settings and samples) that only plays such
    // notes, so its bend (Instrument::control kind 4, semitones) and its loudness (gp: frame -> gain, straight lines between
    // points, the page's pressure squared) move that note alone. Up to LANES lanes; overlapping expressive notes take another lane.
    // Notes without nex stay on the track's instrument: a track without them plays bit for bit as before. The lanes follow the
    // track instrument's knobs (synced every 4th quantum), sum into the track's source before its devices; no Chord device.
    static constexpr int LANES = 15;   // as many as MPE has fingers
    struct NxLane { std::unique_ptr<inst::Instrument> inst; std::vector<NoteEv> notes; size_t pos = 0;
        ClipControls controls;
        std::vector<std::pair<long, float>> gp; size_t gk = 0; std::vector<float> L, R; bool stopped = false;
        std::vector<std::pair<long, float>> sp; size_t sk = 0; // sp: the pad slide of its notes (frame -> 0..1), see Slide
        uint64_t epoch = 1; magnet::Counts owners{}; ClipPhrase phrase;
        void clearNotes() { ++epoch; owners = {}; phrase = {}; }
    };
    std::vector<NxLane> nx; int nxTick = 0;
    static float nxLine(const std::vector<std::pair<long, float>>& p, size_t& k, long f) {
        while (k + 1 < p.size() && p[k + 1].first <= f) k++;
        const auto& a = p[k];
        if (f <= a.first || k + 1 >= p.size()) return a.second;
        const auto& b = p[k + 1];
        return a.second + (b.second - a.second) * (float)(f - a.first) / (float)std::max(1L, b.first - a.first);
    }
    static float nxGain(NxLane& x, long f) { return x.gp.empty() ? 1.f : nxLine(x.gp, x.gk, f); }
    // ---- the pad slide (alengine 1.89): the finger's place on the pad, 0 low .. 1 high, moves one dial of the instrument for that
    // note alone. The scene's node says which ("slide": {"k": dial, "a": how far -1..1, "lo", "hi", "log"}; without it nothing here
    // runs). 0.5 is the dial as the track has it, to the bit; from there it moves along the dial's own scale. The lanes (NxLane,
    // NpLv) set it for each quantum, all their other dials follow the track's instrument.
    struct Slide {
        std::string k; double a = 0, lo = 0, hi = 1; bool log = false;
        double at(double base, float v) const {
            if (v == .5f) return base;
            const bool lg = log && lo > 0 && hi > 0;
            const double b = std::max(lo, std::min(hi, base)), n = lg ? std::log(b / lo) / std::log(hi / lo) : (b - lo) / (hi - lo);
            const double t = std::max(0.0, std::min(1.0, n + a * (v - .5) * 2));
            return lg ? lo * std::pow(hi / lo, t) : lo + (hi - lo) * t;
        }
    } slide;
    void slideTo(inst::Instrument& in, float v) const { const double w = slide.at(inst->get(slide.k), v); if (in.get(slide.k) != w) in.set(slide.k, w); }
    void laneDials(inst::Instrument& in) const { for (const inst::ParamInfo& pi : inst->params()) { if (pi.key == slide.k) continue; const double a = inst->get(pi.key); if (in.get(pi.key) != a) in.set(pi.key, a); } }
    // ---- end task NP 3 (lanes) ----
    // ---- task NP 23 (lane V): live MPE (FT-F14b played live). An MPE controller plays each finger on its own channel with its
    // own pitch bend and pressure; with "npmpe": N in the scene the track has N live lanes (copies of its instrument, like the
    // NP 3 lanes) and the 'mpe' command plays a channel's note on a free lane, so its bend (control kind 4, semitones) and its
    // pressure (gain = pressure squared, glided over about 5 ms) move that note alone. No free lane: the track's own instrument
    // plays it without bend. An idle lane (released and quiet for a second) is not rendered: a track nobody plays costs nothing.
    struct NpLv { std::unique_ptr<inst::Instrument> inst; int ch = -1, pitch = -1; bool held = false, sync = true, up = false; float g = 1.f, gT = 1.f;
        long quiet = 1L << 30; uint64_t age = 0; std::vector<float> L, R; float s = .5f, sT = .5f; bool fresh = false; };   // s: its pad slide, on its way to sT; fresh: nothing of the note is heard yet
    std::vector<NpLv> npLv; int npLvTick = 0; uint64_t npAge = 0; int8_t npMainP[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    static void npLvSync(BusNode& n, NpLv& x) { n.laneDials(*x.inst); x.inst->follow(*n.inst); x.inst->tuneAs(*n.inst); x.inst->setOutDb(n.inst->outDb()); x.sync = false; }
    // true when a new key is held (the engine's held count goes up; not when the channel's key is replaced)
    bool npOn(int ch, int p, double v, int Q, double srr, int off = 0) {
        ch &= 15; bool was = npOff(ch, Q, off);
        if (inst && inst->fingers()) {   // a plug-in: it plays all fingers itself
            auto say = [&](FingerCtl::What w, double x) { inst->ctl(FingerCtl::of(ch, w), 0, x); };
            if (!noteBus) { say(FingerCtl::Bend, 0); say(FingerCtl::Press, 0); say(FingerCtl::Slide, .5); say(FingerCtl::On, p); }
            npMainP[ch] = (int8_t)p; nOn(off, p, v, -1, Q, srr); return !was;
        }
        int k = -1; uint64_t best = ~0ull;
        for (size_t i = 0; i < npLv.size(); i++) if (!npLv[i].held && npLv[i].age < best) { best = npLv[i].age; k = (int)i; }
        if (k < 0) {
            if (kmag.on || clipOwners[p] || fingerOwners[p] || mappedLiveKey(p)) {
                if (kmag.on && (clipOwners[p] || liveSounds(p))) nOff(off, p, Q);
                if (!kmag.on && !fingerOwners[p]) {
                    // This pitch was played normally until it met an already mapped voice.
                    fingerOwners[p] = pedMain[p];
                    for (int held : npMainP) if (held == p) ++fingerOwners[p];
                }
                ++fingerOwners[p];
            }
            npMainP[ch] = (int8_t)p;
            nOn(off, p, v, -1, Q, srr);
            return !was;
        }
        NpLv& x = npLv[k];
        if (x.sync || x.quiet > 0) npLvSync(*this, x);
        x.inst->ctl(4, 0, 0); x.inst->noteOn(off, p, v, -1); NOTE_TAP.put(tapId, p, v, 0);
        x.ch = ch; x.pitch = p; x.held = true; x.up = false; x.g = x.gT = 1.f; x.s = x.sT = .5f; x.fresh = true; x.quiet = 0; x.age = ++npAge;
        return !was;
    }
    // true when a held key ended
    bool npOff(int ch, int Q, int off = 0) {
        ch &= 15;
        for (auto& x : npLv) if (x.held && x.ch == ch) {
            if (x.pitch >= 0) {
                if (pedal) { x.up = true; x.ch = -1; return false; }
                x.inst->noteOff(off, x.pitch); NOTE_TAP.put(tapId, x.pitch, 0, 0);
            }
            x.held = false; x.ch = -1; return true;
        }
        if (npMainP[ch] == -2) { npMainP[ch] = -1; return true; } // stopped by harmony, key still down
        if (npMainP[ch] >= 0 && pedal && inst && !inst->fingers()) {
            const int p = npMainP[ch]; npMainP[ch] = -1;
            if (fingerOwners[p]) { ++pedMain[p]; return false; }
            if (pedMain[p]) { if (!clipOwners[p] && !mappedLiveKey(p)) nOff(off, p, Q); return true; }
            pedMain[p] = 1;
            return false;
        }
        if (npMainP[ch] >= 0 && inst && inst->fingers() && !noteBus) inst->ctl(FingerCtl::of(ch, FingerCtl::Off), 0, npMainP[ch]);
        if (npMainP[ch] >= 0) {
            const int p = npMainP[ch]; npMainP[ch] = -1;
            if (fingerOwners[p]) {
                if (--fingerOwners[p] == 0 && !clipOwners[p] && !liveHeld[p]) nOff(off, p, Q);
            } else if (!clipOwners[p] && !mappedLiveKey(p)) nOff(off, p, Q);
            return true;
        }
        return false;
    }
    // a plug-in's finger moves; true: that was all
    bool npPlug(int ch, FingerCtl::What w, double v) { if (!inst || !inst->fingers()) return false; if (npMainP[ch] >= 0) inst->ctl(FingerCtl::of(ch, w), 0, v); return true; }
    void npBend(int ch, double st) { ch &= 15; if (npPlug(ch, FingerCtl::Bend, st)) return; for (auto& x : npLv) if (x.held && x.ch == ch) { x.inst->ctl(4, 0, std::max(-48.0, std::min(48.0, st))); return; } }
    void npPress(int ch, double q) { ch &= 15; if (npPlug(ch, FingerCtl::Press, q)) return; q = std::max(0.0, std::min(1.0, q)); for (auto& x : npLv) if (x.held && x.ch == ch) { x.gT = (float)(q * q); return; } }
    void npSlide(int ch, double v) { ch &= 15; if (npPlug(ch, FingerCtl::Slide, v)) return; for (auto& x : npLv) if (x.held && x.ch == ch) { x.sT = (float)std::max(0.0, std::min(1.0, v)); if (x.fresh) x.s = x.sT; return; } }
    int npClear(int off = 0) {   // the held keys that ended
        int k = 0;
        for (auto& x : npLv) {
            if (x.held) k++;
            x.inst->allNotesOff(off); x.inst->ctl(4, 0, 0); x.inst->ctl(1, 64, 0);
            x.held = x.up = false; x.ch = -1; x.gT = 1.f;
        }
        for (auto& p : pedMain) { k += p; p = 0; }
        fingerOwners = {};
        pedalDown = pedal = false;
        for (auto& p : npMainP) if (p != -1) { k++; p = -1; }
        return k;
    }
    // ---- end task NP 23 (lanes) ----
    // The sustain pedal, for an instrument that does not take it itself (Instrument::control): a key let go while it is down stays in
    // liveHeld and is marked here, so whatever keeps a held key sounding keeps this one, until the pedal comes up.
    bool pedalDown = false;                // last live CC64, also for instruments that take it themselves
    bool pedal = false;
    unsigned pedMain[128] = {};             // released fingers that found no lane (npOff)
    magnet::Counts fingerOwners{};
    int pedalUp(int off, int Q) {   // the held keys that ended
        int k = releasePedalKeys(off, Q); pedal = false;
        for (int p = 0; p < 128; p++) {
            if (pedMain[p]) {
                k += pedMain[p];
                if (fingerOwners[p]) {
                    if ((fingerOwners[p] -= pedMain[p]) == 0 && !clipOwners[p] && !liveHeld[p]) nOff(off, p, Q);
                } else if (!clipOwners[p] && !mappedLiveKey(p)) nOff(off, p, Q);
                pedMain[p] = 0;
            }
        }
        for (size_t i = 0; i < leaderFingers.size(); ++i) if (leaderFingerUp[i]) setLeaderFinger((int)i, -1, 0);
        for (auto& x : npLv) if (x.held && x.up) { x.inst->noteOff(off, x.pitch); NOTE_TAP.put(tapId, x.pitch, 0, 0); x.held = x.up = false; k++; }
        return k;
    }
    // an instrument that is played by another track's notes (Resonant Matter, Filament: ksrc "MIDI track"): that track; the source lists it in fol
    std::string instNoteSrc; std::vector<BusNode*> fol; int lastNote = -1;
    // ---- task NB 0.84: the second outputs other tracks take from this node's devices (chain slot, a quantum each, zeroed per quantum) ----
    struct AuxOut { size_t slot = 0; std::vector<float> L, R; };
    std::vector<AuxOut> aux;
    int auxFind(size_t slot) const { for (size_t i = 0; i < aux.size(); i++) if (aux[i].slot == slot) return (int)i; return -1; }
    // ---- end task NB 0.84 ----
    std::vector<AClip> aclips;               // audio clips (task NB, the bridge); with an instrument they join behind it, before the devices
    bool ara = false;                        // task ARA stage 2: an ARA plug-in on this track plays its clips (the clips command reloads instead)
    uint32_t pass = 1;                       // which pass of the song this quantum belongs to (core/rand_range.h), set by the thread that renders the node
    uint32_t round = 0;                      // how often the track's own song has gone round its loop or part: which notes play (NoteEv::plays)
    bool plays(const NoteEv& e) const { return e.plays(round); }
    std::vector<ClipEnv> cenv;               // task NB 1.25: the MIDI clips' envelopes and fades (empty when none), sorted by start
    std::unique_ptr<StandIn> stand;          // the recording that stands by for its plug-ins
    bool isSource() const { return inst || hasSrc || !aclips.empty() || stand; }
    // the tracks whose devices play this one's instrument (Catch), and the device that each sounding note of theirs came from
    std::vector<int> playedBy; uint32_t sentBy[128] = {}; int sentN = 0;
    std::vector<uint64_t> playOk;  // as a player (Catch): the tracks of playNames that can be played
    uint16_t liveHeld[128] = {}, liveMapped[128] = {};
    struct LiveKey {
        uint32_t player;
        uint8_t channel, played;
        int16_t heard;
        bool pedal, released, adapts;
        double velocity;
        KeyStart start;
    };
    std::array<LiveKey, 256> liveKeys{};
    size_t liveKeyCount = 0;
    size_t findKey(int p, uint32_t player, int channel) const {
        size_t i = 0;
        for (; i < liveKeyCount; ++i)
            if (liveKeys[i].played == p && liveKeys[i].player == player && liveKeys[i].channel == channel) break;
        return i;
    }
    int keyPitch(int p, uint32_t player = 0, int channel = 0) const {
        const auto i = findKey(p, player, channel);
        return i < liveKeyCount ? liveKeys[i].heard : -1;
    }
    int strikeKey(int p, int q, int off, double v, int Q, double sr, uint32_t player = 0, int channel = 0, bool adapts = false) {
        const bool replaced = releaseKey(p, off, Q, player, channel);
        if (liveKeyCount == liveKeys.size()) return 0;
        if (clipOwners[q] || liveSounds(q)) nOff(off, q, Q);
        liveKeys[liveKeyCount++] = {player, (uint8_t)channel, (uint8_t)p, (int16_t)q, false, false, adapts, v, {heldBlock, off}};
        ++liveHeld[q];
        if (p != q) ++liveMapped[q];
        if (magnetPitched) leaderKeys.key(p, true);
        nOn(off, q, v, -1, Q, sr);
        return replaced ? 0 : 1;
    }
    void releaseVoice(const LiveKey& key, int off, int Q, bool emit = true) {
        const int q = key.heard;
        if (q < 0) return;
        if (key.played != q) --liveMapped[q];
        if (--liveHeld[q] == 0 && emit && !clipOwners[q] && !fingerOwners[q]) nOff(off, q, Q);
    }
    void endKey(size_t i, int off, int Q) {
        const auto key = liveKeys[i];
        liveKeys[i] = liveKeys[--liveKeyCount];
        if (magnetPitched) leaderKeys.key(key.played, false);
        if (!key.released) releaseVoice(key, off, Q);
    }
    bool releaseKey(int p, int off, int Q, uint32_t player = 0, int channel = 0) {
        const auto i = findKey(p, player, channel);
        if (i == liveKeyCount) return false;
        endKey(i, off, Q);
        return true;
    }
    bool sustainKey(int p, uint32_t player = 0, int channel = 0, bool instrumentPedal = false, int off = 0, int Q = 0) {
        const auto i = findKey(p, player, channel);
        if (i == liveKeyCount) return false;
        auto& key = liveKeys[i];
        key.pedal = true;
        if (instrumentPedal && !key.released) {
            releaseVoice(key, off, Q);
            key.released = true;
        }
        return true;
    }
    int releasePedalKeys(int off, int Q) {
        int ended = 0;
        for (size_t i = 0; i < liveKeyCount;) {
            if (liveKeys[i].pedal) { endKey(i, off, Q); ++ended; }
            else ++i;
        }
        return ended;
    }
    void setLeaderFinger(int ch, int p, uint32_t player) {
        leaderKeys.key(leaderFingers[ch], false);
        leaderFingers[ch] = p;
        leaderFingerUp[ch] = false;
        fingerPlayer[ch] = player;
        if (magnetPitched) leaderKeys.key(p, true);
    }
    bool playerHeld(uint32_t player) const {
        for (size_t i = 0; i < liveKeyCount; ++i) if (liveKeys[i].player == player) return true;
        for (size_t i = 0; i < leaderFingers.size(); ++i)
            if (leaderFingers[i] >= 0 && fingerPlayer[i] == player) return true;
        return false;
    }
    int clearKeys() {
        const int ended = (int)std::exchange(liveKeyCount, 0);
        std::fill_n(liveHeld, 128, 0);
        std::fill_n(liveMapped, 128, 0);
        livePlayers = {};
        magnetBypass = false;
        bypassGesture = 0;
        leaderKeys = {};
        leaderFingers.fill(-1);
        leaderFingerUp = {};
        fingerPlayer = {};
        fingerAdapts = {};
        heldHarmony = {};
        return ended;
    }
    void carryKeys(const BusNode& old) {
        liveKeys = old.liveKeys;
        liveKeyCount = old.liveKeyCount;
        std::copy_n(old.liveHeld, 128, liveHeld);
        std::copy_n(old.liveMapped, 128, liveMapped);
        std::copy_n(old.pedMain, 128, pedMain);
        std::copy_n(old.npMainP, 16, npMainP);
        fingerOwners = old.fingerOwners;
        pedalDown = old.pedalDown;
        pedal = old.pedal;
        liveLast = old.liveLast;
        liveVel = old.liveVel;
        livePlayers = old.livePlayers;
        magnetBypass = old.magnetBypass;
        bypassGesture = old.bypassGesture;
        leaderKeys = old.leaderKeys;
        leaderFingers = old.leaderFingers;
        leaderFingerUp = old.leaderFingerUp;
        fingerPlayer = old.fingerPlayer;
        fingerAdapts = old.fingerAdapts;
        fingerVelocity = old.fingerVelocity;
        fingerStart = old.fingerStart;
        heldBlock = old.heldBlock;
    }
    int heldKeys() const {
        int n = (int)liveKeyCount;
        for (auto p : pedMain) n += p;
        for (auto p : npMainP) n += p != -1;
        for (const auto& x : npLv) n += x.held;
        return n;
    }
    bool liveSounds(int p) const { return liveHeld[p] || fingerOwners[p]; }
    // the notes the instrument holds now, as it got them: after Chord and the note effects, from keys and clips alike
    Processor::HeldKeys rung;
    void instOn(int off, int pitch, double vel, long len) { if (pitch >= 0 && pitch < 128) rung.add(pitch); inst->noteOn(off, pitch, vel, len); }
    void instOff(int off, int pitch) { if (pitch >= 0 && pitch < 128) rung.drop(pitch); inst->noteOff(off, pitch); }
    Processor::HeldKeys heldNow() const {
        if (instByp) return {};
        Processor::HeldKeys h = rung;
        for (const auto& x : npLv) if (x.held && x.pitch >= 0 && x.pitch < 128) h.add(x.pitch);   // notes with their own bend have their own voices
        for (const auto& x : nx) for (int p = 0; p < 128; ++p) if (x.owners[(size_t)p]) h.add(p);
        return h;
    }
    bool mappedLiveKey(int p) const { return liveMapped[p] != 0; }
    void restoreLive(int off, int Q, double sr, bool chased = false) {
        for (int p = 0; p < 128; ++p) if (liveSounds(p) && !(chased && clipOwners[p])) nOn(off, p, .8, -1, Q, sr);
    }
    void clearClips() {
        ++clipEpoch; clipOwners = {}; clipPhrase = {};
        if (rung.any()) for (int p = 0; p < 128; ++p) if (!liveSounds(p)) rung.drop(p);   // the keys under the fingers stay
    }
    float livePress = 0;                     // how hard the pads or keys are pressed now, 0..1 (a Pressure modulator)
    float liveVel = 0;                       // how hard that one was pressed
    bool heeds = false; double inPow = 0, inCross = 0;   // a "Your playing" modulator listens: the power and the zero crossings (a second) of what goes into its devices
    uint8_t liveLast = 60;                   // the live key pressed last (a modulator that goes in key)
    uint32_t liveOns = 0;                    // task SLF: live keys pressed so far (a Note modulator restarts on a new one)
    int userDelay = -1;                      // the delay the scene asked for; prepare() adds the instruments' alignment
    int ownLat = 0;                          // task NB defaults (NP 5): the node's own latency (instrument + devices), set by planDelays()
    // task NB H29 (lane J's timing nudge, v0.471): this node's nudge in samples (the early shift plus its path's own nudges,
    // never below 0), added to the delay where the delay compensation sits; the same in playback and every render
    int nudge = 0;
    // while the track is played live (reduced latency, below), its delay drops to its own late nudge alone (no compensation
    // hold, no early shift), crossfaded between the two taps over 20 ms (no click, DelayRing). playedDelay: that delay
    int playedDelay = 0;
    // reduced latency (BusGraph::lowStep): how far this track's own song runs behind the graph's while it is on, the last jump
    // (lowTo, and lowFrom: the loop's end it came from, -1: Play or a jump, the clips rest until the others are heard), and the
    // frame its next quantum should start at. The thread that renders the node owns them
    static constexpr long NO_JUMP = LONG_MIN;
    long lowShift = 0, lowTo = NO_JUMP, lowFrom = -1, lowNext = -1; bool lowRest = false;
    bool lowTail = false;                    // the jump's old place has as much before it as the track runs behind: its end is still played
    // Live with parts (part_clock.h, BusGraph::partNode): this quantum's place in the song (partOn: partNode set it, renderNode
    // takes it), where the next one would start (PART_PLACED: the notes stand where the song does, PART_LOST: nowhere), the seam in
    // it, and a held track's own round (hB > hA): its place = hA + (tick - hBase) round its length. The thread that renders the node
    static constexpr long PART_PLACED = LONG_MIN, PART_LOST = LONG_MIN + 1;
    bool partOn = false, partLow = false; long partPos = 0, partNext = PART_PLACED; int cutN = -1; long cutOld = 0;
    uint32_t cutRound = 0;                    // note chance before the part seam
    long hA = 0, hB = 0, hShift = 0; long long hBase = 0; uint32_t hNo = 0, hRound = 1, partPass = 1;   // partPass: a held track counts its own rounds; hNo, hRound: the part it is held in and the round that began at hBase (partOfHold)
    float dcL = 0, dcR = 0; int dcK = 0, dcAt = 0;   // a recording cut in the middle: its last step is taken away over CUT_SOFT frames
    static constexpr int CUT_SOFT = 240;
    Seam srcSeam, outSeam;   // an edit while the song plays: what goes into the devices, what comes out of them
    bool heldPart() const { return hB > hA; }
    // this quantum's output (after the pan): always stereo
    std::vector<float> oL, oR;
    // task NB, meters: sums since the meter thread last asked (device's thread only; engine_main.cpp publishes them)
    float mtPkL = 0, mtPkR = 0; double mtSsL = 0, mtSsR = 0, mtSlr = 0; uint32_t mtN = 0;
    ChannelLoudness mtLoud;   // LUFS and true peak, only while the Mixer shows them
    // task NB scopes (alengine 0.62, task UF3's 'NB needs'): the last SCN frames after the fader and pan, for the page's
    // header and mixer scopes (a cloud of dots, not a few points); written beside the sums, read at the meter hand-over
    static constexpr int SCN = 256;
    // task NB 1.24 (pre-fader sends, task API-110's 'NB needs'): after the devices, delay compensation and the utility, before the
    // fader and the pan; filled only when a send takes it (preUsed), stereo (a mono chain copied to both)
    std::vector<float> preL, preR; bool preUsed = false;
    float scL[SCN] = {}, scR[SCN] = {}; uint32_t scW = 0;
    // task RST-A: the last frames for the spectrum overlay (the 'eqspec' reports, id "trk:<node id>"); only the playing
    // project's nodes have one, and it is written only while an overlay shows this track
    std::shared_ptr<eqs::Ring> specR;
    int8_t watchK = -1;   // task MWV: the ring this node fills (-1 = not watched), set at the meter hand-over
    // task NB, input monitoring (alengine 0.17, the user's H22 pick R3): the engine sets monOn (device's thread) from the
    // track's mode; the input's channels monC0/monC1 replace the track's source, crossfaded over 64 frames (monG)
    bool monOn = false; int monC0 = 0, monC1 = 0; float monG = 0;
    bool ovsRamp = false;   // task OVS: this quantum's output fades in over 64 frames (a track's frozen song state joining the stopped render)
    bool hw() const { return (chain && chain->hardware) || (inst && inst->hardware()); }   // it plays through the sound card's other outputs and inputs (core/dev_outboard.h): always live
    bool plug = false;   // task OVS: holds a VST3 plug-in (instrument or effect): kept called while the transport stands, if plug-ins are kept
    // task NP 25 (alengine 0.89): mode "add" (the Voice device's Live): the input times monGain is added to the track's sound
    bool monAdd = false; float monGain = 1.f;
    bool instIn = false;   // task NP 13 (alengine 0.57): the instrument is being handed the input (Sing Synth)
    bool fresh = true;                       // task NB H26: this node's first quantum since prepare() (pans set, not glided)
    float nsLive = 0;                        // the same on the device's thread (only that thread touches it)
    // ---- the automatic background freeze: this track plays from a recording of itself (BusGraph::frzRead, frzThaw). The
    // instrument and the devices stay where they are and rest. Only the thread that renders the node touches this.
    enum { FRZ_OFF, FRZ_ON, FRZ_WARM };      // warm: rendered again under the recording, which is heard until frzLeft is over, then the two are crossfaded
    std::shared_ptr<const FrzTake> frz; uint8_t frzM = FRZ_OFF; bool frzWrap = false;
    long frzNext = -1, frzLeft = 0; int frzFade = 0;   // the frame it plays next (-1: not known), the frames until the crossfade, the crossfade's place
    float frzDL = 0, frzDR = 0; int frzD = 0;          // after a jump: how far the sound just before the new place lies from what was heard, taken away over FRZ_DECLICK frames (an attack at the new place keeps its edge)
    static constexpr int FRZ_DECLICK = 128;
    // ---- end background freeze ----
    float ns = 0, nsNow = 0;                 // what a quantum of this node costs (smoothed, and the last one), in ns; only the playback path and an export measure and read it
    // ---- task NB costs (UF, FT-F37 'NB needs'): the scene's id of each chain slot's device (the page's fx id, '' when not
    // sent), and this quantum's per-slot times (scratch, sized in prepare(); never allocated on the device's thread) ----
    std::vector<std::string> slotIds; std::vector<uint64_t> slotNs;
    // ---- task NB FX run 48: the Chord device (dev_midi.h). Every note the instrument gets goes through nOn/nOff: with an
    // on Chord in the track's chain each note becomes the chord (strummed, the added notes at the device's velocity); a
    // note-off ends exactly the notes its note-on made (chs.held), even if the chord changed in between. A strummed note
    // past this quantum waits in chs.q at its frame on the node's own clock (chs.clock: the first frame of the next
    // process()); chordFlush() hands this quantum's ones to the instrument before it renders. No allocation.
    struct ChordState {
        struct Out { uint8_t n = 0; uint8_t p[midi::Chord::kMax]; int32_t d[midi::Chord::kMax]; };
        struct Pend { long at; int kind; int pitch; double vel; long len; };
        static constexpr int kQ = 512;
        Out held[128]; Pend q[kQ]; int nq = 0; long clock = 0;
    } chs;
    const midi::Chord* chordDev() const {
        if (!chain) return nullptr;
        for (size_t i = 0; i < chain->size(); i++) { ChainSlot& s = chain->slot(i); if (s.on && s.type == "chord") return static_cast<const midi::Chord*>(&s.dev->proc()); }
        return nullptr;
    }
    // ---- task SNG3 (alengine 1.54): the Sing device. While the track is monitored (mode In; the page asks for it while Sing
    // listens) its input, mono, goes through the on Sing's front before the instrument renders; the notes it finds go through
    // nOn / nOff (so the Chord and followers act on them too) at the input sample where they were found, the Glide slide as
    // control 4 (semitones; pitch bend +-2 for an instrument that does not take it). Monitoring off: everything ends. ----
    bool sgDrums = false; int sgEnds[128];   // Drums mode: frames until the end of each pad's note, -1 none (read only while sgDrums)
    int sgHeld = -1; bool sgBent = false; int sgH[2] = {-1, -1};   // task SNG5: the harmony notes sounding with sgHeld
    midi::Sing* singDev() {
        if (!chain) return nullptr;
        for (size_t i = 0; i < chain->size(); i++) { ChainSlot& s = chain->slot(i); if (s.on && s.type == "sing") return static_cast<midi::Sing*>(&s.dev->proc()); }
        return nullptr;
    }
    void singRun(const float* monIn, int monCh, int monStride, int Q, double sr, float* x) {
        midi::Sing* sg = singDev();
        auto emit = [&](int off, int kind, int pitch, double v) {
            if (kind == 0) { nOn(off, pitch, v, -1, Q, sr); sgHeld = pitch;
                sgH[0] = sgH[1] = -1;   // task SNG5: the harmony voices start with the note
                if (sg) { sg->begun++; sg->lastVel = (float)v; sg->news = true; }
                if (sg && sg->harm) { int h[2]; const int n = sg->harmony(pitch, off, sr, h); const double hv = v * sg->hlev / 100.0;
                    for (int i = 0; i < n; i++) if (hv > 0) { nOn(off, h[i], hv, -1, Q, sr); sgH[i] = h[i]; } } }
            else if (kind == 1) { nOff(off, pitch, Q); if (sgHeld == pitch) sgHeld = -1;
                if (sg) sg->news = true;
                for (int& hx : sgH) if (hx >= 0) { nOff(off, hx, Q); hx = -1; } }
            else { if (!inst->ctl(4, 0, v)) inst->ctl(2, 0, std::max(-1.0, std::min(1.0, v / 2))); sgBent = v != 0; }
        };
        const bool listen = sg && monIn && monOn && !monAdd;
        if (sgDrums) { const bool over = !listen || !sg->drums; sgDrums = false;
            for (int k = 0; k < 128; k++) if (sgEnds[k] >= 0) { if (over || sgEnds[k] < Q) { nOff(over ? 0 : sgEnds[k], k, Q); sgEnds[k] = -1; } else { sgEnds[k] -= Q; sgDrums = true; } } }
        if (!listen) {
            if (sg && sg->front.active) sg->front.stop(emit);
            else if (!sg && (sgHeld >= 0 || sgBent)) { if (sgHeld >= 0) emit(0, 1, sgHeld, 0); if (sgBent) emit(0, 2, 0, 0.0); }
            if (sg && sg->hearing) { sg->hearing = false; if (sg->drums) sg->ear->end(); singTell(*sg, true, Q, sr); }
            return;
        }
        if (sg->front.sr != sr) { sg->front.make(sr); sg->ear->make(sr); }   // only when the rate differs from the one they were built for
        const bool drums = sg->drums;
        sg->take(emit);
        if (sg->drums && !drums) singTell(*sg, true, Q, sr); else if (drums && !sg->drums) sg->ear->end();
        sg->hearing = true;
        const bool k0 = monC0 < monCh, k1 = monC1 < monCh && monC1 != monC0;
        for (int i = 0; i < Q; i++) { const float* f = monIn + (size_t)i * monStride; x[i] = k0 && k1 ? .5f * (f[monC0] + f[monC1]) : k0 ? f[monC0] : k1 ? f[monC1] : 0.f; }
        if (sg->drums) {   // Drums mode: the Mouth Kit's ear plays the General MIDI pads of the track's instrument (an app that sent no examples, or tells of its own hits, plays them itself)
            if (sg->front.active) sg->front.stop(emit);
            const double loud = sg->front.vel / 100;   // Loudness; the nearly silent closed hat that stops an open one stays as it is
            sg->ear->input(x, Q, [&](int off, int pitch, double v) { if (v > .02) v = .85 * (1 - loud) + loud * v; const long len = std::max(1L, (long)(.1 * sr)); nOn(off, pitch, v, len, Q, sr);
                if (pitch >= 0 && pitch < 128) { if (!sgDrums) std::fill(sgEnds, sgEnds + 128, -1); sgDrums = true; sgEnds[pitch] = off + (int)len; } });   // an instrument that holds its notes gets the end too
            return;
        }
        sg->front.process(x, Q, emit);
        singTell(*sg, false, Q, sr);
    }
    // what Sing hears, to the app (instruments/sing_tell.h): when a note began or ended, and every 20 ms
    void singTell(midi::Sing& s, bool ends, int Q, double sr) {
        if (!s.tn[0]) return;
        s.since += Q;
        if (!ends && !s.news && s.since < (int)(.02 * sr)) return;
        const auto& tr = s.front.tr;
        sng::Heard e; std::memcpy(e.n, s.tn, sizeof e.n);
        e.raw = !ends && tr.voiced && tr.f0 > 0 ? (float)(69 + 12 * std::log2(tr.f0 / 440)) : 0.f;
        e.db = ends ? -120.f : (float)std::max(-120.0, tr.db); e.vel = s.lastVel; e.note = ends ? 0 : sgHeld; e.h[0] = ends ? -1 : sgH[0]; e.h[1] = ends ? -1 : sgH[1];
        e.count = s.begun; e.at = sng::heardClock();
        if (sng::tell(e)) { s.news = false; s.since = 0; }   // dropped: the next block tells it
    }
    void chordEmit(long at, int kind, int pitch, double vel, long len, int Q) {   // at: frames from the next process()'s start
        if (at < Q || chs.nq >= ChordState::kQ) { const int off = (int)std::max(0L, std::min(at, (long)Q - 1));
            if (kind) instOn(off, pitch, vel, len); else instOff(off, pitch); return; }
        chs.q[chs.nq++] = ChordState::Pend{chs.clock + at, kind, pitch, vel, len};
    }
    // ---- the note effects (Arpeggiator, MIDI Toolkit, Bouncy Notes; core/dev_midifx.h). With one of them on, every note the
    // instrument gets waits in noteBus until this block's noteFxRun() has taken it through the on note devices in the order
    // of the chain (the Chord among them); what comes out plays through rawOn/rawOff. noteBus is made in prepare().
    struct NoteBus { midi::NoteList in, a, b; };
    std::unique_ptr<NoteBus> noteBus;
    bool hasNoteFx() const {
        if (chain) for (size_t i = 0; i < chain->size(); i++) { const ChainSlot& s = chain->slot(i); if (s.on && midi::isNoteDevice(s.type)) return true; }
        return false;
    }
    template <class F> void eachNoteFx(F&& f) {
        if (chain) for (size_t i = 0; i < chain->size(); i++) { ChainSlot& s = chain->slot(i); if (s.on && (midi::isNoteDevice(s.type) || s.type == "chord")) f(static_cast<midi::NoteFx&>(s.dev->proc())); }
    }
    // still playing something by itself after the keys are up (a ball that bounces, an echo)
    bool noteFxBusy() { bool x = false; if (noteBus) eachNoteFx([&](midi::NoteFx& d) { x |= d.busy(); }); return x; }
    void noteFxReset() { if (!noteBus) return; noteBus->in.n = 0; eachNoteFx([](midi::NoteFx& d) { d.reset(); }); }
    const midi::NoteList& noteFxThrough(const midi::NoteFx::Ctx& c) {   // the waiting notes through the devices, one after the other
        midi::NoteList* x = &noteBus->in; midi::NoteList* y = &noteBus->a;
        for (int i = 1; i < x->n; i++) { const midi::NoteEvt e = x->e[i]; int j = i; for (; j > 0 && x->e[j - 1].at > e.at; j--) x->e[j] = x->e[j - 1]; x->e[j] = e; }   // by time (kept in order at one moment)
        eachNoteFx([&](midi::NoteFx& d) { y->n = 0; d.run(*x, *y, c); x = y; y = x == &noteBus->a ? &noteBus->b : &noteBus->a; });
        noteBus->in.n = 0;
        return *x;
    }
    void noteFxRun(const RenderContext& ctx, double sr, int Q, size_t pos, bool rolling, int end = -1) {
        if (!noteBus) return;
        if (end < 0) end = Q;
        const int start = noteFxStart;
        if (end <= start) return;
        for (int i = 0; i < noteBus->in.n; ++i) noteBus->in.e[i].at -= start;
        midi::NoteFx::Ctx c; c.sr = sr; c.Q = end - start; c.rolling = rolling; c.bpf = std::max(1.0, (double)ctx.bpm) / (60.0 * sr); c.beat = (double)ctx.beat0 + ((long)pos + start) * c.bpf;
        const midi::NoteList& o = noteFxThrough(c);
        int seen = 0;
        for (int i = 0; i < o.n; i++) {
            const midi::NoteEvt& e = o.e[i]; const int off = start + (int)std::clamp(e.at, 0L, c.Q - 1);
            if (e.ctl) { const int bit = fxCtlBit(e.ctl, e.p); if (bit) { inst->ctl(e.ctl, e.p, e.v); seen |= bit; } }
            else if (e.on) rawOn(off, e.p, e.v, e.len, Q, sr); else rawOff(off, e.p, Q);
        }
        fxCtlEnd(fxCtl & ~seen); fxCtl = seen;
    }
    // the controllers the note devices hold on the instrument now (Bend, Note LFO): bit 1 the pitch, 2 the mod wheel, 4 pressure.
    // One that no device said again this block goes back to 0, so a device that is switched off or taken out leaves nothing bent.
    int fxCtl = 0;
    static int fxCtlBit(int kind, int num) { return kind == 4 ? 1 : kind == 1 && num == 1 ? 2 : kind == 3 ? 4 : 0; }
    void fxCtlEnd(int bits) { if (!inst) return; if (bits & 1) inst->ctl(4, 0, 0); if (bits & 2) inst->ctl(1, 1, 0); if (bits & 4) inst->ctl(3, 0, 0); }
    // a start or jump to a frame: the notes before it run through the devices unheard, in steps of a quarter second, from
    // the start of the longest note still held there (and as far back as a device remembers), at most 64 s
    template <class T> void noteFxWarm(const RenderContext& ctx, double sr, long frame, T&& tempoAt, int Q, bool rolling) {   // tempoAt(f): ctx has the song's tempo at frame f
        if (!noteBus) return;
        noteFxReset();
        midi::NoteFx::Ctx c; c.sr = sr; c.rolling = true; c.bpf = std::max(1.0, (double)ctx.lineBpm()) / (60.0 * sr);
        long mem = 0; eachNoteFx([&](midi::NoteFx& d) { mem = std::max(mem, d.memory(c)); });
        const long limit = std::max(0L, frame - (long)(64 * sr)); long from = std::max(limit, frame - mem);
        auto first = [&](long f) { return (size_t)(std::lower_bound(notes.begin(), notes.end(), f,
            [](const NoteEv& e, long at) { return e.frame < at; }) - notes.begin()); };
        const size_t e1 = first(frame);
        for (size_t j = first(limit); j < e1; ++j)
            if (notes[j].on == 1 && notes[j].frame + notes[j].len > frame) { from = std::min(from, notes[j].frame); break; }
        size_t i = first(from);
        primeClipPhrase(notes, e1, clipPhrase, clipEpoch);
        const long step = (long)(sr / 4);
        const bool chase = rolling && inst && !instByp && inst->chases(); double hv[128] = {}; long he[128] = {};   // the notes the devices hold on the instrument there (Instrument::chases)
        for (long f = from; f < frame; f += step) {
            tempoAt((size_t)f); c.bpf = std::max(1.0, (double)ctx.bpm) / (60.0 * sr);
            c.Q = std::min(step, frame - f); c.beat = (double)ctx.beat0 + (double)f * c.bpf;
            for (; i < e1 && notes[i].frame < f + c.Q; i++) {
                const NoteEv& e = notes[i]; if ((e.on != 1 && e.on != 0) || !plays(e)) continue;
                if (e.on) nOnE(e.frame - f, e, e.len, Q, sr, false, replayPitch(e, clipEpoch));
                else nOffE(e.frame - f, e, Q);
            }
            const midi::NoteList& o = noteFxThrough(c);
            if (chase) for (int k = 0; k < o.n; k++) { const midi::NoteEvt& e = o.e[k]; if (e.ctl || e.p < 0 || e.p > 127) continue;
                hv[e.p] = e.on ? e.v : 0; he[e.p] = e.on && e.len > 0 ? f + e.at + e.len : 0; }
        }
        if (chase) for (int p = 0; p < 128; p++) if (hv[p] > 0 && (!he[p] || he[p] > frame)) rawOn(0, p, hv[p], he[p] ? he[p] - frame : -1, Q, sr);
    }
    void push(long off, int pitch, double vel, long len, bool on) { midi::NoteEvt e; e.at = off; e.p = pitch; e.v = vel; e.len = len; e.on = on; noteBus->in.add(e); }
    void nOn(int off, int pitch, double vel, long len, int Q, double sr) { if (noteBus) push(off, pitch, vel, len, true); else rawOn(off, pitch, vel, len, Q, sr); }
    bool heldEnabled() const {
        return magnetPitched && kmag.on && kmag.pull.held != magnet::Held::Hold && magnet::adaptsHeld(kmag.pull);
    }
    int magnetPitch(int p, double frame, double inputMs, bool rolling,
                    magnet::History& phrase, const magnet::Counts* owners = nullptr, int sample = -1,
                    magnet::Strength automatic = magnet::Strength::Gentle, int takePitch = -1);
    int liveAttack(int played, double frame, double inputMs, bool rolling, int sample = 0,
                   uint32_t player = 0, magnet::Strength preferred = magnet::Strength::Gentle, bool* adapts = nullptr) {
        if (!kmag.on) return played;
        auto state = livePlayers.attack(player, preferred, inputMs, [&](uint32_t id) { return playerHeld(id); });
        const int heard = magnetPitch(played, frame, inputMs, rolling, state.phrase, &clipOwners, sample, state.strength);
        if (adapts) *adapts = magnetPitched && magnet::adaptsHeld(state.phrase.settings);
        const bool learns = kmag.pull.strength == magnet::Strength::Auto && magnet::learnsIn(kmag.pull.mode);
        const bool corrected = learns && !state.phrase.settings.bypass && heard != state.phrase.played;
        NOTE_TAP.magnet(tapId, played, heard, magnetGuide(state.phrase), player, corrected, learns ? bypassGesture : 0);
        return heard;
    }
    void advanceHeld(long pos, bool rolling, bool rest, int end);
    void advanceLane(NxLane& x, long pos, int begin, int end);
    void seedHeld(long frame, bool rolling, int off);
    void moveLiveHeld(const magnet::Source& source, int off, int Q, double sr, bool restoring = false);
    void moveClipHeld(ClipPhrase& phrase, magnet::Counts& owners, NxLane* lane,
                      const magnet::Source& source, long frame, int off, int Q, double sr, bool replay);
    void playNotes(NxLane* lane, long pos, int end);
    void playNote(NxLane* lane, const NoteEv& e, int off, bool replay = false);
    void playHeld(NxLane* lane, long pos, int begin, int end, bool rolling, bool clips, bool live,
                  bool replay = false);
    bool noteEditRoom() const {
        return noteBus ? noteBus->in.n + 2 <= midi::NoteList::kAttackCap : inst->noteEditRoom();
    }
    uint16_t magnetGuide(const magnet::History& phrase) const {
        return kmag.pull.mode == magnet::Mode::Guide && !magnetBypass && phrase.leader != -2 ?
               magnet::allowed({phrase.chord, phrase.key}, magnet::Mode::Guide) : 0;
    }
    static constexpr size_t clipReplayLimit = 256;
    void primeClipPhrase(const std::vector<NoteEv>& events, size_t end, ClipPhrase& phrase, uint64_t epoch);
    static int replayPitch(const NoteEv& e, uint64_t epoch) { return e.replayed == epoch ? e.replayPitch : e.pitch; }
    int chasePitch(const NoteEv& e, uint64_t epoch, long frame);
    void chaseNote(NxLane* lane, const NoteEv& e, long frame, int off);
    void chaseClips(NxLane* lane, long frame, int off);
    static void dropReplay(const NoteEv& e, uint64_t epoch, ClipPhrase& phrase) {
        if (e.replayed == epoch && e.replaySilent && phrase.silentCount && phrase.silent[e.replayPitch]) {
            --phrase.silent[e.replayPitch];
            --phrase.silentCount;
            e.replaySilent = false;
        }
    }
    int clipAttack(const NoteEv& e, uint64_t epoch, magnet::Counts& owners, ClipPhrase& phrase,
                   bool main, bool& retrigger, int preparedPitch, int sample);
    int clipRelease(const NoteEv& attack, uint64_t epoch, magnet::Counts& owners, ClipPhrase& phrase, bool main);
    void nOnE(int off, const NoteEv& e, long len, int Q, double sr, bool show = true, int preparedPitch = -1) {
        bool retrigger = false;
        if (heldEnabled() && e.vel > 0 && !noteEditRoom()) return;
        const int p = clipAttack(e, clipEpoch, clipOwners, clipPhrase, true, retrigger, preparedPitch, show ? off : -1);
        if (show && kmag.on) NOTE_TAP.magnet(tapId, e.pitch, e.heard, magnetGuide(clipPhrase));
        if (p < 0) return;
        if (e.keyed && len > 0 && e.keyEnd <= e.frame + e.len - len) clipPhrase.removeHeld(e);
        if (retrigger) nOff(off, p, Q);
        if (e.finger && inst) inst->ctl(FingerCtl::of(e.finger - 1, FingerCtl::On), 0, p);
        nOn(off, p, e.vel, len, Q, sr);
    }
    void nOffE(int off, const NoteEv& e, int Q) {
        const int p = clipRelease(e.on || e.attack >= notes.size() ? e : notes[e.attack], clipEpoch, clipOwners, clipPhrase, true);
        if (p < 0) return;
        if (e.finger && inst) inst->ctl(FingerCtl::of(e.finger - 1, FingerCtl::Off), 0, p);
        nOff(off, p, Q);
    }
    void nxOn(NxLane& x, int off, const NoteEv& e, long len, double sr, int preparedPitch = -1) {
        bool retrigger = false;
        if (heldEnabled() && e.vel > 0 && !x.inst->noteEditRoom()) return;
        const int p = clipAttack(e, x.epoch, x.owners, x.phrase, false, retrigger, preparedPitch, off);
        if (kmag.on) NOTE_TAP.magnet(tapId, e.pitch, e.heard, magnetGuide(x.phrase));
        if (p < 0) return;
        if (e.keyed && len > 0 && e.keyEnd <= e.frame + e.len - len) x.phrase.removeHeld(e);
        if (retrigger) {
            x.inst->noteOff(off, p);
            NOTE_TAP.put(tapId, p, 0, 0);
        }
        x.inst->noteOn(off, p, e.vel, len);
        NOTE_TAP.put(tapId, p, e.vel, len > 0 ? len / sr : 0);
    }
    void nxOff(NxLane& x, int off, const NoteEv& e) {
        const int p = clipRelease(e.on || e.attack >= x.notes.size() ? e : x.notes[e.attack], x.epoch, x.owners, x.phrase, false);
        if (p < 0) return;
        x.inst->noteOff(off, p);
        NOTE_TAP.put(tapId, p, 0, 0);
    }
    void nOff(int off, int pitch, int Q) { if (noteBus) push(off, pitch, 0, -1, false); else rawOff(off, pitch, Q); }
    // ---- end note effects ----
    void rawOn(int off, int pitch, double vel, long len, int Q, double sr) {
        NOTE_TAP.put(tapId, pitch, vel, len > 0 ? len / sr : 0);
        lastNote = pitch; for (BusNode* f : fol) if (f->inst && !f->instByp) f->inst->noteOn(off, pitch, vel, len);   // task KIN
        const midi::Chord* c = noteBus ? nullptr : chordDev(); ChordState::Out& o = chs.held[pitch & 127];
        if (!c || (c->n == 1 && c->iv[0] == 0)) { o.n = 0; instOn(off, pitch, vel, len); return; }
        if (o.n) for (int i = 0; i < o.n; i++) chordEmit(off + o.d[i], 0, o.p[i], 0, -1, Q);   // the same key again: its chord ends first
        o.n = 0;
        for (int i = 0; i < c->n; i++) {
            const int q = pitch + c->iv[i]; if (q < 0 || q > 127) continue;
            const double v = c->iv[i] == 0 ? vel : vel * c->vel; if (!(v > 0)) continue;
            const int32_t d = (int32_t)std::lround(i * c->strumMs * sr / 1000.0);
            o.p[o.n] = (uint8_t)q; o.d[o.n] = d; o.n++;
            chordEmit(off + d, 1, q, v, len, Q);
        }
    }
    void rawOff(int off, int pitch, int Q) {
        NOTE_TAP.put(tapId, pitch, 0, 0);
        for (BusNode* f : fol) if (f->inst && !f->instByp) f->inst->noteOff(off, pitch);   // task KIN
        ChordState::Out& o = chs.held[pitch & 127];
        if (!o.n) { instOff(off, pitch); return; }
        for (int i = 0; i < o.n; i++) chordEmit(off + o.d[i], 0, o.p[i], 0, -1, Q);
        o.n = 0;
    }
    void chordClear() { noteFxReset(); chs.nq = 0; for (auto& o : chs.held) o.n = 0; }
    void chordFlush(int Q) {   // before process(): this quantum's waiting notes, then the clock moves on by Q
        int k = 0;
        for (int i = 0; i < chs.nq; i++) {
            const ChordState::Pend e = chs.q[i];
            if (e.at < chs.clock + Q) { if (!instByp) { const int off = (int)std::max(0L, e.at - chs.clock); if (e.kind) instOn(off, e.pitch, e.vel, e.len); else instOff(off, e.pitch); } }
            else chs.q[k++] = e;
        }
        chs.nq = k; chs.clock += Q;
    }
};

struct BusGraph {
    double sr = 48000;
    int quantum = 512;
    float master = 1, masterNow = 1;         // masterNow: see BusNode::volNow
    std::vector<int> masterFxMap; std::vector<std::string> masterIds;   // masterIds: each slot's page id (as slotIds)
    RenderContext ctx;
    std::vector<std::unique_ptr<AppRandom>> seeded;   // an export's own random numbers, one set per device (SceneOpts::seed)
    // task NB tempo (NP 7's 'NB needs'): the song's tempo map on the engine's line (scene 'tmap'); empty: none
    std::vector<double> tmW, tmB, tmT;
    // the rendering thread's tempo for the block at pos: the song's bpm there and the beat0 that puts pos on the song's beat
    void songAt(long pos) { ctx.currentFrame = (double)std::max(0L, pos); tempoHere((size_t)std::max(0L, pos)); }   // Live with parts: a quantum may start a little before the song does
    RenderContext::ClockScope renderAt(long pos, const PerformedClock* pads = nullptr, int64_t renderNs = 0) {
        RenderContext::rolling() = !liveOnly;
        songAt(pos);
        return RenderContext::ClockScope(ctx, liveOnly && pads && pads->rolling ? pads : nullptr, renderNs);
    }
    void tempoHere(size_t pos) {
        RenderContext::bars() = &bars;
        if (tmW.empty()) { ctx.tempoOff(); return; }
        double b, t; tempoAt((double)pos, b, t);
        ctx.tempoHere(t, b - (double)pos * t / (60.0 * sr));
    }
    Bars bars;                               // the time signatures, and the loop or part that goes round
    void loopHere(const PartNow& s) {        // each quantum, before it is rendered
        if (!s.loop && !s.on) { bars.loop(-1, -1); return; }
        double a, b, t; tempoAt((double)s.a, a, t); tempoAt((double)s.b, b, t); bars.loop(a, b);
    }
    void tempoAt(double pos, double& b, double& t) const {   // the song's beat and tempo at a frame
        const double lb = ctx.lineBpm(), w = ctx.beat0.base + pos * lb / (60.0 * sr);
        if (tmW.empty()) { b = w; t = lb; return; }
        const size_t N = tmW.size(); size_t i = (size_t)(std::upper_bound(tmW.begin(), tmW.end(), w) - tmW.begin());
        if (i == 0) { t = tmT[0]; b = tmB[0] - (tmW[0] - w) * t / lb; }
        else if (i >= N) { t = tmT[N - 1]; b = tmB[N - 1] + (w - tmW[N - 1]) * t / lb; }
        else { const double f = (w - tmW[i - 1]) / (tmW[i] - tmW[i - 1]); t = tmT[i - 1] + f * (tmT[i] - tmT[i - 1]); b = tmB[i - 1] + f * (tmB[i] - tmB[i - 1]); }
    }
    // Invert the prepared tempo map. At a repeated beat, use its last row.
    double magnetFrame(double beat) const {
        const double bpm = ctx.lineBpm();
        double line = beat;
        if (!tmB.empty()) {
            const size_t i = std::upper_bound(tmB.begin(), tmB.end(), beat) - tmB.begin();
            if (i == 0) line = tmW.front() + (beat - tmB.front()) * bpm / tmT.front();
            else if (i == tmB.size()) line = tmW.back() + (beat - tmB.back()) * bpm / tmT.back();
            else line = tmW[i - 1] + (beat - tmB[i - 1]) * (tmW[i] - tmW[i - 1]) / (tmB[i] - tmB[i - 1]);
        }
        return (line - ctx.beat0.base) * 60 * sr / bpm;
    }
private:
    magnet::Harmony harmony;
    static magnet::EffectHarmony::Span effectHarmonyAt(const void* graph, double frame) {
        const auto& g = *static_cast<const BusGraph*>(graph);
        // Absorb round-off in the frame/beat conversion, even late in a long render.
        const double rounding = std::max(1e-8, std::fabs(frame) * (8 * std::numeric_limits<double>::epsilon()));
        double beat, bpm;
        g.tempoAt(frame + rounding, beat, bpm);
        double next = INFINITY;
        const auto source = g.harmony.atWithTiming(beat, [](double) { return -1.; }, &next, 0);
        auto chord = source.now;
        if (!chord.notes && source.key.root >= 0)
            chord = {static_cast<uint16_t>(1u << source.key.root), 0, source.key.root};
        const double end = std::isfinite(next) ? std::max(frame + 1, std::ceil(g.magnetFrame(next) - rounding)) : INFINITY;
        return {chord, end};
    }
    std::vector<magnet::Link> magnetLinks;
    struct PushInput { std::string id; magnet::HeldInput keys; };
    std::vector<PushInput> pushInputs;
    std::array<char, 48> legacyPushOwner{};
    struct MagnetChange { int leader, sample; magnet::HeldInput::State before; };
    std::array<MagnetChange, 512> magnetChanges;
    size_t magnetChangeCount = 0;
    int magnetLastSample = 0;
    uint64_t magnetBlock = 0;
    double magnetBlockMs = 0;
    double magnetMs(int sample) const { return magnetBlockMs + sample * 1000.0 / sr; }
public:
    void clearPush() {
        for (auto& input : pushInputs) input.keys = {};
        legacyPushOwner = {};
    }
    void carryMagnet(const BusGraph& old) {
        magnetBlock = old.magnetBlock;
        magnetBlockMs = old.magnetBlockMs;
        legacyPushOwner = old.legacyPushOwner;
        for (auto& input : pushInputs) {
            const auto prior = std::find_if(old.pushInputs.begin(), old.pushInputs.end(),
                [&](const PushInput& p) { return p.id == input.id; });
            if (prior != old.pushInputs.end()) input.keys = prior->keys;
            else if (!old.pushInputs.empty() && input.id == old.legacyPushOwner.data())
                input.keys = old.pushInputs.front().keys;
        }
    }
    magnet::HeldHarmony carryHeldHarmony(const BusGraph& old, const BusNode& was, const BusNode& now,
                                         magnet::HeldHarmony state) const {
        if (!was.heldEnabled() || !now.heldEnabled() || was.kmag.follow != now.kmag.follow ||
            was.kmag.leader != now.kmag.leader || was.kmag.pull.mode != now.kmag.pull.mode ||
            was.kmag.pull.held != now.kmag.pull.held) return {};
        if (state.leader < 0) return state;
        const auto leader = (size_t)state.leader;
        if (leader < old.nodes.size()) {
            state.leader = find(old.nodes[leader].id);
            return state.leader >= 0 ? state : magnet::HeldHarmony{};
        }
        const auto push = leader - old.nodes.size();
        if (push < old.pushInputs.size()) for (size_t i = 0; i < pushInputs.size(); ++i)
            if (pushInputs[i].id == old.pushInputs[push].id) {
                state.leader = (int)(nodes.size() + i);
                return state;
            }
        return {};
    }
    void pushVoicing(std::string_view id, int val, bool on, bool panic, int sample) {
        auto change = [&](size_t i) {
            auto& keys = pushInputs[i].keys;
            const auto before = keys.state();
            if (panic) keys = {};
            else {
                keys.change(val & 0xFFF, val >> 12, on);
                recogniseMagnet(keys, before, sample);
            }
            rememberMagnet((int)(nodes.size() + i), sample, before, keys.state());
        };
        if (pushInputs.empty()) return;
        for (size_t i = 1; i < pushInputs.size(); ++i)
            if (pushInputs[i].id == id) { change(i); break; }
        // Old songs can have an undifferentiated Push cable. One controller
        // owns it until it releases its last voicing.
        if (id == legacyPushOwner.data() || (on && !legacyPushOwner[0] && id.size() < legacyPushOwner.size())) {
            std::copy(id.begin(), id.end(), legacyPushOwner.begin());
            legacyPushOwner[id.size()] = 0;
            change(0);
            if (!pushInputs[0].keys.notes) legacyPushOwner = {};
        }
    }
    void readHarmony(const JValue& h) { harmony.read(h); }
    magnet::Source harmonyAt(double beat, double frame, double* nextBeat = nullptr) const {
        return harmony.atWithTiming(beat, [&](double next) { return (magnetFrame(next) - frame) * 1000 / sr; }, nextBeat);
    }
    void beginMagnetBlock(long) {
        ++magnetBlock;
        magnetBlockMs += quantum * 1000.0 / sr;
        magnetChangeCount = 0;
        magnetLastSample = 0;
    }
    void rememberMagnet(int leader, int sample, magnet::HeldInput::State before, magnet::HeldInput::State after) {
        if (magnetChangeCount < magnetChanges.size() && (before.notes != after.notes || before.low != after.low)) {
            magnetChanges[magnetChangeCount++] = {leader, sample, before};
            magnetLastSample = std::max(magnetLastSample, sample);
        }
    }
    void recogniseMagnet(magnet::HeldInput& held, magnet::HeldInput::State before, int sample) {
        held.recognise(before, magnetMs(sample));
    }
    magnet::Source magnetSource(const BusNode& follower, double beat, double frame, bool rolling, int sample,
                                int* nextSample = nullptr, bool replay = false, uint32_t round = 0,
                                bool* complete = nullptr, double* nextFrame = nullptr) const {
        double nextBeat = INFINITY;
        const bool wantEdge = nextSample || nextFrame;
        const auto song = harmonyAt(beat, frame, wantEdge ? &nextBeat : nullptr);
        const int fromSample = std::max(0, sample);
        auto edge = [&](double offset) {
            const double advance = std::max(1., std::ceil(offset - 1e-8));
            if (nextSample && advance < *nextSample - fromSample) *nextSample = fromSample + (int)advance;
            if (nextFrame) *nextFrame = std::min(*nextFrame, frame + advance);
        };
        if (wantEdge && rolling && std::isfinite(nextBeat)) edge(magnetFrame(nextBeat) - frame);
        const int push = (int)nodes.size(); // the first Push slot, after track slots
        const auto link = magnetLinks[(size_t)(&follower - nodes.data())];
        magnet::Chord played;
        bool exact = true;
        unsigned offlineWork = UINT_MAX;
        unsigned& work = fullClipReplay ? offlineWork : follower.heldWork;
        auto held = [&](int leader, magnet::Follow follow) {
            const bool live = sample >= 0 && !replay;
            auto state = !live ? magnet::HeldInput::State{} :
                         leader >= push ? pushInputs[leader - push].keys.state() :
                         nodes[leader].leaderPreviewReady && sample == nodes[leader].leaderSample ?
                         nodes[leader].leaderPreview.state() : nodes[leader].leaderKeys.state();
            if (live && sample < magnetLastSample) for (size_t i = magnetChangeCount; i-- > 0;) {
                const auto& change = magnetChanges[i];
                if (change.leader == leader && sample < change.sample) {
                    state = change.before;
                    if (nextSample) edge(change.sample - sample);
                }
            }
            const auto liveState = state;
            if (nextSample && follow != magnet::Follow::Track && liveState.settled.notes) {
                const double ms = liveState.changedMs + magnet::HeldInput::recognitionMs - magnetMs(sample);
                if (ms > 0) edge(ms * sr / 1000);
            }
            magnet::HeldInput::State prior;
            if (leader < push && rolling) {
                const BusNode& from = nodes[leader];
                // Clip harmony follows the destination's musical position. Live input above is on the block's input clock.
                const long at = (long)frame;
                if (wantEdge && !from.instByp) {
                    auto next = [&](long anchor, long delay) {
                        const long change = from.leaderClips.next(anchor, round);
                        if (change != LONG_MAX) edge((double)change + delay - at);
                    };
                    next(at, 0);
                    if (follow != magnet::Follow::Track) {
                        const long delay = (long)(magnet::HeldInput::recognitionMs * sr / 1000);
                        next(at - delay, delay);
                    }
                    if (srcEnd > at) edge((double)srcEnd - at);
                }
                if (!from.instByp && at >= 0 && at < srcEnd) {
                    exact &= from.leaderClips.held(at, round, state.notes, state.low, work);
                    if (follow != magnet::Follow::Track && magnet::pitchClasses(state.notes) < 3)
                        exact &= from.leaderClips.held(at - (long)(magnet::HeldInput::recognitionMs * sr / 1000), round,
                                                       prior.notes, prior.low, work);
                }
            }
            played = state.chord();
            if (follow == magnet::Follow::Track) return played;
            if ((liveState.notes == state.notes || magnet::pitchClasses(state.notes) < 3) &&
                (liveState.notes || liveState.settled.notes)) {
                if (const auto chord = liveState.interpreted(magnetMs(sample)); chord.notes) return chord;
            }
            if (magnet::pitchClasses(prior.notes) >= 3) return prior.chord();
            if (follow == magnet::Follow::Chord && magnet::pitchClasses(state.notes) < 3 &&
                magnet::infer(played, song.now).notes == played.notes) return magnet::Chord{};
            return played;
        };
        auto source = magnet::resolve(link, song, (int)magnetLinks.size(), held, [&](int i) {
            return i < push && nodes[i].kmag.on ? magnetLinks[i] : magnet::Link{};
        });
        if (source.leader >= 0) source.played = played;
        if (complete) *complete = exact;
        if (!exact) source.leader = -2;
        return source;
    }
    void prepareHeldIndexes() {
        const auto adaptive = std::count_if(nodes.begin(), nodes.end(), [](const BusNode& n) { return n.kmag.on; });
        constexpr unsigned workPerQuantum = 4096;
        unsigned budget = workPerQuantum;
        size_t tracks = (size_t)adaptive;
        for (size_t k = 0; k < nodes.size(); ++k) {
            auto& n = nodes[k];
            n.heldIndexFollowers.clear();
            n.heldIndexValid = true;
            n.heldIndex = {};
            n.heldIndexAllRounds = true;
            n.heldWork = n.heldWorkLimit = 0;
        }
        for (size_t k = 0; k < nodes.size(); ++k) {
            auto& n = nodes[k];
            if (!n.kmag.on) continue;
            n.heldWork = n.heldWorkLimit = (unsigned)std::min<size_t>(BusNode::heldWorkPerBlock, budget / tracks--);
            budget -= n.heldWorkLimit;
            if (!n.heldEnabled()) continue;
            for (auto link = magnetLinks[k]; link.leader >= 0 && (size_t)link.leader < nodes.size();) {
                auto& leader = nodes[link.leader];
                leader.heldIndexFollowers.push_back(k);
                n.heldIndexAllRounds &= leader.leaderClips.allRounds;
                link = leader.kmag.on ? magnetLinks[link.leader] : magnet::Link{};
            }
            for (uint32_t round = 0; round < (n.heldIndexAllRounds ? 1u : 2u); ++round) {
                auto& index = n.heldIndex[round];
                std::vector<HeldPitchIndex::Map> maps;
                magnet::HeldHarmony previous;
                for (long at = 0;;) {
                    double beat, bpm;
                    tempoAt(at, beat, bpm);
                    double next = INFINITY;
                    const auto source = magnetSource(n, beat, at, true, -1, nullptr, true, round, nullptr, &next);
                    if (previous.changed(source)) {
                        index.edges.push_back(at);
                        if (n.kmag.pull.held != magnet::Held::Stop) {
                            HeldPitchIndex::Map map;
                            for (int p = 0; p < 128; ++p) map[p] = (int8_t)magnet::heldPitch(p, source, n.kmag.pull);
                            maps.push_back(map);
                        }
                    }
                    if (!(next < (double)LONG_MAX) || next <= (double)at) break;
                    at = (long)next;
                }
                index.build(maps);
            }
        }
    }
    std::unique_ptr<Chain> masterChain;
    Ears masterEars;                         // what the Master's devices listen to
    ChainMade masterMade;
    // task W2-C: this graph takes the place of `o` with the same tempo: the devices kept from it hear this one's tempo changes
    void follow(const BusGraph& o) { ctx.bpm.as = o.ctx.bpm.me(); ctx.beat0.as = o.ctx.beat0.me(); }
    std::vector<BusNode> nodes;
    std::vector<BusConn> masterIn;
    long srcEnd = std::numeric_limits<long>::max();   // endSources
    int nudgeLead = 0;                       // task NB H29: the early shift in samples (every source waits it: part of the lead)
    // reduced latency: the engine's flags by node index (null in every render: exports never see them). 1: a track that may be
    // played (selected, open in the piano roll), 2: one that is about to be (armed); lowWay 0: switched off
    const std::atomic<uint8_t>* played = nullptr; int playedN = 0; const std::atomic<int>* lowWay = nullptr, *lowSlow = nullptr;   // lowSlow: tenths of a ms of effect delay a played track may have; 0: any
    std::vector<int> topo;                   // nodes in an order where every input is ready
    // ---- task NB costs (UF, FT-F37 'NB needs': costs:[{track,device,us}] in status). Only the live engine's graph times
    // (timeCosts, set by loadProject; exports and checks never do); the times never touch a sample. Per node, one writer at a
    // time (the device's thread or the playback path's thread), read by the command thread's status. ----
    static constexpr size_t kCostDevs = 48;
    struct CostAcc {
        std::atomic<uint64_t> inst{0}, rest{0}, frames{0}, full{0}, fullFrames{0}; std::atomic<uint64_t> dev[kCostDevs];
        std::atomic<uint64_t> instTop{0}, devTop[kCostDevs];   // the longest single quantum since the last reading (trackCosts sets it back to 0)
        CostAcc() { for (auto& d : dev) d.store(0, std::memory_order_relaxed); for (auto& d : devTop) d.store(0, std::memory_order_relaxed); }
    };
    bool timeCosts = false; std::unique_ptr<CostAcc[]> costs; size_t costN = 0;
    CostAcc masterCost; std::vector<uint64_t> masterNs;   // the master's own devices (Mixer > Performance impact)
    static uint64_t costNow() { return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    static void costAdd(std::atomic<uint64_t>& a, uint64_t v) { a.store(a.load(std::memory_order_relaxed) + v, std::memory_order_relaxed); }
    static void costTop(std::atomic<uint64_t>& a, uint64_t v) { if (v > a.load(std::memory_order_relaxed)) a.store(v, std::memory_order_relaxed); }
    void costsInit() {   // after prepare(), before the graph plays (loadProject)
        lowSay.reset(new std::atomic<uint8_t>[nodes.size() + 1]); for (size_t i = 0; i <= nodes.size(); i++) lowSay[i].store(0);
        costN = nodes.size(); costs.reset(new CostAcc[costN ? costN : 1]);
        frzSay.reset(new std::atomic<uint8_t>[costN ? costN : 1]); for (size_t i = 0; i < costN; i++) frzSay[i].store(nodes[i].frzM);
        for (auto& n : nodes) n.slotNs.assign(std::min(kCostDevs, n.chain ? n.chain->size() : (size_t)0), 0);
        masterNs.assign(std::min(kCostDevs, masterChain ? masterChain->size() : (size_t)0), 0);
        timeCosts = true;
    }

    std::vector<std::string> keyDropped;     // task NB: keys played as no key (gone, or would close a loop), for the log
    int find(const std::string& id) const { for (size_t i = 0; i < nodes.size(); i++) if (nodes[i].id == id) return (int)i; return -1; }

    bool prepare(std::string& err) {
        ctx.sampleRate = sr; ctx.quantum = quantum; ctx.currentFrame = 0;
        for (auto& n : nodes) {
            n.keys.clear();
            // task NB (API-94 'NB needs', 7 Dec): a key naming a track that is gone plays as no key (the web engine's way), the song loads
            for (auto& kn : n.keyNames) { const int f = find(kn.second); if (f < 0) continue; n.keys.push_back({kn.first, f}); }
        }
        for (size_t s = 0; s < nodes.size(); s++) for (auto& to : nodes[s].playNames) { const int f = find(to); if (f >= 0 && f != (int)s) nodes[f].keys.push_back({DevAt(kNoSlot), (int)s}); }
        masterEars.keys.clear(); masterEars.kinSlots.clear();   // the Master hears every track: no loop is possible
        for (auto& kn : masterEars.keyNames) if (const int f = find(kn.second); f >= 0) masterEars.keys.push_back({kn.first, f});
        for (auto& kn : masterEars.noteNames) if (const int f = find(kn.second); f >= 0) masterEars.kinSlots.push_back({kn.first, f});
        for (auto& n : nodes) { n.kinSlots.clear(); n.fol.clear(); }   // task KIN
        for (auto& n : nodes) {
            for (auto& kn : n.noteNames) { const int f = find(kn.second); if (f >= 0 && nodes[f].id != n.id) n.kinSlots.push_back({kn.first, f}); }
            if (!n.instNoteSrc.empty()) { const int f = find(n.instNoteSrc); if (f >= 0 && nodes[f].id != n.id) nodes[f].fol.push_back(&n); }
        }
        keyDropped.clear();
        for (auto& n : nodes) for (auto& kn : n.keyNames) if (find(kn.second) < 0) keyDropped.push_back(n.id + ": unknown key " + kn.second);
        // task NB (API 'NB needs', 7 Dec): a key that would close a loop plays as no key; a loop of the routing itself is still refused.
        // Keys are taken one by one; each one is kept only if the graph (connections + the keys kept so far) stays without a loop.
        {
            std::vector<std::vector<std::pair<DevAt, int>>> want(nodes.size());
            for (size_t i = 0; i < nodes.size(); i++) { want[i].swap(nodes[i].keys); }
            auto acyclic = [&]() -> bool {
                std::vector<int> st(nodes.size(), 0); bool ok = true;
                std::function<void(int)> go = [&](int i) {
                    if (!ok || st[i] == 2) return; if (st[i] == 1) { ok = false; return; }
                    st[i] = 1;
                    for (auto& c : nodes[i].in) go(c.from);
                    for (auto& k : nodes[i].keys) go(k.second);
                    st[i] = 2;
                };
                for (size_t i = 0; i < nodes.size() && ok; i++) go((int)i);
                return ok;
            };
            const bool routingOk = acyclic();   // no keys yet: a loop here is the routing's own (refused below with its message)
            for (size_t i = 0; i < nodes.size(); i++) for (auto& k : want[i]) {
                nodes[i].keys.push_back(k);
                if (routingOk && !acyclic()) { nodes[i].keys.pop_back(); keyDropped.push_back(nodes[i].id + ": key " + nodes[k.second].id + " would close a loop"); }
            }
            auto quiet = [](DevAt, ChainSlot& s) { Processor& pr = s.dev->proc(); pr.keyL = pr.keyR = nullptr; };
            for (auto& n : nodes) if (n.chain) eachDevice(*n.chain, quiet);
            if (masterChain) eachDevice(*masterChain, quiet);
        }
        for (auto& n : nodes) { n.playedBy.clear(); for (auto& k : n.keys) if (k.first.slot == kNoSlot) n.playedBy.push_back(k.second); }   // one that would close a loop is not among them
        for (auto& n : nodes) n.playOk.clear();
        for (auto& n : nodes) if (n.inst) for (int from : n.playedBy) nodes[(size_t)from].playOk.push_back(NoteSend::key(n.id));
        // ---- task NB 0.84: a connection naming a device ("dev": its page fx id) takes that device's second output ----
        for (auto& n : nodes) n.aux.clear();
        auxAny = false;
        auto auxRes = [&](BusConn& c, const std::string& to) -> bool {
            if (c.auxDev.empty()) { c.aux = -1; return true; }
            BusNode& s = nodes[c.from]; int slot = -1;
            for (size_t k = 0; k < s.slotIds.size(); k++) if (s.slotIds[k] == c.auxDev) { slot = (int)k; break; }
            if (slot < 0 || !s.chain) { err = to + " takes the second output of an unknown device " + c.auxDev + " on " + s.id; return false; }
            int a = s.auxFind((size_t)slot);
            if (a < 0) { BusNode::AuxOut o; o.slot = (size_t)slot; s.aux.push_back(std::move(o)); a = (int)s.aux.size() - 1; }
            c.aux = a; auxAny = true; return true;
        };
        for (auto& n : nodes) for (auto& c : n.in) if (!auxRes(c, n.id)) return false;
        for (auto& c : masterIn) if (!auxRes(c, "the master")) return false;
        for (auto& n : nodes) for (auto& o : n.aux) { o.L.assign(quantum, 0.f); o.R.assign(quantum, 0.f); }
        auxForce.assign(nodes.size(), 0);
        folAny = false; for (auto& n : nodes) folAny = folAny || !n.fol.empty() || !n.kinSlots.empty();
        // task NB 1.24: pre-fader sends: their sources keep a pre-fader copy; like a second output, source and taker on one path
        for (auto& n : nodes) { n.preUsed = false; n.preL.clear(); n.preR.clear(); }
        for (auto& n : nodes) for (auto& c : n.in) if (c.pre) { if (!c.send) c.pre = false; else { nodes[c.from].preUsed = true; auxAny = true; } }
        for (auto& c : masterIn) c.pre = false;
        auto early = [&](Ears& e) { for (auto& k : e.keys) if (e.keyPre(k.first)) { nodes[k.second].preUsed = true; auxAny = true; } };   // a sidechain that listens before the fader
        for (auto& n : nodes) early(n);
        early(masterEars);
        for (auto& n : nodes) if (n.preUsed) { n.preL.assign(quantum, 0.f); n.preR.assign(quantum, 0.f); }
        // ---- end task NB 0.84 ----
        // depth-first from the master: a node after everything that feeds it
        std::vector<int> state(nodes.size(), 0);
        topo.clear();
        std::function<bool(int)> visit = [&](int i) -> bool {
            if (state[i] == 2) return true;
            if (state[i] == 1) { err = "the routing has a loop at " + nodes[i].id; return false; }
            state[i] = 1;
            for (auto& c : nodes[i].in) if (!visit(c.from)) return false;
            for (auto& k : nodes[i].keys) if (!visit(k.second)) return false;   // a key is ready before the device that reads it
            state[i] = 2; topo.push_back(i); return true;
        };
        for (auto& c : masterIn) if (!visit(c.from)) return false;
        for (size_t i = 0; i < nodes.size(); i++) if (!visit((int)i)) return false;   // nodes that reach nothing still run (their devices keep time)
        // delay compensation (planDelays() below): every source is held back to the latest one, so the tracks stay in time
        for (auto& n : nodes) n.wasSource = n.isSource();   // task W2-C: as the graph was made (its clips may be swapped later)
        planDelays();
        startLines();
        // Resolve stable ids once. Validate even paused links so re-enabling a
        // cable cannot close a loop in a restored project.
        const int push = (int)nodes.size();
        pushInputs = {{magnet::pushSource, {}}};
        for (const auto& n : nodes) if (magnet::isPushSource(n.kmag.leader) &&
            std::none_of(pushInputs.begin(), pushInputs.end(), [&](const PushInput& p) { return p.id == n.kmag.leader; }))
            pushInputs.push_back({n.kmag.leader, {}});
        const int links = push + (int)pushInputs.size();
        magnetLinks.assign(links, {});
        for (int i = 0; i < push; ++i) {
            auto& n = nodes[i];
            const auto follow = n.kmag.follow;
            int leader = -1;
            if (follow != magnet::Follow::Song && !n.kmag.leader.empty()) {
                for (int p = 0; p < (int)pushInputs.size(); ++p)
                    if (pushInputs[p].id == n.kmag.leader) { leader = push + p; break; }
                if (leader < 0) leader = find(n.kmag.leader);
            }
            if (leader >= 0 && leader < push && (!nodes[leader].inst || !nodes[leader].magnetPitched)) leader = -1;
            if (!magnet::connect(magnetLinks.data(), links, i, {follow, leader}))
                magnetLinks[i] = {follow, -1};
        }
        for (auto& n : nodes) n.magnetLive = n.magnetLeader = false;
        for (int i = 0; i < push; ++i) {
            const auto link = magnetLinks[i];
            if (!nodes[i].kmag.on || link.leader < 0) continue;
            nodes[i].magnetLive = true;
            if (link.leader < push) nodes[link.leader].magnetLive = nodes[link.leader].magnetLeader = true;
        }
        for (auto& n : nodes) {
            n.notePos = 0;
            n.magnetGraph = this;
            if (n.inst) {
                n.leaderClips.spans.clear();
                n.leaderClips.add(n.notes);
                for (const auto& x : n.nx) n.leaderClips.add(x.notes);
                n.leaderClips.prepare();
            }
            n.noteBus.reset(n.inst && n.hasNoteFx() ? new BusNode::NoteBus() : nullptr);
            // at one frame: note offs, then controllers, then note ons
            sortNotes(n.notes);
            n.clipControls.prepare(n.notes);
            for (auto& x : n.nx) {   // task NP 3: the expression lanes, the same order
                sortNotes(x.notes);
                x.controls.prepare(x.notes);
                x.pos = 0; x.gk = x.sk = 0; x.L.assign(quantum, 0.f); x.R.assign(quantum, 0.f); x.stopped = false;
            }
            for (auto& x : n.npLv) { x.L.assign(quantum, 0.f); x.R.assign(quantum, 0.f); }   // task NP 23
        }
        prepareHeldIndexes();
        for (auto& n : nodes) { n.fresh = true; n.oL.assign(quantum, 0); n.oR.assign(quantum, 0); }
        for (auto* w : {&wL, &wR, &wtL, &wtR, &wvL, &wvR, &wsL, &wsR}) w->assign(quantum, 0.f);
        for (auto* w : {&pL, &pR, &ptL, &ptR, &pvL, &pvR, &psL, &psR}) w->assign(quantum, 0.f);
        ownL.resize(nodes.size()); ownR.resize(nodes.size()); for (size_t i = 0; i < nodes.size(); i++) { ownL[i] = nodes[i].oL.data(); ownR[i] = nodes[i].oR.data(); }
        fresh = true;
        planJobs();
        return true;
    }
    // Who waits for whom, for the thread pool (node_pool.h). The connections and the keys, and what else one node takes from
    // another: notes for an instrument or a device (task KIN) keep the order they have in `topo`, so the sound is the same.
    // Called by prepare(); again after the nodes or their connections changed, with the audio threads off the graph.
    JobPlan jobs;
    void planJobs() {
        std::vector<std::pair<int, int>> e; std::vector<int> at(nodes.size(), 0);
        for (size_t i = 0; i < topo.size(); i++) at[(size_t)topo[i]] = (int)i;
        auto tie = [&](int a, int b) { if (a != b) e.push_back(at[(size_t)a] < at[(size_t)b] ? std::make_pair(a, b) : std::make_pair(b, a)); };
        for (int i = 0; i < (int)nodes.size(); i++) {
            for (auto& c : nodes[i].in) e.push_back({c.from, i});
            for (auto& k : nodes[i].keys) e.push_back({k.second, i});
            for (auto& k : nodes[i].kinSlots) tie(k.second, i);
            for (BusNode* f : nodes[i].fol) tie(i, (int)(f - nodes.data()));
        }
        jobs.make((int)nodes.size(), e);
        poolW.assign((size_t)(NodePool::MAXT - 1) * 8 * (size_t)quantum, 0.f);
    }
    std::vector<float> poolW;                // the pool threads' own scratch, eight blocks each
    struct PoolJob { BusGraph* g; size_t pos; bool meter; const float* in; int64_t ns; };
    static void poolRun(void* c, int ni, int worker) {
        const PoolJob& j = *(const PoolJob*)c; BusGraph& g = *j.g; const size_t Q = (size_t)g.quantum;
        AL_RT_SCOPE_IF(!j.meter);   // an export (meter) is in no hurry
        float* w[8];
        if (worker == 0) { float* own[8] = {g.pL.data(), g.pR.data(), g.ptL.data(), g.ptR.data(), g.pvL.data(), g.pvR.data(), g.psL.data(), g.psR.data()}; std::copy(own, own + 8, w); }
        else for (size_t k = 0; k < 8; k++) w[k] = g.poolW.data() + ((size_t)(worker - 1) * 8 + k) * Q;
        const auto clock = g.renderAt((long)j.pos, nullptr, j.ns);
        g.timedNode(ni, j.pos, w, j.in, j.meter);
    }
    void liveNode(int ni, size_t pos, float* const* w, const float* const* srcL, const float* const* srcR, const float* monIn) {
        const uint64_t t0 = costNow(); renderNode(ni, pos, w, srcL, srcR, monIn, true);
        const float d = (float)(costNow() - t0); float& s = nodes[ni].nsLive; s += (d - s) * (d > s ? 0.25f : 0.02f);
    }
    void timedNode(int ni, size_t pos, float* const* w, const float* in, bool meter) {
        const uint64_t t0 = costNow();
        renderNode(ni, pos, w, ownL.data(), ownR.data(), in, meter);
        BusNode& n = nodes[ni]; n.nsNow = (float)(costNow() - t0); n.ns += (n.nsNow - n.ns) * (n.nsNow > n.ns ? 0.25f : 0.02f);
    }
    bool poolFits(const NodePool* p, int threads) const { return p && threads > 1 && p->threads() > 1 && nodes.size() > 1 && nodes.size() <= (size_t)NodePool::MAXJ && jobs.size() == (int)nodes.size(); }
    // for a render that runs as fast as it can: how many threads are worth waking for a quantum that takes `ns` in all
    static int threadsFor(float ns, int most) { return std::max(1, std::min(most, (int)(ns / 25000.f) + 1)); }
    float nsAll() const { float s = 0; for (auto& n : nodes) s += n.ns; return s; }
    // the dear ones first: a long track that starts last is what everybody would wait for (now and then, no allocation)
    void sortJobs() { std::sort(jobs.order.begin(), jobs.order.end(), [&](int a, int b) { return nodes[a].ns != nodes[b].ns ? nodes[a].ns > nodes[b].ns : a < b; }); }

    // the latency the graph adds before a source's first sample is heard (the instruments' and look-ahead alignment)
    // (task NB H29: the nudges are left out of the maximum and the early shift is added: a track nudged late stays late)
    // (task NB, NP 5's 'NB needs' 1, 4 Dec: plus the source's own latency: every source is heard maxLat after its notes, so a
    // song whose instruments all report latency (Acid, Psy Bass: 20) is late by that much too, and a track beside a latent one
    // was cut 20 frames early in an export: the lead is the alignment target, not the largest added delay)
    // task NB 0.91 (BH2 E3c's 'NB needs'): a source's own latency exactly as prepare() counts it (instrument + its devices' most)
    // on a group or a return only what a device looks ahead counts: its grid devices are on the grid there and add nothing
    static int slotLat(BusNode& n, size_t k) {
        ChainSlot& s = n.chain->slot(k); if (!s.on) return 0;
        const Processor& pr = s.dev->proc();
        return n.isSource() ? std::max(pr.maxAddedLatency(), pr.lookAhead()) : pr.lookAhead();
    }
    static int latUpTo(BusNode& n, size_t slots) {   // the instrument and the first `slots` devices
        int l = n.inst ? n.inst->latency() : 0;
        if (n.chain) for (size_t k = 0; k < n.chain->size() && k < slots; k++) l += slotLat(n, k);
        return l;
    }
    static int latUpTo(BusNode& n, const DevAt& a) { return latUpTo(n, a.slot) + a.before(n.chain.get()); }
    static constexpr double MOST_LATE = 20;   // seconds: a delay line only takes the memory that its delay needs
    // how late the sound is there, behind the clock: at the device `slot` of node i (-1: past the fader's delay), of the Master for i < 0. What a
    // lane does has to meet the sound it was drawn for
    int soundLate(int i, int slot) {
        if (i < 0) return target + (slot < 0 ? masterLat : masterLatOf((size_t)slot));
        BusNode& n = nodes[(size_t)i]; const bool low = isLow(i); const int in = low ? 0 : n.arrive + n.head;
        if (slot >= 0) return in + latUpTo(n, (size_t)slot);
        return in + n.ownLat + std::max(0, (low ? n.playedDelay : n.delay) - std::max(0, n.nudge));
    }
    static int ownLatOf(BusNode& n) { return latUpTo(n, (size_t)-1); }
    static bool looksAhead(BusNode& n) {
        if (n.chain) for (size_t k = 0; k < n.chain->size(); k++) if (n.chain->slot(k).on && n.chain->slot(k).dev->proc().lookAhead() > 0) return true;
        return false;
    }
    // ---- delay compensation for the whole graph (the old app's mxSolve). The longest path to the master sets the target; every
    // path waits for what it is missing, so all of them arrive on the same frame:
    //   - a source track waits after its devices (n.delay), as far as everything it feeds allows;
    //   - a connection (output or send) that needs more waits by itself (BusConn::late): the dry track beside a return with a compressor;
    //   - a key that would arrive late makes the listening track wait before its devices (n.head); one that arrives early waits (KeyLine).
    // The master's own devices delay the whole song alike: no track waits for them, but the song leaves that much later (masterLat). With no look-ahead device in the graph only the
    // instruments' (and grid devices') latency is aligned, source by source, exactly as before (planned = false).
    // Returns how many nodes got another delay. The loading or command thread, no audio thread on the graph.
    bool planned = false; int target = 0, masterLat = 0;
    int masterLatOf(size_t slots = (size_t)-1) const { int l = 0; if (masterChain) for (size_t k = 0; k < masterChain->size() && k < slots; k++) if (masterChain->slot(k).on) l += masterChain->slot(k).dev->proc().lookAhead(); return l; }
    int planDelays() {
        const int N = (int)nodes.size(), top = (int)(sr * MOST_LATE);
        std::vector<int> L(N), I(N, 0), A(N, 0), D(N, 0), H(N, 0);
        planned = false; target = 0; masterLat = masterLatOf();
        for (int i = 0; i < N; i++) {
            BusNode& n = nodes[i]; L[i] = ownLatOf(n); planned |= looksAhead(n);
            n.instLat = n.inst ? n.inst->latency() : 0; n.made.lat.resize(n.chain ? n.chain->size() : 0);   // task W2-C: for a stand-in in the next graph
            for (size_t k = 0; k < n.made.lat.size(); k++) { const Processor& pr = n.chain->slot(k).dev->proc(); n.made.lat[k] = {pr.maxAddedLatency(), pr.lookAhead()}; }
        }
        std::vector<std::vector<int>> eIn(N), eKey(N); std::vector<int> eOut(masterIn.size(), 0);
        for (int i = 0; i < N; i++) { eIn[i].assign(nodes[i].in.size(), 0); eKey[i].assign(nodes[i].keys.size(), 0); }
        // a second output leaves its track at the device that makes it, before the track's own delay: -1 for every other connection
        auto tap = [&](const BusConn& c) { return c.aux >= 0 ? latUpTo(nodes[c.from], nodes[c.from].aux[c.aux].slot + 1) : -1; };
        auto keyOn = [&](const BusNode& n, const DevAt& at) { return at.on(n.chain.get()); };
        std::vector<int> eMaster(masterEars.keys.size(), 0);
        auto masterNeeds = [&](const DevAt& at) { return target + masterLatOf(at.slot) + at.before(masterChain.get()); };   // when the Master's device hears that frame of the song
        for (auto& k : masterEars.keys) planned |= k.first.on(masterChain.get()) && masterNeeds(k.first) > 0;
        if (!planned) {
            for (int i = 0; i < N; i++) if (nodes[i].isSource()) target = std::max(target, L[i]);
            for (int i = 0; i < N; i++) if (nodes[i].isSource()) D[i] = target - L[i];
        } else {
            for (int i : topo) {   // forward: the earliest frame each node's sound can be ready
                BusNode& n = nodes[i]; int in = 0;
                for (auto& c : n.in) { if (n.isSource() && c.aux < 0) continue; const int t = tap(c); in = std::max(in, t >= 0 ? A[c.from] - L[c.from] + t : A[c.from]); }
                for (auto& k : n.keys) if (keyOn(n, k.first)) in = std::max(in, A[k.second] - latUpTo(n, k.first));
                A[i] = in + L[i];
            }
            for (auto& c : masterIn) { const BusNode& n = nodes[c.from]; if (n.isSource() || !n.in.empty()) target = std::max(target, A[c.from]); }   // an empty group or track holds nobody back
            std::vector<int> ro(N, INT_MAX);   // the earliest any taker needs the node's output
            for (auto& c : masterIn) if (c.aux < 0) ro[c.from] = std::min(ro[c.from], target);
            for (auto& k : masterEars.keys) if (k.first.on(masterChain.get())) ro[k.second] = std::min(ro[k.second], masterNeeds(k.first));
            for (size_t q = topo.size(); q-- > 0;) {   // backward: as late as allowed, so the sources wait and the buses do not
                const int i = topo[q]; BusNode& n = nodes[i];
                const int r = ro[i] == INT_MAX ? target : ro[i];
                if (n.isSource()) { I[i] = A[i] - L[i]; H[i] = I[i]; D[i] = std::max(0, r - A[i]); }
                else I[i] = std::max(0, r - L[i]);
                for (auto& c : n.in) if (c.aux < 0 && !n.isSource()) ro[c.from] = std::min(ro[c.from], I[i]);
                for (auto& k : n.keys) if (keyOn(n, k.first)) ro[k.second] = std::min(ro[k.second], I[i] + latUpTo(n, k.first));
            }
            auto wait = [&](const BusConn& c, int need) { const int t = tap(c), at = t >= 0 ? I[c.from] + t : I[c.from] + L[c.from] + D[c.from]; return std::min(top, std::max(0, need - at)); };
            for (size_t q = 0; q < masterIn.size(); q++) eOut[q] = wait(masterIn[q], target);
            for (size_t q = 0; q < masterEars.keys.size(); q++) if (auto& k = masterEars.keys[q]; k.first.on(masterChain.get())) { BusConn c; c.from = k.second; eMaster[q] = wait(c, masterNeeds(k.first)); }
            for (int i = 0; i < N; i++) {
                BusNode& n = nodes[i];
                for (size_t q = 0; q < n.in.size(); q++) if (!n.isSource() || n.in[q].aux >= 0) eIn[i][q] = wait(n.in[q], I[i]);
                for (size_t q = 0; q < n.keys.size(); q++) if (keyOn(n, n.keys[q].first)) { BusConn c; c.from = n.keys[q].second; eKey[i][q] = wait(c, I[i] + latUpTo(n, n.keys[q].first)); }
            }
        }
        int changed = 0; std::vector<uint8_t> moved(N, 0);
        masterEars.keyLines.resize(masterEars.keys.size());
        for (size_t q = 0; q < eMaster.size(); q++) if (masterEars.keyLines[q].late != eMaster[q]) { masterEars.keyLines[q].late = eMaster[q]; moved[masterEars.keys[q].second] = 1; }
        for (size_t q = 0; q < masterIn.size(); q++) if (masterIn[q].late != eOut[q]) { masterIn[q].late = eOut[q]; moved[masterIn[q].from] = 1; }
        for (int i = 0; i < N; i++) {
            BusNode& n = nodes[i]; const bool source = n.isSource(); n.planSource = source;
            if (n.userDelay < 0) n.userDelay = n.delay;
            const int d = std::max(0, n.userDelay + std::min(top, D[i]) + std::max(0, n.nudge)), h = std::min(top, H[i]);
            if (d != n.delay || h != n.head) moved[i] = 1;
            n.delay = d; n.head = h; n.arrive = source ? 0 : (planned ? I[i] : target) + std::max(0, nudgeLead); n.ownLat = L[i]; n.joined[0].late = n.head + latUpTo(n, n.joinAt); n.joined[1].late = n.head + L[i] + n.delay; if (n.stand) n.stand->late = latUpTo(n, n.stand->at);
            n.playedDelay = source ? std::min(n.delay, std::max(0, n.nudge - std::max(0, nudgeLead))) : n.delay;   // task NB H29
            for (size_t q = 0; q < n.in.size(); q++) if (n.in[q].late != eIn[i][q]) { n.in[q].late = eIn[i][q]; moved[i] = 1; }
            n.keyLines.resize(n.keys.size());
            for (size_t q = 0; q < n.keys.size(); q++) if (n.keyLines[q].late != eKey[i][q]) { n.keyLines[q].late = eKey[i][q]; moved[i] = 1; }
        }
        for (int i = 0; i < N; i++) if (!nodes[i].keyLines.empty() && nodes[i].planSource) for (int w = nodes[i].delay + wayLate(i) + L[i]; auto& k : nodes[i].keyLines) k.room = std::min(2 * top, k.late + w);   // keyLow() at most
        for (uint8_t m : moved) changed += m;
        return changed;
    }
    // every delay line of the graph: f(line, the longest delay it may get, the delay planned for it); the key lines' blocks
    template <class F> void eachLine(F&& f) {
        auto ears = [&](Ears& e) { for (auto& k : e.keyLines) { f(k.dl, std::max(k.late, k.room), k.late); if (k.dl.cap() && k.L.size() != (size_t)quantum) { k.L.assign(quantum, 0.f); k.R.assign(quantum, 0.f); } } };
        for (auto& c : masterIn) f(c.dl, c.late, c.late);
        ears(masterEars);
        for (auto& n : nodes) {
            f(n.dl, n.delay, n.delay); f(n.headDl, n.head, n.head); f(n.clipDl, n.instLat, n.instLat);
            for (auto& j : n.joined) if (j.used || j.dl.cap()) f(j.dl, j.late, j.late);
            for (auto& c : n.in) f(c.dl, c.late, c.late);
            ears(n);
        }
    }
    void startLines() { eachLine([](DelayRing& r, int most, int d) { r.make(most); r.start(d); }); }
    // ---- reduced latency: a track that is played or sung on is heard at once, nothing on its way waits (delay compensation makes
    // the others wait for the latest one). Its own clips stay in time with the other tracks: they, its note effects and what its
    // devices know of the song run lowShift frames behind the graph's place, which is what the track no longer waits. So nothing
    // in the song moves; only a key or the input comes sooner. It goes on when the input is listened to, with a track that is
    // armed, with the first key on one that may be played, or at Play for each of them, and stays on until the next Play or jump
    // (switching in mid-song starts the track's sounding notes again). ----
    std::unique_ptr<std::atomic<uint8_t>[]> lowSay;   // each node's state (only the playing project's graph has it)
    int waitOf(int late, int from) const { return isLow(from) ? 0 : late; }
    bool isLow(int ni) const { return lowSay && lowSay[(size_t)ni].load(std::memory_order_relaxed); }
    // what the track does not wait while it is on: before its devices, after them and on its way to its output
    int lowSkip(int ni) const {
        const BusNode& n = nodes[(size_t)ni];
        return std::max(0, n.delay - n.playedDelay) + n.head + wayLate(ni) + slowSkip(ni);
    }
    int wayLate(int ni) const {   // what its sound waits on its way to its output
        int late = 0; bool any = false;
        auto way = [&](const std::vector<BusConn>& in) { for (auto& c : in) if (c.from == ni && !c.send && c.aux < 0) { late = any ? std::min(late, c.late) : c.late; any = true; } };
        way(masterIn); for (auto& o : nodes) way(o.in);
        return late;
    }
    // Seeing the band coming: a Ducker, Compressor or the like looks ahead by letting the sound wait. When it listens to a track of
    // the song, the waiting is not needed on a track that is played: the song itself leaves that much later than the keys, so what
    // the others are about to play is known. The frames slot k of node ni need not wait (0: its key is played live too).
    int sees(int ni, size_t k) const {
        BusNode& n = const_cast<BusNode&>(nodes[(size_t)ni]);
        if (!n.isSource() || !n.chain->slot(k).on) return 0;
        const int a = n.chain->slot(k).dev->proc().ahead(); if (a <= 0) return 0;
        for (auto& e : n.keys) if (e.first == DevAt(k)) return anyLow(e.second) ? 0 : a;
        return 0;
    }
    bool anyLow(int ni) const {   // the node, or one that is heard through it, is played live
        if (isLow(ni)) return true;
        for (auto& c : nodes[(size_t)ni].in) if (anyLow(c.from)) return true;
        return false;
    }
    // how much later a key of slot k comes than it does when the track waits for the others: as far before what is heard as planned
    int keyLow(int ni, size_t k) const { return isLow(ni) ? std::max(0, nodes[(size_t)ni].delay - nodes[(size_t)ni].playedDelay) + wayLate(ni) + slowSkip(ni) - slowSkip(ni, k + 1) : 0; }
    // "Skip slow effects while you play": along the track's own effects, one that would take their delay over the limit is left
    // out while the track is played. The instrument counts for nothing (it cannot be left out). Returns the frames left out before
    // the slot `upTo`. The track's clips and note effects then run that much further behind (lowShift), so the song stays in time.
    int slowSkip(int ni, size_t upTo = (size_t)-1) const {
        const int lim = lowSlow ? lowSlow->load(std::memory_order_relaxed) : 0;
        BusNode& n = const_cast<BusNode&>(nodes[(size_t)ni]);
        if (!n.chain) return 0;
        const int most = lim > 0 ? (int)(lim * sr / 10000.0) : INT_MAX; int kept = 0, out = 0;
        for (size_t k = 0; k < n.chain->size() && k < upTo; k++) { const int a = slotLat(n, k); if (a <= 0) continue; const int s = sees(ni, k), l = a - s; if (kept + l > most) out += a; else { kept += l; out += s; } }
        return out;
    }
    // the slots say whether they are left out, before the node's quantum, on the thread that renders it
    void markSlow(int ni) {
        BusNode& n = nodes[(size_t)ni]; if (!n.chain) return;
        const int lim = lowSlow && isLow(ni) ? lowSlow->load(std::memory_order_relaxed) : 0, most = (int)(lim * sr / 10000.0); int kept = 0;
        for (size_t k = 0; k < n.chain->size(); k++) {
            const int s = isLow(ni) ? sees(ni, k) : 0, l = lim > 0 ? slotLat(n, k) - s : 0; const bool out = l > 0 && kept + l > most;
            n.chain->slot(k).dev->proc().sees = s > 0;
            if (!out) kept += l;
            n.chain->slot(k).skip = out;
        }
    }
    long lowShiftOf(int ni) const { const int Q = quantum; return (long)((lowSkip(ni) + Q / 2) / Q) * Q; }   // whole quanta: at most half of one (1.3 ms) off
    // now: as soon as it can be; else at Play or a jump
    bool lowWanted(int ni, bool now) const {
        if (!lowSay || !played || ni >= playedN || (lowWay && !lowWay->load(std::memory_order_relaxed))) return false;
        const BusNode& n = nodes[(size_t)ni]; if (n.frzM != BusNode::FRZ_OFF || !n.isSource()) return false;
        return n.monOn || (n.inst && played[ni].load(std::memory_order_relaxed) >= (now ? 2 : 1));
    }
    // the place of the track's own song while the graph renders `pos` (before lowTo: the end of the pass before it, or a rest)
    static long lowPlace(const BusNode& n, long pos, bool* rest = nullptr) {
        const long p = pos - n.lowShift; if (rest) *rest = false;
        if (n.lowTo == BusNode::NO_JUMP || p >= n.lowTo) return p;
        if (n.lowFrom < 0) { if (rest) *rest = true; return p; }
        return n.lowTail ? n.lowFrom - (n.lowTo - p) : pos;   // a loop shorter than the wait: its clips play with the graph, as early as the keys
    }
    long placeOf(int ni, long pos) const { if (nodes[(size_t)ni].partOn) return nodes[(size_t)ni].partPos; return isLow(ni) ? lowPlace(nodes[(size_t)ni], pos) : pos; }
    long heldPlaceOf(int ni, long pos) {
        BusNode& n = nodes[ni];
        if (n.partOn) return n.partPos;
        if (n.heldPlace == LONG_MIN) n.heldPlace = lowSay ? lowStep(ni, pos) : pos;
        return n.heldPlace;
    }
    // in mid-song: from this quantum on. What its clips hold here starts again, so nothing that sounds goes missing
    void lowEngage(int ni, long pos) {
        const int skip = lowSkip(ni); if (!skip && !isLow(ni)) return;
        BusNode& n = nodes[(size_t)ni]; n.lowShift = lowShiftOf(ni); lowSay[(size_t)ni].store(1, std::memory_order_relaxed);
        if (n.lowTo != BusNode::NO_JUMP && n.lowFrom < 0 && pos - n.lowShift < n.lowTo) n.lowTo = BusNode::NO_JUMP;
        const long p = std::max(0L, lowPlace(n, pos)); placeNode(n, (size_t)p); holdOn(n, p);
        if (n.inst) n.restoreLive(0, quantum, sr);
        n.lowNext = lowPlace(n, pos); n.lowRest = false;
    }
    void holdOn(BusNode& n, long P) {   // after placeNode: the clips' notes that sound at P (an instrument that chases has them already)
        if (!n.inst || n.instByp || n.inst->chases()) return;
        if (n.heldEnabled()) { n.chaseClips(nullptr, P, 0); return; }
        for (size_t i = 0; i < n.notePos; i++) { const NoteEv& e = n.notes[i];
            if (e.on == 1 && e.len > 0 && n.plays(e) && e.frame + e.len > P) {
                n.nOnE(0, e, e.frame + e.len - P, quantum, sr, true, e.heard);
            } }
    }
    // before the node's quantum at pos: whether it is on, and the place of its own song. The thread that renders the node
    long lowStep(int ni, long pos) {
        BusNode& n = nodes[(size_t)ni]; n.lowRest = false;
        if (!isLow(ni)) { if (!lowWanted(ni, true)) return pos; lowEngage(ni, pos); if (!isLow(ni)) return pos; }
        else if (n.lowShift != lowShiftOf(ni)) lowEngage(ni, pos);   // a device on the way changed its latency
        const long p = lowPlace(n, pos, &n.lowRest), back = n.lowNext - p;
        if (n.lowRest) { n.lowNext = -1; return p; }
        if (back && !(back > 0 && back < quantum)) {
            placeNode(n, (size_t)std::max(0L, p));   // the loop's start, or the end of the rest
            if (n.inst) n.restoreLive(0, quantum, sr);
        }
        n.lowNext = p + quantum;
        return p;
    }
    // ---- end reduced latency ----
    // ---- Live with parts (part_clock.h). partNode comes before a node's quantum, on the thread that renders it: the place of the
    // track's own song in it, and at a seam the notes: those before the seam at their frames, then the ones still sounding end,
    // exactly there. Keys held by hand, tails, delays and every device go on. Nothing is allocated. ----
    // the track's recordings at frame f of its song; over: only the ones that go on over the edge behind that frame
    static void clipsAt(const BusNode& n, const std::vector<AClip>& clips, long f, float& l, float& r, int join, bool over) {
        l = r = 0; if (f < 0 || (n.hasSrc && join)) return;
        if (n.hasSrc) { const size_t k = (size_t)f; if (k < n.srcL.size()) { l = n.srcL[k]; r = n.srcMono ? l : k < n.srcR.size() ? n.srcR[k] : 0.f; } return; }
        for (const AClip& c : clips) { if (c.join != join || c.at > f || c.at + c.len <= f + (over ? 1 : 0)) continue;
            const long k = c.off + (f - c.at); if (k < 0 || k >= (long)c.L->size()) continue; const float g = c.level(f - c.at); l += (*c.L)[(size_t)k] * g; r += (*c.R)[(size_t)k] * g; }
    }
    // the step to take away where the recordings are cut at `end` and go on at `to`: none where the two meet by themselves (a
    // recorded loop, also from the song's first frame on, where nothing lies before `to`)
    static bool edgeStep(const BusNode& n, bool lost, long end, long to, int join, float& dl, float& dr) { return edgeStep(n, n.aclips, lost, end, n, to, join, dl, dr); }
    // o with `was`: what played before (the same track, or its older self with the clips it had)
    static bool edgeStep(const BusNode& o, const std::vector<AClip>& was, bool lost, long end, const BusNode& n, long to, int join, float& dl, float& dr) {
        float a[2] = {}, b[2] = {}; if (!lost) clipsAt(o, was, end - 1, a[0], a[1], join, true); clipsAt(n, n.aclips, to - 1, b[0], b[1], join, true);
        dl = a[0] - b[0]; dr = a[1] - b[1]; if (dl == 0 && dr == 0) return false; if (lost) return true;
        return !clipsGoOn(o, was, end, n, to, join);
    }
    static bool clipsGoOn(const BusNode& o, const std::vector<AClip>& was, long end, const BusNode& n, long to, int join) {   // the two meet by themselves
        float a[2][SEAM_N], b[2][SEAM_N];
        for (int i = 0; i < SEAM_N; i++) { clipsAt(o, was, end - SEAM_N + i, a[0][i], a[1][i], join, false); clipsAt(n, n.aclips, to + i, b[0][i], b[1][i], join, false); }
        return seamMeets(a[0], b[0]) && seamMeets(a[1], b[1]);
    }
    // clips that were moved, cut or taken away at frame P of the song, under the playhead: no step there. lost: nothing played before
    static void clipsMeet(const BusNode& o, const std::vector<AClip>& was, bool lost, BusNode& n, long P, double sr) {
        if (n.cutN >= 0) return;   // a part's seam in the same quantum looks after it
        float d[2], b[2];
        if (clipsStep(o, was, lost, n, P, 0, d, b)) {
            if (n.inst) { n.dcL = d[0]; n.dcR = d[1]; n.dcK = BusNode::CUT_SOFT; n.dcAt = 0; }   // they join behind the instrument (clipsJoin)
            else n.srcSeam.begin(d, b, sr);
        }
        for (int j = 0; j < 2; j++) if (clipsStep(o, was, lost, n, P, j + 1, d, b)) { BusNode::Joined& q = n.joined[j]; q.dcL = d[0]; q.dcR = d[1]; q.dcK = BusNode::CUT_SOFT; }
    }
    // how far the old clips lie above the new ones in the frame before P, and how much more they rise there. Both are known, so an edit
    // that leaves them as they are is told from one that changes them exactly
    static bool clipsStep(const BusNode& o, const std::vector<AClip>& was, bool lost, const BusNode& n, long P, int join, float* d, float* b) {
        float x[2][2] = {}, y[2][2]; bool same = true, silent = true;
        for (int i = 0; i < 2; i++) { if (!lost) clipsAt(o, was, P - 2 + i, x[i][0], x[i][1], join, true); clipsAt(n, n.aclips, P - 2 + i, y[i][0], y[i][1], join, true); }
        for (int i = 0; i < 2; i++) for (int c = 0; c < 2; c++) { same &= x[i][c] == y[i][c]; silent &= y[i][c] == 0; }
        if (same || (silent && !lost && clipsGoOn(o, was, P, n, P, join))) return false;
        if (!lost) for (int i = 0; i < 2; i++) clipsAt(o, was, P - 2 + i, x[i][0], x[i][1], join, false);   // what was heard last, also of a clip that ends right here
        for (int c = 0; c < 2; c++) { d[c] = x[1][c] - y[1][c]; b[c] = d[c] - (x[0][c] - y[0][c]); }
        return true;
    }
    // old: the place the track came to (PART_LOST: nowhere), n: the seam's frame in this quantum, to: its place from there on.
    // chase: notes that began before `to` and still sound there start now
    // round: the one that begins there (NoteEv::plays)
    void partSeam(BusNode& nd, long old, int n, long to, bool chase, uint32_t round) {
        const bool lost = old == BusNode::PART_LOST, asleep = nd.frzM == BusNode::FRZ_ON; const long end = lost ? 0 : old + n; const int Q = quantum;   // asleep: only the clips behind the recording play (frzRead makes its own seam)
        nd.dcAt = n; nd.dcK = edgeStep(nd, lost, end, to, 0, nd.dcL, nd.dcR) && !asleep ? BusNode::CUT_SOFT : 0;
        for (int j = asleep ? 1 : 0; j < 2; j++) if (BusNode::Joined& o = nd.joined[j]; o.used) o.dcK = edgeStep(nd, lost, end, to, j + 1, o.dcL, o.dcR) ? BusNode::CUT_SOFT : 0;
        nd.cutN = n; nd.cutOld = lost ? LONG_MIN / 4 : old; nd.cutRound = nd.round;
        if (!nd.inst || asleep) { nd.round = round; return; }
        if (nd.instByp) { nd.round = round; nd.notePos = firstAt(nd.notes, to); for (auto& x : nd.nx) x.pos = firstAt(x.notes, to); return; }
        const bool rolls = nd.inst->chases(); const uint32_t before = nd.round;
        if (nd.heldEnabled()) {
            if (nd.noteBus) {
                // advanceHeld has queued exactly the prefix that belongs to the old side of the cut.
                if (!lost && n > nd.noteFxStart) {
                    tempoHere((size_t)std::max(0L, old + nd.noteFxStart));
                    nd.noteFxRun(ctx, sr, Q, (size_t)old, true, n);
                    tempoHere((size_t)std::max(0L, to));
                }
                nd.inst->allNotesOff(n);
                nd.chordClear();
                nd.noteFxStart = n;
            } else {
                for (int p = 0; p < 128; ++p) if (nd.clipOwners[p] && !nd.liveSounds(p)) nd.nOff(n, p, Q);
            }
            nd.clearClips();
            nd.round = round;
            nd.notePos = firstAt(nd.notes, to);
            if (nd.noteBus) {
                // The reset ended the old voices. Update their owners before queuing the new attacks.
                if (nd.kmag.pull.held == magnet::Held::Restrike && !nd.magnetBypass && nd.heldKeys()) {
                    const long frame = std::max(0L, to);
                    double beat, bpm;
                    tempoAt(frame, beat, bpm);
                    const auto source = magnetSource(nd, beat, frame, !nd.lowRest, n, nullptr, false, round);
                    if (nd.heldHarmony.changed(source)) nd.moveLiveHeld(source, n, Q, sr, true);
                }
                nd.restoreLive(n, Q, sr);
            }
            if (chase || rolls) nd.chaseClips(nullptr, to, n);
        } else if (nd.noteBus) {   // note effects: what they hold ends, and they stand as if the new place had been played up to here
            nd.inst->allNotesOff(0); nd.clearClips(); nd.chordClear(); nd.round = round; nd.notePos = firstAt(nd.notes, to);
            nd.noteFxWarm(ctx, sr, to, [&](size_t f) { tempoHere(f); }, Q, true);
            nd.restoreLive(n, Q, sr);
        } else {
            if (!lost) {
                nd.playNotes(nullptr, old, n);
                for (size_t i = 0; i < nd.notePos; i++) { const NoteEv& e = nd.notes[i]; if (e.on == 1 && e.len > 0 && nd.plays(e) && e.frame + e.len >= end && (e.owned == nd.clipEpoch || !nd.liveHeld[e.pitch & 127])) nd.nOffE(n, e, Q); }
            }
            nd.clearClips();
            nd.round = round; nd.notePos = firstAt(nd.notes, to);
            nd.primeClipPhrase(nd.notes, nd.notePos, nd.clipPhrase, nd.clipEpoch);
            if (chase || rolls) for (size_t i = 0; i < nd.notePos; i++) { const NoteEv& e = nd.notes[i];
                if (e.on == 1 && e.len > 0 && nd.plays(e) && e.frame + e.len > to && !nd.liveHeld[e.pitch & 127]) nd.chaseNote(nullptr, e, to, n); }
        }
        nd.clipControls.set(*nd.inst, to, false);
        for (auto& x : nd.nx) {
            if (!lost) {
                const uint32_t after = std::exchange(nd.round, before);
                nd.advanceLane(x, old, 0, n);
                nd.round = after;
                if (nd.heldEnabled()) x.inst->allNotesOff(n);
                else for (size_t i = 0; i < x.pos; i++) { const NoteEv& e = x.notes[i]; if (e.on == 1 && e.len > 0 && e.plays(before) && e.frame + e.len >= end) nd.nxOff(x, n, e); }
            }
            x.clearNotes();
            x.pos = firstAt(x.notes, to); x.gk = x.sk = 0;
            nd.primeClipPhrase(x.notes, x.pos, x.phrase, x.epoch);
            if (chase || rolls) nd.chaseClips(&x, to, n);
            x.controls.set(*x.inst, to, true);
        }
    }
    // s: this quantum's clock; h: what the track is held to (null: nothing)
    void partNode(int ni, const PartNow& s, const PartCfg::Hold* h) {
        constexpr long PLACED = BusNode::PART_PLACED, LOST = BusNode::PART_LOST;
        BusNode& nd = nodes[(size_t)ni]; const int Q = quantum; long N = nd.partNext; nd.cutN = -1; nd.partOn = true; bool cutsRound = false;   // cutsRound: the seam is the end of a held track's own round
        auto seam = [&](long old, int n, long to, bool chase) {
            const auto round = nd.heldPart() ? nd.hRound - 1 + (uint32_t)((s.tick - nd.hBase + (cutsRound ? Q : 0)) / (nd.hB - nd.hA)) : s.pass - 1;
            nd.partSeams[nd.partSeamCount++] = {old, to, n, chase, round};
        };
        if (s.rest) {   // a part's rule said stop: everything rests where the part ended, what rings goes on ringing
            if (s.cut >= 0) seam(N == PLACED ? (long)s.old : N, s.cut, (long)s.b, false);
            nd.partPos = (long)s.pos; nd.partNext = LOST; nd.lowRest = true; nd.hA = nd.hB = 0; nd.lowTo = BusNode::NO_JUMP; return;
        }
        // reduced latency (above): from here on when it is wanted (partLow: a key was pressed). The track then runs `shift` behind
        if (!s.loop && lowSay && !isLow(ni) && lowWanted(ni, !nd.partLow) && lowSkip(ni) > 0) lowSay[(size_t)ni].store(1, std::memory_order_relaxed);
        nd.partLow = false;
        const bool low = isLow(ni); if (low && !s.loop) nd.lowShift = lowShiftOf(ni);   // the ordinary loop: lowStep does both, in the quanta between the seams
        const long shift = low ? nd.lowShift : 0;
        if (s.cut >= 0) { nd.lowTo = (long)s.pos + s.cut; nd.lowFrom = N == LOST ? -1 : (long)s.old + s.cut; nd.lowTail = s.seamLen > shift && nd.lowFrom >= shift; }
        // the place of the track's own song, and the seam it meets in this quantum
        long p = (long)s.pos, old = (long)s.old, to = p + s.cut; int cut = s.cut; bool rest = false, chase = s.chase;
        if (low) {
            const long q = p - shift;
            if (nd.lowTo == BusNode::NO_JUMP || q >= nd.lowTo) { p = q; cut = -1; }
            else if (nd.lowFrom < 0 || nd.lowTail) {
                const bool meets = q + Q > nd.lowTo; to = nd.lowTo; cut = meets ? (int)(to - q) : -1;
                if (nd.lowFrom < 0) { p = q; old = LOST; rest = !meets; }
                else { old = nd.lowFrom - (nd.lowTo - q); p = meets ? q : old; }
            }   // else a part shorter than the wait: the clips play with the graph, as early as the keys
        }
        const bool was = nd.heldPart();
        if (s.on && h && h->b > h->a) {
            if (!was || nd.hA != (long)h->a || nd.hB != (long)h->b) {   // held from here on: it goes on where it is, or where it would be had the part before gone on
                const long a = (long)h->a, z = (long)h->b, len = z - a, here = N > LOST ? N : cut >= 0 ? old : p; long at = here;
                if (at < a || at > z) at = a + (long)(s.pa == h->a && s.pb == h->b ? partRound(s.tick - s.poff, len) : partRound((s.cut >= 0 ? s.old : s.pos) - s.a, len));
                nd.hA = a; nd.hB = z; nd.hBase = s.tick - (at - a); nd.hShift = shift; if (N == PLACED) N = here;
                partOfHold(s, h->a, h->b, nd.hBase, nd.hNo, nd.hRound);
            }
        } else if (was) { nd.hA = nd.hB = 0; chase = true; }
        if (nd.heldPart()) {
            if (nd.hShift != shift) { nd.hBase += shift - nd.hShift; nd.hShift = shift; }
            p = nd.hA + (long)partRound(s.tick - nd.hBase, nd.hB - nd.hA); cut = -1; rest = false; chase = false;
            nd.partPass = (uint32_t)nd.hBase + 1000003u * (uint32_t)((s.tick - nd.hBase + Q) / (nd.hB - nd.hA));
            if (p + Q > nd.hB) { cutsRound = true; cut = (int)(nd.hB - p); old = p; to = nd.hA; p = nd.hA - cut; }
        }
        if (!rest) {
            const long from = cut >= 0 ? old : p;   // where this quantum starts; the track may have come to another place (it was let go, its wait changed, a jump)
            if (N != PLACED && N != from && cut != 0) {
                const bool round = nd.heldPart() && N == nd.hB && from == nd.hA, late = !round && !nd.lowRest;
                if (cut < 0) { cut = 0; old = N; to = p; chase = late; } else if (old != LOST) seam(N, 0, from, late);
            } else if (cut == 0 && N != PLACED) old = N;
            if (cut >= 0) seam(old, cut, to, chase);
        }
        nd.lowRest = rest; nd.partPos = p; nd.partNext = s.leave || s.loop ? PLACED : rest ? LOST : p + Q; nd.lowNext = p + Q;   // lowNext: Live goes off, lowStep goes on from here
    }
    // every node of one path. In the ordinary loop only the ones that meet a seam: all of them where the song goes round, and a
    // track with reduced latency where its own song does, a little later
    void partNodes(const PartNow& s, const PartCfg& c, const uint8_t* live, uint8_t which) {
        for (size_t i = 0; i < nodes.size(); i++) {
            if (live && (live[i] ? 1 : 0) != which) continue;
            if (!s.over && (!s.loop || s.cut >= 0 || lowMeets((int)i, (long)s.pos))) partNode((int)i, s, c.holds ? c.held((int)i) : nullptr);
        }
        for (size_t i = 0; i < nodes.size(); i++) {
            if (live && (live[i] ? 1 : 0) != which) continue;
            auto& nd = nodes[i];
            nd.nextPartSeam = 0;
            if (nd.heldEnabled() && nd.inst && !nd.instByp && nd.frzM != BusNode::FRZ_ON && nd.partSeamCount) {
                // The input walker will apply each seam after the earlier keys and clips have been processed.
                auto& cut = nd.partSeams[nd.partSeamCount - 1];
                if (s.over || s.leave) cut.round = 0;
                if (nd.frzM && !s.loop) { frzThaw((int)i, true, true); frzSet(nd, BusNode::FRZ_OFF); }
                nd.cutN = cut.sample;
                nd.cutOld = cut.old == BusNode::PART_LOST ? LONG_MIN / 4 : cut.old;
                nd.cutRound = nd.partSeamCount > 1 ? nd.partSeams[0].round : nd.round;
                continue;
            }
            for (unsigned j = 0; j < nd.partSeamCount; ++j) {
                const auto& seam = nd.partSeams[j];
                if (nd.frzM && !s.loop) { frzThaw((int)i, true, true); frzSet(nd, BusNode::FRZ_OFF); }
                partSeam(nd, seam.old, seam.sample, seam.to, seam.chase, seam.round);
            }
            nd.partSeamCount = 0;
            if (s.over || s.leave) roundTo(nodes[i], 0, (long)s.pos);
        }
    }
    // another round without a seam (the loop or Live is off): a note that sounds and is not in that round ends, its own end would not come
    void roundTo(BusNode& n, uint32_t round, long pos) {
        if (n.round == round) return;
        auto ends = [&](const NoteEv& e) { return e.on == 1 && e.len > 0 && e.plays(n.round) && !e.plays(round) && e.frame + e.len > pos - n.lowShift; };
        if (n.inst && !n.instByp) {
            for (size_t i = 0; i < n.notePos; i++) {
                const NoteEv& e = n.notes[i];
                if (ends(e) && (e.owned == n.clipEpoch || !n.liveHeld[e.pitch & 127])) n.nOffE(0, e, quantum);
            }
            for (auto& x : n.nx) for (size_t i = 0; i < x.pos; i++) if (ends(x.notes[i])) n.nxOff(x, 0, x.notes[i]);
        }
        n.round = round;
    }
    bool lowMeets(int ni, long pos) const { const BusNode& n = nodes[(size_t)ni]; const long p = pos - n.lowShift; return isLow(ni) && n.lowTo != BusNode::NO_JUMP && n.lowFrom >= 0 && n.lowTail && p < n.lowTo && p + quantum > n.lowTo; }
    // ---- end Live with parts ----
    int fadeLen() const { return std::max(64, (int)(sr * 0.02)); }
    // ---- end delay compensation ----
    // task NB 0.91: delay compensation again after a device changed its latency with a knob (Black Hole's White look-ahead
    // follows Horizon, Tilt and Mass; a Limiter's Look-ahead, the Pro EQ's Linear phase). The command thread, with every audio
    // thread off the graph (quiesce). A line that must be longer grows and keeps what it held; the sound fades from the old
    // delay to the new one over 20 ms (DelayRing). Returns how many nodes changed.
    int relatency() {
        const int changed = planDelays();
        eachLine([](DelayRing& r, int most, int) { r.grow(most); });
        return changed;
    }
    // task W2-C: the sources as planned, not isSource(): an audio thread may be swapping a track's clips while a command asks
    int sourceDelay() const {
        if (planned) { int u = 0; for (auto& n : nodes) if (n.planSource) u = std::max(u, n.userDelay); return target + u + std::max(0, nudgeLead) + masterLat; }
        int d = 0; for (auto& n : nodes) if (n.planSource) d = std::max(d, n.delay - std::max(0, n.nudge) + n.ownLat); return d + std::max(0, nudgeLead) + masterLat;
    }

    // task NB, the bridge: jump to a frame while the engine plays. Notes before it are skipped, every instrument is
    // silenced; devices keep their state (their tails ring on, as after a jump in the app). No allocation: safe on the
    // device's thread.
    // task NB, live notes: the delay lines are skipped while only live notes play; what they held is old, so it goes
    void clearDelays() { eachLine([](DelayRing& r, int, int) { r.clear(); }); }
    // rolling: the song plays on from there (the notes held there go on in an instrument that chases); false: it stands
    void seek(size_t frame, bool rolling = true) { for (auto& n : nodes) jumpNode(n, frame, rolling); }
    void jumpNode(BusNode& n, size_t frame, bool rolling = true) {   // seekNode, and the note effects as they would stand there
        n.round = 0;
        if (n.frzM) frzJump(n, (long)frame);
        n.partNext = n.heldPart() ? BusNode::PART_LOST : BusNode::PART_PLACED; n.dcK = n.joined[0].dcK = n.joined[1].dcK = 0;
        if (lowSay) {
            const int ni = (int)(&n - nodes.data()); const bool on = rolling && lowWanted(ni, false) && lowSkip(ni) > 0;
            lowSay[(size_t)ni].store(on, std::memory_order_relaxed); n.lowTo = BusNode::NO_JUMP; n.lowRest = false;
            if (on) { n.lowShift = lowShiftOf(ni); n.lowTo = (long)frame; n.lowFrom = -1; n.lowNext = -1; placeNode(n, frame, false); return; }
        }
        placeNode(n, frame, rolling);
    }
    void placeNode(BusNode& n, size_t frame, bool rolling = true) {
        seekNode(n, frame);
        if (n.noteBus && !n.heldEnabled()) { n.noteFxWarm(ctx, sr, (long)frame, [&](size_t f) { tempoHere(f); }, quantum, rolling); ctx.tempoOff(); }
        else if (n.inst && !n.instByp) {
            n.primeClipPhrase(n.notes, n.notePos, n.clipPhrase, n.clipEpoch);
            if (rolling && n.inst->chases()) n.chaseClips(nullptr, (long)frame, 0);
        }
    }
    // ---- the automatic background freeze ----
    std::unique_ptr<std::atomic<uint8_t>[]> frzSay;   // each node's frzM for the command thread (only the playing project's graph has it)
    void frzSet(BusNode& n, uint8_t m) { n.frzM = m; if (frzSay) frzSay[(size_t)(&n - nodes.data())].store(m, std::memory_order_release); }
    void frzJump(BusNode& n, long frame) {   // Play, or a jump: from silence, as every track after a jump; a track on its way back is live from here
        float a, b; n.frzNext = -1; n.frzWrap = false; if (n.frzM == BusNode::FRZ_WARM) frzSet(n, BusNode::FRZ_OFF);
        n.frz->at(false, frame - 1, a, b); n.frzDL = -a; n.frzDR = -b; n.frzD = BusNode::FRZ_DECLICK;
    }
    // this quantum of the recording; where the loop goes round (partSeam: cutN) the end of the pass and the beginning of the next
    static void frzRead(BusNode& n, long pos, float* L, float* R, int Q) {
        const int c = n.cutN; if (c < 0) { frzPart(n, pos, L, R, Q); return; }
        const FrzTake& t = *n.frz; const long end = n.cutOld + c, to = pos + c; float x, y, a, b;
        if (c > 0) frzPart(n, n.cutOld, L, R, c);
        t.at(n.frzWrap, end - 1, x, y); n.frzWrap = t.wrapA == to && t.wrapB == end; t.at(n.frzWrap, to - 1, a, b);
        n.frzDL = x - a; n.frzDR = y - b; n.frzD = BusNode::FRZ_DECLICK; frzPart(n, to, L + c, R + c, Q - c);
    }
    static void frzPart(BusNode& n, long pos, float* L, float* R, int Q) {
        const FrzTake& t = *n.frz;
        if (n.frzWrap && pos >= t.wrapB) {   // the loop was switched off: on in the straight part
            float x, y, a, b; t.at(true, pos - 1, x, y); t.at(false, pos - 1, a, b);
            n.frzWrap = false; n.frzDL = x - a; n.frzDR = y - b; n.frzD = BusNode::FRZ_DECLICK;
        }
        const std::vector<float>&a = n.frzWrap ? t.wL : t.L, &b = n.frzWrap ? t.wR : t.R; const long o = n.frzWrap ? pos - t.wrapA + 1 : pos;
        const long have = std::max(0L, std::min((long)Q, (long)a.size() - o));
        if (o < 0 || have <= 0) { std::fill(L, L + Q, 0.f); std::fill(R, R + Q, 0.f); }
        else { std::copy(a.data() + o, a.data() + o + have, L); std::fill(L + have, L + Q, 0.f); std::copy(b.data() + o, b.data() + o + have, R); std::fill(R + have, R + Q, 0.f); }
        for (int i = 0; i < Q && n.frzD > 0; i++, n.frzD--) { const float k = (float)n.frzD / BusNode::FRZ_DECLICK; L[i] += n.frzDL * k; R[i] += n.frzDR * k; }
    }
    // The track goes back to its instrument and devices. now: at once (a knob, an edit, a key); else they first run unheard until
    // the notes sounding now have ended and the tails have built up. The transport stands: from the next sound on. Audio thread.
    void frzThaw(int ni, bool now, bool rolling) {
        BusNode& n = nodes[(size_t)ni];
        if (n.frzM == BusNode::FRZ_OFF) return;
        if (!rolling || n.frzNext < 0) { frzSet(n, BusNode::FRZ_OFF); return; }
        if (n.frzM == BusNode::FRZ_ON) {
            const long P = n.frzNext; long end = P;
            placeNode(n, (size_t)P);
            if (n.inst && !n.instByp) for (size_t i = 0; i < n.notePos; i++) { const NoteEv& e = n.notes[i];
                if (e.on == 1 && e.len > 0 && n.plays(e) && e.frame + e.len > P) { if (!n.inst->chases()) n.chaseNote(nullptr, e, P, 0); end = std::max(end, e.frame + e.len); } }
            n.frzLeft = std::min(end - P, (long)(17 * sr)) + (long)(3 * sr); n.frzFade = 0; frzSet(n, BusNode::FRZ_WARM);
        }
        if (now) n.frzLeft = 0;
    }
    // ---- end background freeze ----
    static void seekNode(BusNode& n, size_t frame) {
        {
            if (!n.inst) return;
            const size_t k = firstAt(n.notes, (long)frame);
            n.notePos = k; n.inst->allNotesOff(0); n.clearClips(); n.chordClear();   // task NB FX run 48
            for (auto& x : n.nx) {   // task NP 3: the expression lanes jump too; their bend and controllers as they stand at the frame
                const size_t q = firstAt(x.notes, (long)frame);
                x.pos = q; x.inst->allNotesOff(0); x.clearNotes();
                if (!n.instByp) n.primeClipPhrase(x.notes, q, x.phrase, x.epoch);
                x.gk = x.sk = 0;
                x.controls.set(*x.inst, (long)frame, true);
                if (!n.instByp && n.inst->chases()) n.chaseClips(&x, (long)frame, 0);
            }
            n.clipControls.set(*n.inst, (long)frame, false);
        }
    }

    // ---- task NB launch (alengine 0.56, FT-F8b's 'NB needs'): a track's clips swapped while the song plays (the 'clips' command),
    // on the thread that renders the node, just before its quantum at frame P (no reload, the devices and the instrument keep
    // their state). A note the old clips hold at P (on before P, off at P or later) that the new clips do not hold the same way is
    // ended at once (through the Chord), so nothing hangs; everything of the new list from P on plays as usual. The page sends a
    // launch before its quantise point, where both lists agree, so a launch switches on the frame. No allocation (swaps).
    static void sortNotes(std::vector<NoteEv>& v) {   // as prepare(): at one frame note offs, then controllers, then note ons
        // A recorded pedal tail keeps its owner but leaves the adaptive pitch group at physical key-up.
        v.erase(std::remove_if(v.begin(), v.end(), [](const NoteEv& e) { return e.on == 3; }), v.end());
        const size_t count = v.size();
        for (size_t i = 0; i < count; ++i) if (const auto& e = v[i]; e.on == 1 && e.pair && e.len > 0 && e.keyEnd < e.frame + e.len) {
            NoteEv up = e;
            up.frame = e.keyEnd;
            up.on = 3;
            v.push_back(up);
        }
        auto rk = [](const NoteEv& e) { return e.on == 1 ? 2 : e.on == 2 ? 1 : 0; };
        std::stable_sort(v.begin(), v.end(), [&](const NoteEv& a, const NoteEv& b) { return a.frame != b.frame ? a.frame < b.frame : rk(a) < rk(b); });
        long end = LONG_MIN;
        for (auto& e : v) {
            if (e.on == 1 && e.len > 0) end = std::max(end, e.frame + e.len);
            e.prefixEnd = end;
        }
        std::map<size_t, size_t> attacks;
        for (size_t i = 0; i < v.size(); ++i) if (v[i].on == 1 && v[i].pair) attacks.emplace(v[i].pair, i);
        for (auto& e : v) if ((e.on == 0 || e.on == 3) && e.pair) {
            const auto a = attacks.find(e.pair);
            e.attack = a == attacks.end() ? SIZE_MAX : a->second;
        }
    }
    // an export's range ends at P: no clip and no note sounds from there on, only what rings (its tail)
    void endSources(long P) {
        srcEnd = P;
        auto cut = [P](std::vector<NoteEv>& v) {
            v.erase(std::remove_if(v.begin(), v.end(), [P](const NoteEv& e) { return e.on != 0 && e.frame >= P; }), v.end());
            for (NoteEv& e : v) { if (e.frame > P) e.frame = P; if (e.on == 1 && e.len > 0) e.len = std::min(e.len, P - e.frame); }
            sortNotes(v);
        };
        for (auto& n : nodes) {
            cut(n.notes);
            n.clipControls.prepare(n.notes);
            for (auto& x : n.nx) { cut(x.notes); x.controls.prepare(x.notes); }
        }
    }
    static size_t firstAt(const std::vector<NoteEv>& v, long P) {
        return (size_t)(std::lower_bound(v.begin(), v.end(), P, [](const NoteEv& e, long f) { return e.frame < f; }) - v.begin());
    }
    static const NoteEv* heldAs(const std::vector<NoteEv>& v, const NoteEv& on, long P) {
        for (size_t i = firstAt(v, on.frame); i < v.size() && v[i].frame == on.frame; i++) { const NoteEv& e = v[i]; if (e.on == 1 && e.pitch == on.pitch && e.frame + e.len >= P) return &e; }
        return nullptr;
    }
    static bool holds(const std::vector<NoteEv>& v, const NoteEv& on, long P) { return heldAs(v, on, P) != nullptr; }
    bool fullClipReplay = false; // isolated export graphs can replay the complete prefix
    // held on, and its end will be played: a new Chance can say no to a note that sounds already
    static bool endsIn(const std::vector<NoteEv>& v, const NoteEv& on, long P, const BusNode& n) { const NoteEv* e = heldAs(v, on, P); return e && (n.plays(*e) || !n.plays(on)); }
    // The new list's matching attacks inherit the pitches that actually started.
    // An attack can be matched only once, including duplicate notes at one frame.
    static int carryClips(BusNode& n, const std::vector<NoteEv>& old, const std::vector<NoteEv>& next,
                          long pos, int Q, bool oldOn, bool rolling) {
        int ended = 0;
        const size_t end = firstAt(old, pos);
        // Keep the old groups available while transferring their members.
        auto oldPhrase = std::move(n.clipPhrase);
        n.clipPhrase = {};
        static_cast<magnet::History&>(n.clipPhrase) = oldPhrase;
        n.clipPhrase.harmony = oldPhrase.harmony;
        for (size_t i = 0; i < end; ++i) {
            const NoteEv& e = old[i];
            if (e.on != 1 || e.len <= 0 || e.frame + e.len < pos) continue;
            if (!e.pairedPitch()) {
                if (rolling && !endsIn(next, e, pos, n) && !n.liveHeld[e.pitch & 127]) { n.nOffE(0, e, Q); ++ended; }
                continue;
            }
            if (e.owned != n.clipEpoch) continue;
            const NoteEv* match = nullptr;
            for (size_t j = firstAt(next, e.frame); j < next.size() && next[j].frame == e.frame; ++j) {
                const NoteEv& a = next[j];
                if (a.on == 1 && a.pairedPitch() && a.pitch == e.pitch && a.finger == e.finger && a.owned != n.clipEpoch &&
                    a.frame + a.len >= pos && n.plays(a)) { match = &a; break; }
            }
            const bool stopped = oldPhrase.stopped(e);
            const int heard = stopped ? -1 : e.heard;
            if (match) {
                match->owned = n.clipEpoch;
                match->heard = heard;
                match->keyed = false;
                match->plain = e.plain;
                match->adapts = e.adapts;
                if (match->adapts && heard >= 0 && match->keyEnd > pos) n.clipPhrase.addHeld(*match);
                if (e.plain && !oldOn && n.kmag.on) {
                    if (n.clipOwners[e.heard]++ || n.liveSounds(e.heard)) n.nOff(0, e.heard, Q);
                    match->plain = false;
                }
            } else {
                const int release = n.clipRelease(e, n.clipEpoch, n.clipOwners, oldPhrase, true);
                if (release >= 0) {
                    if (e.finger) n.inst->ctl(FingerCtl::of(e.finger - 1, FingerCtl::Off), 0, release);
                    n.nOff(0, release, Q);
                }
                ++ended;
            }
        }
        return ended;
    }
    // notes/ac: the new lists (taken, the old ones handed back in them); returns how many sounding notes were ended
    static int swapClips(BusNode& n, std::vector<NoteEv>* notes, std::vector<AClip>* ac, long P, int Q, double sr, std::vector<ClipEnv>* cenv = nullptr, long long at = -1, bool rolling = true) {
        if (ac) { n.aclips.swap(*ac); n.joinsSeen(); if (rolling) clipsMeet(n, *ac, false, n, P, sr); }
        if (cenv) n.cenv.swap(*cenv);   // task NB 1.25
        int ended = 0;
        if (notes) {
            if (n.inst && !n.instByp) {
                ended = carryClips(n, n.notes, *notes, P, Q, n.kmag.on, rolling);
            }
            n.notes.swap(*notes);
            n.clipPhrase.silent = {};
            n.clipPhrase.silentCount = 0;
            n.notePos = firstAt(n.notes, P);
            // task SPB: the launch point is a little behind (the playback path renders ahead of the sound): the notes that began
            // since then start now, so the downbeat is late by that much instead of missing. Further back (a jump) nothing is chased.
            // An instrument that chases (Psy Bass's roll) starts every note that the new clips hold here.
            const bool all = rolling && n.inst && n.inst->chases();
            if (n.inst && !n.instByp && (all || (at >= 0 && at < P && P - at < (long)(0.15 * sr))))
                for (size_t i = all ? 0 : firstAt(n.notes, (long)at); i < n.notePos; i++) { const NoteEv& e = n.notes[i];
                    if (e.on != 1 || e.len <= 0 || !n.plays(e) || e.frame + e.len <= P || n.liveHeld[e.pitch & 127] || holds(*notes, e, P)) continue;
                    if (n.heldEnabled() && all) {
                        if (!n.spendHeldWork()) break;
                        n.chaseNote(nullptr, e, P, 0);
                    } else n.nOnE(0, e, e.frame + e.len - P, Q, sr);
                }
        }
        return ended;
    }
    // ---- end task NB launch ----

    // sums the connections into L/R; returns whether the result is mono (one mono connection, or none)
    // The Stage's room: what a placed track sends to the room's ring. Its 'stage' device (core/dev_stage.h, the last one of
    // its chain) works it out from where the sound stands; a track without one sends nothing.
    // How much louder this app's pan makes a sound whose left and right are the same: at pan p to the right it gives
    // (cos x, 1 + sin x) of it, x = p of a quarter turn, which is the middle's power times 1 + sin x (3 dB at the end).
    // In the room the place turns the sound and this keeps its level. (A track of one channel is taken as two alike.)
    static float splitAt(double v) { return (float)std::max(-1.0, std::min(1.0, v)); }
    static float stagePanGain(float pan) { const double p = std::min(1.0, std::fabs((double)pan)); return (float)std::sqrt(1 + fdlibm::sin(p * 1.5707963267948966)); }
    static float stageLevel(BusNode& nd) {
        if (!nd.chain) return 0.f;
        for (size_t k = nd.chain->size(); k-- > 0;) { ChainSlot& s = nd.chain->slot(k); if (s.dev && s.type == "stage") return std::max(0.f, s.dev->proc().stageSend()); }
        return 0.f;
    }
    // task NB H26: srcL/srcR[i] is node i's output for this quantum (its own oL/oR, or the playback path's queue)
    // one connection's sound for this quantum: as late as the delay compensation says, at a send's level
    void connSound(const BusConn& c, float* tmpL, float* tmpR, int Q, const float* const* srcL, const float* const* srcR, const float*& cl, const float*& cr) {
        // task NB 0.84: a device's second output (on the same path as this node: liveClosure ties them)
        const float* xl = c.aux >= 0 ? nodes[c.from].aux[c.aux].L.data() : c.pre ? nodes[c.from].preL.data() : srcL[c.from];   // task NB 1.24: pre
        const float* xr = c.aux >= 0 ? nodes[c.from].aux[c.aux].R.data() : c.pre ? nodes[c.from].preR.data() : srcR[c.from];
        if (c.dl.cap() && !liveOnly) {   // delay compensation: this connection waits
            for (int i = 0; i < Q; i++) { tmpL[i] = xl[i]; tmpR[i] = xr[i]; }
            c.dl.run(tmpL, tmpR, Q, waitOf(c.late, c.from), fadeLen());
            xl = tmpL; xr = tmpR;
        }
        if (!c.send) { cl = xl; cr = xr; return; }
        const float lv = c.stage ? stageLevel(nodes[c.from]) : c.pre && nodes[c.from].hush ? 0.f : c.level;
        if (c.levelNow < 0.f || c.levelNow == lv) { gainFixed(lv, xl, tmpL, Q); gainFixed(lv, xr, tmpR, Q); }
        else { gainGlide(c.levelNow, lv, xl, tmpL, Q); gainGlide(c.levelNow, lv, xr, tmpR, Q); }
        c.levelNow = lv;
        cl = tmpL; cr = tmpR;
    }
    bool sumInputs(const std::vector<BusConn>& in, float* L, float* R, float* tmpL, float* tmpR, int Q, bool& silentNone, const float* const* srcL, const float* const* srcR, float* const* divert = nullptr, float* const* tap = nullptr) {
        silentNone = in.empty();
        if (in.empty()) { for (int i = 0; i < Q; i++) L[i] = R[i] = 0.f; return true; }
        auto connOut = [&](const BusConn& c, const float*& cl, const float*& cr) {
            connSound(c, tmpL, tmpR, Q, srcL, srcR, cl, cr);
            for (int i = 0; i < 2; i++) { const int k = std::max(0, Q - 2 + i); c.end[0][i] = cl[k]; c.end[1][i] = cr[k]; }
            if (const int b = tap && c.aux < 0 && !c.send && !c.pre ? nodes[c.from].tap : -1; b >= 0 && b < SPKB) { addInto(cl, tap[2 * b], Q); addInto(cr, tap[2 * b + 1], Q); }
        };
        if (divert) {   // speaker setups: what goes to a bus of its own is added there (as late as it would have been here), the rest as below
            bool first = true;
            for (auto& c : in) {
                const float *cl, *cr; connOut(c, cl, cr); const int b = c.aux < 0 && !c.send && !c.pre ? nodes[c.from].spk : -1;
                if (b >= 0 && b < SPKB) { addInto(cl, divert[2 * b], Q); addInto(cr, divert[2 * b + 1], Q); }
                else if (first) { for (int i = 0; i < Q; i++) { L[i] = cl[i]; R[i] = cr[i]; } first = false; }
                else { addInto(cl, L, Q); addInto(cr, R, Q); }
            }
            if (first) for (int i = 0; i < Q; i++) L[i] = R[i] = 0.f;
            return false;
        }
        if (in.size() == 1) { const float *cl, *cr; connOut(in[0], cl, cr); for (int i = 0; i < Q; i++) { L[i] = cl[i]; R[i] = cr[i]; } return false; }
        // AudioNodeInput::SumAllConnections: the summing bus is zeroed (flagged silent), the first connection is copied
        // into it (AudioChannel::SumFrom on a silent channel), the others added with Vadd. Copying, not 0 + x, keeps a
        // -0 (task NB-N3e: on the Mac the EQ's mid/side merger gave -0 + -0 where 0 + -0 + -0 is +0)
        bool first = true;
        for (auto& c : in) {
            const float *cl, *cr; connOut(c, cl, cr);
            if (first) { for (int i = 0; i < Q; i++) { L[i] = cl[i]; R[i] = cr[i]; } first = false; }
            else { addInto(cl, L, Q); addInto(cr, R, Q); }
        }
        return false;   // every node's output (a pan) is stereo
    }

    PanLaw law;                              // how a pan turns the sound (al_mix.h): this app's own, or the one of the program the song came from
    // scratch for one quantum, sized in prepare() so the live engine never allocates on the device's thread
    std::vector<float> wL, wR, wtL, wtR, wvL, wvR, wsL, wsR;
    bool fresh = true;                       // the first quantum since prepare(): pans are set, not glided
    // task NB, live notes: while the transport stands still the engine renders the graph for live playing only: no clip
    // notes, no audio clips, no delay compensation (nothing to line up with), so a key is heard as soon as possible
    bool liveOnly = false;
    // task NB, input monitoring: this quantum's input frames (stride monStride floats a frame), null when none is open
    const float* monIn = nullptr; int monCh = 0, monStride = 8;
    const float* monGuarded = nullptr;  // device only: the direct monitor contribution, after howl protection

    // task NB, meters: the sums the page's track meters read (after the fader and the pan)
    // task NB scopes: keep the node's last BusNode::SCN frames (no allocation, the device's or the playback path's thread)
    static void scopeAdd(BusNode& nd, const float* a, const float* b, int Q) {
        const int n = std::min(Q, BusNode::SCN); const float* pa = a + (Q - n); const float* pb = b + (Q - n); uint32_t w = nd.scW;
        for (int i = 0; i < n; i++) { const uint32_t k = w++ & (BusNode::SCN - 1); nd.scL[k] = pa[i]; nd.scR[k] = pb[i]; }
        nd.scW = w;
        sptap::tap(&nd, a, b, Q);
        if (nd.watchK >= 0) {   // task MWV
            WatchRing& r = gWatch[nd.watchK]; uint64_t u = r.w.load(std::memory_order_relaxed);
            for (int i = 0; i < Q; i++) r.v[(size_t)u++ & (WatchRing::N - 1)].store(0.5f * (a[i] + b[i]), std::memory_order_relaxed);
            r.w.store(u, std::memory_order_release);
        }
    }
    void meterAdd(BusNode& nd, const float* a, const float* b, int Q) {
        if (gLoudWant.load(std::memory_order_relaxed)) nd.mtLoud.add(a, b, Q, sr);
        scopeAdd(nd, a, b, Q);   // task NB scopes
        if (nd.specR) nd.specR->mono(a, b, Q);   // task RST-A
        float pl = nd.mtPkL, pr = nd.mtPkR; double sl = 0, sr2 = 0, slr = 0;
        for (int i = 0; i < Q; i++) { const float x = a[i], y = b[i]; pl = std::max(pl, std::fabs(x)); pr = std::max(pr, std::fabs(y)); sl += (double)x * x; sr2 += (double)y * y; slr += (double)x * y; }
        nd.mtPkL = pl; nd.mtPkR = pr; nd.mtSsL += sl; nd.mtSsR += sr2; nd.mtSlr += slr; nd.mtN += (uint32_t)Q;
    }
    // task NB 1.33: a track's audio clips summed into L/R for this quantum (each one where it overlaps it); split out of
    // renderNode so an instrument in Effect mode on an audio track hears the same sound (nbTrackAudio)
    void nbClips(BusNode& nd, float* L, float* R, int Q, size_t pos, int join = 0) {
        for (int i = 0; i < Q; i++) L[i] = R[i] = 0.f;
        const long p0 = (long)pos, p1 = p0 + Q;
        for (const AClip& c : nd.aclips) {
            if (c.join != join || c.at >= p1 || c.at + c.len <= p0) continue;
            const long a = std::max(p0, c.at), b = std::min(p1, c.at + c.len);
            const std::vector<float>& cl = *c.L; const std::vector<float>& cr = *c.R;
            const bool fd = (c.fi > 0 && a < c.at + c.fi) || (c.fo > 0 && b > c.at + c.len - c.fo);
            if (c.env) {   // task NB 1.25: the clip through its envelopes, 256 frames at a time
                float tL[256], tR[256];
                for (long f0 = a; f0 < b; f0 += 256) {
                    const int m = (int)std::min(256L, b - f0);
                    for (int j = 0; j < m; j++) { const long f = f0 + j, k = c.off + (f - c.at);
                        if (k < 0 || k >= (long)cl.size()) { tL[j] = tR[j] = 0.f; continue; }
                        const float g = fd ? c.level(f - c.at) : c.gain; tL[j] = cl[k] * g; tR[j] = cr[k] * g; }
                    c.env->process(tL, tR, m, f0 - c.at, nd.pass);
                    for (int j = 0; j < m; j++) { L[f0 + j - p0] += tL[j]; R[f0 + j - p0] += tR[j]; }
                }
                continue;
            }
            for (long f = a; f < b; f++) {
                const long k = c.off + (f - c.at);
                if (k < 0 || k >= (long)cl.size()) continue;
                const float g = fd ? c.level(f - c.at) : c.gain;
                L[f - p0] += cl[k] * g; R[f - p0] += cr[k] * g;
            }
        }
        srcStop(L, R, Q, pos);
    }
    void srcStop(float* L, float* R, int Q, size_t pos) const {
        if ((long)pos + Q <= srcEnd) return;
        for (int i = 0; i < Q; i++) if (const long k = (long)pos + i - srcEnd; k >= 0) { const float g = std::max(0.f, 1.f - (float)(k + 1) / 128.f); L[i] *= g; R[i] *= g; }
    }
    // Live with parts: a quantum with a seam: the old place's sound up to it, the new one's from there on, and no step where a recording was cut
    template <class F> void cutAudio(BusNode& nd, float* L, float* R, int Q, size_t pos, F&& read) {
        const int n = nd.cutN;
        if (n < 0) read(L, R, Q, pos); else { if (n > 0) read(L, R, n, (size_t)nd.cutOld); if (n < Q) read(L + n, R + n, Q - n, pos + (size_t)n); }
        if (nd.dcK > 0) { for (int i = nd.dcAt; i < Q && nd.dcK > 0; i++, nd.dcK--) { const float k = (float)nd.dcK / BusNode::CUT_SOFT; L[i] += nd.dcL * k; R[i] += nd.dcR * k; } nd.dcAt = 0; }
    }
    void nbTrackAudio(BusNode& nd, float* L, float* R, int Q, size_t pos) {
        cutAudio(nd, L, R, Q, pos, [&](float* l, float* r, int m, size_t p) { nbTrackSound(nd, l, r, m, p); });
    }
    // a track that holds notes and audio: its audio clips join right behind the instrument (also a bypassed one) and go through
    // the same devices, as late as the instrument is
    void clipsJoin(BusNode& nd, float* L, float* R, float* cL, float* cR, int Q, size_t pos, bool rest) {
        const bool some = !nd.aclips.empty() && !(nd.clipsIn && nd.inst->wantsInput() && !nd.instByp);
        if (!some && nd.clipRest <= 0 && !(nd.dcK > 0 && !nd.hasSrc && !nd.clipsIn)) return;
        if (some && !rest) nbTrackAudio(nd, cL, cR, Q, pos);
        else {
            for (int i = 0; i < Q; i++) cL[i] = cR[i] = 0.f;
            if (some && nd.cutN > 0) nbClips(nd, cL, cR, nd.cutN, (size_t)nd.cutOld);   // up to where the part stops
            if (nd.dcK > 0) { const int n = nd.cutN; nd.cutN = -1; cutAudio(nd, cL, cR, Q, pos, [](float*, float*, int, size_t) {}); nd.cutN = n; }
        }
        if (nd.clipDl.cap()) { nd.clipDl.run(cL, cR, Q, nd.instLat, fadeLen()); nd.clipRest = some ? nd.clipDl.cap() + Q : nd.clipRest - Q; }
        for (int i = 0; i < Q; i++) { L[i] += cL[i]; R[i] += cR[i]; }
    }
    // the clips that join further on (nd.joined[j]): their sound for this quantum, as late as the track is there; false = nothing
    bool laterClips(BusNode& nd, int j, float* L, float* R, int Q, size_t pos, bool rest, int late) {
        BusNode::Joined& o = nd.joined[j];
        if (!o.used && o.rest <= 0 && o.dcK <= 0) return false;
        const int n = nd.cutN;
        if (o.used && !rest) {
            if (n < 0) nbClips(nd, L, R, Q, pos, j + 1); else { if (n > 0) nbClips(nd, L, R, n, (size_t)nd.cutOld, j + 1); if (n < Q) nbClips(nd, L + n, R + n, Q - n, pos + (size_t)n, j + 1); }
        } else {
            for (int i = 0; i < Q; i++) L[i] = R[i] = 0.f;
            if (o.used && n > 0) nbClips(nd, L, R, n, (size_t)nd.cutOld, j + 1);   // up to where the part stops
        }
        for (int i = std::max(0, n); i < Q && o.dcK > 0; i++, o.dcK--) { const float k = (float)o.dcK / BusNode::CUT_SOFT; L[i] += o.dcL * k; R[i] += o.dcR * k; }
        if (o.dl.cap()) { o.dl.run(L, R, Q, late, fadeLen()); o.rest = o.used ? o.dl.cap() + Q : o.rest - Q; }
        return true;
    }
    void nbTrackSound(BusNode& nd, float* L, float* R, int Q, size_t pos) {
        if (nd.hasSrc) { for (int i = 0; i < Q; i++) { size_t k = pos + i; L[i] = k < nd.srcL.size() ? nd.srcL[k] : 0.f; R[i] = nd.srcMono ? L[i] : (k < nd.srcR.size() ? nd.srcR[k] : 0.f); } }
        else nbClips(nd, L, R, Q, pos);
    }
    // one node's quantum (task NB H26: split out of renderQuantum so the live path and the playback path each run their own
    // nodes). w: eight scratch blocks; srcL/srcR: every node's output this quantum; monIn: the input for monitoring or null
    void renderNode(int ni, size_t pos, float* const* w, const float* const* srcL, const float* const* srcR, const float* monIn, bool meter) {
        NodeFloatState fp;
        const int Q = quantum;
        float *L = w[0], *R = w[1], *tL = w[2], *tR = w[3], *vL = w[4], *vR = w[5];
        BusNode& nd = nodes[ni];
        const bool first = nd.fresh; nd.fresh = false;
        const bool tc = timeCosts && (size_t)ni < costN;   // task NB costs
        const uint64_t tc0 = tc ? costNow() : 0; uint64_t tcI = 0, tcD = 0;
        bool mono = false; const bool full = nd.frzM == BusNode::FRZ_OFF;
        RenderContext::round() = nd.round;
        const long at = liveOnly ? (long)pos : nd.partOn ? nd.partPos : nd.heldPlace != LONG_MIN ? nd.heldPlace :
                        lowSay ? lowStep(ni, (long)pos) : (long)pos; // the place of the track's own song
        nd.heldPlace = LONG_MIN;
        if (liveOnly) { nd.lowRest = false; nd.cutN = -1; }
        if (at != (long)pos) songAt(at);
        const double effectFrame = std::max(0L, at);
        std::optional<magnet::EffectHarmony> effects;
        if (!magnet::EffectHarmony::covers(this, effectFrame)) effects.emplace(this, effectFrame, effectHarmonyAt);
        if (nd.frzM == BusNode::FRZ_ON && !liveOnly) { frzRead(nd, (long)pos, L, R, Q); nd.srcSeam.forget(); }   // the background freeze: the recording in place of the instrument and the devices
        else nodeSound(ni, (size_t)at, w, srcL, srcR, monIn, mono, tc, tc0, tcI, tcD);
        nd.heldCursor = nd.noteFxStart = 0;
        nd.heldWork = nd.heldWorkLimit;
        nd.nextPartSeam = nd.partSeamCount = 0;
        ++nd.heldBlock;
        const bool low = isLow(ni);
        const bool after = laterClips(nd, 1, w[6], w[7], Q, (size_t)at, liveOnly || nd.lowRest, low ? nd.joined[1].late - nd.head - nd.delay + nd.playedDelay : nd.joined[1].late);
        if (at != (long)pos) songAt((long)pos);
        if (nd.frzM == BusNode::FRZ_WARM) {
            if (liveOnly) frzSet(nd, BusNode::FRZ_OFF);
            else {
                if (mono) { for (int i = 0; i < Q; i++) R[i] = L[i]; mono = false; }
                frzRead(nd, (long)pos, tL, tR, Q);
                if (nd.frzLeft > 0) { std::copy(tL, tL + Q, L); std::copy(tR, tR + Q, R); nd.frzLeft -= Q; }
                else {
                    const int F = std::max(1, (int)(0.03 * sr));
                    for (int i = 0; i < Q; i++) { const float k = std::min(1.f, (float)(nd.frzFade + i) / F); L[i] = tL[i] + (L[i] - tL[i]) * k; R[i] = tR[i] + (R[i] - tR[i]) * k; }
                    if ((nd.frzFade += Q) >= F) frzSet(nd, BusNode::FRZ_OFF);
                }
            }
        }
        nd.partOn = false; nd.cutN = -1;
        if (nd.frzM && !liveOnly) nd.frzNext = (long)pos + Q;
        if (measure) measure->raw(ni, L, mono ? L : R, Q);
        // the delay after the devices: exact whole samples (DelayNode at d/sr, measured). task NB H29, the played-track rule: the
        // delay this node wants now; a change fades over 20 ms
        nd.outSeam.run(L, R, Q, mono, sr);
        if (nd.dl.cap() && !liveOnly) nd.dl.run(L, R, Q, isLow(ni) ? nd.playedDelay : nd.delay, fadeLen());
        if (measure) measure->pre(ni, L, mono ? L : R, Q);
        if (nd.preUsed) { for (int i = 0; i < Q; i++) { nd.preL[i] = L[i]; nd.preR[i] = mono ? L[i] : R[i]; } }   // task NB 1.24: the pre-fader tap
        if (nd.preUsed && after) { addInto(w[6], nd.preL.data(), Q); addInto(w[7], nd.preR.data(), Q); }
        const float open = nd.vol != 0 ? 1.f : 0.f, openWas = first ? open : nd.volNow != 0 ? 1.f : 0.f;
        if (nd.volNow == nd.vol || first) { gainFixed(nd.vol, L, vL, Q); if (!mono) gainFixed(nd.vol, R, vR, Q); }
        else { gainGlide(nd.volNow, nd.vol, L, vL, Q); if (!mono) gainGlide(nd.volNow, nd.vol, R, vR, Q); }
        nd.volNow = nd.vol;
        const bool split = nd.panL != -1 || nd.panR != 1 || nd.panLNow != -1 || nd.panRNow != 1;
        // in the Stage's room only the loudness of the pan is left: a split one counts as the middle of its two channels
        auto mid = [&](float p, float l, float r) { return split && nd.staged ? (float)((panSide(l, p) + panSide(r, p)) / 2) : p; };
        const float pan = mid(nd.pan, nd.panL, nd.panR), panWas = mid(nd.panNow, nd.panLNow, nd.panRNow);
        if (nd.staged) {
            // The Stage's room: a placed track's place says where it is, so a pan knob or lane does not turn it. What the
            // pan still gives is its loudness (stagePanGain): the song was balanced with it, and so it keeps its balance
            // when Space goes on or off. A change glides over the quantum.
            const float g = stagePanGain(pan), g0 = first ? g : stagePanGain(panWas); const float* vr = mono ? vL : vR;
            if (g0 == g) { gainFixed(g, vL, nd.oL.data(), Q); gainFixed(g, vr, nd.oR.data(), Q); }
            else { gainGlide(g0, g, vL, nd.oL.data(), Q); gainGlide(g0, g, vr, nd.oR.data(), Q); }
        }
        else if (split) {
            const SplitGains g = splitGains(nd.panL, nd.panR, pan, mono);
            panSplit(first ? g : splitGains(nd.panLNow, nd.panRNow, nd.panNow, mono), g, vL, vR, mono, nd.oL.data(), nd.oR.data(), (size_t)Q);
        }
        else if (law.kind != PanLaw::Own) {
            const float l = (float)law.at(-pan, mono), r = (float)law.at(pan, mono); const float* vr = mono ? vL : vR;
            if (nd.panNow == pan || first) { gainFixed(l, vL, nd.oL.data(), Q); gainFixed(r, vr, nd.oR.data(), Q); }
            else { gainGlide((float)law.at(-nd.panNow, mono), l, vL, nd.oL.data(), Q); gainGlide((float)law.at(nd.panNow, mono), r, vr, nd.oR.data(), Q); }
        }
        else if (nd.panNow == pan || first) panFixed(pan, vL, vR, mono, nd.oL.data(), nd.oR.data(), Q, first);   // pan.value set at the start: the first quantum is sample-accurate
        else {                           // a live pan change: the old and the new pan crossfaded over the quantum, no step
            panFixed(nd.panNow, vL, vR, mono, tL, tR, Q, false);
            panFixed(pan, vL, vR, mono, nd.oL.data(), nd.oR.data(), Q, false);
            for (int i = 0; i < Q; i++) { const float k = (float)(i + 1) / Q; nd.oL[i] = tL[i] + (nd.oL[i] - tL[i]) * k; nd.oR[i] = tR[i] + (nd.oR[i] - tR[i]) * k; }
        }
        nd.panNow = nd.pan; nd.panLNow = nd.panL; nd.panRNow = nd.panR;
        if (after && (open || openWas))   // the clips that hold the fader and the pan already
            for (int i = 0; i < Q; i++) { const float g = openWas + (open - openWas) * (float)(i + 1) / Q; nd.oL[i] += w[6][i] * g; nd.oR[i] += w[7][i] * g; }
        if (nd.ovsRamp) {   // task OVS: no step where a track's state, frozen at Stop, starts to be rendered again
            nd.ovsRamp = false; const int F = std::min(Q, 64);
            for (int i = 0; i < F; i++) { const float k = (float)i / F; nd.oL[i] *= k; nd.oR[i] *= k; }
        }
        if (tc) {   // task NB costs: the rest (source, sums, delay, fader, pan) and the frames timed
            CostAcc& ca = costs[ni]; const uint64_t all = costNow() - tc0;
            costAdd(ca.inst, tcI); costTop(ca.instTop, tcI); costAdd(ca.rest, all > tcI + tcD ? all - tcI - tcD : 0); costAdd(ca.frames, (uint64_t)Q);
            if (full && !liveOnly) { costAdd(ca.full, all); costAdd(ca.fullFrames, (uint64_t)Q); }   // what the track costs when it is not played from a recording
        }
        if (meter) {   // task NB, meters: after the fader and the pan, where the page's track meters listen
            const float* a = nd.oL.data(); const float* b = nd.oR.data(); float pl = nd.mtPkL, pr = nd.mtPkR; double sl = 0, sr2 = 0, slr = 0;
            for (int i = 0; i < Q; i++) { const float x = a[i], y = b[i]; pl = std::max(pl, std::fabs(x)); pr = std::max(pr, std::fabs(y)); sl += (double)x * x; sr2 += (double)y * y; slr += (double)x * y; }
            nd.mtPkL = pl; nd.mtPkR = pr; nd.mtSsL += sl; nd.mtSsR += sr2; nd.mtSlr += slr; nd.mtN += (uint32_t)Q;
            scopeAdd(nd, a, b, Q);   // task NB scopes
            if (gLoudWant.load(std::memory_order_relaxed)) nd.mtLoud.add(a, b, Q, sr);
        }
    }
    void songBeat(inst::Instrument& in, size_t pos) const {
        const double bpf = std::max(1.0, (double)ctx.bpm) / (60.0 * sr); const double b = (double)ctx.beat0 + (double)(long)pos * bpf; in.keyBeat(b); in.songLoop(bars.loopA.load(std::memory_order_relaxed), bars.loopB.load(std::memory_order_relaxed)); in.songBeat(b, bpf, !liveOnly);
    }
    // a node's sound before the delay compensation: its source (instrument, clips or inputs), the monitored input and the devices
    void nodeSound(int ni, size_t pos, float* const* w, const float* const* srcL, const float* const* srcR, const float* monIn, bool& mono, bool tc, uint64_t tc0, uint64_t& tcI, uint64_t& tcD) {
        const int Q = quantum; float *L = w[0], *R = w[1], *sL = w[6], *sR = w[7];
        BusNode& nd = nodes[ni]; const bool rest = liveOnly || nd.lowRest;   // the track's clips stand still
        if (nd.inst) {                   // an instrument: this quantum's notes at their frames, then its block
            if (nd.heldEnabled() && !nd.instByp) nd.advanceHeld((long)pos, !liveOnly, rest, Q);
            else if (!rest) {
                if (nd.instByp) while (nd.notePos < nd.notes.size() && nd.notes[nd.notePos].frame < (long)pos + Q) ++nd.notePos;
                else nd.playNotes(nullptr, (long)pos, Q);
            }
            if (!nd.instByp) nd.singRun(monIn, monCh, monStride, Q, sr, w[3]);   // task SNG3: the Sing device's notes
            if (!nd.playedBy.empty() || nd.sentN) sentRun(nd, Q, sr);
            if (!nd.instByp) nd.noteFxRun(ctx, sr, Q, pos, !liveOnly);   // the Arpeggiator, MIDI Toolkit and Bouncy Notes
            nd.chordFlush(Q);
            if (nd.instByp) { for (int i = 0; i < Q; i++) L[i] = R[i] = 0.f; } else
            { if (!tmW.empty()) nd.inst->setTempo(ctx.bpm);   // task NB tempo
            nd.inst->songPos(std::max(0L, (long)pos), ctx.beat0);   // task NI run 6: the song's clock (the Fractal's pattern sits on the song's grid)
            songBeat(*nd.inst, (size_t)std::max(0L, (long)pos));
            if (nd.inst->wantsInput()) {   // task NP 13: a monitored instrument that listens (the Sing Synth): this quantum's input, mono
                if (monIn && nd.monOn && !nd.monAdd) {   // task NP 25: not in mode "add"
                    const bool k0 = nd.monC0 < monCh, k1 = nd.monC1 < monCh && nd.monC1 != nd.monC0; float* x = w[2];
                    for (int i = 0; i < Q; i++) { const float* f = monIn + (size_t)i * monStride; x[i] = k0 && k1 ? .5f * (f[nd.monC0] + f[nd.monC1]) : k0 ? f[nd.monC0] : k1 ? f[nd.monC1] : 0.f; }
                    nd.inst->inputLive(true); nd.inst->input(x, Q); nd.instIn = true;
                } else if (!rest && (nd.hasSrc || (nd.clipsIn && !nd.aclips.empty()))) {   // ---- task NB 1.33 (PHY2's NB needs): Effect mode on an
                    // audio track: the track's own sound (its audio clips or its buffer), mono, is the listening instrument's input
                    nbTrackAudio(nd, L, R, Q, pos); float* x = w[2];
                    for (int i = 0; i < Q; i++) { x[i] = .5f * (L[i] + R[i]); L[i] = R[i] = 0.f; }
                    nd.inst->inputLive(false); nd.inst->input(x, Q); nd.instIn = true;   // ---- end task NB 1.33 ----
                } else if (nd.instIn) { nd.inst->inputEnd(); nd.instIn = false; }
            }
            nd.inst->process(L, R, Q); }
            if (!nd.nx.empty() && !nd.instByp) {   // task NP 3: the expression lanes, added to the instrument's block
                const bool sync = (nd.nxTick++ & 3) == 0;
                for (auto& x : nd.nx) {
                    if (rest) { if (!x.stopped) { x.inst->allNotesOff(0); x.clearNotes(); x.stopped = true; } }
                    else {
                        x.stopped = false;
                        if (!x.sp.empty()) nd.slideTo(*x.inst, BusNode::nxLine(x.sp, x.sk, (long)pos + Q - 1));   // before the notes: one that starts here starts with its own
                        nd.advanceLane(x, (long)pos, std::max(0, nd.cutN), Q);
                    }
                    if (sync) x.inst->setOutDb(nd.inst->outDb());
                    if (sync) nd.laneDials(*x.inst);
                    if (sync) { x.inst->follow(*nd.inst); x.inst->tuneAs(*nd.inst); }
                    if (!tmW.empty()) x.inst->setTempo(ctx.bpm);   // task NB tempo
                    x.inst->songPos(std::max(0L, (long)pos), ctx.beat0); songBeat(*x.inst, (size_t)std::max(0L, (long)pos));
                    x.inst->process(x.L.data(), x.R.data(), Q);
                    for (int i = 0; i < Q; i++) { const float gq = BusNode::nxGain(x, (long)pos + i); L[i] += x.L[i] * gq; R[i] += x.R[i] * gq; }
                }
            }
            if (!nd.npLv.empty() && !nd.instByp) {   // task NP 23: live MPE lanes (only the ones playing or ringing)
                const bool sync = (nd.npLvTick++ & 3) == 0; const float k = 1.f - std::exp(-1.f / (0.005f * (float)sr)), sk = 1.f - std::exp(-(float)Q / (0.008f * (float)sr));
                for (auto& x : nd.npLv) {
                    if (!x.held && x.quiet >= (long)sr) continue;
                    if (sync) BusNode::npLvSync(nd, x);
                    if (!nd.slide.k.empty()) {   // the finger's steps are glided over about 8 ms
                        x.s += (x.sT - x.s) * sk; if (std::fabs(x.sT - x.s) < 1e-4f) x.s = x.sT;
                        nd.slideTo(*x.inst, x.s);
                    }
                    x.fresh = false;
                    if (!tmW.empty()) x.inst->setTempo(ctx.bpm);
                    x.inst->songPos(std::max(0L, (long)pos), ctx.beat0); songBeat(*x.inst, (size_t)std::max(0L, (long)pos));
                    x.inst->process(x.L.data(), x.R.data(), Q);
                    float pk = 0.f, gg = x.g;
                    for (int i = 0; i < Q; i++) { gg += (x.gT - gg) * k; const float a = x.L[i] * gg, b = x.R[i] * gg; L[i] += a; R[i] += b; pk = std::max(pk, std::max(std::fabs(a), std::fabs(b))); }
                    x.g = gg;
                    if (x.held || pk > 1e-5f) x.quiet = 0; else x.quiet += Q;
                }
            }
            if (!rest && !nd.cenv.empty() && !nd.instByp) {   // task NB 1.25
                const int n = nd.cutN; if (n < 0) clipEnvApply(nd.cenv, L, R, Q, (long)pos, nd.pass);
                else { if (n > 0) clipEnvApply(nd.cenv, L, R, n, nd.cutOld, nd.pass); if (n < Q) clipEnvApply(nd.cenv, L + n, R + n, Q - n, (long)pos + n, nd.pass); }
            }
            clipsJoin(nd, L, R, sL, sR, Q, pos, rest);
            mono = false;
            if (tc) tcI = costNow() - tc0;   // task NB costs: the instrument (and its expression lanes)
        } else if (rest && (nd.hasSrc || !nd.aclips.empty())) {   // task NB, live notes: sources stand still
            for (int i = 0; i < Q; i++) L[i] = R[i] = 0.f;
            if (nd.cutN > 0) nbTrackSound(nd, L, R, nd.cutN, (size_t)nd.cutOld);   // up to where the part stops
            if (nd.dcK > 0) { const int n = nd.cutN; nd.cutN = -1; cutAudio(nd, L, R, Q, pos, [](float*, float*, int, size_t) {}); nd.cutN = n; }
            mono = false;
        } else if (nd.hasSrc && (nd.cutN >= 0 || nd.dcK > 0)) { nbTrackAudio(nd, L, R, Q, pos); mono = nd.srcMono;
        } else if (nd.hasSrc) {                 // a buffer straight into the track's input: one connection, passed on as it is
            for (int i = 0; i < Q; i++) { size_t k = pos + i; L[i] = k < nd.srcL.size() ? nd.srcL[k] : 0.f; R[i] = nd.srcMono ? L[i] : (k < nd.srcR.size() ? nd.srcR[k] : 0.f); }
            srcStop(L, R, Q, pos); mono = nd.srcMono;
        } else if (!nd.aclips.empty()) {        // audio clips (task NB, the bridge): each one where it overlaps this quantum
            nbTrackAudio(nd, L, R, Q, pos);   // task NB 1.33: the clip summing moved into nbClips (also feeds Effect mode)
            mono = false;
        } else { bool none; mono = sumInputs(nd.in, L, R, sL, sR, Q, none, srcL, srcR); }
        nd.srcSeam.run(L, R, Q, mono, sr);
        if (nd.headDl.cap() && !liveOnly) nd.headDl.run(L, R, Q, isLow(ni) ? 0 : nd.head, fadeLen());   // delay compensation: the track waits for a key
        if (auxAny && (nd.inst || nd.hasSrc || !nd.aclips.empty()))   // task NB 0.84: a source track also hears the second outputs it takes
            for (auto& c : nd.in) if (c.aux >= 0) {
                if (mono) { for (int i = 0; i < Q; i++) R[i] = L[i]; mono = false; }
                const BusNode::AuxOut& o = nodes[c.from].aux[c.aux]; const float g = c.send ? c.level : 1.f;
                const float *xl = o.L.data(), *xr = o.R.data();
                if (c.dl.cap() && !liveOnly) {
                    for (int i = 0; i < Q; i++) { sL[i] = xl[i]; sR[i] = xr[i]; }
                    c.dl.run(sL, sR, Q, waitOf(c.late, c.from), fadeLen()); xl = sL; xr = sR;
                }
                for (int i = 0; i < Q; i++) { L[i] += xl[i] * g; R[i] += xr[i] * g; }
            }
        const float* directMonitor = monIn && monGuarded ? monGuarded : monIn;
        if (directMonitor && nd.monAdd && (nd.monOn || nd.monG > 0.f)) {   // task NP 25: mode "add": the input (mono) added to the track's sound
            if (mono) { for (int i = 0; i < Q; i++) R[i] = L[i]; mono = false; }
            const float tg = nd.monOn ? 1.f : 0.f; float gm = nd.monG; const bool k0 = nd.monC0 < monCh, k1 = nd.monC1 < monCh && nd.monC1 != nd.monC0;
            for (int i = 0; i < Q; i++) {
                gm = tg > gm ? std::min(tg, gm + 1.f / 64) : std::max(tg, gm - 1.f / 64);
                const float* f = directMonitor + (size_t)i * monStride;
                const float x = (k0 && k1 ? .5f * (f[nd.monC0] + f[nd.monC1]) : k0 ? f[nd.monC0] : k1 ? f[nd.monC1] : 0.f) * nd.monGain * gm;
                L[i] += x; R[i] += x;
            }
            nd.monG = gm;
        } else
        if (directMonitor && (nd.monOn || nd.monG > 0.f) && !nd.inst) {   // task NB, input monitoring: the input in place of the source
            if (mono) { for (int i = 0; i < Q; i++) R[i] = L[i]; mono = false; }
            const float tg = nd.monOn ? 1.f : 0.f; float gm = nd.monG; const bool k0 = nd.monC0 < monCh, k1 = nd.monC1 < monCh;
            for (int i = 0; i < Q; i++) {
                gm = tg > gm ? std::min(tg, gm + 1.f / 64) : std::max(tg, gm - 1.f / 64);
                const float* f = directMonitor + (size_t)i * monStride; const float a = k0 ? f[nd.monC0] : 0.f, b = k1 ? f[nd.monC1] : 0.f;
                L[i] = L[i] * (1.f - gm) + a * gm; R[i] = R[i] * (1.f - gm) + b * gm;
            }
            nd.monG = gm;
        }
        if (nd.heeds) {
            double e = 0; int z = 0; for (int i = 0; i < Q; i++) { e += (double)L[i] * L[i] + (mono ? (double)L[i] * L[i] : (double)R[i] * R[i]); if (i && (L[i] < 0) != (L[i - 1] < 0)) z++; }
            nd.inPow = e / (2 * Q); nd.inCross = z * sr / std::max(1, Q - 1);
        }
        markSlow(ni);
        listen(nd, ni, nd.chain.get(), Q, srcL, srcR);
        tellPlace(nd.chain.get(), [&](size_t k) { return nd.arrive + (isLow(ni) ? 0 : nd.head) + latUpTo(nd, k) - (isLow(ni) ? slowSkip(ni, k) : 0); });
        for (auto& o : nd.aux) {   // task NB 0.84: this quantum's second outputs start silent; the device adds into them
            std::fill(o.L.begin(), o.L.end(), 0.f); std::fill(o.R.begin(), o.R.end(), 0.f);
            Processor& pr = nd.chain->slot(o.slot).dev->proc(); pr.auxL = o.L.data(); pr.auxR = o.R.data();
        }
        if (measure) measure->in(ni, L, mono ? L : R, Q);   // task W1-E
        if (nd.chain && nd.chain->levels.load(std::memory_order_relaxed)) nd.chain->source.after(L, mono ? L : R, Q);
        if (nd.stand) {
            StandIn& s = *nd.stand; bool gone = nd.inst && nd.inst->failed();
            if (nd.chain) for (size_t k : s.plugs) if (k < nd.chain->size() && nd.chain->slot(k).on) gone |= nd.chain->slot(k).dev->proc().failed();
            s.next((long)pos, rest, gone);
            if (s.needEnd()) {   // the plug-in is back: what sounded when it came is not in it, so the recording goes on until that is over
                long end = (long)pos; for (size_t i = 0; i < nd.notePos && i < nd.notes.size(); i++) { const NoteEv& e = nd.notes[i]; if (e.on == 1 && e.len > 0) end = std::max(end, e.frame + e.len); }
                s.end(std::min(end - (long)pos, (long)(17 * sr)) + (long)(2 * sr));
            }
            nd.chain->stand = nullptr;
            bool on = nd.chain->fading(); for (size_t k = 0; k < nd.chain->size(); k++) on |= nd.chain->slot(k).on;
            if (on) { nd.chain->stand = &s; nd.chain->standAt = s.at; } else s.mix(L, R, Q, mono);
        }
        RenderContext::sung() = monIn && nd.monOn;
        const bool later = laterClips(nd, 0, sL, sR, Q, pos, rest, isLow(ni) ? nd.joined[0].late - nd.head : nd.joined[0].late);   // the clips that hold the effects already
        auto addLater = [&] { if (mono) { for (int i = 0; i < Q; i++) R[i] = L[i]; mono = false; } addInto(sL, L, Q); addInto(sR, R, Q); };
        if (nd.chain && !nd.playNames.empty()) eachDevice(*nd.chain, [&](DevAt, ChainSlot& s) {   // a player with no instrument to play sounds itself
            if (NoteSend* out = s.dev->proc().noteSend()) { const uint64_t to = out->to.load(std::memory_order_relaxed); out->lost.store(to && std::find(nd.playOk.begin(), nd.playOk.end(), to) == nd.playOk.end(), std::memory_order_relaxed); }
        });
        if (nd.chain && (nd.chain->size() || !nd.chain->leavers.empty())) {
            bool anyOn = nd.chain->fading(); for (size_t k = 0; k < nd.chain->size(); k++) anyOn |= nd.chain->slot(k).on;
            if (later && !anyOn) addLater();
            if (anyOn) {
                if (later) { nd.chain->addL = sL; nd.chain->addR = sR; nd.chain->addAt = nd.joinAt; }
                if (tc && !nd.slotNs.empty()) {   // task NB costs: each device's time
                    uint64_t* ns = nd.slotNs.data(); const size_t m = nd.slotNs.size();
                    for (size_t k = 0; k < m; k++) ns[k] = 0;
                    nd.chain->process(L, R, Q, &mono, ns, m);
                    CostAcc& ca = costs[ni];
                    for (size_t k = 0; k < m; k++) if (ns[k]) { costAdd(ca.dev[k], ns[k]); costTop(ca.devTop[k], ns[k]); tcD += ns[k]; }
                } else
                nd.chain->process(L, R, Q, &mono);   // a worklet device gives two channels, the Pro EQ keeps one
                nd.chain->addL = nd.chain->addR = nullptr;
            }
        } else if (later) addLater();
    }

    // an export: the nodes nobody can hear are not rendered (a stem's scene holds the whole song with the other tracks at volume 0).
    // moves[i] = 1: something moves node i's volume; ties: {a, b} = b also needs a (a modulator that listens to it)
    std::vector<uint8_t> unheard;
    void skipUnheard(const std::vector<uint8_t>& moves, const std::vector<std::pair<int, int>>& ties) {
        const size_t N = nodes.size(); std::vector<uint8_t> need(N, 0);
        auto loud = [&](int k) { return nodes[(size_t)k].vol != 0 || moves[(size_t)k]; };
        auto hear = [&](const std::vector<BusConn>& in) { for (auto& c : in) if ((c.pre && !nodes[(size_t)c.from].hush) || c.aux >= 0 || loud(c.from)) need[(size_t)c.from] = 1; };
        auto ears = [&](const Ears& e) { for (auto& k : e.keys) if (k.first.slot != kNoSlot && (e.keyPre(k.first) || loud(k.second))) need[(size_t)k.second] = 1; for (auto& k : e.kinSlots) need[(size_t)k.second] = 1; };
        hear(masterIn); ears(masterEars);
        for (bool more = true; more;) {
            const std::vector<uint8_t> was = need;
            for (size_t i = 0; i < N; i++) if (need[i]) {
                hear(nodes[i].in); ears(nodes[i]);
            }
            for (size_t i = 0; i < N; i++) for (auto& f : nodes[i].fol) if (need[(size_t)(f - nodes.data())]) need[i] = 1;   // its notes play another track's instrument
            for (size_t i = 0; i < N; i++) if (need[i]) for (int from : nodes[i].playedBy) need[(size_t)from] = 1;   // so does a device on it, also with its own fader down
            for (auto& t : ties) if (t.first >= 0 && t.second >= 0 && need[(size_t)t.second]) need[(size_t)t.first] = 1;
            more = was != need;
        }
        unheard.assign(N, 0); size_t k = 0;
        for (size_t i = 0; i < N; i++) if (!need[i]) { unheard[i] = 1; k++; std::fill(nodes[i].oL.begin(), nodes[i].oL.end(), 0.f); std::fill(nodes[i].oR.begin(), nodes[i].oR.end(), 0.f); }
        if (!k) unheard.clear();
    }

    // one quantum (quantum frames) at the absolute frame pos, into outL/outR (task NB: the live engine calls this
    // at any position; render() below calls it from 0, giving exactly the same bits as before)
    // pool (an export): the nodes on up to `threads` threads, the same bits
    void renderQuantum(size_t pos, float* outL, float* outR, NodePool* pool = nullptr, int threads = 1,
                       const PerformedClock* pads = nullptr) {
        const int Q = quantum;
        magnet::EffectHarmony effects(this, pos, effectHarmonyAt);
        if (poolFits(pool, threads)) {
            PoolJob j{this, pos, true, monIn, PerformedClock::nowNs()}; pool->run(jobs, unheard.empty() ? nullptr : unheard.data(), poolRun, &j, threads);
            const auto clock = renderAt((long)pos, nullptr, j.ns);
            mixMaster(Q, ownL.data(), ownR.data(), outL, outR); return;
        }
        float* w[8] = {wL.data(), wR.data(), wtL.data(), wtR.data(), wvL.data(), wvR.data(), wsL.data(), wsR.data()};
        const auto clock = renderAt((long)pos, pads);
        if (!unheard.empty()) { for (int ni : topo) if (!unheard[(size_t)ni]) timedNode(ni, pos, w, monIn, true); }
        else if (pool) for (int ni : topo) timedNode(ni, pos, w, monIn, true); else   // still measured: it may get dearer
        for (int ni : topo) liveNode(ni, pos, w, ownL.data(), ownR.data(), monIn);
        mixMaster(Q, ownL.data(), ownR.data(), outL, outR);
    }
    // task W1-E: the measuring export's ear on every node: the sound into its devices and after them (before the fader). Its
    // own oL/oR are the sound after the fader. Never set on the playing project.
    struct Measure { virtual ~Measure() {} virtual void in(int node, const float* L, const float* R, int n) = 0; virtual void pre(int node, const float* L, const float* R, int n) = 0;
        virtual void raw(int, const float*, const float*, int) {} };   // after the devices, before the delay compensation
    Measure* measure = nullptr;
    static constexpr size_t kNoSlot = (size_t)-1;
    // the notes other tracks' devices play here: taken before this instrument renders, ended when their device no longer plays it
    void sentRun(BusNode& nd, int Q, double sr) {
        uint32_t live[16]; int n = 0; const uint64_t me = NoteSend::key(nd.id);
        for (int from : nd.playedBy) { Chain* c = nodes[(size_t)from].chain.get(); if (!c) continue;
            eachDevice(*c, [&](DevAt, ChainSlot& s) {
                NoteSend* out = s.on ? s.dev->proc().noteSend() : nullptr; if (!out || out->to.load(std::memory_order_relaxed) != me || n >= 16) return;
                live[n++] = out->serial;
                NoteSend::Ev e;
                if (nd.instByp || out->over.exchange(false, std::memory_order_acquire)) {   // switched off, or some were lost: start clean
                    while (out->pop(e)) {}
                    n--;
                    return;
                }
                while (out->pop(e)) {
                    const int p = e.pitch & 127;
                    if (e.kind == NoteSend::On) { if (!nd.sentBy[p]) nd.sentN++; else nd.nOff(0, p, Q); nd.sentBy[p] = out->serial; nd.nOn(0, p, e.v, -1, Q, sr); }
                    else if (e.kind == NoteSend::Off) { if (nd.sentBy[p] == out->serial) { nd.sentBy[p] = 0; nd.sentN--; nd.nOff(0, p, Q); } }
                    else if (!nd.inst->ctl(4, 0, e.v)) nd.inst->ctl(2, 0, std::max(-1.0, std::min(1.0, e.v / 2.0)));
                }
            });
        }
        if (nd.sentN) for (int p = 0; p < 128; p++) if (nd.sentBy[p] && std::find(live, live + n, nd.sentBy[p]) == live + n) { nd.sentBy[p] = 0; nd.sentN--; nd.nOff(0, p, Q); }
    }
    // the devices of a chain get this quantum of what they listen to: a key's sound (as late as the song is where they stand), a
    // track's newest note
    void listen(Ears& e, int ni, Chain* chain, int Q, const float* const* srcL, const float* const* srcR) {
        for (size_t q = 0; q < e.keys.size(); q++) {
            auto& k = e.keys[q]; Processor* pr = k.first.dev(chain); if (!pr) continue;
            const BusNode& from = nodes[(size_t)k.second]; const bool pre = from.preUsed && e.keyPre(k.first);   // tap "fx": the source before its own fader
            const float *l = pre ? from.preL.data() : srcL[k.second], *r = pre ? from.preR.data() : srcR[k.second];
            if (Ears::KeyLine* x = q < e.keyLines.size() ? &e.keyLines[q] : nullptr; x && x->dl.cap() && !liveOnly) {
                std::copy(l, l + Q, x->L.begin()); std::copy(r, r + Q, x->R.begin());
                x->dl.run(x->L.data(), x->R.data(), Q, waitOf(x->late, k.second) + (ni >= 0 ? keyLow(ni, k.first.slot) : 0), fadeLen()); l = x->L.data(); r = x->R.data();
            }
            pr->keyL = l; pr->keyR = r;
        }
        for (auto& k : e.kinSlots) if (Processor* pr = k.first.dev(chain)) {
            const BusNode& from = nodes[(size_t)k.second]; pr->keyNote = from.lastNote;
            if (pr->wantsKeys()) pr->keysHeld = from.heldNow();
        }
    }
    // The devices that ask where the song is where they stand. Racks pass their
    // input position on to their branches, adding each branch's own latency.
    template <class F> static void tellPlace(Chain* c, F&& behind) {
        if (c) for (size_t k = 0; k < c->size(); k++) {
            Processor& pr = c->slot(k).dev->proc();
            if (pr.wantsPlace() || pr.followsHarmony()) pr.songBehind = behind(k);
        }
    }
    Seam masterSrcSeam, masterOutSeam;
    void forgetSeams() { masterSrcSeam.forget(); masterOutSeam.forget(); for (auto& n : nodes) { n.srcSeam.forget(); n.outSeam.forget(); } }   // the song starts or jumps: nothing to go on from
    // speaker setups (np_cards.h, docs/native-ui/speaker-setups.md, stage 2): up to SPKB stereo buses beside the master. A node with
    // spk >= 0 that feeds the master goes there, past the master's devices, with the master's volume. spkQ: one quantum each (left,
    // right, left ...), set by the engine for the song that plays; null = everything into the master, as always.
    static constexpr int SPKB = 4; float* spkQ[2 * SPKB] = {};
    // tapQ: the same for a copy that is sent over the network (mix/np_link_audio.h). A node with tap >= 0 that feeds the master is also
    // added there, before the master's volume; the master's sum stays as it is.
    float* tapQ[2 * SPKB] = {};
    void mixMaster(int Q, const float* const* srcL, const float* const* srcR, float* outL, float* outR) {
        NodeFloatState fp;
        float *L = wL.data(), *R = wR.data(), *sL = wsL.data(), *sR = wsR.data();
        const bool first = fresh; fresh = false;
        float* const* bus = spkQ[0] ? spkQ : nullptr;   // speaker setups: the playing song only, never an export
        if (bus) for (int c = 0; c < 2 * SPKB; c++) std::fill(bus[c], bus[c] + Q, 0.f);
        float* const* tap = tapQ[0] ? tapQ : nullptr; if (tap) for (int c = 0; c < 2 * SPKB; c++) std::fill(tap[c], tap[c] + Q, 0.f);
        bool none, mono = false; sumInputs(masterIn, L, R, sL, sR, Q, none, srcL, srcR, bus, tap);
        masterSrcSeam.run(L, R, Q, mono, sr);
        if (masterNow == master || first) { gainFixed(master, L, L, Q); gainFixed(master, R, R, Q); if (bus) for (int c = 0; c < 2 * SPKB; c++) gainFixed(master, bus[c], bus[c], Q); }
        else { gainGlide(masterNow, master, L, L, Q); gainGlide(masterNow, master, R, R, Q); if (bus) for (int c = 0; c < 2 * SPKB; c++) gainGlide(masterNow, master, bus[c], bus[c], Q); }
        masterNow = master;
        if (masterChain && (masterChain->size() || !masterChain->leavers.empty())) {
            RenderContext::round() = masterIn.empty() ? 0 : nodes[(size_t)masterIn[0].from].round;
            listen(masterEars, -1, masterChain.get(), Q, srcL, srcR);
            tellPlace(masterChain.get(), [&](size_t k) { return target + std::max(0, nudgeLead) + masterLatOf(k); });
            if (timeCosts && !masterNs.empty()) {   // each master device's time, as for the tracks
                std::fill(masterNs.begin(), masterNs.end(), 0);
                masterChain->process(L, R, Q, nullptr, masterNs.data(), masterNs.size());
                for (size_t k = 0; k < masterNs.size(); k++) if (masterNs[k]) { costAdd(masterCost.dev[k], masterNs[k]); costTop(masterCost.devTop[k], masterNs[k]); }
            } else masterChain->process(L, R, Q);
        }
        masterOutSeam.run(L, R, Q, mono, sr);
        if (timeCosts) costAdd(masterCost.frames, (uint64_t)Q);
        for (int i = 0; i < Q; i++) { outL[i] = L[i]; outR[i] = R[i]; }
    }

    // ---- task NB H26, two buffers (the user's yes, 1 Dec 13:00): a LIVE PATH, the device's thread at the device's small
    // buffer, for the tracks that are armed, monitored or played, and everything they feed (groups, returns, the master);
    // a PLAYBACK PATH, everything else, rendered ahead on its own thread into a queue. live[i] = 1: node i is on the live
    // path. A node's inputs on the playback path are always on it too (closure below), so the playback thread never reads
    // a live node; the live path reads a playback node's output from the queue (srcL/srcR).
    std::vector<const float*> ownL, ownR;    // every node's own oL/oR (the single path, and the playback path)
    std::vector<float> pL, pR, ptL, ptR, pvL, pvR, psL, psR;   // the playback path's own scratch
    // want -> the live set: a wanted node, anything it feeds (connections and sends) and any device keyed by it
    // task NB 0.84: a device's second output is not queued, so its track runs on the same path as every track that takes it:
    // a live taker pulls its source onto the live path too (auxForce: the sources pulled, scratch sized in prepare())
    bool auxAny = false, folAny = false; mutable std::vector<uint8_t> auxForce;   // folAny: a track's notes play another track's instrument
    void liveClosure(const uint8_t* want, uint8_t* live, bool playback = false) const {
        const bool tie = (auxAny || folAny) && auxForce.size() == nodes.size();
        if (tie) { std::fill(auxForce.begin(), auxForce.end(), (uint8_t)0); for (auto& c : masterIn) if (c.aux >= 0) auxForce[c.from] = 1; for (auto& k : masterEars.keys) if (masterEars.keyPre(k.first)) auxForce[k.second] = 1; }   // the master is always live
        for (int pass = 0; pass < 16; pass++) {
            for (int ni : topo) {
                const BusNode& nd = nodes[ni]; uint8_t v = (want[ni] || (playback && nd.magnetLive) || (tie && auxForce[ni])) ? 1 : 0;
                for (auto& c : nd.in) if (live[c.from]) { v = 1; break; }
                if (!v) for (auto& k : nd.keys) if (live[k.second]) { v = 1; break; }
                live[ni] = v;
            }
            if (!tie) return;
            bool more = false;
            for (int ni : topo) if (live[ni]) for (auto& k : nodes[ni].keys) if (nodes[ni].keyPre(k.first) && !live[k.second]) { auxForce[k.second] = 1; more = true; }
            for (int ni : topo) if (live[ni]) for (auto& c : nodes[ni].in) if ((c.aux >= 0 || c.pre) && !live[c.from]) { auxForce[c.from] = 1; more = true; }   // task NB 1.24: a pre-fader send too
            // task KIN: the source calls its followers' instruments, so both are on the same path
            if (folAny) for (int ni : topo) for (const BusNode* f : nodes[ni].fol) { const int fi = (int)(f - nodes.data()); if (live[ni] != live[fi]) { auxForce[live[ni] ? fi : ni] = 1; more = true; } }
            // a device that follows a track's notes reads them as they are played: both on the same path, or it is 40 ms off
            if (folAny) for (int ni : topo) for (auto& k : nodes[ni].kinSlots) if (live[ni] != live[k.second]) { auxForce[live[ni] ? k.second : ni] = 1; more = true; }
            if (!more) return;
        }
    }
    // the playback path's quantum: its nodes only (live[i] == 0), each into its own oL/oR (no meters: the live path sums
    // them when it plays them, so the meters stay in time with the sound)
    void renderPlayback(size_t pos, const uint8_t* live, NodePool* pool = nullptr, int threads = 1) {
        if (poolFits(pool, threads)) { PoolJob j{this, pos, false, nullptr, PerformedClock::nowNs()}; pool->run(jobs, live, poolRun, &j, threads); return; }
        magnet::EffectHarmony effects(this, pos, effectHarmonyAt);
        float* w[8] = {pL.data(), pR.data(), ptL.data(), ptR.data(), pvL.data(), pvR.data(), psL.data(), psR.data()};
        const auto clock = renderAt((long)pos);
        for (int ni : topo) if (!live[ni]) timedNode(ni, pos, w, nullptr, false);
    }
    // the live path's quantum: srcL/srcR already point at the queue for playback nodes and at oL/oR for live ones
    void renderLive(size_t pos, const uint8_t* live, const float* const* srcL, const float* const* srcR,
                    float* outL, float* outR, const PerformedClock* pads = nullptr) {
        const int Q = quantum;
        magnet::EffectHarmony effects(this, pos, effectHarmonyAt);
        float* w[8] = {wL.data(), wR.data(), wtL.data(), wtR.data(), wvL.data(), wvR.data(), wsL.data(), wsR.data()};
        const auto clock = renderAt((long)pos, pads);
        for (int ni : topo) {
            if (live[ni]) liveNode(ni, pos, w, srcL, srcR, monIn);
            else meterAdd(nodes[ni], srcL[ni], srcR[ni], Q);
        }
        mixMaster(Q, srcL, srcR, outL, outR);
    }

    void render(size_t n, float* outL, float* outR, NodePool* pool = nullptr, int threads = 1) {
        const int Q = quantum; int use = threads;
        std::vector<float> qL(Q), qR(Q);
        for (size_t pos = 0; pos < n; pos += Q) {
            const size_t keep = std::min<size_t>(Q, n - pos);
            if (pool && ((pos / Q) & 127) == 8) { sortJobs(); use = threadsFor(nsAll(), threads); }
            renderQuantum(pos, qL.data(), qR.data(), pool, use);
            for (size_t i = 0; i < keep; i++) { outL[pos + i] = qL[i]; outR[pos + i] = qR[i]; }
        }
    }
};

inline int BusNode::magnetPitch(int p, double frame, double inputMs, bool rolling,
                               magnet::History& phrase, const magnet::Counts* owners, int sample,
                               magnet::Strength automatic, int takePitch) {
    if (!kmag.on || !magnetGraph || p < 0 || p > 127) return p;
    double beat, bpm;
    magnetGraph->tempoAt(frame, beat, bpm);
    const auto source = magnetGraph->magnetSource(*this, beat, frame, rolling, sample, nullptr, false, round);
    const double msPerFrame = 1000 / magnetGraph->sr;
    const double fromBeat = rolling ? std::min(std::abs(magnetGraph->magnetFrame(std::floor(beat)) - frame),
                                             std::abs(magnetGraph->magnetFrame(std::ceil(beat)) - frame)) * msPerFrame : -1;
    magnet::Settings settings = kmag.pull;
    settings.automatic = automatic;
    settings.bypass = magnetBypass || source.leader == -2;
    // Keep the original key alongside the attack pitch saved by a take.
    const int key = settings.bypass ? p : kmag.key(p, source);
    const bool recall = takePitch >= 0 && !magnetBypass && settings.mode != magnet::Mode::Off && settings.mode != magnet::Mode::Guide;
    const int target = recall ? takePitch : magnet::decide(key, source, settings, {inputMs, bpm, fromBeat}, &phrase, owners);
    phrase = {key, target, inputMs, source.active(), source.key, source.leader, settings, {}};
    return target;
}

inline double clipTimeMs(double frame, double rate) { return frame * 1000 / rate; }

inline bool BusNode::spendHeldWork() {
    if (magnetGraph->fullClipReplay) return true;
    if (!heldWork) return false;
    --heldWork;
    return true;
}

inline int BusNode::chasePitch(const NoteEv& e, uint64_t epoch, long frame) {
    const auto& g = *magnetGraph;
    int pitch = replayPitch(e, epoch);
    if (!heldEnabled() || magnetBypass || !e.pairedPitch()) return pitch;
    if (e.replayed != epoch) {
        magnet::History attack;
        pitch = magnetPitch(e.pitch, e.frame, clipTimeMs(e.frame, g.sr), true, attack, nullptr,
                            -1, magnet::Strength::Gentle, e.takePitch);
    }
    const long end = std::min(frame, e.keyEnd - 1);
    if (heldIndexValid && (heldIndexAllRounds || round < heldIndex.size()))
        return heldIndex[heldIndexAllRounds ? 0 : round].chase(pitch, e.frame, end);
    // A later Chance round or a clip list inherited during a graph hand-over uses its current
    // progression. If the block cannot establish its full history, leave the chase silent.
    magnet::HeldHarmony previous;
    for (long at = e.frame; at <= end;) {
        if (!spendHeldWork()) return -1;
        double beat, bpm;
        g.tempoAt(at, beat, bpm);
        double next = INFINITY;
        bool exact = true;
        const auto source = g.magnetSource(*this, beat, at, true, -1, nullptr, true, round, &exact, &next);
        if (!exact) return -1;
        if (previous.changed(source)) {
            pitch = magnet::heldPitch(pitch, source, kmag.pull);
            if (pitch < 0) return pitch;
        }
        if (next > (double)end || next >= (double)LONG_MAX || next <= (double)at) break;
        at = (long)next;
    }
    return pitch;
}

inline void BusNode::chaseClips(NxLane* lane, long frame, int off) {
    const auto& events = lane ? lane->notes : notes;
    const size_t end = lane ? lane->pos : notePos;
    if (!heldEnabled()) {
        for (size_t i = 0; i < end; ++i) {
            const auto& e = events[i];
            if (e.on == 1 && e.len > 0 && plays(e) && e.frame + e.len > frame && (lane || !liveHeld[e.pitch & 127]))
                chaseNote(lane, e, frame, off);
        }
        return;
    }
    // Spend from the same allowance as live moves and every other lane before evaluating optional attacks.
    size_t start = end;
    while (start && events[start - 1].prefixEnd > frame && spendHeldWork()) --start;
    for (size_t i = start; i < end; ++i) {
        const auto& e = events[i];
        if (e.on == 1 && e.len > 0 && plays(e) && e.frame + e.len > frame && (lane || !liveHeld[e.pitch & 127]))
            chaseNote(lane, e, frame, off);
    }
}

inline void BusNode::chaseNote(NxLane* lane, const NoteEv& e, long frame, int off) {
    const auto& g = *magnetGraph;
    const auto epoch = lane ? lane->epoch : clipEpoch;
    auto& phrase = lane ? lane->phrase : clipPhrase;
    const int pitch = chasePitch(e, epoch, frame);
    if (pitch < 0) dropReplay(e, epoch, phrase);
    else if (lane) nxOn(*lane, off, e, e.frame + e.len - frame, g.sr, pitch);
    else nOnE(off, e, e.frame + e.len - frame, g.quantum, g.sr, true, pitch);
}

inline void BusNode::primeClipPhrase(const std::vector<NoteEv>& events, size_t end, ClipPhrase& phrase, uint64_t epoch) {
    if (!kmag.on || !magnetGraph || !end) return;
    const double sr = magnetGraph->sr;
    // Export has an isolated graph and can reconstruct the whole prefix.
    // Live jumps seed from a bounded suffix, even in a phrase without gaps.
    const size_t start = magnetGraph->fullClipReplay || end <= clipReplayLimit ? 0 : end - clipReplayLimit;
    magnet::Counts sounding{};
    for (size_t i = start; i < end; ++i) {
        const NoteEv& e = events[i];
        if (!plays(e)) continue;
        if (e.on == 1 && e.pairedPitch() && e.vel > 0) {
            e.replayPitch = magnetPitch(e.pitch, e.frame, clipTimeMs(e.frame, sr), true, phrase, &sounding,
                                        -1, magnet::Strength::Gentle, e.takePitch);
            e.replayed = epoch;
            e.replaySilent = true;
            ++sounding[e.replayPitch];
        } else if (e.on == 0 && e.attack >= start && e.attack < i) {
            const auto& attack = events[e.attack];
            if (attack.replayed == epoch) {
                --sounding[attack.replayPitch];
                attack.replaySilent = false;
            }
        }
    }
    phrase.silent = sounding;
    phrase.silentCount = 0;
    for (auto count : sounding) phrase.silentCount += count;
}

inline int BusNode::clipAttack(const NoteEv& e, uint64_t epoch, magnet::Counts& owners, ClipPhrase& phrase,
                               bool main, bool& retrigger, int preparedPitch, int sample) {
    if (!e.pairedPitch()) return e.pitch;
    // Keep mappings on expression lanes so a lane already playing survives enabling Key Magnet.
    // With correction off, a plain attack only joins ownership if that pitch was already shared.
    if (e.owned == epoch) return -1;
    dropReplay(e, epoch, phrase);
    e.plain = !kmag.on && main && !owners[e.pitch] && !fingerOwners[e.pitch] && !mappedLiveKey(e.pitch);
    e.adapts = false;
    int p = e.pitch;
    if (kmag.on && magnetGraph) {
        const auto choose = [&](const magnet::Counts& pitches) {
            return magnetPitch(e.pitch, e.frame, clipTimeMs(e.frame, magnetGraph->sr), true, phrase, &pitches, sample,
                               magnet::Strength::Gentle, e.takePitch);
        };
        if (preparedPitch >= 0 || (heldEnabled() && !spendHeldWork())) {
            if (preparedPitch >= 0) p = preparedPitch;
            e.adapts = magnetPitched && !magnetBypass && magnet::adaptsHeld(kmag.pull);
        } else {
            if (phrase.silentCount) {
                auto pitches = owners;
                for (size_t i = 0; i < pitches.size(); ++i) pitches[i] += phrase.silent[i];
                p = choose(pitches);
            } else p = choose(owners);
            e.adapts = magnetPitched && magnet::adaptsHeld(phrase.settings);
        }
    }
    e.heard = p;
    e.owned = epoch;
    e.adapts = e.adapts && e.vel > 0;
    e.keyed = false;
    if (e.adapts) phrase.addHeld(e);
    if (e.plain) return p;
    const bool held = owners[p]++ != 0;
    retrigger = held || (main && liveSounds(p));
    return p;
}

inline int BusNode::clipRelease(const NoteEv& attack, uint64_t epoch, magnet::Counts& owners, ClipPhrase& phrase, bool main) {
    if (!attack.pairedPitch()) return attack.pitch;
    dropReplay(attack, epoch, phrase);
    if (attack.owned != epoch) return -1;
    attack.owned = 0;
    if (phrase.stopped(attack)) return -1;
    phrase.removeHeld(attack);
    const int p = attack.heard;
    if (p < 0) return -1;
    if (attack.plain) return p;
    const bool last = --owners[p] == 0;
    return last && (!main || !liveSounds(p)) ? p : -1;
}

inline void BusNode::moveLiveHeld(const magnet::Source& source, int off, int Q, double sr, bool restoring) {
    for (size_t i = 0; i < liveKeyCount; ++i) {
        auto& key = liveKeys[i];
        if (!key.adapts || key.pedal || key.released || key.heard < 0 || key.start.at(heldBlock, off)) continue;
        if (kmag.pull.held != magnet::Held::Stop && !spendHeldWork()) break;
        int pitch = magnet::heldPitch(key.heard, source, kmag.pull);
        if (pitch == key.heard) continue;
        if (pitch >= 0 && !noteEditRoom()) pitch = -1;
        releaseVoice(key, off, Q, !restoring);
        key.heard = (int16_t)pitch;
        if (pitch < 0) continue;
        if (!restoring && !clipOwners[pitch] && !liveSounds(pitch)) nOn(off, pitch, key.velocity, -1, Q, sr);
        ++liveHeld[pitch];
        if (key.played != pitch) ++liveMapped[pitch];
        NOTE_TAP.magnet(tapId, key.played, pitch, 0, key.player);
    }

    for (auto& x : npLv) {
        if (!x.held || x.up || x.ch < 0 || !fingerAdapts[x.ch] || x.pitch < 0 || fingerStart[x.ch].at(heldBlock, off)) continue;
        if (kmag.pull.held != magnet::Held::Stop && !spendHeldWork()) break;
        int pitch = magnet::heldPitch(x.pitch, source, kmag.pull);
        if (pitch == x.pitch) continue;
        if (pitch >= 0 && !x.inst->noteEditRoom()) pitch = -1;
        x.inst->noteOff(off, x.pitch);
        NOTE_TAP.put(tapId, x.pitch, 0, 0);
        x.pitch = pitch;
        if (pitch >= 0) {
            x.inst->noteOn(off, pitch, fingerVelocity[x.ch]);
            NOTE_TAP.put(tapId, pitch, fingerVelocity[x.ch], 0);
        }
    }
    if (inst->fingers()) return;
    for (size_t ch = 0; ch < fingerAdapts.size(); ++ch) {
        const int old = npMainP[ch];
        if (old < 0 || leaderFingerUp[ch] || !fingerAdapts[ch] || !fingerOwners[old] || fingerStart[ch].at(heldBlock, off)) continue;
        if (kmag.pull.held != magnet::Held::Stop && !spendHeldWork()) break;
        int pitch = magnet::heldPitch(old, source, kmag.pull);
        if (pitch == old) continue;
        if (pitch >= 0 && !noteEditRoom()) pitch = -1;
        if (--fingerOwners[old] == 0 && !restoring && !clipOwners[old] && !liveHeld[old]) nOff(off, old, Q);
        npMainP[ch] = pitch >= 0 ? (int8_t)pitch : -2;
        if (pitch < 0) continue;
        if (!restoring && !clipOwners[pitch] && !liveSounds(pitch)) nOn(off, pitch, fingerVelocity[ch], -1, Q, sr);
        ++fingerOwners[pitch];
    }
}

inline void BusNode::moveClipHeld(ClipPhrase& phrase, magnet::Counts& owners, NxLane* lane,
                                 const magnet::Source& source, long frame, int off, int Q, double sr, bool replay) {
    if (!phrase.keyed) return;
    auto offPitch = [&](int p, int finger = 0) {
        if (lane) {
            lane->inst->noteOff(off, p);
            NOTE_TAP.put(tapId, p, 0, 0);
        } else if (!liveSounds(p)) {
            if (finger) inst->ctl(FingerCtl::of(finger - 1, FingerCtl::Off), 0, p);
            nOff(off, p, Q);
        }
    };
    if (kmag.pull.held == magnet::Held::Stop) {
        for (int p = 0; p < 128; ++p) if (phrase.held[p].count) {
            const int finger = phrase.held[p].head->finger;
            if ((owners[p] -= phrase.stop(p)) == 0) offPitch(p, finger);
        }
        return;
    }
    if (!heldWork && !magnetGraph->fullClipReplay) return;
    // Snapshot the heads so notes moved into another pitch are only considered once at this edge.
    std::array<const NoteEv*, 128> heads;
    for (int p = 0; p < 128; ++p) heads[p] = phrase.held[p].head;
    for (int old = 0; old < 128; ++old) if (heads[old]) {
        const int target = magnet::heldPitch(old, source, kmag.pull);
        if (target == old) continue;
        for (const NoteEv* e = heads[old]; e;) {
            if (!spendHeldWork()) return;
            const NoteEv& note = *e;
            e = note.heldNext;
            const int pitch = (lane ? lane->inst->noteEditRoom() : noteEditRoom()) ? target : -1;
            phrase.removeHeld(note);
            if (--owners[old] == 0) offPitch(old, note.finger);
            note.heard = pitch;
            if (pitch < 0) { note.adapts = false; continue; }
            phrase.addHeld(note);
            const long left = note.frame + note.len - frame;
            if (owners[pitch]++ == 0 && (lane || !liveSounds(pitch))) {
                if (lane) {
                    lane->inst->noteOn(off, pitch, note.vel, left);
                    NOTE_TAP.put(tapId, pitch, note.vel, left / sr);
                } else {
                    if (note.finger) inst->ctl(FingerCtl::of(note.finger - 1, FingerCtl::On), 0, pitch);
                    nOn(off, pitch, note.vel, left, Q, sr);
                }
            }
            if (!replay) NOTE_TAP.magnet(tapId, note.pitch, pitch, 0);
        }
    }
}

inline void BusNode::playNote(NxLane* lane, const NoteEv& e, int off, bool replay) {
    if (!plays(e)) return;
    const auto& g = *magnetGraph;
    if (e.on == 3) {
        const auto& events = lane ? lane->notes : notes;
        auto& phrase = lane ? lane->phrase : clipPhrase;
        if (e.attack < events.size() && events[e.attack].owned == (lane ? lane->epoch : clipEpoch))
            phrase.removeHeld(events[e.attack]);
        return;
    }
    if (replay && e.on == 2) return; // the note effects warm with notes only
    if (e.on == 2) (lane ? lane->inst : inst)->ctl(e.ctl, e.pitch, e.vel);
    else if (lane) {
        if (e.on) nxOn(*lane, off, e, e.len, g.sr);
        else nxOff(*lane, off, e);
    } else if (e.on) nOnE(off, e, e.len, g.quantum, g.sr, !replay, replay ? replayPitch(e, clipEpoch) : -1);
    else nOffE(off, e, g.quantum);
}

inline void BusNode::playNotes(NxLane* lane, long pos, int end) {
    const auto& events = lane ? lane->notes : notes;
    auto& cursor = lane ? lane->pos : notePos;
    while (cursor < events.size() && events[cursor].frame < pos + end) {
        const auto& note = events[cursor++];
        playNote(lane, note, (int)std::max(0L, note.frame - pos));
    }
}

// Walk only note events and harmony edges on the destination's sample clock.
// Releases at an edge go first. New attacks at that edge use its new harmony.
inline void BusNode::playHeld(NxLane* lane, long pos, int begin, int end, bool rolling,
                              bool clips, bool live, bool replay) {
    const auto& g = *magnetGraph;
    auto& phrase = lane ? lane->phrase : clipPhrase;
    auto& owners = lane ? lane->owners : clipOwners;
    const auto& events = lane ? lane->notes : notes;
    auto& cursor = lane ? lane->pos : notePos;
    for (int off = begin; off < end;) {
        const long frame = rolling ? std::max(0L, pos + off) : std::max(0L, pos);
        auto due = [&] { return clips && cursor < events.size() && events[cursor].frame <= pos + off; };
        while (due() && events[cursor].on != 1) playNote(lane, events[cursor++], off, replay);
        int next = end;
        const bool liveHeldNow = live && heldKeys();
        if (live && !liveHeldNow) heldHarmony = {};
        if (clips && !phrase.keyed) phrase.harmony = {};
        if (liveHeldNow || (clips && (phrase.keyed || due()))) {
            double beat, bpm;
            g.tempoAt(frame, beat, bpm);
            bool exact = true;
            const auto source = g.magnetSource(*this, beat, frame, rolling && (!partOn || cutN < 0 || off < cutN || !lowRest), off,
                                               &next, replay, round, &exact);
            if (!exact && !magnetBypass && kmag.pull.held == magnet::Held::Stop) {
                if (liveHeldNow) moveLiveHeld({}, off, g.quantum, g.sr);
                if (clips) moveClipHeld(phrase, owners, lane, {}, frame, off, g.quantum, g.sr, replay);
            }
            if (liveHeldNow && heldHarmony.changed(source) && !magnetBypass)
                moveLiveHeld(source, off, g.quantum, g.sr);
            if (clips && phrase.harmony.changed(source) && !magnetBypass && source.leader != -2)
                moveClipHeld(phrase, owners, lane, source, frame, off, g.quantum, g.sr, replay);
        }
        while (due()) playNote(lane, events[cursor++], off, replay);
        if (clips && cursor < events.size() && events[cursor].frame < pos + next)
            next = (int)(events[cursor].frame - pos);
        off = next;
    }
}

inline void BusNode::seedHeld(long frame, bool rolling, int off) {
    if (!heldEnabled() || heldHarmony.leader != -2 || !magnetGraph) return;
    double beat, bpm;
    magnetGraph->tempoAt(frame, beat, bpm);
    heldHarmony.changed(magnetGraph->magnetSource(*this, beat, frame, rolling, off, nullptr, false, round));
}

inline void BusNode::advanceHeld(long pos, bool rolling, bool rest, int end) {
    if (!heldEnabled() || instByp || heldCursor > end) return;
    while (rolling && nextPartSeam < partSeamCount && partSeams[nextPartSeam].sample <= end) {
        const auto& seam = partSeams[nextPartSeam++];
        if (heldCursor < seam.sample) {
            const bool before = seam.old != PART_LOST;
            playHeld(nullptr, before ? seam.old : pos, heldCursor, seam.sample, before, before, true);
        }
        magnetGraph->partSeam(*this, seam.old, seam.sample, seam.to, seam.chase, seam.round);
        heldCursor = seam.sample;
    }
    if (heldCursor < end) {
        const auto* pending = rolling && nextPartSeam < partSeamCount ? &partSeams[nextPartSeam] : nullptr;
        const bool moving = pending ? pending->old != PART_LOST : rolling;
        playHeld(nullptr, pending && moving ? pending->old : pos, heldCursor, end, moving,
                 pending ? moving : !rest, true);
    }
    heldCursor = end;
}

inline void BusNode::advanceLane(NxLane& x, long pos, int begin, int end) {
    if (heldEnabled()) playHeld(&x, pos, begin, end, true, true, false);
    else playNotes(&x, pos, end);
}

}  // namespace al
