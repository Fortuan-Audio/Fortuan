// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The way from the device's threads to the microphone that listens along (thalamus/parts/showwatch.inc says what the lines mean).
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "../../dsp/al_showwatch.h"

namespace al {
namespace np {

struct ShowWatch {
    static constexpr uint64_t SIZE = 1 << 18;                      // over a second at any rate
    std::vector<float> l, r, m; std::atomic<uint64_t> ow{0}, iw{0}; std::atomic<bool> on{false}; std::atomic<int> ch{0}; std::atomic<float> peak{0};
    std::atomic<bool> take{false}, same{false}, quit{false}; std::mutex cm; show::Check check;   // cm: check
    std::thread th;
    // the device's threads
    void out(const float* a, const float* b, int n) {
        if (!on.load(std::memory_order_acquire)) return;
        const uint64_t w = ow.load(std::memory_order_relaxed);
        for (int i = 0; i < n; i++) { const size_t k = (size_t)((w + (uint64_t)i) & (SIZE - 1)); l[k] = a[i]; r[k] = b[i]; }
        ow.store(w + (uint64_t)n, std::memory_order_release);
    }
    void in(const float* const* x, int chans, int n) {
        if (!on.load(std::memory_order_acquire) || chans <= 0) return;
        const float* v = x[std::clamp(ch.load(std::memory_order_relaxed), 0, chans - 1)]; const uint64_t w = iw.load(std::memory_order_relaxed); float p = peak.load(std::memory_order_relaxed);
        for (int i = 0; i < n; i++) { const float q = std::isfinite(v[i]) ? v[i] : 0.f; m[(size_t)((w + (uint64_t)i) & (SIZE - 1))] = q; p = std::max(p, std::fabs(q)); }
        peak.store(p, std::memory_order_relaxed); iw.store(w + (uint64_t)n, std::memory_order_release);
    }
    void end() { quit = true; if (th.joinable()) th.join(); quit = false; }
};

}  // namespace np
}  // namespace al
