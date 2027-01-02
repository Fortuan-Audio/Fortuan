// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone (task NUI1).
// task NB launch (alengine 0.56): the waiting clips of the nodes this thread renders, before the quantum at frame P.
// mode 0: every node (one path); 1: the device's thread on the two paths (its live nodes); 2: the playback thread (live: its mask)
static void applyClips(BusGraph* g, long long P, int mode, const uint8_t* live) {
    if (E.clipPend.load(std::memory_order_acquire) == 0) return;
    std::unique_lock<std::mutex> l(E.clipM, std::try_to_lock);
    if (!l.owns_lock()) return;
    int pend = 0;
    for (auto& up : E.clipQ) {
        Eng::ClipSwap& c = *up; if (c.state) continue;
        if (!g || c.gen != E.gen || c.node < 0 || c.node >= (int)g->nodes.size()) { c.state = 2; E.clipDropped++; continue; }
        const bool mine = mode == 0 ? true : mode == 1 ? (cbOwns(c.node) && c.node != E.cuK) : !(live && live[c.node]);   // a node catching up (H26 step 3) waits
        if (!mine) { pend++; continue; }
        // task SPB (22 Dec 2026): the new list starts at 'at', so the old one plays on until the quantum that holds it (before, a clip
        // launched for the next bar silenced the track until then). A point past the loop's end never comes: at once, as before.
        const long long lb = E.loopB.load(std::memory_order_relaxed), la = E.loopA.load(std::memory_order_relaxed);
        const long long at = g->placeOf(c.node, (long)P) + std::max(0, g->nodes[c.node].partOn ? g->nodes[c.node].cutN : 0);   // reduced latency: the track's own song runs a little behind
        if (c.at >= at + g->quantum && !(la >= 0 && lb > la && P < lb && c.at >= lb)) { pend++; continue; }
        if (!c.frz) g->frzThaw(c.node, true, E.playing.load());   // background freeze: other clips than the recorded ones
        auto& node = g->nodes[c.node];
        if (c.hasNotes) {
            std::swap(node.leaderClips, c.leaderClips);
            std::swap(node.clipControls, c.clipControls);
            for (size_t follower : node.heldIndexFollowers) g->nodes[follower].heldIndexValid = false;
        }
        const int ended = BusGraph::swapClips(node, c.hasNotes ? &c.notes : nullptr, c.hasAc ? &c.ac : nullptr, (long)at, g->quantum, g->sr, c.hasNotes ? &c.cenv : nullptr, c.at, E.playing.load());
        if (c.at >= 0 && P > c.at) E.clipLate++;
        E.clipEnded += (uint64_t)ended; E.clipApplied++; c.state = 1;
    }
    E.clipPend.store(pend, std::memory_order_release);
}
// the command: read the track's clips (command thread), queue them; done and dropped swaps are freed here
static void bounceYield();   // parts/bounce.inc
// a track's new clips for the swap, from a scene's node; not empty: why it cannot be swapped (the graph has to be made again)
static std::string clipsRead(BusGraph* g, int k, const JValue& v, const std::string& dir, Eng::ClipSwap& c) {
    const BusNode& nd = g->nodes[(size_t)k]; std::string err; c.node = k;
    if (!nd.nx.empty()) return "the track plays slides or pressure lanes";
    if (nd.instCfg()["preset"].str() == "thrt") {   // words are sung from a score that is part of the instrument (instruments/vox.h)
        bool words = nd.instCfg()["vs"].t == JValue::Array; for (auto& cl : v["clips"].a) for (auto& n : cl["notes"].a) words = words || n["ly"]["ph"].t == JValue::String;
        if (words) return "the track sings words";
    }
    const double fpb = g->sr * 60.0 / g->ctx.lineBpm();
    if (v["clips"].t == JValue::Array) {
        if (!nd.heldIndexFollowers.empty()) return "a Key Magnet follower uses these clips";
        if (!nd.inst) return "the track has no instrument here";
        std::vector<SceneNpX> npX;
        const bool plugs = nd.inst->fingers();
        sceneClipNotes(v["clips"], fpb, !nd.noteBus, c.notes, &npX, &c.cenv, g->sr, plugs || !nd.slide.k.empty() || v["slide"].t == JValue::Object);   // task NB 1.25
        if (plugs) scenePlugFingers(npX, c.notes);
        if (!npX.empty()) return "the clips have slides or pressure";
        BusGraph::sortNotes(c.notes); c.hasNotes = true;
        c.clipControls.prepare(c.notes);
        c.leaderClips.add(c.notes);
        c.leaderClips.prepare();
    }
    if (v["aclips"].t == JValue::Array) {
        if (nd.hasSrc) return "the track is not an audio clip track here";
        if (nd.ara) return "the track's clips play through an ARA plug-in (send the project again)";   // task ARA stage 2
        SceneOpts o; o.lenient = false; o.sr = g->sr; o.cache = &E.audioCache;
        if (!sceneAudioClips(v["aclips"], g->sr, fpb, dir, o, c.ac, err)) return err.empty() ? "an audio clip could not be read" : err;
        c.hasAc = true;
        for (auto& a : c.ac) if (a.join) { const BusNode::Joined& o = nd.joined[a.join - 1]; if (o.late > o.dl.cap()) return "a clip that joins behind the effects has no line to wait in"; }
        if (!nd.wasSource && !c.ac.empty()) return "the track had no audio clips (its graph place may differ)";
    }
    else if (nd.inst && c.hasNotes) c.hasAc = true;   // notes alone: the audio clips the track had beside them are gone
    if (!c.hasNotes && !c.hasAc) return "no clips";
    return "";
}
static void clipsQueue(std::unique_ptr<Eng::ClipSwap> c) {
    const int k = c->node;
    std::lock_guard<std::mutex> l(E.clipM);   // the render threads only try this lock
    c->gen = E.gen;
    for (auto& o : E.clipQ) if (o->state == 0 && o->node == k) { o->state = 2; E.clipDropped++; }   // a newer list for the same track wins
    E.clipQ.erase(std::remove_if(E.clipQ.begin(), E.clipQ.end(), [](const std::unique_ptr<Eng::ClipSwap>& o) { return o->state != 0; }), E.clipQ.end());
    E.clipQ.push_back(std::move(c));
    int pend = 0; for (auto& o : E.clipQ) if (o->state == 0) pend++;
    E.clipPend.store(pend, std::memory_order_release);
}
static std::string clipsPut(const std::string& track, const JValue& v, double atBeat) {   // atBeat < 0: at once
    BusGraph* g = E.graph;
    auto refuse = [](const std::string& why) { E.clipRefused++; return "\"ok\":false,\"reload\":true,\"error\":" + jstr(why); };
    if (!g || E.source.load() != 4) return refuse("no project");
    bounceYield();   // task W1-E
    if (exportInWay()) return refuse("exporting");
    const int k = g->find(track); if (k < 0) return refuse("no track " + track);
    std::unique_ptr<Eng::ClipSwap> c(new Eng::ClipSwap());
    const std::string why = clipsRead(g, k, v, E.doc.dir, *c); if (!why.empty()) return refuse(why);
    c->at = atBeat >= 0 ? (long long)std::llround(atBeat * g->sr * 60.0 / g->ctx.lineBpm()) : -1;
    const size_t notes = c->notes.size(), ac = c->ac.size();
    if ((size_t)k < E.doc.nodes.size()) {   // task W2-C: the scene that plays has them from now on, so the next edit leaves this launch alone
        auto n = std::make_shared<JValue>(); n->t = JValue::Object;
        for (auto& kv : E.doc.nodes[(size_t)k]->o) n->o.push_back({kv.first, kv.first == "clips" && c->hasNotes ? v["clips"] : kv.first == "aclips" && c->hasAc ? v["aclips"] : kv.second});
        for (const char* key : {"clips", "aclips"})   // a list the track did not have before (its first audio clip beside notes)
            if ((key[0] == 'c' ? c->hasNotes : c->hasAc) && v[key].t == JValue::Array && !n->get(key)) n->o.push_back({key, v[key]});
        E.doc.nodes[(size_t)k] = g->nodes[(size_t)k].src = n;
    }
    clipsQueue(std::move(c));
    E.clipIn++;
    return "\"ok\":true,\"notes\":" + std::to_string(notes) + ",\"audioClips\":" + std::to_string(ac);
}
static std::string clipsCmd(const Msg& m) {
    JValue v; std::string err; if (!parseJson(m.str("node"), v, err)) { E.clipRefused++; return "\"ok\":false,\"reload\":true,\"error\":" + jstr("node: " + err); }
    return clipsPut(m.str("n"), v, m.has("at") ? m.num("at") : -1);
}
static std::string clipsStatus() {
    return ",\"launch\":{\"in\":" + std::to_string(E.clipIn.load()) + ",\"applied\":" + std::to_string(E.clipApplied.load()) + ",\"waiting\":" + std::to_string(E.clipPend.load()) +
           ",\"late\":" + std::to_string(E.clipLate.load()) + ",\"ended\":" + std::to_string(E.clipEnded.load()) + ",\"dropped\":" + std::to_string(E.clipDropped.load()) + ",\"refused\":" + std::to_string(E.clipRefused.load()) + "}";
}

