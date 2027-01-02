// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The Voice device in the native engine (task NB FX run 46, 3 Dec): pitch correction from natural to hard tune, the
// characters (man, woman, child, deeper, brighter, giant, small creature, robot), the choir and harmonies, the doubler.
//
// Written fresh in C++ (streamline N1 N5 N6) from the web version (vxCore and the al-voice worklet, vxWLF): the same
// design, not bit for bit.
//   Pitch: YIN on a copy at about 12 kHz (a 4th order Butterworth low-pass at 4 kHz, two biquads), every 5.3 ms, with
//     parabolic refinement, voicing by aperiodicity and level, octave-jump repair, and the voice class (low, high,
//     child) from the middle pitch of the voiced seconds (reset after 4 s of silence).
//   Voices: TD-PSOLA. Pitch marks one period apart; each voice lays Hann grains of two periods one (changed) period
//     apart, each grain read faster or slower for the formant, and reads them D samples late (D = 2 periods of the
//     lowest pitch of the You range: 65, 85 or 140 Hz), so every grain is complete when it plays. The sum is divided
//     by the window sum and multiplied by the square root of its slow average (level kept when the pitch moves).
// Low delay ("live", 31 Dec 2026), for singing through it: instead of waiting D samples for whole grains, each voice reads
// the input a few milliseconds back at the changed speed and, when it drifts too near or too far, jumps one period with a
// crossfade. 4 ms reported; the true delay moves between 2 ms and about 2 ms + one period. It only works for small shifts
// that keep the singer's own voice. For characters, Formant, harmony intervals and Pitch up to an octave, the voice's
// shape is first taken off by linear prediction, the rest is shifted and the shape is put back, moved (struct Lpc), with
// no more delay. Only One note, and Pitch or Formant beyond an octave, are still sung by the grains.
// The output, dry and wet alike, is exactly D frames late: the page's fxLat already sends D (vxLat) to delay
// compensation for 'voice', so addedLatency stays 0 here (reporting it too would hold the other tracks twice).
// Glides: Mix, Pitch and Formant glide per sample (8 ms); the other knobs act per grain and are crossfaded by the
// overlapping windows; switching between 'nothing to change' (the delayed dry signal) and the voices crossfades in
// 10 ms (the web jumped). Automation and bypass come through the chain as for every device; offline renders run the
// same code, so a bounce equals playback. Not here: the live microphone input (the page's Live button, a web-side
// feature) and the note edits of a clip (the page renders those into the clip's audio, which the engine plays).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "../../dsp/al_biquad.h"
#include "../../dsp/al_dsp.h"
#include "device.h"
#include "note_sense.h"
#include "part_follow.h"

