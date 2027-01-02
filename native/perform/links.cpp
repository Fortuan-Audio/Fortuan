// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Push live performer: which pad is which sound (see links.h).
#include "perform/links.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <utility>

namespace fn::perform {
namespace {

constexpr double kTogether = 1. / 32;  // beats: notes this close are one chord

struct Event { double at = 0; std::vector<int> slices; };  // indices into Section::slices
struct Voice {
  int stem = 0, kind = -1, note = -1;
  bool whole = false;  // everything of its stem
  std::vector<Event> ev;
};

double wrap(double x, double n) { x = std::fmod(x, n); return x < 0 ? x + n : x; }

// how far x is from the nearest of o (rising, 0..len), round the loop; which one
double nearest(const std::vector<double>& o, double x, double len, size_t* which = nullptr) {
  if (o.empty()) return 1e9;
  x = wrap(x, len);
  const size_t i = (size_t)(std::lower_bound(o.begin(), o.end(), x) - o.begin()), n = o.size();
  const size_t a = (i + n - 1) % n, b = i % n;
  const double da = x - o[a] - (i == 0 ? -len : 0), db = x - o[b] - (i == n ? len : 0);
  if (which) *which = std::fabs(da) < std::fabs(db) ? a : b;
  return std::fabs(da) < std::fabs(db) ? da : db;
}

std::vector<Voice> voicesOf(const Section& s) {
  std::vector<int> order;
  for (int i = 0; i < (int)s.slices.size(); ++i) if (s.slices[(size_t)i].at >= 0 && s.slices[(size_t)i].at < s.len) order.push_back(i);
  std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return s.slices[(size_t)a].at < s.slices[(size_t)b].at; });
  std::map<std::pair<int, int>, std::vector<Event>> byKind;  // stem, kind
  std::map<int, std::vector<Event>> byStem;
  auto add = [&](std::vector<Event>& v, int i) {
    if (v.empty() || s.slices[(size_t)i].at - v.back().at > kTogether) v.push_back({s.slices[(size_t)i].at, {}});
    v.back().slices.push_back(i);
  };
  for (int i : order) add(byKind[{s.slices[(size_t)i].stem, s.slices[(size_t)i].kind}], i), add(byStem[s.slices[(size_t)i].stem], i);
  // nobody plays along with what can't be heard: next to nothing against the loudest of its stem. It stays the song's
  std::map<int, float> loud;
  for (auto& x : s.slices) loud[x.stem] = std::max(loud[x.stem], x.gain);
  auto silent = [&](const Event& e) { return std::none_of(e.slices.begin(), e.slices.end(), [&](int i) { return s.slices[(size_t)i].gain > .08f * loud[s.slices[(size_t)i].stem]; }); };
  for (auto& [k, evs] : byKind) std::erase_if(evs, silent);
  for (auto& [k, evs] : byStem) std::erase_if(evs, silent);
  std::vector<Voice> out;
  std::map<int, int> parts;
  for (auto& [k, evs] : byKind) {
    std::map<std::vector<int>, Voice> byNotes;  // the same note or chord
    for (auto& e : evs) {
      std::vector<int> notes;
      for (int i : e.slices) notes.push_back(s.slices[(size_t)i].note);
      std::sort(notes.begin(), notes.end());
      Voice& v = byNotes[notes];
      v.stem = k.first; v.kind = k.second; v.note = notes.size() == 1 ? notes[0] : -1;
      v.ev.push_back(e);
    }
    for (auto& [n, v] : byNotes) { ++parts[v.stem]; out.push_back(std::move(v)); }
  }
  for (auto& [stem, evs] : byStem) if (parts[stem] > 1) out.push_back({stem, -1, -1, true, evs});
  return out;
}

