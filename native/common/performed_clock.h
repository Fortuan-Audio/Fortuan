// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace al {

// Beat and instantaneous tempo at a block boundary. ns uses steady_clock, in nanoseconds.
// For Shapeshift it is the requested output block time, before device latency.
// A queued transport quantum is stamped when rendered, before it enters the playback queue.
struct PerformedClock {
    double beat = 0, bpm = 120;
    int64_t ns = 0;
    bool rolling = false;

    static int64_t nowNs() {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    PerformedClock atFrame(int offset, double rate) const {
        PerformedClock c = *this;
        const double seconds = offset / rate;
        c.beat += seconds * bpm / 60;
        c.ns += static_cast<int64_t>(seconds * 1e9);
        return c;
    }
};

// The tempo effects go by while a player leads. The song leans towards the player at every hit: an echo that took each lean for a new
// tempo would wobble in pitch. So it is the tempo of about the last second, and a new one only once that is 1.5 % away.
class SteadyTempo {
public:
    void off() { now_ = 0; }
    double at(double bpm, int64_t ns) {
        if (!(now_ > 0)) now_ = calm_ = bpm;
        else if (ns > ns_) calm_ += (bpm - calm_) * std::min(.1, static_cast<double>(ns - ns_) * 1e-9);
        ns_ = ns;
        if (std::fabs(calm_ / now_ - 1) > .015) now_ = calm_;
        return now_;
    }

private:
    double now_ = 0, calm_ = 0;
    int64_t ns_ = 0;
};

}  // namespace al
