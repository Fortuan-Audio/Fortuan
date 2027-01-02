// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The way between Outboard and the sound card (30 Dec 2026): the effect (engine/core/dev_outboard.h) and the instrument (instruments/outbi.cpp)
// send sound to other outputs and notes to a MIDI output, and take what comes back from the inputs.
//
// Everything on it runs in the device's thread, except heard() (the input's) and what is named so. What comes back is read by the
// output's own clock: sample P of the output goes with sample P + shift - margin of the input's ring. shift comes from when the two
// streams' callbacks run (the earliest of the first ones: a late callback is only ever late), so the way is equally long after every
// start, to a sample or two. A note is stamped with the moment its sample plays, always the same little later (LEAD).
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "np_sound.h"

namespace al {
namespace outb {

inline uint32_t numberOf(const std::string& id) { uint32_t h = 2166136261u; for (unsigned char c : id) h = (h ^ c) * 16777619u; return h ? h : 1; }

// Measure for a synth: six short notes, and when the first sound of each comes back
struct NoteTrip {
    static constexpr int NOTES = 6; static constexpr double FIRST = .3, EVERY = .6, HOLD = .12, SECONDS = 4.2;
    void arm(double rate) { disarm(); sr = rate; heard.assign((size_t)(SECONDS * rate) + 1, 0.f); at = 0; finished = false; run.store(true); }
    void disarm() { run.store(false); while (busy.load()) std::this_thread::yield(); }
    bool measures() const { return run.load(std::memory_order_relaxed); }
    // the device's thread: play(offset, on) for each note that begins or ends in these samples, then what came back in them
    template <class Play> void block(const float* x, int n, Play&& play) {
        busy.store(true);
        if (run.load()) {
            for (int k = 0; k < NOTES; k++) for (int on = 1; on >= 0; on--) { const int64_t t = place(k) + (on ? 0 : (int64_t)(HOLD * sr)); if (t >= at && t < at + n) play((int)(t - at), on == 1); }
            for (int i = 0; i < n && at + i < (int64_t)heard.size(); i++) heard[(size_t)(at + i)] = x[i];
            at += n; if (at >= (int64_t)heard.size()) finished.store(true, std::memory_order_release);
        }
        busy.store(false);
    }
    np::RoundTrip::Result measure() const {   // after disarm()
        np::RoundTrip::Result r; std::vector<double> ms;
        for (float v : heard) r.level = std::max(r.level, (double)std::fabs(v));
        if (r.level < 1e-3) { r.level = 0; return r; }
        for (int k = 0; k < NOTES; k++) {   // the first sample that is a tenth of this note's loudest, above what was there before
            const int64_t a = place(k), b = std::min((int64_t)heard.size(), a + (int64_t)(EVERY * sr)); double top = 0, rest = 0;
            for (int64_t i = a; i < b; i++) top = std::max(top, (double)std::fabs(heard[(size_t)i]));
            for (int64_t i = a - (int64_t)(.02 * sr); i < a; i++) rest = std::max(rest, (double)std::fabs(heard[(size_t)i]));
            if (top < r.level * .2 || rest > top * .3) continue;
            const double over = std::max(top * .1, rest * 1.5);
            for (int64_t i = a; i < b; i++) if (std::fabs(heard[(size_t)i]) >= over) { ms.push_back((double)(i - a) / sr * 1000); break; }
        }
        std::sort(ms.begin(), ms.end()); if (ms.empty()) return r;
        const double mid = ms[ms.size() / 2]; double sum = 0, lo = mid, hi = mid;
        for (double v : ms) if (std::fabs(v - mid) < 6) { sum += v; r.found++; lo = std::min(lo, v); hi = std::max(hi, v); }   // MIDI and synths are not exact to the sample
        r.spread = hi - lo; r.ms = sum / std::max(1, r.found); r.ok = r.found >= 4; return r;
    }
    std::atomic<bool> finished{false};
private:
    int64_t place(int k) const { return (int64_t)std::llround((FIRST + EVERY * k) * sr); }
    std::atomic<bool> run{false}, busy{false}; double sr = 48000; int64_t at = 0; std::vector<float> heard;
};

struct Hub {
    static constexpr int PAIRS = 16, MOSTQ = 4096, CAP = 16384;
    static constexpr int SETTLE = 48;                    // callbacks of each stream before the clocks are compared
    struct Pair { std::vector<float> q[2], out[2]; int used = 0; };

