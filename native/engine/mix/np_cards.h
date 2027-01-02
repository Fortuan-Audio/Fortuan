// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// More than one sound card at once (Settings > Audio > Several sound cards). The output that is open leads; every card in the list
// plays the same sound, kept in step with it (dsp/al_follow.h).
//
//   {"cmd":"cards","ms":0..500,"list":"[{\"uid\":...,\"ms\":0..500,\"db\":-60..0},...]"}: the cards beside the leader, each this much
//     later ("ms" outside: the leader). An empty list = the leader alone, and then its sound is not touched.
//   {"cmd":"cardstat"}: each card's state, how far its crystal is off, gaps
//   {"cmd":"cardline"[,"uid":input][,"ch":0..][,"db":-60..-6]}: a chirp from every card in turn; {"ev":"cardline","ok":b,"ms":[leader, cards...]}
//     says how much later each has to play so that all arrive together. "cardlinestop" ends it.
//
// Speakers (docs/native-ui/speaker-setups.md, stage 1): every output of every card can be a speaker of its own, with its share of the
// song's left and right, its level and its delay. With an empty list nothing here runs and each card plays left and right on its pair.
//   {"cmd":"speakers","list":"[{\"id\":..,\"uid\":card (\"\" = the leader),\"ch\":0..31,\"l\":-1..1,\"r\":-1..1,\"db\":-60..0,\"ms\":0..500},...]"}
//     up to 16. "top":-60..0 (left out: 0): nothing this speaker's output plays gets above it, test sounds too.
//     "lo", "hi": 0 or Hz: its output gets nothing below and above (dsp/al_band.h), test sounds neither. A card other than the leader has to stand in "cards". An output without a speaker is silent.
//   {"cmd":"speakerstat"}: each speaker: plays, or why not
//   {"cmd":"speakerfind","id":..[,"seconds":0..10][,"db":-60..-6]}: soft bursts of noise from this one, the others silent (0 seconds ends it)
//   {"cmd":"speakerline"[,"uid":input][,"ch":0..][,"db":-60..-6]}: a chirp from every speaker in turn;
//     {"ev":"speakerline","ok":b,"speakers":[{"id","at","level","ms","db"},...],"silent":id}: at = ms it arrives after the earliest and
//     level = dB below the loudest (both as the speakers are, their ms and db taken out), sign = -1 where the first push is a pull (a cable
//     the wrong way round, or a speaker built so), ms and db = what makes all arrive together and
//     equally loud. "cardlinestop" ends it.
//
// So that a card with a long way of its own is not late, the leader itself plays as much later as the slowest needs (leadFrames()):
// recordings and the playhead count it as the output's latency.
#pragma once
#include "../../dsp/al_lineup.h"
#include "../../dsp/al_band.h"
#include "np_speaker_eq.h"
#include "../../common/coreaudio.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace al {
namespace np {

struct Cards {
    static constexpr int MOST = 4;                                 // beside the leader
    static constexpr int SPEAKERS = 16, OUTS = 32, CAP = 16384, RING = 1 << 17;   // outputs of one card; frames of one callback; a card's own last second or so
    struct Want { std::string uid; double ms = 0, db = 0; };
    static constexpr int BUS = follow::Feed::MORE;                 // channels beside left and right: four pairs, one for each bus (stage 2, np_buses.h)
    struct Speaker { std::string id, uid; int ch = 0; double l = 1, r = 1, db = 0, ms = 0, top = 0, lo = 0, hi = 0, bus[BUS] = {}; int card = -1; std::string error; };   // bus: its share of each bus's left and right   // card: 0 the leader, 1.. cards[card - 1], -1 it does not play (error says why)
    struct SpeakerKey {
        std::string id, uid;
        int ch = -1;
        bool operator==(const SpeakerKey& b) const { return id == b.id && uid == b.uid && ch == b.ch; }
    };
    struct Profile { SpeakerKey key; std::vector<room::Bell> cuts; uint64_t revision = 0; };
    struct BassRoute { SpeakerKey from, to; double hz = 0; };
    struct Correction { std::vector<Profile> profiles; BassRoute bass; };
    Correction correction, previous;  // under m, with the layout
    bool canUndo = false, frozen = false;
    std::vector<std::string> undoIds;
    uint64_t revision = 0;
    struct Change { int64_t time; std::string reason; std::vector<std::string> ids; };
    std::vector<Change> changes;
    std::atomic<bool> calibrating{false};
    std::atomic<bool> songStopped{false}, sweeping{false};
    std::atomic<uint64_t> layout{0};   // odd while slots are being reassigned
    SpeakerKey key(const Speaker& s) const { return {s.id, s.card == 0 ? leaderUid : s.uid, s.ch}; }
    int speakersOn(int card, int channel) const {
        return (int)std::count_if(speakers.begin(), speakers.end(), [&](const Speaker& s) { return s.card == card && s.ch == channel; });
    }
    void change(const char* reason, const std::vector<std::string>& ids = {}) {
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        if (changes.size() >= 200) changes.erase(changes.begin());
        changes.push_back({std::chrono::duration_cast<std::chrono::milliseconds>(now).count(), reason, ids});
    }
    void apply(Correction next, const char* reason, const std::vector<std::string>& ids) {
        previous = std::move(correction);
        correction = std::move(next);
        canUndo = true;
        undoIds = ids;
        change(reason, ids);
        publishCorrection(layout.load());
    }
    void undo() {
        correction = std::move(previous);
        canUndo = false;
        change("undo last correction change", undoIds);
        undoIds.clear();
        publishCorrection(layout.load());
    }
    void sweep(int who) {   // the measurement worker; a new token even when measuring the same speaker again
        const uint64_t serial = (sweepMode.load() >> 8) + 1;
        sweepMode.store((serial << 8) | (uint64_t)(who + 1), std::memory_order_release);
    }
    // one card's outputs, on its own thread: each speaker of this card reads the card's sound `ms` earlier and takes its share
    struct Stage {
        using Eq = SpeakerEq<OUTS>;
        struct Mix {
            int ch = -1;
            double ms = 0;
            float gain = 0, top = 1;
            std::array<float, 2 + BUS> share{};
        };
        struct Plan {
            uint64_t layout = 0;
            int count = 0;
            std::array<Mix, SPEAKERS> mix;
            std::array<dsp::Band, OUTS> band;
            Eq::Plan correction;
        };
        // Routing and correction must reach the callback together. A published slot is owned by neither side.
        void publish(const Plan& plan) {
            plans[writer] = plan;
            writer = next.exchange(writer | Dirty, std::memory_order_acq_rel) & ~Dirty;
        }
        std::atomic<bool> ready{false};
        void make(bool ring) {                                     // the command thread, before the first speaker; never taken away again
            if (ready.load()) return;
            buf.assign((size_t)(OUTS + 2) * CAP, 0.f);             // after the outputs: silence, then the destination's bass input
            if (ring) { hl.assign((size_t)RING, 0.f); hr.assign((size_t)RING, 0.f); hw.assign((size_t)RING, -1); wh.assign((size_t)CAP, -1); }
            ready.store(true, std::memory_order_release);
        }
        void makeBus() {                                           // the same for the buses' channels on a card that follows
            if (busReady.load() || hl.empty()) return;
            for (auto& v : hx) v.assign((size_t)RING, 0.f);
            xb.assign((size_t)BUS * CAP, 0.f); for (int c = 0; c < BUS; c++) xp[c] = xb.data() + (size_t)c * CAP;
            busReady.store(true, std::memory_order_release);
        }
        std::atomic<bool> busReady{false}; float* xp[BUS] = {};
        const float* channel(int c, int all, int n) {              // after run(), for each output of the device
            if (!ready.load(std::memory_order_relaxed) || n > CAP) return nullptr;
            chans = std::min(all, (int)OUTS);
            return fresh && n == frames && c < OUTS ? row(c) : row(OUTS);
        }
        void keep(const float* L, const float* R, int n, int nx) {
            for (int i = 0; i < n; i++) { const size_t k = (size_t)((at + i) & (RING - 1)); hl[k] = L[i]; hr[k] = R[i]; hw[k] = wh[(size_t)i]; }
            for (int c = 0; c < nx; c++) for (int i = 0; i < n; i++) hx[c][(size_t)((at + i) & (RING - 1))] = xp[c][i];
        }
        int64_t past(int i, int64_t back, float* v, int nx) const {   // the card's own sound `back` samples before sample i of this block
            if (back < 0 || back > RING - CAP) { for (int c = 0; c < 2 + nx; c++) v[c] = 0; return -1; }
            const size_t k = (size_t)((at + i - back) & (RING - 1)); v[0] = hl[k]; v[1] = hr[k]; for (int c = 0; c < nx; c++) v[2 + c] = hx[c][k]; return hw[k];
        }
        // read(i, back, v, nx): the sound `back` samples before sample i (left, right, then nx bus channels), and which sample of the
        // content it is (-1: none)
        template <class Read> void run(const Cards& A, int me, int n, double rate, double base, int nx, Read&& read, bool leaderSweep = false) {
            frames = n; fresh = false; if (!ready.load(std::memory_order_acquire) || n > CAP) return;
            for (int c = 0; c < chans; c++) std::memset(row(c), 0, sizeof(float) * (size_t)n);
            if (next.load(std::memory_order_acquire) & Dirty)
                reader = next.exchange(reader, std::memory_order_acq_rel) & ~Dirty;
            const Plan& p = plans[reader];
            const bool sweeping = me == 0 ? leaderSweep : A.sweeping.load(std::memory_order_acquire);
            const uint64_t mode = sweeping ? A.sweepMode.load(std::memory_order_acquire) : 0;
            const int measured = (int)(mode & 255) - 1;
            const int64_t first = sweeping && mode == A.sweepStarted.load(std::memory_order_acquire) ? A.sweepFirst.load(std::memory_order_relaxed) : -1;
            const int64_t probeEnd = A.sweepEnd.load(std::memory_order_acquire);
            const bool line = A.lineSp.load(std::memory_order_relaxed);
            const int found = clock() < A.findUntil.load(std::memory_order_relaxed) ? A.findWho.load(std::memory_order_relaxed) : -1; const float tone = A.findLevel.load(std::memory_order_relaxed);
            const float ease = (float)std::min(1.0, 700 / rate); const double fadeStep = 1 / (.02 * rate); const int64_t period = (int64_t)(.4 * rate), sounds = (int64_t)(.12 * rate);
            const bool hardBypass = sweeping || line || p.correction.rate != rate;
            const bool bypass = found >= 0 || A.dry.load(std::memory_order_relaxed);
            const auto route = eq.prepare(p.correction, rate, hardBypass, bypass);
            const Mix* source = nullptr;
            if (route.from >= 0) for (int k = 0; k < p.count; ++k)
                if (p.mix[(size_t)k].ch == route.from) source = &p.mix[(size_t)k];
            float* aligned = source ? row(OUTS + 1) : nullptr;
            for (int k = 0; k < SPEAKERS; ++k) {
                const Mix& s = p.mix[(size_t)k]; Tap& t = tap[k]; const int ch = s.ch;
                if (ch < 0) { t.ch = -1; continue; }
                if (sweeping) {
                    if (k == measured && first >= 0) {
                        float* out = row(ch); float v[2];
                        for (int i = 0; i < n; ++i) {
                            const int64_t p = read(i, (int64_t)base, v, 0);
                            if (p >= first) out[i] = v[0];
                        }
                    }
                    continue;
                }
                const double D = std::round(base + s.ms * rate / 1000);
                if (t.ch != ch) { t.ch = ch; t.from = t.to = D; t.mix = 0; t.g = 0; t.beat = 0; }
                if (std::fabs(D - t.to) > .5 && t.mix <= 0) { t.from = t.to; t.to = D; t.mix = 1; }   // another delay: 20 ms from one into the other
                const float want = found >= 0 ? 0.f : s.gain;
                const int turn = line ? A.turn[k].load(std::memory_order_relaxed) : -1;
                float* o = row(ch);
                const bool receivesBass = aligned && ch == route.to;
                float in[2 + BUS]; int more = 0;
                for (int c = 0; c < nx; ++c)
                    if (s.share[2 + c] != 0 || (receivesBass && source->share[2 + c] != 0)) more = c + 1;
                auto mixOf = [&](const Mix& settings) {
                    float v = 0;
                    for (int c = 0; c < 2 + more; c++) v += settings.share[(size_t)c] * in[c];
                    return v;
                };
                auto readMix = [&](int i, double back, float& bassIn) {
                    const int64_t pos = read(i, (int64_t)back, in, more);
                    if (pos >= 0 && pos < probeEnd) return 0.f;  // leave the queued probe out of resumed playback
                    if (line) return A.heard(pos, turn) ? in[0] : 0.f;
                    if (receivesBass) bassIn = mixOf(*source);
                    return mixOf(s);
                };
                for (int i = 0; i < n; i++) {
                    float bassIn = 0, oldBass = 0;
                    float v = readMix(i, t.to, bassIn);
                    if (t.mix > 0) {
                        const float u = readMix(i, t.from, oldBass), m = (float)t.mix;
                        v += (u - v) * m;
                        if (receivesBass) bassIn += (oldBass - bassIn) * m;
                        t.mix -= fadeStep;
                    }
                    t.g += (want - t.g) * ease; if (std::fabs(want - t.g) < 1e-6f) t.g = want;
                    o[i] += v * t.g;
                    if (receivesBass) aligned[i] = bassIn * t.g;  // source share at this output's delay and gain
                }
                if (found != k) t.beat = 0;
            }
            if (sweeping && (p.layout != A.layout.load(std::memory_order_acquire) ||
                             p.layout != A.sweepLayout.load(std::memory_order_relaxed) ||
                             mode != A.sweepMode.load(std::memory_order_acquire))) {
                for (int c = 0; c < chans; ++c) std::fill_n(row(c), n, 0.f);
            }
            if (!hardBypass)
                eq.process(p.correction, [&](int c) { return row(c); }, aligned, n, bypass, A.ceiling.load(std::memory_order_relaxed));
            if (!sweeping && found >= 0 && found < p.count && p.mix[(size_t)found].ch >= 0) {
                Tap& t = tap[found]; float* o = row(p.mix[(size_t)found].ch);
                for (int i = 0; i < n; ++i) {                     // the locator stays on its output, outside correction
                    t.rnd = t.rnd * 1664525u + 1013904223u; t.lp += ((float)((t.rnd >> 8) & 0xffff) / 32768.f - 1 - t.lp) * .25f;
                    const int64_t q = t.beat++ % period; if (q < sounds) { const float e = std::sin(3.14159265f * (float)q / (float)sounds); o[i] += t.lp * e * e * tone * 3; }
                }
            }
            for (int c = 0; c < std::min(chans, (int)OUTS); c++) way[c].run(row(c), n, p.band[(size_t)c], rate);
            // no output above its limit, whatever was added up on it. Below it not one sample is touched: down at once, back up in a third of a second
            float top[OUTS]; for (float& t : top) t = 1;
            for (const Mix& s : p.mix) if (s.ch >= 0 && s.ch < OUTS) top[s.ch] = std::min(top[s.ch], s.top);
            const float back = (float)(1 - std::exp(-1 / (.33 * rate)));
            for (int c = 0; c < std::min(chans, (int)OUTS); c++) {
                float* o = row(c); float& g = held[c]; const float t = top[c];
                for (int i = 0; i < n; i++) {
                    const float a = std::fabs(o[i]);
                    if (!(a < 1e6f)) { o[i] = 0; continue; }       // not a number: silence
                    if (a * g > t) g = t / a; else if (g < 1) { g += (1 - g) * back; if (g > .9999f) g = 1; if (a * g > t) g = t / a; }
                    if (g < 1) o[i] *= g;
                }
            }
            fresh = true;
        }
        std::vector<int64_t> wh; int64_t at = RING; bool fresh = false;   // wh: which sample of the content each sample of this block is
    private:
        Eq eq;
        dsp::BandPass way[OUTS];
        static constexpr int Dirty = 4;
        std::array<Plan, 3> plans;
        std::atomic<int> next{1};
        int writer = 2, reader = 0;
        float* row(int c) { return buf.data() + (size_t)c * CAP; }
        struct Tap { double from = 0, to = 0, mix = 0; float g = 0, lp = 0; int ch = -1; uint32_t rnd = 22222; int64_t beat = 0; } tap[SPEAKERS];
        struct Held { float g = 1; operator float&() { return g; } } held[OUTS];   // each output's limiter: how far it is turned down
        std::vector<float> buf, hl, hr, hx[BUS], xb; std::vector<int64_t> hw; int frames = 0, chans = OUTS;
    };
    struct Card {
        Cards* all = nullptr; int index = 0, outs = 0; Want want; uint32_t dev = 0; bool open = false; std::string error; double latency = 0, block = 0, rate = 0;
        OutputStream stream; follow::Follower follow; Stage stage;
        static void render(void* u, float** out, int, int n) {
            Card& c = *(Card*)u; const Cards& A = *c.all;
            if (Stage& S = c.stage; A.spN.load(std::memory_order_relaxed) > 0 && S.ready.load(std::memory_order_acquire) && n <= CAP) {   // speakers: each output its share
                std::fill(S.wh.begin(), S.wh.begin() + n, (int64_t)-1);
                const int nx = S.busReady.load(std::memory_order_acquire) ? A.feed.nx.load(std::memory_order_acquire) : 0;
                for (int k = 0; k < nx; k++) std::memset(S.xp[k], 0, sizeof(float) * (size_t)n);
                c.follow.pull(A.feed, out[0], out[1], n, clock(), c.rate, [](int64_t) { return true; }, S.wh.data(), S.xp, nx);
                S.keep(out[0], out[1], n, nx);
                S.run(A, c.index + 1, n, c.rate, 0, nx, [&](int i, int64_t back, float* v, int m) { return S.past(i, back, v, m); });
                S.at += n; return;
            }
            c.stage.fresh = false;
            c.follow.pull(A.feed, out[0], out[1], n, clock(), c.rate, [&](int64_t p) { return A.heard(p, c.index + 1); });
        }
        static const float* channel(void* u, int ch, int chans, int n) { Card& c = *(Card*)u; return c.all->spN.load(std::memory_order_relaxed) > 0 ? c.stage.channel(ch, chans, n) : nullptr; }
    };
    static double clock() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    static double latencyOf(const DeviceInfo& d) { return d.rate > 0 ? d.way() / d.rate : 0; }

