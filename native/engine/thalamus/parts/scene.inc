// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone (task NUI1).
// ---- task SM (the user, 8 Dec 2026: "the audio skips when you add a return track or an instrument track or an audio track ...
// all of this needs to be seamless"). A changed structure (a track added or removed, a device added, a clip edited) loads the
// whole project again. Before, the new graph started cold: every reverb and delay tail cut, every sounding note cut, the
// compressors' and limiters' gain reset, and the rest of the quantum that was playing dropped: a skip on every track.
// Now each track of the new graph whose instrument (or device chain) was built from the same settings as in the playing graph
// takes over the playing one (its voices, tails and gain state), with the knobs that differ sent as live values; the delay
// lines, the faders' glide and the master chain go on the same way; the frames already rendered are played out. The sound
// of a song that only gained a track is the same, sample for sample, as if nothing had been loaded. A track built from
// other settings starts fresh, as before.
// task W2-C (22 Dec 2026): device by device, so a device added to, moved in or taken out of a track leaves the track's other
// devices playing; a plug-in's notes go on; a song with tempo changes is handed over too. And an edit no longer makes the tracks
// it does not touch: see applyScene() below.
struct StPlan { int ni = -1, oi = -1; bool inst = false, lanes = false, chain = false, notes = false; std::vector<int> slot; };
struct StKept { int tracks = 0, insts = 0, chains = 0, devices = 0, ended = 0; bool master = false; };
enum { SC_LOAD, SC_EDIT, SC_AGAIN };   // another song; the song after an edit; the same song once more (a plug-in changed its latency)
// which slot of the old chain each new one takes over: the stand-ins say it (made.from), the rest is found by what it was made from
// exact (an edit while the song is stopped): only one with the same numbers; the others were made anew
static std::vector<int> stSlots(Chain& oc, const ChainMade& om, Chain& nc, const ChainMade& nm, bool exact, bool dirty) {
    std::vector<int> r(nc.size(), -1); std::vector<uint8_t> used(oc.size(), 0);
    for (size_t k = 0; k < r.size() && k < nm.from.size(); k++) if (nm.from[k] >= 0) { r[k] = nm.from[k]; used[(size_t)r[k]] = 1; }
    for (size_t k = 0; k < r.size() && k < nm.sig.size(); k++) {
        if (r[k] >= 0 || nm.sig[k].empty()) continue;
        for (size_t j = 0; j < used.size() && j < om.sig.size(); j++) if (!used[j] && om.sig[j] == nm.sig[k] && (!exact || (!dirty && sameValue(oc.slot(j).params, nc.slot(k).params)))) { r[k] = (int)j; used[j] = 1; break; }
    }
    return r;
}
static bool stAll(const std::vector<int>& slot, size_t was) { if (slot.size() != was) return false; for (size_t k = 0; k < slot.size(); k++) if (slot[k] != (int)k) return false; return true; }
static bool stNoteType(const std::string& t) { return midi::isNoteDevice(t) || t == "chord"; }
static bool stSameLine(const BusGraph* o, const BusGraph* g) {
    return o->sr == g->sr && o->quantum == g->quantum && o->tmW == g->tmW && o->tmB == g->tmB && o->tmT == g->tmT &&
           o->ctx.bpm.base == g->ctx.bpm.base && o->ctx.beat0.base == g->ctx.beat0.base && o->ctx.taps == g->ctx.taps;
}
// command thread, before the swap: which old node hands what to which new one (both graphs' build data only: never their state)
static bool stPlan(const BusGraph* old, const BusGraph* g, std::vector<StPlan>& plan, std::vector<int>& master, bool exact, const std::vector<uint8_t>& dirty) {
    auto isDirty = [&](size_t i) { return i < dirty.size() && dirty[i]; };
    plan.clear(); master.clear();
    if (!old || !g || !stSameLine(old, g)) return false;
    for (size_t i = 0; i < g->nodes.size(); i++) {
        const BusNode& n = g->nodes[i]; const int oi = old->find(n.id); if (oi < 0) continue;
        const BusNode& o = old->nodes[(size_t)oi]; if (o.kind != n.kind) continue;
        StPlan p; p.ni = (int)i; p.oi = oi;
        p.inst = n.instKept || (!exact && o.inst && n.inst && !n.instSig.empty() && o.instSig == n.instSig && o.npLv.size() == n.npLv.size() && o.inst->shared() == n.inst->shared());
        p.lanes = p.inst && n.lanesKept && o.nx.size() == n.nx.size();
        if (o.chain && n.chain && o.wasSource == n.wasSource) p.slot = stSlots(*o.chain, o.made, *n.chain, n.made, exact, isDirty((size_t)oi));
        p.chain = o.chain && n.chain && o.wasSource == n.wasSource && stAll(p.slot, o.chain->size());
        std::vector<int> on, nn;   // the note devices in their order: all the same ones, or the notes they hold end
        if (o.chain) for (size_t j = 0; j < o.chain->size(); j++) if (stNoteType(o.chain->slot(j).type)) on.push_back((int)j);
        if (n.chain) for (size_t k = 0; k < n.chain->size(); k++) if (stNoteType(n.chain->slot(k).type)) nn.push_back(k < p.slot.size() ? p.slot[k] : -1);
        p.notes = on == nn;
        plan.push_back(std::move(p));
    }
    if (old->masterChain && g->masterChain) master = stSlots(*old->masterChain, old->masterMade, *g->masterChain, g->masterMade, exact, isDirty(old->nodes.size()));
    return true;
}
// devices handed over: each gets the new scene's knobs that differ from the ones it was made with or last set to (as live values);
// all: also those that do not differ (the scene before did not have what the device plays); none: it plays on as it is
static int stDevices(Chain& oc, Chain& nc, const std::vector<int>& slot, int node, bool all, bool none, const std::shared_ptr<BusGraph>& ghost, std::vector<Eng::ParMsg>& msgs) {
    int did = 0; const int w = oc.watch.load();
    for (size_t k = 0; k < slot.size() && k < nc.size(); k++) {
        if (slot[k] < 0) continue;
        ChainSlot& a = oc.slot((size_t)slot[k]); ChainSlot& b = nc.slot(k);
        const bool diff = b.params.t == JValue::Object && (all || !sameValue(a.params, b.params));
        std::swap(a, b);   // now b is the playing device, a the new one (or its stand-in)
        if (!b.hold) b.hold = std::static_pointer_cast<void>(ghost);
        std::swap(a.params, b.params);   // the kept device says what it was (re)set to
        if (!b.gate.used && a.gate.used) { std::swap(a.gate, b.gate); b.gate.now = 1.f; }   // it gets a switch: it was on until now
        else if (b.gate.used) b.gate.goal = a.gate.used ? a.gate.goal : 1.f;
        if (diff && !none) { Eng::ParMsg m; m.node = node; m.kind = PK_FX; m.slot = (int)k; m.p = b.params; msgs.push_back(std::move(m)); }
        Processor& pr = b.dev->proc(); al::dropKeys(pr);   // the old graph's sidechain sound; this graph sets its own each quantum
        pr.auxL = nullptr; pr.auxR = nullptr;
        if (w == slot[k]) { nc.watchIn.store(oc.watchIn.load()); nc.watchOut.store(oc.watchOut.load()); nc.watch.store((int)k); }
        did++;
    }
    return did;
}
// While the song plays: a device that was not there before joins in, one that is gone fades out (graph.h, ChainSlot::Join), after
// stDevices took over what both chains hold. A plug-in and a note device are changed at once: the first is one instance only
static void stFades(Chain* oc, Chain* nc, const std::vector<int>& slot, bool same, const std::shared_ptr<BusGraph>& ghost) {
    if (!nc) return;
    if (oc) for (auto& l : oc->leavers) if (l.slot.join.on) { l.at = std::min(l.at, nc->size()); nc->leavers.push_back(std::move(l)); }   // an edit before this one: it goes on fading
    if (same) return;
    auto fades = [](const ChainSlot& s) { return s.on && s.type != "vst3" && s.type != "stage" && !stNoteType(s.type); };
    for (size_t k = 0; k < nc->size(); k++) if ((k >= slot.size() || slot[k] < 0) && fades(nc->slot(k))) nc->slot(k).join.in(std::max(nc->slot(k).dev->proc().addedLatency(), nc->slot(k).dev->proc().lookAhead()), nc->ctx().sampleRate);
    if (oc) for (size_t j = 0; j < oc->size(); j++) {
        if (std::find(slot.begin(), slot.end(), (int)j) != slot.end() || !fades(oc->slot(j))) continue;
        size_t at = 0; for (size_t k = 0; k < slot.size(); k++) if (slot[k] >= 0 && slot[k] < (int)j) at = k + 1;   // behind the last one that stood before it
        ChainSlot& s = oc->slot(j); Processor& pr = s.dev->proc(); al::dropKeys(pr); pr.auxL = pr.auxR = nullptr;
        if (!s.hold) s.hold = std::static_pointer_cast<void>(ghost);
        nc->leave(s, at);
    }
}
// a delay line of the playing graph goes on in the new one: its sound and the delay heard now; it fades to the delay `d`
static void stLine(DelayRing& n, DelayRing& o, int d) {
    if (!n.cap() && !o.cap()) return;
    n = std::move(o); o = DelayRing(); n.grow(d);
}
static void stConns(const BusGraph* old, const BusGraph* g, std::vector<BusConn>& was, std::vector<BusConn>& now, bool again) {
    for (BusConn& c : now) for (BusConn& w : was)
        if (w.send == c.send && w.pre == c.pre && w.auxDev == c.auxDev && old->nodes[(size_t)w.from].id == g->nodes[(size_t)c.from].id) { stLine(c.dl, w.dl, c.late); c.levelNow = w.levelNow; std::copy(&w.end[0][0], &w.end[0][0] + 4, &c.end[0][0]); if (again) c.level = w.level; break; }
}
// What an edit changes at once while something sounds goes on without a step (mix/seam.h): another instrument, clips under the playhead,
// tracks or sends that come and go, a moved device, a plug-in switched. The devices that fade (stFades) do so beside it.
// what a group, a return or the Master no longer gets, and what it gets now that sounded elsewhere: a track, a group or a send that came or went
static void stFeeds(const BusGraph* old, const std::vector<BusConn>& was, const BusGraph* g, const std::vector<BusConn>& now, Seam& s) {
    auto id = [](const BusGraph* a, const BusConn& c) -> const std::string& { return a->nodes[(size_t)c.from].id; };
    auto in = [&](const BusGraph* a, const BusConn& c, const BusGraph* b, const std::vector<BusConn>& v) {
        for (auto& x : v) if (x.send == c.send && x.pre == c.pre && x.auxDev == c.auxDev && id(a, c) == id(b, x)) return true;
        return false;
    };
    float x[2][2] = {};   // left, right; the last two frames
    for (auto& c : was) if (!in(old, c, g, now)) for (int k = 0; k < 4; k++) x[k >> 1][k & 1] += c.end[k >> 1][k & 1];
    for (auto& c : now) if (c.aux < 0 && !in(g, c, old, was)) if (const int oi = old->find(id(g, c)); oi >= 0) {
        const BusNode& n = old->nodes[(size_t)oi]; const bool pre = c.pre && n.preUsed; const std::vector<float>*f[2] = {pre ? &n.preL : &n.oL, pre ? &n.preR : &n.oR};
        for (int k = 0; k < 4; k++) if (const auto& v = *f[k >> 1]; v.size() > 1) x[k >> 1][k & 1] -= c.end[k >> 1][k & 1] = v[v.size() - 2 + (size_t)(k & 1)] * (c.send ? c.level : 1.f);   // end: if the next edit comes before a block does
    }
    if (!x[0][0] && !x[0][1] && !x[1][0] && !x[1][1]) return;
    const float step[2] = {x[0][1], x[1][1]}, bend[2] = {x[0][1] - x[0][0], x[1][1] - x[1][0]}; s.begin(step, bend, g->sr);
}
// before stDevices: it moves the devices
static void stSeams(const BusGraph* old, BusGraph* g, const StPlan& p, long at, bool rolling) {
    BusNode& n = g->nodes[(size_t)p.ni]; const BusNode& o = old->nodes[(size_t)p.oi];
    n.srcSeam.take(o.srcSeam); n.outSeam.take(o.outSeam);
    if ((n.inst || o.inst) && (!p.inst || n.instByp != o.instByp)) n.srcSeam.arm();
    if (!n.isSource()) stFeeds(old, o.in, g, n.in, n.srcSeam);
    if (rolling) {   // stopped, the clips stand still
        if (n.hasSrc == o.hasSrc) BusGraph::clipsMeet(o, o.aclips, false, n, at, g->sr); else n.srcSeam.arm();
    }
    bool on = p.chain; if (on) for (size_t k = 0; k < p.slot.size(); k++) on &= o.chain->slot(k).on == n.chain->slot(k).on;
    if (!on) n.outSeam.arm();
}
static void stMasterSeams(const BusGraph* old, BusGraph* g, bool same) {
    g->masterSrcSeam.take(old->masterSrcSeam); g->masterOutSeam.take(old->masterOutSeam);
    stFeeds(old, old->masterIn, g, g->masterIn, g->masterSrcSeam);
    if (same) for (size_t k = 0; k < g->masterChain->size(); k++) same &= old->masterChain->slot(k).on == g->masterChain->slot(k).on;
    if (!same) g->masterOutSeam.arm();
}
// the numbers and on/off knobs of an instrument that differ between two scenes (all: every one)
static JValue stInstDiff(const JValue& was, const JValue& now, bool all) {
    JValue d; d.t = JValue::Object; const std::string preset = now["preset"].str();
    for (auto& kv : now.o) {
        if (kv.second.t != JValue::Number && kv.second.t != JValue::Bool && !(kv.second.t == JValue::String && instTextLive(preset, kv.first))) continue;
        const JValue* ov = all ? nullptr : was.get(kv.first);
        if (!ov || !sameValue(*ov, kv.second)) d.o.push_back(kv);
    }
    if (!now.get("tun") && (all || was.get("tun"))) { JValue none; none.t = JValue::String; d.o.push_back({"tun", none}); }   // the song's own tuning was taken away
    return d;
}
// command thread, both graphs off every audio thread (quiesce), the new one already at frame P (seek)
static StKept stCarry(BusGraph* old, BusGraph* g, const std::vector<StPlan>& plan, const std::vector<int>& master, long long P, const std::shared_ptr<BusGraph>& ghost, int how, const std::vector<uint8_t>& dirty, std::vector<Eng::ParMsg>& msgs) {
    StKept k; const int Q = g->quantum; const bool again = how == SC_AGAIN, rolling = E.playing.load();
    const bool live = !rolling && (E.liveIdle > 0 || E.liveHeldN > 0 || E.monLive.load());   // stopped, and keys or the input still sound
    auto heard = [&](int oi) { return !again && (rolling || (live && oi < Eng::TBN && E.ovsMask[oi])); };
    auto isDirty = [&](size_t oi) { return !again && oi < dirty.size() && (dirty[oi] & DT_DEV); };   // 31 Dec: also when everything is made anew (a dial that moved and was undone)
    g->follow(*old);   // the devices kept from it hear this graph's tempo changes
    g->carryMagnet(*old);
    auto ears = [&](Ears& n, Ears& o) {   // the lines of the keys they have in common
        for (size_t q = 0; q < n.keys.size(); q++) for (size_t j = 0; j < o.keys.size(); j++)
            if (n.keys[q].first == o.keys[j].first && g->nodes[(size_t)n.keys[q].second].id == old->nodes[(size_t)o.keys[j].second].id) { stLine(n.keyLines[q].dl, o.keyLines[j].dl, n.keyLines[q].late); break; }
    };
    for (const StPlan& p : plan) {
        BusNode& n = g->nodes[(size_t)p.ni]; BusNode& o = old->nodes[(size_t)p.oi];
        const bool all = isDirty((size_t)p.oi);
        const bool part = E.lvDev.on && o.partNext > BusNode::PART_LOST;   // Live with parts: where its next quantum starts
        const long at = part ? o.partNext : old->placeOf(p.oi, (long)P);   // reduced latency: the place of the track's own song goes on
        if (E.lvDev.on) {
            n.hA = o.hA; n.hB = o.hB; n.hBase = o.hBase; n.hShift = o.hShift; n.partLow = o.partLow; n.partNext = p.inst || !n.inst ? o.partNext : BusNode::PART_LOST; n.lowRest = o.lowRest;
            if (part) { n.notePos = BusGraph::firstAt(n.notes, at); for (auto& x : n.nx) x.pos = BusGraph::firstAt(x.notes, at); }
        }
        if (old->isLow(p.oi)) {
            n.lowShift = o.lowShift; n.lowTo = o.lowTo; n.lowFrom = o.lowFrom; n.lowTail = o.lowTail; n.lowNext = o.lowNext; g->lowSay[(size_t)p.ni].store(1);
            n.notePos = BusGraph::firstAt(n.notes, at); for (auto& x : n.nx) x.pos = BusGraph::firstAt(x.notes, at);
        }
        n.round = o.round;
        n.volNow = o.volNow; n.panNow = o.panNow; n.panLNow = o.panLNow; n.panRNow = o.panRNow; n.fresh = o.fresh; n.monG = o.monG;   // the faders glide on from where they are
        if (again) { n.vol = o.vol; n.pan = o.pan; n.panL = o.panL; n.panR = o.panR; }
        if (auto &s = g->nodes[(size_t)p.ni].stand, &was = old->nodes[(size_t)p.oi].stand; s && was) s->take(*was);
        if (heard(p.oi)) stSeams(old, g, p, at, rolling);
        if (n.oL.size() == o.oL.size()) { n.oL = o.oL; n.oR = o.oR; } if (n.preL.size() == o.preL.size()) { n.preL = o.preL; n.preR = o.preR; }   // its last block, for an edit that comes before the next one
        const int devs = p.slot.empty() ? 0 : stDevices(*o.chain, *n.chain, p.slot, p.ni, all, again, ghost, msgs);
        k.devices += devs; if (p.chain) k.chains++;
        if (heard(p.oi)) stFades(o.chain.get(), n.chain.get(), p.slot, p.chain, ghost);
        if (p.inst) {
            std::swap(n.inst, o.inst); std::swap(n.npLv, o.npLv); n.npAge = o.npAge;
            std::memcpy(n.sentBy, o.sentBy, sizeof n.sentBy); n.sentN = o.sentN;
            n.carryKeys(o);
            n.heldHarmony = g->carryHeldHarmony(*old, o, n, o.heldHarmony);
            if (n.kmag.on && !o.kmag.on && !n.inst->fingers()) {
                for (int p : n.npMainP) if (p >= 0 && !o.fingerOwners[p]) ++n.fingerOwners[p];
                for (int p = 0; p < 128; ++p) if (!o.fingerOwners[p]) n.fingerOwners[p] += n.pedMain[p];
            }
            n.clipEpoch = o.clipEpoch;
            n.clipOwners = o.clipOwners; n.rung = o.rung;
            n.clipPhrase = std::move(o.clipPhrase);
            n.clipPhrase.silent = {};
            n.clipPhrase.silentCount = 0;
            n.clipPhrase.harmony = g->carryHeldHarmony(*old, o, n, o.clipPhrase.harmony);
            for (const auto& e : n.notes) { e.owned = e.replayed = 0; } // throw away the prepared graph's chase
            if (p.lanes) {
                std::swap(n.nx, o.nx); n.nxTick = o.nxTick;
                for (auto& x : n.nx) x.phrase.harmony = g->carryHeldHarmony(*old, o, n, x.phrase.harmony);
            }
            bool placed = false, reset = false;
            if (p.notes) { std::swap(n.chs, o.chs); std::swap(n.noteBus, o.noteBus); n.sgHeld = o.sgHeld; if (o.sgDrums) { n.sgDrums = true; std::memcpy(n.sgEnds, o.sgEnds, sizeof n.sgEnds); } n.sgBent = o.sgBent; n.sgH[0] = o.sgH[0]; n.sgH[1] = o.sgH[1]; n.fxCtl = o.fxCtl; }
            else {
                reset = n.noteBus || o.noteBus || o.chs.nq > 0;
                for (auto& h : o.chs.held) reset |= h.n != 0;
            }
            if (reset) {   // a note device changed: its output ends, held keys go through the new chain
                n.fxCtlEnd(o.fxCtl);   // what a Bend or a Note LFO held on the instrument
                n.inst->allNotesOff(0); n.clearClips(); if (n.inst->chases() && E.playing.load()) { g->placeNode(n, (size_t)std::max(0L, at)); placed = true; }
                n.restoreLive(0, Q, g->sr);
            }
            // the instrument's knobs as the new scene has them (the numbers and on/off ones; the rest is the same, see instSig)
            JValue d = again ? JValue() : stInstDiff(o.instCfg(), n.instCfg(), all);
            if (!d.o.empty()) { Eng::ParMsg m; m.node = p.ni; m.kind = PK_INST; m.p = std::move(d); msgs.push_back(std::move(m)); }
            // a note sounding now (from the old clips) that the new clips do not hold the same way ends here, so nothing hangs
            // (the launch's rule, BusGraph::swapClips); one they still hold sounds on and ends at its note off
            if (!n.instByp) {
                if (!reset) k.ended += BusGraph::carryClips(n, o.notes, n.notes, at, Q, o.kmag.on, rolling);
                if (n.inst->chases() && E.playing.load() && !placed) for (size_t i = 0; i < n.notePos; i++) { const NoteEv& e = n.notes[i];   // Psy Bass's roll: a note drawn or moved over this place plays from here
                    if (e.on != 1 || e.len <= 0 || e.frame + e.len <= at || BusGraph::holds(o.notes, e, at) || n.liveHeld[e.pitch & 127]) continue;
                    if (n.heldEnabled()) {
                        if (!n.spendHeldWork()) break;
                        n.chaseNote(nullptr, e, at, 0);
                    } else n.nOnE(0, e, e.frame + e.len - at, Q, g->sr);
                }
            } else { n.inst->allNotesOff(0); n.clearClips(); }
            k.insts++;
        }
        // the delay lines: what they hold is what this track just played. A line that was not there before starts from no delay
        // and fades to its new one, so a look-ahead device added while the song plays makes no gap on the other tracks
        stLine(n.dl, o.dl, n.delay); stLine(n.headDl, o.headDl, n.head);
        if (n.inst && o.inst) { stLine(n.clipDl, o.clipDl, n.instLat); n.clipRest = o.clipRest; }
        for (int j = 0; j < 2; j++) if (o.joined[j].dl.cap()) { stLine(n.joined[j].dl, o.joined[j].dl, n.joined[j].late); n.joined[j].rest = o.joined[j].rest; }
        ears(n, o);
        stConns(old, g, o.in, n.in, again);
        if (p.inst || p.chain || devs) k.tracks++;
    }
    stConns(old, g, old->masterIn, g->masterIn, again); ears(g->masterEars, old->masterEars);
    g->eachLine([](DelayRing& r, int most, int) { r.grow(most); });   // the key lines that came along get their blocks
    g->masterNow = old->masterNow; g->fresh = old->fresh; if (again) g->master = old->master;
    if (!again && (rolling || live)) stMasterSeams(old, g, old->masterChain && g->masterChain && stAll(master, old->masterChain->size()));
    if (rolling && !again) {
        std::vector<uint8_t> was(g->nodes.size(), 0); for (const StPlan& p : plan) was[(size_t)p.ni] = 1;
        for (size_t i = 0; i < was.size(); i++) if (!was[i]) { BusNode& n = g->nodes[i]; BusGraph::clipsMeet(n, n.aclips, true, n, (long)P, g->sr); }   // a new track comes in in the middle of a recording
    }
    if (!master.empty()) k.devices += stDevices(*old->masterChain, *g->masterChain, master, -2, isDirty(old->nodes.size()), again, ghost, msgs);
    k.master = old->masterChain && g->masterChain && stAll(master, old->masterChain->size());
    if (!again && (rolling || live)) stFades(old->masterChain.get(), g->masterChain.get(), master, k.master, ghost);
    return k;
}
// command thread, before quiesce: the playback path plays out what it rendered ahead (see tbDrain); at most aheadMs + 150 ms, with a big buffer what is queued and two of its turns.
// tbDrain stays on until the audio threads are off (stDrained): a path that starts again in between (a re-arm after the edit
// before this one, a jump) renders nothing ahead, so every track stands at playFrame when the new graph takes it over (task W2-C)
static void stDrain() {
    E.tbDrainIdle = false; E.tbDrain = true; E.tbRearm = false; E.tbSem.post();   // it may nap over a full queue
    for (int i = 0; E.inRender.load() && i < 4000; i++) std::this_thread::sleep_for(std::chrono::microseconds(50));   // a callback that did not see it yet may just be arming the path
    const auto t0 = std::chrono::steady_clock::now(); const double sr = std::max(1.0, E.rate.load());
    const double lim = std::max(std::min(450.0, E.tbAheadMs.load() + 150.0), 1000.0 * (E.tbD.load() * (E.graph ? E.graph->quantum : 128) + 2.0 * E.mrB.load()) / sr);
    while (E.tbState.load() == 2 && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() < lim)
        std::this_thread::sleep_for(std::chrono::microseconds(200));
}
static void stDrained() { E.tbDrain = false; E.tbDrainIdle = false; }
// ---- end task SM (carry) ----

