// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The Looper ('loopr'), 30 Dec 2026: a pedal for playing live. It records what comes in, plays it round and round, and records more
// on top. Its buttons are numbers, so that a pad, a foot switch or a lane can press them:
//   go     nothing yet: record. Recording: play it. Playing: record on top. On top: only play. Stopped: play from the start
//   halt   stop, and play again from the start; while recording: forget it
//   undo   takes away what was last recorded on top, and brings it back
//   wipe   empties it
// A press is a change to a number above 0: a pad that sends 127 and then 0 presses once. What stands there when the song is
// opened is no press.
//   sync   now, on the next beat, on the next bar: when a recording begins and ends (its length is then whole beats)
//   speed  half, one, double: as a tape, the pitch goes along
//   rev    backwards
//   keep   % of what is there that stays with each round while it records on top
//   early  ms: how much later than heard the sound comes in (a microphone, a slow sound card); it is put back by that
//   lev    dB, the loop; dry %, what comes in
// The loop lives in a Tape that the device only holds: an edit of the song, Stop and Play make devices again, and the new one with
// the same id goes on with the same Tape. Only the song that plays has them (RenderContext::taps): an export lets the sound pass.
// Real-time rules: the memory comes from ready() (one minute, calloc: pages are taken as they fill); process() does not
// allocate or lock.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "bars.h"
#include "device.h"

namespace al {
namespace loopr {

enum State { Empty, Waiting, Recording, Playing, Over, Stopped };
constexpr double kMost = 60;      // seconds
constexpr int kChunk = 1024;      // frames per peak of the picture
constexpr int kBins = 48;

struct Tape {
    using Mem = std::unique_ptr<float, void (*)(void*)>;
    static Mem mem(size_t n) { return Mem((float*)std::calloc(n, sizeof(float)), std::free); }
    const double sr; const int room, tail;
    Mem now, old; std::vector<float> peak;       // stereo, frame by frame; old: as it was before the last layer, where that layer is
    State st = Empty, next = Empty; double at = 0;      // next: what happens at beat `at` (st == next: nothing waits)
    int len = 0, made = 0;                       // frames; made: frames recorded so far (with the tail past the end)
    int madeAtClockChange = 0; bool lastRoll = false, lastPads = false;
    double pos = 0; bool joined = true; int join = 0;   // join: how much of the seam is blended
    // the last layer: from `from`, `done` frames on in direction `way`; undone: it is not heard
    int from = 0, done = 0, way = 1; bool undone = false; double un = 0; int settle = -1;
    double g = 0, over = 0;                      // the loop's and the layer's fade, 0..1
    int speed = 1; bool rev = false; double wSpeed = 1; bool wRev = false, reset = false, relock = false; double to = 0;
    double seen[4] = {0, 0, 0, 0}; bool known = false;
    double startBeat = 0, beats = 0, lastBeat = NAN, inL = 0, inR = 0; int wrote = -1, wk = 0; uint32_t seq = 0;
    explicit Tape(double rate) : sr(rate), room((int)(kMost * rate)), tail((int)(.006 * rate)), now(mem((size_t)(room + tail + 8) * 2)), old(mem((size_t)(room + tail + 8) * 2)), peak((size_t)(room / kChunk + 2), 0.f) {}
    bool ok() const { return now && old; }
};
struct Shelf {   // the tapes by device id. One that no device holds any more is let go after eight others came
    std::mutex m; std::vector<std::pair<std::string, std::shared_ptr<Tape>>> list;
    std::shared_ptr<Tape> of(const std::string& id, double sr) {
        std::lock_guard<std::mutex> l(m);
        for (size_t i = 0; i < list.size(); i++) if (list[i].first == id) {
            auto t = list[i]; list.erase(list.begin() + (long)i);
            if (t.second->sr == sr) { list.push_back(t); return t.second; }
            break;
        }
        int spare = 0; for (auto& t : list) spare += t.second.use_count() == 1;
        for (size_t i = 0; i < list.size() && spare > 7;) if (list[i].second.use_count() == 1) { list.erase(list.begin() + (long)i); spare--; } else i++;
        auto t = std::make_shared<Tape>(sr); if (!t->ok()) return nullptr;
        list.push_back({id, t}); return t;
    }
};
inline Shelf& shelf() { static Shelf s; return s; }

struct Looper : Processor {
    RenderContext& c; const double sr; std::shared_ptr<Tape> T;
    double lev = 1, dry = 1, levT = 1, dryT = 1, a, step; int sync = 2, early = 0; double keep = 1; bool first = true;
    explicit Looper(RenderContext& x) : c(x), sr(x.sampleRate), a(1 - std::exp(-1 / (.01 * x.sampleRate))), step(1 / (.004 * x.sampleRate)) {}
    void ready() override {
        const JValue& id = p.at("_nbid");
        if (!T && c.taps && id.t == JValue::String && !id.s.empty()) T = shelf().of(id.s, sr);
        read();
    }
    void set(const JValue& np) override { Processor::set(np); read(); }
    void read() {
        levT = std::pow(10., std::min(12., std::max(-60., p.nnNum("lev", 0))) / 20); if (p.nnNum("lev", 0) <= -59.9) levT = 0;
        dryT = std::min(1., std::max(0., p.nnNum("dry", 100) / 100)); keep = std::min(1., std::max(0., p.nnNum("keep", 100) / 100));
        const auto one = [&](const char* k, const char* a, const char* b, int d) { const JValue& v = p.at(k); return v.t == JValue::String ? v.s == a ? 0 : v.s == b ? 1 : 2 : (int)std::lround(p.nnNum(k, d)); };
        sync = one("sync", "now", "beat", 2); early = (int)(std::min(250., std::max(0., p.nnNum("early", 0))) * .001 * sr);
        if (first) { lev = levT; dry = dryT; first = false; }
        if (!T) return;
        Tape& t = *T; const int sp = one("speed", "half", "one", 1); t.wSpeed = sp <= 0 ? .5 : sp == 1 ? 1 : 2; t.wRev = p.truthy("rev");
        static const char* const k[4] = {"go", "halt", "undo", "wipe"}; double v[4]; bool hit[4];
        for (int i = 0; i < 4; i++) { v[i] = p.nnNum(k[i], 0); hit[i] = t.known && v[i] != t.seen[i] && v[i] > 0; t.seen[i] = v[i]; }
        t.known = true;
        if (hit[3]) { wants |= 8; } if (hit[2]) wants |= 4; if (hit[1]) wants |= 2; if (hit[0]) wants |= 1;
    }
    int wants = 0;   // presses for the next block (the thread that plays sets the numbers and plays, one after the other)