    // ---- the command thread
    // every card in its place again: a new list, or a device that came, went or changed (cards that run as they should go on)
    void set(const std::vector<Want>& v, double leaderMs, uint32_t leader) {
        std::lock_guard<std::mutex> g(m); ms = leaderMs;
        std::vector<std::unique_ptr<Card>> keep;
        for (const Want& w : v) {
            std::unique_ptr<Card> c;
            for (auto& o : cards) if (o && o->want.uid == w.uid) { c = std::move(o); break; }
            if (!c) c = std::make_unique<Card>();
            c->want = w; keep.push_back(std::move(c));
        }
        for (auto& o : cards) if (o) o->stream.stop();
        cards = std::move(keep); placeAll(leader);
    }
    void place(uint32_t leader) { std::lock_guard<std::mutex> g(m); if (!cards.empty()) placeAll(leader); else resolve(leader); }   // the leader opened, closed (0) or has another buffer
    void close(uint32_t leader = 0) { std::lock_guard<std::mutex> g(m); for (auto& c : cards) c->stream.stop(); cards.clear(); on = false; delay = 0; extra = 0; resolve(leader); }
    // every speaker's card, output, share, level and delay (an empty list: no speakers, each card plays left and right again)
    void setSpeakers(const std::vector<Speaker>& v, uint32_t leader) {
        std::lock_guard<std::mutex> g(m); speakers = v; findUntil = 0;
        if (!v.empty()) { lead.make(false); for (auto& c : cards) { c->stage.make(true); if (feed.nx.load()) c->stage.makeBus(); } }
        resolve(leader);
    }
    // buses (np_buses.h): room for their channels on the way to every card; once, not on a sound thread
    void buses() { std::lock_guard<std::mutex> g(m); feed.more(); for (auto& c : cards) c->stage.makeBus(); }
    void find(int who, double seconds, double level) { findWho = who; findLevel = (float)level; findUntil = seconds > 0 ? clock() + seconds : 0; }
    std::vector<Speaker> speakers;                                  // m
    DeviceInfo (*info)(uint32_t) = deviceInfo;                      // the leader's rate and delays as the engine counts them (upsampling, thalamus/parts/upsample.inc)
    // ---- the leader's thread
    void begin(bool withoutCorrection = false, float top = 1.f) {
        lead.fresh = false;
        dry.store(withoutCorrection, std::memory_order_relaxed);
        ceiling.store(std::clamp(top, 0.f, 1.f), std::memory_order_relaxed);
    }                           // first thing in its callback: one that does not come to run() is silent
    const float* channel(int ch, int chans, int n) { return spN.load(std::memory_order_relaxed) > 0 ? lead.channel(ch, chans, n) : nullptr; }
    bool speaks() const { return on.load(std::memory_order_relaxed) || spN.load(std::memory_order_relaxed) > 0; }   // other cards, or speakers of their own
    double leadFrames() const { return extra.load(std::memory_order_relaxed); }
    std::mutex m; std::vector<std::unique_ptr<Card>> cards; double ms = 0;   // m: the list
private:
    void placeAll(uint32_t leader) {
        if (!leader) { for (auto& c : cards) { c->stream.stop(); c->open = false; c->error = "no output is open"; } on = false; delay = 0; extra = 0; resolve(0); return; }
        const DeviceInfo L = info(leader); const double lead = latencyOf(L); double wait = 0; bool any = false, asio = L.transport == "ASIO";   // asio: one ASIO driver runs at a time, and the leader comes first
        for (size_t i = 0; i < cards.size(); i++) {
            Card& c = *cards[i]; c.all = this; const uint32_t dev = deviceByUid(c.want.uid); const DeviceInfo d = dev ? deviceInfo(dev) : DeviceInfo();
            const bool second = dev && dev != leader && asio && d.transport == "ASIO", can = dev && dev != leader && d.outChannels > 0 && d.rate > 0 && !second;
            asio = asio || (can && d.transport == "ASIO");
            if (c.open && (!can || dev != c.dev || d.rate != c.rate || c.index != (int)i || !c.stream.running)) { c.stream.stop(); c.open = false; }
            c.index = (int)i; c.error = can ? "" : dev && dev == leader ? "it leads already" : second ? "one ASIO card plays at a time: choose this one without ASIO" : dev ? "it has no outputs" : "not connected"; c.dev = dev;
            if (!can) { c.follow.state = follow::Follower::waiting; continue; }
            c.rate = d.rate; c.outs = d.outChannels; c.latency = latencyOf(d); c.block = d.buffer / d.rate; c.follow.gain = (float)std::pow(10.0, c.want.db / 20);
            wait = std::max(wait, c.block + .008 + c.latency - lead - c.want.ms / 1000); any = true;   // .008: a callback that comes early, the reader's reach
        }
        delay.store(any ? wait + ms / 1000 : 0); extra.store(any ? (wait + ms / 1000) * L.rate : 0);
        for (auto& p : cards) {
            Card& c = *p; if (!c.error.empty()) continue;
            c.follow.lag = wait + c.want.ms / 1000 + lead - c.latency;
        }
        on.store(any);
        for (auto& p : cards) if (Card& c = *p; c.error.empty() && !c.open) { c.follow.state = follow::Follower::waiting; if (!speakers.empty()) { c.stage.make(true); if (feed.nx.load()) c.stage.makeBus(); } c.stream.web = false; c.stream.each = Card::channel; c.open = c.stream.start(c.dev, Card::render, &c, c.error); if (!c.open && c.error.empty()) c.error = "it did not open"; }
        resolve(leader, &L);
    }
    // which card and output each speaker is, for the cards' threads
    void resolve(uint32_t leader, const DeviceInfo* known = nullptr) {
        if (speakers.empty() && spN.load() == 0) return;
        layout.fetch_add(1, std::memory_order_acq_rel);
        const DeviceInfo L = known ? *known : leader ? info(leader) : DeviceInfo();
        leaderUid = L.uid;
        leaderRate = L.rate;
        for (Speaker& s : speakers) {
            s.card = -1; s.error.clear(); int outs = 0;
            if (!leader) s.error = "no output is open";
            else if (s.uid.empty() || s.uid == L.uid) { s.card = 0; outs = L.outChannels; }
            else {
                for (size_t i = 0; i < cards.size() && s.card < 0 && s.error.empty(); i++) if (cards[i]->want.uid == s.uid) { if (cards[i]->error.empty()) { s.card = (int)i + 1; outs = cards[i]->outs; } else s.error = cards[i]->error; }
                if (s.card < 0 && s.error.empty()) s.error = "its card is not switched on";
            }
            if (s.card >= 0 && s.ch >= std::min(outs, (int)OUTS)) { s.card = -1; s.error = "its card has no such output"; }
        }
        // a bus none of whose speakers plays goes back into left and right: what was sent there is still heard
        for (int b = 0; b < BUS / 2; b++) { bool any = false; for (const Speaker& s : speakers) any = any || (s.card >= 0 && (s.bus[2 * b] != 0 || s.bus[2 * b + 1] != 0)); home[b].store(any, std::memory_order_relaxed); }
        const uint64_t version = layout.load(std::memory_order_relaxed) + 1;
        publishCorrection(version);
        spN.store((int)std::min(speakers.size(), (size_t)SPEAKERS), std::memory_order_release);
        layout.store(version, std::memory_order_release);
    }
    void publishCorrection(uint64_t version) {
        auto publish = [&](Stage& stage, int card, double rate) {
            Stage::Plan setup;
            setup.layout = version;
            setup.count = (int)std::min(speakers.size(), (size_t)SPEAKERS);
            auto& plan = setup.correction;
            plan.rate = rate;
            for (int k = 0; k < setup.count; ++k) {
                const Speaker& s = speakers[(size_t)k];
                if (s.card != card) continue;
                auto& mix = setup.mix[(size_t)k];
                mix.ch = s.ch;
                mix.ms = s.ms;
                mix.gain = (float)std::pow(10.0, s.db / 20);
                mix.top = (float)std::pow(10.0, s.top / 20);
                mix.share[0] = (float)s.l;
                mix.share[1] = (float)s.r;
                for (int c = 0; c < BUS; ++c) mix.share[2 + c] = (float)s.bus[c];
                setup.band[(size_t)s.ch] = setup.band[(size_t)s.ch].both({s.lo, s.hi});
                if (speakersOn(card, s.ch) != 1) continue;
                const SpeakerKey target = key(s);
                auto& out = plan.out[(size_t)s.ch];
                out.owner = (uint64_t)(std::hash<std::string>{}(target.id) ^ (std::hash<std::string>{}(target.uid) << 1)) | 1;
                for (const Profile& p : correction.profiles) if (p.key == target) {
                    out.revision = p.revision;
                    for (const auto& b : p.cuts) if (rate > 0 && b.hz < room::topHz(rate))
                        out.bell[(size_t)out.count++] = dsp::Biquad::trueBell(b.hz, b.q, b.db, rate);
                    plan.cuts = plan.cuts || out.count > 0;
                    break;
                }
            }
            const auto& bass = correction.bass;
            if (bass.hz > 0 && rate > 0) {
                for (const Speaker& s : speakers) if (s.card == card && speakersOn(card, s.ch) == 1) {
                    if (key(s) == bass.from) plan.from = s.ch;
                    if (key(s) == bass.to) plan.to = s.ch;
                }
                if (plan.from >= 0 && plan.to >= 0) {
                    plan.hz = bass.hz;
                    plan.low = dsp::Biquad::lowpass(bass.hz, 0.70710678, rate);
                } else plan.from = plan.to = -1;
            }
            stage.publish(setup);
        };
        publish(lead, 0, leaderRate);
        for (auto& c : cards) publish(c->stage, c->index + 1, c->rate);
    }
public:
    // ---- the leader's thread, at the very end of its render
    // X (may be null): the buses' channels of this block (BUS of them)
    void run(float* L, float* R, int n, double rate, float* const* X = nullptr, bool sweeping = false) {
        if (sweeping) X = nullptr;
        if (X) for (int b = 0; b < BUS / 2; b++) if (!home[b].load(std::memory_order_relaxed)) {   // a bus without a speaker: back into left and right
            float* xl = X[2 * b]; float* xr = X[2 * b + 1];
            for (int i = 0; i < n; i++) { L[i] = std::max(-1.f, std::min(1.f, L[i] + xl[i])); R[i] = std::max(-1.f, std::min(1.f, R[i] + xr[i])); xl[i] = xr[i] = 0; }
        }
        const double D = delay.load(std::memory_order_relaxed); const bool now = on.load(std::memory_order_relaxed), sp = spN.load(std::memory_order_relaxed) > 0;
        if (!now && cur == 0 && mixed <= 0 && !sp) { was = false; return; }
        if (!was) { was = true; from = to = 0; }
        if (line.load(std::memory_order_acquire)) {                // lining up: only the chirps
            const int64_t w = feed.end.load(std::memory_order_relaxed); if (base < 0) base = begun.load() ? w : -1;
            for (int i = 0; i < n; i++) { float v = 0; if (base >= 0) { const int64_t p = w + i - base, k = p / slot, q = p % slot; if (p >= 0 && k < slots && q < (int64_t)sound.size()) v = sound[(size_t)q]; } L[i] = R[i] = v; }
            baseOut.store(base, std::memory_order_release);
        }
        if (sweeping) {
            sweepEnd.store(feed.end.load(std::memory_order_relaxed) + n, std::memory_order_release);
            const uint64_t mode = sweepMode.load(std::memory_order_acquire);
            if (mode != sweepStarted.load(std::memory_order_relaxed)) {
                sweepFirst.store(feed.end.load(std::memory_order_relaxed), std::memory_order_relaxed);
                sweepStarted.store(mode, std::memory_order_release);
            }
        }
        feed.push(L, R, n, clock(), rate, line.load(std::memory_order_relaxed) ? nullptr : X);
        const double want = now ? D * rate : 0;
        if (std::fabs(want - to) > .5 && mixed <= 0) { from = to; to = std::round(want); mixed = 1; }
        cur = to; const int64_t w = feed.end.load(std::memory_order_relaxed) - n;
        for (int i = 0; i < n; i++) {
            const int64_t a = w + i - (int64_t)to, b = w + i - (int64_t)from; const bool h = heard(a, 0); float x = a >= 0 && h ? feed.left(a) : 0, y = a >= 0 && h ? feed.right(a) : 0;
            if (mixed > 0) { const float m = (float)mixed; x += ((b >= 0 ? feed.left(b) : 0) - x) * m; y += ((b >= 0 ? feed.right(b) : 0) - y) * m; mixed -= 1 / (.02 * rate); }
            L[i] = x; R[i] = y;
        }
        if (sp) lead.run(*this, 0, n, rate, to, feed.nx.load(std::memory_order_relaxed), [&](int i, int64_t back, float* v, int m) -> int64_t {   // the leader's own speakers, each from its output
            const int64_t a = w + i - back; if (a < 0 || back > follow::Feed::SIZE - CAP) { for (int c = 0; c < 2 + m; c++) v[c] = 0; return -1; }
            v[0] = feed.left(a); v[1] = feed.right(a); for (int c = 0; c < m; c++) v[2 + c] = feed.extra(c, a); return a;
        }, sweeping);
    }
    bool fed() const { return on.load(std::memory_order_relaxed) || line.load(std::memory_order_relaxed) || listen.load(std::memory_order_relaxed) || calibrating.load(std::memory_order_relaxed) || (findUntil.load(std::memory_order_relaxed) > 0 && clock() < findUntil.load(std::memory_order_relaxed)); }   // it needs every block of the leader (rest.inc)
    bool heard(int64_t p, int who) const {                         // who: 0 = the leader
        if (p >= 0 && p < sweepEnd.load(std::memory_order_relaxed)) return false;
        if (!line.load(std::memory_order_relaxed)) return true;
        const int64_t b = baseOut.load(std::memory_order_acquire); if (b < 0 || p < b) return false;
        const int64_t k = (p - b) / slot; return k < slots && (int)(k % (slots - 1)) == who;
    }

