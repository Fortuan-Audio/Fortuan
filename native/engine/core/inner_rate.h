// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Inner rate: one effect worked out at 2, 4 or 8 times the song's rate (p.irt "2x", "4x", "8x"; anything else: not there at all; the song's own "irt" comes in where p has none, scene.h).
//
// A curve that bends a sound makes overtones without end. What lies above half the sample rate has no place and folds back as tones
// that fit no note. Every distorting effect here has some oversampling of its own; this gives the whole effect more, its filters and
// its dry side with it, so nothing inside has to know. The device is made in a context of its own that says the higher rate.
//
//   Up and down  halfband stages, linear phase: flat to 20 kHz at 44.1 kHz, 120 dB down where a fold would reach under 20 kHz.
//                2x: 167 taps. The stages above have more room and need 35 and 23.
//   Late         83, 92 or 95 frames (2 ms at 48 kHz), a whole number each, which lookAhead() says: the delay compensation takes it out,
//                and the chain's own Mix and cuts wait for it as they do for any late device.
//   Top          never over kTop: an export of the whole song at 8x asks no more of it.
// Made on the loading thread; process() takes no memory. The setting is a text, so a change makes the device new (sceneDevSig).
#pragma once
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include "device.h"
#include "inner_types.h"

namespace al {
namespace inner {

constexpr double kTop = 400000;   // Hz

// how many times the song's rate the settings ask for, as far as there is room
inline int times(const JValue& p, double sr) {
    const JValue& v = p["irt"];
    int k = v.t != JValue::String ? 1 : v.s == "2x" ? 2 : v.s == "4x" ? 4 : v.s == "8x" ? 8 : 1;
    while (k > 1 && sr * k > kTop) k /= 2;
    return k;
}

// One halfband stage of one channel, 4 * M - 1 taps: the middle one, and M on each side at the odd places.
struct Stage {
    static constexpr int kMost = 1024;   // frames of the lower rate in one call
    int M = 0; std::vector<double> c, a, b, e, t;   // a: up, what came in; b, e: down, the samples at odd and at even places
    void make(int m, double beta) {
        M = m; c.resize((size_t)m);
        auto i0 = [](double x) { double s = 1, q = 1; for (int k = 1; k < 60; k++) { q *= (x / (2 * k)) * (x / (2 * k)); s += q; } return s; };
        double sum = 0;
        for (int i = 0; i < m; i++) { const double d = 2 * i + 1, r = d / (2 * m); c[(size_t)i] = std::sin(M_PI * d / 2) / (M_PI * d) * i0(beta * std::sqrt(1 - r * r)) / i0(beta); sum += 2 * c[(size_t)i]; }
        for (double& v : c) v *= .5 / sum;   // with the middle tap of a half: one at 0 Hz, nothing at the top
        a.assign((size_t)(2 * m + kMost), 0); b = a; e = a; t.assign(kMost, 0);
    }
    // out[i] = sum c[j] (x[i + M - 1 - j] + x[i + M + j]): across the block, so that it runs in lanes
    void odd(const double* x, double* out, int n) const {
        std::fill(out, out + n, 0.0);
        for (int j = 0; j < M; j++) { const double k = c[(size_t)j]; const double *l = x + M - 1 - j, *r = x + M + j; for (int i = 0; i < n; i++) out[i] += k * (l[i] + r[i]); }
    }
    static void keep(std::vector<double>& v, int h, int n) { std::copy(v.begin() + n, v.begin() + n + h, v.begin()); }
    void up(const double* in, double* out, int n) {   // n in, 2 n out, 2 M - 1 of the higher rate late
        const int h = 2 * M - 1; std::copy(in, in + n, a.begin() + h); odd(a.data(), t.data(), n);
        for (int i = 0; i < n; i++) { out[2 * i] = 2 * t[(size_t)i]; out[2 * i + 1] = a[(size_t)(i + M)]; }
        keep(a, h, n);
    }
    void down(const double* in, double* out, int n) {   // 2 n in, n out, as late again
        const int h = 2 * M - 1;
        for (int i = 0; i < n; i++) { b[(size_t)(h + i)] = in[2 * i]; e[(size_t)(M + i)] = in[2 * i + 1]; }
        odd(b.data(), t.data(), n);
        for (int i = 0; i < n; i++) out[i] = t[(size_t)i] + .5 * e[(size_t)i];
        keep(b, h, n); keep(e, M, n);
    }
};

class InnerRate : public Processor {
    static constexpr int kPart = 32;   // frames of the song's rate in one turn: an edge in the harmony is met that closely
    RenderContext& out_; RenderContext in_; const int k_; int steps_ = 0, late_ = 0;
    std::unique_ptr<Processor> dev_; bool made_ = false;
    Stage up_[2][3], down_[2][3]; double held_[2][3] = {};
    std::vector<double> x_[2], y_[2]; std::vector<float> fl_[4];

