// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Push live performer: what a rehearsal tells (see rehearse.h).
#include "perform/rehearse.h"

#include <algorithm>
#include <cmath>

namespace fn::perform {

static constexpr double kEarly = 1. / 3;  // beats: as early as a hit can mean its place (Table)

static const std::vector<int>& heads(const Link& k) { return k.heads.empty() ? k.slices : k.heads; }

static std::vector<double> moments(const Section& s, const Link& k) {
  std::vector<double> at;
  for (auto& x : s.slices) if (std::find(k.slices.begin(), k.slices.end(), x.id) != k.slices.end()) at.push_back(x.at);
  std::sort(at.begin(), at.end());
  at.erase(std::unique(at.begin(), at.end(), [](double a, double b) { return std::fabs(a - b) < .05; }), at.end());
  return at;
}

std::vector<Doubt> doubts(const Section& s, const Learned& l) {
  std::vector<Doubt> out;
  std::vector<std::vector<double>> at;
  for (auto& k : l.links) at.push_back(moments(s, k));
  for (size_t i = 0; i < l.links.size(); ++i)
    for (size_t j = i + 1; j < l.links.size(); ++j) {
      const Link &a = l.links[i], &b = l.links[j];
      if (a.sure >= 1 || b.sure >= 1 || a.stem < 0 || b.stem < 0 || at[i].empty() || at[i].size() != at[j].size()) continue;
      if (a.stem == b.stem && a.kind == b.kind && a.note == b.note) continue;  // the same sound on two pads
      if (std::equal(at[i].begin(), at[i].end(), at[j].begin(), [](double x, double y) { return std::fabs(x - y) < .05; })) out.push_back({std::min(a.pad, b.pad), std::max(a.pad, b.pad)});
    }
  return out;
}

static Link* of(Learned& l, int pad) { for (auto& k : l.links) if (k.pad == pad) return &k; return nullptr; }
void confirmed(Learned& l, const Doubt& d) { for (int p : {d.a, d.b}) if (Link* k = of(l, p)) k->sure = 1; }
void swapped(Learned& l, const Doubt& d) {
  Link *a = of(l, d.a), *b = of(l, d.b);
  if (!a || !b) return;
  std::swap(a->pad, b->pad);
  confirmed(l, d);
}

void Rehearsal::load(const Section* s) { fSong = s; fLast = {}; fFeel.clear(); begin(); }

void Rehearsal::hit(const Learned& l, int slice, double beat) {
  if (!fSong || fSong->len <= 0) return;
  look(l, beat);
  const auto x = std::find_if(fSong->slices.begin(), fSong->slices.end(), [&](auto& p) { return p.id == slice; });
  if (x == fSong->slices.end()) return;
  ++fGot[slice];
  const double off = std::remainder(beat - x->at, fSong->len);
  if (std::fabs(off) > kEarly) return;
  Feel& f = fFeel[slice];
  f.n = std::min(f.n + 1, 8);  // the newest rounds weigh the most
  f.off += (off - f.off) / f.n;
}

bool Rehearsal::look(const Learned& l, double beat) {
  if (!fSong || fSong->len <= 0) return false;
  // who is early for the first beat is in the new round already; who is late for the last has until then
  const auto round = (long long)std::floor((beat + kEarly / 2) / fSong->len);
  if (round == fRound) return false;
  const bool whole = fFull && round == fRound + 1 && !fGot.empty();
  fRound = round;
  fFull = beat - (double)round * fSong->len < 1;
  if (whole) tell(l);
  fGot.clear();
  return whole;
}

bool Rehearsal::finish(const Learned& l) {
  const bool whole = fSong && fFull && !fGot.empty();
  if (whole) tell(l);
  begin();
  return whole;
}

void Rehearsal::tell(const Learned& l) {
    Round r;
    std::map<int, int> bars;
    std::vector<const Slice*> gone;
    for (auto& k : l.links) {
      std::vector<std::pair<double, std::vector<int>>> at;  // one hit plays all that begins there
      for (auto& x : fSong->slices)
        if (const auto& h = heads(k); std::find(h.begin(), h.end(), x.id) != h.end()) {
          const auto p = std::find_if(at.begin(), at.end(), [&](auto& q) { return std::fabs(q.first - x.at) < .05; });
          if (p != at.end()) p->second.push_back(x.id); else at.push_back({x.at, {x.id}});
        }
      for (auto& [t, ids] : at) {
        ++r.of;
        if (std::any_of(ids.begin(), ids.end(), [&](int id) { return fGot.count(id) > 0; })) { ++r.hit; continue; }
        ++bars[(int)(t / 4)];
        gone.push_back(&*std::find_if(fSong->slices.begin(), fSong->slices.end(), [&](auto& x) { return x.id == ids[0]; }));
      }
    }
    r.missed = r.of - r.hit;
    for (auto& [bar, n] : bars) if (r.bar < 0 || n > bars[r.bar]) r.bar = bar;
    for (auto* x : gone) if (r.slice < 0 && (int)(x->at / 4) == r.bar) r.slice = x->id;
    fLast = r;
    ++fRounds;
}

}  // namespace fn::perform
