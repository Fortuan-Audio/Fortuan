// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone.
// Audio time code, LTC (mix/np_ltc.h; Ilja, 31 Dec 2026).
//   Send    one output of the device carries the song's time as sound. It is made on the card's thread, around the dropout shield:
//           a block that comes late does not stop it (it runs on by itself and is put right by the next good block). It passes
//           no fader, limiter or room correction, and lines up with what is heard of the song.
//   Follow  one input is read on the input's thread. The app starts, stops and jumps the song (rest/ltc_sync.cpp); small drift
//           between the two clocks is taken up here, one or two samples a block, so the song never clicks into place.
struct LtcStamp { bool playing = false; long long f0 = 0; int k = 0; int64_t askedNs = 0; };   // of one block: its first song frame, from sample k on
struct LtcPort {
    static constexpr int MOST = 16384;
    std::atomic<bool> send{false}, follow{false};
    std::atomic<int> out{1}, rate{al::ltc::k25}, in{0};
    std::atomic<float> amp{0.25f}, inPeak{0}; std::atomic<int> outChans{0}, inChans{0};
    std::atomic<double> startSec{0}, sendLate{0}, followLate{0}, freewheel{0.5};
    // the card's thread
    al::ltc::Gen gen; double pos = 0; bool rolling = false; std::vector<float> buf = std::vector<float>(MOST, 0.f);
    std::atomic<double> sentSec{-1};
    // the input's thread; what it found is published below (zero: time code = zero + the steady clock, in seconds)
    al::ltc::Reader reader; al::ltc::Chase chase; std::atomic<bool> fresh{true};
    std::atomic<bool> locked{false}; std::atomic<double> zero{0}; std::atomic<int> heardRate{al::ltc::k25}; std::atomic<int64_t> goodNs{0};
    // the thread that has the block: how far the song is from the time code (seconds, above 0 = behind)
    double err = 0; bool steering = false; std::atomic<double> errSec{0}; std::atomic<bool> chasing{false}; std::atomic<uint64_t> slips{0};
} static LTC;
static LtcStamp gLtcStamp;   // written by renderBlock, read by whoever gets the block