static void applyAuto(BusGraph* g, long long frame);   // task NB, automation in the engine (below)
static bool applyAutoStand(BusGraph* g, long long frame);   // task VE7
static inline Eng::AutoSet* mgTakeNext();
static void partsNodes(BusGraph* g, const PartNow& s, const PartCfg& c, const uint8_t* live, uint8_t which);

// task NB, live notes: the queued keys and controllers into the playing (or standing) project, on the device's thread
enum { LV_ON, LV_OFF, LV_CC, LV_BEND, LV_PRESS, LV_PANIC, LV_MON, LV_MOFF, LV_MBEND, LV_MPRESS, LV_MSLIDE, LV_MAGNET_BYPASS };
static bool liveAttackEvent(const Eng::LiveEv& e) { return e.kind == LV_ON || e.kind == LV_MON; }
static void applyLiveOne(BusGraph* g, int ni, const Eng::LiveEv& e, int64_t now, int off = 0, long position = -1,
                         bool grouped = false);
static int liveNodeFor(BusGraph* g, const Eng::LiveEv& e) {
    if (g) for (size_t i = 0; i < g->nodes.size(); ++i)
        if (g->nodes[i].inst && g->nodes[i].id == e.id) return (int)i;
    return -1;
}
static void applyPush(BusGraph* g, const Eng::LiveEv& e, int off) {
    if (g && (e.kind == LV_ON || e.kind == LV_OFF || e.kind == LV_PANIC))
        g->pushVoicing(e.id, e.a, e.kind == LV_ON, e.kind == LV_PANIC, off);
}
// Returns an immediately playable track, -2 for Push, or -1 for a deferred or unknown track.
static int routeLive(BusGraph* g, const Eng::LiveEv& e, int64_t now) {
    if (magnet::isPushSource(e.id)) return -2;
    const int ni = liveNodeFor(g, e);
    if (ni < 0) { E.liveUnknown++; return -1; }
    if (ni < Eng::TBN) E.tbLastNote[ni] = now;
    bool waitsBefore = false;
    for (int d = 0; d < E.tbDefN; ++d) if (std::strcmp(E.tbDef[d].id, e.id) == 0) { waitsBefore = true; break; }
    if (cbOwns(ni) && !waitsBefore) return ni;
    if (ni < Eng::TBN) E.tbDyn[ni].store(1, std::memory_order_relaxed);
    if (E.tbDefN < 256) { E.tbDef[E.tbDefN++] = e; E.tbDeferred++; }
    else { E.liveDropped++; if (!liveAttackEvent(e)) E.lvLost = true; }
    return -1;
}
static void applyLiveTo(BusGraph* g, const Eng::LiveEv& e, int64_t now, int off = 0, long position = -1) {
    const int ni = routeLive(g, e, now);
    if (ni == -2) applyPush(g, e, off);
    if (ni >= 0) applyLiveOne(g, ni, e, now, off, position);
}
// Steady timing (Ilja's pick S15): what is played sounds a fixed moment after it was played, at its own sample, so its spacing stays as
// it was played. The moment is one buffer (or a quantum, when that is longer), at most 8 ms: no later than a note that came at the
// worst time before, but half a buffer later than the average one: so only where the player asked for it (E.evenKeys). What was given a time (an arpeggiator, a strum) sounds at that sample.
static int64_t steadyHold(int frames, int Q, double rate) {
    const int hold = frames % Q == 0 || Q % std::max(1, frames) == 0 ? std::max(frames, Q) : frames + Q;
    return (int64_t)(std::min(hold / rate, 0.008) * 1e9);
}
// Both wait here in order. A release for now takes the strikes along that were handed over early and did not sound yet.
static void keepLater(const Eng::LiveEv& e) {
    int n = E.lvLaterN.load(std::memory_order_relaxed);
    if (n >= 256) { E.liveDropped++; E.lvLost = true; return; }
    int i = n; for (; i > 0 && E.lvLater[i - 1].at > e.at; i--) E.lvLater[i] = E.lvLater[i - 1];
    E.lvLater[i] = e; if (e.ahead) E.lvLater[i].ns = e.at;
    E.lvLaterN.store(n + 1, std::memory_order_relaxed);
}
static void dropLater(const Eng::LiveEv& e) {
    int k = 0; const int n = E.lvLaterN.load(std::memory_order_relaxed);
    for (int i = 0; i < n; i++) {
        const Eng::LiveEv& x = E.lvLater[i];
        if (std::strcmp(x.id, e.id) == 0 && (e.kind == LV_PANIC ||
            (x.ahead && (x.kind == LV_ON || x.kind == LV_OFF) && x.a == e.a &&
             x.player == e.player && x.channel == e.channel))) continue;
        if (k != i) E.lvLater[k] = x;
        k++;
    }
    E.lvLaterN.store(k, std::memory_order_relaxed);
}
static void liveClock(int frames) {
    const double rate = std::max(1.0, E.rate.load(std::memory_order_relaxed)), now = (double)E.cbInNs.load(std::memory_order_relaxed) * 1e-3;
    double at = E.lvClock.next(now, frames, rate);
    // the card calls earlier or later from now on (its share of the buffer was changed): eight in a row on one side, start anew there
    const int side = std::fabs(now - at) < 0.25e6 * frames / rate ? 0 : now > at ? 1 : -1;
    E.lvOff = side && side * E.lvOff >= 0 ? E.lvOff + side : side;
    if (std::abs(E.lvOff) >= 8) { E.lvOff = 0; E.lvClock.reset(); at = E.lvClock.next(now, frames, rate); }
    E.lvT0 = (int64_t)(at * 1e3);
}
// once a callback: what came since the last one gets its moment
static void applyLive(BusGraph* g, int frames) {
    const int64_t now = steadyNs(); const double rate = std::max(1.0, E.rate.load(std::memory_order_relaxed));
    uint64_t r = E.lvR.load(std::memory_order_relaxed); const uint64_t w = E.lvW.load(std::memory_order_acquire);
    bool lost = E.lvLost.exchange(false, std::memory_order_acq_rel);
    if (r == w && !lost) return;
    const int64_t hold = E.evenKeys.load(std::memory_order_relaxed) ? steadyHold(frames, g ? g->quantum : frames, rate) : 0;
    for (; r < w; r++) {
        Eng::LiveEv e = E.liveQ[r % Eng::LIVEN];
        if (e.kind == LV_PANIC) { dropLater(e); applyLiveTo(g, e, now); continue; }
        if (!e.ahead) { if (e.kind == LV_OFF) dropLater(e); e.at = e.ns + hold; }
        if (!g) applyLiveTo(g, e, now);
        else if (E.lvLaterN.load(std::memory_order_relaxed) >= 256) { ++E.liveDropped; lost = true; }
        else keepLater(e);
    }
    E.lvR.store(r, std::memory_order_release);
    if (lost) {
        // A release was lost. Pending attacks might already have lost their
        // release too, so cancel them before ending the sounding keys and sustain.
        E.lvLaterN.store(0, std::memory_order_relaxed);
        E.tbDefN = 0;
        if (g) g->clearPush();
        if (g) for (auto& n : g->nodes) if (n.inst && (n.pedalDown || n.magnetBypass || n.heldKeys())) {
            Eng::LiveEv e;
            const size_t len = std::min(sizeof e.id - 1, n.id.size());
            std::memcpy(e.id, n.id.data(), len); e.id[len] = 0;
            e.kind = LV_PANIC; e.ns = now;
            applyLiveTo(g, e, now);
        }
    }
}
static void engageOnAttack(BusGraph* g, int ni, long position) {
    auto& nd = g->nodes[ni];
    const bool rolling = E.playing.load(std::memory_order_relaxed);
    g->frzThaw(ni, true, rolling);
    if (E.lvDev.on) nd.partLow = true; // Live with parts chooses a position at its next quantum.
    else if (rolling && !g->liveOnly && nd.heldPlace == LONG_MIN && !g->isLow(ni) && g->lowWanted(ni, false)) {
        if (E.lvDev.loop && E.lvDev.cut >= 0) {
            // lowEngage places the track before partNodes. Give it this quantum's loop sides first.
            const long shift = g->lowShiftOf(ni);
            nd.lowTo = (long)E.lvDev.pos + E.lvDev.cut;
            nd.lowFrom = nd.partNext == BusNode::PART_LOST ? -1 : (long)E.lvDev.old + E.lvDev.cut;
            nd.lowTail = E.lvDev.seamLen > shift && nd.lowFrom >= shift;
        }
        g->lowEngage(ni, position >= 0 ? position : (long)E.playFrame.load(std::memory_order_relaxed));
    }
}

