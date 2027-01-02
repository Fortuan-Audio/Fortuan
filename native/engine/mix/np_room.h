// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Room correction at the very end of what the device plays: the sweeps that measure a room, and what puts it right
// (dsp/al_roomfit.h hears it, dsp/al_roomsolve.h works out what to do). Behind every meter, so no export, stem or recording of the
// song has it.
//
//   {"cmd":"roomsweep"[,"uid":input][,"ch":0..][,"db":-60..-6][,"speakers":1..2][,"sec":2..12][,"sound":"noise"][,"through":true]}: a sweep (or noise) from each
//     speaker in turn while the input is recorded. {"ev":"roomlive"} tells about 25 times a second how it goes, {"ev":"roomsweep"}
//     what this spot sounds like. The song stops for it. The correction is off meanwhile, except with "through": a check of it.
//     With "from":"phone","rate":hz no input is opened: what a phone hears comes as {"cmd":"roomheard","pcm":16 bit in base64}, late
//     and in lumps; the sweep starts with the first of it.
//     {"cmd":"roomstop"} ends it early, without an answer. One speaker: both channels play it, a mono box.
//   {"cmd":"roomlisten","on":true[,"uid":input][,"ch":0..]}: only how loud the microphone is, as {"ev":"roomlive","step":"listen"}
//   {"cmd":"roomeq","sides":"[{\"bells\":[[hz,dB,q],...],\"gain\":-24..0,\"late\":ms,\"phase\":[...]},...]","trim":-24..0,
//     "guard":hz}: the correction from now on, faded in 20 ms; no sides = none, and then not one sample is touched. phase: the
//     timing filter (al_roomsolve.h, phaseFir), which plays everything 20 ms later; guard: nothing below it. Peaks are held under
//     the safety ceiling again, because bells move them: turned down a millisecond ahead, never bent.
//
// The device's threads neither lock nor allocate: a correction is built by who asks for it and handed over as a whole.
#pragma once
#include "../../dsp/al_base64.h"
#include "../../dsp/al_biquad.h"
#include "../../dsp/al_roomsolve.h"
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace al {
namespace np {

struct RoomSet {
    struct Side { std::vector<room::Bell> bells; double gainDb = 0, lateMs = 0; std::vector<double> phase; };
    std::vector<Side> side; double trimDb = 0, guardHz = 0;       // one side = the same for every channel
    double cross = 0;                                             // headphones: so much of the other side's low notes in each ear, 0 to 0.45 (RoomCross)
    bool any() const { return !side.empty() || cross > 0; }
};

// a filter of a few thousand samples, a block late, without a jump in the work it makes
class RoomFir {
public:
    RoomFir(const std::vector<float>& h, size_t block) : B(block), f(2 * block), X((h.size() + block - 1) / block), in(2 * block, 0.f), out(2 * block, 0.f), sum(f.bins()) {
        for (size_t p = 0; p < X.size(); p++) { std::vector<float> t(2 * B, 0.f); for (size_t i = 0; i < B && p * B + i < h.size(); i++) t[i] = h[p * B + i]; H.emplace_back(f.bins()); f.forward(t.data(), H.back().data()); X[p].assign(f.bins(), 0.f); }
    }
    float run(float x) {
        in[B + at] = x; const float y = out[B + at];
        if (++at == B) turn();
        return y;
    }
    void reset() { for (auto& v : X) std::fill(v.begin(), v.end(), std::complex<float>()); std::fill(in.begin(), in.end(), 0.f); std::fill(out.begin(), out.end(), 0.f); at = 0; }
private:
    void turn() {
        at = 0; now = (now + X.size() - 1) % X.size(); f.forward(in.data(), X[now].data()); std::fill(sum.begin(), sum.end(), std::complex<float>());
        for (size_t p = 0; p < X.size(); p++) {
            const std::complex<float>*a = X[(now + p) % X.size()].data(), *b = H[p].data();
            for (size_t k = 0; k < sum.size(); k++) sum[k] += std::complex<float>(a[k].real() * b[k].real() - a[k].imag() * b[k].imag(), a[k].real() * b[k].imag() + a[k].imag() * b[k].real());
        }
        f.inverse(sum.data(), out.data()); std::copy(in.begin() + (long)B, in.end(), in.begin());
    }
    size_t B, at = 0, now = 0; dsp::RealFft<float> f; std::vector<std::vector<std::complex<float>>> H, X; std::vector<float> in, out; std::vector<std::complex<float>> sum;
};

// Every channel under the ceiling: all of them turned down together, smoothly within the millisecond before the peak, and slowly
// back. What stays under the ceiling is not touched at all.
struct RoomCeiling {
    RoomCeiling(int channels, double rate) : D((size_t)std::max(8.0, rate / 1000)), x((size_t)channels, std::vector<float>(D, 0.f)), need(D + 1, 1.f), smooth(D, 1.f), sum((double)D), back(1 - std::exp(-1 / (0.08 * rate))) {}
    void run(float* const* v, int channels, float ceil) {
        float top = 0; for (int c = 0; c < channels; c++) top = std::max(top, std::fabs(v[c][0]));
        float g = 1; need[nat] = top > ceil ? ceil / top : 1.f; if (++nat > D) nat = 0;
        if (top > ceil) busy = true;
        if (busy) {
            const float least = *std::min_element(need.begin(), need.end());
            gain = least < gain ? least : gain + (least - gain) * back; sum += gain - smooth[at]; smooth[at] = (float)gain; g = (float)std::min(1.0, sum / (double)D);
            calm = least == 1 && gain > 0.99999 ? calm + 1 : 0; if (calm > D) free();
        }
        for (int c = 0; c < channels; c++) { float& o = x[(size_t)c][at]; const float in = v[c][0]; v[c][0] = std::clamp(o * g, -ceil, ceil); o = in; }
        if (++at == D) at = 0;
    }
    void reset() { for (auto& v : x) std::fill(v.begin(), v.end(), 0.f); std::fill(need.begin(), need.end(), 1.f); free(); }
    size_t D;
private:
    void free() { std::fill(smooth.begin(), smooth.end(), 1.f); sum = (double)D; gain = 1; calm = 0; busy = false; }
    size_t at = 0, nat = 0, calm = 0; bool busy = false; std::vector<std::vector<float>> x; std::vector<float> need, smooth; double sum, back, gain = 1;
};

// Crossfeed: on speakers each ear hears both, and the far one without its high notes, because the head is in the way. What is the
// same left and right (a voice in the middle) comes through untouched, sample for sample; nothing arrives later.
struct RoomCross {
    RoomCross(double part, double rate) : a(std::min(part, 0.45)), k(1 - std::exp(-2 * 3.14159265358979323846 * kHz / rate)) {}
    void run(float& l, float& r) { low += ((double)r - l) * k - low * k; const float d = (float)(a * low); l += d; r -= d; }
    void reset() { low = 0; }
    void flush() { if (std::fabs(low) < 1e-20) low = 0; }
    static constexpr double kHz = 700;   // as in the circuits for it since Bauer (1961)
private:
    double a, k, low = 0;
};

class RoomEq {
public:
    static constexpr int MOST = 32, CHANNELS = 8; static constexpr double kLatest = 100;   // bells and channels; ms
    ~RoomEq() { delete next.exchange(nullptr); collect(); delete cur; if (old != &none) delete old; }
    // who asks for it, never the device's thread
    void set(const RoomSet& s, double rate) { std::lock_guard<std::mutex> g(m); want = s; build(rate); }
    void prepare(double rate) { std::lock_guard<std::mutex> g(m); if (rate != built && want.any()) build(rate); }   // the device runs at another rate now
    bool on() const { return works.load(std::memory_order_relaxed); }
    double leadFrames() const { return lead.load(std::memory_order_relaxed); }   // everything is heard so much later
    bool ready(double rate) const { return !works.load() || rate == builtRate.load(); }

    // the device's thread. ceil: the safety ceiling as a linear level (above 1 = none: held at full scale)
    void process(float* const* x, int channels, int n, double rate, double ceil) {
        if (!old && next.load(std::memory_order_relaxed)) {
            if (Chain* c = next.exchange(nullptr, std::memory_order_acq_rel)) {
                old = cur ? cur : &none; cur = c; fade = 1; step = 1 / (0.02 * rate);
            }
        }
        if ((!cur || cur->plain) && !old) return;
        channels = std::min(channels, CHANNELS); bool quiet = true;
        for (int c = 0; c < channels; c++) for (int i = 0; i < n && quiet; i++) quiet = x[c][i] == 0;
        still = quiet ? still + n : 0;
        if (still > rate) { if (still - n <= rate || old) { if (cur) cur->reset(); done(); } return; }   // a second of silence: at rest
        const float top = (float)std::min(1.0, ceil);
        for (int from = 0; from < n; from += PIECE) {
            const int len = std::min<int>(PIECE, n - from); float* at[CHANNELS]; float* was[CHANNELS];
            for (int c = 0; c < channels; c++) { at[c] = x[c] + from; was[c] = tmp[c]; }
            if (old) for (int c = 0; c < channels; c++) std::copy(at[c], at[c] + len, was[c]);
            if (cur) cur->run(at, channels, len, rate, top);
            if (old) {
                old->run(was, channels, len, rate, top);
                for (int i = 0; i < len; i++) { const float f = (float)std::max(0.0, fade); for (int c = 0; c < channels; c++) at[c][i] += (was[c][i] - at[c][i]) * f; fade -= step; }
                if (fade <= 0) done();
            }
        }
        if (cur) cur->flush();
    }

private:
    struct Channel {
        std::vector<dsp::Biquad> q; double g = 1; std::vector<float> line; size_t at = 0; std::unique_ptr<RoomFir> fir;
        float run(double v) {
            v *= g; for (dsp::Biquad& b : q) v = b.run(v);
            float o = (float)v; if (fir) o = fir->run(o);
            if (!line.empty()) { std::swap(o, line[at]); if (++at == line.size()) at = 0; }
            return o;
        }
        void reset() { for (dsp::Biquad& b : q) b.reset(); std::fill(line.begin(), line.end(), 0.f); if (fir) fir->reset(); }
    };
    struct Chain {
        double rate = 0; bool plain = true; std::vector<Channel> ch; std::unique_ptr<RoomCeiling> hold; std::unique_ptr<RoomCross> cross;
        Chain* retired = nullptr;
        void run(float* const* x, int channels, int n, double r, float ceil) {
            if (plain || r != rate) return;                        // made for another rate: nothing rather than something wrong
            float* p[CHANNELS]; channels = std::min(channels, (int)ch.size());
            if (cross && channels > 1) for (int i = 0; i < n; i++) cross->run(x[0][i], x[1][i]);
            for (int c = 0; c < channels; c++) { Channel& q = ch[(size_t)c]; for (int i = 0; i < n; i++) x[c][i] = q.run(x[c][i]); }
            for (int i = 0; i < n; i++) { for (int c = 0; c < channels; c++) p[c] = x[c] + i; hold->run(p, channels, ceil); }
        }
        void reset() { for (Channel& c : ch) c.reset(); if (hold) hold->reset(); if (cross) cross->reset(); }
        void flush() { if (cross) cross->flush(); for (Channel& c : ch) for (dsp::Biquad& b : c.q) b.flushState(); }
    };
    void done() {
        if (old && old != &none) {
            Chain* head = trash.load(std::memory_order_relaxed);
            // Only this thread adds to the list. The command thread can only swap the head to nullptr.
            do { old->retired = head; } while (!trash.compare_exchange_strong(head, old, std::memory_order_release, std::memory_order_relaxed));
        }
        old = nullptr; fade = 0;
    }
    void collect() {
        Chain* head = trash.exchange(nullptr, std::memory_order_acquire);
        while (head) { Chain* next = head->retired; delete head; head = next; }
    }
    void build(double rate) {
        Chain* c = new Chain; c->rate = rate; const size_t S = want.side.size(); double late = 0;
        if (want.any() && rate > 0) {
            if (want.cross > 0) c->cross = std::make_unique<RoomCross>(want.cross, rate);
            c->plain = false; c->hold = std::make_unique<RoomCeiling>(CHANNELS, rate); bool phase = false; for (const auto& s : want.side) phase = phase || !s.phase.empty();
            const size_t block = rate > 100000 ? 1024 : rate > 50000 ? 512 : 256; const size_t mid = (size_t)std::lround(room::kPhaseMs / 1000 * rate) + block;
            for (int k = 0; k < CHANNELS; k++) {
                Channel q; const bool has = S == 1 || (size_t)k < S; static const RoomSet::Side flat; const RoomSet::Side& s = has ? want.side[S == 1 ? 0 : (size_t)k] : flat;
                q.g = std::pow(10.0, (want.trimDb + s.gainDb) / 20);
                if (has && want.guardHz > 0) for (double Q : {0.5412, 1.3066}) q.q.push_back(dsp::Biquad::highpass(want.guardHz, Q, rate));
                for (const room::Bell& b : s.bells) if (b.db != 0 && q.q.size() < (size_t)MOST + 2) {
                    const double f = std::min(b.hz, rate * 0.45);
                    q.q.push_back(b.type == 1 ? dsp::Biquad::lowShelf(f, b.q, b.db, rate) : b.type == 2 ? dsp::Biquad::highShelf(f, b.q, b.db, rate) : dsp::Biquad::trueBell(f, b.q, b.db, rate));
                }
                size_t wait = (size_t)std::llround(std::clamp(s.lateMs, 0.0, kLatest) / 1000 * rate);
                if (s.phase.size() >= 3) q.fir = std::make_unique<RoomFir>(room::phaseFir(s.phase, rate), block); else if (phase) wait += mid;
                q.line.assign(wait, 0.f); c->ch.push_back(std::move(q));
            }
            late = (double)c->hold->D + (phase ? (double)mid : 0);
        }
        built = rate; builtRate = rate; works = !c->plain; lead = late;
        collect(); delete next.exchange(c, std::memory_order_acq_rel);
    }
    static constexpr int PIECE = 256;
    std::mutex m; RoomSet want; double built = 0; std::atomic<double> builtRate{0}, lead{0}; std::atomic<bool> works{false}; std::atomic<Chain*> next{nullptr}, trash{nullptr};
    Chain *cur = nullptr, *old = nullptr, none; double fade = 0, step = 0; int64_t still = 0; float tmp[CHANNELS][PIECE] = {};   // the device's thread only
};

struct RoomSweep {
    // the command thread; the streams are open. inCh: the input channel to listen to
    void arm(double outRate, double inRate, int inCh, double level, room::Plan p, bool withCorrection, bool fromRemote = false) {
        disarm(); remote = fromRemote; early.clear(); found = false; through = withCorrection; plan = p; plan.top = std::min(room::topHz(outRate), room::topHz(inRate)); iRate = inRate; ch = std::max(0, inCh); sound.clear();
        for (int k = 0; k < plan.speakers; k++) sound.push_back(plan.sound(outRate, k, level));
        heard.assign((size_t)(plan.length() * inRate), 0.f); oPos = 0; iPos = 0; finished = false; run.store(true);
    }
    void disarm() { run.store(false); while (busyOut.load() || busyIn.load()) std::this_thread::yield(); }
    bool on() const { return run.load(std::memory_order_relaxed); }
    bool corrected() const { return through.load(std::memory_order_relaxed); }
    bool done() const { return finished.load(std::memory_order_acquire); }
    size_t have() const { return iPos.load(std::memory_order_acquire); }   // so much of data() is there, also while it runs
    const float* data() const { return heard.data(); }
    double rate() const { return iRate; }
    const room::Plan& what() const { return plan; }
    room::Spot measure() const { return have() ? room::measure(heard, iRate, plan) : room::Spot{}; }   // after disarm()

    void out(float* const* x, int channels, int n) {   // the output's thread: only the sweep sounds, once the input runs
        if (!on()) return;
        busyOut.store(true);
        if (run.load()) {
            const size_t len = live.load(std::memory_order_relaxed) && !sound.empty() ? sound[0].size() : 0;
            for (int i = 0; i < n; i++) { const bool more = oPos < len; for (int c = 0; c < channels; c++) x[c][i] = more && (sound.size() == 1 || (size_t)c < sound.size()) ? sound[sound.size() == 1 ? 0 : (size_t)c][oPos] : 0.f; oPos += more; }
        }
        busyOut.store(false);
    }
    void in(const float* const* x, int channels, int n) {   // the input's thread
        if (listens.load(std::memory_order_relaxed) && channels > 0) {
            const float* a = x[std::min(std::max(0, listenCh.load(std::memory_order_relaxed)), channels - 1)]; float p = peak.load(std::memory_order_relaxed), s = power.load(std::memory_order_relaxed);
            for (int i = 0; i < n; i++) p = std::max(p, std::fabs(a[i])), s += (a[i] * a[i] - s) * 0.0002f;
            peak.store(p, std::memory_order_relaxed); power.store(s, std::memory_order_relaxed);
        }
        if (!on() || remote.load(std::memory_order_relaxed)) return;
        busyIn.store(true);
        if (run.load()) { live.store(true); take(channels > 0 ? x[std::min(ch, channels - 1)] : nullptr, n); }
        busyIn.store(false);
    }
    // The command thread: more of what a phone hears. The sweep starts with the first of it, and comes back after an unknown while:
    // everything is held back until the first tick is found, and what lies too long before it is dropped.
    void hear(const std::vector<float>& x) {
        if (!on() || !remote.load()) return;
        busyIn.store(true);
        if (run.load() && !finished.load()) {
            live.store(true); float p = 0, s = power.load(std::memory_order_relaxed);
            for (float v : x) p = std::max(p, std::fabs(v)), s += (v * v - s) * 0.0002f;
            peak.store(std::max(p, peak.load(std::memory_order_relaxed)), std::memory_order_relaxed); power.store(s, std::memory_order_relaxed);
            if (found) take(x.data(), (int)x.size());
            else {
                early.insert(early.end(), x.begin(), x.end()); const double now = early.size() / iRate; size_t drop = 0;
                if (now > room::Plan::kTickLen + 0.3) { double strong = 0; const size_t at = room::detail::find(early, room::Plan::tick(iRate), &strong); const double t = at / iRate; found = strong > 12 && now > t + 0.3 && t > 0.3; if (found) drop = (size_t)std::max(0.0, (t - room::Plan::kTick - 0.05) * iRate); }
                if (now > 5) found = true;   // no tick: measure() says what is wrong
                if (found) { const std::vector<float> y(early.begin() + (long)drop, early.end()); early.clear(); take(y.data(), (int)y.size()); }
            }
        }
        busyIn.store(false);
    }

private:
    void take(const float* a, int n) {
        size_t at = iPos.load(std::memory_order_relaxed);
        for (int i = 0; a && i < n && at < heard.size(); i++) heard[at++] = a[i];
        iPos.store(at, std::memory_order_release);
        if (at >= heard.size()) { live.store(false); finished.store(true, std::memory_order_release); }
    }
    std::atomic<bool> remote{false}; bool found = false; std::vector<double> early;   // a phone's: the command thread only
    std::atomic<bool> run{false}, busyOut{false}, busyIn{false}, live{false}, finished{false}, through{false};
    double iRate = 48000; room::Plan plan; int ch = 0; size_t oPos = 0; std::atomic<size_t> iPos{0};
    std::vector<std::vector<float>> sound; std::vector<float> heard;
public:
    std::atomic<bool> cancel{false}, working{false}, listens{false}, waited{false}; std::atomic<int> listenCh{0}; std::atomic<float> peak{0}, power{0};
};

}  // namespace np
}  // namespace al
