// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// A copy of an effect that can still be changed ('fcopy', docs/native-ui/changeable-copies.md). It plays without the effect it was
// made of. p.fc says what was made (native/app/copies/effect_*.cpp):
//   mode "bent"    learned: the sound goes through measured responses, by itself and bent by fixed curves (common/effect_shapes.h)
//   mode "rings"   learned: one long response from each side to each side (a room, a plate, an echo)
//   mode "takes"   the track recorded through the effect with its dials at a few places; played by the place in the song
//   filters        "bent": the filter in front of each group of curves
//   d              the dials [{k, lo, hi, log}]; their numbers stand in p by their own keys
//   runs           [{x: [0..1 for each dial], g, file}]: a response (one input after the other, left out and right out) or a take
//   bpm            "takes": the tempo it was recorded at. At another tempo the sound just goes through
// Between the recorded places the runs are blended (instruments/pcopy_map.h, Weights). A dial that moves makes new responses
// beside the sound (aside.h), and the sound goes over to them in one block.
// Convolution: blocks of 256, late by 256 and by what a response reaches back. What lies more than 8192 frames after the sound is
// done in blocks of 4096, their work spread over sixteen small ones.
#pragma once
#include <array>
#include <cmath>
#include <complex>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../../common/effect_shapes.h"
#include "../../dsp/al_fft.h"
#include "../../instruments/pcopy_map.h"
#include "aside.h"
#include "device.h"

namespace al {
namespace fcopy {

class Copy : public Processor {
public:
    typedef std::complex<float> C;
    static constexpr int B = 256, FB = B + 1, T = 4096, FT = T + 1, kHead = 2 * T, kSets = 4;

    explicit Copy(RenderContext& c) : ctx_(c), sr_(c.sampleRate), small_((size_t)(2 * B)), slot_([this](const Want& w) { blend(w); return std::unique_ptr<int>(new int(w.to)); }) {}
    ~Copy() override { slot_.close(); }

