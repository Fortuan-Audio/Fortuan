// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone.
// The song's speed guard (Ilja, 31 Dec 2026: the song raced at "500 BPM" while the tempo said 145). The song moves as many frames as the
// card asks for, and is made for the rate the card said it has. When the two disagree it plays too fast or slow, so both are checked
// four times a second, not only when the system sends a notice:
//   1  the card's rate differs from the one the engine uses (a change that nobody told: e.g. between the start of the stream and the
//      start of listening): handled as the notice would have been
//   2  the card asks for far more sound per second than its rate: the stream starts again (a stream that was left running beside it);
//      still so: the measured rate is believed, not the said one (never with upsampling)
//   3  the song stays made for another rate than the engine runs at: it is made again, half a second after it is seen (the app's own
//      reopening comes first when it works)
// Play checks 1 and 3 before it starts. Too slow is left alone: that is a busy computer (drop-outs), and no rate would help.
// With E.cmdM held.
struct Pace {
    int64_t at = 0, odd = 0; uint64_t frames = 0; int fast = 0; uint32_t dev = 0; double rate = 0, believed = 0;
    std::atomic<uint64_t> fixes{0};
} gPace;
static double paceSnap(double r) {
    static const double usual[] = {8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000};
    double best = usual[0];
    for (double u : usual) if (std::fabs(u - r) < std::fabs(best - r)) best = u;
    return std::fabs(best - r) < best * 0.03 ? best : std::max(8000.0, std::min(768000.0, std::round(r)));   // a usual rate, else what was measured
}
// the card's own rate differs from the engine's (not where the measured rate is believed: there the card's word is known to be wrong)
static bool paceUntold(double card, double rate) { return card > 0 && upF() < 2 && std::fabs(card - rate) > 0.5 && !(gPace.believed > 0 && gPace.dev == E.dev && std::fabs(rate - gPace.believed) < 0.5); }
static bool paceSongOff(double rate) { return E.graph && E.doc.head && !E.recRun.load() && rate > 0 && std::fabs(E.graph->sr - rate) > 0.5; }
static void paceSong(double rate) {
    gPace.fixes++; say("{\"ev\":\"pace\",\"song\":" + jnum(E.graph->sr) + ",\"rate\":" + jnum(rate) + ",\"did\":\"made the song again\"}"); loadAgain(true);
}
// Play: the song is made for the rate the card has now, before the first frame of it
static void paceBeforePlay() {
    std::unique_lock<std::mutex> g(E.devLock, std::try_to_lock);
    if (!g.owns_lock() || !E.isOpen.load() || !E.dev || E.devGone.load() || E.source.load() != 4 || E.playing.load() || E.bouncing.load()) return;
    const double card = deviceRate(E.dev);
    if (paceUntold(card, E.rate.load()) && !E.recRun.load()) { E.rate = card; eqPrepare(card); onWatch(nullptr, "format", E.dev); }
    if (paceSongOff(E.rate.load())) paceSong(E.rate.load());
}
static void paceTick(int64_t now) {
    Pace& P = gPace;
    std::unique_lock<std::mutex> g(E.devLock, std::try_to_lock);
    if (!g.owns_lock()) return;
    if (!E.isOpen.load() || !E.dev || E.devGone.load() || E.source.load() != 4 || E.bouncing.load()) { P.at = 0; P.odd = 0; return; }
    const int f = upF(); const double rate = E.rate.load(), card = deviceRate(E.dev);
    // 1
    if (paceUntold(card, rate)) { onWatch(nullptr, "rate", E.dev); P.at = 0; return; }
    // 3
    if (paceSongOff(rate)) {
        if (!P.odd) P.odd = now;
        else if (now - P.odd >= 500000000LL) { P.odd = 0; paceSong(rate); }
    } else P.odd = 0;
    // 2, over a second at a time
    const uint64_t n = E.stream.framesTotal.load(std::memory_order_relaxed);
    if (!P.at || P.dev != E.dev || P.rate != rate || n < P.frames) { if (P.dev != E.dev) P.believed = 0; P.at = now; P.frames = n; P.dev = E.dev; P.rate = rate; P.fast = 0; return; }
    if (now - P.at < 1000000000LL) return;
    const double got = (double)(n - P.frames) / ((double)(now - P.at) * 1e-9);
    const bool long_ = now - P.at > 3000000000LL;   // the computer slept, or this thread stood: not measured
    P.at = now; P.frames = n;
    if (long_ || rate <= 0 || got < rate * 1.2) { P.fast = 0; return; }
    P.fast++;
    if (P.fast == 1) return;   // once may be a card filling its own buffer
    std::string did = "started the output again";
    if (P.fast >= 5 && f < 2) {
        const double r = paceSnap(got);
        P.believed = r; E.rate = r; eqPrepare(r); P.rate = r; P.fast = 0;
        if (E.graph && E.doc.head && !E.recRun.load()) loadAgain(true);
        did = "made the song for the measured rate";
    } else if (P.fast == 2) {
        const bool d16 = E.stream.dither16; E.stream.stop(); shieldIdle(); E.stream.dither16 = d16;
        std::string e; E.isOpen = E.stream.start(E.dev, render, nullptr, e);
        P.frames = E.stream.framesTotal.load(std::memory_order_relaxed);
    } else return;
    P.fixes++;
    say("{\"ev\":\"pace\",\"measured\":" + jnum(std::round(got)) + ",\"rate\":" + jnum(rate) + ",\"card\":" + jnum(card) + ",\"did\":" + jstr(did) + "}");
}
