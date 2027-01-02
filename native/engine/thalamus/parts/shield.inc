// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, after render.inc.
// The dropout shield (Ilja, 31 Dec 2026). A block that is not ready in time was a hole in the sound: an instrument too heavy for one
// block, a plug-in that stops to think, memory that has to come back from the disk. Now the sound card's own thread does not
// render: it hands the block to the sound thread below, waits for it, and leaves in time with whatever there is.
//   In time: the block, bit for bit, no frame later than before.
//   Not in time: the tracks that are rendered ahead (parts/twobuf.inc, about 40 ms of them are ready) play on as they are, and what
//   you play yourself, with all else that the block would have held, is carried on from its last sound (mix/carry_on.h). The late block
//   is still rendered, only not heard, so the song and every device keep their place; then the real sound is faded in again.
//   Too heavy for longer than HELD, or again and again (more than OFTEN holes in about two seconds): the song no longer runs after the clock. Every block is made while the one before it sounds (one
//   block more delay, `eased`), so one that needs 95 % of its time, too long for the way above, is whole again, and one that needs 110 %
//   leaves out a tenth, carried over, in place of everything. Two calm seconds and the delay goes.
//   The queue that is rendered ahead ran dry itself (E.gapAt): the whole sound is carried on.
// One render at a time, as ever: the card's thread renders itself only while the sound thread has nothing to do. So everything that
// belongs to "the device's thread" elsewhere belongs to whichever of the two has the block.
// It steps aside for what is bound to the card's own moment: Ableton Link, Outboards, speakers and more than one card.
//   {"cmd":"shield"[,"on":bool][,"memory":bool][,"stallMs":ms,"every":blocks]}   memory: samples stay in memory (mix/mem_lock.h); stallMs, every: a
//   check makes blocks late on purpose
#ifdef __EMSCRIPTEN__
static constexpr bool SHIELD_HERE = false;
#else
static constexpr bool SHIELD_HERE = true;
#endif
// The pretend card of the checks (common/nulldevice.cpp) takes a late block as if it came in time, and they compare every sample: there
// the shield waits as long as it takes, unless a check asks for late blocks to be late (AL_NULL_LATE, tools/native-lab/shield_check.py).
#if (!defined(__APPLE__) && !defined(AL_WASAPI) && !defined(AL_ALSA)) || defined(AL_NULL_CARD)
static bool shieldPatient() { static const bool p = std::getenv("AL_NULL_LATE") == nullptr; return p; }
#else
static constexpr bool shieldPatient() { return false; }
#endif
struct Shield {
    static constexpr int MOST = 4096, HIST = 1 << 15, LATE = 1024; static constexpr double HELD = 0.07, OFTEN = 6;   // the largest block, the sound kept, blocks that may wait
    std::atomic<bool> on{SHIELD_HERE}; std::atomic<int> want{0}, ready{0};   // want: the card whose group the sound thread is to join (+ 1), ready: the one it is in
    std::atomic<float> share{1.f};                                  // how much of a block's time the card leaves us (1 = all of it)
    // ---- the block on its way. posted belongs to the card's thread, done to the sound thread
    std::atomic<uint64_t> posted{0}, done{0}; struct Ask { int64_t ns = 0; int frames = 0; } ask[LATE];
    std::vector<float> bL, bR; int bGap = -1; LtcStamp bLtc; al::DueGate go, back; std::thread t; std::atomic<bool> run{false};
    // ---- what renderBlock says at its end (sideband of the block: the thread that has it)
    struct Side { bool fits = false, sounds = false, band = false, monitorCeiling = false;   // sounds: also in a block that was carried on
        uint64_t runNo = 0; long long end = 0; int n = 0, quantum = 128; struct { int node, late; } in[Eng::TBN]; } side;
    // ---- the card's thread
    al::howl::PeakCeiling monitorLimiter;
    std::vector<float> hL, hR, xL, xR, pL, pR, cL, cR; uint64_t hN = 0, steady = 0;   // steady: frames since the sound last jumped (then the band is not in line with it)
    al::CarryOn carry; bool carrying = false, bandOn = false; float gL = 0, gR = 0; Side from; long long gone = 0; bool eased = false; int calm = 0; double often = 0;   // eased: the last block that was asked for is still to be heard
    std::atomic<int> peek{0};   // a look at the queue that is rendered ahead: quiesce() waits for it
    std::atomic<uint64_t> shielded{0}, late{0}, gaps{0}, holes{0}, withBand{0}, easedN{0}, tookNs{0}, tookPeak{0}; std::atomic<bool> easedNow{false};
    int64_t due = 0; std::atomic<uint64_t> missed{0}, workNs{0};   // too late although the shield did its work in time: the card's own thread was woken late (nothing can cover that); and the longest it ever took to fill a hole
    std::atomic<int> stallUs{0}, swapUs{0}, stallEvery{0}; int stallN = 0;
    void make() { if (!hL.empty()) return; for (auto* v : {&hL, &hR}) v->assign(HIST, 0.f); for (auto* v : {&bL, &bR, &cL, &cR}) v->assign(MOST, 0.f); for (auto* v : {&xL, &xR, &pL, &pR}) v->assign(HIST, 0.f); carry.make(384000); }
} SHD;
static thread_local int64_t tlBlockNs = 0;
// the moment the sound card asked for the block that is being rendered (a late one is rendered some ms after that)
static int64_t blockNs() { return tlBlockNs ? tlBlockNs : steadyNs(); }
// until when a plug-in of its own process may take in that block (0: as long as it likes): seven tenths of it, the rest is for what comes after
static int64_t blockDue(int64_t askedNs, int frames) {
    if (shieldPatient()) return 0;
    const double period = frames / std::max(8000.0, E.rate.load(std::memory_order_relaxed)) * 1e9;
    return askedNs + (int64_t)(period * (SHD.easedNow.load(std::memory_order_relaxed) ? 1.7 : 0.7));   // eased: a block more
}
static bool shieldBusy() { return SHD.done.load(std::memory_order_acquire) != SHD.posted.load(std::memory_order_acquire); }   // the sound thread has a block in hand
static bool shieldWaits() { return shieldPatient(); }   // on the pretend card a block waits for whatever it needs
static bool shieldSounds() { return SHD.side.sounds; }   // something sounded in the block before: worth carrying on
static uint64_t shieldLate() { return SHD.holes.load(std::memory_order_relaxed); }

