// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone.
// Rest (Energy saver, 27 Dec 2026): {"cmd":"rest","on":true[,"after":5000]} or thal::setRest lets the engine sleep while the song stands.
// Once nothing has sounded for `after` milliseconds and nothing needs it, a callback writes silence and returns: no song, no plug-in, no
// listening stage; the meter thread looks 20 times a second instead of 60. The sound card stays open, so waking needs no time: every
// callback first asks whether something is wanted (restMay, atomics only), and the one that finds it does all its work, as if it had
// never rested. So the first note, Play and the count-in start at the same sample (tests/rest_check.cpp compares them).
// It never rests while the song plays, stops or records, a track is armed, an input is open (monitored, measured, kept for "before Record"),
// a key is held or rang less than ten seconds ago (liveIdle, the tail), a preview, the reference, the test sounds or a set list's change
// sounds, an export or another render runs, MIDI clock goes out, other sound cards play along (they are fed by every callback), the room is measured, or a plug-in's window shows (it draws what its process call tells it).
// Whatever a command or a typed call may change is a poke: the engine wakes and `after` starts again. Commands that only read are not.
struct Rest {
    std::atomic<bool> want{false}, now{false}; std::atomic<int> after{5000};   // want: it may; now: it does
    std::atomic<uint32_t> poke{0};
    std::atomic<uint64_t> times{0}, wakes{0}, frames{0};
    // the device's thread
    uint32_t seen = 0; long long quiet = 0;
};
static Rest RST;
static void restPoke() { RST.poke.fetch_add(1, std::memory_order_acq_rel); }
struct RestPoke { bool on; explicit RestPoke(bool o = true) : on(o) { if (on) restPoke(); } ~RestPoke() { if (on) restPoke(); } };   // before the work (an answer may wait for the device's thread) and after it
// commands that change nothing a sleeping engine would have to do; everything else wakes it
static bool restReads(const std::string& c, const Msg& m) {
    static const std::set<std::string> R = {"ping", "devices", "formats", "status", "running", "lat", "listenstate", "caps", "meters", "eqspec", "spectrum", "tap", "levels", "where", "selftest",
        "reset", "ajob", "rest", "pvsub", "pmap", "plugins", "pluglist", "plugstate", "plugparams", "plugvals", "bounce", "bouncecancel", "volume", "mute", "clock", "editor", "recoffset", "cardstat", "speakerstat"};
    return R.count(c) || (c == "outlevel" && m.flag("peek", false)) || ((c == "freeze" || c == "detail") && m.flag("state", false));
}
// the plug-in windows that show now (command thread and the main thread)
struct PlugShown {
    std::mutex m; std::map<std::string, int> w; bool app = true, behind = false; std::atomic<int> n{0};   // 0 hidden, 1 a panel in the app (hidden with it), 2 a window of its own
    void count() { int k = 0; for (auto& x : w) k += !behind && (x.second == 2 || (x.second == 1 && app)); if (k != n.exchange(k)) restPoke(); }
    void gone(const std::string& key) { std::lock_guard<std::mutex> l(m); w.erase(key); count(); }
    void did(const std::string& a, const std::string& key, bool inApp, bool show, bool shown) {   // after an 'editor' command that worked
        std::lock_guard<std::mutex> l(m);
        if (a == "open") { if (inApp) w.emplace(key, 0); else w[key] = 2; }   // a panel is hidden until its first frame
        else if (a == "frame") w[key] = show ? 1 : 0;
        else if (a == "close") w.erase(key);
        else if (a == "app") app = shown;
        else if (a == "behind" || a == "front") behind = a == "behind";
        count();
    }
};
static PlugShown gShown;

// the device's thread: may it rest now
static bool padsSound() { auto* s = gLiveSource.load(std::memory_order_acquire); return s && s->active(); }
static bool restMay() {
    auto off = [](const std::atomic<bool>& a) { return !a.load(std::memory_order_relaxed); };
    if (!RST.want.load(std::memory_order_relaxed) || E.source.load() != 4) return false;
    if (const uint32_t p = RST.poke.load(std::memory_order_acquire); p != RST.seen) { RST.seen = p; return false; }
    if (E.lvR.load(std::memory_order_relaxed) != E.lvW.load(std::memory_order_acquire) || E.lvLaterN.load(std::memory_order_relaxed)) return false;   // a key, a controller
    const int tb = E.tbState.load(std::memory_order_relaxed);
    return !E.playing.load() && E.seekReq.load() < 0 && E.fade == 0 && off(E.stopReq) && off(E.hushReq) && !E.hushPend && tb != 2 && tb != 3
        && E.liveIdle <= 0 && E.liveHeldN == 0 && E.liveGain <= 0.f && off(E.monLive) && off(E.monWant) && E.plArm.load(std::memory_order_relaxed) == 0
        && off(E.recArmed) && off(E.recOn) && off(E.inOn) && off(E.bouncing) && !BRG.busy() && !PVW.playing() && !SCR.active() && !HLD.active() && !padsSound() && !PUL.on() && RFT.idle()
        && off(SPT.on) && off(SPT.live) && off(NPT.on) && off(NPT.live) && !NPX.measures() && !KEYD.measures() && !NPW.on() && !NPHT.on() && !NPK.fed() && off(SWT.on) && off(NPS.on) && NPO.now.load(std::memory_order_relaxed) == NPO.to.load(std::memory_order_relaxed)
        && gShown.n.load(std::memory_order_relaxed) == 0;
}
// the device's thread, first thing in a callback: true = this one is silence and there is nothing else to do
static bool restStays(int frames) {
    if (!RST.now.load(std::memory_order_relaxed)) return false;
    if (restMay()) { RST.frames.fetch_add((uint64_t)frames, std::memory_order_relaxed); return true; }
    RST.quiet = 0; RST.wakes++; RST.now.store(false, std::memory_order_release);
    return false;
}
// the device's thread, last thing in a callback that worked: silent = not a sample of it could be heard
static void restCount(int frames, bool silent) {
    if (!RST.want.load(std::memory_order_relaxed)) { RST.quiet = 0; return; }
    if (!silent || !restMay()) { RST.quiet = 0; return; }
    RST.quiet += frames;
    if ((double)RST.quiet < RST.after.load(std::memory_order_relaxed) * 1e-3 * E.rate.load(std::memory_order_relaxed)) return;
    for (int i = 0; i < Eng::MTN; i++) {   // the meters read silence, also those of a plug-in that hums by itself
        Eng::MtSlot& m = E.mt[i];
        for (auto* v : {&m.pkL, &m.pkR, &m.rmsL, &m.rmsR, &m.corr, &m.tpL, &m.tpR}) v->store(0.f, std::memory_order_relaxed);
        m.luM.store(-70.f, std::memory_order_relaxed); m.luS.store(-70.f, std::memory_order_relaxed);
    }
    RST.times++; RST.now.store(true, std::memory_order_release);
}
static std::string restJson() {
    return "{\"on\":" + std::string(tf(RST.want.load())) + ",\"now\":" + tf(RST.now.load()) + ",\"after\":" + std::to_string(RST.after.load()) + ",\"times\":" + std::to_string(RST.times.load()) +
           ",\"wakes\":" + std::to_string(RST.wakes.load()) + ",\"frames\":" + std::to_string(RST.frames.load()) + ",\"windows\":" + std::to_string(gShown.n.load()) + "}";
}
