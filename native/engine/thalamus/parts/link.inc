// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone.
// Ableton Link on the device's thread: where mix/np_link.h meets the song that plays. The network's half is thalamus/link.cpp.
static constexpr int LINK_MOST = 16;                 // samples more than asked for that a callback may make
static float gSlip[4][8192 + LINK_MOST];
static uint64_t gLinkLoads = 0; static double gLinkNext = 0;   // the song the last callback played, and the beat it ended at
static bool gLinkPend = false;                       // a start or a jump whose first sample was not made yet
static double linkBeats(double frame) { const double b = frame / E.outFpb.load(std::memory_order_relaxed); const al::sync::BeatMap* m = NPS.cur.get(); return m ? m->beat(b) : b; }   // the song's own beats
static bool linkMayJump() { return !E.lvDev.on && !E.lvHead && !BRG.busy(); }   // Live with parts and a set list keep their own places

static bool linkBegin(int frames) {
    if (!LNK.on.load(std::memory_order_relaxed) && !LNK.s) return false;
    if (!LNK.begin(frames, E.rate.load(std::memory_order_relaxed), E.outLat.load(std::memory_order_relaxed))) return false;
    BusGraph* g = E.graph; if (!g) return true;
    NPS.takeMap();
    const double line = g->ctx.lineBpm(), fpb = g->sr * 60.0 / line; E.outFpb.store(fpb);
    const double f = (double)std::max(0LL, E.playFrame.load(std::memory_order_relaxed) - (E.playing.load() ? E.qFill - E.qRead : 0));
    LNK.tempo(NPS.cur ? line * (linkBeats(f + 1) - linkBeats(f)) * fpb : line);
    return true;
}
// Play or a jump to graph frame sk: the wait goes into waitFrames, the answer is the frame to start at
static long long linkStart(BusGraph* g, long long sk) {
    E.outFpb.store(g->sr * 60.0 / g->ctx.lineBpm());
    const double beat = linkBeats((double)sk), fpb = E.outFpb.load();
    const auto st = LNK.start(beat, (double)E.waitFrames.load(), E.graphLead.load(), linkMayJump());
    E.waitFrames = (long long)std::llround(st.wait); gLinkPend = true;
    if (st.shift <= 0) return sk;
    const al::sync::BeatMap* m = NPS.cur.get(); const double q = LNK.bar.load();
    auto frame = [&](double b) { return (long long)std::llround((m ? m->line(b) : b) * fpb); };
    long long to = frame(beat + st.shift); const long long la = E.loopA.load(), lb = E.loopB.load();
    if (la >= 0 && lb > la && sk < lb && to >= lb) {        // past the loop's end: the bar before, or as far into the loop
        const long long before = beat + st.shift >= q ? frame(beat + st.shift - q) : -1;
        to = before >= la ? before : la + (to - la) % (lb - la);
    }
    return to;
}
// a block of `frames` from `made` frames of the song: it gains or gives back a few samples without a click (Link, time code)
static void slipRender(float** out, int frames, int made, const al::PerformedClock& pads) {
    if (E.monLive.load(std::memory_order_relaxed)) LNK.input += made - frames;   // what listens takes as much more, or less, of its input
    renderProject(gSlip[2], gSlip[3], made, pads); for (int c = 0; c < 2; c++) al::link::slip(gSlip[2 + c], made, out[c], frames);
    NPB.slip(made, frames, gSlip[1]); LKB.slip(made, frames, gSlip[1]);
    outb::hub().slipped([&](float* o) { al::link::slip(o, made, gSlip[1], frames); std::copy(gSlip[1], gSlip[1] + frames, o); });
}
static void linkRender(BusGraph* g, float** out, int frames, const al::PerformedClock& pads) {
    const bool on = E.playing.load(), jump = E.seekReq.load() >= 0; int made = frames; bool again = false;
    if (on && !jump && E.waitFrames.load() > 0 && !E.lvHead) E.waitFrames = (long long)std::llround(LNK.waitOn((double)E.waitFrames.load()));
    if (on && !jump && !gLinkPend && g) {
        if (gLinkLoads != E.loads) LNK.moved(linkBeats((double)(E.playFrame.load() - (E.qFill - E.qRead))) - gLinkNext);   // a new tempo may move it
        const bool rec = E.recArmed.load() || E.recOn.load();
        const int k = LNK.slipFor(frames, E.fade == 0 && !E.stopReq.load() && frames >= 32 && frames <= 8192, linkMayJump() && !rec, again);
        made += std::max(-frames / 4, std::min(k, LINK_MOST));
        if (again) { const long long behind = E.qFill - E.qRead; E.seekReq = E.lvDev.loop ? E.lvDev.placeAgo(behind) : std::max(0LL, E.playFrame.load() - behind); }
    }
    const long long wait = std::max(0LL, E.waitFrames.load());
    if (made == frames) renderProject(out[0], out[1], frames, pads);
    else slipRender(out, frames, made, pads);
    if (!g || !E.playing.load() || !E.madeN) return;
    const long long now = E.playFrame.load() - (E.qFill - E.qRead);                       // the next frame to hand out
    gLinkLoads = E.loads; gLinkNext = linkBeats((double)now);
    if (gLinkPend) {
        gLinkPend = false;
        const int at = E.startOff >= 0 ? E.startOff : wait < frames ? (int)wait : frames - E.madeN;
        const double f0 = E.startOff >= 0 ? (double)E.startFrame : (double)(now - E.madeN);
        LNK.went(at, linkBeats(f0), linkBeats(f0 + E.madeN) - linkBeats(f0), E.graphLead.load());
    } else { const double f0 = (double)std::max(0LL, now - E.madeN); LNK.went(-1, 0, linkBeats(f0 + E.madeN) - linkBeats(f0), E.graphLead.load()); }
}
// to whoever listens (mix/np_link_audio.h): channel 0 the mix, 1 to 4 the copies. With the beat they are heard at
static void linkSend(float* const* out, int frames) {
    if (!LNK.s || !LNK.s->sends()) return;
    const double rate = E.rate.load(std::memory_order_relaxed), beat = LNK.beatAt(0), bar = LNK.bar.load(std::memory_order_relaxed);
    LNK.s->send(0, out[0], out[1], frames, beat, bar, rate);
    if (float* const* t = LKB.done(1)) for (int k = 0; k < al::np::Buses::N; k++) LNK.s->send(1 + k, t[2 * k], t[2 * k + 1], frames, beat, bar, rate);
}