    bool runsOnSilence() const override { return T && T->st != Empty; }
    // ---- where the song is
    double perFrame() const { const double b = c.bpm; return (b > 1 ? b : 120) / 60 / sr; }
    double beatNow() const { return (double)c.beat0 + ((double)c.currentFrame + winOff) * perFrame(); }
    bool rolls() const { return RenderContext::performedRolling() && sync > 0; }
    double edge(double b) const {   // the next beat or bar from b on
        if (sync == 1) return std::ceil(b - 1e-6);
        if (const Bars* bars = RenderContext::performedBars()) { const auto q = bars->at(b); return b - q.start < 1e-6 ? q.start : q.start + q.n * 4. / q.d; }
        return std::ceil(b / 4 - 1e-6) * 4;
    }
    double last(double b) const {   // the one before it
        if (sync == 1) return std::floor(b + 1e-6);
        if (const Bars* bars = RenderContext::performedBars()) return bars->at(b).start;
        return std::floor(b / 4 + 1e-6) * 4;
    }
    void presses(double b) {
        Tape& t = *T; const int w = wants; wants = 0;
        if (w & 8) { t.next = Empty; t.reset = t.g > 0; if (!t.reset) empty(); else t.st = Stopped; return; }
        if ((w & 4) && t.len && t.done && t.st != Over && t.settle < 0) t.undone = !t.undone;
        if (w & 2) {
            if (t.st == Waiting || t.st == Recording) { empty(); return; }
            if (t.st == Playing || t.st == Over) { t.st = t.next = Stopped; }
            else if (t.st == Stopped && t.len) begin(b);
            return;
        }
        if (!(w & 1)) return;
        if (t.st == Empty) { t.st = Waiting; t.next = Recording; t.at = rolls() ? edge(b) : -1e18; }
        else if (t.st == Waiting) empty();
        else if (t.st == Recording) {
            if (t.next != Recording) return;
            t.next = Playing; t.at = -1e18;
            if (rolls() && !std::isnan(t.startBeat)) {   // pressed a little late: it ends where it was meant to
                const double e = last(b), late = b - e; t.at = late < .3 * (sync == 1 ? .5 : 1) && e > t.startBeat + .5 ? e : edge(b);
                if (t.at < t.startBeat + .5) t.at = edge(t.startBeat + .75);
            }
        }
        else if (t.st == Playing) { if (t.undone) { t.settle = 0; } t.st = t.next = Over; t.wrote = -1; if (t.settle < 0) layer(); }
        else if (t.st == Over) t.st = t.next = Playing;
        else if (t.st == Stopped && t.len) begin(b);
    }
    void layer() { Tape& t = *T; t.done = 0; t.from = -1; t.undone = false; t.un = 0; }
    void empty() { Tape& t = *T; t.st = t.next = Empty; t.len = t.made = 0; t.pos = 0; t.done = 0; t.settle = -1; t.undone = false; t.un = 0; t.g = t.over = 0; t.reset = t.relock = false; t.join = 0; t.joined = true; t.beats = 0; std::fill(t.peak.begin(), t.peak.end(), 0.f); }
    void begin(double b) {   // from the start; in time with the song where the loop has a place in it
        Tape& t = *T; t.st = t.next = Playing; t.g = 0; t.pos = 0;
        if (rolls() && t.beats > 0) t.pos = place(b);
    }
    double place(double b) const { const Tape& t = *T; double q = (b - t.startBeat) / t.beats; q -= std::floor(q); return q * t.len; }
    void close(int length, double b0, double b1) {
        Tape& t = *T; t.len = std::max(std::min(length, t.room), t.tail * 3); t.beats = rolls() && !std::isnan(b0) ? b1 - b0 : 0; t.join = 0; t.joined = false;
        t.st = t.next = Playing; t.g = 0;
        t.speed = 1; t.rev = false;
    }
    // ---- one frame
    static float* frame(float* m, int i) { return m + (size_t)i * 2; }
    bool inLayer(int i) const { const Tape& t = *T; if (t.done <= 0) return false; if (t.done >= t.len) return true; int d = (i - t.from) * t.way; if (d < 0) d += t.len; return d < t.done; }
    void at(int i, double& l, double& r) const {
        const Tape& t = *T; i %= t.len; if (i < 0) i += t.len;
        const float* n = frame(t.now.get(), i); l = n[0]; r = n[1];
        if (t.un > 0 && inLayer(i)) { const float* o = frame(t.old.get(), i); l += (o[0] - l) * t.un; r += (o[1] - r) * t.un; }
    }
    void hear(double x, double sp, double& l, double& r) const {
        const int i = (int)std::floor(x); const double f = x - i;
        if (f < 1e-9 && sp == 1) return at(i, l, r);
        double L[7], R[7];
        if (sp == 2) {   // two frames at once: what would fold back is taken off
            static const double k[4] = {.5, .28125, 0, -.03125};
            for (int d = -3; d <= 3; d++) at(i + d, L[d + 3], R[d + 3]);
            l = r = 0; for (int d = -3; d <= 3; d++) { l += L[d + 3] * k[std::abs(d)]; r += R[d + 3] * k[std::abs(d)]; }
            return;
        }
        for (int d = 0; d < 4; d++) at(i - 1 + d, L[d], R[d]);
        const auto mid = [f](const double* y) { const double c1 = .5 * (y[2] - y[0]), c2 = y[0] - 2.5 * y[1] + 2 * y[2] - .5 * y[3], c3 = .5 * (y[3] - y[0]) + 1.5 * (y[1] - y[2]); return ((c3 * f + c2) * f + c1) * f + y[1]; };
        l = mid(L); r = mid(R);
    }
    void loud(int i, double l, double r) { float& p = T->peak[(size_t)(i / kChunk)]; p = std::max(p, (float)std::max(std::fabs(l), std::fabs(r))); }
    void put(int i, double l, double r) {   // a frame on top
        Tape& t = *T; i %= t.len; if (i < 0) i += t.len;
        float* n = frame(t.now.get(), i); const int way = t.rev ? -1 : 1;
        if (t.from < 0) { t.from = i; t.way = way; }
        if (!inLayer(i)) { float* o = frame(t.old.get(), i); o[0] = n[0]; o[1] = n[1]; if (t.done < t.len) t.done++; }
        const double stay = 1 - (1 - keep) * t.over;
        n[0] = (float)(n[0] * stay + l * t.over); n[1] = (float)(n[1] * stay + r * t.over); loud(i, n[0], n[1]);
    }
    void record(double l, double r) {   // the first round; past its end the tail that is blended into the start
        Tape& t = *T; const int w = t.made++ - early;
        if (w < 0 || w >= t.room + t.tail) return;
        if (t.len && w >= t.len) return;
        float* n = frame(t.now.get(), w); n[0] = (float)l; n[1] = (float)r; if (w % kChunk == 0) t.peak[(size_t)(w / kChunk)] = 0; loud(w, l, r);
    }
    void seam(double l, double r) {   // what goes on past the end fades out over the first frames
        Tape& t = *T; if (t.joined || t.made - 1 - early < t.len) return;
        const double f = (t.join + 1.) / (t.tail + 1); float* n = frame(t.now.get(), t.join); n[0] = (float)(n[0] * f + l * (1 - f)); n[1] = (float)(n[1] * f + r * (1 - f));
        if (++t.join >= t.tail) t.joined = true;
    }
    void process(const float* L, const float* R, float* oL, float* oR, int n) override {
        if (!R) R = L;
        if (!T) { for (int i = 0; i < n; i++) { oL[i] = L[i]; oR[i] = R[i]; } wants = 0; return; }
        Tape& t = *T; const double b0 = beatNow(), db = perFrame(); const bool roll = rolls();
        const bool pads = RenderContext::padClock() != nullptr;
        if (t.st == Recording && (!t.lastRoll || pads != t.lastPads || std::fabs(b0 - t.lastBeat) > db * .5))
            t.madeAtClockChange = t.made;
        t.lastRoll = roll; t.lastPads = pads;
        int late = 0;
        if (wants) {
            const bool recording = t.st == Recording && t.next == Recording;
            presses(b0);
            // Only a late press can trim frames. A pending stop closes on the first frame that reaches its beat.
            if (recording && t.next == Playing && roll && t.at > -1e17)
                late = (int)std::lround(std::clamp((b0 - t.at) / db, 0., (double)(t.made - t.madeAtClockChange)));
        }
        if (t.settle >= 0 && t.len) {   // the layer that was taken back is gone for good once another begins
            const int m = std::min(32768, t.done - t.settle);
            for (int k = 0; k < m; k++) { int i = (t.from + t.way * (t.settle + k)) % t.len; if (i < 0) i += t.len; std::memcpy(frame(t.now.get(), i), frame(t.old.get(), i), 2 * sizeof(float)); }
            t.settle += m; if (t.settle >= t.done) { t.settle = -1; layer(); }
        }
        // the song jumped (its own loop, a click in the ruler): the loop goes along
        if (roll && t.beats > 0 && t.len && t.st >= Playing && !std::isnan(t.lastBeat) && std::fabs(b0 - t.lastBeat) > .02 && t.speed == 1 && t.wSpeed == 1 && !t.rev && !t.wRev) {
            const double want = place(b0); double d = std::fabs(want - t.pos); d = std::min(d, t.len - d); if (d > .01 * sr) { t.relock = true; t.to = b0; }
        }
        t.lastBeat = b0 + n * db;
        for (int i = 0; i < n; i++) {
            const double b = b0 + i * db, x = L[i], y = R[i];
            if (t.st != t.next && (!roll || b + db * .5 >= t.at)) {
                if (t.st == Waiting) { t.st = t.next = Recording; t.made = t.madeAtClockChange = 0; t.len = 0; t.startBeat = roll ? (t.at > -1e17 ? t.at : b) : NAN; }
                else if (t.st == Recording) {
                    const double e = roll && t.at > -1e17 ? t.at : b;
                    close(t.made - late, t.startBeat, e); t.pos = late;
                    if (late > 0) {   // pressed late: the end is behind already, and its tail is on the tape
                        const int m = std::max(0, std::min(t.tail, late - early));
                        for (t.join = 0; t.join < m; t.join++) { const float* q = frame(t.now.get(), t.len + t.join); const double f = (t.join + 1.) / (t.tail + 1); float* o = frame(t.now.get(), t.join); o[0] = (float)(o[0] * f + q[0] * (1 - f)); o[1] = (float)(o[1] * f + q[1] * (1 - f)); }
                        t.joined = t.join >= t.tail;
                    }
                }
            }
            if (t.st == Recording) { record(x, y); if (t.made - early >= t.room) { const double e = b + db; close(t.room, t.startBeat, e); t.beats = 0; t.pos = 0; } }
            else if (t.len && !t.joined) { record(x, y); seam(x, y); }
            double l = 0, r = 0;
            const bool plays = t.st == Playing || t.st == Over;
            if (t.len && (plays || t.g > 0)) {
                const bool turn = t.wSpeed != (t.speed == 0 ? .5 : t.speed) || t.wRev != t.rev;
                const double goal = plays && !turn && !t.relock && !t.reset ? 1 : 0;
                t.g = goal > t.g ? std::min(1., t.g + step) : std::max(goal, t.g - step);
                if (t.g <= 0) {   // silent for a moment: now it may jump
                    if (t.reset) { empty(); goto out; }
                    if (turn) { t.speed = t.wSpeed < 1 ? 0 : (int)t.wSpeed; t.rev = t.wRev; t.wrote = -1; if (t.wSpeed == 1 && !t.rev && roll && t.beats > 0) t.pos = place(b); if (t.st == Over) { keepLayer(); } }
                    if (t.relock) { t.pos = place(b); t.relock = false; t.wrote = -1; }
                }
                t.un += t.undone && t.settle < 0 ? std::min(step, 1 - t.un) : t.settle < 0 ? -std::min(step, t.un) : 0;
                const double sp = t.speed == 0 ? .5 : t.speed;
                hear(t.pos, sp, l, r); l *= t.g; r *= t.g;
                const bool puts = t.st == Over && t.settle < 0;
                t.over = puts ? std::min(1., t.over + step) : std::max(0., t.over - step);
                if (t.over > 0 && t.settle < 0 && t.g > 0) {   // every frame of the tape that went by since the last one
                    const double w = t.pos - (t.rev ? -1 : 1) * early * sp; const int k = (int)std::floor(w + 1e-9), way = t.rev ? -1 : 1;
                    if (t.wrote < 0) { t.wrote = 1; t.wk = k - way; }
                    int m = (k - t.wk) * way; if (m < 0) m += t.len; if (m > 4) { m = 1; t.wk = k - way; }
                    for (int j = 1; j <= m; j++) { const double f = (double)j / m; put(t.wk + way * j, t.inL + (x - t.inL) * f, t.inR + (y - t.inR) * f); }
                    t.wk = k;
                } else t.wrote = -1;
                t.pos += t.rev ? -sp : sp;
                if (t.pos >= t.len) t.pos -= t.len; else if (t.pos < 0) t.pos += t.len;
            }
        out:
            t.inL = x; t.inR = y;
            lev += (levT - lev) * a; dry += (dryT - dry) * a;
            oL[i] = (float)(x * dry + l * lev); oR[i] = (float)(y * dry + r * lev);
        }
        if ((cnt += n) >= 512) { cnt = 0; t.seq++; }
    }
    void keepLayer() { layer(); }   // turned round in the middle of a layer: what comes now is the next one
    int cnt = 0;
    // {what it does (State), where 0..1, seconds, the last layer is taken back, something waits for the beat, beats, the layer's share, then 48 peaks}
    int drRead(float* o, uint32_t& s) const override {
        if (!T) return 0;
        const Tape& t = *T; s = t.seq; const int L = t.len ? t.len : std::max(1, t.made - early);
        o[0] = (float)t.st; o[1] = t.len ? (float)(t.pos / t.len) : 1; o[2] = t.st == Empty || t.st == Waiting ? 0 : (float)(L / sr); o[3] = t.undone ? 1 : 0; o[4] = t.st != t.next ? 1 : 0; o[5] = (float)t.beats; o[6] = t.done > 0 ? 1 : 0;
        for (int k = 0; k < kBins; k++) {
            float v = 0; if (o[2] > 0) { const int i0 = (int)((double)L * k / kBins) / kChunk, i1 = std::max(i0, (int)((double)L * (k + 1) / kBins - 1) / kChunk); for (int i = i0; i <= i1 && i < (int)t.peak.size(); i++) v = std::max(v, t.peak[(size_t)i]); }
            o[7 + k] = v;
        }
        return 7 + kBins;
    }
    void flushTiny() override {}
};

}  // namespace loopr
}  // namespace al