    void ready() override {
        const JValue& f = p.at("fc"); if (f.t != JValue::Object) return;
        const std::string m = f["mode"].t == JValue::String ? f["mode"].s : ""; mode_ = m == "bent" ? Bent : m == "rings" ? Rings : m == "takes" ? Takes : None;
        bpm_ = f["bpm"].num(0);
        if (f["d"].t == JValue::Array) for (const JValue& d : f["d"].a) if (d["k"].t == JValue::String) dials_.push_back({d["k"].s, d["lo"].num(0), d["hi"].num(1), d["log"].t == JValue::Bool && d["log"].b && d["lo"].num(0) > 0});
        if (f["filters"].t == JValue::Array) for (const JValue& q : f["filters"].a) if ((int)filters_.size() < kGroups) filters_.push_back((int)q.num(0));
        std::vector<double> places; const size_t D = std::max<size_t>(1, dials_.size());
        if (f["runs"].t == JValue::Array) for (const JValue& r : f["runs"].a) {
            for (size_t i = 0; i < D; i++) places.push_back(r["x"].t == JValue::Array && i < r["x"].a.size() ? r["x"].a[i].num(0) : 0);
            gains_.push_back((float)r["g"].num(1));
        }
        if (gains_.empty()) { mode_ = None; return; }
        weights_.init(places, (int)D); want_.assign(gains_.size(), 0.f); now_ = want_; asked_ = want_; place_.assign(D, 0.0);
        if (mode_ == Bent || mode_ == Rings) pre_ = (int)std::lround(kPre * sr_ / 48000);
        for (int s = 0; s < 2; s++) { in_[s].assign((size_t)B, 0.f); out_[s].assign((size_t)B, 0.f); dry_[s].assign((size_t)(2 * B + 2048), 0.f); }
        aim();
        now_ = want_;
    }
    // raw: the runs' files as they lie there (left, right, their own rate); called after ready(), before the first block
    void giveRuns(const std::vector<Run>& f) override {
        if (mode_ == None) return;
        files_ = f; files_.resize(gains_.size());
        for (Run& q : files_) { if (!q.l || q.l->empty()) { mode_ = None; return; } if (!q.r || q.r->size() != q.l->size()) q.r = q.l; }
        if (mode_ == Takes) return;
        ins_ = mode_ == Rings ? 2 : 2 + kCurves * (int)filters_.size();
        const size_t was = files_[0].l->size() / (size_t)ins_, taps = (size_t)std::ceil((double)was * sr_ / files_[0].sr);
        for (const Run& q : files_) if (q.l->size() != files_[0].l->size()) { mode_ = None; return; }
        const size_t head = std::min<size_t>(taps, (size_t)kHead); hp_ = (int)((head + B - 1) / B); tp_ = taps > (size_t)kHead ? (int)((taps - (size_t)kHead + T - 1) / T) : 0;
        len_ = (double)taps / sr_;
        if (tp_) big_.reset(new dsp::RealFft<float>((size_t)(2 * T)));
        raw_.resize(files_.size()); std::vector<float> h(taps), x((size_t)(2 * T));
        for (size_t k = 0; k < files_.size(); k++) {
            Set& S = raw_[k]; room(S);
            for (int s = 0; s < 2; s++) for (int i = 0; i < ins_; i++) {
                response((s ? *files_[k].r : *files_[k].l).data() + (size_t)i * was, was, files_[k].sr, i >= 2, gains_[k], h);
                for (int q = 0; q < hp_; q++) { std::fill(x.begin(), x.begin() + 2 * B, 0.f); for (size_t j = 0; j < (size_t)B && (size_t)(q * B) + j < taps; j++) x[j] = h[(size_t)(q * B) + j]; small_.forward(x.data(), S.head.data() + headAt(s, i, q)); }
                for (int q = 0; q < tp_; q++) { std::fill(x.begin(), x.end(), 0.f); for (size_t j = 0; j < (size_t)T && (size_t)(kHead + q * T) + j < taps; j++) x[j] = h[(size_t)(kHead + q * T) + j]; big_->forward(x.data(), S.tail.data() + tailAt(s, i, q)); }
            }
        }
        files_.clear();
        for (Set& S : sets_) room(S);
        for (int s = 0; s < 2; s++) for (size_t g = 0; g < filters_.size(); g++) { bend_[s][g].init(filters_[g], sr_); bent_[s][g].assign((size_t)(B * kCurves), 0.f); }
        spec_.assign((size_t)(streams() * hp_ * FB), C()); past_.assign((size_t)(streams() * B), 0.f); block_.assign((size_t)(2 * std::max(B, T)), 0.f); sum_.assign((size_t)std::max(FB, FT), C());
        for (int s = 0; s < 2; s++) if (tp_) { tin_[s].assign((size_t)(2 * T), 0.f); tout_[s].assign((size_t)T, 0.f); tnext_[s].assign((size_t)T, 0.f); for (auto& a : tacc_[s]) a.assign((size_t)FT, C()); }
        tspec_.assign((size_t)(tp_ ? 2 * (tp_ + 1) * FT : 0), C());
        blend({want_, 0}); asked_ = want_; cur_ = prev_ = tcur_ = tprev_ = 0;
        slot_.open(ctx_.taps);
    }
    void set(const JValue& np) override { Processor::set(np); if (mode_ != None) aim(); }
    int lookAhead() const override { return mode_ == Bent || mode_ == Rings ? B + pre_ : 0; }
    bool runsOnSilence() const override { return true; }
    double tailSleepSec() const override { return mode_ == Takes ? 0 : 3 + len_; }
    void flushTiny() override {}

    void process(const float* L, const float* R, float* oL, float* oR, int n) override {
        if (!R) R = L;
        const double m = p.nnNum("cpmix", 100) / 100, k = 1 - std::exp(-1 / (.008 * sr_)); const float wet = (float)std::min(1.0, std::max(0.0, m));
        if (mode_ == None) { if (oL != L) std::copy(L, L + n, oL); if (oR != R) std::copy(R, R + n, oR); return; }
        if (mode_ == Takes) { takes(L, R, oL, oR, n, wet, k); return; }
        const int D = (int)dry_[0].size(), late = lookAhead();
        for (int i = 0; i < n; i++) {
            const float x[2] = {L[i], R[i]}; mix_ += (wet - mix_) * (float)k;
            float y[2];
            for (int s = 0; s < 2; s++) {
                in_[s][(size_t)at_] = x[s]; dry_[s][(size_t)dat_] = x[s];
                y[s] = out_[s][(size_t)at_] * mix_ + dry_[s][(size_t)((dat_ - late + D) % D)] * (1 - mix_);
            }
            oL[i] = y[0]; oR[i] = y[1]; dat_ = (dat_ + 1) % D;
            if (++at_ == B) { at_ = 0; tick(); }
        }
    }

private:
    enum Mode { None, Bent, Rings, Takes };
    struct Dial { std::string k; double lo, hi; bool log; };
    struct Set { std::vector<C> head, tail; };   // responses as spectra: [side out][input][block]. The inputs of "bent" begin with the side's own sound and the other side's, those of "rings" are left and right
    struct Want { std::vector<float> w; int to = 0; };

