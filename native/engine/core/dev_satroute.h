// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Saturate's ways (30 Dec 2026): how its three curves stand to each other, and a tuned feedback loop around them.
//   route  bands  each curve its own part of the spectrum (dev_sat.h, as it always was)
//          row    one after the other: Low's curve into Mid's into High's, the whole sound through each
//          side   side by side: the whole sound into all three, their levels mix them
//          ms     Low's curve shapes the middle, High's the sides
//   fb     how much of what comes out goes in again, one turn of the note `fbn` later: the overtones of that note ring. The loop is
//          bent softly, has no lows under 40 Hz and no highs over 7 kHz, and closes when nothing comes in, so it never plays by itself
// Every curve of the last three ways is a Drive of its own (sat::Core with one band), so model, make-up and oversampling are the same.
// At `bands` with no feedback the sound is bit for bit dev_sat.h's.
#pragma once
#include <complex>
#include <memory>
#include <vector>
#include "dev_sat.h"
#include "shelf.h"

namespace al {
namespace sat {

struct Ways : Processor {
    enum Way { Bands, Row, Side, Ms };
    static int wayOf(const std::string& s) { return s == "row" ? Row : s == "side" ? Side : s == "ms" ? Ms : Bands; }
    static constexpr int kPiece = 128, kLoop = 8192;
    static constexpr double kLow = 24, kHigh = 84;   // the note's range: 33 Hz to 1 kHz

    bool ownGain() const override { return true; }
    struct Three { std::unique_ptr<Core> st[3], dry[3]; }; Brought<Three> three;
    Core bands; std::unique_ptr<Core> st[3], dry[3]; RenderContext& ctx; const double sr;
    int way = Bands, made = -1; bool first = true;
    double mix = 1, mixT = 1, out = 1, outT = 1, fb = 0, fbT = 0, len = 100, lenT = 100, a = 0, aLen = 0;
    double env = 0, rel = 0, hp[2] = {0, 0}, lp[2] = {0, 0}, cH = 0, cL = 0;
    std::vector<float> loop[2]; int at = 0; float dr[5] = {}; uint32_t seq = 0; int count = 0;