// task W2-C: a launch waiting for its bar on a track whose clips the edit did not change goes on waiting on the new graph, which
// plays the old clips until then (both graphs off the audio threads)
static void clipsMove(BusGraph* old, BusGraph* g, const std::vector<uint8_t>& clips) {
    std::lock_guard<std::mutex> l(E.clipM);
    for (auto& c : E.clipQ) {
        if (c->state != 0 || c->gen != E.gen || c->node < 0 || c->node >= (int)old->nodes.size()) continue;
        BusNode& o = old->nodes[(size_t)c->node]; const int k = g->find(o.id);
        if (k < 0 || (size_t)k >= clips.size() || !clips[(size_t)k]) continue;
        BusNode& n = g->nodes[(size_t)k];
        if ((o.inst != nullptr) != (n.inst != nullptr) || (!n.inst && o.aclips.empty() != n.aclips.empty())) continue;
        if (c->hasNotes) {
            n.notes = o.notes; n.cenv = o.cenv;
            n.notePos = BusGraph::firstAt(n.notes, (long)std::max(0LL, E.playFrame.load()));
            std::swap(n.leaderClips, o.leaderClips);
            std::swap(n.clipControls, o.clipControls);
            for (size_t follower : n.heldIndexFollowers) g->nodes[follower].heldIndexValid = false;
        }
        if (c->hasAc) { n.aclips = o.aclips; n.joinsSeen(); }
        c->node = k; c->gen = E.gen + 1;
    }
}