// the best pairs (rows to columns, each column once), Hungarian method; -1: no column left. m: worth, 0 or more
std::vector<int> pairs(const std::vector<std::vector<double>>& m) {
  const int rows = (int)m.size(), cols = rows ? (int)m[0].size() : 0, n = std::max(rows, cols);
  std::vector<double> u((size_t)n + 1), v((size_t)n + 1);
  std::vector<int> p((size_t)n + 1), way((size_t)n + 1);
  auto cost = [&](int r, int c) { return r < rows && c < cols ? -m[(size_t)r][(size_t)c] : 0.; };
  for (int i = 1; i <= n; ++i) {
    p[0] = i;
    int j0 = 0;
    std::vector<double> least((size_t)n + 1, std::numeric_limits<double>::infinity());
    std::vector<char> used((size_t)n + 1);
    do {
      used[(size_t)j0] = 1;
      const int i0 = p[(size_t)j0];
      double d = std::numeric_limits<double>::infinity();
      int j1 = 0;
      for (int j = 1; j <= n; ++j) {
        if (used[(size_t)j]) continue;
        const double c = cost(i0 - 1, j - 1) - u[(size_t)i0] - v[(size_t)j];
        if (c < least[(size_t)j]) least[(size_t)j] = c, way[(size_t)j] = j0;
        if (least[(size_t)j] < d) d = least[(size_t)j], j1 = j;
      }
      for (int j = 0; j <= n; ++j) {
        if (used[(size_t)j]) u[(size_t)p[(size_t)j]] += d, v[(size_t)j] -= d;
        else least[(size_t)j] -= d;
      }
      j0 = j1;
    } while (p[(size_t)j0]);
    do { const int j1 = way[(size_t)j0]; p[(size_t)j0] = p[(size_t)j1]; j0 = j1; } while (j0);
  }
  std::vector<int> out((size_t)rows, -1);
  for (int j = 1; j <= cols; ++j) if (p[(size_t)j] >= 1 && p[(size_t)j] <= rows) out[(size_t)p[(size_t)j] - 1] = j - 1;
  return out;
}

}  // namespace

