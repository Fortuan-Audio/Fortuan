// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "ai/take_compare.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "ai/measure.h"

namespace fn::ai {
namespace {
constexpr double kHop = 0.005;
std::vector<double> powers(const std::vector<float>& x, double sr) {  // every 5 ms, two blocks long
  const size_t h = std::max<size_t>(1, (size_t)std::lround(sr * kHop)), n = x.size() / h;
  std::vector<double> e(n);
  for (size_t i = 0; i < n; ++i) { double s = 0; for (size_t k = i * h; k < (i + 1) * h; ++k) s += (double)x[k] * x[k]; e[i] = s / h; }
  for (size_t i = n; i-- > 1;) e[i] = (e[i] + e[i - 1]) / 2;
  return e;
}
}  // namespace

TakeLook lookAt(const Audio& a) {
  TakeLook t;
  if (!a.frames() || a.sr < 8000) return t;
  const std::vector<float> x = mono(a);
  const std::vector<double> all = powers(highpass(x, a.sr, 70), a.sr);
  if (all.size() < 100) return t;
  // 300 ms steps: what sounds lies within 25 dB of the loud ones, and above silence
  std::vector<double> step;
  for (size_t i = 0; i + 60 <= all.size(); i += 60) step.push_back(dbPow(std::accumulate(all.begin() + (long)i, all.begin() + (long)i + 60, 0.0) / 60));
  const double loud = percentile(step, .9);
  if (loud < -65) return t;
  std::vector<double> on;
  for (double d : step) if (d > loud - 25) on.push_back(d);
  t.secs = on.size() * 0.3;
  t.level = percentile(on, .5);
  t.noise = dbPow(percentile(all, .03));
  // tone, over what sounds
  const auto band = [&](double lo, double hi) {
    std::vector<float> y = lo > 0 ? highpass(x, a.sr, lo) : x;
    if (hi > 0 && hi < a.sr * 0.45) y = lowpass(y, a.sr, hi);
    const std::vector<double> e = powers(y, a.sr);
    double s = 0;
    size_t n = 0;
    for (size_t i = 0; i < e.size() && i < all.size(); ++i) if (dbPow(all[i]) > loud - 25) { s += e[i]; ++n; }
    return dbPow(n ? s / n : 0);
  };
  const double mid = band(300, 2000);
  t.low = band(70, 250) - mid;
  t.high = band(3000, 7000) - mid;
  // the ends of syllables between 500 Hz and 5 kHz, the noise taken off
  std::vector<double> e = powers(lowpass(highpass(x, a.sr, 500), a.sr, 5000), a.sr);
  const double floor = percentile(e, .03) + 1e-14;
  std::vector<double> L(e.size());
  for (size_t i = 0; i < e.size(); ++i) L[i] = dbPow(std::max(e[i] - floor, floor * 0.3));
  const double top = percentile(L, .9), least = dbPow(floor) + 3;
  std::vector<double> fall;
  for (size_t i = 0; i + 8 < L.size(); ++i) if (L[i] > top - 15 && L[i + 8] > least) fall.push_back(L[i + 8] - L[i]);
  t.fall = fall.size() > 100 ? percentile(fall, .03) : 0;
  return t;
}

std::vector<TakeDiff> differs(const TakeLook& old, const TakeLook& now) {
  std::vector<TakeDiff> v;
  if (!old.ok() || !now.ok()) return v;
  const auto db = [](double d) { return "by " + std::to_string((int)std::lround(std::fabs(d))) + " dB"; };
  const double lev = now.level - old.level, fall = old.fall && now.fall ? now.fall - old.fall : 0, nse = now.noise - old.noise;
  if (std::fabs(fall) > kTakeFall) v.push_back(fall > 0 ? TakeDiff{"Further from microphone", "more of the room in it"} : TakeDiff{"Closer to microphone", "less of the room in it"});
  if (std::fabs(lev) > kTakeLevel) v.push_back({lev > 0 ? "Louder" : "Quieter", db(lev)});
  if (nse - std::max(0.0, lev) > kTakeNoise && now.noise > -75) v.push_back({"More noise", db(nse)});
  if (const double d = now.low - old.low; std::fabs(d) > kTakeLow) v.push_back({d > 0 ? "More bass" : "Less bass", db(d)});
  if (const double d = now.high - old.high; std::fabs(d) > kTakeHigh) v.push_back({d > 0 ? "Brighter" : "Duller", db(d)});
  return v;
}

}  // namespace fn::ai