using QuantumLiveEvent = Eng::QuantumLiveEvent;

static bool cancelsAttack(const QuantumLiveEvent& strike, const QuantumLiveEvent& release) {
    const auto& a = strike.event;
    const auto& b = release.event;
    if (strike.node != release.node) return false;
    // a panic ends what was struck before it, whoever struck it: strikes are applied after everything else, so it would stay
    if (b.kind == LV_PANIC) return strike.node != -2 || std::strcmp(a.id, b.id) == 0;
    if (a.player != b.player) return false;
    if (strike.node == -2) return b.kind == LV_OFF && a.a == b.a && std::strcmp(a.id, b.id) == 0;
    if (a.kind == LV_MON) return b.kind == LV_MOFF && (a.a >> 8) == (b.a >> 8);
    return b.kind == LV_OFF && a.a == b.a && a.channel == b.channel;
}

static void applyLiveGroup(BusGraph* g, QuantumLiveEvent* first, QuantumLiveEvent* end, int64_t now, long position) {
    const int off = first->off;
    // A very short strike and its own key-up can quantise to one sample.
    // Keep that pair silent when the release was received after the strike.
    for (auto* it = first; it != end; ++it) if (liveAttackEvent(it->event))
        it->cancelled = std::any_of(it + 1, end, [&](const auto& later) { return cancelsAttack(*it, later); });
    for (auto* it = first; it != end; ++it) if (it->node >= 0) {
        auto& n = g->nodes[it->node];
        if (n.magnetLeader && n.leaderSample != off) {
            n.leaderSample = off;
            n.leaderBeforeGroup = n.leaderKeys.state();
            n.leaderPreviewReady = false;
        }
    }
    auto apply = [&](const QuantumLiveEvent& item) {
        if (item.node == -2) applyPush(g, item.event, off);
        else applyLiveOne(g, item.node, item.event, now, off, position, true);
    };
    // A finger's bend, pressure or slide that came after its own strike waits until that note is there
    auto afterStrike = [&](const QuantumLiveEvent* it) {
        const auto& e = it->event;
        if (e.kind != LV_MBEND && e.kind != LV_MPRESS && e.kind != LV_MSLIDE) return false;
        const int ch = (e.a >> 8) & 15;
        return std::any_of(first, const_cast<QuantumLiveEvent*>(it), [&](const auto& s) {
            return s.event.kind == LV_MON && s.node == it->node && s.event.player == e.player && ((s.event.a >> 8) & 15) == ch; });
    };
    for (auto* it = first; it != end; ++it) if (!liveAttackEvent(it->event) && !afterStrike(it)) apply(*it);

    // Preview the raw strikes of every leader before mapping any track's attacks.
    // The preview has no sounding owners and never enters a MIDI or instrument queue.
    for (auto* it = first; it != end; ++it) if (liveAttackEvent(it->event) && !it->cancelled) {
        if (it->node == -2) { applyPush(g, it->event, off); continue; }
        auto& n = g->nodes[it->node];
        if (!n.magnetLeader) continue;
        if (!n.leaderPreviewReady) {
            n.leaderPreview = n.leaderKeys;
            n.leaderPreviewFingers = n.leaderFingers;
            n.leaderPreviewKeyCount = n.liveKeyCount;
            n.leaderPreviewReady = true;
        }
        const auto& e = it->event;
        if (e.kind == LV_MON) {
            const int ch = (e.a >> 8) & 15, p = e.a & 127;
            n.leaderPreview.key(n.leaderPreviewFingers[ch], false);
            n.leaderPreview.key(p, true);
            n.leaderPreviewFingers[ch] = p;
        } else {
            const int p = std::clamp(e.a, 0, 127);
            bool present = n.findKey(p, e.player, e.channel) < n.liveKeyCount;
            for (auto* prior = first; !present && prior != it; ++prior)
                present = !prior->cancelled && prior->node == it->node && prior->event.kind == LV_ON && prior->event.player == e.player &&
                          prior->event.channel == e.channel && std::clamp(prior->event.a, 0, 127) == p;
            if (!present && n.leaderPreviewKeyCount < n.liveKeys.size()) {
                ++n.leaderPreviewKeyCount;
                n.leaderPreview.key(p, true);
            }
        }
    }
    for (auto* it = first; it != end; ++it) if (it->node >= 0) {
        auto& n = g->nodes[it->node];
        if (n.leaderPreviewReady) g->recogniseMagnet(n.leaderPreview, n.leaderBeforeGroup, off);
    }
    for (auto* it = first; it != end; ++it) if (it->node >= 0 && liveAttackEvent(it->event) && !it->cancelled) apply(*it);
    for (auto* it = first; it != end; ++it) if (afterStrike(it)) apply(*it);
    for (auto* it = first; it != end; ++it) if (it->node >= 0) {
        auto& n = g->nodes[it->node];
        if (n.magnetLeader && n.leaderSample == off) {
            g->recogniseMagnet(n.leaderKeys, n.leaderBeforeGroup, off);
            n.leaderPreviewReady = false;
            n.leaderSample = -1;
        }
    }
}