Learned learn(const Section& s, const std::vector<Hit>& hits, int cols, int rows) {
  Learned out;
  const double sec = 60 / s.bpm;  // of a beat
  std::map<int, std::vector<double>> byPad;
  double first = 1e18, last = -1e18;
  for (auto& h : hits) {
    if (h.pad < 0 || h.pad >= cols * rows || !std::isfinite(h.at)) continue;
    byPad[h.pad].push_back(h.at);
    first = std::min(first, h.at); last = std::max(last, h.at);
  }
  std::vector<int> pads;
  for (auto& [p, v] : byPad) { pads.push_back(p); std::sort(v.begin(), v.end()); }
  const auto vs = voicesOf(s);
  if (pads.empty() || vs.empty() || s.len <= 0) { out.shapes = shapesOf(pads, cols, rows); return out; }

  std::vector<double> all;
  std::vector<std::vector<double>> on(vs.size());
  for (size_t j = 0; j < vs.size(); ++j) for (auto& e : vs[j].ev) on[j].push_back(e.at), all.push_back(e.at);
  std::sort(all.begin(), all.end());

  // the player's lateness: where the pads together agree best with the sounds (each pad with the one it fits best). A little
  // lateness is more likely than a lot: at a fast tempo the next sixteenth is only 90 ms away
  auto close = [&](double beats, double width = .032) { const double x = beats * sec / width; return std::exp(-.5 * x * x); };
  double best = -1;
  for (int ms = -90; ms <= 90; ms += 6) {
    double sum = 0;
    for (auto& [p, v] : byPad) {
      double top = 0;
      for (size_t j = 0; j < vs.size(); ++j) {
        if (vs[j].whole) continue;
        double f = 0;
        for (double h : v) f += close(nearest(on[j], h - ms / 1000. / sec, s.len));
        // a sound that comes all the time is near everything: what counts is how much better than chance
        const double chance = std::min(.9, (double)on[j].size() * .08 / (s.len * sec));
        top = std::max(top, f - chance * (double)v.size());
      }
      sum += top;
    }
    sum *= std::exp(-.5 * ms * ms / 6400.);
    if (sum > best) best = sum, out.late = ms / 1000.;
  }
  std::vector<double> d;  // and then finer
  for (auto& [p, v] : byPad) for (double h : v) if (const double x = nearest(all, h - out.late / sec, s.len) * sec; std::fabs(x) < .035) d.push_back(x);
  if (!d.empty()) { std::nth_element(d.begin(), d.begin() + (long)d.size() / 2, d.end()); out.late += d[d.size() / 2]; }
  const double off = out.late / sec;
  first -= off + .25; last -= off - .25;
  const int rounds = std::max(1, (int)std::ceil((last - first) / s.len - .25));

  // both ways
  std::vector<std::vector<double>> agree(pads.size(), std::vector<double>(vs.size())), worth = agree;
  for (size_t i = 0; i < pads.size(); ++i) {
    const auto& h = byPad[pads[i]];
    for (size_t j = 0; j < vs.size(); ++j) {
      double f = 0, g = 0;
      int n = 0;
      for (double x : h) f += close(nearest(on[j], x - off, s.len));
      f /= (double)h.size();
      for (size_t e = 0; e < on[j].size(); ++e) {
        const double o = on[j][e];
        for (double t = o + s.len * std::ceil((first - o) / s.len); t <= last; t += s.len) {
          const auto k = std::lower_bound(h.begin(), h.end(), t + off);
          double m = 1e9;
          if (k != h.end()) m = *k - t - off;
          if (k != h.begin()) m = std::min(m, t + off - *std::prev(k));
          g += close(m); ++n;
        }
      }
      if (n) g /= n;
      agree[i][j] = f + g > 1e-9 ? 2 * f * g / (f + g) : 0;
      worth[i][j] = agree[i][j] * std::log1p((double)h.size());
    }
  }

  // a shape is most often one instrument: its best stem counts more
  out.shapes = shapesOf(pads, cols, rows);
  auto row = [&](int pad) { return (size_t)(std::lower_bound(pads.begin(), pads.end(), pad) - pads.begin()); };
  auto m = worth;
  for (auto& sh : out.shapes) {
    if (sh.pads.size() < 2) continue;
    std::set<int> stems;
    for (auto& v : vs) stems.insert(v.stem);
    double most = 0;
    int stem = -1;
    for (int t : stems) {
      std::vector<std::vector<double>> part;
      for (int p : sh.pads) {
        part.emplace_back();
        for (size_t j = 0; j < vs.size(); ++j) if (vs[j].stem == t) part.back().push_back(worth[row(p)][j]);
      }
      const auto a = pairs(part);
      double sum = 0;
      for (size_t i = 0; i < a.size(); ++i) if (a[i] >= 0) sum += part[i][(size_t)a[i]];
      if (sum > most) most = sum, stem = t;
    }
    for (int p : sh.pads) for (size_t j = 0; j < vs.size(); ++j) if (vs[j].stem == stem) m[row(p)][j] *= 1.3;
  }
  auto got = pairs(m);
  // a pad for "all the drums" beside pads that already are the drums makes no sense: then it is something else with that rhythm
  for (size_t j = 0; j < vs.size(); ++j) {
    if (!vs[j].whole) continue;
    size_t have = 0;
    for (size_t i = 0; i < pads.size(); ++i) if (got[i] >= 0 && !vs[(size_t)got[i]].whole && vs[(size_t)got[i]].stem == vs[j].stem) have += vs[(size_t)got[i]].ev.size();
    if (have * 2 > vs[j].ev.size()) for (auto& r : m) r[j] = 0;
  }
  got = pairs(m);
  for (size_t i = 0; i < pads.size(); ++i) {  // a second pad may play the same sound (two fingers on the hats)
    const size_t top = (size_t)(std::max_element(m[i].begin(), m[i].end()) - m[i].begin());
    if (got[i] < 0 || agree[i][(size_t)got[i]] < .6 * agree[i][top]) got[i] = (int)top;
    if (agree[i][(size_t)got[i]] < .3) got[i] = -1;
  }

  // Two sounds that always come together (kick and bass) can't be told apart by hits, and a little timing noise would decide. Then
  // the place does: the lower pad (left before right) gets the drum, kick first
  auto rank = [&](int j) { const Voice& v = vs[(size_t)j]; return std::make_tuple(v.kind < 0 || v.kind > 3, v.kind, v.stem, v.note); };
  for (bool swapped = true; swapped;) {
    swapped = false;
    for (size_t i = 0; i < pads.size(); ++i)
      for (size_t k = i + 1; k < pads.size(); ++k) {
        const int a = got[i], b = got[k];
        if (a < 0 || b < 0 || vs[(size_t)a].whole || vs[(size_t)b].whole || !(rank(b) < rank(a))) continue;
        // nothing tells them apart: the hits fit both alike, and no shape speaks for one of the two pads only
        auto alike = [&](size_t p) { return std::fabs(worth[p][(size_t)a] - worth[p][(size_t)b]) < 1e-9; };
        auto both = [&](int v) { return std::fabs(m[i][(size_t)v] * worth[k][(size_t)v] - m[k][(size_t)v] * worth[i][(size_t)v]) < 1e-9; };
        if (on[(size_t)a] == on[(size_t)b] && alike(i) && alike(k) && both(a) && both(b)) std::swap(got[i], got[k]), swapped = true;
      }
  }

  // the moments each pad took: a vote per hit; one sound of its own goes before a whole stem
  struct Claim { std::map<size_t, int> by; };  // pad row -> votes
  std::map<std::pair<size_t, size_t>, Claim> claims;  // voice, event
  for (size_t i = 0; i < pads.size(); ++i) {
    if (got[i] < 0) continue;
    const size_t j = (size_t)got[i];
    for (double x : byPad[pads[i]]) {
      size_t e = 0;
      if (std::fabs(nearest(on[j], x - off, s.len, &e)) * sec < .11) ++claims[{j, e}].by[i];
    }
  }
  std::vector<std::vector<int>> mine(pads.size()), heads(pads.size());
  std::vector<int> owner(s.slices.size(), -1);
  for (int whole = 0; whole < 2; ++whole)
    for (size_t j = 0; j < vs.size(); ++j) {
      if (vs[j].whole != (whole > 0)) continue;
      std::vector<std::pair<size_t, int>> taken;  // event, pad row
      for (size_t e = 0; e < vs[j].ev.size(); ++e)
        if (const auto c = claims.find({j, e}); c != claims.end()) {
          const auto w = std::max_element(c->second.by.begin(), c->second.by.end(), [](auto& a, auto& b) { return a.second < b.second; });
          if (w->second * 3 >= rounds) taken.push_back({e, (int)w->first});
        }
      if (taken.empty()) continue;
      for (size_t e = 0; e < vs[j].ev.size(); ++e) {  // a moment nobody hit goes with the one before it
        auto k = std::upper_bound(taken.begin(), taken.end(), e, [](size_t a, auto& b) { return a < b.first; });
        const int who = k == taken.begin() ? taken.back().second : std::prev(k)->second;
        for (int i : vs[j].ev[e].slices) if (owner[(size_t)i] < 0) {
          owner[(size_t)i] = who; mine[(size_t)who].push_back(s.slices[(size_t)i].id);
          if (k != taken.begin() && std::prev(k)->first == e) heads[(size_t)who].push_back(s.slices[(size_t)i].id);
        }
      }
    }
  for (size_t i = 0; i < pads.size(); ++i) {
    Link l;
    l.pad = pads[i];
    if (got[i] >= 0) {
      const Voice& v = vs[(size_t)got[i]];
      const double n = (double)byPad[pads[i]].size();
      l.stem = v.stem; l.kind = v.kind; l.note = v.note;
      l.sure = (float)(agree[i][(size_t)got[i]] * n / (n + .5));
      l.slices = mine[i]; l.heads = heads[i];
    }
    out.links.push_back(std::move(l));
  }
  out.shapes = shapesOf(s, out.links, cols, rows);
  return out;
}