// the end of renderBlock, while the graph is still ours: whether the next block may go to the sound thread, and where the tracks that
// are rendered ahead stand
static void shieldSide(int src, bool cut) {
    Shield::Side& s = SHD.side; const bool plays = E.playing.load(std::memory_order_relaxed);
    s.monitorCeiling = src == 4 && HG.ceilingBlock;
    s.fits = src == 4 && (plays || E.fade > 0 || E.liveIdle > 0 || E.liveHeldN > 0 || E.monLive.load(std::memory_order_relaxed)) && !E.hwLive; s.sounds = s.fits || cut;
    s.band = false; BusGraph* g = E.graph;
    if (!s.fits || !plays || !g || E.fade > 0 || PUL.on() || E.tbPrime || g->liveOnly || E.waitFrames.load(std::memory_order_relaxed) > 0 || E.tbState.load(std::memory_order_acquire) != 2) return;
    s.runNo = E.tbRuns.load(std::memory_order_relaxed); s.quantum = g->quantum; s.end = (long long)E.tbR.load(std::memory_order_relaxed) * g->quantum - (E.qFill - E.qRead); s.n = 0;
    const int lead = g->masterLat + (int)eqLead();
    for (auto& c : g->masterIn) {
        if (c.send || c.pre || c.aux >= 0 || s.n >= Eng::TBN || c.from >= (int)E.cbLive.size() || E.cbLive[(size_t)c.from] || g->nodes[(size_t)c.from].spk >= 0) continue;
        s.in[s.n].node = c.from; s.in[s.n++].late = lead + (c.dl.cap() ? g->waitOf(c.late, c.from) : 0);
    }
    s.band = s.n > 0;
}
// the tracks rendered ahead, from frame `at` of the queue on, as the master hears them; false: not (all) there
static bool shieldBand(const Shield::Side& s, long long at, float* L, float* R, int n) {
    std::fill(L, L + n, 0.f); std::fill(R, R + n, 0.f);
    if (!s.band) return false;
    SHD.peek.store(1, std::memory_order_seq_cst); struct P { ~P() { SHD.peek.store(0, std::memory_order_release); } } p;   // quiesce() waits for this look
    if (E.source.load(std::memory_order_seq_cst) != 4 || E.tbState.load(std::memory_order_acquire) != 2 || E.tbRuns.load(std::memory_order_acquire) != s.runNo || E.tbK < 2) return false;
    const long long Q = s.quantum, w = (long long)E.tbW.load(std::memory_order_acquire), K = E.tbK;
    for (int k = 0; k < s.n; k++) {
        long long f = at - s.in[k].late; const size_t node = (size_t)s.in[k].node;
        for (int i = 0; i < n;) {
            const long long q = f >= 0 ? f / Q : -1; const int o = f >= 0 ? (int)(f % Q) : 0, m = (int)std::min<long long>(n - i, f >= 0 ? Q - o : -f);
            if (q >= 0) {
                if (q >= w || q <= w - K + 1) return false;
                const Eng::TbSlot& sl = E.tbQ[(size_t)(q % K)];
                if (node < sl.live.size() && !sl.live[node]) { const float* d = sl.data.data() + node * 2 * (size_t)Q + o; for (int j = 0; j < m; j++) { L[i + j] += d[j]; R[i + j] += d[Q + j]; } }
            }
            i += m; f += m;
        }
    }
    return E.tbRuns.load(std::memory_order_acquire) == s.runNo;
}
// what was heard, for the next time (the card's thread)
static void shieldKeep(const float* L, const float* R, int n) {
    for (int i = 0; i < n;) { const int a = (int)(SHD.hN & (Shield::HIST - 1)), m = std::min(n - i, Shield::HIST - a); std::memcpy(&SHD.hL[(size_t)a], L + i, sizeof(float) * (size_t)m); std::memcpy(&SHD.hR[(size_t)a], R + i, sizeof(float) * (size_t)m); i += m; SHD.hN += (uint64_t)m; }
    SHD.steady += (uint64_t)n;
}
// a hole begins now: the last sound without the tracks that go on by themselves is what is carried on. s: where they stood when the last
// good frame was made
static void shieldStart(const Shield::Side& s, bool band) {
    Shield& H = SHD; const double rate = std::max(8000.0, E.rate.load(std::memory_order_relaxed));
    const int n = std::min(std::min(al::CarryOn::past(rate), Shield::HIST / 2), (int)std::min<uint64_t>(H.hN, Shield::HIST));
    for (int i = 0; i < n; i++) { const size_t k = (size_t)((H.hN - (uint64_t)n + (uint64_t)i) & (Shield::HIST - 1)); H.xL[(size_t)i] = H.hL[k]; H.xR[(size_t)i] = H.hR[k]; }
    H.from = s; H.gone = 0; H.bandOn = false; H.gL = H.gR = 0;
    if (band && H.steady >= (uint64_t)n && shieldBand(s, s.end - n, H.pL.data(), H.pR.data(), n)) {
        auto fit = [&](const float* x, const float* b) { double xb = 0, bb = 1e-9; for (int i = 0; i < n; i++) { xb += (double)x[i] * b[i]; bb += (double)b[i] * b[i]; } return (float)std::max(0.0, std::min(4.0, xb / bb)); };
        H.gL = fit(H.xL.data(), H.pL.data()); H.gR = fit(H.xR.data(), H.pR.data()); H.bandOn = H.gL > 0 || H.gR > 0;   // how loud the master lets them through
        for (int i = 0; i < n; i++) { H.xL[(size_t)i] -= H.gL * H.pL[(size_t)i]; H.xR[(size_t)i] -= H.gR * H.pR[(size_t)i]; }
    }
    H.carry.start(H.xL.data(), H.xR.data(), n, rate); H.carrying = true;
}
static void shieldFill(float* L, float* R, int n) {   // the next n frames in place of the real ones
    Shield& H = SHD; H.carry.next(L, R, n);
    if (H.bandOn) {
        if (shieldBand(H.from, H.from.end + H.gone, H.pL.data(), H.pR.data(), n)) { for (int i = 0; i < n; i++) { L[i] += H.gL * H.pL[(size_t)i]; R[i] += H.gR * H.pR[(size_t)i]; } }
        else H.bandOn = false;   // nothing ready any more
    }
    H.gone += n;
    for (int i = 0; i < n; i++) { L[i] = std::max(-1.f, std::min(1.f, L[i])); R[i] = std::max(-1.f, std::min(1.f, R[i])); }
}
// a block that is there: the way out of a hole, and a gap that it holds itself. gap: its first silent frame, -1 none
static void shieldTidy(float* L, float* R, int n, int gap, const Shield::Side& before) {
    Shield& H = SHD;
    if (H.carrying && gap != 0) {
        const int m = std::min(gap > 0 ? gap : n, std::max(16, (int)(E.rate.load(std::memory_order_relaxed) * 0.0025)));
        shieldFill(H.cL.data(), H.cR.data(), m);
        for (int i = 0; i < m; i++) { const float k = (float)(i + 1) / (m + 1); L[i] = H.cL[(size_t)i] + (L[i] - H.cL[(size_t)i]) * k; R[i] = H.cR[(size_t)i] + (R[i] - H.cR[(size_t)i]) * k; }
        H.carrying = false;
    }
    if (gap < 0) { shieldKeep(L, R, n); return; }
    if (gap > 0) shieldKeep(L, R, gap);
    if (!H.carrying) { shieldStart(before, false); H.holes.fetch_add(1, std::memory_order_relaxed); }
    H.gaps.fetch_add(1, std::memory_order_relaxed);
    shieldFill(L + gap, R + gap, n - gap); shieldKeep(L + gap, R + gap, n - gap); H.steady = 0;
}
static void shieldTook() { if (SHD.side.runNo != SHD.from.runNo) SHD.steady = 0; SHD.from = SHD.side; }   // Play, a jump: what was heard before is not in line with the queue
static void shieldStall() {   // a check: this block comes too late
    const int every = SHD.stallEvery.load(std::memory_order_relaxed), us = SHD.stallUs.load(std::memory_order_relaxed); if (!us) return;
    if (every > 0 ? ++SHD.stallN % every == 0 : true) { if (every <= 0) SHD.stallUs = 0; const int64_t end = steadyNs() + us * 1000LL; while (steadyNs() < end) al::cpuRelax(); }
}
static void shieldThread() {
    Shield& H = SHD; WorkgroupJoin wj; int in = 0;
    while (H.run.load(std::memory_order_acquire)) {
        const uint64_t d = H.done.load(std::memory_order_relaxed);
        if (d == H.posted.load(std::memory_order_acquire)) {
            const int want = H.want.load(std::memory_order_acquire);
            if (want != in) {   // another card, or nothing to shield: in and out of its group here, never with a block in hand
                if (wj.joined) leaveDeviceWorkgroup(wj);
                in = want; std::string why;
                const bool ok = want && (joinDeviceWorkgroup((uint32_t)(want - 1), std::max(1, E.cbFrames.load()) / std::max(8000.0, E.rate.load()), wj, why) || wj.realtime);
                H.ready.store(ok ? want : 0, std::memory_order_release);   // no real-time thread to be had: the card's own thread is the better one
            }
            H.go.waitNs(1000000000); continue;
        }
        if (wj.joined && (d & 255) == 0 && workgroupCancelled(wj)) in = 0;   // (joined again when this block is out)
        const Shield::Ask a = H.ask[d % Shield::LATE]; float* out[2] = {H.bL.data(), H.bR.data()};
        const int64_t t0 = steadyNs(); tlBlockNs = a.ns; shieldStall(); renderBlock(out, a.frames); tlBlockNs = 0; H.bGap = E.gapAt; H.bLtc = gLtcStamp; { const uint64_t took = (uint64_t)(steadyNs() - t0); H.tookNs.store(took, std::memory_order_relaxed); if (took > H.tookPeak.load(std::memory_order_relaxed)) H.tookPeak.store(took, std::memory_order_relaxed); }
        H.done.store(d + 1, std::memory_order_release); H.back.open();
    }
    if (wj.joined) leaveDeviceWorkgroup(wj);
}
static void shieldRun() { if (!SHIELD_HERE || SHD.run.load()) return; SHD.make(); SHD.run = true; SHD.t = std::thread(shieldThread); }
static void shieldEnd() { if (!SHD.run.load()) return; SHD.run = false; SHD.go.open(); if (SHD.t.joinable()) SHD.t.join(); }
// the stream has stopped: a late block may still be on its way
static void shieldIdle() { for (int i = 0; SHD.run.load() && SHD.done.load(std::memory_order_acquire) != SHD.posted.load(std::memory_order_acquire) && i < 40000; i++) std::this_thread::sleep_for(std::chrono::microseconds(50)); }
// the card is gone and the song goes on without it (parts/standin.inc): what was heard last is no longer in line with the song, and a
// block still kept for the next call is old. No stream runs, so the card's side is ours
static void shieldForget() { if (!shieldBusy()) { SHD.eased = false; SHD.easedNow = false; SHD.carrying = false; SHD.bandOn = false; SHD.steady = 0; SHD.calm = 0; SHD.often = 0; } }
static std::string shieldJson() {
    Shield& H = SHD;
    return "{\"on\":" + std::string(tf(H.on.load())) + ",\"active\":" + tf(H.ready.load() != 0 && H.ready.load() == H.want.load()) + ",\"blocks\":" + std::to_string(H.shielded.load()) + ",\"holes\":" + std::to_string(H.holes.load()) + ",\"late\":" + std::to_string(H.late.load()) +
           ",\"gaps\":" + std::to_string(H.gaps.load()) + ",\"withBand\":" + std::to_string(H.withBand.load()) + ",\"eased\":" + std::to_string(H.easedN.load()) + ",\"easedNow\":" + tf(H.easedNow.load()) + ",\"missed\":" + std::to_string(H.missed.load()) + ",\"workUs\":" + std::to_string(H.workNs.load() / 1000) + "}";
}