    explicit Ways(RenderContext& c) : bands(c, false), ctx(c), sr(c.sampleRate) {
        a = 1 - std::exp(-1 / (.008 * sr)); aLen = 1 - std::exp(-1 / (.03 * sr)); rel = std::exp(-1 / (.05 * sr));
        cH = 1 - std::exp(-2 * PI * 40 / sr); cL = 1 - std::exp(-2 * PI * 7000 / sr);
        for (auto& l : loop) l.assign(kLoop, 0.f);
    }
    static JValue numbers(const char* mode, const JValue& sq) {
        JValue j; j.t = JValue::Object; const auto num = [&](const char* k, double v) { JValue x; x.t = JValue::Number; x.n = v; j.o.push_back({k, x}); };
        num("drive", 20); num("bias", 0); num("tone", 20000); num("mix", 100); num("out", 0);
        JValue m; m.t = JValue::String; m.s = mode; j.o.push_back({"mode", m}); JValue q; if (sq.t == JValue::String) { q.t = sq.t; q.s = sq.s; } j.o.push_back({"_sq", q}); return j;
    }
    std::unique_ptr<Three> makeThree() const {
        auto t = std::make_unique<Three>();
        for (int i = 0; i < 3; i++) {
            t->st[i] = std::make_unique<Core>(ctx, true); t->dry[i] = std::make_unique<Core>(ctx, true);
            JValue d = numbers("clip", JValue()); d.o[3].second.n = 0; t->st[i]->init(numbers("tube", JValue())); t->dry[i]->init(d); t->dry[i]->set(noChange());
        }
        return t;
    }
    void bring(const JValue& np) override { const JValue& r = np["route"]; if (r.t == JValue::String && wayOf(r.s) != Bands) three.bring([&] { return makeThree(); }); }
    static void put(Core& c, int i, double v) { if (c.numGet(i) != v) c.setNum(i, v); }
    void set(const JValue& np) override {
        Processor::set(np); bands.set(np);
        way = wayOf(p.at("route").str());
        if (way != Bands && !st[0]) {
            std::unique_ptr<Three> own; Three* t = three.take(); if (!t) { own = makeThree(); t = own.get(); }
            for (int i = 0; i < 3; i++) { st[i] = std::move(t->st[i]); dry[i] = std::move(t->dry[i]); }
        }
        if (way != Bands) for (int i = 0; i < 3; i++) {
            static const JValue tube = [] { JValue t; t.t = JValue::String; t.s = "tube"; return t; }();
            static const JValue eco = [] { JValue t; t.t = JValue::String; t.s = "eco"; return t; }();
            const char* mk[3] = {"m1", "m2", "m3"}; const JValue& m = p.at(mk[i]); const JValue& sq = Core::ticked(p.at("light")) ? eco : p.at("_sq");   // the box Light holds in every order
            st[i]->word("mode", m.t == JValue::String && !m.s.empty() ? m : tube); st[i]->word("_sq", sq); dry[i]->word("_sq", sq);
        }
        targets();
    }
    // made with its settings (Processor::init only stores them): the ones inside get them here, before the first block
    void ready() override { const JValue all = p.v; set(all); pv = 0; }
    void setNum(int idx, double v) override { Processor::setNum(idx, v); bands.setNum(idx, v); targets(); }
    void targets() {
        const double lv[3] = {p.nnNum("l1", 0), p.nnNum("l2", 0), p.nnNum("l3", 0)}, d[3] = {p.nnNum("d1", 20), p.nnNum("d2", 20), p.nnNum("d3", 20)};
        if (way != Bands) for (int i = 0; i < 3; i++) {
            put(*st[i], 0, d[i]); put(*st[i], 1, p.nnNum("bias", 0)); put(*st[i], 4, lv[i] - (way == Side ? 9.542425 : 0));   // three alike add up to one
            put(*st[i], 2, way == Row && i < 2 ? 20000 : p.nnNum("tone", 20000));
        }
        mixT = std::min(1., std::max(0., p.nnNum("mix", 100) / 100)); outT = std::exp(std::min(24., std::max(-24., p.nnNum("out", 0))) * DBG) * ogGain(p);
        fbT = std::min(1., std::max(0., p.nnNum("fb", 0) / 100));
        const double hz = 440 * std::pow(2., (std::min(kHigh, std::max(kLow, p.nnNum("fbn", 45))) - 69) / 12);
        lenT = turnOf(hz);
        if (first) { mix = mixT; out = outT; fb = fbT; len = lenT; first = false; }
    }
    // one turn of the loop is one wave of the note: what the filters and the curves' oversampling turn it by on the way is taken off
    double turnOf(double hz) const {
        using C = std::complex<double>;
        const C z = std::polar(1., -2 * PI * hz / sr); const auto low = [&](double c) { return c / (1. - (1 - c) * z); };
        C h = low(cL) * (1. - low(cH)); const C block = (1. - z) / (1. - (1 - 2 * PI * 3 / sr) * z);   // each curve's own block against an offset
        const int n = way == Row ? 3 : 1; for (int i = 0; i < n; i++) h *= block;
        const double tone = std::max(500., p.nnNum("tone", 20000)); if (tone < 19990) h *= low(1 - std::exp(-2 * PI * tone / sr));
        if (way == Bands) for (double fc : {std::min(800., std::max(40., p.nnNum("x1", 150))), std::min(12000., std::max(800., p.nnNum("x2", 2500)))}) {
            const double q = std::tan(PI * hz / sr) / std::tan(PI * fc / sr); h *= std::polar(1., -2 * std::atan2(1.41421356237 * q, 1 - q * q)); }   // the splits' turn of phase
        const JValue& sq = p.at("_sq"); const std::string s = sq.t == JValue::String ? sq.str() : "";
        const double late = s == "clean" ? 5.346 : s == "classic" || s == "eco" ? .5 : 4.249;   // measured: one curve's way up to its rate and down again, in samples
        const double wave = sr / hz; double t = wave * (1 + std::arg(h) / (2 * PI)) - n * late;
        while (t < 24) t += wave;
        return std::min(t, kLoop - 200.);
    }