std::vector<Shape> shapesOf(const Section& s, const std::vector<Link>& links, int cols, int rows) {
  std::set<int> other;  // stems with something else than drums (kinds 0 to 3): the drums are one instrument, also when they come in two stems
  for (auto& x : s.slices) if (x.kind < 0 || x.kind > 3) other.insert(x.stem);
  std::vector<int> pads;
  for (auto& k : links) pads.push_back(k.pad);
  std::sort(pads.begin(), pads.end());
  return shapesOf(pads, cols, rows, [&](int p) {
    for (auto& k : links) if (k.pad == p) return k.sure <= .5f || k.stem < 0 ? -1 : other.count(k.stem) ? k.stem : 1000;
    return -1;
  });
}

Learned learnMore(const Section& s, const Learned& before, const std::vector<Hit>& hits, int cols, int rows) {
  if (before.links.empty()) return learn(s, hits, cols, rows);
  if (hits.empty()) return before;
  auto good = [](const Link& k) { return k.sure >= .5f && k.stem >= 0; };
  std::set<int> played, taken;
  for (auto& h : hits) played.insert(h.pad);
  for (auto& k : before.links) if (!played.count(k.pad) && good(k)) taken.insert(k.slices.begin(), k.slices.end());
  Section rest = s;
  std::erase_if(rest.slices, [&](const Slice& x) { return taken.count(x.id) > 0; });
  const Learned now = learn(rest, hits, cols, rows), whole = taken.empty() ? now : learn(s, hits, cols, rows);
  Learned out;
  out.late = hits.size() >= 8 ? whole.late : before.late;
  for (auto& k : whole.links) {
    const Link* n = now.of(k.pad);
    const Link* was = before.of(k.pad);
    Link best = n ? *n : k;
    if (!good(best) || best.slices.empty() || k.sure > best.sure + .2f) {  // it plays with a sound that another pad has: they share it
      if (good(k)) best = k; else if (was && was->stem >= 0) best = *was;
    }
    out.links.push_back(std::move(best));
  }
  for (auto& k : before.links) if (!played.count(k.pad)) out.links.push_back(k);
  // every slice has one pad: those that were not played again first, then the surer one
  std::set<int> have;
  std::vector<Link*> order;
  for (auto& k : out.links) order.push_back(&k);
  std::stable_sort(order.begin(), order.end(), [&](auto* a, auto* b) { return std::make_tuple(played.count(a->pad) > 0 || !good(*a), -a->sure) < std::make_tuple(played.count(b->pad) > 0 || !good(*b), -b->sure); });
  for (auto* k : order) {
    std::erase_if(k->slices, [&](int id) { return !have.insert(id).second; });
    std::erase_if(k->heads, [&](int id) { return std::find(k->slices.begin(), k->slices.end(), id) == k->slices.end(); });
  }
  std::sort(out.links.begin(), out.links.end(), [](auto& a, auto& b) { return a.pad < b.pad; });
  out.shapes = shapesOf(s, out.links, cols, rows);
  return out;
}

