// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Grow (see grow.h).
#include "perform/grow.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace fn::perform::grow {
namespace {

constexpr double kEps = 1e-4;

struct Dice {  // the same numbers on every computer (std's distributions are not)
  uint32_t x;
  explicit Dice(uint32_t seed) : x(seed * 2654435761u + 0x9e3779b9u) { if (!x) x = 1; }
  uint32_t next() { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
  double u() { return (next() >> 8) / 16777216.0; }
  double d() { return u() * 2 - 1; }
  bool chance(double p) { return u() < p; }
  int below(int n) { return n > 0 ? (int)(next() % (uint32_t)n) : 0; }
};

bool inKey(const Clip& c, int p) { return (c.mask >> (((p % 12) + 12) % 12)) & 1; }
// the key's notes and what the clip itself plays (a blue note stays allowed)
bool allowed(const Clip& c, int p) {
  if (inKey(c, p)) return true;
  for (auto& n : c.notes) if (n.p % 12 == p % 12) return true;
  return false;
}
int step(const Clip& c, int p, int by) {  // `by` notes of the key up or down
  const int dir = by > 0 ? 1 : -1;
  for (int left = std::abs(by), q = p + dir; q >= 0 && q <= 127; q += dir)
    if (inKey(c, q) && --left == 0) return q;
  return p;
}
double inBar(const Clip& c, double s) { const double r = std::fmod(s, c.bar); return r < 0 ? r + c.bar : r; }
bool onBeat(double s) { return std::fabs(s - std::round(s)) < .03; }
bool downbeat(const Clip& c, double s) { const double r = inBar(c, s); return r < .03 || c.bar - r < .03; }
int lowest(const std::vector<Note>& n) { int p = 127; for (auto& x : n) p = std::min(p, x.p); return p; }
bool tied(const Clip& c, double s) { return std::any_of(c.ties.begin(), c.ties.end(), [&](double t) { return std::fabs(t - s) < .05; }); }
// a note the variation never takes away: the first of a bar, of a kit the lowest drum wherever it is, of a bass one on a kick
bool anchor(const Clip& c, const Note& n, int kick) { return downbeat(c, n.s) || (c.drums && n.p == kick) || tied(c, n.s); }
std::vector<End> turns(const Clip& c) {
  if (!c.ends.empty()) return c.ends;
  return c.mid ? std::vector<End>() : std::vector<End>{{c.len, false}};
}
// how weak a place in the bar is, 0 = the middle of it .. 1.6 = between the eighths: what thinning takes first
double weak(const Clip& c, double s) {
  const double r = inBar(c, s);
  auto on = [&](double step) { return std::fabs(r - step * std::round(r / step)) < .03; };
  return on(c.bar / 2) ? 0 : on(1) ? .5 : on(.5) ? 1.1 : 1.6;
}
// how much a place in its phrase may change: the start least, the end most
double late(const Clip& c, double s) {
  double from = 0, to = c.len;
  for (const End& e : c.ends) {
    if (e.at > s + kEps) { to = e.at; break; }
    from = e.at;
  }
  const double x = to > from ? (s - from) / (to - from) : 0;
  return x < .5 ? .35 : x < .75 ? .8 : 1.35;
}
// a pitch for a note on a beat: one the clip itself puts on a beat of that bar, nearest to `want`
int chordTone(const Clip& c, double s, int want) {
  const int bar = (int)std::floor(s / c.bar + kEps);
  int best = -1;
  for (int pass = 0; pass < 2 && best < 0; ++pass)
    for (auto& n : c.notes) {
      if (!onBeat(n.s) || (pass == 0 && (int)std::floor(n.s / c.bar + kEps) != bar)) continue;
      for (int oct = -12; oct <= 12; oct += 12) {
        const int p = n.p + oct;
        if (p >= 0 && p <= 127 && (best < 0 || std::abs(p - want) < std::abs(best - want))) best = p;
      }
    }
  return best < 0 ? want : best;
}
void tidy(const Clip& c, std::vector<Note>& n) {  // inside the clip, and no pitch sounds twice at once
  for (auto& x : n) {
    x.s = std::clamp(x.s, 0.0, std::max(0.0, c.len - .02));
    x.l = std::clamp(x.l, .02, std::max(.02, c.len - x.s));
    x.v = std::clamp(x.v, .05f, 1.f);
    x.p = std::clamp(x.p, 0, 127);
  }
  std::stable_sort(n.begin(), n.end(), [](const Note& a, const Note& b) { return a.p != b.p ? a.p < b.p : a.s < b.s; });
  std::vector<Note> out;
  for (auto& x : n) {
    if (!out.empty() && out.back().p == x.p) {
      if (x.s - out.back().s < .02) continue;
      out.back().l = std::min(out.back().l, x.s - out.back().s);
    }
    out.push_back(x);
  }
  std::stable_sort(out.begin(), out.end(), [](const Note& a, const Note& b) { return a.s != b.s ? a.s < b.s : a.p < b.p; });
  n = std::move(out);
}

void near(const Clip& c, std::vector<Note>& n, double a, const Steer& s, Dice& r) {
  const int kick = lowest(c.notes);
  const size_t had = n.size();
  for (size_t i = 0; i < had; ++i) {
    if (!r.chance((.25 + .6 * a) * late(c, n[i].s))) continue;
    const bool anchored = anchor(c, n[i], kick);
    n[i].v += (float)(r.d() * (.08 + .22 * a));
    if (!s.keepRhythm && !c.drums && r.chance(.5)) n[i].l *= r.chance(.5) ? .6 : 1.3;
    if (!anchored && !s.keepRhythm && !s.live) n[i].s += r.d() * .04 * s.loose;  // around its own feel, not onto the grid
    if (!s.keepRhythm && !s.live && n[i].s >= .25 && r.chance(.12 * a)) {        // a ghost just before
      Note g = n[i];
      g.s -= .25, g.l = .12, g.v = n[i].v * .45f;
      n.push_back(g);
    }
  }
}

void less(const Clip& c, std::vector<Note>& n, double a, Dice& r) {
  const int kick = lowest(c.notes);
  std::vector<std::pair<double, size_t>> out;  // the higher, the sooner it goes
  for (size_t i = 0; i < n.size(); ++i)
    if (!anchor(c, n[i], kick)) out.push_back({weak(c, n[i].s) + late(c, n[i].s) + (1 - n[i].v) + r.u() * .6, i});
  std::sort(out.begin(), out.end(), [](auto& x, auto& y) { return x.first > y.first; });
  size_t drop = std::min(out.size(), (size_t)std::ceil((double)out.size() * (.1 + .6 * a)));
  std::vector<char> gone(n.size(), 0);
  for (size_t i = 0; i < drop; ++i) gone[out[i].second] = 1;
  std::vector<Note> keep;
  for (size_t i = 0; i < n.size(); ++i) if (!gone[i]) keep.push_back(n[i]);
  n = std::move(keep);
}

// each phrase keeps its start and its end answers it. Where a phrase or a section really ends, a kit fills (more at a section)
void answer(const Clip& c, std::vector<Note>& n, double a, const Steer& s, Dice& r) {
  const int by = (r.chance(.5) ? 1 : -1) * (1 + r.below(1 + (int)std::lround(2 * a)));
  std::vector<End> spans = turns(c);
  const size_t real = spans.size();
  if (spans.empty() || spans.back().at < c.len - kEps) spans.push_back({c.len, false});  // what follows the last end
  const size_t had = n.size();
  double start = 0;
  for (size_t k = 0; k < spans.size(); ++k) {
    const double end = spans[k].at, from = start + (end - start) * (a > .6 ? .5 : .75);
    start = end;
    size_t last = had;
    for (size_t i = 0; i < had; ++i) {
      if (n[i].s < from - kEps || n[i].s >= end - kEps) continue;
      if (last == had || n[i].s > n[last].s) last = i;
      if (c.drums) { if (!downbeat(c, n[i].s)) n[i].v = std::clamp(n[i].v + (float)(r.d() * .3 * (.4 + a)), .05f, 1.f); continue; }
      if (s.keepNotes) continue;
      n[i].p = onBeat(n[i].s) ? chordTone(c, n[i].s, step(c, n[i].p, by)) : step(c, n[i].p, by);
    }
    if (last == had) continue;
    if (!c.drums && !s.keepNotes) {  // it comes home: the nearest root
      int best = n[last].p, far = 99;
      for (int p = std::max(0, n[last].p - 7); p <= std::min(127, n[last].p + 7); ++p)
        if (p % 12 == c.root && std::abs(p - n[last].p) < far) best = p, far = std::abs(p - n[last].p);
      n[last].p = best;
    } else if (c.drums && k < real && !s.keepRhythm && !s.live) {  // a fill: the clip's strongest drum over the kick
      const int kick = lowest(c.notes);
      Note hit = n[last];
      float best = -1;
      for (auto& x : c.notes) if (x.p != kick && x.v > best) best = x.v, hit = x;
      for (int j = 1; j <= (spans[k].section ? 4 : a > .6 ? 3 : 2); ++j) {
        Note g = hit;
        g.s = end - .25 * j, g.l = .2, g.v = hit.v * (1 - .15f * (float)(j - 1));
        if (std::none_of(n.begin(), n.end(), [&](const Note& x) { return x.p == g.p && std::fabs(x.s - g.s) < .05; })) n.push_back(g);
      }
    }
  }
}

void rhythm(const Clip& c, std::vector<Note>& n, double a, const Steer& s, Dice& r) {
  if (s.keepRhythm) return;
  const int kick = lowest(c.notes);
  const size_t had = n.size();
  for (size_t i = 0; i < had; ++i) {
    if (anchor(c, n[i], kick) || !r.chance((.1 + .5 * a) * late(c, n[i].s))) continue;
    const double how = r.u();
    if (how < .45) {  // pushed or pulled a sixteenth; a bass line would rather land on a kick nearby
      double to = n[i].s + (r.chance(.5) ? .25 : -.25);
      for (double t : c.ties)
        if (std::fabs(t - n[i].s) < .8 && std::none_of(n.begin(), n.end(), [&](const Note& x) { return std::fabs(x.s - t) < .05; })) { to = t; break; }
      n[i].s = to;
    }
    else if (how < .8 && !s.live && n[i].l >= .2) {                   // twice as fast, the second softer
      Note g = n[i];
      n[i].l *= .5;
      g.l = n[i].l, g.s += n[i].l, g.v *= .7f;
      n.push_back(g);
    } else if (!s.live && n[i].s + .5 < c.len) {                      // an echo of it half a beat on
      Note g = n[i];
      g.s += .5, g.l = std::min(g.l, .25), g.v *= .55f;
      n.push_back(g);
    }
  }
}

void melody(const Clip& c, std::vector<Note>& n, double a, const Steer& s, Dice& r) {
  if (c.drums) {  // a kit has no melody: accents move, and the higher drums swap among those the clip plays
    const int kick = lowest(c.notes);
    std::vector<int> high;
    for (auto& x : c.notes) if (x.p != kick && x.p > 39 && std::find(high.begin(), high.end(), x.p) == high.end()) high.push_back(x.p);
    for (auto& x : n) {
      if (x.p == kick || downbeat(c, x.s) || !r.chance((.15 + .5 * a) * late(c, x.s))) continue;
      if (x.p > 39 && high.size() > 1 && !s.keepNotes) x.p = high[(size_t)r.below((int)high.size())];
      else x.v = x.v > .6f ? x.v * .6f : std::min(1.f, x.v * 1.4f);
    }
    return;
  }
  if (s.keepNotes) return;
  for (auto& x : n) {
    if (downbeat(c, x.s) || !r.chance((.15 + .55 * a) * late(c, x.s))) continue;
    int p = step(c, x.p, (r.chance(.5) ? 1 : -1) * (1 + (a > .5 && r.chance(.4))));
    if (!s.live && a > .65 && r.chance(.15)) p = x.p + (x.p > 60 ? -12 : 12);
    x.p = onBeat(x.s) ? chordTone(c, x.s, p) : p;
  }
}

// rhythm of another of your clips, this clip's pitches in their order, from the end backwards as far as `a` says
void yours(const Clip& c, std::vector<Note>& n, double a, const Steer& s, const std::vector<Other>& others, Dice& r) {
  if (s.keepRhythm || others.empty() || n.empty()) return;
  const Other& o = others[(size_t)r.below((int)others.size())];
  if (o.onsets.empty() || o.len <= kEps) return;
  const double from = std::floor(c.len * (1 - std::clamp(a, .25, 1.0)) / c.bar) * c.bar;
  std::vector<Note> keep, moved;
  for (auto& x : n) (x.s < from - kEps || downbeat(c, x.s) || tied(c, x.s) ? keep : moved).push_back(x);
  if (moved.empty()) return;
  std::vector<double> at;
  for (double base = 0; base < c.len - kEps; base += o.len)
    for (double x : o.onsets) {
      const double t = base + x;
      if (t >= from - kEps && t < c.len - kEps && !downbeat(c, t) && (at.empty() || t - at.back() > .1)) at.push_back(t);
    }
  if (at.empty()) return;
  if (s.live && at.size() > moved.size()) at.resize(moved.size());
  for (size_t i = 0; i < at.size(); ++i) {
    Note x = moved[i * moved.size() / at.size()];
    x.s = at[i];
    x.l = std::min(x.l, (i + 1 < at.size() ? at[i + 1] : c.len) - at[i]);
    keep.push_back(x);
  }
  n = std::move(keep);
}

void sound(const Clip& c, std::vector<float>& k, double a, const Steer& s, Dice& r) {
  if (s.keepSound || s.live) return;  // a knob known by its name only may do anything: Live leaves all of them
  for (size_t i = 0; i < k.size() && i < c.knobs.size(); ++i)
    if (c.knobs[i].role != Role::None && r.chance(.3 + .6 * a)) k[i] += (float)(r.d() * (.06 + .3 * a));
}

// the dials Busy, Bright and Space, on top of any grower
void steered(const Clip& c, Child& v, const Steer& s, Dice& r) {
  if (!s.keepRhythm && s.busy < .45f) less(c, v.notes, (.45 - s.busy) * 1.6, r);
  if (!s.keepRhythm && s.busy > .55f && !s.live) {
    const size_t had = v.notes.size();
    for (size_t i = 0; i < had; ++i) {
      if (!r.chance((s.busy - .55) * 1.5)) continue;
      Note g = v.notes[i];
      g.s += .25, g.l = std::min(g.l, .2), g.v *= .5f;
      if (g.s < c.len - .1) v.notes.push_back(g);
    }
  }
  if (s.keepSound) return;
  for (size_t i = 0; i < v.knobs.size() && i < c.knobs.size(); ++i) {
    const Role q = c.knobs[i].role;
    const float by = q == Role::Tone ? (s.bright - .5f) * .5f : q == Role::Space ? (s.space - .5f) * .6f : 0.f;
    v.knobs[i] += by;
  }
}

// a note Grow gave a new pitch or place, on a beat, goes to the chord that sounds there. Your own notes are left as you wrote them
void fit(const Clip& c, std::vector<Note>& n) {
  if (c.drums || c.harmony.empty()) return;
  for (auto& x : n) {
    if (!onBeat(x.s)) continue;
    if (std::any_of(c.notes.begin(), c.notes.end(), [&](const Note& a) { return a.p == x.p && std::fabs(a.s - x.s) < .05; })) continue;
    unsigned mask = 0;
    for (const Chord& h : c.harmony)
      if (x.s >= h.from - kEps && x.s < h.to - kEps) { mask = h.mask; break; }
    if (!mask) continue;
    auto good = [&](int p) { return p >= 0 && p <= 127 && ((mask >> (p % 12)) & 1) && allowed(c, p); };
    for (int d = 0; d <= 6; ++d) {
      if (good(x.p - d)) { x.p -= d; break; }
      if (good(x.p + d)) { x.p += d; break; }
    }
  }
}

// Identity: the notes that carry the clip (first of a bar, on a beat, accented, a pitch that comes back) come back if they went
void keepSelf(const Clip& c, std::vector<Note>& n, float identity) {
  std::vector<std::pair<double, size_t>> rank;
  for (size_t i = 0; i < c.notes.size(); ++i) {
    const Note& a = c.notes[i];
    double often = 0;
    for (auto& b : c.notes) often += b.p == a.p;
    rank.push_back({(downbeat(c, a.s) ? 2 : 0) + (tied(c, a.s) ? 1.5 : 0) + (onBeat(a.s) ? 1 : 0) + a.v + often / (double)c.notes.size(), i});
  }
  std::stable_sort(rank.begin(), rank.end(), [](auto& x, auto& y) { return x.first > y.first; });
  const size_t held = (size_t)std::lround((double)rank.size() * std::clamp(identity, 0.f, 1.f) * .7);
  for (size_t k = 0; k < held; ++k) {
    const Note& a = c.notes[rank[k].second];
    if (std::any_of(n.begin(), n.end(), [&](const Note& x) { return x.p == a.p && std::fabs(x.s - a.s) < .05; })) continue;
    n.erase(std::remove_if(n.begin(), n.end(), [&](const Note& x) { return std::fabs(x.s - a.s) < .05 && (!c.drums || x.p == a.p); }), n.end());
    n.push_back(a);
  }
}

bool equal(const Child& a, const Child& b) {
  if (a.notes.size() != b.notes.size() || a.knobs.size() != b.knobs.size()) return false;
  for (size_t i = 0; i < a.notes.size(); ++i) {
    const Note &x = a.notes[i], &y = b.notes[i];
    if (x.p != y.p || std::fabs(x.s - y.s) > 1e-3 || std::fabs(x.l - y.l) > 1e-3 || std::fabs(x.v - y.v) > 1e-2) return false;
  }
  for (size_t i = 0; i < a.knobs.size(); ++i) if (std::fabs(a.knobs[i] - b.knobs[i]) > 1e-3) return false;
  return true;
}

// brings a Live variation inside what safe() asks for
void tame(const Clip& c, Child& v) {
  float loudest = 0;
  for (auto& n : c.notes) loudest = std::max(loudest, n.v);
  for (auto& n : v.notes) n.v = std::min(n.v, loudest);
  if (v.notes.size() > c.notes.size()) v.notes.resize(c.notes.size());
  const int kick = lowest(c.notes);
  for (auto& a : c.notes) {
    if (!anchor(c, a, kick)) continue;
    const bool there = std::any_of(v.notes.begin(), v.notes.end(), [&](const Note& n) { return std::fabs(n.s - a.s) < .05 && (c.drums ? n.p == a.p : n.p % 12 == a.p % 12); });
    if (there) continue;
    v.notes.erase(std::remove_if(v.notes.begin(), v.notes.end(), [&](const Note& n) { return std::fabs(n.s - a.s) < .05 && (!c.drums || n.p == a.p); }), v.notes.end());
    v.notes.push_back(a);
  }
  for (size_t i = 0; i < v.knobs.size() && i < c.knobs.size(); ++i) v.knobs[i] = c.knobs[i].v;
  tidy(c, v.notes);
}

}  // namespace

Role roleOf(const std::string& name) {
  std::string l;
  for (char ch : name) l += (char)std::tolower((unsigned char)ch);
  auto has = [&](const char* p) { return l.find(p) != std::string::npos; };
  // what can get loud, scream or go out of tune is never moved
  for (const char* no : {"res", "feed", "regen", "drive", "gain", "volume", "level", "output", "pitch", "tune", "semi", "oct", "thresh", "voices", "pan", "key", "root", "note"})
    if (has(no)) return Role::None;
  if (has("cutoff") || has("tone") || has("bright") || has("colour") || has("color") || has("timbre") || has("damp") || has("high cut") || has("low pass")) return Role::Tone;
  if (has("reverb") || has("room") || has("size") || has("send") || has("echo") || has("delay mix") || has("wet") || has("width")) return Role::Space;
  if (has("decay") || has("release") || has("attack") || has("sustain")) return Role::Length;
  if (has("depth") || has("amount") || has("wobble") || has("drift")) return Role::Move;
  return Role::None;
}

const char* name(Grower g) {
  static const char* const n[kGrowers] = {"Near", "Less", "Answer", "Rhythm", "Melody", "Sound", "Yours", "Wild"};
  return n[(size_t)g % kGrowers];
}

Child same(const Clip& c) {
  Child v;
  v.notes = c.notes;
  for (auto& k : c.knobs) v.knobs.push_back(k.v);
  v.ok = true;
  return v;
}

Child grow(const Clip& c, Grower g, int row, const Steer& s, const std::vector<Other>& others, uint32_t seed) {
  Child v = same(c);
  v.ok = false;
  if (c.notes.empty() || (s.live && g == Grower::Wild)) return v;
  const double a = std::clamp((row + 1) / (double)kSteps * (.35 + 1.3 * s.howFar * .65), .05, 1.0) * (s.live ? .45 : 1);
  Child was = same(c);
  tidy(c, was.notes);
  for (int again = 0; again < 6; ++again) {
    Dice r(seed + (uint32_t)g * 1009u + (uint32_t)row * 131u + (uint32_t)again * 7919u);
    v = was;
    switch (g) {
      case Grower::Near: near(c, v.notes, a, s, r); break;
      case Grower::Less: if (!s.keepRhythm) less(c, v.notes, a, r); break;
      case Grower::Answer: answer(c, v.notes, a, s, r); break;
      case Grower::Rhythm: rhythm(c, v.notes, a, s, r); break;
      case Grower::Melody: melody(c, v.notes, a, s, r); break;
      case Grower::Sound: sound(c, v.knobs, a, s, r); break;
      case Grower::Yours: yours(c, v.notes, a, s, others, r); break;
      case Grower::Wild:
        rhythm(c, v.notes, a, s, r);
        melody(c, v.notes, a, s, r);
        answer(c, v.notes, a, s, r);
        sound(c, v.knobs, a, s, r);
        break;
    }
    // Less takes notes away on purpose and a thinner Busy too: Identity gives back less of those
    if (g != Grower::Sound) keepSelf(c, v.notes, g == Grower::Less || s.busy < .45f ? s.identity * .35f : s.identity);
    steered(c, v, s, r);
    if (!s.keepNotes) fit(c, v.notes);
    for (auto& k : v.knobs) k = std::clamp(k, 0.f, 1.f);
    tidy(c, v.notes);
    if (s.live) tame(c, v);
    v.ok = !equal(v, was) && !v.notes.empty() && (!s.live || safe(c, v));
    if (v.ok) break;
  }
  return v;
}

bool safe(const Clip& c, const Child& v) {
  float loudest = 0;
  for (auto& n : c.notes) loudest = std::max(loudest, n.v);
  if (v.notes.size() > c.notes.size() || v.knobs.size() != c.knobs.size()) return false;
  for (auto& n : v.notes)
    if (!allowed(c, n.p) || n.v > loudest + 1e-4f || n.s < -kEps || n.s + n.l > c.len + kEps) return false;
  const int kick = lowest(c.notes);
  for (auto& a : c.notes)
    if (anchor(c, a, kick) && std::none_of(v.notes.begin(), v.notes.end(), [&](const Note& n) { return std::fabs(n.s - a.s) < .05 && (c.drums ? n.p == a.p : n.p % 12 == a.p % 12); }))
      return false;
  for (size_t i = 0; i < v.knobs.size(); ++i)
    if (std::fabs(v.knobs[i] - c.knobs[i].v) > 1e-4f) return false;
  return true;
}

Bank bank(const Clip& origin, const Child& from, const Steer& s, const std::vector<Other>& others, uint32_t seed) {
  Clip c = origin;
  if (!from.notes.empty() && !s.live) {  // Live grows from the clip as it was, so that it can't drift
    c.notes = from.notes;
    for (size_t i = 0; i < c.knobs.size() && i < from.knobs.size(); ++i) c.knobs[i].v = from.knobs[i];
  }
  Bank b;
  for (int row = 0; row < kSteps; ++row)
    for (int g = 0; g < kGrowers; ++g) b.cell[(size_t)(row * kGrowers + g)] = grow(c, (Grower)g, row, s, others, seed);
  return b;
}

const char* name(DropMove m) {
  static const char* const n[kDropMoves] = {"Echo", "Returns", "Thinner", "Goes On"};
  return n[(size_t)m % kDropMoves];
}

Child drop(const Clip& c, DropMove m, int row, bool live) {
  Child v = same(c);
  v.ok = false;
  if (c.notes.empty() || row < 0 || row >= (live ? kLiveDropRows : kSteps)) return v;
  Child was = same(c);
  tidy(c, was.notes);
  const double e = c.ends.empty() ? c.len : c.ends.front().at;
  const double sizes[kSteps] = {1, 2, c.bar, c.bar * 1.5, c.bar * 2, c.bar * 3, c.bar * 4};
  const double t = sizes[row], from = e - t;
  if (from < 1 - kEps || (row > 2 && t <= sizes[row - 1] + kEps)) return v;
  std::vector<Note> out, tail;
  for (const Note& x : was.notes) (x.s >= from - kEps && x.s < e - kEps ? tail : out).push_back(x);
  switch (m) {
    case DropMove::Echo:
    case DropMove::GoesOn: {  // what leads up to it comes again: one beat fading, or (GoesOn) a whole bar as it was
      const double unit = m == DropMove::GoesOn && t >= c.bar - kEps && from >= c.bar - kEps ? c.bar : 1;
      std::vector<Note> src;
      for (const Note& x : was.notes) if (x.s >= from - unit - kEps && x.s < from - kEps) src.push_back(x);
      if (src.empty()) return v;
      float level = 1;
      for (int k = 0; from + k * unit < e - kEps; ++k) {
        if (m == DropMove::Echo) level *= .7f;
        for (Note x : src) {
          x.s += unit * (k + 1);
          x.v *= level;
          if (x.s >= e - kEps) continue;
          x.l = std::min(x.l, e - x.s);
          out.push_back(x);
        }
      }
      break;
    }
    case DropMove::Returns:  // it drops out, and is back where the clip goes on
      for (Note& x : out) if (x.s < from && x.s + x.l > from) x.l = from - x.s;
      break;
    case DropMove::Thinner:
      for (Note x : tail) {
        if (std::fabs(x.s * 2 - std::round(x.s * 2)) > .02) continue;
        x.v *= .7f;
        out.push_back(x);
      }
      break;
  }
  tidy(c, out);
  v.notes = std::move(out);
  v.ok = !equal(v, was) && !v.notes.empty();
  return v;
}

Bank drops(const Clip& origin, const Child& from, const Steer& s) {
  Clip c = origin;
  if (!from.notes.empty() && !s.live) {
    c.notes = from.notes;
    for (size_t i = 0; i < c.knobs.size() && i < from.knobs.size(); ++i) c.knobs[i].v = from.knobs[i];
  }
  Bank b;
  for (int row = 0; row < kSteps; ++row)
    for (int m = 0; m < kDropMoves; ++m) b.cell[(size_t)(row * kGrowers + m)] = drop(c, (DropMove)m, row, s.live);
  return b;
}

}  // namespace fn::perform::grow