    // the curves on m frames
    void shape(const float* x, const float* y, float* ol, float* or_, int m) {
        if (way == Bands) { bands.process(x, y, ol, or_, m); return; }
        float t[2][kPiece], u[2][kPiece], dl[2][kPiece];
        const bool some = mix < .9999 || mixT < .9999;
        if (way == Row) { st[0]->process(x, y, t[0], t[1], m); st[1]->process(t[0], t[1], u[0], u[1], m); st[2]->process(u[0], u[1], ol, or_, m); }
        else if (way == Side) {
            st[0]->process(x, y, ol, or_, m);
            for (int k = 1; k < 3; k++) { st[k]->process(x, y, t[0], t[1], m); for (int i = 0; i < m; i++) { ol[i] += t[0][i]; or_[i] += t[1][i]; } }
        } else {
            for (int i = 0; i < m; i++) { t[0][i] = .5f * (x[i] + y[i]); t[1][i] = .5f * (x[i] - y[i]); }
            st[0]->process(t[0], t[0], u[0], u[0 + 1], m); float s[2][kPiece]; st[2]->process(t[1], t[1], s[0], s[1], m);
            for (int i = 0; i < m; i++) { ol[i] = u[0][i] + s[0][i]; or_[i] = u[0][i] - s[0][i]; }
        }
        if (some) {   // the dry sound takes the same turn of phase, stage by stage
            dry[0]->process(x, y, dl[0], dl[1], m);
            if (way == Row) { dry[1]->process(dl[0], dl[1], t[0], t[1], m); dry[2]->process(t[0], t[1], dl[0], dl[1], m); }
        }
        for (int i = 0; i < m; i++) {
            mix += (mixT - mix) * a; out += (outT - out) * a;
            const double g = mix * out, h = some ? (1 - mix) * out : 0;
            ol[i] = (float)(ol[i] * g + (some ? dl[0][i] * h : 0)); or_[i] = (float)(or_[i] * g + (some ? dl[1][i] * h : 0));
        }
    }
    void process(const float* L, const float* R, float* oL, float* oR, int n) override {
        if (!R) R = L;
        const bool turning = fbT > 0 || fb > 1e-5;
        if (!turning && way == Bands) { fb = 0; bands.process(L, R, oL, oR, n); tell(n); return; }
        for (int i = 0; i < n;) {
            const int m = std::min({n - i, kPiece, turning ? std::max(8, (int)std::min(len, lenT) - 3) : kPiece});
            float x[2][kPiece];
            if (!turning) { std::memcpy(x[0], L + i, sizeof(float) * m); std::memcpy(x[1], R + i, sizeof(float) * m); }
            else for (int j = 0; j < m; j++) {
                fb += (fbT - fb) * a; len += (lenT - len) * aLen;
                const double in = std::max(std::fabs(L[i + j]), std::fabs(R[i + j])); env = std::max(in, env * rel);
                const double open = std::min(1., std::max(0., (env - .001) * 60)) * fb;   // whole from -36 dB up, shut under -60
                for (int c = 0; c < 2; c++) {
                    double back = read(c, at + j - len);
                    hp[c] += (back - hp[c]) * cH; back -= hp[c]; lp[c] += (back - lp[c]) * cL; back = lp[c];
                    x[c][j] = (float)((c ? R : L)[i + j] * (1 - .35 * fb) + std::tanh(back) * open * .9);
                }
            }
            shape(x[0], x[1], oL + i, oR + i, m);
            if (turning) {
                const double un = 1 / std::max(1e-3, out);   // Output is behind the loop
                for (int j = 0; j < m; j++) { const int k = (at + j) & (kLoop - 1); loop[0][(size_t)k] = (float)(oL[i + j] * un); loop[1][(size_t)k] = (float)(oR[i + j] * un); }
                at = (at + m) & (kLoop - 1);
                if (fbT <= 0 && fb < 1e-5) { fb = 0; for (auto& l : loop) std::fill(l.begin(), l.end(), 0.f); }
            }
            i += m;
        }
        if (n && (!std::isfinite(oL[n - 1]) || !std::isfinite(oR[n - 1]))) { for (auto& l : loop) std::fill(l.begin(), l.end(), 0.f); for (int c = 0; c < 2; c++) hp[c] = lp[c] = 0; for (int i = 0; i < n; i++) oL[i] = oR[i] = 0; }
        tell(n);
    }
    double read(int c, double t) const {
        const double f0 = std::floor(t), f = t - f0; const int k = (int)f0; const auto q = [&](int d) { return (double)loop[c][(size_t)((k + d) & (kLoop - 1))]; };
        const double y0 = q(-1), y1 = q(0), y2 = q(1), y3 = q(2), c1 = .5 * (y2 - y0), c2 = y0 - 2.5 * y1 + 2 * y2 - .5 * y3, c3 = .5 * (y3 - y0) + 1.5 * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }
    void tell(int n) {   // as sat::Core tells: the peak into the curves, the mix, and each curve's own
        if ((count += n) < 512) return;
        count = 0; float o[8] = {}; uint32_t q = 0;
        if (way == Bands) { bands.drRead(o, q); for (int i = 0; i < 5; i++) dr[i] = o[i]; }
        else { dr[0] = 0; dr[1] = (float)mix; for (int k = 0; k < 3; k++) { st[k]->drRead(o, q); dr[2 + k] = way == Ms && k == 1 ? 0 : o[2]; dr[0] = std::max(dr[0], dr[2 + k]); } }
        seq++;
    }
    int drRead(float* o, uint32_t& s) const override { s = seq; for (int i = 0; i < 5; i++) o[i] = dr[i]; return 5; }
    void flushTiny() override {
        bands.flushTiny(); for (int i = 0; i < 3; i++) if (st[i]) { st[i]->flushTiny(); dry[i]->flushTiny(); }
        for (int c = 0; c < 2; c++) { hp[c] = fl(hp[c]); lp[c] = fl(lp[c]); } env = fl(env);
    }
    std::vector<std::pair<std::string, double>> meters() const override { return bands.meters(); }
};

}  // namespace sat
}  // namespace al
