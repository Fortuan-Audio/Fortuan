// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: see double.h.
//
// How: the places that count (words, S, T, syllables, notes) are found in the lead and each gets its own small distance. Between them
// time runs a little faster or slower. Sung parts are put together again period by period (pitch-synchronous overlap-add), so the tone
// stays the singer's; the rest in short pieces that fit onto each other. Each piece is read a touch faster or slower than it was
// recorded, which makes the voice smaller or bigger and lets the noise of an S differ from the lead's.
#include "timing/double.h"

#include <algorithm>
#include <cmath>

#include "../../dsp/al_sincread.h"

namespace fn::timing {
namespace {

struct Rand {
  uint32_t x;
  double one() { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x / 4294967296.0; }
  double bell() { double s = 0; for (int i = 0; i < 6; ++i) s += one(); return (s - 3) * 1.4142; }  // about -3 to 3, spread 1
};

// something that wanders: a new aim every `every` seconds, spread 1
struct Wander {
  std::vector<float> v;
  double every;
  Wander(Rand& r, double secs, double every) : every(every) { v.resize((size_t)(secs / every) + 4); for (float& q : v) q = (float)std::clamp(r.bell(), -2.0, 2.0); }
  double at(double t) const {
    const double p = std::max(0.0, t / every);
    const size_t i = std::min(v.size() - 2, (size_t)p);
    const double f = std::min(1.0, p - (double)i), w = f * f * (3 - 2 * f);
    return v[i] + (v[i + 1] - v[i]) * w;
  }
};

double lineAt(const std::vector<std::pair<double, double>>& L, double x, size_t& i) {  // x only ever rises: i goes along
  while (i + 2 < L.size() && x >= L[i + 1].first) ++i;
  const auto &a = L[i], &b = L[i + 1];
  return a.second + (b.second - a.second) * (x - a.first) / std::max(1e-9, b.first - a.first);
}

}  // namespace

Doubled makeDouble(const clipfx::Buf& lead, const DoubleSet& set) {
  Doubled D;
  D.sound.sr = lead.sr;
  const size_t n = lead.frames();
  const double sr = lead.sr, secs = lead.seconds();
  if (n < 4096 || sr < 8000) { D.sound = lead; return D; }
  const Frames F = framesOf(lead.ch[0].data(), lead.ch.back().data(), n, sr, 0.005, true);
  const std::vector<Spot> spots = spotsIn(F);
  Rand R{set.seed * 2654435761u ^ 0x9e3779b9u};
  if (!R.x) R.x = 1;
  for (int i = 0; i < 8; ++i) R.one();
  const double hop = F.hop, tight = std::clamp(set.tight, 0.0, 1.0), loose = std::clamp(set.loose, 0.0, 3.0);

  // ---- when: every place of the lead (seconds) and where the double has it
  const Wander lag(R, secs, 1.7);
  std::vector<std::pair<double, double>> way{{0, 0}};  // (lead, double)
  auto add = [&](double s, double d) {
    const double was = s - way.back().first;
    if (was < 0.02) return false;
    way.push_back({s, way.back().second + std::clamp(d - way.back().second, was * 0.78, was * 1.28)});
    return true;
  };
  for (const Spot& p : spots) {
    const double s = p.a * hop;
    const bool air = p.kind == Pull::Hiss || p.kind == Pull::Hit;
    const double own = p.kind == Pull::End ? 0.028 : p.kind == Pull::Note ? 0.018 : air ? 0.012 : 0.015;
    const double keep = air ? 1 - 0.8 * tight : 1 - 0.65 * tight;
    const double to = s + std::clamp((0.014 * lag.at(s) + own * R.bell()) * keep, -0.07, 0.07);
    // a T is over at once: the burst itself is not stretched
    if (p.kind == Pull::Hit) {
      if (!add(s - 0.008, to - 0.008)) continue;
      const double off = way.back().second - way.back().first;
      way.push_back({s + 0.025, s + 0.025 + off});
      D.ties.push_back({s, s + off, p.kind});
      continue;
    }
    if (!add(s, to)) continue;
    D.ties.push_back({s, way.back().second, p.kind});
    if (p.kind == Pull::Hiss && p.z > p.a) add(p.z * hop, way.back().second + (p.z - p.a) * hop * (1 + 0.06 * R.bell()));
  }
  const double endAt = way.back().second - way.back().first;
  if (secs - way.back().first > 0.05) way.push_back({secs, secs + endAt});
  else way.push_back({way.back().first + 1, way.back().second + 1});
  std::vector<std::pair<double, double>> back = way;
  for (auto& p : back) std::swap(p.first, p.second);

  // ---- which note: the slow line of the melody and what swings around it (vibrato, scoops), taken apart
  const int N = F.n();
  std::vector<float> slow((size_t)N, 0.f), fast((size_t)N, 0.f);
  const int half = (int)std::lround(0.09 / hop);  // one swing of a vibrato is about 0.18 s
  for (int i = 0; i < N; ++i) {
    if (F.pitch[(size_t)i] <= 0) continue;
    double s = 0;
    int c = 0;
    for (int k = 0; k <= half && (k == 0 || (i - k >= 0 && i + k < N && F.pitch[(size_t)(i - k)] > 0 && F.pitch[(size_t)(i + k)] > 0)); ++k) {
      s += F.pitch[(size_t)(i - k)] + (k ? F.pitch[(size_t)(i + k)] : 0.f);
      c += k ? 2 : 1;
    }
    slow[(size_t)i] = (float)(s / c);
    fast[(size_t)i] = F.pitch[(size_t)i] - slow[(size_t)i];
  }
  // only a held note swings on its own: where the melody moves, its slides and scoops stay the singer's
  std::vector<float> held((size_t)N, 0.f);
  for (int i = 0; i < N; ++i) {
    float lo = 1e9f, hi = -1e9f;
    for (int k = std::max(0, i - half); k <= std::min(N - 1, i + half); k += 2) if (slow[(size_t)k] > 0) { lo = std::min(lo, slow[(size_t)k]); hi = std::max(hi, slow[(size_t)k]); } else hi = 1e9f;
    held[(size_t)i] = std::clamp((0.7f - (hi - lo)) / 0.35f, 0.f, 1.f);
  }
  for (int way2 = 0; way2 < 2; ++way2) {  // no jump where that begins and ends
    float v = 0;
    for (int q = 0; q < N; ++q) { const size_t i = (size_t)(way2 ? N - 1 - q : q); v = std::min(held[i], v + 0.08f); held[i] = v; }
  }
  std::vector<float> beside((size_t)N, 0.f);  // cents each note is beside the lead's
  {
    float now = (float)(9 * R.bell());
    size_t q = 0;
    for (int i = 0; i < N; ++i) {
      while (q < spots.size() && spots[q].a <= i) { if (spots[q].kind != Pull::End && spots[q].kind != Pull::Hit) now = (float)(9 * R.bell()); ++q; }
      beside[(size_t)i] = i ? beside[(size_t)i - 1] + (now - beside[(size_t)i - 1]) * 0.12f : now;
    }
  }
  const Wander drift(R, secs, 0.9), shake(R, secs, 0.16), late(R, secs, 0.6), swing(R, secs, 0.8), body(R, secs, 0.45), strength(R, secs, 0.35);
  auto noteOff = [&](double s) {  // semitones the double is beside the lead at this place of the lead
    const int i = std::clamp((int)std::lround(s / hop), 0, N - 1);
    double o = loose * (beside[(size_t)i] + 5 * drift.at(s) + 5 * shake.at(s)) / 100;
    if (slow[(size_t)i] > 0) {  // its vibrato comes at another moment, and wider or smaller
      const int k = std::clamp((int)std::lround((s - loose * (0.075 + 0.03 * late.at(s))) / hop), 0, N - 1);
      const double v = slow[(size_t)k] > 0 && std::fabs(slow[(size_t)k] - slow[(size_t)i]) < 0.7 ? fast[(size_t)k] * std::clamp(0.85 + 0.15 * loose * swing.at(s), 0.3, 1.3) : 0.0;
      const double mix = std::min(1.0, loose) * held[(size_t)i];
      o += mix * (v - fast[(size_t)i]);
    }
    return std::clamp(o, -1.5, 1.5);
  };

  // ---- the periods of the lead's voice
  std::vector<float> mono(n);
  for (size_t i = 0; i < n; ++i) mono[i] = 0.5f * (lead.ch[0][i] + lead.ch.back()[i]);
  auto x = [&](long i) { return i >= 0 && i < (long)n ? mono[(size_t)i] : 0.f; };
  auto pitchAt = [&](double sample) { const int i = std::clamp((int)std::lround(sample / sr / hop), 0, N - 1); return (double)F.pitch[(size_t)i]; };
  auto periodOf = [&](double p) { return sr / (440 * std::exp2((p - 69) / 12)); };
  struct Mark { double at, T; };
  struct Run { std::vector<Mark> m; double a, z; };
  std::vector<Run> runs;
  for (int i = 0; i < N;) {
    if (F.pitch[(size_t)i] <= 0) { ++i; continue; }
    int e = i;
    while (e < N && F.pitch[(size_t)e] > 0 && (e == i || std::fabs(F.pitch[(size_t)e] - F.pitch[(size_t)e - 1]) < 2.5)) ++e;
    const double a = i * hop * sr, z = std::min((double)n - 1, (e - 1) * hop * sr);
    i = e;
    if (z - a < 0.03 * sr) continue;
    // from the loudest place of the run to both sides, each period where it looks most like the one before
    double c = a;
    float top = 0;
    for (double s = a; s < z; s += 1) if (const float v = std::fabs(x((long)s)); v > top) { top = v; c = s; }
    Run r;
    r.a = a;
    r.z = z;
    auto next = [&](double from, double T, int dir) {
      const int w = (int)std::lround(T * 0.6), reach = std::max(2, (int)std::lround(T * 0.14));
      const long f = std::lround(from), g = f + dir * std::lround(T);
      double best = -1e9, at = (double)g;
      auto like = [&](long q) { double s = 0, u = 1e-9, v = 1e-9; for (int k = -w; k <= w; k += 2) { const double p = x(f + k), y = x(q + k); s += p * y; u += p * p; v += y * y; } return s / std::sqrt(u * v); };
      double l0 = 0, l1 = 0, l2 = 0, last = -2;
      bool want = false;
      for (long q = g - reach; q <= g + reach; ++q) {
        const double l = like(q);
        if (want) { l2 = l; want = false; }
        if (l > best) { best = l; l0 = last; l1 = l; l2 = l; at = (double)q; want = true; }
        last = l;
      }
      if (const double d = l0 + l2 - 2 * l1; d < -1e-9 && l0 > -1.5) at += std::clamp(0.5 * (l0 - l2) / d, -0.5, 0.5);
      return at;
    };
    std::vector<Mark> before;
    for (double s = c;;) { const double p = pitchAt(s); if (p <= 0) break; const double T = periodOf(p); r.m.push_back({s, T}); s = next(s, T, 1); if (s > z) break; }
    for (double s = c;;) { const double p = pitchAt(s); if (p <= 0) break; const double T = periodOf(p); s = next(s, T, -1); if (s < a) break; before.push_back({s, T}); }
    r.m.insert(r.m.begin(), before.rbegin(), before.rend());
    if (r.m.size() > 3) runs.push_back(std::move(r));
  }

  // ---- put together again
  const int C = lead.channels();
  std::vector<std::vector<float>> out((size_t)C, std::vector<float>(n, 0.f));
  std::vector<float> sum(n, 0.f);
  const al::dsp::SincBank& bank = al::dsp::sincBank();
  auto piece = [&](double at, double from, double left, double right, double speed, double gain) {
    const long y0 = std::max(0L, (long)std::ceil(at - left)), y1 = std::min((long)n - 1, (long)std::floor(at + right));
    for (long y = y0; y <= y1; ++y) {
      const double d = (double)y - at, w = 0.5 + 0.5 * std::cos(3.14159265358979 * d / (d < 0 ? left : right));
      sum[(size_t)y] += (float)w;
      for (int c = 0; c < C; ++c) {
        const auto& s = lead.ch[(size_t)c];
        out[(size_t)c][(size_t)y] += (float)(w * gain * al::dsp::sincRead(bank, [&](long k) { return k >= 0 && k < (long)n ? s[(size_t)k] : 0.f; }, from + d * speed, speed, s.data(), (long)n));
      }
    }
  };
  const double size = std::clamp(set.size, -4.0, 4.0);
  size_t bi = 0, run = 0, mk = 0;
  double at = 0, prevAt = -1e9, prevFrom = 0, prevSpeed = 1;
  const double H = 0.006 * sr;
  double step = 0;  // from the piece before to this one: each piece begins where the one before had its middle, or there is a dip between a long and a short one
  std::vector<double> centers;
  while (prevAt < (double)n) {  // the last one stands after the end, or the sound would fade out before it
    const double s = std::clamp(lineAt(back, at / sr, bi), 0.0, secs), from = s * sr;
    const double speed = std::exp2((size + 0.06 * loose * body.at(s)) / 12), gain = std::pow(10, loose * 0.5 * strength.at(s) / 20);
    while (run < runs.size() && from > runs[run].m.back().at + runs[run].m.back().T * 0.5) { ++run; mk = 0; }
    const bool sung = run < runs.size() && from >= runs[run].m.front().at - runs[run].m.front().T * 0.5;
    if (sung) {
      const auto& m = runs[run].m;
      while (mk + 1 < m.size() && std::fabs(m[mk + 1].at - from) <= std::fabs(m[mk].at - from)) ++mk;
      const double T = m[mk].T, len = T / std::max(0.5, speed), go = std::max(8.0, T / std::exp2(noteOff(s) / 12));
      piece(at, m[mk].at, std::max({len, go, step}), std::max(len, go), speed, gain);
      step = go;
      prevAt = at;
      prevFrom = m[mk].at;
      prevSpeed = speed;
      at += go;
    } else {
      // where this piece goes on best from the one before
      double best = from;
      if (const double go = prevFrom + (at - prevAt) * prevSpeed; prevAt >= 0 && std::fabs(go - from) < 0.012 * sr) {
        if (std::fabs(go - from) < 0.0025 * sr) best = go;
        else {
          double top = -1e9;
          const int w = (int)H, reach = (int)(0.004 * sr);
          for (int d = -reach; d <= reach; d += 2) {
            double c = 0, u = 1e-9;
            for (int k = -w; k <= w; k += 3) { const double p = x((long)go + k), q = x((long)from + d + k); c += p * q; u += q * q; }
            if (const double v = c / std::sqrt(u); v > top) { top = v; best = from + d; }
          }
        }
      }
      piece(at, best, std::max(H, step), H, speed, gain);
      step = H;
      prevAt = at;
      prevFrom = best;
      prevSpeed = speed;
      at += H;
    }
  }
  for (auto& c : out) for (size_t i = 0; i < n; ++i) c[i] = sum[i] > 1e-3f ? c[i] / std::max(0.2f, sum[i]) : 0.f;

  // ---- S and T quieter: only where they are, only the top
  if (set.soft > 0.1) {
    std::vector<float> down(n, 0.f);  // 0..1
    size_t wi = 0;
    for (const Spot& p : spots) {
      if (p.kind != Pull::Hiss && p.kind != Pull::Hit) continue;
      const double a = lineAt(way, p.a * hop, wi) - 0.012, z = lineAt(way, std::max(p.z * hop, p.a * hop + 0.03), wi) + 0.01;
      for (long i = std::max(0L, (long)(a * sr)); i < std::min((long)n, (long)(z * sr)); ++i) {
        const double t = (double)i / sr;
        down[(size_t)i] = std::max(down[(size_t)i], (float)std::min({1.0, (t - a) / 0.008, (z - t) / 0.01}));
      }
    }
    const float cut = 1 - (float)std::pow(10, -set.soft / 20), k = 1 - std::exp(-6.2831853f * 3500 / (float)sr);
    for (auto& c : out) {
      float lo = 0, lo2 = 0;
      for (size_t i = 0; i < n; ++i) {  // a gentle split at 3.5 kHz: what is above it goes down
        lo += k * (c[i] - lo);
        lo2 += k * (lo - lo2);
        const float low = 2 * lo - lo2;
        c[i] -= down[i] * cut * (c[i] - low);
      }
    }
  }
  D.sound.ch = std::move(out);
  return D;
}

}  // namespace fn::timing
