// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Blind spots (docs/native-ui/blind-spots.md): what the speakers and the room hide from the seat they were measured at. Made of
// what Room correction keeps (core/room_fix.h). The EQ's graph shades it, and Room correction names the song's bass notes that
// fall into it. Checked against recorded rooms: tools/blind-spots/check.py. Pure but for the one place where the EQ looks.
#pragma once
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "../dsp/al_roomfit.h"
#include "../dsp/al_roomsolve.h"

namespace fn::blind {

constexpr double kQuiet = -6;     // dB under the middle of the song's range: a tone there is hardly heard beside the others
constexpr double kNote = -5;      // the same for a note with its overtones

struct Zone { double lo, hi, db; };   // Hz, and how quiet its deepest place is
struct Map {
  std::vector<Zone> quiet;        // zones() of it: the EQ draws them many times a second
  std::vector<double> db;         // one a room point (al::room::pointHz), 0 = the middle of the range
  bool ok() const { return db.size() == (size_t)al::room::kPoints; }
  double at(double hz) const {
    size_t k = 0;
    while (k + 1 < db.size() && al::room::pointHz((int)k + 1) < hz) ++k;
    if (k + 1 >= db.size()) return db.empty() ? 0 : db.back();
    const double a = std::log(al::room::pointHz((int)k)), b = std::log(al::room::pointHz((int)k + 1)), t = std::clamp((std::log(hz) - a) / (b - a), 0.0, 1.0);
    return db[k] + (db[k + 1] - db[k]) * t;
  }
};

// where a tone is hardly heard: at least a sixth of an octave wide, in what an EQ is turned for
inline std::vector<Zone> zones(const Map& m, double from = 25, double to = 12000) {
  std::vector<Zone> v;
  if (!m.ok()) return v;
  const int w = 2;   // a room has thousands of hair-thin holes: what counts is a sixth of an octave
  Zone z{0, 0, 0};
  auto end = [&] { if (z.hi > z.lo * std::pow(2, 1 / 6.0) - 1e-6) v.push_back(z); z = {0, 0, 0}; };
  for (int k = w; k + w < al::room::kPoints; ++k) {
    const double hz = al::room::pointHz(k);
    if (hz < from || hz > to) continue;
    double p = 0;
    for (int j = -w; j <= w; ++j) p += std::pow(10, m.db[(size_t)(k + j)] / 10);
    const double d = 10 * std::log10(p / (2 * w + 1));
    if (d < kQuiet) { if (!z.lo) z = {hz, hz, d}; z.hi = hz; z.db = std::min(z.db, d); }
    else if (z.lo) end();
  }
  if (z.lo) end();
  return v;
}

// a spot as it was measured, both speakers together; side: the bells that correct them now, empty = none
inline Map map(const al::room::Spot& s, const std::vector<std::vector<al::room::Bell>>& bells = {}) {
  Map m;
  if (!s.ok() || s.side.empty()) return m;
  for (auto& x : s.side) if (x.db.size() != (size_t)al::room::kPoints) return m;
  std::vector<double> mid;
  for (int k = 0; k < al::room::kPoints; ++k) {
    const double hz = al::room::pointHz(k);
    double p = 0;
    for (size_t c = 0; c < s.side.size(); ++c) p += std::pow(10, (s.side[c].db[(size_t)k] + (c < bells.size() ? al::room::detail::bellsDb(bells[c], hz) : 0)) / 10);
    m.db.push_back(10 * std::log10(p + 1e-20));
    if (hz >= 200 && hz <= 2000) mid.push_back(m.db.back());
  }
  std::nth_element(mid.begin(), mid.begin() + (long)mid.size() / 2, mid.end());
  const double z = mid[mid.size() / 2];
  for (double& v : m.db) v -= z;
  m.quiet = zones(m);
  return m;
}

// how loud a bass note arrives, its first overtones with it, against an even room
inline double noteDb(const Map& m, double hz) {
  double p = 0, w = 0;
  for (int k = 1; k <= 4; ++k) { const double a = 1.0 / (k * k * k); p += a * std::pow(10, m.at(hz * k) / 10); w += a; }
  return 10 * std::log10(p / w + 1e-20);
}
inline double pitchHz(int p) { return 440 * std::pow(2, (p - 69) / 12.0); }

// what the seat hears now; null = not measured, or another output plays. Room correction sets it, the EQ's graph reads it
inline std::shared_ptr<const Map>& here() { static std::shared_ptr<const Map> m; return m; }

}  // namespace fn::blind
