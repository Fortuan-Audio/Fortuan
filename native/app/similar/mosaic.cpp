// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "similar/mosaic.h"

#include <algorithm>
#include <cmath>

#include "../../engine/jobs/aj_listen.h"

namespace fn::sim {
namespace {
uint64_t mix(uint64_t x) {  // splitmix64
  x += 0x9e3779b97f4a7c15ull;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
  return x ^ (x >> 31);
}
std::vector<float> part(const std::vector<float>& x, size_t a, size_t b) { return {x.begin() + (long)a, x.begin() + (long)b}; }
double energy(const ai::Audio& a, size_t from, size_t n) {  // mean square over both sides
  double s = 0;
  for (size_t i = from; i < from + n; ++i) s += 0.5 * ((double)a.L()[i] * a.L()[i] + (double)a.R()[i] * a.R()[i]);
  return n ? s / (double)n : 0;
}
float top(const ai::Audio& a, size_t from, size_t n) {
  float t = 0;
  for (size_t i = from; i < from + n; ++i) t = std::max(t, std::max(std::fabs(a.L()[i]), std::fabs(a.R()[i])));
  return t;
}
// where the sound really begins: a tenth of its loudest, less a moment
size_t attack(const ai::Audio& a) {
  const size_t n = a.frames(), pre = (size_t)(a.sr * 0.004);
  const float at = top(a, 0, n) * 0.1f;
  size_t i = 0;
  while (i < n && std::fabs(a.L()[i]) < at && std::fabs(a.R()[i]) < at) ++i;
  return i < n && i > pre ? i - pre : 0;
}
// a real hit: clearly more in the 30 ms from it than in the 30 ms before (highs count more, as in the hit finder).
// The ripple of a long low note and its tail are not hits.
bool rises(const ai::Audio& a, size_t at) {
  const size_t n = a.frames(), w = (size_t)(a.sr * 0.03);
  auto loud = [&](size_t from, size_t to) {
    double s = 0, hp = 0;
    for (size_t i = from; i < to; ++i) {
      const double v = 0.5 * ((double)a.L()[i] + a.R()[i]), d = v - (i ? 0.5 * ((double)a.L()[i - 1] + a.R()[i - 1]) : 0.0);
      s += v * v;
      hp += d * d;
    }
    return (0.3 * s + 2 * hp) / (double)w;
  };
  return loud(at, std::min(n, at + w)) > 2 * loud(at > w ? at - w : 0, at) + 1e-9;
}
}  // namespace

std::vector<size_t> mosaicCuts(const ai::Audio& loop, double bpm) {
  const size_t n = loop.frames();
  std::vector<size_t> hits{0}, out;
  if (!n || !(loop.sr > 0)) return hits;
  const size_t least = (size_t)(loop.sr * 0.06);
  for (double s : al::aj::onsets(loop.L(), loop.R(), n, loop.sr)) {
    const size_t at = (size_t)std::llround(s * loop.sr);
    if (at >= hits.back() + least && at + least < n && rises(loop, at)) hits.push_back(at);
  }
  const size_t beat = std::max(least * 2, (size_t)std::llround(loop.sr * 60 / std::clamp(bpm, 20.0, 999.0)));
  for (size_t i = 0; i < hits.size(); ++i) {
    const size_t end = i + 1 < hits.size() ? hits[i + 1] : n;
    out.push_back(hits[i]);
    for (size_t at = hits[i] + beat; at + least < end; at += beat) out.push_back(at);
  }
  return out;
}

std::vector<Print> mosaicPrints(const ai::Audio& loop, const std::vector<size_t>& cuts) {
  std::vector<Print> out;
  for (size_t i = 0; i < cuts.size(); ++i) {
    const size_t a = cuts[i], b = i + 1 < cuts.size() ? cuts[i + 1] : loop.frames();
    const std::vector<float> L = part(loop.ch[0], a, b), R = loop.ch.size() > 1 ? part(loop.ch[1], a, b) : std::vector<float>();
    // shorter than the listening needs: silence behind it
    std::vector<float> l = L, r = R;
    if (l.size() < 512) { l.resize(512, 0.f); if (!r.empty()) r.resize(512, 0.f); }
    out.push_back(printOfAudio(l, r, loop.sr));
  }
  return out;
}

std::vector<int> mosaicPick(const std::vector<Print>& pieces, const std::vector<const Print*>& pool, int stray, uint64_t seed) {
  const size_t among = stray <= 0 ? 1 : stray == 1 ? 6 : 24;
  std::vector<int> out;
  for (size_t i = 0; i < pieces.size(); ++i) {
    const auto order = rank(pieces[i], pool);
    if (order.empty()) { out.push_back(-1); continue; }
    out.push_back(order[(size_t)(mix(seed + i * 977) % std::min(among, order.size()))].first);
  }
  return out;
}

ai::Audio mosaicRender(const ai::Audio& loop, const std::vector<size_t>& cuts, const std::vector<const ai::Audio*>& sounds) {
  const size_t n = loop.frames();
  bool two = loop.ch.size() > 1;
  for (const ai::Audio* s : sounds) two = two || (s && s->ch.size() > 1);
  ai::Audio out;
  out.sr = loop.sr;
  out.ch.assign(two ? 2 : 1, std::vector<float>(n, 0.f));
  const size_t in = std::max<size_t>(1, (size_t)(loop.sr * 0.001)), tail = std::max<size_t>(1, (size_t)(loop.sr * 0.006));
  for (size_t i = 0; i < cuts.size() && i < sounds.size(); ++i) {
    const ai::Audio* s = sounds[i];
    if (!s || !s->frames() || cuts[i] >= n) continue;
    const size_t a = cuts[i], b = i + 1 < cuts.size() ? std::min(n, cuts[i + 1]) : n;
    const size_t from = attack(*s), len = std::min(b - a, s->frames() - from);
    if (!len) continue;
    // as loud as the piece was, within 18 dB up or down, and no peak more than 3 dB over the piece's own
    const double want = energy(loop, a, b - a), have = energy(*s, from, len) * (double)len / (double)(b - a);
    if (!(want > 0) || !(have > 0)) continue;
    double g = std::clamp(std::sqrt(want / have), 0.125, 8.0);
    const float pk = top(*s, from, len), was = top(loop, a, b - a);
    if (pk > 0) g = std::min(g, (double)was * 1.41 / pk);
    for (size_t k = 0; k < len; ++k) {
      double f = g;
      if (from && k < in) f *= (double)k / (double)in;             // cut inside the sample: no click
      if (len - k < tail) f *= (double)(len - k) / (double)tail;
      if (two) {
        out.ch[0][a + k] = (float)(f * s->L()[from + k]);
        out.ch[1][a + k] = (float)(f * s->R()[from + k]);
      } else out.ch[0][a + k] = (float)(f * s->L()[from + k]);
    }
  }
  return out;
}

}  // namespace fn::sim
