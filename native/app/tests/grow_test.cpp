// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Grow (perform/grow.h): what every variation keeps to, above all in Live.
#include <cmath>
#include <cstdio>
#include <random>

#include "perform/grow.h"

using namespace fn::perform::grow;

static int fails = 0, checks = 0;
static void check(bool ok, const char* what) {
  ++checks;
  if (!ok) { ++fails; std::printf("FAIL %s\n", what); }
}

static Clip lead() {
  Clip c;
  c.len = 8;
  c.root = 9;  // A minor
  c.mask = 1u << 9 | 1u << 11 | 1u << 0 | 1u << 2 | 1u << 4 | 1u << 5 | 1u << 7;
  const int p[] = {57, 60, 64, 62, 60, 59, 57, 64, 69, 67, 64, 62, 60, 64, 59, 57};
  for (int i = 0; i < 16; ++i) c.notes.push_back({i * .5, .4, p[i], i % 2 ? .6f : .9f, ""});
  c.knobs = {{"a", roleOf("Cutoff"), .5f}, {"b", roleOf("Resonance"), .3f}, {"c", roleOf("Reverb Mix"), .2f}, {"d", roleOf("Decay"), .95f}};
  return c;
}
static Clip kit() {
  Clip c;
  c.len = 8, c.drums = true;
  for (int i = 0; i < 8; ++i) c.notes.push_back({i * 1.0, .2, 36, 1.f, ""});
  for (int i = 0; i < 16; ++i) c.notes.push_back({i * .5 + .25, .1, i % 4 == 3 ? 46 : 42, .6f, ""});
  c.notes.push_back({1, .2, 38, .9f, ""});
  c.notes.push_back({5, .2, 38, .9f, ""});
  return c;
}

static bool sameChild(const Child& a, const Child& b) {
  if (a.notes.size() != b.notes.size() || a.knobs != b.knobs) return false;
  for (size_t i = 0; i < a.notes.size(); ++i) if (a.notes[i].p != b.notes[i].p || a.notes[i].s != b.notes[i].s || a.notes[i].v != b.notes[i].v) return false;
  return true;
}
static bool tidyNotes(const Clip& c, const Child& v) {
  for (size_t i = 0; i < v.notes.size(); ++i) {
    const Note& a = v.notes[i];
    if (a.s < 0 || a.l <= 0 || a.s + a.l > c.len + 1e-6 || a.p < 0 || a.p > 127 || a.v <= 0 || a.v > 1) return false;
    for (size_t j = i + 1; j < v.notes.size(); ++j)
      if (v.notes[j].p == a.p && a.s + a.l > v.notes[j].s + 1e-6 && v.notes[j].s + v.notes[j].l > a.s + 1e-6) return false;
  }
  for (float k : v.knobs) if (k < 0 || k > 1) return false;
  return true;
}
static bool inKeyNotes(const Clip& c, const Child& v) {
  if (c.drums) return true;
  for (auto& n : v.notes) if (!((c.mask >> (n.p % 12)) & 1)) return false;
  return true;
}