    void here() {   // tempo and beats are the song's; frames are ours
        in_.bpm.base = out_.bpm.base; in_.bpm.as = out_.bpm.me(); in_.beat0.base = out_.beat0.base; in_.beat0.as = out_.beat0.me();
        in_.quantum = out_.quantum * k_; in_.taps = out_.taps;
    }
    void rise(int c, const float* in, float* out, int n) {
        double* a = x_[c].data(); double* b = y_[c].data();
        for (int i = 0; i < n; i++) a[i] = in[i];
        for (int s = 0; s < steps_; s++, n *= 2) { up_[c][s].up(a, b, n); std::swap(a, b); }
        for (int i = 0; i < n; i++) out[i] = (float)a[i];
    }
    void fall(int c, const float* in, float* out, int n) {
        double* a = x_[c].data(); double* b = y_[c].data(); int m = n * k_;
        for (int i = 0; i < m; i++) a[i] = std::isfinite(in[i]) ? in[i] : 0.0;
        for (int s = steps_ - 1; s >= 0; s--) {
            m /= 2; down_[c][s].down(a, b, m); std::swap(a, b);
            if (s > 0) for (int i = 0; i < m; i++) std::swap(a[i], held_[c][s]);   // one more, so that there and back is a whole number of frames below
        }
        for (int i = 0; i < n; i++) out[i] = (float)a[i];
    }

public:
    InnerRate(RenderContext& c, int k, const std::function<std::unique_ptr<Processor>(RenderContext&)>& make) : out_(c), in_(c), k_(k) {
        in_.sampleRate = c.sampleRate * k; here();
        static constexpr int kM[3] = {42, 9, 6};
        for (int q = k; q > 1; q /= 2) steps_++;
        for (int ch = 0; ch < 2; ch++) {
            for (int s = 0; s < steps_; s++) { up_[ch][s].make(kM[s], 12.27); down_[ch][s].make(kM[s], 12.27); }
            x_[ch].assign((size_t)(kPart * k), 0); y_[ch] = x_[ch];
        }
        for (auto& v : fl_) v.assign((size_t)(kPart * k), 0.f);
        late_ = 2 * kM[0] - 1 + (steps_ > 1 ? kM[1] : 0) + (steps_ > 2 ? kM[2] / 2 : 0);
        dev_ = make(in_); c.random = in_.random;
    }
    int rate() const { return k_; }
    Processor& device() { return *dev_; }

    void ready() override { dev_->init(p.v); dev_->ready(); made_ = true; }
    void named(const std::string& place) override { dev_->named(place); }
    // the device first: a list that changes places with the old one (Params::Give) belongs to it, and numbers can still be read after
    void set(const JValue& np) override { dev_->set(np); Processor::set(np); }
    void setNum(int idx, double v) override {
        auto& mine = p.v.o[(size_t)idx]; mine.second.t = JValue::Number; mine.second.n = v; pv++;
        const int at = dev_->numAt(idx, mine.first) ? idx : dev_->numIdx(mine.first);
        if (at >= 0) dev_->setNum(at, v);
    }
    void bring(const JValue& np) override { dev_->bring(np); }
    int modKind(const std::string& key) const override { return dev_->modKind(key); }
    void modulate(const std::string& key, double all) override { dev_->modulate(key, all); }
    bool ownGain() const override { return dev_->ownGain(); }
    void flushTiny() override { dev_->flushTiny(); for (auto& c : held_) for (double& v : c) z(v); }
    std::vector<std::pair<std::string, double>> meters() const override { auto m = dev_->meters(); m.push_back({"inner", (double)k_}); return m; }
    int drRead(float* o, uint32_t& seq) const override { const int n = dev_->drRead(o, seq); seq /= (uint32_t)k_; return n; }   // its windows are counted in frames
    bool runsOnSilence() const override { return dev_->runsOnSilence(); }
    double tailSleepSec() const override { return dev_->tailSleepSec(); }
    void woke(double frames) override { dev_->winStart = winStart * k_; dev_->winOff = winOff * k_; dev_->woke(frames * k_); }
    int lookAhead() const override { return late_; }
    bool followsHarmony() const override { return dev_->followsHarmony(); }
    bool splitsHarmony() const override { return dev_->splitsHarmony(); }

    void process(const float* L, const float* R, float* oL, float* oR, int n) override {
        here();
        const double f0 = out_.currentFrame; const float* const in[2] = {L, R ? R : L}; float* const to[2] = {oL, oR};
        for (int d = 0; d < n;) {
            const int m = std::min(kPart, n - d);
            for (int c = 0; c < 2; c++) rise(c, in[c] + d, fl_[c].data(), m);
            in_.currentFrame = (f0 + d) * k_;
            dev_->winStart = winStart * k_; dev_->winOff = (winOff + d) * k_;
            dev_->keyPos = keyPos + d; dev_->songBehind = songBehind; dev_->keyNote = keyNote; dev_->keysHeld = keysHeld;
            dev_->process(fl_[0].data(), fl_[1].data(), fl_[2].data(), fl_[3].data(), m * k_);
            for (int c = 0; c < 2; c++) fall(c, fl_[2 + c].data(), to[c] + d, m);
            d += m;
        }
        out_.currentFrame = f0;
    }
};

}  // namespace inner
}  // namespace al