int homePad(const Learned& l, int cols, int rows) {
  if (l.links.empty()) return -1;
  for (int p : {cols * rows - 1, cols * (rows - 1), cols - 1, 0}) if (!l.of(p)) return p;
  for (int p = cols * rows - 1; p >= 0; --p) if (!l.of(p)) return p;
  return -1;
}

std::vector<Free> freePads(const Learned& l, int cols, int rows) {
  std::vector<Free> out;
  std::vector<char> inside((size_t)(cols * rows));
  for (auto& s : l.shapes) for (int p : s.holes) if (p >= 0 && p < cols * rows) inside[(size_t)p] = 1;
  const int home = homePad(l, cols, rows);
  for (int b = 0; b < cols * rows; ++b) {
    if (l.of(b) || b == home) continue;
    double best = 1e9;
    Free f{b, -1, 1, 0};
    for (auto& k : l.links) {
      if (k.pad < 0 || k.pad >= cols * rows || k.stem < 0) continue;
      const int dx = std::abs(k.pad % cols - b % cols), dy = k.pad / cols - b / cols;
      const double dist = std::hypot(dx, dy) + (dy > 0 ? .01 : 0);
      if (dist < best) best = dist, f.lead = k.pad, f.ring = std::max(dx, std::abs(dy));
    }
    if (f.lead < 0) break;
    const bool in = inside[(size_t)b];
    if (in) f.ring = 1;
    f.amount = (float)std::min(1., (in ? .15 : .5) + .2 * (best - 1));
    out.push_back(f);
  }
  return out;
}

