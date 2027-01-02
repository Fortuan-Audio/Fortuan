// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Punch number (Roast Room).
#pragma once
#include <algorithm>
#include <cmath>
#include <string>

namespace fn::ui {

// Punch: how far the highest true peak of the last 3 s stands over the short-term loudness (what is often called PSR).
// A song that is pushed hard into its limiter loses it. One rule for every place that shows it.
class Punch {
 public:
  static constexpr float kFlat = 7, kTight = 9;  // dB: under kFlat the hits are gone, under kTight they are going
  void push(double now, float truePeak, float lufsS) {  // truePeak: linear
    if (lufsS <= -50 || truePeak <= 1e-5f) { if (lufsS <= -69) clear(); return; }  // silence keeps nothing
    fS = lufsS;
    const int slot = (int)(now * 10) % kSlots;  // ten a second, thirty slots = 3 s
    if (fAt[slot] != (int)(now * 10)) { fAt[slot] = (int)(now * 10); fPk[slot] = 0; }
    fPk[slot] = std::max(fPk[slot], truePeak);
    fNow = (int)(now * 10);
  }
  float value() const {  // dB, below -90 = nothing measured
    float pk = 0;
    for (int i = 0; i < kSlots; ++i) if (fNow - fAt[i] < kSlots) pk = std::max(pk, fPk[i]);
    return pk > 1e-5f ? 20 * std::log10(pk) - fS : -99;
  }
  std::string text() const { const float v = value(); return v < -90 ? std::string("–") : std::to_string((int)std::lround(v)); }
  void clear() { for (int i = 0; i < kSlots; ++i) fPk[i] = 0; }

 private:
  static constexpr int kSlots = 30;
  float fPk[kSlots] = {}, fS = -70;
  int fAt[kSlots] = {}, fNow = 0;
};

}  // namespace fn::ui
