// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "spectral/layers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace fn::spectral {
using frame::Json;

int Layers::find(const std::string& key) const {
  for (size_t i = 0; i < v.size(); ++i) if (v[i].key == key) return (int)i;
  return -1;
}
double Layers::gain(size_t i) const {
  const Layer& l = v[i];
  if (find(solo) >= 0) return l.key == solo ? dbToGain(l.db) : 0;
  return l.on ? dbToGain(l.db) : 0;
}

Layers parseLayers(const Json& sp, const std::string& rec) {
  Layers r;
  const Json* ly = sp.find("ly");
  if (!ly || ly->type != Json::Obj || rec.empty() || ly->get("of") != rec) return r;
  r.of = rec;
  r.solo = ly->get("solo");
  if (const Json* L = ly->find("list"))
    for (const Json& j : L->a) {
      if (j.type != Json::Obj) continue;
      Layer l;
      l.key = j.get("k");
      l.name = j.get("n", l.key);
      l.buf = j.get("buf");
      if (l.key.empty() || l.buf.empty() || r.find(l.key) >= 0) continue;
      if (const std::string c = j.get("c"); c.size() == 7 && c[0] == '#') l.color = 0xff000000u | (uint32_t)std::strtoul(c.c_str() + 1, nullptr, 16);
      if (const Json* on = j.find("on"); on && on->type == Json::Bool) l.on = on->b;
      l.db = std::clamp(j.getNum("db", 0), -60.0, 12.0);
      r.v.push_back(std::move(l));
    }
  return r;
}

Json layersJson(const Layers& l) {
  Json o = Json::object(), a = Json::array();
  for (const Layer& q : l.v) {
    char c[8];
    std::snprintf(c, sizeof c, "#%06x", (unsigned)(q.color & 0xffffff));
    Json j = Json::object();
    j.set("k", q.key).set("n", q.name).set("buf", q.buf).set("c", std::string(c)).set("on", q.on).set("db", q.db);
    a.push(std::move(j));
  }
  o.set("of", l.of);
  if (!l.solo.empty()) o.set("solo", l.solo);
  o.set("list", std::move(a));
  return o;
}

Edit RawMap::raw(Edit e) const {
  double b0, b1, h0, h1;
  e.bounds(b0, b1, h0, h1, 1e9);
  const double mid = (b0 + b1) / 2, s0 = sec(b0), s1 = sec(b1), rate = b1 > b0 ? std::max(1e-3, (s1 - s0) / (b1 - b0)) : spb;
  // Re-Pitch: played twice as fast it sounds an octave higher than in the recording
  const double down = repitch ? std::clamp(spb / rate, 1 / 16.0, 16.0) : 1;
  auto one = [&](auto&& self, Edit& q) -> void {
    q.t0 = sec(q.t0); q.t1 = sec(q.t1);
    for (auto& p : q.pts) { const double at = p.first; p.first = sec(at); p.second *= down; }
    if (q.k == "brush") q.rt = std::max(1e-4, (sec(mid + q.rt) - sec(mid - q.rt)) / 2);
    q.f0 *= down; q.f1 *= down; q.f *= down;
    for (Edit& p : q.parts) self(self, p);
  };
  one(one, e);
  return e;
}