// Each quantum combines hand-over events (at sample zero) and newly due events.
static void applyLiveQuantum(BusGraph* g, int i, long position = -1, bool deferredOnly = false, int path = -1) {
    if (!g) return;
    auto placeClips = [&] {
        if (path < 0) return;
        if (E.lvDev.seams()) partsNodes(g, E.lvDev, E.lvDevCfg, path == 1 ? E.cbLive.data() : nullptr, (uint8_t)path);
        applyClips(g, position, path, nullptr);
    };
    const int n = deferredOnly ? 0 : E.lvLaterN.load(std::memory_order_relaxed);
    if (!n && !E.tbDefN) { placeClips(); return; }
    auto& batch = E.lvBatch;
    size_t count = 0;
    const int64_t now = steadyNs();
    int waiting = 0;
    for (int d = 0; d < E.tbDefN; ++d) {
        const auto& e = E.tbDef[d];
        const int ni = liveNodeFor(g, e);
        if (ni < 0) continue;
        if (cbOwns(ni)) batch[count++] = {e, ni, 0};
        else E.tbDef[waiting++] = e;
    }
    E.tbDefN = waiting;
    const double rate = std::max(1.0, E.rate.load(std::memory_order_relaxed));
    int due = 0;
    for (; due < n; ++due) {
        const auto& e = E.lvLater[due];
        const double offset = (double)(e.at - E.lvT0) * 1e-9 * rate - i;
        if (offset >= g->quantum) break;
        const int off = offset <= 0 ? 0 : (int)offset;
        const int ni = routeLive(g, e, now);
        if (liveAttackEvent(e) && ni != -2) KEYD.note(e.ns, i + off);
        if (ni != -1) batch[count++] = {e, ni, off};
    }
    if (due) {
        for (int k = due; k < n; ++k) E.lvLater[k - due] = E.lvLater[k];
        E.lvLaterN.store(n - due, std::memory_order_relaxed);
    }
    // Reduced latency is a choice for the whole quantum, including events preceding the first key.
    auto engage = [&] {
        for (size_t k = 0; k < count; ++k)
            if (batch[k].node >= 0 && liveAttackEvent(batch[k].event)) engageOnAttack(g, batch[k].node, position);
    };
    if (!E.lvDev.on) engage();
    placeClips();
    if (E.lvDev.on) engage();
    for (size_t k = 0; k < count;) {
        size_t end = k + 1;
        while (end < count && batch[end].off == batch[k].off) ++end;
        applyLiveGroup(g, batch.data() + k, batch.data() + end, now, position);
        k = end;
    }
    if (E.liveHeldN < 0) E.liveHeldN = 0;
}
static void applyLiveDeferred(BusGraph* g) { applyLiveQuantum(g, 0, -1, true); }
static void applyQuantumInput(BusGraph* g, int sample, long position, int path) {
    applyLiveQuantum(g, sample, position, false, path);
    twinDue(g, sample, position);
}
static bool liveSoon(int frames) {
    return E.lvLaterN.load(std::memory_order_relaxed) && (double)(E.lvLater[0].at - E.lvT0) * 1e-9 * E.rate.load(std::memory_order_relaxed) < frames;
}
static void applyLiveOne(BusGraph* g, int ni, const Eng::LiveEv& e, int64_t now, int off, long position, bool grouped) {
    auto& nd = g->nodes[ni];
    twinNote(e, off, position >= 0);
    const bool rolling = E.playing.load(std::memory_order_relaxed);
    const long pos = position >= 0 ? position : (long)E.playFrame.load(std::memory_order_relaxed);
    const bool clipsRolling = rolling || (position >= 0 && !g->liveOnly);
    auto advance = [&] {
        const bool held = nd.heldEnabled();
        if (!held) return rolling ? g->placeOf(ni, pos) : pos;
        const long at = clipsRolling ? g->heldPlaceOf(ni, pos) : pos;
        nd.advanceHeld(at, clipsRolling, !clipsRolling || nd.lowRest, off);
        return at;
    };
    if (e.kind == LV_MAGNET_BYPASS) {
        if (e.v >= .5f) g->frzThaw(ni, true, rolling);
        advance();
        nd.magnetBypass = e.v >= .5f;
        nd.bypassGesture = e.v >= .5f ? e.a & magnet::bypassGestureMask : 0;
        return;
    }
    g->frzThaw(ni, true, E.playing.load());   // background freeze: a key
    if (!grouped && liveAttackEvent(e)) engageOnAttack(g, ni, position);
    const long at = advance();
    {
        const uint64_t us = (uint64_t)std::max<int64_t>(0, (now - e.ns) / 1000);
        E.liveWaitSumUs += us; if (us > E.liveWaitMaxUs.load(std::memory_order_relaxed)) E.liveWaitMaxUs.store(us, std::memory_order_relaxed);
        inst::Instrument& I = *nd.inst;
        const int p = std::max(0, std::min(127, e.a));   // (task NP 23: the LV_M* kinds read e.a themselves)
        bool adapts = false;
        auto attack = [&](int played) {
            if (!nd.kmag.on) return played;
            long frame = rolling ? at + off : pos;
            if (rolling && nd.partOn && off < nd.cutN && nd.cutOld >= 0) frame = nd.cutOld + off;
            frame = std::max(0L, frame);
            nd.seedHeld(frame, rolling, off);
            return nd.liveAttack(played, frame, e.ns * 1e-6, rolling, off, e.player, e.strength, &adapts);
        };
        auto recordPitch = [&](int heard) {
            if (!e.take) return;
            auto& slot = E.recordedPitches[e.take % E.recordedPitches.size()];
            if ((slot.load(std::memory_order_relaxed) >> 8) <= e.take)
                slot.store(e.take << 8 | (nd.kmag.on ? heard : 128), std::memory_order_release);
        };
        const auto leaderBefore = nd.leaderKeys.state();
        const float vel = std::max(0.01f, std::min(1.f, e.v));
        switch (e.kind) {
            // task NB FX run 48: keys go through the track's Chord device too (nOn/nOff, bus_graph.h)
            case LV_ON: {
                const int heard = attack(p);
                nd.liveOns++; nd.liveLast = (uint8_t)heard; nd.liveVel = vel;
                E.liveHeldN += nd.strikeKey(p, heard, off, vel, g->quantum, g->sr, e.player, e.channel, adapts);
                if (e.take && nd.keyPitch(p, e.player, e.channel) == heard) recordPitch(heard);
                break;
            }
            case LV_OFF: {
                const bool instrumentPedal = nd.magnetPitched && nd.pedalDown && !nd.pedal;
                if ((nd.pedal || instrumentPedal) && nd.sustainKey(p, e.player, e.channel, instrumentPedal, off, g->quantum)) break;
                if (nd.releaseKey(p, off, g->quantum, e.player, e.channel)) --E.liveHeldN;
                else if (!e.player && !nd.kmag.on && !nd.liveSounds(p) && !nd.clipOwners[p]) nd.nOff(off, p, g->quantum);
                break;
            }
            case LV_CC: {
                const float v = std::max(0.f, std::min(1.f, e.v));
                const bool own = I.ctl(1, p, v);
                for (auto& x : nd.npLv) x.inst->ctl(1, p, v);   // task NP 23: the live lanes take the controllers too
                if (p == 64) {
                    nd.pedalDown = v >= .5f;
                    if (nd.pedalDown && !own) nd.pedal = true;
                    else E.liveHeldN -= nd.pedalUp(off, g->quantum);
                }
                break;
            }
            // task NP 23: live MPE (e.a = pitch | channel << 8)
            case LV_MON: {
                const int heard = attack(e.a & 127);
                const int ch = (e.a >> 8) & 15;
                nd.setLeaderFinger(ch, e.a & 127, e.player);
                nd.liveOns++; nd.liveLast = (uint8_t)heard; nd.liveVel = vel;
                if (nd.npOn(ch, heard, vel, g->quantum, g->sr, off)) ++E.liveHeldN;
                nd.fingerAdapts[ch] = adapts;
                nd.fingerVelocity[ch] = vel;
                nd.fingerStart[ch] = {nd.heldBlock, off};
                recordPitch(heard);
                break;
            }
            case LV_MOFF: {
                const int ch = (e.a >> 8) & 15;
                if (nd.pedalDown) nd.leaderFingerUp[ch] = true;
                else nd.setLeaderFinger(ch, -1, 0);
                if (nd.npOff(ch, g->quantum, off)) E.liveHeldN--;
                break;
            }
            case LV_MBEND: nd.npBend(e.a >> 8, e.v); break;
            case LV_MPRESS: nd.npPress(e.a >> 8, e.v); break;
            case LV_MSLIDE: nd.npSlide(e.a >> 8, e.v); break;
            case LV_BEND: I.ctl(2, 0, std::max(-1.f, std::min(1.f, e.v))); break;
            // a track with a Pressure modulator: the pressure moves what that says and not the vibrato as well (a plug-in keeps hearing it)
            case LV_PRESS: { const float v = std::max(0.f, std::min(1.f, e.v)); nd.livePress = v;
                bool taken = false; if (Eng::AutoSet* S = E.autoCur; S && S->g == g && !I.shared()) for (auto& s : S->src) taken = taken || (s.type == ModGraph::PRESS && s.node == ni);
                I.ctl(3, 0, taken ? 0 : v); break; }
            default: E.liveHeldN -= nd.npClear(off) + nd.clearKeys(); nd.clearClips();
                I.allNotesOff(off); nd.livePress = 0; nd.chordClear(); I.ctl(2, 0, 0); I.ctl(1, 1, 0); I.ctl(1, 64, 0); I.ctl(3, 0, 0); break;
        }
        if (nd.magnetPitched && !(grouped && nd.magnetLeader)) g->recogniseMagnet(nd.leaderKeys, leaderBefore, off);
        if (nd.magnetLeader) g->rememberMagnet(ni, off, leaderBefore, nd.leaderKeys.state());
        E.liveApplied++;
    }
    if (E.liveHeldN < 0) E.liveHeldN = 0;
    E.liveIdle = (long long)(E.rate.load() * 10);   // ten seconds of tail after the last key
}
// task NB, live notes: the command thread's side ({"cmd":"live","n":"<track id>","t":"on"|"off"|"cc"|"bend"|"press"|"panic",
// "p":pitch or controller number,"v":velocity or value}); answered only when it carries "req" (the page sends without)
// into the live queue, from any thread; false: the queue is full. It never waits for a command.
static bool pushLive(const std::string& id, int kind, int a, float v, int64_t at = 0, uint32_t player = 0, int channel = 0, uint64_t take = 0) {
    std::lock_guard<std::mutex> push(E.lvPushM);
    const uint64_t w = E.lvW.load(std::memory_order_relaxed);
    const bool release = kind == LV_OFF || kind == LV_MOFF || kind == LV_PANIC ||
                         (kind == LV_CC && a == 64 && v < .5f) || (kind == LV_MAGNET_BYPASS && v < .5f);
    const bool key = kind == LV_ON || kind == LV_MON || release;
    const size_t room = kind == LV_ON || kind == LV_MON ? Eng::LIVEN / 16 * 15 : key ? Eng::LIVEN : Eng::LIVEN / 8 * 7;   // and strikes leave room for releases
    if (w - E.lvR.load(std::memory_order_acquire) >= room) {
        E.liveDropped++;
        if (release || magnet::isPushSource(id)) E.lvLost = true;
        return false;
    }
    Eng::LiveEv& e = E.liveQ[w % Eng::LIVEN];
    std::memcpy(e.id, id.c_str(), id.size() + 1); e.kind = kind; e.a = a; e.v = v; e.at = at; e.ahead = at != 0;
    e.player = player; e.channel = channel & 15; e.take = take;
    e.strength = magnet::Strength::Gentle;
    if (player && (kind == LV_ON || kind == LV_MON)) {
        const auto track = E.magnetPreferences.find(id);
        if (track != E.magnetPreferences.end()) {
            const auto preference = track->second.find(player);
            if (preference != track->second.end()) e.strength = preference->second;
        }
    }
    e.ns = (int64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    E.liveLastNs.store(steadyNs(), std::memory_order_relaxed); E.lvW.store(w + 1, std::memory_order_release); E.liveIn++;
    return true;
}
static std::string queueLive(const Msg& m) {
    static const char* kinds[] = {"on", "off", "cc", "bend", "press", "panic"};
    const std::string t = m.str("t"), id = m.str("n");
    int k = -1; for (int i = 0; i < 6; i++) if (t == kinds[i]) k = i;
    if (k < 0) return "\"ok\":false,\"error\":\"t must be on, off, cc, bend, press or panic\"";
    if (id.empty() || id.size() >= sizeof(Eng::LiveEv::id)) return "\"ok\":false,\"error\":\"n must name a track\"";
    if (!pushLive(id, k, (int)m.num("p", 60), (float)m.num("v", k == LV_ON ? 0.8 : 0))) return "\"ok\":false,\"error\":\"too many live events\"";
    return "\"ok\":true";
}
// task NP 23 (alengine 0.77): live MPE, the command thread's side ({"cmd":"mpe","n":"<track id>","t":"on"|"off"|"bend"|"press"|"slide",
// "c":channel,"p":pitch,"v":value}); into the live queue as LV_M* (e.a = pitch | channel << 8), answered only with "req"
static std::string queueMpe(const Msg& m) {
    static const char* kinds[] = {"on", "off", "bend", "press", "slide"};
    const std::string t = m.str("t"), id = m.str("n");
    int k = -1; for (int i = 0; i < 5; i++) if (t == kinds[i]) k = i;
    if (k < 0) return "\"ok\":false,\"error\":\"t must be on, off, bend, press or slide\"";
    if (id.empty() || id.size() >= sizeof(Eng::LiveEv::id)) return "\"ok\":false,\"error\":\"n must name a track\"";
    const double c = m.num("c", -1), p = m.num("p", 60), v = m.num("v", k == 0 ? 0.8 : 0);
    if (!std::isfinite(c) || c < 0 || c > 15) return "\"ok\":false,\"error\":\"c is the channel, 0 to 15\"";
    if (!std::isfinite(p) || !std::isfinite(v)) return "\"ok\":false,\"error\":\"p and v must be numbers\"";
    if (!pushLive(id, LV_MON + k, std::max(0, std::min(127, (int)std::lround(p))) | ((int)c << 8),
                  (float)(k == 2 ? std::max(-48.0, std::min(48.0, v)) : std::max(0.0, std::min(1.0, v))))) return "\"ok\":false,\"error\":\"too many live events\"";
    return "\"ok\":true";
}
// task NB, item 6 (the user's report: one 30 ms block in 15 s): a block that took over half the buffer's time is noted with
// what was going on: knobs applied (1), automation set (2), live notes (4), a plug-in state read or write or a window
// opening (8), a project load (16). status: "slow":[{"us","budgetUs","why":[...],"agoMs"}]
// a dropout (task CORES): which track took the longest then; the meter thread tells the app
static void dropNote(int node, float share, float all, bool live) {
    E.dropGen.store(E.gen, std::memory_order_relaxed); E.dropLoad.store(share, std::memory_order_relaxed); E.dropAll.store(all, std::memory_order_relaxed);
    E.dropLive.store(live, std::memory_order_relaxed); E.dropNode.store(node, std::memory_order_relaxed); E.dropN.fetch_add(1, std::memory_order_release);
}
static void slowNote(std::chrono::steady_clock::time_point t0, int frames, uint64_t pa0, uint64_t as0, uint64_t lv0) {
    const auto t1 = std::chrono::steady_clock::now();
    const double us = std::chrono::duration<double, std::micro>(t1 - t0).count(), budget = frames * 1e6 / std::max(1.0, E.rate.load());
    if (us <= budget * 0.5) return;
    if (us > budget && E.playing.load(std::memory_order_relaxed) && E.graph) {   // a dropout on this thread: the live track that costs the most
        BusGraph* g = E.graph; int top = -1; float all = 0;
        for (size_t k = 0; k < g->nodes.size(); k++) { const float v = g->nodes[k].nsLive; if (k < E.cbLive.size() && !E.cbLive[k]) continue; all += v; if (top < 0 || v > g->nodes[(size_t)top].nsLive) top = (int)k; }
        const float period = (float)(g->quantum * 1e9 / std::max(1.0, g->sr));
        if (top >= 0) dropNote(top, g->nodes[(size_t)top].nsLive / period, all / period, true);
    }
    uint32_t why = 0;
    if (E.parApplied.load(std::memory_order_relaxed) != pa0) why |= 1;
    if (E.autoSets.load(std::memory_order_relaxed) != as0) why |= 2;
    if (E.liveApplied.load(std::memory_order_relaxed) != lv0) why |= 4;
#ifdef AL_WITH_VST3
    if (vst3Busy.load(std::memory_order_relaxed) > 0) why |= 8;
#endif
    if (E.loadBusy.load(std::memory_order_relaxed)) why |= 16;
    const uint64_t n = E.slowN.load(std::memory_order_relaxed); Eng::Slow& x = E.slow[n % 8];
    x.us = (uint32_t)us; x.budgetUs = (uint32_t)budget; x.why = why;
    x.atMs = (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(t1.time_since_epoch()).count();
    E.slowN.store(n + 1, std::memory_order_release);
}
static std::string slowJson() {
    static const char* names[] = {"knobs", "automation", "live notes", "plug-in state or window", "project load"};
    const uint64_t n = E.slowN.load(std::memory_order_acquire);
    const int64_t now = (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    std::string s = "\"slowBlocks\":" + std::to_string(n) + ",\"slow\":[";
    for (uint64_t i = n > 8 ? n - 8 : 0, k = 0; i < n; i++, k++) {
        const Eng::Slow& x = E.slow[i % 8]; std::string w = "["; bool f = true;
        for (int b = 0; b < 5; b++) if (x.why.load() & (1u << b)) { w += (f ? "" : ",") + jstr(names[b]); f = false; }
        s += (k ? "," : "") + std::string("{\"us\":") + std::to_string(x.us.load()) + ",\"budgetUs\":" + std::to_string(x.budgetUs.load()) + ",\"why\":" + w + "],\"agoMs\":" + std::to_string(now - x.atMs.load()) + "}";
    }
    return s + "]";
}
