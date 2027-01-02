// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// task NGP2 (C++ gaps, 21 Dec 2026): one-shot sounds the app plays outside the song: a sample from the Sample browser, the
// spectral editor's selection (Hear), a device's test sound. Up to 8 at once, each at its own rate (another
// rate than the device's is read with a windowed sinc), mixed into what the device plays AFTER the meters, the listening stage and the click,
// so exports, bounces and every meter are untouched, and they sound whether the song plays or not.
//   {"cmd":"preview","path":"<32-bit float WAV>","gain":0.8}   plays a file (mono or stereo)
//   {"cmd":"preview","stop":true}                               every preview fades out (6 ms)
// The app that links the engine hands samples straight in (thal::previewPlay / previewStop).
// Hand-over without a lock: the command thread puts a sound into a small ring, the device thread takes it, and finished
// sounds go back through a second ring to be freed on the command thread (the device thread never frees memory).
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>
#include "../../dsp/al_sincread.h"

namespace al { namespace pv {

struct Sound {
    std::vector<float> L, R;   // R empty = mono
    std::shared_ptr<const std::vector<float>> sL, sR;   // or the caller's own samples, shared (sR null = mono)
    double at = 0;             // where it starts, seconds into the sound
    const std::vector<float>& l() const { return sL ? *sL : L; }
    const std::vector<float>& r() const { return sL ? (sR && sR->size() == sL->size() ? *sR : *sL) : R.empty() ? L : R; }
    double rate = 48000;       // the sound's own rate
    float gain = 1.f;
    uint64_t id = 0;
    uint64_t stops = 0;        // how many stops there were before it: a later one ends it, also while it still waits
};

struct Preview {
    static const int RN = 16, VN = 8, FADE = 288;   // ring slots, voices at once, fade-out frames at a stop
    std::atomic<Sound*> in[RN];
    std::atomic<Sound*> done[RN];
    std::atomic<uint64_t> inW{0}, inR{0}, doneW{0}, doneR{0};
    std::atomic<uint64_t> stopGen{0}, nextId{1}, started{0}, finished{0}, dropped{0};
    std::atomic<int> active{0};
    std::atomic<bool> hold{false};   // new sounds wait: the output is being opened at another rate (they count as playing)
    // the device thread only
    struct V { Sound* s = nullptr; double pos = 0; int fade = -1; };
    V v[VN];
    const dsp::SincBank& bank = dsp::sincBank();   // built here, not on the device thread

    Preview() { for (int i = 0; i < RN; i++) { in[i].store(nullptr); done[i].store(nullptr); } }
    ~Preview() {
        for (int i = 0; i < RN; i++) { delete in[i].load(); delete done[i].load(); }
        for (V& x : v) delete x.s;
    }

    // command thread (one at a time): frees what the device thread finished
    void collect() {
        for (uint64_t r = doneR.load(std::memory_order_relaxed); r != doneW.load(std::memory_order_acquire); ++r) {
            delete done[r % RN].exchange(nullptr);
            doneR.store(r + 1, std::memory_order_release);
        }
    }
    // command thread: a new sound; returns its id (0 = refused: empty, or 16 waiting already)
    uint64_t play(Sound* s) {
        collect();
        if (!s || s->l().empty() || !(s->rate > 0)) { delete s; return 0; }
        const uint64_t w = inW.load(std::memory_order_relaxed);
        if (w - inR.load(std::memory_order_acquire) >= (uint64_t)RN) { delete s; dropped++; return 0; }
        s->id = nextId++;
        const uint64_t id = s->id;
        s->stops = stopGen.load();
        in[w % RN].store(s, std::memory_order_relaxed);
        inW.store(w + 1, std::memory_order_release);
        return id;
    }
    void stop() { collect(); stopGen++; }
    bool playing() const { return active.load() > 0 || inW.load() != inR.load(); }

    // device thread: give a finished sound back (if the ring is full it is kept and freed at the next free slot)
    void retire(V& x) {
        const uint64_t w = doneW.load(std::memory_order_relaxed);
        if (w - doneR.load(std::memory_order_acquire) >= (uint64_t)RN) return;   // try again next callback
        done[w % RN].store(x.s, std::memory_order_relaxed);
        doneW.store(w + 1, std::memory_order_release);
        x.s = nullptr; x.fade = -1; finished++;
    }
    // device thread, once per callback: adds every playing sound to L R (frames at deviceRate)
    void mix(float* L, float* R, int frames, double deviceRate) {
        if (!(deviceRate > 0)) return;
        for (V& x : v) if (x.s && x.fade == 0) retire(x);   // a retire the full ring refused
        const uint64_t sg = stopGen.load(std::memory_order_relaxed);
        for (V& x : v) if (x.s && x.fade < 0 && x.s->stops < sg) x.fade = FADE;
        if (!hold.load(std::memory_order_acquire)) for (uint64_t r = inR.load(std::memory_order_relaxed); r != inW.load(std::memory_order_acquire); ++r) {
            Sound* s = in[r % RN].exchange(nullptr);
            inR.store(r + 1, std::memory_order_release);
            if (!s) continue;
            V* slot = nullptr;
            for (V& x : v) if (!x.s) { slot = &x; break; }
            if (!slot) {   // all 8 busy: the oldest-started (lowest id) gives way at once
                for (V& x : v) if (!slot || x.s->id < slot->s->id) slot = &x;
                retire(*slot);
                if (slot->s) { dropped++; continue; }   // could not give it back this callback: the new one waits no further
            }
            slot->s = s; slot->pos = std::max(0.0, s->at * s->rate); slot->fade = s->stops < stopGen.load(std::memory_order_relaxed) ? 0 : -1; started++;
        }
        int n = 0;
        for (V& x : v) {
            if (!x.s) continue;
            Sound& s = *x.s;
            const double step = s.rate / deviceRate;
            const size_t len = s.l().size();
            const float* sl = s.l().data();
            const float* sr = s.r().data();
            for (int i = 0; i < frames; i++) {
                const size_t k = (size_t)x.pos;
                if (k + 1 >= len) { x.pos = (double)len; break; }
                float g = s.gain;
                if (x.fade >= 0) { if (x.fade == 0) break; g *= (float)x.fade / FADE; x.fade--; }
                if (step == 1 && x.pos == (double)k) { L[i] += sl[k] * g; R[i] += sr[k] * g; }
                else {   // another rate than the device's: as clean as the same file on a track
                    auto of = [&](const float* p) { return [p, len](long j) -> double { return j >= 0 && j < (long)len ? p[j] : 0; }; };
                    L[i] += (float)dsp::sincRead(bank, of(sl), x.pos, step) * g;
                    R[i] += (float)dsp::sincRead(bank, of(sr), x.pos, step) * g;
                }
                x.pos += step;
            }
            if (x.pos + 1 >= (double)len || x.fade == 0) { x.fade = 0; retire(x); }
            if (x.s) n++;
        }
        active.store(n, std::memory_order_relaxed);
    }
};

}}  // namespace al::pv
