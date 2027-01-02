// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "pianoroll/pick_notes.h"

#include <algorithm>
#include <cmath>
#include <queue>
#include <set>

namespace fn::pr {

namespace {
constexpr double kTogether = 1 / 16.0;  // beats: notes this close start together (a played chord)
}

std::vector<int> pickNotes(const std::vector<Note>& ns, const std::vector<int>& from, PickBy by, double v, const std::function<bool(double)>& onBeat) {
  std::vector<int> out, ix = from;
  std::stable_sort(ix.begin(), ix.end(), [&](int a, int b) { return ns[(size_t)a].s < ns[(size_t)b].s; });
  switch (by) {
    case PickBy::Top:
    case PickBy::Low: {
      const int up = by == PickBy::Top ? 1 : -1;
      std::multiset<int> together;
      // Older notes only matter while they sustain past the start window. Expired
      // notes can stay in the heap until their pitch would affect the answer.
      std::priority_queue<std::pair<int, double>> sustaining;
      size_t first = 0, last = 0;
      for (int i : ix) {
        const Note& n = ns[(size_t)i];
        while (last < ix.size() && ns[(size_t)ix[last]].s <= n.s + kTogether)
          together.insert(up * ns[(size_t)ix[last++]].p);
        while (first < last && n.s - ns[(size_t)ix[first]].s > kTogether) {
          const Note& old = ns[(size_t)ix[first++]];
          together.erase(together.find(up * old.p));
          if (old.s + old.l > n.s + kTogether) sustaining.emplace(up * old.p, old.s + old.l);
        }
        while (!sustaining.empty() && sustaining.top().second <= n.s + kTogether) sustaining.pop();
        const int pitch = up * n.p;
        if (*together.rbegin() <= pitch && (sustaining.empty() || sustaining.top().first <= pitch)) out.push_back(i);
      }
      break;
    }
    case PickBy::Second: {
      int k = -1;
      double at = -1e9;
      for (int i : ix) {
        if (ns[(size_t)i].s - at > kTogether) { ++k; at = ns[(size_t)i].s; }
        if (k % 2) out.push_back(i);
      }
      break;
    }
    case PickBy::Louder: {
      if (v < 0) {
        v = 0;
        for (int i : ix) v += ns[(size_t)i].v / (double)ix.size();
      }
      for (int i : ix) if (ns[(size_t)i].v > v + 0.002) out.push_back(i);
      break;
    }
    case PickBy::OffBeats:
      for (int i : ix) if (onBeat && !onBeat(ns[(size_t)i].s)) out.push_back(i);
      break;
    case PickBy::SamePitch: {
      bool on[128] = {};
      for (int i : ix) on[std::clamp(ns[(size_t)i].p, 0, 127)] = true;
      for (size_t i = 0; i < ns.size(); ++i) if (on[std::clamp(ns[i].p, 0, 127)]) out.push_back((int)i);
      break;
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace fn::pr