    size_t headAt(int s, int i, int q) const { return ((size_t)(s * ins_ + i) * (size_t)hp_ + (size_t)q) * FB; }
    size_t tailAt(int s, int i, int q) const { return ((size_t)(s * ins_ + i) * (size_t)tp_ + (size_t)q) * FT; }
    void room(Set& S) const { S.head.assign((size_t)(2 * ins_ * hp_ * FB), C()); S.tail.assign((size_t)(2 * ins_ * tp_ * FT), C()); }
    int streams() const { return 2 + 2 * kCurves * (int)filters_.size(); }   // left, right, the bends of the left, the bends of the right
    int streamOf(int s, int i) const { return mode_ == Rings ? i : i < 2 ? (s ^ i) : 2 + s * kCurves * (int)filters_.size() + i - 2; }

    // a response at this rate. What the curves give comes kLate frames later at every rate, so theirs are moved by the difference
    void response(const float* x, size_t n, double from, bool curved, float g, std::vector<float>& h) const {
        if (std::fabs(from - sr_) < 1) { for (size_t i = 0; i < h.size(); i++) h[i] = i < n ? x[i] * g : 0; return; }
        const double step = from / sr_, cut = std::min(1.0, 1 / step) * .98, shift = (kPre * sr_ / from - pre_) * step + (curved ? Bender::kLate * (step - 1) : 0); const int W = (int)std::ceil(24 / cut);
        for (size_t i = 0; i < h.size(); i++) {
            const double at = (double)i * step + shift; const long a = (long)std::floor(at); double s = 0;
            for (long j = a - W + 1; j <= a + W; j++) {
                if (j < 0 || j >= (long)n) continue;
                const double d = at - (double)j, u = d * cut * 3.14159265358979323846; if (std::fabs(d) >= W) continue;
                s += x[j] * (std::fabs(u) < 1e-9 ? 1 : std::sin(u) / u) * (.5 + .5 * std::cos(3.14159265358979323846 * d / W));
            }
            h[i] = (float)(s * cut * step * g);
        }
    }
    void aim() {
        for (size_t i = 0; i < dials_.size(); i++) {
            const Dial& d = dials_[i]; const double v = std::min(d.hi, std::max(d.lo, p.nnNum(d.k.c_str(), d.lo)));
            place_[i] = d.log ? std::log(v / d.lo) / std::log(d.hi / d.lo) : (v - d.lo) / std::max(1e-12, d.hi - d.lo);
        }
        weights_.at(place_.data(), want_.data());
    }
    void blend(const Want& w) {
        Set& S = sets_[(size_t)w.to]; std::fill(S.head.begin(), S.head.end(), C()); std::fill(S.tail.begin(), S.tail.end(), C());
        for (size_t k = 0; k < raw_.size(); k++) {
            const float a = w.w[k]; if (std::fabs(a) < 1e-5f) continue;
            for (auto h : {std::pair<const std::vector<C>*, std::vector<C>*>{&raw_[k].head, &S.head}, {&raw_[k].tail, &S.tail}}) {
                const float* x = (const float*)h.first->data(); float* y = (float*)h.second->data(); const size_t n = h.first->size() * 2;
                for (size_t i = 0; i < n; i++) y[i] += x[i] * a;
            }
        }
    }
    static void addProduct(const C* a, const C* b, C* o, int n) {
        const float *x = (const float*)a, *h = (const float*)b; float* y = (float*)o;
        for (int i = 0; i < n; i++) { const float p = x[2 * i], q = x[2 * i + 1], r = h[2 * i], s = h[2 * i + 1]; y[2 * i] += p * r - q * s; y[2 * i + 1] += p * s + q * r; }
    }
    void newer() {   // the dials moved: other responses, made aside
        if (auto g = slot_.take()) { cur_ = *g; slot_.drop(std::move(g)); }
        if (want_ == asked_ || slot_.busy()) return;
        int free = -1; for (int i = 0; i < kSets; i++) if (i != cur_ && i != prev_ && i != tcur_ && i != tprev_) free = i;
        if (free < 0) return;
        if (slot_.ask([&](Want& w) { w.w = want_; w.to = free; })) asked_ = want_;
        if (!slot_.live()) if (auto g = slot_.take()) cur_ = *g;
    }
    void tick() {   // a block of B has come in: the next one to go out
        newer();
        // its spectra
        hat_ = (hat_ + hp_ - 1) % hp_;
        for (int s = 0; s < 2; s++) for (size_t g = 0; g < filters_.size(); g++) { float o[kCurves]; for (int i = 0; i < B; i++) { bend_[s][g].step(in_[s][(size_t)i], o); for (int k = 0; k < kCurves; k++) bent_[s][g][(size_t)(k * B + i)] = o[k]; } }
        const int half = kCurves * (int)filters_.size();
        for (int t = 0; t < streams(); t++) {
            const float* x = t < 2 ? in_[t].data() : bent_[(t - 2) / half][(size_t)(((t - 2) % half) / kCurves)].data() + ((t - 2) % kCurves) * B;
            float* q = &past_[(size_t)(t * B)]; std::copy(q, q + B, block_.begin()); std::copy(x, x + B, block_.begin() + B); std::copy(x, x + B, q);
            small_.forward(block_.data(), &spec_[(size_t)((t * hp_ + hat_) * FB)]);
        }
        const bool moves = cur_ != prev_;
        for (int s = 0; s < 2; s++) {
            head(s, sets_[(size_t)cur_]); std::copy(block_.begin() + B, block_.begin() + 2 * B, out_[s].begin());
            if (moves) { head(s, sets_[(size_t)prev_]); for (int i = 0; i < B; i++) { const float a = (float)(i + 1) / B; out_[s][(size_t)i] = out_[s][(size_t)i] * a + block_[(size_t)(B + i)] * (1 - a); } }
        }
        prev_ = cur_;
        if (tp_) tail();
    }
    void head(int s, const Set& S) {
        std::fill(sum_.begin(), sum_.begin() + FB, C());
        for (int i = 0; i < ins_; i++) { const int t = streamOf(s, i); for (int q = 0; q < hp_; q++) addProduct(&spec_[(size_t)((t * hp_ + (hat_ + q) % hp_) * FB)], &S.head[headAt(s, i, q)], sum_.data(), FB); }
        small_.inverse(sum_.data(), block_.data());
    }
    void tail() {
        if (tick_ == 0) for (int s = 0; s < 2; s++) std::swap(tout_[s], tnext_[s]);
        for (int s = 0; s < 2; s++) { const float* t = &tout_[s][(size_t)(tick_ * B)]; for (int i = 0; i < B; i++) out_[s][(size_t)i] += t[i]; std::copy(in_[s].begin(), in_[s].end(), tin_[s].begin() + T + tick_ * B); }
        const int step = (tick_ + 1) % 16, ring = tp_ + 1;
        if (step == 0) {   // a block of T is complete
            tat_ = (tat_ + ring - 1) % ring; tprev_ = tcur_; tcur_ = cur_;
            for (int s = 0; s < 2; s++) { big_->forward(tin_[s].data(), &tspec_[(size_t)((s * ring + tat_) * FT)]); std::copy(tin_[s].begin() + T, tin_[s].end(), tin_[s].begin()); }
            for (auto& a : tacc_) for (auto& b : a) std::fill(b.begin(), b.end(), C());
        } else if (step < 14) {
            const int a = tp_ * (step - 1) / 13, z = tp_ * step / 13;
            for (int q = a; q < z; q++) for (int s = 0; s < 2; s++) for (int i = 0; i < 2; i++) for (int m = 0; m < (tcur_ != tprev_ ? 2 : 1); m++)
                addProduct(&tspec_[(size_t)((i * ring + (tat_ + q) % ring) * FT)], &sets_[(size_t)(m ? tprev_ : tcur_)].tail[tailAt(s, i, q)], tacc_[s][m].data(), FT);
        } else {
            const int s = step - 14; big_->inverse(tacc_[s][0].data(), block_.data()); std::copy(block_.begin() + T, block_.begin() + 2 * T, tnext_[s].begin());
            if (tcur_ != tprev_) { big_->inverse(tacc_[s][1].data(), block_.data()); for (int i = 0; i < T; i++) { const float a = (float)(i + 1) / T; tnext_[s][(size_t)i] = tnext_[s][(size_t)i] * a + block_[(size_t)(T + i)] * (1 - a); } }
        }
        tick_ = (tick_ + 1) & 15;
    }