    // ---- lining up. arm() on the command thread with the streams open; in() on the input's
    void arm(double outRate, double inRate, int inCh, double level) { bands.clear(); armFor((int)cards.size() + 1, outRate, inRate, inCh, level, false); }
    int armSpeakers(double outRate, double inRate, int inCh, double level) {   // every speaker that plays, in the list's order; how many
        int n = 0; { std::lock_guard<std::mutex> g(m); bands.clear(); for (const Speaker& s : speakers) if (s.card >= 0) bands.push_back({s.lo, s.hi});
            for (size_t k = 0; k < (size_t)SPEAKERS; k++) turn[k].store(k < speakers.size() && speakers[k].card >= 0 ? n++ : -1); }
        if (n > 0) armFor(n, outRate, inRate, inCh, level, true);
        return n;
    }
    void armFor(int n, double outRate, double inRate, int inCh, double level, bool each) {
        disarm(); lineSp.store(each); slots = n + 1; slot = (int64_t)(follow::kSlot * outRate); sound = follow::chirp(outRate, level);
        iRate = inRate; ch = std::max(0, inCh); heardIn.assign((size_t)((slots * follow::kSlot + .3) * inRate), 0.f); iPos = 0; base = -1; baseOut = -1; begun = false; finished = false;
        line.store(true, std::memory_order_release); listen.store(true);
    }
    void disarm() { listen = false; line = false; while (busy.load()) std::this_thread::yield(); std::this_thread::sleep_for(std::chrono::milliseconds(60)); lineSp = false; }   // the leader's block that saw it has ended
    bool lining() const { return listen.load(std::memory_order_relaxed); }
    bool done() const { return finished.load(std::memory_order_acquire); }
    double seconds() const { return slots * follow::kSlot + .3; }
    void in(const float* const* x, int channels, int n) {
        if (!lining()) return;
        busy = true;
        if (listen.load()) {
            begun = true; const float* a = channels > 0 ? x[std::min(ch, channels - 1)] : nullptr;
            for (int i = 0; a && i < n && iPos < heardIn.size(); i++) heardIn[iPos++] = a[i];
            if (iPos >= heardIn.size()) finished.store(true, std::memory_order_release);
        }
        busy = false;
    }
    std::vector<double> measure(int* which, std::vector<double>* db = nullptr, std::vector<int>* sign = nullptr) const { return follow::lineUp(heardIn, iRate, slots - 1, which, db, sign, bands); }   // after disarm()
    std::atomic<bool> cancel{false}, working{false};
    std::atomic<uint64_t> sweepLayout{0};

private:
    friend struct Card; friend struct Stage;
    std::string leaderUid;
    std::vector<dsp::Band> bands;                                  // while lining up: each speaker's part, in turn
    double leaderRate = 0;
    std::atomic<uint64_t> sweepMode{0}, sweepStarted{0};
    std::atomic<int64_t> sweepFirst{-1}, sweepEnd{0};
    std::atomic<bool> dry{false};
    std::atomic<float> ceiling{1.f};
    follow::Feed feed; Stage lead;
    std::atomic<int> turn[SPEAKERS] = {};
    std::atomic<bool> home[BUS / 2] = {}; std::atomic<int> spN{0}, findWho{-1}; std::atomic<bool> lineSp{false}; std::atomic<double> findUntil{0}; std::atomic<float> findLevel{.1f};
    std::atomic<bool> on{false}, line{false}, listen{false}, begun{false}, finished{false}, busy{false}; std::atomic<double> delay{0}, extra{0};
    std::atomic<int64_t> baseOut{-1};
    bool was = false; double from = 0, to = 0, cur = 0, mixed = 0; int64_t base = -1;   // the leader's thread
    std::vector<float> sound, heardIn; int64_t slot = 96000; int slots = 2, ch = 0; double iRate = 48000; size_t iPos = 0;
};

}  // namespace np
}  // namespace al