// task NB, the bridge: loads a scene at the device's rate (on the command thread), then swaps it in with the device's
// thread off the graph; the new graph continues at the old one's position. Answers what was loaded and left out.
static void bounceYield();   // parts/bounce.inc
static void frzCosts();   // parts/freeze.inc
static void frzCarry(BusGraph* old, BusGraph* g, const SceneDoc& was, const SceneDoc& now, bool rolling, bool sameHarmony);
static std::string loadDoc(const SceneDoc& doc, int how, const std::vector<uint8_t>& same = {}, const std::vector<uint8_t>& clips = {});
static void tailBegin(BusGraph* old);   // parts/setlist.inc
static void setJoin(SongHead& h);
static void headWait();
// the second half: a graph that is made takes the place of the one that plays. head: it is the next song of a set, which stands right
// after the head that sounds meanwhile (parts/setlist.inc); the song before goes on ringing in BRG's tail
static std::string loadSwap(std::unique_ptr<BusGraph> g, const SceneDoc& doc, int how, const SceneKeep& keep, const std::vector<std::string>& skipped, double ms, SongHead* head) {
    size_t devs = g->masterChain ? g->masterChain->size() : 0, insts = 0, aclips = 0;
    for (auto& n : g->nodes) { devs += n.chain ? n.chain->size() : 0; insts += n.inst ? 1 : 0; aclips += n.aclips.size(); }
    const int lat = g->sourceDelay(); const double sr = g->sr; const size_t nodes = g->nodes.size();
    // task NB, automation: the lanes against the new graph. task VE7: a project whose graph came by 'pgraph' gets the table of the
    // last 'pmap' built again for the new graph (the same handles, found by name), so its lanes and modulation play on through the
    // reload; the editor's next pmap and pgraph replace both.
    std::string amiss, aerr, pmiss, perr; int pok = 0; std::unique_ptr<ParamTable> NT;
    if (head) { E.pgOn = false; E.autoText = head->autoText; }
    if (E.pgOn && !E.pmapText.empty()) NT = pmapBuild(E.pmapText, E.pmapGen, g.get(), pmiss, pok, perr);
    Eng::AutoSet* AS = head ? std::exchange(head->as, nullptr) : E.pgOn ? resolveGraph(E.pgText, g.get(), NT.get(), amiss, aerr) : resolveAuto(E.autoText, g.get(), amiss, aerr);
    const int was = E.source.load();
    // task SM: everything that needs only the new graph is done before the device's thread is taken off (the swap is short)
    for (auto& n : g->nodes) n.specR = al::eqs::attach("trk:" + n.id);   // task RST-A: the tracks' live spectra (written only while shown)
    std::shared_ptr<al::eqs::Ring> mrs = E.mrSpec ? nullptr : al::eqs::attach("trk:@master");
    g->costsInit();   // task NB costs: the live graph times its nodes and devices
    std::string mIds = "["; std::vector<std::vector<std::string>> mDi; std::vector<std::string> mDii;   // task NB, meters: which node is which slot
    for (auto& n : g->nodes) if (n.inst) n.tapId = NoteTap::hash(n.id);
    for (size_t i = 0; i < g->nodes.size() && i < (size_t)Eng::MTN; i++) { mIds += (i ? "," : "") + jstr(g->nodes[i].id); mDi.push_back(g->nodes[i].slotIds); mDii.push_back(g->nodes[i].inst ? g->nodes[i].id : std::string()); }   // task PW 3, NB 0.79
    std::vector<StPlan> stP; std::vector<int> stM; const bool stOk = !head && (keep.live || how != SC_LOAD) && stPlan(E.graph, g.get(), stP, stM, how == SC_EDIT && !keep.live, keep.dirty);   // task SM: another song starts clean when stopped
    if (how == SC_EDIT && !stOk) return loadDoc(doc, SC_LOAD);   // its stand-ins would have nothing to stand in for (applyScene does not ask for this)
    const bool sameHarmony = stOk && E.doc.head && doc.head && sameValue((*E.doc.head)["harmony"], (*doc.head)["harmony"]);
    stDrain();   // task SM: the frames rendered ahead are played out first
    swapMoment();
    std::unique_lock<std::mutex> vl(valM);   // from here to the end of the swap no value looks for its place (before the callbacks are held: none waits for a dial)
    const int64_t swapAt = steadyNs(); E.stSwap = true; struct SW { ~SW() { E.stSwap = false; } } swGuard;
    quiesce(); stDrained();
    if (const int us = SHD.swapUs.exchange(0)) std::this_thread::sleep_for(std::chrono::microseconds(us));   // a check: a swap that takes too long
    const auto tq = std::chrono::steady_clock::now();
    if (mrs) E.mrSpec = mrs;   // task RST-A: the device's thread is off here
    BusGraph* old = E.graph;
    if (head) { tailBegin(old); old = nullptr; }
    std::shared_ptr<BusGraph> ghost(old);   // task SM: kept (emptied) while a chain it made plays on; else let go below
    const long long pf = E.playFrame.load();
    if (!head) g->seek((size_t)std::max(0LL, pf), E.playing.load());
    // task SM: the rest of the quantum that is playing was made by the old graph at the same frames: it is played out, not dropped
    if (!stOk || E.qL.size() != (size_t)g->quantum || E.qR.size() != (size_t)g->quantum) { E.qL.assign(g->quantum, 0.f); E.qR.assign(g->quantum, 0.f); E.qRead = E.qFill = 0; }
    std::vector<Eng::ParMsg> stMsgs; StKept kept;
    if (stOk && old) {
        // values that no audio thread took yet (two edits within one buffer): the playing devices get them before they move over
        { std::lock_guard<std::mutex> pl(E.parM); for (auto& m : E.parQ) if (m.gen == E.gen) parApply(old, m); }
        clipsMove(old, g.get(), keep.clips);   // a launch that waits for its bar goes on waiting
        kept = stCarry(old, g.get(), stP, stM, pf, ghost, how, keep.dirty, stMsgs);
        frzCarry(old, g.get(), E.doc, doc, E.playing.load(), sameHarmony);
    }
    if (old && !stOk) for (auto& n : g->nodes) if (n.inst && n.inst->shared())   // made anew while the song stands: a plug-in is the same one, and still holds its keys
        if (const int oi = old->find(n.id); oi >= 0) { BusNode& o = old->nodes[(size_t)oi]; if (o.inst && o.inst->shared() == n.inst->shared()) { n.inst->takeHeld(*o.inst); n.carryKeys(o); } }
    E.liveHeldN = 0;
    for (const auto& n : g->nodes) if (n.inst) E.liveHeldN += n.heldKeys();
    {   // task W2-F: the MIDI clock follows the new song's tempo changes
        std::unique_ptr<al::sync::BeatMap> bm;
        if (g->tmW.size() > 1) { bm.reset(new al::sync::BeatMap()); bm->w = g->tmW; bm->b = g->tmB; bm->end = g->tmT.back() / g->ctx.lineBpm(); }
        NPS.publish(std::move(bm));
    }
    if (how == SC_LOAD || !stOk) E.devLatDone = devLatNow();   // task NB 0.91: the new graph counts every device's latency as it stands now
    E.graph = g.release(); E.doc = doc; E.dirty.assign(E.graph->nodes.size() + 1, 0); E.loads++; E.graphLead = (double)lat;   // task NB, recording: takes are placed without the lead
    { std::lock_guard<std::mutex> cl(E.clipM); int pend = 0; for (auto& o : E.clipQ) if (o->state == 0) { if (o->gen == E.gen + 1) pend++; else { o->state = 2; E.clipDropped++; } } E.clipPend.store(pend); }   // task NB launch: the new project has its clips
    { std::lock_guard<std::mutex> pl(E.parM); E.gen++; for (auto& m : E.parQ) if (m.seq > E.parDone) E.parDone = m.seq; E.parQ.clear(); E.frzAck = E.frzSent;   // the new project has every value already
      for (auto& m : stMsgs) { m.gen = E.gen; m.seq = 0; E.parQ.push_back(std::move(m)); } E.parBin.reserve(E.parBin.size() + E.parQ.size()); }   // task SM: but a device or instrument handed over gets the knobs that differ
    if (AS && E.mgLast && !head) AS->carryFrom(*E.mgLast, false);   // task VE7: the sources go on where they were (targets are found again by the editor's next graph)
    E.drN2.store(0, std::memory_order_relaxed);
    { ParamTable* ot = E.pvTab.exchange(nullptr); pvMtWait(); delete ot; } E.pvOld.clear();   // task VE3: both audio threads are off (quiesce); task VE8: the meter thread let go: the old graph's tables go; the editor sends 'pmap' with the project
    if (NT) E.pvTab.store(NT.release());   // task VE7: the rebuilt table of a 'pgraph' project
    mgFlags(nullptr, AS); E.mgLast = AS;
    { std::lock_guard<std::mutex> l(E.mtIdM); E.mtIds = mIds + "]"; E.mtIdL.clear(); for (size_t i = 0; i < E.graph->nodes.size() && i < (size_t)Eng::MTN; i++) E.mtIdL.push_back(E.graph->nodes[i].id); E.mtGen = E.gen; E.drIds.swap(mDi); E.diIds.swap(mDii); E.dmIds = E.graph->masterIds; }
    { std::map<std::string, const void*> sp; for (auto& nd : E.graph->nodes) sp[nd.id] = &nd; al::sptap::bind(std::move(sp)); }   // the app's analyser finds its tracks in the new graph
    E.autoW.store(nullptr); delete E.autoDefer; E.autoDefer = nullptr;   // task NB H26: the playback thread is off too (quiesce)
    delete E.autoNext.exchange(nullptr); delete E.autoOld.exchange(nullptr); delete E.autoCur; E.autoCur = AS; E.autoW.store(AS); E.autoLanes = AS ? (int)AS->lanes.size() : 0;   // the device's thread is off (quiesce)
    if (VS.next != VS.song) E.playBeat = Eng::NO_PLAY;   // an unplayed request belongs to the old song
    {   // the values that came while this song was made, and those it did not have (parts/slots.inc)
        std::vector<Eng::ParMsg> mine; valsNewer(E.graph, mine); valBases(AS, 0);
        for (auto& m : mine) dirtyMarkIn(m.node, m.kind, m.slot);
        if (!mine.empty()) parSend(mine, 0);
    }
    vl.unlock();
    if (head) setJoin(*head);
    else if (!E.lvText.empty()) { std::string e; partsSet(E.lvText, e); partsTake(E.lvDevCfg); }   // Live with parts: the held tracks by their new numbers
    E.graph->played = E.plFlag; E.graph->playedN = Eng::TBN; E.graph->lowWay = &E.lowWay; E.graph->lowSlow = &E.lowSlow; plResolve();   // reduced latency
    tbAlloc(); tbResolveDecl();   // task NB H26
    dfCarry();   // the device whose difference is listened to
    lvCarry();   // the track whose devices show their level
    E.tbRearm = E.playing.load() && E.tbOn.load() && E.tbK > 0;   // task HVO: the playback path runs again from the next callback
    E.source = 4; E.stSwap = false; BRG.open = false; E.swapNs = std::max((double)(steadyNs() - swapAt), 0.5 * E.swapNs);
    dtlNow();   // Detail: whether its render still fits the song
    const double swapUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - tq).count();   // task SM: how long the device's thread was off
    (void)was;
    if (old) { old->nodes.clear(); old->masterChain.reset(); }   // task SM: the ghost keeps only its RenderContext
    ghost.reset();
    std::string plug = "";