    // the track as it was recorded: at this place of the song, between the takes that lie around the dials
    void takes(const float* L, const float* R, float* oL, float* oR, int n, float wet, double k) {
        const auto project = ctx_.projectTempo();
        const double frame = winStart + winOff, bpm = std::max(1.0, project.bpm), sec = (project.beat0 + frame * bpm / 60 / sr_) * 60 / bpm;
        const bool here = !project.mapped && std::fabs(bpm - bpm_) < 1e-3;
        if (!here) { if (oL != L) std::copy(L, L + n, oL); if (oR != R) std::copy(R, R + n, oR); return; }
        const bool rolls = RenderContext::rolling(); const long from = std::lround(sec * sr_);
        std::array<float, 512> a, b;
        for (int d = 0; d < n; d += 512) {
            const int m = std::min(512, n - d); std::fill(a.begin(), a.begin() + m, 0.f); std::fill(b.begin(), b.begin() + m, 0.f);
            const float g = (float)(1 - std::pow(1 - k, m));
            for (size_t r = 0; r < files_.size(); r++) {
                const float w0 = now_[r], w1 = std::fabs(want_[r] - w0) < 1e-5f ? want_[r] : w0 + (want_[r] - w0) * g; now_[r] = w1;
                if (!rolls || (std::fabs(w0) < 1e-5f && std::fabs(w1) < 1e-5f)) continue;
                const auto &l = *files_[r].l, &q = *files_[r].r; const float s = (w1 - w0) / (float)m;
                for (int i = 0; i < m; i++) { const long at = from + d + i; if (at < 0 || at >= (long)l.size()) continue; const float w = (w0 + s * (float)i) * gains_[r]; a[(size_t)i] += l[(size_t)at] * w; b[(size_t)i] += q[(size_t)at] * w; }
            }
            for (int i = 0; i < m; i++) { mix_ += (wet - mix_) * (float)k; oL[d + i] = L[d + i] + (a[(size_t)i] - L[d + i]) * mix_; oR[d + i] = R[d + i] + (b[(size_t)i] - R[d + i]) * mix_; }
        }
    }

    RenderContext& ctx_; double sr_; Mode mode_ = None; double bpm_ = 0, len_ = 0; int pre_ = 0, ins_ = 2, hp_ = 0, tp_ = 0;
    std::vector<Dial> dials_; std::vector<int> filters_; std::vector<float> gains_, want_, now_, asked_; std::vector<double> place_; pcopy::Weights weights_;
    std::vector<Run> files_; std::vector<Set> raw_; std::array<Set, kSets> sets_; int cur_ = 0, prev_ = 0, tcur_ = 0, tprev_ = 0;
    dsp::RealFft<float> small_; std::unique_ptr<dsp::RealFft<float>> big_;
    std::vector<float> in_[2], out_[2], dry_[2], past_, block_, tin_[2], tout_[2], tnext_[2]; std::vector<C> spec_, sum_, tspec_; std::array<std::vector<C>, 2> tacc_[2];
    std::array<Bender, kGroups> bend_[2]; std::array<std::vector<float>, kGroups> bent_[2];
    int at_ = 0, dat_ = 0, hat_ = 0, tat_ = 0, tick_ = 0; float mix_ = 1;
    Slot<Want, int> slot_;
};

}  // namespace fcopy
}  // namespace al