namespace {
// the layer edits that sound, and that the layers there can do
std::vector<Edit> layerEdits(const Json& sp, const Layers& L) {
  std::vector<Edit> r;
  for (Edit& e : parseEdits(sp, true)) {
    if (!e.onLayers() || (!e.ly.empty() && L.find(e.ly) < 0)) continue;
    if (e.op == "move" && (L.find(e.to) < 0 || e.to == e.ly)) continue;
    r.push_back(std::move(e));
  }
  return r;
}
bool touches(const Edit& e, const std::string& key) { return e.op != "move" ? e.ly == key : e.to == key || e.ly.empty() || e.ly == key; }

// the shape goes out of `from` and into `to` (null: only out). e in seconds
void moveArea(Chans& from, Chans* to, double sr, Edit e, int n) {
  const int64_t L = (int64_t)from[0].size();
  const auto [s0, s1] = sampleSpan(e, sr, sr);
  const int64_t a = std::clamp<int64_t>((int64_t)s0 - 4 * n, 0, L), b = std::clamp<int64_t>((int64_t)s1 + 4 * n, a, L);
  if (b <= a) return;
  Chans part;
  for (auto& c : from) part.emplace_back(c.begin() + a, c.begin() + b);
  moveShape(e, -(double)a / sr, 1);
  part = extract(part, sr, sr, e, n);
  for (size_t c = 0; c < from.size(); ++c) for (int64_t i = a; i < b; ++i) from[c][(size_t)i] -= part[c][(size_t)(i - a)];
  if (!to) return;
  for (size_t c = 0; c < to->size(); ++c) {
    const auto& p = part[std::min(c, part.size() - 1)];
    for (int64_t i = a; i < std::min<int64_t>(b, (int64_t)(*to)[c].size()); ++i) (*to)[c][(size_t)i] += p[(size_t)(i - a)];
  }
}
// The layers that edits change, only where they do: [from, from + length) of each. A long song's layers are large, and an edit is
// mostly short.
struct Area {
  int64_t from = 0;
  std::vector<std::shared_ptr<Chans>> now;  // one per layer, null = no edit changes it (or its sound is missing)
};
bool editArea(const Json& sp, const Layers& L, std::vector<Edit> E, std::vector<bool> need, double sr, const LoadFn& load, const RawMap& map,
              const std::function<bool()>& stop, Area& out) {
  const size_t N = L.v.size();
  out = {};
  out.now.resize(N);
  // from the last edit back: every layer a sound of what is asked for comes from
  std::vector<bool> run(E.size(), false), changed(N, false);
  for (size_t x = E.size(); x-- > 0;) {
    const Edit& e = E[x];
    bool any = false;
    for (size_t i = 0; i < N; ++i) any = any || (need[i] && touches(e, L.v[i].key));
    if (!(run[x] = any)) continue;
    if (e.op == "move" && need[(size_t)L.find(e.to)]) for (size_t i = 0; i < N; ++i) if (e.ly.empty() || e.ly == L.v[i].key) need[i] = true;
  }
  const int n = fftSizeOf(sp);
  double lo = 1e300, hi = -1e300;
  for (size_t x = 0; x < E.size(); ++x) {
    if (!run[x]) continue;
    E[x] = map.raw(E[x]);
    const auto [s0, s1] = sampleSpan(E[x], sr, sr);
    lo = std::min(lo, s0);
    hi = std::max(hi, s1);
    for (size_t i = 0; i < N; ++i) if (need[i] && touches(E[x], L.v[i].key)) changed[i] = true;
  }
  if (lo > hi) return true;
  const int64_t a = (int64_t)std::clamp(lo - 16.0 * n, 0.0, 1e15), b = (int64_t)std::clamp(hi + 16.0 * n, (double)a, 1e15);
  out.from = a;
  for (size_t i = 0; i < N; ++i) {
    if (!changed[i]) continue;
    if (stop && stop()) return false;
    const auto p = load(L.v[i].buf);
    if (!p || p->empty() || a >= (int64_t)(*p)[0].size()) continue;
    out.now[i] = std::make_shared<Chans>();
    for (auto& c : *p) out.now[i]->emplace_back(c.begin() + a, c.begin() + std::min<int64_t>(b, (int64_t)c.size()));
  }
  for (size_t x = 0; x < E.size(); ++x) {
    if (!run[x]) continue;
    if (stop && stop()) return false;
    Edit& e = E[x];
    moveShape(e, -(double)a / sr, 1);
    if (e.op != "move") {
      if (auto& c = out.now[(size_t)L.find(e.ly)]) applyEdits(*c, sr, sr, {e}, n);
      continue;
    }
    const size_t to = (size_t)L.find(e.to);
    if (need[to] && !out.now[to]) continue;  // nowhere to put it: it stays
    for (size_t i = 0; i < N; ++i)
      if (i != to && out.now[i] && (e.ly.empty() || e.ly == L.v[i].key)) moveArea(*out.now[i], out.now[to].get(), sr, e, n);
  }
  return true;
}
}  // namespace