// the input's thread: sample i arrived (latencyFrames - i) samples before nowNs
static void ltcHear(const float* const* in, int ch, int frames, int64_t nowNs, double sr, double latencyFrames) {
    LtcPort& L = LTC; if (!(sr > 0)) return;
    L.inChans.store(ch, std::memory_order_relaxed);
    const int channel = L.in.load(std::memory_order_relaxed);
    if (channel < 0 || channel >= ch) {
        L.fresh.store(true, std::memory_order_relaxed);
        L.inPeak.store(0, std::memory_order_relaxed);
        L.locked.store(false, std::memory_order_release);
        return;
    }
    if (L.fresh.exchange(false, std::memory_order_acq_rel) || L.reader.sr != sr) { L.reader.reset(sr); L.chase.reset(); }
    L.chase.freewheel = L.freewheel.load(std::memory_order_relaxed);
    const float* x = in[channel];
    const double now = (double)nowNs * 1e-9;
    float pk = 0;
    for (int i = 0; i < frames; i++) {
        pk = std::max(pk, std::fabs(x[i]));
        if (L.reader.feed(x[i])) L.chase.frame(L.reader.tc, L.reader.rate, now - (latencyFrames - i + L.reader.since) / sr);
    }
    L.inPeak.store(std::max(pk, L.inPeak.load(std::memory_order_relaxed) * 0.8f), std::memory_order_relaxed);
    const bool on = L.chase.running(now);
    if (on) { L.zero.store(L.chase.value - L.chase.at, std::memory_order_relaxed); L.heardRate.store(L.chase.rate, std::memory_order_relaxed); L.goodNs.store((int64_t)(L.chase.good * 1e9), std::memory_order_relaxed); }
    L.locked.store(on, std::memory_order_release);
}
// is the time code there (also when the input stopped calling altogether)
static bool ltcLocked(int64_t nowNs) {
    return LTC.follow.load(std::memory_order_relaxed) && LTC.locked.load(std::memory_order_acquire)
        && (double)(nowNs - LTC.goodNs.load(std::memory_order_relaxed)) * 1e-9 < LTC.freewheel.load(std::memory_order_relaxed) + 0.2;
}
// how many samples more (or fewer) this block should make, to close in on the time code
static int ltcSlip(int frames, bool may) {
    LtcPort& L = LTC;
    if (!L.follow.load(std::memory_order_relaxed) || !may || !L.chasing.load(std::memory_order_relaxed) || frames < 32 || frames > 8192) { L.steering = false; return 0; }
    const double a = std::fabs(L.err);
    if (a > 0.0015) L.steering = true; else if (a < 0.0003) L.steering = false;
    if (!L.steering || a > 0.25) return 0;   // that far apart is a jump, which the app makes
    const int k = a > 0.008 ? 2 : 1;
    L.slips.fetch_add((uint64_t)k, std::memory_order_relaxed);
    return L.err > 0 ? k : -k;
}
// the end of a block, on the thread that made it. heardFrame: the song frame heard outLat samples after it was asked for
static void ltcMeasure(const LtcStamp& s, double heardFrame, double outLat, double rate, int frames) {
    LtcPort& L = LTC;
    if (!s.playing || !ltcLocked(s.askedNs) || !(rate > 0)) { L.chasing.store(false, std::memory_order_relaxed); L.err = 0; return; }
    const double tc = L.zero.load(std::memory_order_relaxed) + ((double)s.askedNs * 1e-9 + (outLat + s.k) / rate);
    const double e = tc - (L.startSec.load(std::memory_order_relaxed) + L.followLate.load(std::memory_order_relaxed) + heardFrame / rate);
    const double w = std::min(1.0, frames / rate / 0.15);   // smoothed over about 150 ms: the callbacks' own unevenness stays out
    L.err = L.chasing.load(std::memory_order_relaxed) && std::fabs(e - L.err) < 0.05 ? L.err + (e - L.err) * w : e;
    L.chasing.store(true, std::memory_order_relaxed); L.errSec.store(L.err, std::memory_order_relaxed);
}
// the card's thread: this block's time code. s: null when the block came too late, then the time code runs on. lead: how much later
// the song's sound leaves than it was made (room correction, several cards); the time code goes out as much later
static void ltcMake(const LtcStamp* s, int frames, double rate, double lead) {
    LtcPort& L = LTC; if (!L.send.load(std::memory_order_relaxed) || frames > LtcPort::MOST || !(rate > 0)) { L.rolling = false; return; }
    int k = 0;
    if (s) { L.rolling = s->playing; k = std::max(0, std::min(frames, s->k)); if (s->playing) L.pos = (double)(s->f0 - k); }
    float* o = L.buf.data();
    if (!L.rolling) { std::fill(o, o + frames, 0.f); L.sentSec.store(-1, std::memory_order_relaxed); return; }
    L.gen.rate = L.rate.load(std::memory_order_relaxed);
    const double t0 = L.startSec.load(std::memory_order_relaxed) - L.sendLate.load(std::memory_order_relaxed) + (L.pos - lead) / rate;
    const float amp = L.amp.load(std::memory_order_relaxed);
    for (int i = 0; i < frames; i++) o[i] = i < k ? 0.f : amp * L.gen.at(t0 + i / rate);
    L.sentSec.store(t0 + frames / rate, std::memory_order_relaxed);
    L.pos += frames;
}
static const float* ltcChannel(int ch, int chans, int n) { LTC.outChans.store(chans, std::memory_order_relaxed); return LTC.send.load(std::memory_order_relaxed) && ch == LTC.out.load(std::memory_order_relaxed) && n <= LtcPort::MOST ? LTC.buf.data() : nullptr; }
