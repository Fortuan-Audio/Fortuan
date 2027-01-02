// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the devices that stand on a Play cable: which keys pass, and how hard a key has to be struck. A note is asked
// once, as it starts. Its end, its bend and its pedal go where it started, so nothing hangs when a range moves meanwhile.
// In the song: playCables[].keys = [lowest, highest], playCables[].touch = [softest, hardest] (1..127). None = everything passes.
// Key Magnet's own range is the same pair in kmag.keys, read by the engine (engine/mix/harmony.h).
#pragma once
#include <algorithm>
#include <cmath>

#include "value.h"

namespace fn::song {

struct CableGate {
  int low = 0, high = 127, soft = 1, hard = 127;
  bool anyKey() const { return low <= 0 && high >= 127; }
  bool anyTouch() const { return soft <= 1 && hard >= 127; }
  bool open() const { return anyKey() && anyTouch(); }
  bool pass(int pitch, float velocity) const {
    const int v = std::clamp((int)std::lround(velocity * 127), 1, 127);
    return pitch >= low && pitch <= high && v >= soft && v <= hard;
  }
  static CableGate read(const fm::Value& cable) {
    CableGate g;
    const auto pair = [&](const char* name, int& from, int& to) {
      const fm::Value v = cable.get(name);
      if (!v.isArr() || v.size() != 2 || !v.at(0).isNum() || !v.at(1).isNum()) return;
      from = std::clamp((int)v.at(0).num(), from, to);
      to = std::clamp((int)v.at(1).num(), from, to);
    };
    pair("keys", g.low, g.high);
    pair("touch", g.soft, g.hard);
    return g;
  }
};

}  // namespace fn::song