bool layersSound(const Json& sp, const std::string& rec) {
  const Layers L = parseLayers(sp, rec);
  if (L.empty()) return false;
  bool same = true;  // every layer at one level: moving a sound between them changes nothing
  for (size_t i = 0; i < L.v.size(); ++i) {
    if (L.gain(i) != 1) return true;
    same = same && L.gain(i) == L.gain(0);
  }
  for (const Edit& e : layerEdits(sp, L)) if (e.op != "move" || !same) return true;
  return false;
}

std::string layersKey(const Json& sp, const std::string& rec) {
  const Layers L = parseLayers(sp, rec);
  if (L.empty()) return "";
  Json a = Json::array();
  for (const Edit& e : layerEdits(sp, L)) a.push(editJson(e));
  return layersJson(L).dump() + a.dump() + std::to_string(fftSizeOf(sp));
}

void mixInto(Chans& a, const Chans& b, float g, size_t at) {
  if (a.empty() || b.empty() || g == 0 || at >= a[0].size()) return;
  const size_t n = std::min(a[0].size() - at, b[0].size());
  if (a.size() == 1 && b.size() > 1) {
    for (size_t i = 0; i < n; ++i) a[0][at + i] += g * .5f * (b[0][i] + b[1][i]);
    return;
  }
  for (size_t c = 0; c < a.size(); ++c) {
    const auto& x = b[std::min(c, b.size() - 1)];
    for (size_t i = 0; i < n; ++i) a[c][at + i] += g * x[i];
  }
}

std::vector<std::shared_ptr<const Chans>> layerSounds(const Json& sp, const std::string& rec, const std::vector<std::string>& keys, double sr,
                                                      const LoadFn& load, const RawMap& map, const std::function<bool()>& stop) {
  const Layers L = parseLayers(sp, rec);
  std::vector<bool> need(L.v.size(), false);
  for (auto& k : keys) if (const int i = L.find(k); i >= 0) need[(size_t)i] = true;
  Area A;
  if (!editArea(sp, L, layerEdits(sp, L), need, sr, load, map, stop, A)) return {};
  std::vector<std::shared_ptr<const Chans>> out;
  for (auto& k : keys) {
    const int i = L.find(k);
    std::shared_ptr<const Chans> p = i >= 0 ? load(L.v[(size_t)i].buf) : nullptr;
    if (p && (p->empty() || (*p)[0].empty())) p = nullptr;
    if (p && A.now[(size_t)i]) {
      auto q = std::make_shared<Chans>(*p);
      const Chans& x = *A.now[(size_t)i];
      for (size_t c = 0; c < q->size(); ++c) std::copy(x[c].begin(), x[c].end(), (*q)[c].begin() + A.from);
      p = q;
    }
    out.push_back(std::move(p));
  }
  return out;
}

bool mixLayers(Chans& song, double sr, const Json& sp, const std::string& rec, const LoadFn& load, const RawMap& map, const std::function<bool()>& stop) {
  if (song.empty() || song[0].empty() || !layersSound(sp, rec)) return true;
  const Layers L = parseLayers(sp, rec);
  bool all = true;
  std::vector<bool> heard(L.v.size());
  for (size_t i = 0; i < L.v.size(); ++i) {
    const double g = L.gain(i);
    heard[i] = g > 0;
    if (g == 1) continue;
    if (stop && stop()) return false;
    if (const auto p = load(L.v[i].buf)) mixInto(song, *p, (float)(g - 1));  // one at a time
    else all = false;
  }
  Area A;
  if (!editArea(sp, L, layerEdits(sp, L), heard, sr, load, map, stop, A)) return false;
  for (size_t i = 0; i < L.v.size(); ++i) {
    if (!heard[i] || !A.now[i]) continue;
    const auto was = load(L.v[i].buf);
    if (!was) { all = false; continue; }
    Chans d = *A.now[i];
    for (size_t c = 0; c < d.size(); ++c) for (size_t k = 0; k < d[c].size(); ++k) d[c][k] -= (*was)[c][(size_t)A.from + k];
    mixInto(song, d, (float)L.gain(i), (size_t)A.from);
  }
  return all;
}

}  // namespace fn::spectral