// what the sound card calls (render, below); ltc: the block it got, for the time code, when it came in time
static bool renderShielded(float** out, int frames, LtcStamp& ltc, bool& have) {
    Shield& H = SHD; const int64_t t0 = steadyNs();
    auto direct = [&] { renderBlock(out, frames); ltc = gLtcStamp; have = true; };
    if (!H.run.load(std::memory_order_acquire) || frames > Shield::MOST) {   // no sound thread (the command line, the browser), or a block larger than any
        if (H.run.load() && H.done.load(std::memory_order_acquire) != H.posted.load(std::memory_order_relaxed)) { for (int c = 0; c < 2; c++) std::fill(out[c], out[c] + frames, 0.f); return false; }
        direct(); return H.side.monitorCeiling;
    }
    const uint64_t p = H.posted.load(std::memory_order_relaxed); const bool idle = H.done.load(std::memory_order_acquire) == p;
    const double period = frames / std::max(8000.0, E.rate.load(std::memory_order_relaxed)) * 1e9;
    auto post = [&] { H.ask[p % Shield::LATE] = {t0, frames}; H.posted.store(p + 1, std::memory_order_release); H.go.open(); };
    auto take = [&] { std::copy(H.bL.begin(), H.bL.begin() + frames, out[0]); std::copy(H.bR.begin(), H.bR.begin() + frames, out[1]); shieldTidy(out[0], out[1], frames, H.bGap, H.from); shieldTook(); ltc = H.bLtc; have = true; };
    bool fits = true;
    if (idle) {
        fits = H.on.load(std::memory_order_relaxed) && H.side.fits && frames >= 16 && !LNK.on.load(std::memory_order_relaxed) && !LNK.s && !NPK.speaks();
        const int want = fits ? (int)E.dev.load(std::memory_order_relaxed) + 1 : 0;
        if (H.want.load(std::memory_order_relaxed) != want) { H.want.store(want, std::memory_order_release); H.go.open(); }
        fits = want && H.ready.load(std::memory_order_acquire) == want;
        if (!fits && !H.eased) { const Shield::Side was = H.side; shieldStall(); direct(); shieldTidy(out[0], out[1], frames, E.gapAt, was); shieldTook(); return H.side.monitorCeiling; }
    }
    H.shielded.fetch_add(1, std::memory_order_relaxed);
    if (H.eased && idle) {   // the block asked for last time is there
        const bool same = p && H.ask[(p - 1) % Shield::LATE].frames == frames;   // (else the card changed its size in between: that one is dropped)
        H.calm = H.tookNs.load(std::memory_order_relaxed) < period * 0.6 ? H.calm + 1 : 0;
        const bool on = fits && same && H.calm * period < 2e9;
        if (same) take(); else H.steady = 0;
        H.often = 0; if (on) { post(); return H.from.monitorCeiling; }
        H.eased = false; H.easedNow = false; if (same) return H.from.monitorCeiling;
        if (!fits) { direct(); shieldTidy(out[0], out[1], frames, E.gapAt, H.from); shieldTook(); return H.side.monitorCeiling; }
    }
    {
        // the card's thread needs a moment for its own work after this: a tenth of the block, more while it upsamples, and as long as
        // filling a hole took at worst so far (at most another tenth)
        const double fill = std::min(period * 0.1, std::max(50000.0, (double)H.workNs.load(std::memory_order_relaxed)));
        const int64_t due = shieldPatient() ? t0 + 10000000000LL : t0 + (int64_t)(H.share.load(std::memory_order_relaxed) * period - std::max(150000.0, std::min(600000.0, period * 0.12)) - (E.stream.up.on() ? period * 0.15 : 0.0) - fill);
        H.due = due;
        const uint64_t mine = H.eased ? p : p + 1; if (!H.eased) post();
        for (;;) {
            if (H.done.load(std::memory_order_acquire) == mine) { if (!shieldPatient() && steadyNs() - t0 > H.share.load(std::memory_order_relaxed) * period - 40000) H.missed.fetch_add(1, std::memory_order_relaxed); H.often *= std::exp(-period / 2e9); if (!H.eased) take(); else if (H.ask[(p - 1) % Shield::LATE].frames == frames) { take(); H.calm = 0; post(); } else break; return H.from.monitorCeiling; }
            const int64_t rest = due - steadyNs(); if (rest <= 0) break;
            if (rest > al::DueGate::SLACK) H.back.waitNs(rest - al::DueGate::SLACK); else al::cpuRelax();
        }
    }
    const int64_t woke = steadyNs();
    if (!H.carrying) { shieldStart(H.from, true); H.holes.fetch_add(1, std::memory_order_relaxed); H.often += 1; if (H.bandOn) H.withBand.fetch_add(1, std::memory_order_relaxed); }
    H.late.fetch_add(1, std::memory_order_relaxed);
    shieldFill(out[0], out[1], frames); shieldKeep(out[0], out[1], frames);
    if (!H.eased && (H.often > Shield::OFTEN || H.gone > Shield::HELD * std::max(8000.0, E.rate.load(std::memory_order_relaxed)))) { H.eased = true; H.easedNow = true; H.calm = 0; H.easedN.fetch_add(1, std::memory_order_relaxed); }
    if (H.eased) { H.calm = 0; H.steady = 0; H.often = 0; }   // from here the song stands still through a hole
    const uint64_t work = (uint64_t)(steadyNs() - woke); if (work > H.workNs.load(std::memory_order_relaxed)) H.workNs.store(work, std::memory_order_relaxed);
    if (steadyNs() - t0 > period - 20000 && woke - H.due > 100000) H.missed.fetch_add(1, std::memory_order_relaxed);
    return H.from.monitorCeiling;
}

// The sound card gets the ceiling after listening, room correction and any
// dropout repair. Capture, network feeds and offline renders are upstream.
static void render(void*, float** out, int, int frames) {
    twinAlive();
    LtcStamp ltc; bool have = false;
    const bool monitored = renderShielded(out, frames, ltc, have);
    const double rate = E.rate.load(std::memory_order_relaxed);
    SHD.monitorLimiter.process(out[0], out[1], frames, rate, monitored && HG.outputEligible());
    ltcMake(have ? &ltc : nullptr, frames, rate, NPQ.leadFrames() + NPK.leadFrames());
}
