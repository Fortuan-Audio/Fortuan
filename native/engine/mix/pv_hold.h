// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Stand still: one moment of the song that goes on sounding (dsp/al_hold.h makes it, a loop without a seam). Another one may come
// while it sounds: they cross in 40 ms. Mixed in beside the previews (pv_preview.h), past every meter.
// No lock and no memory work on the device thread: a new loop comes through one slot, one that is over goes back through another.
#pragma once
#include <algorithm>
#include <atomic>
#include <vector>

namespace al { namespace pv {

struct Hold {
    struct Loop { std::vector<float> L, R; double rate = 48000; };
    static constexpr double CROSS = 0.04, FADE = 0.03;
    std::atomic<Loop*> in{nullptr}, out{nullptr};
    std::atomic<bool> on{false}, live{false};
    // the device thread only
    Loop *cur = nullptr, *old = nullptr;
    double pos = 0;    // seconds round the loop: both loops run on one place
    float g = 0, x = 1;

    ~Hold() { delete in.load(); delete out.load(); delete cur; delete old; }

    // ---- the app's side, one call at a time
    void sound(std::vector<float> L, std::vector<float> R, double rate) {
        delete out.exchange(nullptr);
        if (L.size() < 2 || R.size() != L.size() || !(rate > 0)) { stop(); return; }
        delete in.exchange(new Loop{std::move(L), std::move(R), rate});   // one that was never picked up
        on.store(true, std::memory_order_release);
    }
    void stop() { on.store(false, std::memory_order_release); delete in.exchange(nullptr); delete out.exchange(nullptr); }

    // ---- the device thread
    bool active() const { return on.load(std::memory_order_acquire) || live.load(std::memory_order_relaxed); }
    void mix(float* l, float* r, int frames, double deviceRate) {
        if (!(deviceRate > 0)) return;
        if (!old && !out.load(std::memory_order_acquire))
            if (Loop* s = in.exchange(nullptr, std::memory_order_acq_rel)) {
                if (g > 0) { old = cur; x = 0; }
                else { if (cur) out.store(cur, std::memory_order_release); x = 1; }
                cur = s;
            }
        const bool run = on.load(std::memory_order_acquire) && cur;
        const double step = 1 / deviceRate;
        const float fade = (float)(step / FADE), cross = (float)(step / CROSS);
        auto at = [&](const Loop& s, const std::vector<float>& v) {
            const double q = pos * s.rate; const size_t n = (size_t)q, N = v.size(); const float t = (float)(q - (double)n);
            const float a = v[n % N], b = v[(n + 1) % N];
            return a + (b - a) * t;
        };
        for (int i = 0; i < frames; i++) {
            g = std::max(0.f, std::min(1.f, g + (run ? fade : -fade)));
            if (g <= 0 || !cur) break;
            x = std::min(1.f, x + cross);
            float a = at(*cur, cur->L) * x, b = at(*cur, cur->R) * x;
            if (old && x < 1) { a += at(*old, old->L) * (1 - x); b += at(*old, old->R) * (1 - x); }
            l[i] += a * g; r[i] += b * g;
            pos += step;
            if (pos * cur->rate >= (double)cur->L.size() && (!old || x >= 1)) pos -= (double)cur->L.size() / cur->rate;
        }
        if (old && (x >= 1 || g <= 0) && !out.load(std::memory_order_acquire)) { out.store(old, std::memory_order_release); old = nullptr; }
        live.store(g > 0, std::memory_order_relaxed);
    }
};

}}  // namespace al::pv