Table::Table(const Section& s, const Learned& l, const std::vector<Vary>& v, int cols, int rows) : fLen(s.len) {
  std::map<int, const Slice*> byId;
  for (auto& x : s.slices) byId[x.id] = &x;
  std::set<int> taken;
  fVary = v;
  std::sort(fVary.begin(), fVary.end(), [](auto& a, auto& b) { return std::tie(a.of, a.amount, a.id) < std::tie(b.of, b.amount, b.id); });
  for (auto& x : fVary) fOf.push_back({x.id, x.of});
  std::sort(fOf.begin(), fOf.end());

  // the taken moments again, now from the slices: a pad's slices in a row, cut where the player hits
  for (auto& k : l.links) {
    if (k.pad < 0 || k.pad >= PADS || k.stem < 0) continue;
    Pad& p = fPad[(size_t)k.pad];
    p.sure = std::min(1.f, .4f + .6f * k.sure);
    std::vector<const Slice*> mine;
    for (int id : k.slices) if (const auto it = byId.find(id); it != byId.end()) mine.push_back(it->second), taken.insert(id);
    std::sort(mine.begin(), mine.end(), [](auto* a, auto* b) { return a->at < b->at; });
    p.voice0 = (int)fVoice.size();
    for (auto* x : mine) fVoice.push_back({x->at, x->id});
    if (mine.empty())  // it shares a sound that another pad took: it plays the same, as a variation
      for (auto& x : s.slices) if (x.stem == k.stem && (k.kind < 0 || x.kind == k.kind) && (k.note < 0 || x.note == k.note)) fVoice.push_back({x.at, x.id});
    std::sort(fVoice.begin() + p.voice0, fVoice.end(), [](auto& a, auto& b) { return a.at < b.at; });
    p.voices = (int)fVoice.size() - p.voice0;
    p.first = (int)fEvents.size();
    for (auto* x : mine) {
      if ((int)fEvents.size() == p.first || x->at - fEvents.back().at > kTogether) fEvents.push_back({x->at, 0, 0, (int)fRun.size(), 0, -1});
      fRun.push_back({x->id, x->at - fEvents.back().at});
      ++fEvents.back().n;
    }
    p.n = (int)fEvents.size() - p.first;
    for (int i = 0; i < p.n; ++i) {  // how far from its place a hit still means it: half way to the next one, a third of a beat at most
      Event& e = fEvents[(size_t)(p.first + i)];
      const double to = p.n > 1 ? wrap(fEvents[(size_t)(p.first + (i + 1) % p.n)].at - e.at, fLen) : fLen;
      const double from = p.n > 1 ? wrap(e.at - fEvents[(size_t)(p.first + (i + p.n - 1) % p.n)].at, fLen) : fLen;
      e.late = std::min(to / 2, 1. / 3); e.early = std::min(from / 2, 1. / 3);
    }
  }
  for (auto& x : s.slices) if (!taken.count(x.id)) fBacking.push_back(x.id);

  for (auto& f : freePads(l, cols, rows)) {
    if (f.pad >= PADS || f.lead >= PADS || fPad[(size_t)f.pad].voices || !fPad[(size_t)f.lead].voices) continue;
    Pad& p = fPad[(size_t)f.pad];
    p.lead = f.lead; p.ring = f.ring; p.amount = f.amount;
    fFree.push_back(f.pad);
    p.leads0 = (int)fLeads.size();
    for (auto& k : l.links) if (k.pad >= 0 && k.pad < PADS && fPad[(size_t)k.pad].voices) fLeads.push_back(k.pad);
    p.leads = (int)fLeads.size() - p.leads0;
    auto far = [&](int q) { return q == f.lead ? -1. : std::hypot(q % cols - f.pad % cols, q / cols - f.pad / cols); };
    std::stable_sort(fLeads.begin() + p.leads0, fLeads.end(), [&](int a, int b) { return far(a) < far(b); });
  }
  std::stable_sort(fFree.begin(), fFree.end(), [&](int a, int b) { auto &x = fPad[(size_t)a], &y = fPad[(size_t)b]; return std::tie(x.ring, x.amount) < std::tie(y.ring, y.amount); });
  std::map<int, int> rank;
  for (int q : fFree) fPad[(size_t)q].rank = rank[fPad[(size_t)q].lead]++;
  for (auto& x : fVoice) {
    const auto a = std::lower_bound(fVary.begin(), fVary.end(), x.slice, [](const Vary& y, int id) { return y.of < id; });
    x.vary0 = (int)(a - fVary.begin());
    while (x.vary0 + x.varies < (int)fVary.size() && fVary[(size_t)(x.vary0 + x.varies)].of == x.slice) ++x.varies;
  }
  if (const int h = homePad(l, cols, rows); h < PADS) fHome = h;
}

