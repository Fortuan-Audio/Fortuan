// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The dynamics family of the web engine's worklets, ported statement by statement (task NB-N3a):
//   limit -> 'al-limit' (class Lim), gate -> 'al-gate' (Gate), deess -> 'al-deess' (Dss)
// Source: WLSRC in index.html (v0.229). Rules: every JavaScript number is a double here, every Float32Array
// is float, the order of operations is the JavaScript order, no fused multiply-add (-ffp-contract=off).
// Meter fields are kept because they are state the interface reads (the engine keeps all state).
#pragma once
#include <memory>
#include <vector>
#include "device.h"
#include "kglide.h"
#include "look_ahead.h"

namespace al {
namespace dyn {
using namespace js;

// 4x inter-sample peak estimate on the segment between s1 and s2 (tpk in WLSRC)
inline double tpk(double s0, double s1, double s2, double s3) {
    return js::max(js::abs((-s0 + 9 * s1 + 9 * s2 - s3) / 16), js::abs((-9 * s0 + 111 * s1 + 29 * s2 - 3 * s3) / 128),
                   js::abs((-3 * s0 + 29 * s1 + 111 * s2 - 9 * s3) / 128));
}

// ---------- task NB 1.19 (lane N's SQ4, sq-next.md 'Native (NB) still needs SQTP'): the Limiter's style "True peak 4x" ('tp4') ----------
// SQTP in index.html, line by line: ITU-R BS.1770-5 4x detection (48 taps), both channels linked, min-hold + moving average over the
// look-ahead, two release followers, then a 4x clip done as an error signal (low-passed back and subtracted). Latency look-ahead + 18
// (the page's fxLat counts it). Float32Array -> float, Float64Array -> double, as in the page.
struct SqTp {
    static const double* H() {
        static const double h[48] = {0.001708984375,0.010986328125,-0.0196533203125,0.033203125,-0.0594482421875,0.1373291015625,0.97216796875,-0.102294921875,0.047607421875,-0.026611328125,0.014892578125,-0.00830078125,-0.0291748046875,0.029296875,-0.0517578125,0.089111328125,-0.16650390625,0.465087890625,0.77978515625,-0.2003173828125,0.1015625,-0.0582275390625,0.0330810546875,-0.0189208984375,-0.0189208984375,0.0330810546875,-0.0582275390625,0.1015625,-0.2003173828125,0.77978515625,0.465087890625,-0.16650390625,0.089111328125,-0.0517578125,0.029296875,-0.0291748046875,-0.00830078125,0.014892578125,-0.026611328125,0.047607421875,-0.102294921875,0.97216796875,0.1373291015625,-0.0594482421875,0.033203125,-0.0196533203125,0.010986328125,0.001708984375};
        return h;
    }
    static const double* HP() {
        struct T { double hp[48]; T() { const double* h = H(); for (int p = 0; p < 4; p++) for (int k = 0; k < 12; k++) hp[4 * k + p] = h[p * 12 + k] * .25; } };
        static const T t; return t.hp;   // made once, whatever thread asks first
    }
    double sr; int D;
    std::vector<float> dl[2];
    int w = 0, qw = 0;
    double hq[2][24] = {}, yq[2][24] = {}, yr[2][16] = {}, E[2][64] = {};
    double ez = 99, sp = 0, e1 = 1, e2 = 1, n = 0, ip = 0, op = 0, mn = 1, cut = 0;
    int L = -1, W = 0, Q = 0, qh = 0, qt = 0, at = 0;   // at: the place in ring, n modulo W
    std::vector<double> ring, dq, dv;
    double sum = 0;
    explicit SqTp(double rate) : sr(rate) {
        (void)HP();
        D = (int)js::ceil(sr * .011) + 32;
        dl[0].assign(D, 0.0f); dl[1].assign(D, 0.0f);
        const size_t most = (size_t)js::round(.01 * sr) + 1; ring.reserve(most); dq.reserve(2 * most + 4); dv.reserve(2 * most + 4);
    }
    void reset(int look) {
        L = look; W = look + 1; ring.assign(W, 1.0); sum = W; Q = 2 * W + 4;
        dq.assign(Q, 0.0); dv.assign(Q, 0.0); qh = 0; qt = 0; n = 0; at = 0;
    }
    // before it takes over with another look-ahead: a clean start
    void start(int look, const SqTp& o) {
        reset(look); std::fill(dl[0].begin(), dl[0].end(), 0.0f); std::fill(dl[1].begin(), dl[1].end(), 0.0f);
        std::memset(hq, 0, sizeof hq); std::memset(yq, 0, sizeof yq); std::memset(yr, 0, sizeof yr); std::memset(E, 0, sizeof E);
        w = qw = 0; ez = 99; sp = 0; e1 = o.e1; e2 = o.e2;
    }
    void clearPeaks() { ip = op = 0; mn = 1; }
    static double seg(const double* q, int w) {
        const double* h = H(); double m = 0;
        for (int p = 0; p < 48; p += 12) { double s = 0; for (int k = 0; k < 12; k++) s += h[p + k] * q[w + 11 - k]; if (s < 0) s = -s; if (s > m) m = s; }
        return m;
    }
    // one frame, with its gain on it; ce, go: Ceiling and Out
    void tick(double l, double r, double ce, double go, double rc1, double rc2, double& outL, double& outR) {
        const double* h = H(); const double* hp = HP(); const double cl = ce * go; const int d0 = L + 6;
        double* hA = hq[0]; double* hB = hq[1]; double* yA = yq[0]; double* yB = yq[1];
        double* rA = yr[0]; double* rB = yr[1]; double* EA = E[0]; double* EB = E[1];
        hA[qw] = hA[qw + 12] = l; hB[qw] = hB[qw + 12] = r;
        const int wq = qw == 11 ? 0 : qw + 1;
        double a = 0;
        for (int k = wq; k < wq + 12; k++) { const double u = std::fabs(hA[k]), v = std::fabs(hB[k]); if (u > a) a = u; if (v > a) a = v; }
        double sg = std::max(std::max(std::fabs(hA[wq + 5]), std::fabs(hA[wq + 6])), std::max(std::fabs(hB[wq + 5]), std::fabs(hB[wq + 6])));
        if (a * 2.0229 > ce && sg < a * 2.0229) sg = std::max(sg, std::max(seg(hA, wq), seg(hB, wq)));
        const double pk = sg > sp ? sg : sp; sp = sg; if (pk > ip) ip = pk;
        const double need = pk > ce ? ce / pk : 1;
        while (qt != qh) { const int b4 = qt ? qt - 1 : Q - 1; if (!(dv[b4] >= need)) break; qt = b4; }
        dq[qt] = n; dv[qt] = need; if (++qt == Q) qt = 0;
        while (dq[qh] <= n - W) if (++qh == Q) qh = 0;
        const double m = dv[qh];
        sum += m - ring[at]; ring[at] = m; if (++at == W) at = 0;
        const double ga = std::min(1.0, sum / W);
        e1 = ga < e1 ? ga : e1 + (ga - e1) * rc1; e2 = ga < e2 ? ga : e2 + (ga - e2) * rc2;
        const double g = (ga >= 1 && e1 >= 1 && e2 >= 1) ? 1 : (e1 + e2) * .5;
        dl[0][w] = f32(l); dl[1][w] = f32(r);
        const int rp = w >= d0 ? w - d0 : w - d0 + D;
        const double yl = (double)dl[0][rp] * g * go, yrr = (double)dl[1][rp] * g * go;
        if (++w == D) w = 0;
        if (g < mn) mn = g;
        yA[qw] = yA[qw + 12] = yl; yB[qw] = yB[qw + 12] = yrr;
        const int t = ((int64_t)n * 4) & 63;
        double b = 0;
        for (int k = wq; k < wq + 12; k++) { const double u = std::fabs(yA[k]), v = std::fabs(yB[k]); if (u > b) b = u; if (v > b) b = v; }
        if (b * 2.0229 > cl) {
            bool any = false;
            for (int ph = 0; ph < 4; ph++) {
                double s = 0, zz = 0; const int o = ph * 12;
                for (int k = 0; k < 12; k++) { s += h[o + k] * yA[wq + 11 - k]; zz += h[o + k] * yB[wq + 11 - k]; }
                const double ea = s > cl ? s - cl : s < -cl ? s + cl : 0, eb = zz > cl ? zz - cl : zz < -cl ? zz + cl : 0;
                EA[(t + ph) & 63] = ea; EB[(t + ph) & 63] = eb; if (ea != 0 || eb != 0) any = true;
            }
            if (any) ez = 0; else ez++;
        } else {
            for (int ph = 0; ph < 4; ph++) { EA[(t + ph) & 63] = 0; EB[(t + ph) & 63] = 0; }
            ez++;
        }
        const int ri = (int)((int64_t)n & 15), dl12 = (int)(((int64_t)n - 12) & 15);
        rA[ri] = yl; rB[ri] = yrr;
        double ol = rA[dl12], orr = rB[dl12];
        if (ez < 14) {
            double da = 0, db = 0; const int t1 = t + 1;
            for (int k = 0; k < 48; k++) { const int j = (t1 - k) & 63; da += hp[k] * EA[j]; db += hp[k] * EB[j]; }
            ol -= da; orr -= db; cut++;
        }
        ol = ol > cl ? cl : ol < -cl ? -cl : ol; orr = orr > cl ? cl : orr < -cl ? -cl : orr;
        outL = ol; outR = orr;
        const double apk = std::max(std::fabs(ol), std::fabs(orr)); if (apk > op) op = apk;
        qw = wq; n++;
    }
    void flushTiny() {
        for (auto& a : hq) for (double& v : a) Processor::z(v);
        for (auto& a : yq) for (double& v : a) Processor::z(v);
        for (auto& a : yr) for (double& v : a) Processor::z(v);
        for (auto& a : E) for (double& v : a) Processor::z(v);
        Processor::z(e1); Processor::z(e2); Processor::z(sum);
    }
};

// ---------- true-peak look-ahead limiter ----------
struct LimCore {
    const double sr; const int D;
    std::vector<float> dl[2];
    double h[2][4] = {{0, 0, 0, 0}, {0, 0, 0, 0}};
    double hq[2][24] = {}; int qw = 0;   // the last 12 frames twice in a row, for the exact measure between the samples
    double e1 = 1, e2 = 1, mn = 1, ip = 0, op = 0;
    int L = 0, W = 0;
    std::vector<float> ring;
    double sum = 0;
    std::vector<double> dq;
    std::vector<float> dv;
    int qh = 0, qt = 0, at = 0;   // at: the place in ring, nn modulo W
    double nn = 0;  // this.n
    int w = 0;
    bool tp = true, smooth2 = true;
    explicit LimCore(double rate) : sr(rate), D((int)js::ceil(rate * .03) + 16) {
        dl[0].assign(D, 0); dl[1].assign(D, 0); ring.reserve((size_t)D);
        reset(2);
    }
    void reset(int look) {
        L = std::min(look, D - 1); W = L + 1;
        ring.assign(W, 1.0f); sum = W;
        dq.assign((size_t)D * 2, 0); dv.assign((size_t)D * 2, 0);
        qh = 0; qt = 0; nn = 0; at = 0;
        std::fill(dl[0].begin(), dl[0].end(), 0.0f); std::fill(dl[1].begin(), dl[1].end(), 0.0f);
        w = 0;
    }
    void start(int look, const LimCore& o) { reset(look); std::memset(h, 0, sizeof h); std::memset(hq, 0, sizeof hq); e1 = o.e1; e2 = o.e2; tp = o.tp; smooth2 = o.smooth2; }
    void clearPeaks() { ip = op = 0; mn = 1; }
    // one frame, with its gain on it; ce, go: Ceiling and Out
    void tick(double l, double r, double ce, double go, double rc1, double rc2, double& outL, double& outR) {
        const int Q = D * 2;
        double* h0 = h[0]; double* h1 = h[1];
        h0[0] = h0[1]; h0[1] = h0[2]; h0[2] = h0[3]; h0[3] = l;
        h1[0] = h1[1]; h1[1] = h1[2]; h1[2] = h1[3]; h1[3] = r;
        double pk = js::max(js::abs(l), js::abs(r));
        if (tp) pk = js::max(pk, tpk(h0[0], h0[1], h0[2], h0[3]), tpk(h1[0], h1[1], h1[2], h1[3]));
        hq[0][qw] = hq[0][qw + 12] = l; hq[1][qw] = hq[1][qw + 12] = r; if (++qw == 12) qw = 0;
        if (tp) {   // tpk reads up to 2 dB too little when the sound is bright: the exact measure follows six frames later, well inside the look-ahead
            double a = 0; for (int k = qw; k < qw + 12; k++) a = std::max(a, std::max(std::fabs(hq[0][k]), std::fabs(hq[1][k])));
            if (a * 2.0229 > ce) pk = std::max(pk, std::max(SqTp::seg(hq[0], qw), SqTp::seg(hq[1], qw)));
        }
        if (pk > ip) ip = pk;
        const double need = pk > ce ? ce / pk : 1;
        while (qt != qh) { const int b4 = qt ? qt - 1 : Q - 1; if (!((double)dv[b4] >= need)) break; qt = b4; }
        dq[qt] = nn; dv[qt] = f32(need); if (++qt == Q) qt = 0;
        while (dq[qh] <= nn - W) if (++qh == Q) qh = 0;
        const double m = dv[qh];
        sum += m - (double)ring[at]; ring[at] = f32(m); if (++at == W) at = 0;
        const double ga = sum / W;
        double g;
        if (smooth2) {
            e1 = ga < e1 ? ga : e1 + (ga - e1) * rc1;
            e2 = ga < e2 ? ga : e2 + (ga - e2) * rc2;
            g = (e1 + e2) * .5;
        } else {
            e1 = ga < e1 ? ga : e1 + (ga - e1) * rc2 * 1.6;
            e2 = e1; g = e1;
        }
        dl[0][w] = f32(l); dl[1][w] = f32(r);
        const int rp = w >= L ? w - L : w - L + D;
        double yl = (double)dl[0][rp] * g * go, yr = (double)dl[1][rp] * g * go;
        const double cl = ce * go;
        if (yl > cl) yl = cl; else if (yl < -cl) yl = -cl;
        if (yr > cl) yr = cl; else if (yr < -cl) yr = -cl;
        outL = yl; outR = yr;
        const double apk = js::max(js::abs(yl), js::abs(yr));
        if (apk > op) op = apk;
        if (g < mn) mn = g;
        if (++w == D) w = 0;
        nn++;
    }
    void flushTiny() { for (auto& hh : h) for (double& v : hh) Processor::z(v); for (auto& a : hq) for (double& v : a) Processor::z(v); Processor::z(e1); Processor::z(e2); Processor::z(sum); }
};
// A limiter whose look-ahead can move while it plays: a second one with the new look-ahead hears the last 11 ms (what the
// first one still holds), then the two change places over 10 ms. Both stay under the ceiling, so what is between them does too.
template <class C> struct LimPair {
    C a, b; C *now = &a, *was = &b; int left = 0; const int len; bool set = false;
    explicit LimPair(double sr) : a(sr), b(sr), len(std::max(1, (int)std::lround(.01 * sr))) {}
    void to(int look, double ce, double go, double rc1, double rc2) {
        if (!set) { set = true; now->reset(look); return; }
        if (look == now->L || left) return;
        was->start(look, *now); double x, y;
        for (int k = 1, m = std::min(now->D - 1, (int)(.011 * now->sr)); k <= m; k++) { const int at = (now->w - 1 - m + k + 2 * now->D) % now->D; was->tick(now->dl[0][at], now->dl[1][at], ce, go, rc1, rc2, x, y); }
        std::swap(now, was); left = len; now->clearPeaks();
    }
    void tick(double l, double r, double ce, double go, double rc1, double rc2, double& x, double& y) {
        now->tick(l, r, ce, go, rc1, rc2, x, y);
        if (!left) return;
        double u, v; was->tick(l, r, ce, go, rc1, rc2, u, v); const double k = (double)--left / len; x += (u - x) * k; y += (v - y) * k;
    }
};
struct Lim : Processor {
    double sr;
    LimPair<LimCore> core;
    LimPair<SqTp> sqt;   // style 'tp4'
    KGlide kgI, kgO, kgC;   // task NB knob glides: Gain, Out, Ceiling
    double c = 0;
    explicit Lim(RenderContext& ctx) : sr(ctx.sampleRate), core(ctx.sampleRate), sqt(ctx.sampleRate) {}
    // the look-ahead in frames, without what tp4's own filters take
    int look(const std::string& st) const {
        const double look = js::max(1, js::round(p.orNum("look", 2) * sr / 1000));
        if (st == "tp4") return (int)js::min(js::round(.01 * sr), look);
        return st == "aggressive" ? (int)js::max(1, js::shr(look, 2)) : (int)look;
    }
    int lookAhead() const override { const std::string st = p.orStr("style", "clean"); return look(st) + (st == "tp4" ? 18 : 0); }
    void process(const float* L, const float* R, float* oL, float* oR, int n) override {
        const std::string st = p.orStr("style", "clean"); const bool tp = p.notFalse("tp"), smooth2 = st == "transparent" || st == "clean";
        if (st == "tp4") { run(sqt, look(st), L, R, oL, oR, n); return; }
        for (LimCore* k : {&core.a, &core.b}) { k->tp = tp; k->smooth2 = smooth2; }
        run(core, look(st), L, R, oL, oR, n);
    }
    template <class C> void run(LimPair<C>& t, int look, const float* L, const float* R, float* oL, float* oR, int n) {
        const double giT = dB(p.orNum("gain", 0)), goT = dB(p.orNum("out", 0)), ceT = dB(p.nnNum("ceil", -.3));   // task NB knob glides
        kgI.rate(sr); kgO.rate(sr); kgC.rate(sr);
        const double rel = js::max(5, p.orNum("rel", 120)) / 1000, rc1 = 1 - js::exp(-1 / (rel * .12 * sr)), rc2 = 1 - js::exp(-1 / (rel * sr));
        t.to(look, ceT, goT, rc1, rc2);
        for (int i = 0; i < n; i++) {
            const double gi = kgI.step(giT), go = kgO.step(goT), ce = kgC.step(ceT); double x, y;
            t.tick(L[i] * gi, R[i] * gi, ce, go, rc1, rc2, x, y);
            oL[i] = f32(x); oR[i] = f32(y);
        }
        c += n;
        if (c >= 1024) { c = 0; lastIn = t.now->ip; lastOut = t.now->op; lastGain = t.now->mn; t.now->clearPeaks(); drSeq++; }
    }
    double lastIn = 0, lastOut = 0, lastGain = 1;
    uint32_t drSeq = 0;   // task PW 3: Lim: the worklet's {i,o,g} every 1024 frames
    int drRead(float* o, uint32_t& seq) const override { seq = drSeq; o[0] = (float)lastIn; o[1] = (float)lastOut; o[2] = (float)lastGain; return 3; }
    std::vector<std::pair<std::string, double>> meters() const override { return {{"i", lastIn}, {"o", lastOut}, {"g", lastGain}}; }
    void flushTiny() override {
        core.a.flushTiny(); core.b.flushTiny();
        sqt.a.flushTiny(); sqt.b.flushTiny();
    }
};

// ---------- gate / expander ----------
struct Gate : Processor {
    double sr;
    int D;
    std::vector<float> dl[2];
    int w = 0;
    double lv = 0, g = 0;
    bool open = false;
    double hold = 0, hp[2] = {0, 0}, lp[2] = {0, 0}, c = 0, mg = 1, ml = 0, mo = 0;   // hp, lp: the middle and the side of the key
    LookAhead la;
    explicit Gate(RenderContext& ctx) : sr(ctx.sampleRate) {
        D = (int)js::ceil(sr * .02) + 8; la.init(sr);
        dl[0].assign(D, 0); dl[1].assign(D, 0);
    }
    int lookAhead() const override { return (int)js::round(p.orNum("look", 0) * sr / 1000); }
    int ahead() const override { return lookAhead(); }
    void process(const float* L, const float* R, float* oL, float* oR, int n) override {
        const double thr = p.nnNum("thr", -40), hy = p.nnNum("hyst", 4), fl = dB(p.nnNum("floor", -80)),
                     ca = 1 - js::exp(-1 / (js::max(.05, p.orNum("att", 1)) / 1000 * sr)),
                     cr = 1 - js::exp(-1 / (js::max(1, p.orNum("rel", 120)) / 1000 * sr)),
                     holdv = p.nnNum("hold", 40) / 1000 * sr,   // task NB 1.27: Hold 0 ms is 0 (GEM note)
                     hpc = 1 - js::exp(-TAU * p.orNum("hpf", 20) / sr),
                     lpc = 1 - js::exp(-TAU * js::min(sr * .45, p.orNum("lpf", 20000)) / sr);
        const bool ex = p.is("mode", "expander"), listen = p.truthy("listen");
        const double ra = p.orNum("ratio", 2), dec = js::exp(-1 / (.005 * sr));
        la.to(sees ? 0 : js::min(D - 1, lookAhead()));
        const float* kL = keyL ? keyL + keyPos : nullptr; const float* kR = keyR ? keyR + keyPos : kL;   // task NB FX run 53: sidechain (al-mxgate)
        for (int i = 0; i < n; i++) {
            // it hears the middle and the side, the louder one counts: a sound whose sides cancel out opens the gate too
            const double l = kL ? kL[i] : L[i], r = kL ? kR[i] : R[i]; double d = (l + r) * .5, sd = (l - r) * .5;
            hp[0] += hpc * (d - hp[0]); d -= hp[0]; hp[1] += hpc * (sd - hp[1]); sd -= hp[1];
            lp[0] += lpc * (d - lp[0]); d = lp[0]; lp[1] += lpc * (sd - lp[1]); sd = lp[1];
            const double a = js::max(js::abs(d), js::abs(sd));
            lv = a > lv ? a : lv * dec + a * (1 - dec);
            const double ldb = lg(lv);
            if (!open && ldb > thr) { open = true; hold = holdv; }
            else if (open) { if (ldb > thr - hy) hold = holdv; else if (--hold <= 0) open = false; }
            double tg;
            if (ex) { const double under = js::max(0, thr - ldb); tg = js::max(fl, dB(-under * (ra - 1))); }
            else tg = open ? 1 : fl;
            if (ex && open) tg = 1;
            g += (tg - g) * (tg > g ? ca : cr);
            dl[0][w] = L[i]; dl[1][w] = R[i];
            const int rp = (w - la.d + D) % D;
            double x = dl[0][rp], y = dl[1][rp], k;
            if (la.fading(k)) { const int old = (w - la.was + D) % D; x = dl[0][old] + (x - dl[0][old]) * k; y = dl[1][old] + (y - dl[1][old]) * k; }
            if (listen) { oL[i] = f32(d); oR[i] = f32(d); }
            else { oL[i] = f32(x * g); oR[i] = f32(y * g); }
            w = (w + 1) % D;
            if (g < mg) mg = g;
            if (ldb > ml) ml = ldb;
            if (open) mo = 1;
        }
        c += n;
        if (c >= 512) { c = 0; lastLv = ml; lastG = mg; lastOpen = mo; mg = 1; ml = -120; mo = 0; drSeq++; }
    }
    double lastLv = -120, lastG = 1, lastOpen = 0;
    uint32_t drSeq = 0;   // task PW 3: Gate: the worklet's {lv,g,open} every 512 frames
    int drRead(float* o, uint32_t& seq) const override { seq = drSeq; o[0] = (float)lastLv; o[1] = (float)lastG; o[2] = (float)lastOpen; return 3; }
    bool runsOnSilence() const override { return keyL != nullptr; }
    std::vector<std::pair<std::string, double>> meters() const override { return {{"lv", lastLv}, {"g", lastG}, {"open", lastOpen}}; }
    void flushTiny() override { z(lv); z(g); z(hold); z(hp[0]); z(hp[1]); z(lp[0]); z(lp[1]); z(c); z(mg); z(ml); z(mo); }
};

// ---------- de-esser ----------
struct Dss : Processor {
    double sr;
    double zz[4] = {0, 0, 0, 0};
    double env = 0, gr = 0, c = 0, mx = 0, dl = 0;
    KGlide kgO;   // task NB knob glides: Out
    struct K { double b0, b2, a1, a2; };
    explicit Dss(RenderContext& ctx) : sr(ctx.sampleRate) {}
    K bp(double f, double q) const {
        const double w = TAU * f / sr, al = js::sin(w) / (2 * q), a0 = 1 + al;
        return {al / a0, -al / a0, -2 * js::cos(w) / a0, (1 - al) / a0};
    }
    double bq(int ch, double x, const K& k) {
        const int o = ch * 2;
        const double y = k.b0 * x + zz[o];
        zz[o] = zz[o + 1] - k.a1 * y;
        zz[o + 1] = k.b2 * x - k.a2 * y;
        return y;
    }
    void process(const float* L, const float* R, float* oL, float* oR, int n) override {
        const K k = bp(js::min(sr * .45, p.orNum("freq", 6500)), js::max(.3, p.orNum("q", 1.5)));
        const double thr = p.nnNum("thr", -30), rt = p.orNum("ratio", 4), rg = p.nnNum("range", 12),
                     ca = 1 - js::exp(-1 / (js::max(.1, p.orNum("att", 1)) / 1000 * sr)),
                     cr = 1 - js::exp(-1 / (js::max(1, p.orNum("rel", 60)) / 1000 * sr)),
                     goT = dB(p.orNum("out", 0)),   // task NB knob glides
                     up = 1 - js::pow(.8, 48000 / sr), down = 1 - js::pow(.9995, 48000 / sr);
        kgO.rate(sr);
        const bool split = p.is("mode", "split"), listen = p.truthy("listen");
        for (int i = 0; i < n; i++) {
            const double go = kgO.step(goT);
            // the band of each side; the louder one of middle and side counts, so an s whose sides cancel out is heard too
            const double bl = bq(0, L[i], k), br = bq(1, R[i], k), y = (bl + br) * .5, a = js::max(js::abs(y), js::abs(bl - br) * .5);
            env += (a - env) * (a > env ? up : down);
            const double d = lg(env * 1.4);
            const double over = js::max(0, d - thr), grt = js::min(rg, over * (1 - 1 / rt));
            gr += (grt - gr) * (grt > gr ? ca : cr);
            const double g = dB(-gr);
            if (listen) { oL[i] = oR[i] = f32(y * go); }
            else if (split) {
                oL[i] = f32(((double)L[i] + (g - 1) * bl) * go);
                oR[i] = f32(((double)R[i] + (g - 1) * br) * go);
            } else { oL[i] = f32((double)L[i] * g * go); oR[i] = f32((double)R[i] * g * go); }
            if (gr > mx) mx = gr;
            dl = js::max(dl, d);
        }
        c += n;
        if (c >= 512) { c = 0; lastGr = mx; lastDet = dl; mx = 0; dl = -120; drSeq++; }
    }
    double lastGr = 0, lastDet = -120;
    uint32_t drSeq = 0;   // the display report every 512 frames: {gain change in dB (<= 0), the detector's level in dB}
    int drRead(float* o, uint32_t& seq) const override { seq = drSeq; o[0] = (float)-lastGr; o[1] = (float)lastDet; return 2; }
    std::vector<std::pair<std::string, double>> meters() const override { return {{"gr", lastGr}, {"det", lastDet}}; }
    void flushTiny() override { for (double& v : zz) z(v); z(env); z(gr); z(c); z(mx); z(dl); }
};

}  // namespace dyn
}  // namespace al