    // ---- the command thread
    void make() {                                        // before the first song with an Outboard plays; never taken away again
        if (ready.load()) return;
        for (auto& p : pair) for (int c = 0; c < 2; c++) { p.q[c].assign((size_t)MOSTQ, 0.f); p.out[c].assign((size_t)CAP, 0.f); }
        ready.store(true, std::memory_order_release);
    }
    // ---- the input's thread: `at` samples were in the ring before these
    void heard(uint64_t at, int frames, int64_t ns, double rate) {
        if (!ready.load(std::memory_order_relaxed)) return;
        const uint32_t g = again.load(std::memory_order_acquire);
        if (g != inGen || at != inNext || ns - inLast > 250000000LL) { inGen = g; inCount = 0; inOrg = 1e300; inMost = 0; }
        inLast = ns; inNext = at + (uint64_t)frames;     // (another rate than the output's: the ring holds a few more or fewer)
        if (inCount < SETTLE) {
            inOrg = std::min(inOrg, (double)ns * 1e-9 * rate - (double)at); inMost = std::max(inMost, frames);
            if (++inCount == SETTLE) { org.store(inOrg, std::memory_order_relaxed); most.store(inMost, std::memory_order_relaxed); told.store(g, std::memory_order_release); }
        }
    }
    // ---- the device's thread
    void begin(int frames, int64_t ns, double rate, const float* ring_, size_t cap_, int stride_, int channels_, uint64_t written) {
        on = false;
        if (!ready.load(std::memory_order_acquire)) return;
        base += last; last = frames;
        if (ns - outLast > 250000000LL || rate != sr) restart();
        outLast = ns; sr = rate; ring = ring_; cap = cap_; stride = stride_; channels = channels_; w = written; me = std::this_thread::get_id();
        if (outCount < SETTLE) { outOrg = std::min(outOrg, (double)ns * 1e-9 * rate - (double)base); outMost = std::max(outMost, frames); outCount++; }
        else if (frames > outMost) restart();
        if (!locked && outCount >= SETTLE && told.load(std::memory_order_acquire) == again.load(std::memory_order_relaxed)) {
            // a sample of the ring and a sample of the output at the same moment, and room for a buffer of each and a little
            shift = (int64_t)std::llround(outOrg - org.load(std::memory_order_relaxed)) - (outMost + most.load(std::memory_order_relaxed) + 256 + (int64_t)(.002 * rate));
            locked = true; gaps = 0;
        }
        if (frames > CAP) return;
        for (auto& p : pair) if (p.used > 0) { p.used--; for (auto& o : p.out) std::memset(o.data(), 0, sizeof(float) * (size_t)frames); }
        n = frames; on = true;
    }
    void quantum(int i, int Q) {                         // sample i of this callback begins a quantum
        tick++; quantumAt = i; here = Q <= MOSTQ && on; if (!here) return;
        for (auto& p : pair) if (p.used > 0) for (auto& v : p.q) std::memset(v.data(), 0, sizeof(float) * (size_t)Q);
        from = base + i + shift; came = false;
        if (!locked || channels < 1 || !ring) return;
        came = from >= 0 && from + Q <= (int64_t)w && (int64_t)w - from < (int64_t)cap - CAP;
        if (!came && ++gaps > 40) restart();             // a stream started again, or two cards' clocks drifted apart
    }
    bool carries() const { return here && me == std::this_thread::get_id(); }
    bool hasOut(int p) const { return p >= 0 && p < PAIRS && 2 * p + 1 < outs && 2 * p != first; }
    bool hasIn(int c) const { return came && c >= 0 && c < std::min(channels, stride); }
    float back(int c, int k) const { return ring[(size_t)((uint64_t)(from + k) % cap) * (size_t)stride + (size_t)c]; }
    void send(int p, int k, float l, float r) { pair[p].q[0][(size_t)k] += l; pair[p].q[1][(size_t)k] += r; }
    void use(int p, int Q) {
        Pair& x = pair[p]; if (x.used <= 0) for (int c = 0; c < 2; c++) { std::memset(x.q[c].data(), 0, sizeof(float) * (size_t)Q); std::memset(x.out[c].data(), 0, sizeof(float) * (size_t)n); }
        x.used = 2;
    }
    void put(int i, int q, float gain) {                 // sample i of the callback is sample q of the quantum in hand
        if (!on || q >= MOSTQ) return;
        for (auto& p : pair) if (p.used > 0) for (int c = 0; c < 2; c++) p.out[c][(size_t)i] = p.q[c][(size_t)q] * gain;
    }
    template <class Slip> void slipped(Slip&& f) { if (on) for (auto& p : pair) if (p.used > 0) for (auto& o : p.out) f(o.data()); }
    const float* channel(int c, int all, int frames, int main) {   // after the song is rendered, for each output of the card
        outs = all; first = main;
        if (!on || frames > n || c / 2 >= PAIRS || !hasOut(c / 2) || pair[c / 2].used <= 0) return nullptr;
        float* o = pair[c / 2].out[c & 1].data();
        for (int i = 0; i < frames; i++) o[i] = !std::isfinite(o[i]) ? 0.f : std::max(-1.f, std::min(1.f, o[i]));
        return o;
    }
    void restart() { again.fetch_add(1, std::memory_order_release); outCount = 0; outOrg = 1e300; outMost = 0; locked = false; }