int Table::voiceAt(const Pad& p, double x) const {
  const auto b = fVoice.begin() + p.voice0, end = b + p.voices;
  const auto it = std::upper_bound(b, end, x + 1. / 3, [](double t, const Voice& v) { return t < v.at; });
  return (int)((it == b ? std::prev(end) : std::prev(it)) - fVoice.begin());
}

// The free pads choose one after the other, the nearest first, each what no other has: so this pad's answer is what is left for it, and
// a pad further out never changes one further in. First the variations of the sound beside it, then of the other pads' sounds, then of
// the ones before. A few microseconds at most.
Play Table::variation(int pad, double x, long long round, float reach, int open, const Bias* bias, int& base) const {
  std::array<int, PADS> used;
  int n = 0;
  auto is = [&](int id) { return std::find(used.begin(), used.begin() + n, id) == used.begin() + n; };
  auto baseOf = [&](const Pad& p) { return fVoice[(size_t)voiceAt(fPad[(size_t)p.lead], x)].slice; };
  auto heldAt = [&](int q) { return bias && bias->held[(size_t)q].load(std::memory_order_relaxed) >= 0 ? bias->pinned(q, baseOf(fPad[(size_t)q])) : -1; };
  auto play = [&](int id) {
    if (id < -1) return Play{-2 - id, -1, 0};
    const auto it = std::lower_bound(fOf.begin(), fOf.end(), std::pair<int, int>{id, std::numeric_limits<int>::min()});
    return it != fOf.end() && it->first == id ? Play{it->second, id, 0} : Play{};
  };
  base = baseOf(fPad[(size_t)pad]);
  if (bias) {
    if (const int id = heldAt(pad); id != -1) if (const Play y = play(id); y.slice >= 0) return y;
    for (int q : fFree) if (const int id = heldAt(q); id != -1 && n < PADS / 2) used[(size_t)n++] = id;
  }
  for (int q : fFree) {
    const Pad& p = fPad[(size_t)q];
    if (p.ring > open) break;
    if (q != pad && heldAt(q) != -1) continue;
    const int stays = bias ? bias->held[(size_t)q].load(std::memory_order_relaxed) : -1;
    const long long turn = p.rank + (stays >= 0 ? stays : round);
    int id = -1;
    for (int back = 0; back < 4 && id == -1; ++back)
      for (int k = 0; k < p.leads && id == -1; ++k) {
        const Pad& from = fPad[(size_t)fLeads[(size_t)(p.leads0 + k)]];
        if (back >= from.voices) continue;
        const Voice& v = fVoice[(size_t)(from.voice0 + (voiceAt(from, x) - from.voice0 + from.voices - back) % from.voices)];
        std::array<std::pair<float, int>, 16> o;
        const int all = std::min(v.varies, 16);
        if (!all) continue;
        for (int i = 0; i < all; ++i) {
          const Vary& y = fVary[(size_t)(v.vary0 + i)];
          const int at = bias ? bias->varyAt(y.id) : -1;
          o[(size_t)i] = {y.amount - (at >= 0 ? .3f * bias->like[(size_t)at].load(std::memory_order_relaxed) : 0), y.id};
        }
        std::sort(o.begin(), o.begin() + all);
        const int w = std::max(1, all - (int)std::lround(std::fabs(reach - .5f) * 2 * (float)(all - 1))), first = reach > .5f ? all - w : 0;
        for (int i = 0; i < w && id == -1; ++i)
          if (const int c = o[(size_t)(first + (turn + i) % w)].second; is(c)) id = c;
      }
    for (int back = 0; back < 4 && id == -1; ++back)  // nothing made for these sounds: the song's own
      for (int k = 0; k < p.leads && id == -1; ++k) {
        const Pad& from = fPad[(size_t)fLeads[(size_t)(p.leads0 + k)]];
        if (back >= from.voices) continue;
        if (const int c = -2 - fVoice[(size_t)(from.voice0 + (voiceAt(from, x) - from.voice0 + from.voices - back) % from.voices)].slice; is(c)) id = c;
      }
    if (id == -1) id = -2 - baseOf(p);
    if (q == pad) return play(id);
    if (n < PADS) used[(size_t)n++] = id;
  }
  return {base, -1, 0};
}

