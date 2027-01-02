// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// A microphone that listens along during a show (Ilja, 1 Jan 2027: "mic running all show", "a live audio engineer";
// docs/native-ui/listening-mic.md). What the speakers were given is known, so what the microphone hears falls into two parts: what of
// it that explains, and the rest (people, talk, stage). Only the first part says how the speakers sound. It is compared with the
// soundcheck, band by band. It never changes anything: it says what it finds. Where the two do not belong together it says nothing.
// No locks, no threads, no device: give it both sides' samples, as they come (tests/showwatch_check.cpp).
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

#include "al_fft.h"

namespace al {
namespace show {

constexpr int kBands = 22;                                         // thirds of an octave, 63 Hz to 8 kHz
inline double bandHz(int b) { return 62.5 * std::pow(2.0, b / 3.0); }

struct Heard {                                                     // what it says, once a second
    enum State { Silent, Finding, Watching, Unsure } state = Silent; // Silent: nothing plays. Finding: when the sound arrives is not known yet. Unsure: the microphone hears mostly something else
    double lateMs = 0;                                             // how late the microphone hears what was played, both devices' ways included
    double share = 0;                                              // 0..1, how much of what it hears comes from the speakers
    double level[kBands] = {};                                     // dB, microphone against what was played
    bool sure[kBands] = {};
    double seconds = 0;                                            // of sound that counted so far
    bool moved = false;                                            // the sound arrives at another time than before: the microphone or a speaker was moved
};
struct Check { bool ok = false; double level[kBands] = {}; bool sure[kBands] = {}; };   // the soundcheck

// what differs from the soundcheck. Level: all of it, dB. off: each band after the level is taken out
struct Differs { bool ok = false; double level = 0, off[kBands] = {}; bool sure[kBands] = {}; };
inline Differs differs(const Heard& h, const Check& c) {
    Differs d; std::vector<double> v;
    if (h.state != Heard::Watching || !c.ok) return d;
    for (int b = 0; b < kBands; b++) if ((d.sure[b] = h.sure[b] && c.sure[b])) v.push_back(d.off[b] = h.level[b] - c.level[b]);
    if (v.size() < 6) return d;
    std::nth_element(v.begin(), v.begin() + (long)v.size() / 2, v.end()); d.level = v[v.size() / 2]; d.ok = true;
    for (int b = 0; b < kBands; b++) if (d.sure[b]) d.off[b] -= d.level;
    return d;
}

// a warning comes when a difference stays for 15 seconds of sound, and goes when it is clearly over
struct Warning { std::string id; double db = 0, hz = 0; };
class Watchman {
public:
    void reset() { *this = Watchman(); }
    // seconds: of sound since the last call. Returns what stands now; fresh: what just came
    std::vector<Warning> look(const Differs& d, double seconds, std::vector<Warning>* fresh = nullptr) {
        if (fresh) fresh->clear();
        if (d.ok) {
            struct Range { const char* id; int from, to; double limit; } const R[] = {{"bass", 0, 4, 4}, {"lowmid", 5, 9, 4}, {"mid", 10, 16, 4}, {"treble", 17, 21, 4}};
            for (int k = 0; k < 4; k++) {
                double sum = 0; int n = 0; for (int b = R[k].from; b <= R[k].to; b++) if (d.sure[b]) sum += d.off[b], n++;
                if (n >= 3) hold(k, R[k].id, sum / n, R[k].limit, bandHz((R[k].from + R[k].to) / 2), seconds, fresh);
            }
            hold(4, "level", d.level, 3.5, 0, seconds, fresh);
        }
        std::vector<Warning> v; for (const One& o : one) if (o.on) v.push_back(o.w);
        return v;
    }
private:
    struct One { Warning w; double since = 0, over = 0; bool on = false; } one[5];
    void hold(int k, const char* id, double db, double limit, double hz, double seconds, std::vector<Warning>* fresh) {
        One& o = one[k];
        const bool out = std::fabs(db) > limit && (o.since == 0 || (db > 0) == (o.w.db > 0)), back = std::fabs(db) < limit * .6 || (o.on && (db > 0) != (o.w.db > 0));
        o.since = out ? o.since + seconds : o.on ? o.since : 0; o.over = o.on && back ? o.over + seconds : 0;
        if (out || (o.on && !back)) o.w = {id, db, hz};
        if (!o.on && o.since >= 15) { o.on = true; if (fresh) fresh->push_back(o.w); }
        if (o.on && o.over >= 5) o = One();
    }
};

// Pitches the soundcheck's song did not have (no cymbals, no deep bass) are added when a later song has them, as long as nothing is wrong
class Learner {
public:
    void reset() { *this = Learner(); }
    bool look(Check& c, const Heard& h, const Differs& d, bool calm, double seconds) {
        bool more = false;
        for (int b = 0; b < kBands; b++) {
            if (c.sure[b] || !d.ok || !calm || !h.sure[b]) { held[b] = 0; continue; }
            if ((held[b] += seconds) < 10) continue;
            c.level[b] = h.level[b] - d.level; c.sure[b] = more = true;
        }
        return more;
    }
private:
    double held[kBands] = {};
};

class Listener {
public:
    explicit Listener(double rate_ = 48000) : rate(rate_), n(rate_ > 64000 ? 8192 : 4096), fft(n), win(n), L(fft.bins()), R(L), Y(L), s(fft.bins()) {
        for (size_t i = 0; i < n; i++) win[i] = .5 - .5 * std::cos(2 * 3.14159265358979323846 * (double)i / (double)n);
        keep = (size_t)(rate * 4);
    }
    // as many samples of each side as there are since the last call; the two belong to the same time, give or take a second
    void feed(const float* l, const float* r, const float* mic, size_t count) {
        pl.insert(pl.end(), l, l + count); pr.insert(pr.end(), r, r + count); pm.insert(pm.end(), mic, mic + count);
    }
    void gap() { pl.clear(); pr.clear(); pm.clear(); at = 0; late = -1; again = 0; }   // samples were lost: the two sides no longer fit
    // everything that came is looked at
    Heard look() {
        h.seconds = counted;
        const size_t reach = (size_t)(rate * 1.0), need = (size_t)(rate * 2);
        if (pm.size() < need + reach) return h;
        // when it arrives: looked for until it is found, and again every 5 seconds
        const double sec = (double)(pm.size() - std::min(pm.size(), seen)) / rate;
        if (late < 0 || sec >= 5) {
            seen = pm.size(); double strong = 0; const double t = arrives(need, reach, strong);
            if (t == -1) { h.state = Heard::Silent; }
            else if (strong < 7) { if (late < 0) h.state = Heard::Finding; else if (++lost >= 3) h.state = Heard::Unsure; }
            else {
                lost = 0;
                // another time: believed when it is found at the same one four times in a row. A loop, a steady note or a beat look like it for once
                if (late >= 0 && std::fabs(t - late) > rate * .0015) {
                    again = again > 0 && std::fabs(t - other) < rate * .0007 ? again + 1 : 1; other = t;
                    if (again >= 4) { h.moved = true; std::fill(s.begin(), s.end(), Sums()); counted = 0; late = t; again = 0; }
                } else { again = 0; if (late < 0 || std::fabs(t - late) > rate * .0002) late = t; }
            }
        }
        if (late >= 0) {
            const size_t shift = (size_t)std::llround(late), hop = n / 2;
            at = std::max(at, pm.size() > keep ? pm.size() - keep : (size_t)0);
            bool any = false;
            while (at + shift + n <= pm.size() && at + n <= pl.size()) { any = frame(at, at + shift) || any; at += hop; }
            sumUp(any);
        }
        if (pm.size() > 2 * keep) { const size_t cut = pm.size() - keep; for (auto* v : {&pl, &pr, &pm}) v->erase(v->begin(), v->begin() + (long)cut); at -= std::min(at, cut); seen -= std::min(seen, cut); }
        h.seconds = counted; h.lateMs = late >= 0 ? late / rate * 1000 : 0;
        return h;
    }
    void forgetMoved() { h.moved = false; }

private:
    using C = std::complex<double>;
    struct Sums { double ll = 0, rr = 0, yy = 0; C lr = 0, ly = 0, ry = 0; };
    // the newest `need` samples of what was played, looked for in what was heard up to `reach` later; -1 = nothing plays
    double arrives(size_t need, size_t reach, double& strong) const {
        const size_t from = pm.size() - need - reach; size_t m = 1; while (m < need + 2 * reach) m *= 2;
        dsp::RealFft<double> f(m); std::vector<double> x(m, 0.0), y(m, 0.0); double e = 0;
        for (size_t i = 0; i < need; i++) { x[i] = pl[from + i] + pr[from + i] * .9; e += x[i] * x[i]; }   // (.9: what is only in the difference counts, too)
        if (e / (double)need < 1e-7) return -1;
        for (size_t i = 0; i < need + reach; i++) y[i] = pm[from + i];
        std::vector<C> A(f.bins()), B(f.bins()); f.forward(x.data(), A.data()); f.forward(y.data(), B.data());
        // the phase counts, not the loudness: an echo or a steady note does not hide the direct sound. 150 Hz to 6 kHz
        double most = 0; for (const C& a : A) most = std::max(most, std::abs(a));
        for (size_t i = 0; i < A.size(); i++) { const double hz = (double)i * rate / (double)m, a = std::abs(A[i]); const C p = std::conj(A[i]) * B[i]; A[i] = hz < 150 || hz > 6000 || a < most * 1e-4 ? C(0) : p / (std::abs(p) + 1e-12); }
        f.inverse(A.data(), x.data());
        size_t best = 0; double sum = 0; for (size_t i = 0; i < reach; i++) { sum += x[i] * x[i]; if (std::fabs(x[i]) > std::fabs(x[best])) best = i; }
        strong = std::fabs(x[best]) / (std::sqrt(sum / (double)reach) + 1e-30);
        if (late >= 0) {                                           // where it was before is still there: an echo or a beat later does not count
            const size_t w = (size_t)(.0015 * rate), a = (size_t)std::max(0.0, late - (double)w), b = std::min(reach, (size_t)late + w); size_t q = a;
            for (size_t i = a; i < b; i++) if (std::fabs(x[i]) > std::fabs(x[q])) q = i;
            if (q < reach && std::fabs(x[q]) > .3 * std::fabs(x[best])) return (double)q;
        }
        const size_t first = (size_t)(.03 * rate), top = best;    // the direct sound, not an echo that is a little stronger
        for (size_t i = top > first ? top - first : 0; i < top; i++) if (std::fabs(x[i]) > .5 * std::fabs(x[top])) { best = i; break; }
        return (double)best;
    }
    bool frame(size_t a, size_t b) {
        std::vector<double>& t = tmp; t.resize(n); double e = 0;
        const auto take = [&](const std::vector<float>& v, size_t from, std::vector<C>& out) { for (size_t i = 0; i < n; i++) t[i] = v[from + i] * win[i]; fft.forward(t.data(), out.data()); };
        for (size_t i = 0; i < n; i++) e += pl[a + i] * pl[a + i] + pr[a + i] * pr[a + i];
        if (e / (double)n < 1e-7) return false;                    // a rest in the song says nothing about the speakers
        take(pl, a, L); take(pr, a, R); take(pm, b, Y);
        const double k = std::exp(-((double)n / 2 / rate) / 6);    // six seconds of memory
        for (size_t i = 0; i < s.size(); i++) {
            Sums& q = s[i]; q.ll = q.ll * k + std::norm(L[i]); q.rr = q.rr * k + std::norm(R[i]); q.yy = q.yy * k + std::norm(Y[i]);
            q.lr = q.lr * k + std::conj(L[i]) * R[i]; q.ly = q.ly * k + std::conj(L[i]) * Y[i]; q.ry = q.ry * k + std::conj(R[i]) * Y[i];
        }
        counted += (double)n / 2 / rate; return true;
    }
    void sumUp(bool any) {
        if (!any) { h.state = Heard::Silent; return; }
        if (counted < 3) { h.state = Heard::Finding; return; }
        double all = 0, ours = 0; int sure = 0;
        for (int b = 0; b < kBands; b++) {
            const size_t lo = (size_t)std::max(1.0, std::floor(bandHz(b) * std::pow(2, -1 / 6.) * (double)n / rate)), hi = std::min(s.size() - 1, std::max(lo + 1, (size_t)std::ceil(bandHz(b) * std::pow(2, 1 / 6.) * (double)n / rate)));
            double in = 0, from = 0, mic = 0;
            for (size_t i = lo; i <= hi; i++) {
                const Sums& q = s[i]; const double ll = q.ll * 1.001 + 1e-12, rr = q.rr * 1.001 + 1e-12, det = ll * rr - std::norm(q.lr);
                // what left and right together explain of the microphone at this pitch
                const C hl = (q.ly * rr - q.lr * q.ry) / det, hr = (q.ry * ll - std::conj(q.lr) * q.ly) / det;
                const double e = std::clamp((std::conj(hl) * q.ly + std::conj(hr) * q.ry).real(), 0.0, q.yy);
                in += q.ll + q.rr; from += std::max(0.0, e - .03 * (q.yy - e)); mic += q.yy;   // (.03: what chance alone would explain)
            }
            h.level[b] = 10 * std::log10((from + 1e-20) / (in + 1e-20)); h.sure[b] = from > .35 * mic && in > 1e-5; sure += h.sure[b];
            all += mic; ours += from;
        }
        h.share = all > 0 ? ours / all : 0;
        if (lost < 3) h.state = sure >= 6 ? Heard::Watching : Heard::Unsure;
    }
    const double rate; const size_t n; dsp::RealFft<double> fft; std::vector<double> win, tmp; std::vector<C> L, R, Y; std::vector<Sums> s;
    std::vector<float> pl, pr, pm; size_t at = 0, keep = 0, seen = 0; double late = -1, other = 0, counted = 0; int lost = 0, again = 0; Heard h;
};

}  // namespace show
}  // namespace al