namespace al {
namespace vox {

using namespace al::dsp;

static constexpr double kPi = 3.14159265358979323846;

inline double midiOf(double f) { return 69 + 12 * std::log2(f / 440); }
inline double hzOf(double m) { return 440 * std::exp2((m - 69) / 12); }
inline bool inSc(const std::vector<int>& sc, int pc) { return std::find(sc.begin(), sc.end(), pc) != sc.end(); }
inline int pcOf(int k, int key) { return (((k - key) % 12) + 12) % 12; }
// the nearest allowed note with hysteresis around the previous target
inline double snap(double m, int key, const std::vector<int>& sc, double prev, double hyst) {
    const int base = (int)std::lround(m); double best = m, bd = 99;
    for (int k = base - 7; k <= base + 7; k++) if (inSc(sc, pcOf(k, key))) { const double d = std::fabs(k - m); if (d < bd) { bd = d; best = k; } }
    if (prev > 0 && best != prev) { if (inSc(sc, pcOf((int)prev, key)) && std::fabs(m - prev) < .5 + hyst) return prev; }
    return best;
}
// n steps along the scale from note m
inline double sstep(double m, int key, const std::vector<int>& sc, int n) {
    if (!n) return m;
    double k = m; int c = 0, g = 0; const int dir = n > 0 ? 1 : -1;
    while (c < std::abs(n) && g < 48) { k += dir; g++; if (inSc(sc, pcOf((int)std::floor(k), key))) c++; }
    return k;
}

// the Hann table and the cubic read of the web's vxCore
struct Tabs {
    static constexpr int HN = 2048;
    double HT[HN + 2];
    Tabs() { for (int i = 0; i <= HN + 1; i++) HT[i] = .5 + .5 * std::cos(kPi * std::min(i, HN) / HN); }
    double han(double u) const { if (u < 0) u = -u; if (u >= 1) return 0; const double x = u * HN; const int k = (int)x; const double f = x - k; return HT[k] + (HT[k + 1] - HT[k]) * f; }
};
inline const Tabs& tabs() { static const Tabs t; return t; }
inline double rd(const float* x, int64_t M, double p) {
    const int64_t k = (int64_t)std::floor(p); const double f = p - (double)k;
    const double a = x[(k - 1) & M], b = x[k & M], c = x[(k + 1) & M], d = x[(k + 2) & M];
    return ((((.5 * (d - a) + 1.5 * (b - c)) * f + (a - 2.5 * b + 2 * c - .5 * d)) * f + .5 * (c - a)) * f) + b;
}

// the 4th order low-pass and decimation of the pitch copy
struct Dec {
    int q = 1; double sd = 0, a[5], b[5], s[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    void init(double sr) { q = std::max(1, (int)std::lround(sr / 12000)); sd = sr / q; const double fc = std::min(4000.0, .4 * sr / q); dsp::Biquad::lowpass(fc, .5412, sr).coefs(a); dsp::Biquad::lowpass(fc, 1.3066, sr).coefs(b); }
    double step(double x) {
        const double y = a[0] * x + a[1] * s[0] + a[2] * s[1] - a[3] * s[2] - a[4] * s[3]; s[1] = s[0]; s[0] = x; s[3] = s[2]; s[2] = y;
        const double z = b[0] * y + b[1] * s[4] + b[2] * s[5] - b[3] * s[6] - b[4] * s[7]; s[5] = s[4]; s[4] = y; s[7] = s[6]; s[6] = z;
        for (double& v : s) if (v < 1e-30 && v > -1e-30) v = 0;
        return z;
    }
    // group delay of the two biquads near 200 Hz (samples at the full rate)
    double delay(double sr) const {
        const double w = kTau * 200 / sr, dw = 1e-3;
        auto ph = [](const double* c, double w2) {
            const double re = c[0] + c[1] * std::cos(w2) + c[2] * std::cos(2 * w2), im = -c[1] * std::sin(w2) - c[2] * std::sin(2 * w2);
            const double re2 = 1 + c[3] * std::cos(w2) + c[4] * std::cos(2 * w2), im2 = -c[3] * std::sin(w2) - c[4] * std::sin(2 * w2);
            return std::atan2(im, re) - std::atan2(im2, re2);
        };
        double g = 0; for (const double* c : {a, b}) g += -(ph(c, w + dw) - ph(c, w - dw)) / (2 * dw);
        return g;
    }
};

struct Marks { std::vector<double> pos; std::vector<float> T; int64_t head = 0, M = 4095; };

// one PSOLA voice (the web's Vox)
struct Grains {
    static constexpr int NP = 24;
    double due = -1e18, nx = -1, ws = 1; int64_t k = 0; int n = 0;
    double gc[NP], ga[NP], gh[NP], gF[NP];
    void reset() { due = -1e18; nx = -1; n = 0; ws = 1; }
    void drop() {
        int b = 0; for (int j = 1; j < n; j++) if (gc[j] + gh[j] < gc[b] + gh[b]) b = j;
        n--; gc[b] = gc[n]; ga[b] = ga[n]; gh[b] = gh[n]; gF[b] = gF[n];
    }
    template <class Par> void feed(double t, const Marks& MK, Par par) {
        if (nx < 0 || nx < t - 4096) nx = t;
        due = -1e18; int guard = 0;
        while (guard++ < 16) {
            const double c = nx; int64_t kk2 = k; const int64_t M = MK.M, lo = std::max<int64_t>(0, MK.head - MK.M);
            if (kk2 < lo) kk2 = lo; if (kk2 > MK.head - 1) kk2 = MK.head - 1; if (kk2 < 0) return;
            while (kk2 + 1 < MK.head && MK.pos[(kk2 + 1) & M] <= c) kk2++;
            int64_t kk = kk2; if (kk2 + 1 < MK.head && std::fabs(MK.pos[(kk2 + 1) & M] - c) < std::fabs(MK.pos[kk2 & M] - c)) kk = kk2 + 1;
            const double T = MK.T[kk & M]; double r, F; par(kk, r, F);
            double h = std::max(T / F, T / r); if (h * F > 2 * T) h = 2 * T / F;
            if (t < c - h) { due = c - h; break; }
            k = kk2;
            if (n >= NP) drop();
            const int j = n++; gc[j] = c; ga[j] = MK.pos[kk & M]; gh[j] = h; gF[j] = F; nx = c + T / r;
        }
    }
    double tick(double t, const float* X, int64_t XM, double& o) {
        const Tabs& tb = tabs(); double w2 = 0; o = 0; int j = 0;
        while (j < n) {
            const double u = t - gc[j], h = gh[j];
            if (u >= h) { n--; gc[j] = gc[n]; ga[j] = ga[n]; gh[j] = gh[n]; gF[j] = gF[n]; continue; }
            if (u > -h) { const double w = tb.han(u / h), p = ga[j] + u * gF[j]; w2 += w; o += w * rd(X, XM, p); }
            j++;
        }
        return w2;
    }
    // open: between two grains that stand apart (a high voice on a low note) it is silent, as between two pulses of a low voice
    void norm(double w2, double& o, double al, bool open) { ws += al * (w2 - ws); const double lv = std::sqrt(std::max(ws, .25)); o *= w2 <= 1e-3 ? 0 : open && ws < 1 ? 1 / (lv * std::max(w2, 1.0)) : lv / (open ? std::max(w2, 1.0) : w2); }
};

// one voice of the low-delay mode: how far behind it reads (samples) and the reading it is leaving
struct Tap {
    double d = -1, d2 = 0; int f = 0, fn = 0;
    void reset() { d = -1; f = fn = 0; }
    // r: speed, T: one period, lo: nearest it may read, xf: the longest crossfade
    double tick(double now, double r, double T, double lo, double xf, const float* X, int64_t XM) {
        if (d < 0) { d = lo + .5 * T; f = fn = 0; }
        double y = rd(X, XM, now - std::max(2.0, d));
        if (f < fn) { const double w = (double)f / fn; y = rd(X, XM, now - std::max(2.0, d2)) * (1 - w) + y * w; d2 += 1 - r; f++; }
        d += 1 - r;
        if (f >= fn) {
            double to = -1;
            if (d < lo) to = d + T; else if (d > lo + 1.25 * T) to = d - T;
            if (to >= 0) {
                d2 = d; d = to; f = 0; fn = std::max(16, (int)std::min(T, xf));
                if (r > 1) fn = std::min(fn, std::max(16, (int)((d2 - 2) / (r - 1))));   // the old reading must not catch up with now
            }
        }
        return y;
    }
};

// The shape of a voice (its formants) for the low-delay way, apart from its pitch: linear prediction on the newest
// 20 ms takes the shape off (the residual: only the vocal folds and breath), the residual is shifted, and the shape goes
// back on, moved up or down by F. Lattice filters on reflection numbers inside -1..1, so gliding between two sets stays
// stable. It adds no delay.
struct Lpc {
    static constexpr int MP = 64, NG = 256, NC = 12;
    int p = 50; double rate = 48000; std::vector<double> win, cs, frame;
    double k[MP] = {0}, kt[MP] = {0}, b[MP + 1] = {0};           // the voice's own shape: now, target, analysis state
    double r0 = 0, err = 0, pw[NG];                             // its level, what is left, its spectrum
    struct Set { double F = 1, g = 1, k[MP]; bool ok = false; } set_[NC]; int ns = 0;   // moved shapes of this block
    void init(double sr) {
        rate = sr; p = std::min(MP, (int)std::lround(sr / 1000) + 2);
        const int n = (int)std::lround(.02 * sr); win.resize(n); frame.resize(n);
        const int up = n * 7 / 8;   // most of the weight on the newest samples: a slow rise, a short fall
        for (int i = 0; i < n; i++) win[i] = i < up ? .54 - .46 * std::cos(kPi * i / up) : std::cos(.5 * kPi * (i - up + .5) / (n - up));
        cs.resize((size_t)NG * (MP + 1));
        for (int j = 0; j < NG; j++) for (int t = 0; t <= MP; t++) cs[(size_t)j * (MP + 1) + t] = std::cos(kPi * (j + .5) / NG * t);
    }
    void reset() { std::fill(k, k + MP, 0.0); std::fill(kt, kt + MP, 0.0); std::fill(b, b + MP + 1, 0.0); r0 = err = 0; ns = 0; }
    // reflection numbers from an autocorrelation; returns what the prediction leaves
    double levinson(const double* r, double* out) const {
        double a[MP + 1] = {1}, e = r[0];
        for (int i = 1; i <= p; i++) {
            double acc = r[i]; for (int j = 1; j < i; j++) acc += a[j] * r[i - j];
            double q = e > 0 ? -acc / e : 0; q = std::max(-.999, std::min(.999, q));
            for (int j = 1; j <= i / 2; j++) { const double x = a[j], y = a[i - j]; a[j] = x + q * y; a[i - j] = y + q * x; }
            a[i] = q; out[i - 1] = q; e *= 1 - q * q;
        }
        return e;
    }
    void analyse(const float* X, int64_t XM, int64_t n) {
        const int N = (int)win.size();
        for (int i = 0; i < N; i++) frame[i] = X[(n - N + i) & XM] * win[i];
        double r[MP + 1];
        for (int t = 0; t <= p; t++) { double s = 0; for (int i = t; i < N; i++) s += frame[i] * frame[i - t]; r[t] = s * std::exp(-.5 * std::pow(2 * kPi * 60 * t / rate, 2)); }   // no peak sharper than about 60 Hz
        r[0] *= 1.001; r0 = r[0]; ns = 0;
        if (r0 < 1e-9) { std::fill(kt, kt + MP, 0.0); r0 = err = 0; return; }
        err = levinson(r, kt);
        double a[MP + 1] = {1};
        for (int i = 1; i <= p; i++) { const double q = kt[i - 1]; for (int j = 1; j <= i / 2; j++) { const double x = a[j], y = a[i - j]; a[j] = x + q * y; a[i - j] = y + q * x; } a[i] = q; }
        for (int j = 0; j < NG; j++) {
            double re = 0, im2 = 0; const double w = kPi * (j + .5) / NG;
            const double cw = std::cos(w), sw = std::sin(w); double c = 1, sn = 0;
            for (int t = 0; t <= p; t++) { re += a[t] * c; im2 += a[t] * sn; const double c2 = c * cw - sn * sw; sn = c * sw + sn * cw; c = c2; }
            pw[j] = err / std::max(1e-12, re * re + im2 * im2);
        }
    }
    // the shape moved by F (above 1: a smaller head), with the gain that keeps the level
    const Set& moved(double F) {
        F = std::max(.5, std::min(2.0, F));
        for (int i = 0; i < ns; i++) if (std::fabs(set_[i].F - F) < .004 * F) return set_[i];
        Set& S = set_[ns < NC ? ns++ : NC - 1]; S.F = F; S.g = 1;
        if (r0 <= 0 || err <= 0) { std::fill(S.k, S.k + MP, 0.0); return S; }
        double m[NG], r[MP + 1] = {0};
        for (int j = 0; j < NG; j++) { const double x = std::max(0.0, std::min(NG - 1.0, (j + .5) / F - .5)); const int i = (int)x; const double f = x - i; m[j] = pw[i] + (pw[std::min(NG - 1, i + 1)] - pw[i]) * f; }
        for (int j = 0; j < NG; j++) { const double* c = &cs[(size_t)j * (MP + 1)]; for (int t = 0; t <= p; t++) r[t] += m[j] * c[t]; }
        r[0] *= 1.001;
        const double e2 = levinson(r, S.k);
        // the residual carries the voice's own err; through the new shape it comes out r[0]/e2 times that: bring it to r0
        S.g = e2 > 0 ? std::sqrt(std::max(0.0, std::min(16.0, r0 * e2 / (r[0] * err)))) : 1;
        return S;
    }
    double residual(double x, double glide) {
        double f = x, bp = x;
        for (int i = 0; i < p; i++) { k[i] += (kt[i] - k[i]) * glide; const double bd = b[i]; b[i] = bp; bp = bd + k[i] * f; f += k[i] * bd; }
        return f;
    }
};
// one lane's shape going back on
struct Shape {
    double k[Lpc::MP] = {0}, b[Lpc::MP + 1] = {0}, g = 1;
    void reset() { std::fill(k, k + Lpc::MP, 0.0); std::fill(b, b + Lpc::MP + 1, 0.0); g = 1; }
    double step(double e, const Lpc::Set& S, int p, double glide) {
        g += (S.g - g) * glide; double f = e * g;
        for (int i = p - 1; i >= 0; i--) { k[i] += (S.k[i] - k[i]) * glide; f -= k[i] * b[i]; b[i + 1] = b[i] + k[i] * f; }
        b[0] = f; if (!(std::fabs(f) < 64)) { reset(); return 0; }
        return f;
    }
};

struct Voice : Processor {
    struct Lane { int64_t dv = 0; double det = 0, pan = 0, fm = 0, g = 1, gv = 0, lf = .11, lp = 0, la = 0, cs = 1, sn = 0, l = 1, r = 0; int hs = 0, ho = 0; bool on = false; int tight = 0; };   // gv, l, r: the level and the place now, on their way to g, cs, sn
    const double sr;
    int64_t SZ, XM, YM, n = 0, quiet;
    std::vector<float> X, DL, DR, Y, SS;   // SS: how much of each input sample is an s, t or breath (0..1)
    double hf = 0, all = 0, sib = 0, prevX = 0;
    int64_t yn = 0;
    Dec dec; double gd = 0; int hop = 256;
    Marks MK; std::vector<uint8_t> mv; std::vector<float> mm, ms, mt;
    double last = -1, Tc, f0 = 0, ap = 1, lv = -120, sh = 0, ptg = 0, mhz = 0, vsec = 0, ssec = 0, cp = 0, cf = 0;
    int vo = 0, cls = -1, hn = 0; double hist[48];
    int maxL = 0, minL = 2, W = 0; std::vector<double> dd, rr;
    int64_t D = 0;
    std::vector<Lane> NL; Tap tap[12]; bool fast = false;
    // the low-delay way with the shape held apart (characters, formant, harmonies, larger shifts)
    bool env = false; Lpc lpc; Shape shape[12]; const Lpc::Set* want[12] = {nullptr}; double wantF[12] = {0};
    double peakIn = 0, held = 1;   // the guard: what comes out of the shape is never far above what went in
    std::vector<float> E, EL; double ea[5], eb[5], es[8] = {0};
    Grains vox[12]; Lane L[12]; double gC = 0;   // 0 to 7 the voices, 8 and 9 the doubler; a lane that is not on fades out with its last settings
    // the knobs
    std::string rg = "n", ch = "none"; double corr = 0, spd = 0, tune = 0; int key = 0; std::vector<int> sc, hsc; bool keep = true, idw = true;
    bool one = false; double note = 48;   // One note: every voiced sound is sung on this note, whatever the key says
    // Sing it once: the notes of a learned take (song beat, length, note). The correction goes to the learned note that is meant,
    // in the octave nearest to the singer, in place of the nearest note of the scale: by the song's beat while it plays (early or
    // late, the singer stays on their own note), and by the voice alone while it stands (part_follow.h)
    struct Learned { double b, l; int m; };
    std::vector<Learned> part; uint64_t partSum = 0; PartFollow follow; const RenderContext* ctx = nullptr; double blockBeat = 0, beatsPerFrame = 0; int64_t blockStart = 0;
    // Learns your notes: while somebody sings into the track, the order of their notes is learned (note_sense.h), and a note sung
    // between two others goes to the likely one. What plays from the song is never learned from: it takes what the song kept
    // ("mem"), so an export sounds as playback does.
    std::shared_ptr<NoteSense> live; NoteSense kept; NoteBelief belief; NoteJudge judge; double nearTg = 0; bool trusts = false; int heardAs = 0; bool sense = false, keptAny = false; std::string keptText;
    int noteIs = -1, noteWas = -1; double noteMs = 0, noteOff = 0, gapMs = 0;   // the note being sung, the one before it, how long and how clean it is
    // Notes you play: the choir sings the keys that are held on another track (Notes from), one voice each, with the singer's own
    // vibrato as far as Correct leaves it. An octave further away than a voice can go comes an octave nearer. The consonants
    // stay with the singer: one mouth. And the scale "Notes you play" tunes the singer to those keys; none held, nothing is pulled
    static constexpr int HANDS = 7;   // lanes 1 to 7
    bool hands = false, tuned = false, plainLead = false; double lead = 1, harmony = 1, kSpr = 0, kDet = 0, kFsp = 0, kWd = .8, gR = 0, av = 0;
    int kn[12], ko[12]; std::vector<float> md;   // each lane's key and its octave; how far each mark swings round the note that is sung
    HeldKeys keysIn, keysNow; std::vector<int> ksc;   // as they arrive, and as the voices hear them (with the sound, D late)
    struct KeyEv { int64_t at; HeldKeys h; } kev[64]; int kevN = 0;
    double amt = 1;   // New voice: how much of the character (its throat; the octave from half way)
    Smoother mixS, pitS, fmS, wvS;
    bool first = true;
    explicit Voice(RenderContext& c) : sr(c.sampleRate) {
        ctx = &c; part.reserve(4096); follow.reserve(4096); keptText.reserve(NoteSense::N + 1);
        int64_t sz = 1; while (sz < sr * .36) sz <<= 1; SZ = sz; XM = sz - 1; quiet = sz;
        X.assign(sz, 0); SS.assign(sz, 0); DL.assign(sz, 0); DR.assign(sz, 0);
        dec.init(sr); int64_t ysz = 1; while (ysz < sz / dec.q + 8) ysz <<= 1; Y.assign(ysz, 0); YM = ysz - 1;
        gd = dec.delay(sr) / dec.q;
        int hp = 1; while (hp < sr * .0053) hp <<= 1; hop = hp;
        MK.pos.assign(4096, 0); MK.T.assign(4096, 0); mv.assign(4096, 0); mm.assign(4096, 0); ms.assign(4096, 0); mt.assign(4096, 0);
        E.assign(sz, 0); EL.assign(sz, 0); lpc.init(sr);
        dsp::Biquad::lowpass(.22 * sr, .5412, sr).coefs(ea); dsp::Biquad::lowpass(.22 * sr, 1.3066, sr).coefs(eb);
        std::fill(kn, kn + 12, -1); std::fill(ko, ko + 12, 0); md.assign(4096, 0); ksc.reserve(12);
        Tc = sr / 150; std::fill(hist, hist + 48, 0.0);
        for (Smoother* s : {&mixS, &pitS, &fmS}) s->setTime(8, sr);
        wvS.setTime(10, sr); gC = tauCoef(.01, sr); gR = tauCoef(.07, sr);
        (void)tabs();
        const size_t most = (size_t)std::ceil(dec.sd / 65) + 4; dd.reserve(most); rr.reserve(most); sc.reserve(12); hsc.reserve(12); NL.reserve(12);
    }
    static int64_t latOf(double sr, const std::string& r) { const double fmin = r == "l" ? 65 : r == "h" ? 140 : 85; return (int64_t)std::lround(2 * sr / fmin); }
    static int64_t fastLatOf(double sr) { return (int64_t)std::lround(.004 * sr); }
    // may the low-delay way sing these settings?
    static bool fastOf(const Params& p) {
        if (!Params::truthy(p.at("live")) || Params::truthy(p.at("one"))) return false;
        return std::fabs(p.orNum("pitch", 0)) <= 12 && std::fabs(p.orNum("fm", 0)) <= 12;
    }
    // and does it need the voice's shape held apart from its pitch? (else the plain, cheaper way)
    static bool envOf(const Params& p) {
        if (p.orStr("harm", "uni") == "played" || p.orStr("ch", "none") != "none" || p.orNum("fm", 0) != 0 || std::fabs(p.orNum("pitch", 0)) > 2) return true;
        return std::lround(p.orNum("nv", 1)) > 1 && p.orStr("harm", "uni") != "uni";
    }
    bool wantsKeys() const override { return true; }
    int lookAhead() const override { return (int)(fastOf(p) ? fastLatOf(sr) : latOf(sr, p.orStr("rg", "n"))); }
    void set(const JValue& np) override { Processor::set(np); configure(); }
    // the knobs; also at the first block (the graph gives a device its first settings with init(), which only stores them)
    void configure() {
        rg = p.orStr("rg", "n"); if (rg != "l" && rg != "h") rg = "n";
        const double fmin = rg == "l" ? 65 : rg == "h" ? 140 : 85, sd = dec.sd;
        maxL = (int)std::ceil(sd / fmin); minL = std::max(2, (int)std::floor(sd / 1100)); W = maxL;
        dd.assign(maxL + 3, 0); rr.assign(maxL + 3, 0);
        const bool was = fast, wasEnv = env; fast = fastOf(p); env = fast && envOf(p);
        const int64_t d2 = fast ? fastLatOf(sr) : latOf(sr, rg); if (D != d2) { D = d2; for (Grains& g : vox) g.reset(); }
        if (was != fast || wasEnv != env) { for (Tap& t : tap) t.reset(); for (Shape& h : shape) h.reset(); lpc.reset(); peakIn = 0; held = 1; std::fill(es, es + 8, 0.0); std::fill(E.begin(), E.end(), 0.f); std::fill(EL.begin(), EL.end(), 0.f); if (!first) wvS.snap(0); }   // fade over from the dry voice
        corr = clampd(p.orNum("corr", 0), 0, 100) / 100; spd = std::max(0.0, p.orNum("spd", 0)); tune = p.orNum("tune", 0);
        key = (int)p.orNum("key", 0);
        static const struct { const char* n; int s[12]; int k; } SC[] = {
            {"chrom", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, 12}, {"major", {0, 2, 4, 5, 7, 9, 11}, 7}, {"minor", {0, 2, 3, 5, 7, 8, 10}, 7},
            {"pentmaj", {0, 2, 4, 7, 9}, 5}, {"pentmin", {0, 3, 5, 7, 10}, 5}, {"harm", {0, 2, 3, 5, 7, 8, 11}, 7},
            {"dorian", {0, 2, 3, 5, 7, 9, 10}, 7}, {"blues", {0, 3, 5, 6, 7, 10}, 6}};
        const std::string sn = p.orStr("scaleN", "chrom"); int si = 0; for (int i = 0; i < 8; i++) if (sn == SC[i].n) si = i;
        sc.assign(SC[si].s, SC[si].s + SC[si].k);
        { const int h = SC[si].k < 12 ? si : 1; hsc.assign(SC[h].s, SC[h].s + SC[h].k); }
        const JValue& kp = p.at("keep"); keep = !(kp.t == JValue::Bool && !kp.b) && !(kp.t == JValue::String && kp.s == "false");
        ch = p.orStr("ch", "none");
        hands = p.orStr("harm", "uni") == "played"; tuned = sn == "played";
        amt = clampd(p.nnNum("amt", 100), 0, 100) / 100;
        readPart(p.at("part"));
        sense = Params::truthy(p.at("sense"));
        if (const JValue& k = p.at("mem"); k.t == JValue::String ? k.s != keptText : !keptText.empty()) {
            keptText.assign(k.t == JValue::String && NoteSense::fits(k.s.size()) ? k.s.c_str() : ""); kept.take(keptText); keptAny = !kept.empty();
            if (live && live->empty()) live->take(keptText);
        }
        one = Params::truthy(p.at("one")); note = clampd(p.orNum("note", 48), 24, 84);
        const double pitch = clampd(p.orNum("pitch", 0), -48, 48), fm = clampd(p.orNum("fm", 0), -24, 24);
        const double mix = clampd(p.nnNum("mix", 100), 0, 100) / 100;
        // the voices: lead, choir, doubler
        NL.clear();
        const int nv = hands ? 1 : std::max(1, std::min(8, (int)std::lround(p.orNum("nv", 1))));
        const double det = p.orNum("det", 0), spr = p.orNum("spr", 0) / 1000 * sr, wd = p.nnNum("wd", 80) / 100, fsp = p.orNum("fsp", 0);
        static const struct { const char* n; int h[3][2]; int k; } HV[] = {
            {"uni", {{0, 0}}, 1}, {"oct", {{0, 0}, {0, 12}, {0, -12}}, 3}, {"low", {{0, 0}, {0, -12}}, 2}, {"third", {{0, 0}, {2, 0}}, 2},
            {"fifth", {{0, 0}, {4, 0}}, 2}, {"triad", {{0, 0}, {2, 0}, {4, 0}}, 3}, {"six", {{0, 0}, {-2, 0}}, 2}};
        const std::string hn2 = p.orStr("harm", "uni"); int hi = 0; for (int i = 0; i < 7; i++) if (hn2 == HV[i].n) hi = i;
        for (int k = 0; k < nv; k++) {
            const double u = nv > 1 ? (double)k / (nv - 1) * 2 - 1 : 0; Lane Q;
            const auto& hh = HV[hi].h[k % HV[hi].k];
            Q.dv = k ? (int64_t)std::lround(spr * (std::fmod(k * .618034, 1.0) * .85 + .15)) : 0; Q.det = det * u;
            Q.pan = std::max(-1.0, std::min(1.0, u * wd)); Q.fm = k ? fsp * (std::fmod(k * .381966, 1.0) * 2 - 1) : 0;
            Q.hs = hh[0]; Q.ho = hh[1]; Q.g = 1 / std::sqrt((double)nv); Q.lf = .11 + .07 * k; Q.lp = k * 1.7; Q.la = nv > 1 ? det * .25 + 2 : 0;
            NL.push_back(Q);
        }
        if (hands) {
            const double b = clampd(p.nnNum("plev", 50), 0, 100) / 100;   // half way both are full; below, the voices go; above, the singer
            lead = b <= .5 ? 1 : std::cos((b - .5) * kPi); harmony = b >= .5 ? 1 : std::sin(b * kPi); if (b >= 1) lead = 0;
            kSpr = spr; kDet = det; kFsp = fsp; kWd = wd; NL[0].g = lead;
        }
        const double db = clampd(p.orNum("dbl", 0), 0, 100) / 100;
        if (db > 0) {
            Lane a; a.dv = (int64_t)std::lround(.011 * sr); a.det = -7; a.pan = -.8 * std::max(.3, wd); a.g = db * .8; a.lf = .17; a.lp = .5; a.la = 3; a.tight = (int)std::lround(.0015 * sr); NL.push_back(a);
            Lane b; b.dv = (int64_t)std::lround(.019 * sr); b.det = 8; b.pan = .8 * std::max(.3, wd); b.g = db * .8; b.lf = .23; b.lp = 2.1; b.la = 3; b.tight = (int)std::lround(.0025 * sr); NL.push_back(b);
            const double nz = 1 / std::sqrt(1 + 2 * std::pow(db * .8, 2)); for (Lane& q : NL) q.g *= nz;
        }
        for (Lane& q : NL) { const double pa = (q.pan + 1) * kPi / 4; q.cs = std::cos(pa) * std::sqrt(2.0); q.sn = std::sin(pa) * std::sqrt(2.0); }
        idw = !one && !(corr > 0) && !pitch && !fm && !(ch != "none") && nv == 1 && !(db > 0) && !hands;
        plainLead = hands && !one && !(corr > 0) && !pitch && !fm && ch == "none";   // the singer alone, untouched
        // each lane's level glides (10 ms): a voice added or taken away fades, the others move to their new share
        // and so does its place
        for (Lane& q : L) { q.g = 0; q.on = false; }
        for (int k = 0; k < (int)NL.size(); k++) {
            Lane& q = L[k < nv ? k : 8 + k - nv]; const double gv = q.gv, l = q.l, r = q.r;
            q = NL[(size_t)k]; q.on = true; q.gv = first ? q.g : gv; q.l = gv > 0 ? l : q.cs; q.r = gv > 0 ? r : q.sn;
        }
        if (hands) voices(); else std::fill(kn, kn + 12, -1);
        if (first) { mixS.snap(mix); pitS.snap(pitch); fmS.snap(fm); wvS.snap(idw ? 0 : 1); first = false; }
        else { mixS.set(mix); pitS.set(pitch); fmS.set(fm); wvS.set(idw ? 0 : 1); }
        chr();
    }
    // the keys that are held, each on a lane of its own: a key keeps its lane, a new one takes the quietest
    void voices() {
        bool used[HANDS + 1] = {false}; int count = 0;
        for (int k = 1; k <= HANDS; k++) { if (kn[k] >= 0 && keysNow.has(kn[k])) { used[k] = true; count++; } else { L[k].on = false; L[k].g = 0; } }
        for (int q = 0; q < 128; q++) if (keysNow.has(q)) {
            bool sung = false; for (int k = 1; k <= HANDS; k++) sung = sung || (used[k] && kn[k] == q);
            if (sung) continue;
            int at = 0; for (int k = 1; k <= HANDS; k++) if (!used[k] && (!at || L[k].gv < L[at].gv)) at = k;
            if (!at) break;   // more keys than voices
            used[at] = true; kn[at] = q; ko[at] = 0; octave(at, mm[(MK.head - 1) & MK.M]); count++;
        }
        static const double PAN[HANDS + 1] = {0, -.45, .45, -.9, .9, -.2, .2, .7};
        for (int k = 1; k <= HANDS; k++) if (used[k]) {
            Lane& q = L[k]; const double gv = q.gv, l = q.l, r = q.r; const double u = k & 1 ? 1 : -1; q = Lane();
            q.dv = (int64_t)std::lround(kSpr * (std::fmod(k * .618034, 1.0) * .85 + .15)); q.det = kDet * u * (k + 1) / (HANDS + 1); q.la = 3 + kDet * .25; q.lf = .11 + .07 * k; q.lp = k * 1.7;
            q.fm = kFsp * (std::fmod(k * .381966, 1.0) * 2 - 1); q.pan = std::max(-1.0, std::min(1.0, PAN[k] * kWd)); q.g = harmony * .75 / std::sqrt((double)count); q.on = true;
            const double pa = (q.pan + 1) * kPi / 4; q.cs = std::cos(pa) * std::sqrt(2.0); q.sn = std::sin(pa) * std::sqrt(2.0);
            q.gv = gv; q.l = gv > 0 ? l : q.cs; q.r = gv > 0 ? r : q.sn;
        }
    }
    // a key an octave further off than the voice can be moved is sung an octave nearer; it stays there until it has to move again
    void octave(int k, double m) { if (!(m > 0)) return; while (kn[k] + 12 * ko[k] - m > 12.6) ko[k]--; while (kn[k] + 12 * ko[k] - m < -12.6) ko[k]++; }
    void heard(const HeldKeys& h) {   // at the start of a call
        if (h == keysIn) return;
        keysIn = h; ksc.clear(); for (int q = 0; q < 128; q++) if (h.has(q) && !inSc(ksc, q % 12)) ksc.push_back(q % 12);
        if (kevN == 64) { kev[63] = {kev[63].at, h}; return; }
        kev[kevN++] = {n + (fast ? 0 : D), h};
    }
    bool isKey(int v) const { return hands && v >= 1 && v <= HANDS && kn[v] >= 0; }
    void sing() { keysNow = kev[0].h; for (int i = 1; i < kevN; i++) kev[i - 1] = kev[i]; kevN--; if (hands) voices(); }
    // "beat,length,note;..." from the app; kept in the reserved room, nothing is allocated
    void readPart(const JValue& v) {
        uint64_t sum = 1469598103934665603ull; if (v.t == JValue::String) for (const char c : v.s) sum = (sum ^ (uint8_t)c) * 1099511628211ull;
        if (sum == partSum) return;   // another dial moved: it goes on knowing where the singer is
        partSum = sum; part.clear(); follow.clear();
        if (v.t != JValue::String) return;
        const char* q = v.s.c_str();
        while (*q && part.size() < part.capacity()) {
            char* e; const double b = std::strtod(q, &e); if (e == q || *e != ',') return; q = e + 1;
            const double l = std::strtod(q, &e); if (e == q || *e != ',') return; q = e + 1;
            const long m = std::strtol(q, &e, 10); if (e == q) return; q = e;
            follow.add(b, l, (int)m, part.empty() || b > part.back().b + part.back().l + .5); part.push_back({b, l, (int)m});   // a phrase begins after half a beat of silence
            if (*q == ';') q++;
        }
    }
    void named(const std::string& place) override {
        live = noteSense(place, true);
        if (const JValue& k = p.at("mem"); k.t == JValue::String && live->empty()) live->take(k.s);
    }
    // the note to sing at pitch m: with what was learned where that helps this singer, else the nearest. `mine`: the singer's own,
    // it goes on learning. It changes between the two only where both say the same note, so that never makes a step
    double likely(double m, double ms, NoteSense& S, bool mine) {
        double share[12]; S.shares(noteWas, share); const auto ok = [&](int i) { return inSc(sc, pcOf(i, key)); };
        const bool starts = nearTg <= 0; nearTg = snap(m, key, sc, nearTg, .15);
        const int k = belief.at(m, ms, share, ok); heardAs = k < 0 ? (int)nearTg : k;
        if (mine) judge.at(S, m, ms, (int)nearTg, heardAs, noteIs >= 0 && noteMs >= 90 ? noteIs : noteWas, [&](double x) { return snap(x, key, sc, 0, 0); }, ok);
        if (starts || heardAs == (int)nearTg) trusts = S.helps.load(std::memory_order_relaxed);
        return trusts ? heardAs : nearTg;
    }
    void rests(double ms) {
        if (live) judge.end(*live, [&](double x) { return snap(x, key, sc, 0, 0); }, [&](int i) { return inSc(sc, pcOf(i, key)); });
        noteEnds(); belief.rest(ms); nearTg = 0; gapMs += ms; if (gapMs > 1500) noteWas = -1;   // a long breath: a new phrase
    }
    // the note that was sung ends: long enough to be one, it is the one before the next; clean, it is learned
    void noteEnds() {
        if (noteIs >= 0 && noteMs >= 90) { if (noteWas >= 0 && noteOff / noteMs < .3 && live && RenderContext::sung()) live->heard(noteWas, noteIs); noteWas = noteIs; }
        noteIs = -1; noteMs = noteOff = 0;
    }
    // pitch every hop; the voice class from the middle pitch of the last voiced seconds
    void yin(int64_t e, double& lag, double& apo) {
        const int64_t s0 = e - W - maxL; double run = 0; dd[0] = 1;
        for (int t = 1; t <= maxL + 1; t++) {
            double sum = 0; for (int j = 0; j < W; j++) { const double a = Y[(s0 + j) & YM] - Y[(s0 + j + t) & YM]; sum += a * a; }
            rr[t] = sum; run += sum; dd[t] = run > 0 ? sum * t / run : 1;
        }
        int best = -1;
        for (int t = minL; t <= maxL; t++) if (dd[t] < .15) { while (t + 1 <= maxL && dd[t + 1] < dd[t]) t++; best = t; break; }
        if (best < 0) { double mv2 = 1e9; for (int t = minL; t <= maxL; t++) if (dd[t] < mv2) { mv2 = dd[t]; best = t; } }
        if (best <= 1 || best > maxL) { lag = 0; apo = 1; return; }
        const double dm = dd[best], a = rr[best - 1], b = rr[best], c = rr[best + 1], den = a - 2 * b + c;
        double s = den > 0 ? .5 * (a - c) / den : 0; s = std::max(-1.0, std::min(1.0, s));
        lag = best + s; apo = dm;
    }
    void est() {
        double lag, apo; yin(yn - (int64_t)std::lround(gd), lag, apo);
        double s = 0; const int nn = (int)std::lround(sr * .02);
        for (int i = 0; i < nn; i++) { const double v = X[(n - 1 - i) & XM]; s += v * v; }
        lv = 10 * std::log10(s / nn + 1e-12);
        double f = lag > 0 ? dec.sd / lag : 0;
        const bool v2 = f > 0 && apo < (vo ? .3 : .22) && lv > (vo ? -58 : -52);
        if (v2 && f0 > 0 && vo) { const double r = f / f0; if (r > 1.85 && r < 2.15) f /= 2; else if (r > .465 && r < .54) f *= 2; }
        vo = v2 ? 1 : 0; f0 = v2 ? f : 0; ap = apo; if (v2) Tc = sr / f;
        const double dt = hop / sr;
        if (v2) {
            vsec += dt; ssec = 0; const int b = std::max(0, std::min(47, (int)std::lround(midiOf(f) - 36))); hist[b] += 1; hn++;
            if (hn > 1200) { for (double& h : hist) h *= .5; hn = 600; }
        } else { ssec += dt; if (ssec > 4) { cls = -1; vsec = 0; std::fill(hist, hist + 48, 0.0); hn = 0; } }
        if (cls < 0 && vsec > 1.5) {
            double c = 0; const double h = hn / 2.0; int md = 0;
            for (int j = 0; j < 48; j++) { c += hist[j]; if (c >= h) { md = j + 36; break; } }
            const double hz = hzOf(md); cls = hz < 165 ? 0 : hz > 255 ? 2 : 1; mhz = hz;
        }
        chr();
    }
    // a new mark: period, voiced, pitch, correction (shared by all voices)
    void mark(double pos) {
        const int64_t M = MK.M, h = MK.head, i = h & M; const double T = vo ? Tc : sr * .005;
        MK.pos[i] = pos; MK.T[i] = (float)T; mv[i] = (uint8_t)vo;
        double s2 = 0, tg = 0;
        if (vo) {
            const double m = midiOf(sr / T); mm[i] = (float)m;
            av = vo && mv[(h - 1) & M] ? std::max(m - .6, std::min(m + .6, av + (m - av) * (1 - std::exp(-T / sr / .18)))) : m;
            md[i] = (float)(m - av); if (hands) for (int k = 1; k <= HANDS; k++) if (kn[k] >= 0) octave(k, m);
            if (one) { tg = note; sh = tg + tune / 100 - m; s2 = sh; }
            else if (ch == "robot") { const double mr = key + 12 * std::round(((mhz ? midiOf(mhz) : m) - key) / 12); tg = mr; sh = mr - m; s2 = sh; }
            else {
                NoteSense* minds = !sense ? nullptr : live && RenderContext::sung() ? live.get() : keptAny ? &kept : nullptr;
                const bool free = tuned && ksc.empty();   // tuned to the keys, and none is held
                const int lm = tuned || part.empty() ? -1 : !RenderContext::rolling() ? follow.at(m, T / sr * 1000, 1000 / (beatsPerFrame * sr)) : follow.atBeat(blockBeat + (pos - (double)blockStart) * beatsPerFrame, 1000 / (beatsPerFrame * sr), m, T / sr * 1000);
                tg = lm >= 0 ? lm + 12 * std::round((m - lm) / 12) : free ? m : tuned ? snap(m, 0, ksc, ptg, .15) : minds ? likely(m, T / sr * 1000, *minds, minds == live.get()) : snap(m, key, sc, ptg, .15); ptg = free ? 0 : tg;
                if (sense) { const double ms2 = T / sr * 1000; const int is = lm < 0 && minds && !tuned ? heardAs : (int)std::lround(tg); if (is != noteIs) { noteEnds(); noteIs = is; } noteMs += ms2; noteOff += ms2 * std::fabs(m - is); gapMs = 0; } const double want = free ? 0 : (tg + tune / 100 - m) * corr;
                if (!mv[(h - 1) & M] || (spd <= .5 && !free)) sh = want; else sh += (want - sh) * (1 - std::exp(-T / sr * 1000 / (free ? std::max(20.0, spd) : spd)));
                s2 = sh;
            }
        } else { mm[i] = 0; ptg = 0; if (!part.empty()) follow.rest(T / sr * 1000); if (sense) rests(T / sr * 1000); }
        ms[i] = (float)s2; mt[i] = (float)tg; MK.head = h + 1; last = pos;
    }
    // character: pitch and formant in semitones
    void chr() {
        const int src = rg == "l" ? 0 : rg == "h" ? 1 : cls;
        const int to = ch == "man" ? 0 : ch == "woman" ? 1 : ch == "child" ? 2 : -1;
        static const double HZ[3] = {120, 210, 270}, CLF[3] = {0, 2.7, 5.5};
        double p2 = 0, f2 = 0;
        if (to >= 0 && src >= 0) { const double hz = mhz ? mhz : HZ[src], ideal = 12 * std::log2(HZ[to] / hz); p2 = std::fabs(ideal) < 6 ? 0 : 12 * std::round(ideal / 12); f2 = CLF[to] - CLF[src]; }
        else if (ch == "deep") f2 = -3; else if (ch == "bright") f2 = 2.5; else if (ch == "giant") { p2 = -12; f2 = -5; } else if (ch == "small") { p2 = 12; f2 = 6; }
        cp = amt >= .5 ? p2 : 0; cf = f2 * amt;
    }
    // Consonants have their energy high up, vowels low down: told apart within a millisecond, with no wait for the pitch
    double hiss(double x) {
        const double d = x - prevX, a = 1 / (.002 * sr); prevX = x;
        hf += (d * d - hf) * a; all += (x * x - all) * a;
        const double want = all > 1e-7 && hf > .35 * all ? 1 : 0;
        sib += (want - sib) * (want > sib ? 1 / (.0005 * sr) : 1 / (.004 * sr));
        return sib < 1e-6 ? 0 : sib;
    }
    // A double keeps its own timing on vowels, but says s and t with the lead: its late copy is silent on them and the
    // consonant comes in a couple of milliseconds after the lead's (a little quieter than the copy it replaces: they can add up in step)
    double tighten(double o, const Lane& Q, int64_t lead) const {
        const int64_t own = lead - Q.dv, t = lead - Q.tight;
        const double late = std::max(SS[own & XM], SS[(own + (int64_t)(.001 * sr)) & XM]), now = SS[t & XM];
        return o * (1 - late) + .9 * X[t & XM] * now;
    }
    void par(const Lane& Q, int64_t k, double& r, double& F) const {
        const int64_t j = k & MK.M; const double fmv = fmS.v;
        if (!mv[j]) { r = 1; F = std::exp2((fmv + cf + Q.fm) / 12); return; }
        const int v = (int)(&Q - L);
        if (isKey(v)) {   // a key's own voice: from the pitch that was sung to the key
            const double dc = Q.det + Q.la * std::sin(kTau * Q.lf * MK.pos[j] / sr + Q.lp), x = kn[v] + 12 * ko[v] - mm[j];
            r = std::exp2(std::max(-13.0, std::min(13.0, x + tune / 100 + md[j] * (1 - corr) + dc / 100)) / 12);
            F = std::exp2((fmv + cf + Q.fm + .08 * std::round(x)) / 12) * (keep ? 1 : r);   // a higher voice has a slightly smaller throat: somebody else sings, not a copy
            return;
        }
        double hs = 0;
        if (Q.hs || Q.ho) { const double b0 = mt[j] ? (double)mt[j] : std::round(mm[j]); hs = sstep(b0, key, hsc, Q.hs) - b0 + Q.ho; }
        const double dc = Q.det + Q.la * std::sin(kTau * Q.lf * MK.pos[j] / sr + Q.lp);
        r = std::exp2((ms[j] + pitS.v + cp + hs + dc / 100) / 12);
        F = std::exp2((fmv + cf + Q.fm) / 12) * (keep ? 1 : r);
    }
    void process(const float* Li, const float* Ri, float* oL, float* oR, int nfr) override {
        if (first) configure();
        if (hands || tuned) heard(keysHeld); else if (keysIn.any() || keysNow.any()) { keysIn = keysNow = {}; ksc.clear(); kevN = 0; }
        if (!part.empty()) { beatsPerFrame = ctx->bpm / 60 / sr; blockStart = n; blockBeat = ctx->beat0 + ctx->currentFrame * beatsPerFrame; }
        for (int i = 0; i < nfr; i++) {
            const double l = Li[i], r = Ri ? Ri[i] : Li[i], x = (l + r) * .5; const int64_t w = n & XM;
            const double mix = mixS.tick(); pitS.tick(); fmS.tick(); const double wv = wvS.tick();
            X[w] = (float)x; SS[w] = (float)hiss(x); DL[w] = (float)l; DR[w] = (float)r; if (x != 0) quiet = 0; else quiet++;
            const double y = dec.step(x); if (n % dec.q == 0) { Y[yn & YM] = (float)y; yn++; }
            n++;
            while (kevN && kev[0].at < n) sing();
            if (n % hop == 0 && quiet < SZ) est();
            if (env) {
                if (n % hop == 0) { if (quiet < SZ) lpc.analyse(X.data(), XM, n); else lpc.reset(); std::fill(wantF, wantF + 12, 0.0); }
                const double e = lpc.residual(x, .02);
                // a second copy without the top, for reading faster than it was sung (else it folds back as hiss)
                const double y1 = ea[0] * e + ea[1] * es[0] + ea[2] * es[1] - ea[3] * es[2] - ea[4] * es[3]; es[1] = es[0]; es[0] = e; es[3] = es[2]; es[2] = y1;
                const double z = eb[0] * y1 + eb[1] * es[4] + eb[2] * es[5] - eb[3] * es[6] - eb[4] * es[7]; es[5] = es[4]; es[4] = y1; es[7] = es[6]; es[6] = z;
                for (double& q : es) if (q < 1e-30 && q > -1e-30) q = 0;
                E[w] = (float)e; EL[w] = (float)z;
            }
            if (last < 0 || last < n - sr * .3) mark(n - Tc * 2);
            double nT = vo ? Tc : sr * .005;
            while (last + 2 * nT <= n) { mark(last + nT); nT = vo ? Tc : sr * .005; }
            const int64_t dw = (n - 1 - D) & XM; const double dl = DL[dw], dr = DR[dw];
            if (quiet >= SZ) { oL[i] = 0; oR[i] = 0; continue; }
            if (wv <= 0) { oL[i] = (float)dl; oR[i] = (float)dr; continue; }
            double sL = 0, sR = 0, o;
            // low delay: the correction of the newest mark, and one period of the voice
            const int64_t nm = (MK.head - 1) & MK.M; const bool voiced = fast && MK.head > 0 && mv[nm];
            const double T = vo ? Tc : sr * .005;
            for (int v = 0; v < 12; v++) {
                Lane& Q = L[v]; Grains& gx = vox[v];
                const bool key = isKey(v), out = key && !Q.on;   // a key that is let go rings off a little
                Q.gv = Q.g + (Q.gv - Q.g) * (out ? gR : gC); if (std::fabs(Q.gv - Q.g) < (out ? 1e-5 : 1e-9)) Q.gv = Q.g;
                if (!Q.on && Q.gv == 0) { if (key) kn[v] = -1; gx.reset(); tap[v].reset(); shape[v].reset(); wantF[v] = 0; continue; }
                Q.l = Q.cs + (Q.l - Q.cs) * gC; if (std::fabs(Q.l - Q.cs) < 1e-9) Q.l = Q.cs;
                Q.r = Q.sn + (Q.r - Q.sn) * gC; if (std::fabs(Q.r - Q.sn) < 1e-9) Q.r = Q.sn;
                if (!v && plainLead) { const double s = X[(n - 1 - D) & XM] * Q.gv; sL += s * Q.l; sR += s * Q.r; continue; }
                if (fast && env) {
                    double rr2 = 1, F = 1;
                    if (voiced) par(Q, nm, rr2, F);
                    else F = std::exp2((fmS.v + cf + Q.fm) / 12);
                    rr2 = std::max(.45, std::min(2.2, rr2));
                    o = tap[v].tick((double)(n - 1 - Q.dv), rr2, T, .002 * sr, .006 * sr, rr2 > 1.3 ? EL.data() : E.data(), XM);
                    if (!want[v] || std::fabs(F - wantF[v]) > .004 * F || wantF[v] == 0) { want[v] = &lpc.moved(F); wantF[v] = F; }
                    o = shape[v].step(o, *want[v], lpc.p, .02);
                    if (Q.tight) o = tighten(o, Q, n - 1 - fastLatOf(sr));
                    if (key) o *= 1 - .85 * SS[(n - 1 - Q.dv) & XM];
                    const double s = o * Q.gv; sL += s * Q.l; sR += s * Q.r; continue;
                }
                if (fast) {
                    double rr2 = 1;
                    if (voiced) rr2 = std::exp2((ms[nm] + pitS.v + (Q.det + Q.la * std::sin(kTau * Q.lf * (double)n / sr + Q.lp)) / 100) / 12);
                    o = tap[v].tick((double)(n - 1 - Q.dv), rr2, T, .002 * sr, .006 * sr, X.data(), XM);
                    if (Q.tight) o = tighten(o, Q, n - 1 - fastLatOf(sr));
                    const double s = o * Q.gv; sL += s * Q.l; sR += s * Q.r; continue;
                }
                const double t = (double)(n - 1 - D - Q.dv);
                if (t >= gx.due) gx.feed(t, MK, [&](int64_t k, double& rr2, double& F) { par(Q, k, rr2, F); });
                const double ws = gx.tick(t, X.data(), XM, o); gx.norm(ws, o, .002, one);
                if (Q.tight) o = tighten(o, Q, n - 1 - D);
                if (key) o *= 1 - .85 * SS[(n - 1 - D - Q.dv) & XM];
                const double s = o * Q.gv; sL += s * Q.l; sR += s * Q.r;
            }
            if (fast && env) {
                peakIn = std::max(std::fabs(x), peakIn * (1 - 1 / (.05 * sr)));
                const double top = std::max(std::fabs(sL), std::fabs(sR)), lim = 2.5 * peakIn;
                held += (1 - held) / (.05 * sr); if (top * held > lim) held = top > 0 ? lim / top : 1;
                sL *= held; sR *= held;
            }
            const double m = mix * wv;
            oL[i] = (float)(dl * (1 - m) + sL * m); oR[i] = (float)(dr * (1 - m) + sR * m);
        }
    }
    void flushTiny() override {}
    std::vector<std::pair<std::string, double>> meters() const override {
        const int64_t j = (MK.head - 1) & MK.M;
        return {{"f", f0}, {"m", mt[j]}, {"s", ms[j] + (vo ? pitS.v : 0) + cp}, {"lv", lv}, {"cls", (double)cls}, {"cp", cp}, {"cf", cf}, {"D", (double)D}};
    }
};

}  // namespace vox
}  // namespace al
