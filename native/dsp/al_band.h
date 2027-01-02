// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The part of the sound one output gets: from `lo` Hz, up to `hi` Hz (0 = no end), 24 dB for each octave beyond (two Butterworth
// filters in a row, Linkwitz-Riley: two parts that meet at one frequency add up flat). It is what keeps low notes out of a tweeter, so
// everything passes it, test sounds too, and where it cannot be made the output is silent.
#pragma once
#include "al_biquad.h"
#include <algorithm>
#include <cmath>

namespace al::dsp {

struct Band {
    double lo = 0, hi = 0;
    bool operator==(const Band& b) const { return lo == b.lo && hi == b.hi; }
    bool any() const { return lo > 0 || hi > 0; }
    Band both(const Band& b) const {   // two speakers on one output: the narrower of each
        return {std::max(lo, b.lo), hi > 0 && b.hi > 0 ? std::min(hi, b.hi) : std::max(hi, b.hi)};
    }
};

class BandPass {
public:
    void run(float* o, int n, const Band& want, double rate) {
        if (!(want == now_) || rate != rate_) {
            if (want.lo > now_.lo || rate != rate_) gain_ = 0;   // something that must not get lows: at once
            if (gain_ <= 0) set(want, rate);
        }
        const bool leaving = !(want == now_);
        if (!now_.any() && !leaving && gain_ >= 1) return;       // not one sample is touched
        const float step = (float)(1 / (.01 * rate));
        for (int i = 0; i < n; ++i) {
            double v = o[i];
            if (!std::isfinite(v)) { v = 0; clear(); }
            if (now_.lo > 0) v = high_[1].run(high_[0].run(v));
            if (now_.hi > 0 && hiWorks_) v = low_[1].run(low_[0].run(v));
            gain_ = std::clamp(gain_ + (leaving ? -step : step), 0.f, 1.f);
            o[i] = works_ ? (float)(v * gain_) : 0.f;
        }
        for (int k = 0; k < 2; ++k) high_[k].flushState(), low_[k].flushState();
    }

private:
    void set(const Band& b, double rate) {
        now_ = b; rate_ = rate;
        works_ = rate > 0 && b.lo < rate * .45;
        hiWorks_ = b.hi < rate * .45;                            // above what the card can play: nothing to take away
        const double q = 0.70710678;
        for (int k = 0; k < 2; ++k) {
            high_[k] = b.lo > 0 && works_ ? Biquad::highpass(b.lo, q, rate) : Biquad();
            low_[k] = b.hi > 0 && hiWorks_ ? Biquad::lowpass(b.hi, q, rate) : Biquad();
        }
    }
    void clear() { for (int k = 0; k < 2; ++k) high_[k].z1 = high_[k].z2 = low_[k].z1 = low_[k].z2 = 0; }
    Band now_; double rate_ = 0; float gain_ = 1; bool works_ = true, hiWorks_ = true;
    Biquad high_[2], low_[2];
};

}  // namespace al::dsp