    std::atomic<bool> ready{false};
    std::atomic<uint32_t> who{0};                     // Measure: the device it runs in (its name's number)
    np::RoundTrip trip; NoteTrip notes;
    std::atomic<uint32_t> moved{0};                      // a Delay changed: delay compensation is out of date

    // ---- notes to MIDI outputs. The device's thread writes, one thread of the app takes them out and sends each at its time
    static constexpr int64_t LEAD = 4000000;             // ns: every note leaves this much after its sample, so none is late
    struct Note { int64_t ns = 0; int port = 0; uint8_t b[3] = {}; };
    int portOf(const std::string& name) { std::lock_guard<std::mutex> g(portM); for (size_t i = 0; i < ports.size(); i++) if (ports[i] == name) return (int)i; ports.push_back(name); return (int)ports.size() - 1; }   // loading threads
    std::string portName(int i) { std::lock_guard<std::mutex> g(portM); return i >= 0 && i < (int)ports.size() ? ports[(size_t)i] : std::string(); }
    int64_t timeOf(int off) const { return outLast + (int64_t)(((double)quantumAt + off) / std::max(1.0, sr) * 1e9) + LEAD; }
    bool play(int64_t ns, int port, uint8_t a, uint8_t b, uint8_t c) {
        const uint64_t k = nw.load(std::memory_order_relaxed); if (k - nr.load(std::memory_order_acquire) >= NOTES) return false;
        Note& x = note[k % NOTES]; x.ns = ns; x.port = port; x.b[0] = a; x.b[1] = b; x.b[2] = c; nw.store(k + 1, std::memory_order_release);
        return true;
    }
    void bye(const Note& n) { std::lock_guard<std::mutex> g(portM); byes.push_back(n); }   // an instrument that goes away: its keys end (any thread but the audio's)
    size_t take(std::vector<Note>& v) {                  // the app's thread
        uint64_t k = nr.load(std::memory_order_relaxed); const uint64_t e = nw.load(std::memory_order_acquire); const size_t had = v.size();
        for (; k < e; k++) v.push_back(note[k % NOTES]);
        nr.store(k, std::memory_order_release);
        { std::lock_guard<std::mutex> g(portM); v.insert(v.end(), byes.begin(), byes.end()); byes.clear(); }
        return v.size() - had;
    }
    uint32_t tick = 0;
private:
    static constexpr uint64_t NOTES = 2048; Note note[NOTES]; std::atomic<uint64_t> nw{0}, nr{0}; std::mutex portM; std::vector<std::string> ports; std::vector<Note> byes; int quantumAt = 0;
    Pair pair[PAIRS];
    // the input's thread
    uint32_t inGen = 0xffffffffu; int inCount = 0, inMost = 0; double inOrg = 1e300; int64_t inLast = 0; uint64_t inNext = 0;
    std::atomic<double> org{0}; std::atomic<int> most{0}; std::atomic<uint32_t> told{0xfffffffeu}, again{0};
    // the device's
    const float* ring = nullptr; size_t cap = 1; int stride = 1, channels = 0; uint64_t w = 0; std::thread::id me;
    int64_t base = 0, last = 0, outLast = 0, shift = 0, from = 0; double sr = 0, outOrg = 1e300; int outCount = 0, outMost = 0, gaps = 0, n = 0, outs = 2, first = 0;
    bool on = false, here = false, locked = false, came = false;
};
inline Hub& hub() { static Hub h; return h; }
inline Hub& hubMade = hub();   // when the program starts, not at the first block on the sound thread


}  // namespace outb
}  // namespace al