int main() {
  check(roleOf("Resonance") == Role::None && roleOf("Feedback") == Role::None && roleOf("Output Level") == Role::None, "resonance, feedback and level are never moved");
  check(roleOf("Cutoff") == Role::Tone && roleOf("Reverb Mix") == Role::Space && roleOf("Decay") == Role::Length, "tone, space and length are found by name");

  for (const Clip& c : {lead(), kit()}) {
    const std::vector<Other> others = {{{0, .75, 1.5, 2.5, 3, 3.5}, 4}};
    Steer build;
    const Bank b = bank(c, same(c), build, others, 7), again = bank(c, same(c), build, others, 7);
    int offered = 0, distinct = 0;
    bool equal = true, clean = true, key = true;
    for (int i = 0; i < kGrowers * kSteps; ++i) {
      const Child& v = b.cell[(size_t)i];
      equal &= sameChild(v, again.cell[(size_t)i]);
      if (!v.ok) continue;
      ++offered;
      clean &= tidyNotes(c, v);
      key &= inKeyNotes(c, v);
      bool seen = false;
      for (int j = 0; j < i; ++j) seen |= b.cell[(size_t)j].ok && sameChild(v, b.cell[(size_t)j]);
      distinct += !seen;
    }
    check(equal, "the same clip, settings and seed give the same bank");
    check(clean, "Build: every note inside the clip, no pitch twice at once, knobs 0..1");
    check(key, "Build: every note in the key");
    const int can = c.knobs.empty() ? 49 : 56;  // without knobs the Sound column has nothing
    std::printf("%s: %d of %d offered, %d different\n", c.drums ? "kit" : "lead", offered, can, distinct);
    check(offered >= can * 9 / 10 && distinct >= offered * 3 / 4, "Build: the pads are full, and they differ");

    // Live, with every dial at its ends and many seeds: never anything safe() forbids
    std::mt19937 rng(11);
    std::uniform_real_distribution<float> u(0, 1);
    bool allSafe = true, liveKey = true, anchors = true, quiet = true;
    int live = 0;
    for (int run = 0; run < 150; ++run) {
      Steer s;
      s.live = true;
      s.howFar = u(rng), s.busy = u(rng), s.loose = u(rng), s.bright = u(rng), s.space = u(rng);
      const Bank l = bank(c, b.cell[(size_t)(run % 56)], s, others, (uint32_t)run);  // even when asked to grow from a Build variation
      for (const Child& v : l.cell) {
        if (!v.ok) continue;
        ++live;
        allSafe &= safe(c, v) && tidyNotes(c, v);
        liveKey &= inKeyNotes(c, v);
        quiet &= v.notes.size() <= c.notes.size();
        if (c.drums)
          for (int k = 0; k < 8; ++k) {
            bool there = false;
            for (auto& n : v.notes) there |= n.p == 36 && std::fabs(n.s - k) < .05;
            anchors &= there;
          }
        if (!c.knobs.empty()) anchors &= v.knobs[1] == c.knobs[1].v && std::fabs(v.knobs[0] - c.knobs[0].v) <= .0501f;
      }
      for (int row = 0; row < kSteps; ++row) allSafe &= !l.at((int)Grower::Wild, row).ok;
    }
    check(allSafe, "Live: every offered variation is safe, and Wild is off");
    check(liveKey, "Live: every note in the key");
    check(quiet, "Live: never more notes than the clip");
    check(anchors, "Live: the kick stays, resonance stays, cutoff moves a hair at most");
    check(live > 1000, "Live still offers variations");
  }
  // Identity: the more of it, the more of the clip's own notes are still there
  const Clip c = lead();
  auto kept = [&](float identity) {
    Steer s;
    s.identity = identity, s.howFar = 1;
    int n = 0;
    for (const Child& v : bank(c, same(c), s, {}, 3).cell)
      for (auto& a : c.notes)
        for (auto& x : v.notes) n += v.ok && x.p == a.p && std::fabs(x.s - a.s) < .05;
    return n;
  };
  check(kept(1) > kept(0) + 20, "Identity keeps the clip's own notes");
  const Clip none;
  check(!grow(none, Grower::Near, 0, {}, {}, 1).ok, "an empty clip offers nothing");
  {  // the song around it: a bass line stays with the kick, a kit fills where a phrase ends and not inside one
    Clip c = lead();
    for (auto& n : c.notes) n.p -= 12;
    c.ties = {.5, 2.5, 3.5, 6.5};
    bool held = true, safeLive = true;
    for (int seed = 1; seed <= 40; ++seed)
      for (bool live : {false, true}) {
        Steer s;
        s.live = live, s.howFar = 1, s.busy = seed % 2 ? .2f : .9f, s.identity = 0;
        const Bank b = bank(c, same(c), s, {{{0, .75, 1.5}, 2}}, (uint32_t)seed);
        for (auto& v : b.cell) {
          if (!v.ok) continue;
          if (live) safeLive &= safe(c, v);
          for (double t : c.ties) {
            bool there = false;
            for (auto& n : v.notes) there |= std::fabs(n.s - t) < .05;
            held &= there;
          }
        }
      }
    check(held, "every variation of a bass line keeps a note on each kick it had one on");
    check(safeLive, "and Live stays safe with it");

    Clip d = kit();
    auto lastBefore = [](const Child& v, double from, double to) { int n = 0; for (auto& x : v.notes) n += x.s >= from && x.s < to; return n; };
    Steer s;
    s.howFar = 1, s.identity = 0;
    d.ends = {{4, false}, {8, true}};
    const Child two = grow(d, Grower::Answer, kSteps - 1, s, {}, 3);
    d.ends.clear(), d.mid = true;
    const Child none = grow(d, Grower::Answer, kSteps - 1, s, {}, 3);
    const Child was = same(d);
    check(lastBefore(two, 3, 4) > lastBefore(was, 3, 4) && lastBefore(two, 7, 8) > lastBefore(was, 7, 8), "a kit fills before a phrase end and a section end");
    check(lastBefore(none, 7, 8) <= lastBefore(was, 7, 8), "no fill where the clip stops inside a phrase");
  }
  std::printf("%d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