#ifdef AL_WITH_VST3
    if (head) vst3AheadOver(true);
    const int freed = vst3Sweep();
    plug = ",\"plugins\":" + vst3TakeLog() + ",\"pluginsFreed\":" + std::to_string(freed);
    E.plugKeep = vst3Count() > 0;   // task NB RL1: every instance left after the sweep is in this project
#endif
    memStays();
    std::string sk = "["; for (size_t i = 0; i < skipped.size(); i++) sk += (i ? "," : "") + jstr(skipped[i]); sk += "]";
    E.skippedText = sk;
    return std::string("\"ok\":true,\"way\":\"") + (how == SC_EDIT ? "part" : "whole") + "\",\"nodes\":" + std::to_string(nodes) + ",\"devices\":" + std::to_string(devs) + ",\"instruments\":" + std::to_string(insts) +
           ",\"audioClips\":" + std::to_string(aclips) + ",\"rate\":" + jnum(sr) + ",\"latencyFrames\":" + std::to_string(lat) + ",\"loadMs\":" + jnum(ms) + ",\"skipped\":" + sk + plug +
           ",\"kept\":{\"tracks\":" + std::to_string(kept.tracks) + ",\"instruments\":" + std::to_string(kept.insts) + ",\"chains\":" + std::to_string(kept.chains) + ",\"devices\":" + std::to_string(kept.devices) +
           ",\"master\":" + tf(kept.master) + ",\"notesEnded\":" + std::to_string(kept.ended) + ",\"knobs\":" + std::to_string(stMsgs.size()) + "},\"swapUs\":" + jnum(std::round(swapUs)) +
           ",\"drains\":" + std::to_string(E.tbDrains.load()) + ",\"swapWaits\":" + std::to_string(E.stWaits.load()) + ",\"swapGaps\":" + std::to_string(E.stGaps.load());   // task SM
}
static std::string loadDoc(const SceneDoc& doc, int how, const std::vector<uint8_t>& same, const std::vector<uint8_t>& clips) {
    headWait();   // right after a change of songs the graph stands still for a moment
    bounceYield();   // task W1-E: a background measurement of the song as it was stops
    frzCosts();
    E.loadBusy = true; struct LB { ~LB() { E.loadBusy = false; } } lbGuard;   // task NB, item 6
    auto t0 = std::chrono::steady_clock::now();
    std::unique_ptr<BusGraph> g(new BusGraph());
    std::vector<std::string> skipped; std::string err; size_t frames = 0;
#ifdef AL_WITH_VST3
    vst3BeginLoad();
#endif
    SceneOpts o; o.lenient = true; o.sr = E.rate.load() > 0 ? E.rate.load() : 48000; o.quantum = 128; o.skipped = &skipped; o.cache = &E.audioCache;
    o.taps = true;   // task NB FX run 47: the analysis devices of the playing project report (an export's do not)
    // task W2-C: an edit makes only what it changed; everything else is a stand-in that the playing part takes the place of in the
    // swap. Stopped, a device with other numbers is made again (nothing sounds); playing, it gets them as live values.
    SceneKeep keep; keep.old = E.graph; keep.live = E.playing.load(); { std::lock_guard<std::mutex> l(valM); keep.dirty = E.dirty; } keep.same = same; keep.clips = clips;
    if (how == SC_EDIT) o.keep = &keep;
    if (!loadScene(doc, *g, frames, {}, err, o)) return "\"ok\":false,\"error\":" + jstr(err);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return loadSwap(std::move(g), doc, how, keep, skipped, ms, nullptr);
}
// a scene file (the 'project' command): the whole song from the start
static std::string loadProject(const std::string& path) {
    SceneDoc d; std::string err;
    if (!readScene(path, d, err)) return "\"ok\":false,\"error\":" + jstr(err);
    valPlan(VS.song, UINT64_MAX);
    std::string r = loadDoc(d, SC_LOAD);
    if (r.compare(0, 9, "\"ok\":true") == 0) E.projPath = path;
    return r;
}
// places in the song are counted in frames: at another rate the playhead and the loop stay at the same bar. No audio thread runs
static void placesTo(double k) {
    auto to = [k](long long x) { return x > 0 ? (long long)std::llround((double)x * k) : x; };
    E.playFrame = to(E.playFrame.load()); E.loopA = to(E.loopA.load()); E.loopB = to(E.loopB.load()); E.seekReq = to(E.seekReq.load());
    for (long long* p : {&E.lvDev.pos, &E.lvDev.a, &E.lvDev.b, &E.lvDev.old, &E.lvDev.tick, &E.lvDev.since, &E.lvDev.glide, &E.lvDev.pa, &E.lvDev.pb, &E.lvDev.poff, &E.lvDev.seamAt, &E.lvDev.seamFrom, &E.lvDev.seamTo, &E.lvDev.seamLen}) *p = to(*p);
}
static std::string loadAgain(bool rate = false) { valPlan(VS.song, 0); const SceneDoc d = E.doc; if (rate && E.graph && E.graph->sr > 0 && E.rate.load() > 0) placesTo(E.rate.load() / E.graph->sr); return loadDoc(d, rate ? SC_LOAD : SC_AGAIN); }
#include "edit.inc"
static bool numArg(const Msg& m, const char* k, double lo, double hi, bool whole, double& out, std::string& err);
static double framesPerBeat() { BusGraph* g = E.graph; const double bpm = g ? g->ctx.lineBpm() : 120; return (g ? g->sr : E.rate.load()) * 60.0 / bpm; }