Plays Table::hit(int pad, double beat, float you, float reach, int open, const Bias* bias) {
  Plays out;
  if (pad < 0 || pad >= PADS || !std::isfinite(beat)) return out;
  if (pad == fHome) { out.kind = Plays::Home; return out; }
  const Pad& p = fPad[(size_t)pad];
  const double x = wrap(beat, fLen);
  const long long round = (long long)std::floor(beat / fLen);
  if (p.n) {
    const auto b = fEvents.begin() + p.first, end = b + p.n;
    auto it = std::lower_bound(b, end, x, [](const Event& e, double t) { return e.at < t; });
    for (int k = 0; k < 2; ++k) {  // the one ahead, the one behind
      Event* e;
      double d;  // how late the hit is
      long long r = round;
      if (k == 0) { const bool over = it == end; e = over ? &*b : &*it; d = x - e->at - (over ? fLen : 0); r += over; if (-d > e->early) continue; }
      else { const bool under = it == b; e = under ? &*(end - 1) : &*std::prev(it); d = x - e->at + (under ? fLen : 0); r -= under; if (d > e->late) continue; }
      if (e->round == r) continue;  // it has sounded in this round: again is a variation
      e->round = r;
      const double wait = std::max(0., -d) * std::clamp((double)you, 0., 1.);
      out.kind = Plays::Song;
      out.room = std::min(e->early, e->late);  // the same both ways: else early hits count less than late ones, and the song drags
      out.sure = p.sure;
      out.place = (double)r * fLen + e->at;
      for (int i = 0; i < e->n && out.n < Plays::MAX; ++i) out.play[(size_t)out.n++] = {fRun[(size_t)(e->first + i)].slice, -1, wait + fRun[(size_t)(e->first + i)].after};
      return out;
    }
  }
  if (p.lead >= 0 ? p.ring > open : !p.voices) return out;
  out.kind = Plays::Variation;
  out.n = 1;
  if (p.lead >= 0) { out.play[0] = variation(pad, x, round, reach, open, bias, out.base); return out; }
  // its own pad at another moment: the song's own sound, unless a very close one is there
  const Voice& v = fVoice[(size_t)voiceAt(p, x)];
  out.play[0] = {v.slice, -1, 0};
  const float want = std::max(0.f, 2 * reach - 1);
  float best = .1f;
  for (int i = 0; i < v.varies; ++i)
    if (const Vary& q = fVary[(size_t)(v.vary0 + i)]; std::fabs(q.amount - want) < best) best = std::fabs(q.amount - want), out.play[0].vary = q.id;
  return out;
}

}  // namespace fn::perform
