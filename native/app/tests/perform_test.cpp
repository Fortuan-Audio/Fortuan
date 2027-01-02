// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Push live performer: shapes on the pads, what each pad stands for, the exact replay, and the song that follows the player.
//   fortuan_native_perform_test [--songs N]      (exit 0 = every check passed)
// Songs and players here are made up; real playing is judged by ear.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <set>

#include "perform/follow_you.h"
#include "perform/links.h"
#include "perform/rehearse.h"
#include "perform/shapes.h"
#include "perform/deck.h"
#include "perform/stage.h"

using namespace fn::perform;

static int gBad = 0, gAll = 0;
static void ok(bool b, const std::string& what) { ++gAll; if (!b) ++gBad; std::printf("%s %s\n", b ? "ok  " : "FAIL", what.c_str()); }
static std::string num(double v, int d = 1) { char b[32]; std::snprintf(b, sizeof b, "%.*f", d, v); return b; }

// a picture of the pads, top row first
static std::vector<int> pads(std::vector<std::string> rows) {
  std::vector<int> p;
  const int h = (int)rows.size();
  for (int r = 0; r < h; ++r) for (int x = 0; x < (int)rows[(size_t)r].size(); ++x) if (rows[(size_t)r][(size_t)x] == '#') p.push_back((h - 1 - r) * 8 + x);
  return p;
}
static std::vector<Shape> sh(std::vector<std::string> rows) { return shapesOf(pads(std::move(rows)), 8, 8); }

static void shapes() {
  struct One { const char* what; std::vector<std::string> rows; Shape::Kind kind; const char* name; size_t holes; };
  const One all[] = {
      {"one pad", {"#"}, Shape::Dot, "One pad", 0},
      {"square", {"##", "##"}, Shape::Block, "Square 2 x 2", 0},
      {"long square", {"###", "###"}, Shape::Block, "Block 3 x 2", 0},
      {"row", {"####"}, Shape::Row, "Row of 4", 0},
      {"column", {"#", "#", "#"}, Shape::Column, "Column of 3", 0},
      {"diagonal", {"..#", ".#.", "#.."}, Shape::Diagonal, "Diagonal of 3", 6},
      {"ring", {"###", "#.#", "###"}, Shape::Ring, "Ring 3 x 3", 1},
      {"on, off, on", {"#.#.#"}, Shape::Stripes, "Stripes 5 x 1", 2},
      {"on, off, on, upwards", {"#", ".", "#", ".", "#", ".", "#"}, Shape::Stripes, "Stripes 1 x 7", 3},
      {"lines with gaps", {"#.#.#", "#.#.#"}, Shape::Stripes, "Stripes 5 x 2", 4},
      {"top, bottom, top", {"#.#.", ".#.#"}, Shape::Zigzag, "Zigzag of 4", 2},
      {"checkers", {"#.#", ".#.", "#.#"}, Shape::Checker, "Checkers 3 x 3", 4},
      {"corner", {"#..", "#..", "###"}, Shape::Corner, "Corner 3 x 3", 0},
      {"cross", {".#.", "###", ".#."}, Shape::Cross, "Cross 3 x 3", 0},
      {"any other", {"##.", ".##", "..#"}, Shape::Free, "Shape of 5", 0},
  };
  for (auto& o : all) {
    const auto s = sh(o.rows);
    const bool diag = o.kind == Shape::Diagonal;  // a line has nothing inside
    ok(s.size() == 1 && s[0].kind == o.kind && s[0].name() == o.name, std::string("shape: ") + o.what + (s.empty() ? "" : " = " + s[0].name()) + ", " + std::to_string(s.size()) + " found");
    if (!s.empty() && o.kind != Shape::Corner && o.kind != Shape::Free && !diag) ok(s[0].holes.size() == o.holes, std::string("free pads inside: ") + o.what + " " + std::to_string(s[0].holes.size()));
  }
  // Ilja's example: six in a block, four on the right
  auto s = sh({"......#.", "......#.", "###...#.", "###...#."});
  ok(s.size() == 2 && s[0].name() == "Block 3 x 2" && s[1].name() == "Column of 4", "six in a block and four beside it are two shapes");
  s = sh({"......#.", "........", "......#.", "........", "###...#.", "........", "###...#."});
  ok(s.size() == 3 && s.back().kind != Shape::Dot, "six pads and four with a pad between each");
  s = sh({"####.#", "####.#"});
  ok(s.size() == 2, "a block and a column one pad apart stay two shapes");
  // every shape is found wherever it stands, and no pad is lost or counted twice
  std::mt19937 r(1);
  int bad = 0;
  for (int k = 0; k < 20000; ++k) {
    std::vector<int> p;
    const double d = std::uniform_real_distribution<>(0, .8)(r);
    for (int i = 0; i < 64; ++i) if (std::uniform_real_distribution<>()(r) < d) p.push_back(i);
    std::vector<int> got;
    for (auto& x : shapesOf(p, 8, 8)) {
      got.insert(got.end(), x.pads.begin(), x.pads.end());
      for (int h : x.holes) bad += std::count(p.begin(), p.end(), h) > 0;
    }
    std::sort(got.begin(), got.end());
    bad += got != p;
  }
  ok(!bad, "20000 random pictures: every pad is in exactly one shape");
  // it keeps its number while it is drawn
  std::vector<Shape> was, now;
  int next = 1, first = 0;
  bool same = true;
  std::vector<int> grow;
  for (int p : {0, 1, 2, 8, 9, 10, 6, 14}) {
    grow.push_back(p);
    now = shapesOf(grow, 8, 8);
    keepIds(was, now, next);
    if (!first) first = now[0].id;
    same &= now[0].id == first;
    was = now;
  }
  ok(same && now.size() == 2 && now[1].id != first, "a shape keeps its number while it grows");
}

// ---- made-up songs and players
struct Rng { std::mt19937 g; double u() { return std::uniform_real_distribution<>()(g); } double n(double s) { return std::normal_distribution<>(0, s)(g); } int i(int n) { return (int)(g() % (unsigned)n); } };
struct Made { Section s; std::vector<int> voice; /* of each slice */ int voices = 0; };

static Made song(Rng& r, int bars, double bpm) {
  Made m;
  m.s.len = bars * 4; m.s.bpm = bpm;
  const double prob[6][4] = {{.95, .05, .15, .05}, {.03, .03, .06, .03}, {.6, .4, .9, .4}, {.2, .25, .2, .3}, {.05, .02, .05, .05}, {.05, .1, .1, .2}};
  int id = 100;
  auto put = [&](int step, int stem, int kind, int note, int voice) { m.s.slices.push_back({id++, stem, kind, note, step / 4., .25, 1}); m.voice.push_back(voice); };
  for (int k = 0; k < 6; ++k) {
    bool on[32];
    const double x = .6 + .7 * r.u();
    int n = 0;
    for (int i = 0; i < 32; ++i) n += on[i] = r.u() < prob[k][i % 4] * x || (k == 1 && i % 8 == 4);
    if (!n) on[r.i(32)] = true;
    for (int i = 0; i < bars * 16; ++i) if (on[i % 32]) put(i, 0, k, -1, k);
  }
  const int notes[4] = {41, 44, 46, 48};
  for (int t = 1; t < 3; ++t) {
    int at[32];
    for (int& a : at) a = r.u() < .35 ? r.i(4) : -1;
    for (int k = 0; k < 4; ++k) at[r.i(8) * 4 + k] = k;
    for (int i = 0; i < bars * 16; ++i) if (at[i % 32] >= 0) put(i, t, 6 + t, notes[at[i % 32]] + 12 * t, 6 + (t - 1) * 4 + at[i % 32]);
  }
  m.voices = 14;
  return m;
}
struct Player { std::map<int, int> pad; /* voice -> pad */ std::vector<Hit> hits; };
static Player player(Rng& r, const Made& m, int beats, double slop) {  // six drums in a block, four pads on the right for the bass or the lead
  Player p;
  int six[6] = {0, 1, 2, 8, 9, 10}, four[4] = {6, 14, 22, 30};
  std::shuffle(six, six + 6, r.g); std::shuffle(four, four + 4, r.g);
  const int mel = 6 + 4 * r.i(2);
  for (int i = 0; i < 6; ++i) p.pad[i] = six[i];
  for (int i = 0; i < 4; ++i) p.pad[mel + i] = four[i];
  const double sec = 60 / m.s.bpm, late = r.n(.02) * slop;
  for (int round = 0; round * m.s.len < beats; ++round)
    for (size_t i = 0; i < m.s.slices.size(); ++i) {
      const double at = round * m.s.len + m.s.slices[i].at;
      const auto k = p.pad.find(m.voice[i]);
      if (at >= beats || k == p.pad.end()) continue;
      if (r.u() > .06 * slop) p.hits.push_back({k->second, at + (late + r.n(.016) * slop) / sec, 1});
      if (r.u() < .05 * slop) p.hits.push_back({k->second, r.u() * beats, 1});
    }
  std::sort(p.hits.begin(), p.hits.end(), [](auto& a, auto& b) { return a.at < b.at; });
  return p;
}
static std::set<double> rhythm(const Made& m, int stem, int kind, int note, double beats) {
  std::set<double> s;
  for (auto& x : m.s.slices) if (x.at < beats && x.stem == stem && (kind < 0 || x.kind == kind) && (note < 0 || x.note == note)) s.insert(x.at);
  return s;
}

static void links(int songs) {
  std::printf("\npads that were hit and got the right sound, %d made-up songs each\n", songs);
  Rng r{std::mt19937(7)};
  const double need[2][3] = {{98, 99, 99}, {92, 95, 98}};
  double ms = 0, most = 0;
  int runs = 0;
  for (int slop = 1; slop <= 2; ++slop)
    for (int k = 0; k < 3; ++k) {
      const int bars = 2 << k;
      int right = 0, n = 0;
      for (int q = 0; q < songs; ++q) {
        const Made m = song(r, 4, 90 + r.i(70));
        const Player p = player(r, m, bars * 4, slop);
        const auto t0 = std::chrono::steady_clock::now();
        const Learned l = learn(m.s, p.hits, 8, 8);
        const double t = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        ms += t; most = std::max(most, t); ++runs;
        for (auto& [voice, pad] : p.pad) {
          const Link* a = l.of(pad);
          if (!a) continue;
          ++n;
          const Slice* w = nullptr;
          for (size_t i = 0; i < m.voice.size(); ++i) if (m.voice[i] == voice) { w = &m.s.slices[i]; break; }
          // two sounds with the very same rhythm can be told apart by nobody
          right += a->stem >= 0 && rhythm(m, a->stem, a->kind, a->note, bars * 4) == rhythm(m, w->stem, w->kind, w->note, bars * 4);
        }
      }
      const double pc = 100. * right / n;
      ok(pc >= need[slop - 1][k], std::string(slop == 1 ? "tight" : "loose") + ", " + std::to_string(bars) + " bars: " + num(pc) + " %");
    }
  std::printf("     learning takes %s ms, at most %s ms\n", num(ms / runs, 2).c_str(), num(most, 2).c_str());
}

static void replay(int songs) {
  std::printf("\nreplay\n");
  Rng r{std::mt19937(11)};
  int whole = 0, inPlace = 0, twice = 0, all = 0, sloppy = 0, sloppyAll = 0, nothing = 0;
  double wait = 0;
  for (int q = 0; q < songs; ++q) {
    const Made m = song(r, 4, 90 + r.i(70));
    const Player p = player(r, m, 32, 0);
    Table t(m.s, learn(m.s, p.hits, 8, 8), {}, 8, 8);
    // the same again: with what plays on by itself, every slice of the song once, at its own place
    std::map<int, int> heard;
    for (int id : t.backing()) heard[id] += 1;
    bool place = true;
    std::map<int, double> at;
    for (auto& s : m.s.slices) at[s.id] = s.at;
    for (auto& h : p.hits) {
      if (h.at >= m.s.len) break;
      const Plays y = t.hit(h.pad, h.at);
      for (int i = 0; i < y.n; ++i) ++heard[y.play[(size_t)i].slice], place &= std::fabs(h.at + y.play[(size_t)i].after - at[y.play[(size_t)i].slice]) < 1e-9;
    }
    bool once = heard.size() == m.s.slices.size();
    for (auto& [id, n] : heard) once &= n == 1;
    whole += once; inPlace += place; ++all;
    // a human plays it again: early hits wait when the player is pulled to the song
    const Player h = player(r, m, 32, 1);
    Table t2(m.s, learn(m.s, h.hits, 8, 8), {}, 8, 8);
    for (auto x : h.hits) {
      const Plays y = t2.hit(x.pad, x.at, 1);
      ++sloppyAll;
      sloppy += y.kind == Plays::Song;
      nothing += y.kind == Plays::Nothing;
      if (y.kind == Plays::Song && x.at < y.place) wait = std::max(wait, std::fabs(x.at + y.play[0].after - y.place));
    }
    twice += t.hit(p.hits[0].pad, 32 + p.hits[0].at).kind == Plays::Song && t.hit(p.hits[0].pad, 32 + p.hits[0].at).kind == Plays::Variation;
  }
  ok(whole == all, "the same pads again: every slice sounds exactly once in " + std::to_string(whole) + " of " + std::to_string(all) + " songs");
  ok(inPlace == all, "and at its own place in " + std::to_string(inPlace));
  ok(twice == all, "a pad hit twice for one moment gives a variation the second time");
  ok(sloppy > .93 * sloppyAll, "played by a human: " + num(100. * sloppy / sloppyAll) + " % of the hits are the song, the rest variations");
  ok(!nothing, "no hit on a linked pad is silent");
  ok(wait < 1e-9, "fully pulled to the song, an early hit sounds at its place");

  // free pads: variations, always of a sound the song has at that place
  const Made m = song(r, 4, 120);
  const Player p = player(r, m, 32, 1);
  const Learned l = learn(m.s, p.hits, 8, 8);
  std::vector<Vary> v;
  for (auto& s : m.s.slices) for (int k = 0; k < 3; ++k) v.push_back({s.id * 10 + k, s.id, .2f + .3f * (float)k});
  Table t(m.s, l, v, 8, 8);
  int led = 0, bad = 0;
  for (int pad = 0; pad < 64; ++pad) {
    if (t.leads(pad) < 0) continue;
    ++led;
    for (double b = 0; b < 16; b += .37) { const Plays y = t.hit(pad, b); bad += y.kind != Plays::Variation || y.play[0].vary / 10 != y.play[0].slice; }
  }
  ok(led >= 10 && !bad, std::to_string(led) + " free pads beside the shapes play variations");
  int none = 0, far = 0, wrong = 0, known = 0;
  float near = 0, most = 0;
  for (int pad = 0; pad < 64; ++pad) known += l.of(pad) != nullptr;
  const auto free = freePads(l, 8, 8);
  for (auto& f : free) {
    none += t.hit(f.pad, 3.3, 0, .5f, f.ring - 1).kind != Plays::Nothing;
    wrong += t.hit(f.pad, 3.3, 0, .5f, f.ring).kind != Plays::Variation;
    far = std::max(far, f.ring);
    if (f.ring == 1) near = std::max(near, f.amount); else most = std::max(most, f.amount);
  }
  ok((int)free.size() + known == 63 && t.hit(t.home(), 3.3).kind == Plays::Home && !none && !wrong && far > 1, "every other pad but Home has a variation, silent until its ring opens (" + std::to_string(far) + " rings)");
  ok(most > near, "further away is further from the song");
  {  // what is free at one moment is all different, and the next round brings the next
    int twins = 0, stale = 0, moments = 0;
    for (float reach : {0.f, .5f, 1.f})
      for (int b = 0; b < 16; ++b, ++moments) {
        std::set<std::pair<int, int>> had;
        for (auto& f : free) {
          const auto x = t.hit(f.pad, b + .3, 0, reach).play[0], y = t.hit(f.pad, 16 + b + .3, 0, reach).play[0];
          twins += !had.insert({x.slice, x.vary}).second;
          if (f.ring == 1 && reach == .5f) stale += x.slice == y.slice && x.vary == y.vary;
        }
      }
    ok(!twins, std::to_string(free.size()) + " free pads at " + std::to_string(moments) + " moments: all different (" + std::to_string(twins) + " twins)");
    ok(!stale, "and in the next round another variation (" + std::to_string(stale) + " the same)");
  }
  const auto t0 = std::chrono::steady_clock::now();
  int sum = 0;
  for (int i = 0; i < 1000000; ++i) sum += t.hit(i % 64, i * .013, .5f).n;
  const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / 1e6;
  ok(ns < 100000, "a hit is looked up in " + num(ns, 0) + " ns" + (sum ? "" : "?"));
  ok(learn(m.s, {}, 8, 8).links.empty() && Table(Section{}, Learned{}, {}, 8, 8).hit(3, 1).kind == Plays::Nothing, "nothing played, nothing linked");
}

// a player whose speed goes along `bpm(beat)`, with a hit on each eighth; the song follows. Returns ms between the song and the finger
struct Run { double typical = 0, worst = 0, wobble = 0, end = 0, lag = 0; };
static Run follow(const std::function<double(double)>& bpm, float f, double jitter, unsigned seed, double beats = 64, double from = 8, double nominal = 124) {
  Rng r{std::mt19937(seed)};
  FollowYou y;
  y.start(0, nominal); y.fader(f);
  const double dt = 128 / 48000.;
  double mine = 0, next = .5, nextAt = .5;
  std::vector<double> err, rate;
  double t = 0, due = -1;
  (void)nextAt;
  while (mine < beats) {
    const double b = bpm(mine) / 60;
    if (due < 0 && mine + b * .1 >= next) due = t + (next - mine) / b + r.n(jitter);  // the finger is on its way
    if (due >= 0 && t >= due) {
      y.hit(next, 1, 0, t - due);
      if (next > from) err.push_back((y.beat() - next) / b * 1000);
      next += .5; due = -1;
    }
    mine += b * dt; t += dt;
    y.go(dt);
    if (mine > from) rate.push_back(y.bpm() / bpm(mine));
  }
  Run o;
  double m = 0;
  for (double e : err) m += e;
  m /= (double)err.size(); o.lag = m;
  for (double& e : err) e = std::fabs(e);
  std::sort(err.begin(), err.end());
  o.typical = err[err.size() / 2]; o.worst = err.back(); o.end = y.bpm();
  double a = 0, c = 0;
  for (double x : rate) a += x;
  a /= (double)rate.size();
  for (double x : rate) c += (x - a) * (x - a);
  o.wobble = 100 * std::sqrt(c / (double)rate.size());
  return o;
}
static Run middle(const std::function<double(double)>& bpm, float f, double jitter, double beats = 64, double from = 8) {
  Run o;
  const int N = 40;
  for (int k = 1; k <= N; ++k) {
    const Run r = follow(bpm, f, jitter, (unsigned)k, beats, from);
    o.typical += r.typical / N; o.worst = std::max(o.worst, r.worst); o.wobble += r.wobble / N; o.end += r.end / N; o.lag += r.lag / N;
  }
  return o;
}
static std::string say(const Run& r) { return "typically " + num(r.typical) + " ms apart, at worst " + num(r.worst) + ", speed wobbles " + num(r.wobble, 2) + " %, ends at " + num(r.end); }

// A player who listens: every stroke leans on what is heard, and in time the player's own speed does too. The song follows the player at the
// same moment. told: how late the app thinks the hands are, against how late they are (20 ms early). Speed after three minutes.
static void same() {
  Section s;
  s.len = 16; s.bpm = 124;
  for (int i = 0; i < 32; ++i) s.slices.push_back({i, 0, i % 4 == 2 ? 1 : i % 2 ? 2 : 3, -1, i * .5, .5, 1}), s.slices.push_back({100 + i, 1, 6, -1, i * .5, .5, 1});
  std::vector<Hit> h;
  for (auto& x : s.slices) h.push_back({x.stem ? 20 : x.kind, x.at, 1});
  const auto l = learn(s, h, 8, 8);
  const Link* k = l.of(20);
  ok(k && k->stem == 1 && k->slices.size() == 32, "a synth with the rhythm of all the drums is the synth, once the drums have their pads");
  // kick and bass that always land together: timing can't say which pad meant which, so the place does
  Section both;
  both.len = 16; both.bpm = 124;
  for (int i = 0; i < 16; ++i) both.slices.push_back({i, 0, 0, -1, i * 1., .5, 1}), both.slices.push_back({100 + i, 1, 6, -1, i * 1., .5, 1});
  int wrong = 0;
  Rng r{std::mt19937(3)};
  for (int q = 0; q < 40; ++q)
    for (auto [low, high] : {std::pair{0, 1}, std::pair{0, 8}, std::pair{2, 18}, std::pair{5, 30}}) {
      std::vector<Hit> two;
      for (int i = 0; i < 16; ++i) two.push_back({high, i + r.n(.01), 1}), two.push_back({low, i + r.n(.01), 1});
      const auto x = learn(both, two, 8, 8);
      wrong += !(x.of(low) && x.of(high) && x.of(low)->stem == 0 && x.of(high)->stem == 1);
    }
  ok(!wrong, "kick and bass that always come together: the lower pad is the kick (" + std::to_string(wrong) + " of 160 wrong)");
}
static double together(double told, double latency, unsigned seed, bool bar = false) {
  FollowYou y;
  y.start(0, 124); y.fader(1); y.atBar(bar);
  Rng g{std::mt19937(seed)};
  const double dt = 64 / 44100., ahead = -.02;
  double t = 0, own = 30 / 124., next = own + ahead, bpm = 0;
  int k = 1, m = 0;
  for (; t < 180; t += dt) {
    if (next < t + dt) {
      const double at = k++ * .5, off = next - ahead - (t + (at - y.beat()) * 60 / y.bpm() + latency);
      y.hit(at, 1, told);
      own -= .05 * off; next += own - .3 * off + g.n(.008);
    }
    y.go(dt);
    if (t > 170) bpm += y.bpm(), ++m;
  }
  return bpm / m;
}

// speed at bar lines: one speed per bar, and still with the player; two who follow each other still don't run away
static void atBar() {
  FollowYou y;
  y.start(0, 124); y.fader(1); y.atBar(true);
  const double dt = 64 / 48000.;
  double t = 0, mine = 0, next = .5, in = 0, lo = 0, hi = 0, jump = 0, was = 124, moved = 0;
  long long bar = 0;
  while (mine < 96) {
    const double b = (mine < 16 ? 124. : 117.8) / 60;  // 5 % slower, at once
    mine += b * dt; t += dt;
    if (mine >= next) y.hit(next, 1, 0, (mine - next) / b), next += .5;
    y.go(dt);
    const double v = y.bpm();
    jump = std::max(jump, std::fabs(v - was)); was = v;
    if (const auto n = (long long)std::floor(y.beat() / 4); n != bar) bar = n, in = t, lo = hi = v;
    else if (t - in > .3) lo = std::min(lo, v), hi = std::max(hi, v), moved = std::max(moved, hi - lo);
    else lo = hi = v;
  }
  ok(moved < .01, "speed at bar lines: within a bar it stays (" + num(moved, 3) + " bpm)");
  ok(std::fabs(y.bpm() - 117.8) < 1 && std::fabs(y.ahead()) < .03, "and 5 % slower is followed: " + num(y.bpm()) + " bpm, " + num(y.ahead() * 1000) + " ms apart");
  ok(jump < 1, "no step in the speed (" + num(jump, 2) + " bpm at most from block to block)");
}
static void following() {
  std::printf("\nthe song follows the player, 40 made-up players each, 10 ms loose\n");
  auto steady = [](double) { return 124.; };
  auto slower = [](double b) { return b < 16 ? 124. : b < 48 ? 124 - 24 * (b - 16) / 32 : 100.; };
  auto other = [](double) { return 112.; };
  auto sudden = [](double b) { return b < 24 ? 124. : 110.; };
  Run r = middle(steady, 1, .010);
  ok(r.typical < 9 && r.wobble < 1 && std::fabs(r.end - 124) < 2, "steady: " + say(r));
  r = middle(slower, 1, .010);
  ok(r.typical < 26 && r.worst < 95 && std::fabs(r.end - 100) < 2, "124 down to 100 over 8 bars: " + say(r));
  r = middle(other, 1, .010, 64, 16);
  ok(r.typical < 12 && std::fabs(r.end - 112) < 2, "starts at 112 where the song is 124: " + say(r));
  r = middle(sudden, 1, .010, 64, 32);
  ok(r.typical < 12 && std::fabs(r.end - 110) < 2, "suddenly 110, two bars later: " + say(r));
  r = middle(slower, 0, .010);
  ok(std::fabs(r.end - 124) < 1e-6, "fader at 0: the song keeps 124 whatever is played");
  const Run full = middle(steady, 1, .010), half = middle(steady, .5f, .010), past = middle(steady, 1.6f, .002);
  ok(half.wobble < full.wobble, "half way: the song gives in less (" + num(half.wobble, 2) + " % against " + num(full.wobble, 2) + ")");
  for (double told : {-.02, -.01}) for (double latency : {0., .01}) {
    double low = 999, high = 0;
    for (unsigned i = 1; i <= 20; ++i) { const double b = together(told, latency, i); low = std::min(low, b); high = std::max(high, b); }
    ok(low > 124 * .93 && high < 124 * 1.12, "two who listen to each other for 3 minutes, hands judged " + num((told + .02 - latency) * 1000, 0) + " ms wrong: 124 stays " + num(low) + " to " + num(high));
  }
  for (double told : {-.02, -.01}) for (double latency : {0., .01}) {
    double low = 999, high = 0;
    for (unsigned i = 1; i <= 20; ++i) { const double b = together(told, latency, i, true); low = std::min(low, b); high = std::max(high, b); }
    ok(low > 124 * .93 && high < 124 * 1.12, "the same with speed at bar lines: " + num(low) + " to " + num(high));
  }
  const Run perfect = middle(steady, 1, .0);
  ok(perfect.wobble < .05, "a perfect player at 1: the song stands still (" + num(perfect.wobble, 3) + " %)");
  ok(past.wobble > .4 && past.wobble < 3 && past.worst < 90, "past 1, nearly perfect playing gets life: " + say(past));
  const auto a = FollowYou::joined(.3f), b = FollowYou::joined(1.5f);
  ok(std::fabs(a.you - .7f) < 1e-6 && std::fabs(a.song - .3f) < 1e-6 && b.you == 0 && b.song == 1.5f, "one fader moves both halves");
  // silence, nonsense and doubles do no harm
  FollowYou y;
  y.start(0, 120); y.fader(1);
  for (int i = 0; i < 40000; ++i) y.go(128 / 48000.);
  ok(std::fabs(y.bpm() - 120) < .01, "nobody plays: the song goes on at its speed");
  Rng q{std::mt19937(5)};
  bool fine = true;
  double last = y.beat();
  for (int i = 0; i < 200000; ++i) {
    if (q.u() < .02) y.hit(y.beat() + q.n(1.5), q.u());
    y.fader((float)(q.u() * 2));
    y.go(128 / 48000.);
    fine &= std::isfinite(y.beat()) && y.beat() > last && y.bpm() < 270;
    last = y.beat();
  }
  ok(fine, "random hits and a wild fader: the song only ever goes forward");
}

// ---- the sound ----------------------------------------------------------------------------------------------------------------------
// 16 beats at 120: drums of noise (four to the beat, one pad per kind), a bass of notes that swell and go, a tone that never stops
struct MadeLoop { std::shared_ptr<Stems> a; Section s; std::vector<Vary> v; };
static MadeLoop made(bool drums, bool bass, bool tone) {
  MadeLoop m;
  const double R = 44100, fpb = R / 2, w = 2 * 3.14159265358979 / R;
  m.a = std::make_shared<Stems>();
  Stems& a = *m.a;
  a.rate = R; a.frames = (long long)(16 * fpb); a.lead = 132; a.seamless = true;
  m.s.len = 16; m.s.bpm = 120;
  std::mt19937 g(3);
  std::uniform_real_distribution<float> u(-1, 1);
  const size_t N = (size_t)a.frames;
  int id = 0, stem = 0;
  auto cut = [&](const std::vector<float>& x, long long from, long long to, float gain) {  // a variation: between the ends it is louder or softer
    Sound o;
    const long long n = to - from;
    for (long long i = 0; i < n; ++i) {
      const float e = std::sin(3.14159265f * (float)i / (float)(n - 1));
      o.l.push_back(x[(size_t)((from - a.lead + i + a.frames) % a.frames)] * (1 + (gain - 1) * e * e));
    }
    return o;
  };
  if (drums) {
    Sound x; x.l.assign(N, 0); x.r.assign(N, 0);
    for (int i = 0; i < 64; ++i) {
      const int kind = i % 8 == 0 || i % 16 == 14 ? 0 : i % 8 == 4 || i % 16 == 11 ? 1 : 2;  // no drum has the rhythm of a bass note
      const long long at = std::llround(i * fpb / 4), to = std::llround((i + 1) * fpb / 4);
      for (long long k = at; k < to; ++k) { const float e = .3f * std::exp(-(float)(k - at) / (kind == 2 ? 600.f : 2500.f)); x.l[(size_t)k] = u(g) * e; x.r[(size_t)k] = u(g) * e; }
      m.s.slices.push_back({id++, stem, kind, -1, i / 4., .25, 1});
    }
    a.stem.push_back(x); ++stem;
  }
  if (bass) {
    Sound x; x.l.assign(N, 0);
    for (int i = 0; i < 32; ++i) {
      const long long at = std::llround(i * fpb / 2), to = std::llround((i + 1) * fpb / 2);
      const int note = 40 + (i % 4) * 3;
      const double P = std::round(R / (440 * std::pow(2, (note - 69) / 12.)));  // whole samples: the held part closes
      for (long long k = at; k < to; ++k) { const double t = (double)(k - at) / (double)(to - at), e = std::min({1., t / .1, (1 - t) / .1}); x.l[(size_t)k] = (float)(.3 * e * std::sin(2 * 3.14159265358979 * (double)(k - at) / P)); }
      a.holds.push_back({id, a.lead + (int)(3 * P) + 1200, a.lead + (int)(3 * P) + 1200 + (int)(10 * P), true});
      m.s.slices.push_back({id, stem, 5, note, i / 2., .5, 1});
      for (int q = 0; q < 2; ++q) {
        const int vid = 1000 + (int)m.v.size();
        a.varied.push_back({vid, cut(x.l, at, to, q ? 0 : .5f)});
        m.v.push_back({vid, id, q ? .7f : .2f});
      }
      ++id;
    }
    a.stem.push_back(x); ++stem;
  }
  if (tone) {
    Sound x;
    for (size_t k = 0; k < N; ++k) x.l.push_back((float)(.25 * std::sin(w * 220 * (double)k)));  // 8 s: closes by itself
    a.stem.push_back(x);
  }
  return m;
}
struct Out { std::vector<float> l, r; };
// plays `beats` of the song; when: (the song's or the player's) seconds at which a pad is struck
static Out perform(Stage& st, double seconds, std::vector<std::pair<double, int>> when, unsigned blocks = 1) {
  Out o;
  std::sort(when.begin(), when.end());
  std::mt19937 g(blocks);
  const size_t n = (size_t)(seconds * 44100);
  o.l.assign(n, 0); o.r.assign(n, 0);
  size_t k = 0;
  for (size_t at = 0; at < n;) {
    const size_t b = std::min<size_t>(n - at, blocks ? 1 + g() % 700 : 256);
    for (; k < when.size(); ++k) { const long long f = std::llround(when[k].first * 44100) - (long long)at; if (f >= (long long)b) break; st.hit(when[k].second, (int)f); }
    st.render(&o.l[at], &o.r[at], (int)b);
    at += b;
  }
  return o;
}
static std::vector<float> sum(const Stems& a, bool right) {
  std::vector<float> o((size_t)a.frames);
  for (auto& s : a.stem) for (size_t i = 0; i < o.size(); ++i) o[i] += right && !s.r.empty() ? s.r[i] : s.l[i];
  return o;
}
// a stem that begins with a finger comes in within half a millisecond: from there on it is compared
static long long differ(const Out& o, const Stems& a, size_t from = 0) {
  const auto l = sum(a, false), r = sum(a, true);
  long long n = 0;
  for (size_t i = from; i < o.l.size(); ++i) n += o.l[i] != l[i % l.size()] || o.r[i] != r[i % r.size()];
  return n;
}
static double step(const std::vector<float>& x) { double m = 0; for (size_t i = 2; i < x.size(); ++i) m = std::max(m, std::fabs((double)x[i] - 2 * x[i - 1] + x[i - 2])); return m; }

static std::vector<std::unique_ptr<Set>> gKeep;
static void sound() {
  std::printf("\nthe sound\n");
  const MadeLoop m = made(true, true, true);
  const Learned none;
  auto free = Set::make(m.a, m.s, none, m.v, 8, 8);
  Stage st;
  st.start(free.get()); st.fader(1);
  long long d = differ(perform(st, 24, {}), *m.a);
  ok(d == 0, "nobody plays: three rounds are the original, " + std::to_string(d) + " samples differ");

  // the player: one pad for each drum, one for each bass note
  auto padOf = [](const Slice& s) { return s.stem == 0 ? s.kind : 8 + (s.note - 40) / 3; };
  std::vector<Hit> hits;
  std::vector<std::pair<double, int>> when;
  for (auto& s : m.s.slices) { hits.push_back({padOf(s), s.at, 1}); for (int r = 0; r < 3; ++r) when.push_back({(s.at + 16 * r) * .5, padOf(s)}); }
  const Learned l = learn(m.s, hits, 8, 8);
  auto set = Set::make(m.a, m.s, l, m.v, 8, 8);
  size_t taken = 0;
  for (auto& g : set->segs) taken += g.taken;
  ok(taken == m.s.slices.size(), "the pads take all " + std::to_string(taken) + " slices");
  for (float f : {0.f, 1.f}) {
    st.start(set.get()); st.fader(f);
    d = differ(perform(st, 24, when), *m.a, 48);
    ok(d == 0, "the same pads at the same moments, fader " + num(f, 0) + ": the original, " + std::to_string(d) + " samples differ");
  }
  auto loose = when;
  Rng q{std::mt19937(8)};
  for (auto& w : loose) w.first = std::max(0., w.first + (q.u() - .5) * .0006);
  st.start(set.get()); st.fader(0);
  d = differ(perform(st, 24, loose), *m.a, 48);
  ok(d == 0, "each 0.3 ms off: still the original, " + std::to_string(d) + " samples differ");
  auto fewer = when;
  fewer.erase(std::remove_if(fewer.begin(), fewer.end(), [](auto& w) { return w.second < 8; }), fewer.end());
  st.start(set.get()); st.fader(0);
  const Out quiet = perform(st, 8, fewer);
  double left = 0;
  const auto bt = sum(*made(false, true, true).a, false);
  for (size_t i = 48; i < quiet.l.size(); ++i) left = std::max(left, std::fabs((double)quiet.l[i] - bt[i % bt.size()]));
  ok(left < 1e-6, "a part the pads took is silent when nobody plays it");

  {  // learned with every other sound only: what lies between follows the hit before it
    std::vector<Hit> some;
    std::vector<std::pair<double, int>> on;
    std::map<int, int> nth;
    for (auto& s : m.s.slices) if (nth[padOf(s)]++ % 2 == 0) { some.push_back({padOf(s), s.at, 1}); for (int r = 0; r < 3; ++r) on.push_back({(s.at + 16 * r) * .5, padOf(s)}); }
    const Learned few = learn(m.s, some, 8, 8);
    size_t all = 0, hit = 0;
    for (auto& k : few.links) all += k.slices.size(), hit += k.heads.size();
    auto fs = Set::make(m.a, m.s, few, m.v, 8, 8);
    st.start(fs.get()); st.fader(0);
    std::stable_sort(on.begin(), on.end());
    d = differ(perform(st, 24, on), *m.a, 48);
    ok(all == m.s.slices.size() && hit < all && d == 0, std::to_string(hit) + " of " + std::to_string(all) + " sounds hit, the others follow by themselves: " + std::to_string(d) + " samples differ");
  }
  {  // a bass that is next to silent on every beat never takes the kick's pad (roast of 31 Dec 2026: 5 of 100 players)
    Section s;
    s.len = 16; s.bpm = 145;
    int id = 0;
    for (int b = 0; b < 16; ++b) { s.slices.push_back({id++, 0, 0, -1, (double)b, 1, .8f}); for (int q = 0; q < 4; ++q) s.slices.push_back({id++, 1, 4, 33, b + q * .25, .25, q ? .7f : .03f}); }
    Rng z{std::mt19937(5)};
    int wrong = 0;
    for (int k = 0; k < 100; ++k) {
      std::vector<Hit> h;
      for (int b = 0; b < 16; ++b) if (b % 4 != 3 || k & 1) h.push_back({0, b + .05 + (z.u() - .5) * .06, 1}), h.push_back({9, b + .5 + .05 + (z.u() - .5) * .06, 1});
      const auto got = learn(s, h, 8, 8);
      wrong += !got.of(0) || got.of(0)->stem != 0 || !got.of(9) || got.of(9)->stem != 1;
    }
    ok(!wrong, "sounds nobody can hear are never a pad's: " + std::to_string(wrong) + " of 100 players wrong");
  }
  {  // variations are as loud as what they stand for
    Stems a = *m.a;
    for (size_t i = 0; i < a.varied.size(); ++i) for (auto* c : {&a.varied[i].second.l, &a.varied[i].second.r}) for (auto& x : *c) x *= i % 2 ? .5f : 1.6f;
    Stems b = *m.a;
    matchVaried(a, m.s, m.v); matchVaried(b, m.s, m.v);
    double most = 0;
    for (size_t i = 0; i < a.match.size(); ++i) if (b.match[i] > .55f && b.match[i] < 1.35f) most = std::max(most, std::fabs(20. * std::log10(a.match[i] / b.match[i] * (i % 2 ? .5 : 1.6))));
    ok(!a.match.empty() && most < .01, "a variation made louder or softer sounds as loud as before (" + num(most, 4) + " dB off)");
  }

  // the song plays a part until its pad is touched, and again when the pad is left alone
  st.rescue(true);
  st.start(set.get()); st.fader(0);
  d = differ(perform(st, 24, {}), *m.a);
  ok(d == 0, "hands off, the song plays the parts of the pads too: " + std::to_string(d) + " samples differ");
  auto later = when;
  later.erase(std::remove_if(later.begin(), later.end(), [](auto& w) { return w.first < 8 || w.first >= 12; }), later.end());
  st.start(set.get()); st.fader(0);
  const Out back = perform(st, 24, later);
  d = 0;
  const auto whole = sum(*m.a, false);
  for (size_t i = 0; i < back.l.size(); ++i) if (i < 44100 * 12 || i > 44100 * 20) d += back.l[i] != whole[i % whole.size()];
  ok(d == 0, "hands on for two bars and off again: no sample differs, but for the pause before the song takes over");
  st.rescue(false);
  st.strict(true);
  st.start(set.get()); st.fader(0);
  const auto early = st.hit(1, 2000);  // the snare, far from any of its beats
  ok(early.kind == Plays::Nothing && early.slice < 0 && st.hit(1, 22050).kind == Plays::Song, "strict: a pad away from its moments plays nothing");
  st.strict(false);

  // a struck pad sounds at once
  st.start(set.get()); st.fader(1);
  MadeLoop alone = made(true, false, false);
  std::vector<Hit> dh;
  for (auto& s : alone.s.slices) dh.push_back({s.kind, s.at, 1});
  auto ds = Set::make(alone.a, alone.s, learn(alone.s, dh, 8, 8), {}, 8, 8);
  st.start(ds.get()); st.fader(1);
  const Out one = perform(st, 2, {{.5123, 1}});
  size_t first = 0;
  while (first < one.l.size() && one.l[first] == 0) ++first;
  ok(std::llabs((long long)first - std::llround(.5123 * 44100)) <= 1, "a pad sounds at the sample it is struck");

  // the song follows a player who slows down, and one who hurries
  const MadeLoop t = made(false, true, true), tone = made(false, false, true), low = made(false, true, false);
  for (double to : {100., 138.}) {
    auto play = [&](const MadeLoop& w, bool byHand, Stage& s, double& worst) {
      std::vector<Hit> h;
      for (auto& x : w.s.slices) h.push_back({padOf(x) + (w.a->stem.size() == 1 ? 8 : 0), x.at, 1});
      auto z = Set::make(w.a, w.s, byHand ? learn(w.s, h, 8, 8) : none, w.v, 8, 8);
      s.start(z.get()); s.fader(1);
      Out o; o.l.assign(1, 0); o.r = o.l;
      // hands at every half beat, on the player's own clock; without hands the song still follows them
      double beat = 0;
      size_t k = 0;
      worst = 0;
      while (beat < 64) {
        const double bpm = beat < 8 ? 120 : beat < 40 ? 120 + (to - 120) * (beat - 8) / 32 : to;
        const int n = 64;
        if (byHand) {
          const Slice& x = w.s.slices[k % w.s.slices.size()];
          const double at = x.at + 16. * (double)(k / w.s.slices.size()), f = (at - beat) * 60 / bpm * 44100;
          if (f < n) { s.hit(h[k % h.size()].pad, std::max(0, (int)f)); ++k; }
        }
        o.l.resize(o.l.size() + n); o.r.resize(o.l.size());
        s.render(&o.l[o.l.size() - n], &o.r[o.l.size() - n], n);
        beat += bpm / 60 * n / 44100;
        if (beat > 44) worst = std::max(worst, std::fabs(s.beat() - beat) * 60 / bpm * 1000);
      }
      gKeep.push_back(std::move(z));  // the stage still looks at it
      return o;
    };
    Stage s;
    double off;
    const Out o = play(t, true, s, off);
    ok(off < 40 && std::fabs(s.bpm() - to) < 2.5, "120 to " + num(to, 0) + " with the hands: the song is at " + num(s.bpm()) + ", at most " + num(off) + " ms from them");
    const double was = step(sum(*t.a, false)), is = step(o.l);
    ok(is < was + .012, "  no clicks: sharpest step " + num(is, 4) + " (the original " + num(was, 4) + "), held " + std::to_string(s.holds()) + ", spliced " + std::to_string(s.splices()));
    ok(to > 120 || s.holds() > 10, "  the bass is held when the song is slower");
    ok(s.splices() > 5, "  the long tone is spliced");
    // its pitch: the bass has no sound over its own; take the tone alone, at the speed the hands would give
    Stage p;
    auto z = Set::make(tone.a, tone.s, none, {}, 8, 8);
    p.start(z.get());
    Out y; y.l.assign(44100 * 20, 0); y.r = y.l;
    for (size_t i = 0; i < y.l.size(); i += 100) { p.push(to); p.render(&y.l[i], &y.r[i], 100); }
    int up = 0;
    size_t a = 0, b = 0;
    for (size_t i = 1; i < y.l.size(); ++i) if (y.l[i - 1] < 0 && y.l[i] >= 0) { if (!up) a = i; b = i; ++up; }
    const double hz = (up - 1) * 44100. / (double)(b - a);
    ok(std::fabs(1200 * std::log2(hz / 220)) < 6 && std::fabs(p.beat() - 20 * to / 60) < 1, "  the long tone keeps its pitch: " + num(1200 * std::log2(hz / 220), 2) + " cents at " + num(to, 0));
  }

  // hands on everything, at random
  st.start(set.get());
  std::vector<std::pair<double, int>> wild;
  for (int i = 0; i < 6000; ++i) wild.push_back({q.u() * 60, (int)(q.u() * 64)});
  st.fader(1.4f);
  const auto t0 = std::chrono::steady_clock::now();
  const Out w = perform(st, 60, wild);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  bool fine = true;
  float top = 0;
  for (size_t i = 0; i < w.l.size(); ++i) fine &= std::isfinite(w.l[i]) && std::isfinite(w.r[i]), top = std::max({top, std::fabs(w.l[i]), std::fabs(w.r[i])});
  ok(fine && top <= 1 && st.lost() == 0, "6000 hits at random in a minute: finite, top " + num(top, 3) + ", none lost");
  std::printf("     a minute of sound took %.0f ms (%.2f %% of a core)\n", ms, ms / 600);
  std::vector<float> rest(44100), rest2(44100);
  auto gone = Set::make(alone.a, alone.s, learn(alone.s, dh, 8, 8), {}, 8, 8);
  st.start(gone.get());
  for (int i = 0; i < 20; ++i) st.hit(i % 3, i * 90);
  st.render(rest.data(), rest2.data(), 44100);
  ok(st.voices() == 0, "hands off: a second later nothing hangs");
  // too loud: turned down, never cut off; and all the way back
  auto big = std::make_shared<Stems>(*tone.a);
  for (size_t i = 0; i < 40000; ++i) big->stem[0].l[i] *= 6;
  auto bs = Set::make(big, tone.s, none, {}, 8, 8);
  st.start(bs.get()); st.fader(0);
  const Out b = perform(st, 8, {});
  float bt2 = 0;
  for (float x : b.l) bt2 = std::max(bt2, std::fabs(x));
  bool same = true;
  for (size_t i = 44100 * 4; i < 44100 * 8; ++i) same &= b.l[i] == big->stem[0].l[i];
  ok(bt2 <= 1.0001f && same, "six times too loud: never over full scale, and exactly the original again");
  ok(!Set::make(nullptr, m.s, none, {}, 8, 8) && !Set::make(std::make_shared<Stems>(), m.s, none, {}, 8, 8), "stems that do not fit are refused");
}

// ---- hands that say little about the speed must not move it (found with the real loop, 30 Dec 2026)
static void unclear() {
  std::printf("\nhits that say little about the speed, a loop at 145\n");
  auto a = std::make_shared<Stems>();
  Section s; s.bpm = 145; s.len = 16;
  Learned l;
  Link kick, snare, bass;
  kick.pad = 0; snare.pad = 1; bass.pad = 9; kick.sure = snare.sure = .9f; bass.sure = .47f;
  kick.stem = snare.stem = 0; bass.stem = 1; kick.kind = 0; snare.kind = 1; bass.kind = 4;
  int id = 0;
  for (int b = 0; b < 16; ++b) {
    const bool sn = b % 2;
    s.slices.push_back({id, 0, sn, -1, (double)b, 1, 1}); (sn ? snare : kick).slices.push_back(id++);
    for (int q = 0; q < 4; ++q) { s.slices.push_back({id, 1, 4, q ? 33 : -1, b + q * .25, .25, q ? 1.f : .01f}); if (q) bass.slices.push_back(id); ++id; }
  }
  a->rate = 44100; a->frames = std::llround(16 * 60 / 145. * 44100); a->seamless = true;
  for (int i = 0; i < 2; ++i) { a->stem.emplace_back(); a->stem.back().l.assign((size_t)a->frames, .01f); }
  l.links = {kick, snare, bass};
  auto set = Set::make(a, s, l, {}, 8, 8);
  ok(set != nullptr, "the loop is made");
  if (!set) return;
  float x[64], y[64];
  double speed = 145;
  auto play = [&](double secs, const std::function<int(double t, double dt, double beat)>& hand, double& most) {
    Stage st; st.start(set.get()); st.fader(1);
    most = 145;
    for (double t = 0; t < secs; t += 64 / 44100.) {
      speed = st.bpm();
      for (int n = hand(t, 64 / 44100., st.beat()); n; n >>= 8) st.hit((n & 255) - 1, 0);
      std::fill(x, x + 64, 0.f); std::fill(y, y + 64, 0.f);
      st.render(x, y, 64);
      if (std::fabs(st.bpm() - 145) > std::fabs(most - 145)) most = st.bpm();
    }
    return st.bpm();
  };
  double most = 0, worst = 145, end = 0;
  // the bass pad once a beat, on the beat, where the bass has no note: by a clock of its own
  end = play(40, [&](double t, double dt, double) { const double p = 60 / 145.; return std::floor((t + dt) / p) > std::floor(t / p) ? 10 : 0; }, most);
  ok(std::fabs(most - 145) < 6, "one unclear pad for 40 seconds: at most " + num(most) + ", ends at " + num(end));
  // three minutes together: the hand has a clock of its own and follows what it hears, 0.5 ms behind; the bass pad's moments are not evenly far apart
  for (unsigned seed = 0; seed < 4; ++seed) {
    Rng g{std::mt19937(seed)};
    double own = 60 / 145., next = .0005, at = 0, slip = 0;
    end = play(180, [&](double t, double, double b) {
      if (next + slip > t) return 0;
      const int q = (int)std::lround(std::fmod(at, 1.) * 4), bar = (int)std::floor(at);
      const double off = next - .0005 - (t + (at - b) * 60 / speed);
      own -= .0125 * off; next += own * .25 - .075 * off; at += .25; slip = g.n(.008);
      return q ? 10 : bar % 2 ? 2 : 1;
    }, most);
    if (std::fabs(end - 145) > std::fabs(worst - 145)) worst = end;
  }
  ok(std::fabs(worst - 145) < 3, "three minutes together, four hands: ends at " + num(worst));
  // a fill, then a hand that follows what it hears
  for (int per : {4, 8}) {
    worst = 145;
    double last = 0;
    for (unsigned seed = 0; seed < 24; ++seed) {
      Rng g{std::mt19937(seed)};
      double late = g.n(.008), next = 0;
      const double end2 = play(30, [&](double, double, double b) {
        if (b < next + late * 145 / 60) return 0;
        const double at = next;
        const bool fill = at >= 4 && at < 8;
        next += fill ? 1. / per : 1; late = g.n(.008);
        return (int)std::floor(at) % 2 ? 2 : 1;
      }, most);
      if (std::fabs(most - 145) > std::fabs(worst - 145)) worst = most;
      if (std::fabs(end2 - 145) > std::fabs(last)) last = end2 - 145;
    }
    ok(std::fabs(worst - 145) < 12 && std::fabs(last) < 6, "a bar of " + std::string(per == 4 ? "16ths" : "32nds") + ", then the song, 24 hands: at most " + num(worst) + ", ends within " + num(std::fabs(last)));
  }
}

// ---- the deck: the same, between a thread that hits and one that sounds
static void deck() {
  std::printf("\nthe deck between the pads and the sound card\n");
  const MadeLoop m = made(true, true, true);
  auto loop = std::make_shared<fn::perform::Loop>();
  loop->stems = m.a; loop->song = m.s; loop->varied = m.v;
  const auto wantL = sum(*m.a, false), wantR = sum(*m.a, true);
  const double fpb = m.a->rate * 60 / m.s.bpm;
  const int turn = (int)m.a->frames;
  for (const double rate : {m.a->rate, 48000.}) {
    Deck clocked, plain;
    for (auto* deck : {&clocked, &plain}) {
      deck->load(loop);
      deck->follow(0);
      deck->play(true);
    }
    constexpr int frames = 127;
    constexpr int64_t start = 1000000000;
    bool same = true, timed = true;
    for (int block = 0; block < 18; ++block) {
      const auto ns = start + (int64_t)(block * frames / rate * 1e9);
      const auto clock = clocked.beginBlock(rate, ns);
      const double beat = block * frames / rate * m.s.bpm / 60;
      timed &= clock.rolling && clock.ns == ns && std::fabs(clock.bpm - m.s.bpm) < 1e-8 &&
               std::fabs(clock.beat - beat) < 1e-8;
      std::array<float, frames> l{}, r{}, x{}, y{};
      clocked.mix(l.data(), r.data(), frames, rate, ns);
      plain.mix(x.data(), y.data(), frames, rate, ns);
      same &= l == x && r == y;
    }
    clocked.play(false);
    timed &= !clocked.beginBlock(rate, start + 50000000).rolling;
    ok(timed, "deck clock starts on beat zero, stays on the output samples and stops at " + num(rate, 0) + " Hz");
    ok(same, "reading the deck clock keeps the pad samples exact at " + num(rate, 0) + " Hz");
  }
  auto run = [&](Deck& d, int frames, double rate, const std::vector<std::pair<double, int>>& at, double early, std::vector<float>& l, std::vector<float>& r) {
    l.assign((size_t)frames, 0); r = l;
    size_t k = 0;
    long long t = 1000000000;
    static const int sizes[] = {64, 128, 37, 256, 480};
    for (int i = 0, b = 0; i < frames; ++b) {
      const int n = std::min(sizes[b % 5], frames - i);
      while (k < at.size() && at[k].first * fpb - early * m.a->rate < i) {
        const double off = i - (at[k].first * fpb - early * m.a->rate);
        d.hit(at[k++].second, .6f, t - (long long)(off / m.a->rate * 1e9));
      }
      d.mix(&l[(size_t)i], &r[(size_t)i], n, rate, t);
      if (b % 8 == 0) d.tick();
      i += n; t += (long long)(n / rate * 1e9);
    }
  };
  auto differs = [&](const std::vector<float>& l, const std::vector<float>& r) { int n = 0; for (int i = 0; i < turn - 200; ++i) n += l[(size_t)i] != wantL[(size_t)i] || r[(size_t)i] != wantR[(size_t)i]; return n; };
  // one pad per stem and kind, at every moment it sounds
  std::map<std::pair<int, int>, int> pad;
  std::vector<std::pair<double, int>> at;
  for (auto& x : m.s.slices) {
    const auto key = std::make_pair(x.stem, x.kind);
    if (!pad.count(key)) { const int n = (int)pad.size(); pad[key] = n % 4 + n / 4 * 8; }
    at.push_back({x.at, pad[key]});
  }
  std::sort(at.begin(), at.end());
  at.erase(std::unique(at.begin(), at.end()), at.end());

  Deck d;
  std::vector<float> l, r;
  run(d, 1000, m.a->rate, {{0, 1}}, 0, l, r);
  ok(std::all_of(l.begin(), l.end(), [](float x) { return x == 0; }) && !d.active(), "nothing loaded: silence");
  d.load(loop);
  d.play(true);
  run(d, turn, m.a->rate, at, 0, l, r);
  ok(differs(l, r) == 0, "it learns: the song plays as it is, whatever is hit (" + std::to_string(differs(l, r)) + " samples differ)");
  d.play(false);
  run(d, 1000, m.a->rate, {}, 0, l, r);
  run(d, 1000, m.a->rate, {}, 0, l, r);
  ok(!d.active() && std::all_of(l.begin(), l.end(), [](float x) { return x == 0; }), "Stop: silent, and it costs nothing");
  d.play(true);
  run(d, turn, m.a->rate, at, 0, l, r);  // a second time, from the start again
  ok(d.hits() == at.size() && d.lost() == 0, "every hit was kept: " + std::to_string(d.hits()));
  d.learn(false);
  size_t links = d.learned().links.size();
  ok(links == pad.size(), "every pad got its sound: " + std::to_string(links) + " of " + std::to_string(pad.size()));
  d.play(false);
  run(d, 1000, m.a->rate, {}, 0, l, r);
  d.follow(0);
  d.play(true);
  d.heard();
  run(d, turn, m.a->rate, at, .015, l, r);
  d.tick();
  int song = 0, all = 0;
  for (auto& h : d.heard()) ++all, song += h.kind == Plays::Song;
  float top = 0;
  for (float x : l) top = std::max(top, std::fabs(x));
  ok(song == all && all > 0 && top > .1f, "the pads play the song: " + std::to_string(song) + " of " + std::to_string(all) + " hits");
  {
    int n = 0;
    for (int i = (int)fpb; i < turn - 200; ++i) n += l[(size_t)i] != wantL[(size_t)i];
    ok(n == 0, "pulled to the song, hits 15 ms early in blocks of any size: " + std::to_string(n) + " samples differ after the first beat");
  }
  ok(d.open() == 1, "the pads beside yours first");
  {
    std::vector<std::pair<double, int>> on;
    const int parts = 3, turns = (int)std::ceil(parts * 32 / m.s.len);
    for (int i = 0; i < turns; ++i) for (auto& x : at) on.push_back({x.first + i * m.s.len, x.second});
    d.play(false); run(d, 1000, m.a->rate, {}, 0, l, r); d.play(true);
    run(d, (int)(parts * 32 * fpb - .5 * fpb), m.a->rate, on, 0, l, r);
    const int after = d.open();
    d.play(false); run(d, 1000, m.a->rate, {}, 0, l, r); d.play(true);
    run(d, (int)(parts * 32 * fpb), m.a->rate, {}, 0, l, r);
    ok(after == parts && d.open() == 1, "a ring more after every 8 bars you play (" + std::to_string(after) + "), none while you do not");
  }
  {  // one pad more: only it is played in the second pass
    const auto was = d.learned().links;
    int slot = 40;
    const int again = at[0].second;
    std::vector<std::pair<double, int>> one;
    for (auto& x : at) if (x.second == again) one.push_back({x.first, slot});
    d.play(false); run(d, 1000, m.a->rate, {}, 0, l, r);
    d.learn(true); d.play(true);
    run(d, turn, m.a->rate, one, 0, l, r);
    d.learn(false);
    bool kept = true;
    for (auto& k : was) { const auto* n = d.learned().of(k.pad); kept &= n && n->slices == k.slices && n->stem == k.stem; }
    const auto* n = d.learned().of(slot);
    ok(kept && n && n->stem == was[0].stem && d.learned().links.size() == was.size() + 1, "learning once more adds a pad and keeps all " + std::to_string(was.size()));
    d.undo();
    ok(!d.learning() && d.learned().links.size() == was.size() && !d.learned().of(slot), "Undo: the map before that");
    d.undo();
    ok(d.learned().of(slot), "and again: back");
    d.undo();
    // the same pads another time: nothing gets lost
    d.play(false); run(d, 1000, m.a->rate, {}, 0, l, r);
    d.learn(true); d.play(true);
    run(d, turn, m.a->rate, at, 0, l, r);
    d.learn(false);
    bool same = d.learned().links.size() == was.size();
    for (auto& k : was) { const auto* q = d.learned().of(k.pad); same &= q && q->slices == k.slices; }
    ok(same, "the same pads learned twice: the same map");
  }
  {  // Home: at 5 % less, then the home pad: from the next bar on the original, sample for sample, without a hit
    d.play(false); run(d, 1000, m.a->rate, {}, 0, l, r);
    d.follow(1); d.play(true);
    auto slow = at;
    for (auto& x : slow) x.first *= 1.06;
    std::erase_if(slow, [&](auto& x) { return x.first > 9; });
    d.macros().on(Macro::Gate, true);
    slow.push_back({9.3, homePad(d.learned(), 8, 8)});
    run(d, (int)(9.5 * fpb), m.a->rate, slow, 0, l, r);
    const double bpm = d.bpm();
    const bool waits = d.homing() && d.macros().on(Macro::Gate);
    const double b0 = d.beat();
    run(d, turn, m.a->rate, {}, 0, l, r);
    ok(waits && bpm < m.s.bpm * .985 && std::fabs(d.bpm() - m.s.bpm) < 1e-6 && !d.homing() && !d.macros().on(Macro::Gate), "Home waits for the bar, then the song has its own speed and no effects (" + num(bpm, 1) + ", then " + num(d.bpm(), 1) + ")");
    // where the song is now, from the end back
    const long long end = std::llround(d.beat() * fpb), all = (long long)l.size();
    int n = 0;
    long long looked = 0;
    for (long long i = (long long)((16 - b0) * fpb / .93); i < all - 200; ++i) {
      const long long q = ((end - all + i) % turn + turn) % turn;
      if (q > turn - 300 || q < 300) continue;  // the loop's seam
      ++looked; n += l[(size_t)i] != wantL[(size_t)q];
    }
    ok(looked > turn / 4 && n == 0, "all parts sound by themselves again: " + std::to_string(n) + " of " + std::to_string(looked) + " samples differ");
  }
  {  // strength
    auto level = [&](float vel) {
      Deck e;
      e.load(loop); e.restore(d.learned()); e.follow(0); e.band(false); e.play(true);
      l.assign((size_t)turn, 0); r = l;
      size_t k = 0;
      double sum = 0;
      for (int i = 0; i + 64 <= turn; i += 64) {
        while (k < at.size() && at[k].first * fpb < i + 64) e.hit(at[k++].second, vel, 0);
        e.mix(&l[(size_t)i], &r[(size_t)i], 64, m.a->rate, 0);
      }
      for (float x : l) sum += x * x;
      return 10 * std::log10(sum + 1e-12);
    };
    const double soft = level(.1f), a = level(.5f), b = level(.75f), hard = level(1);
    ok(soft < a - 8 && hard > a + 1 && a == b, "soft " + num(soft - a, 1) + " dB, hard +" + num(hard - a, 1) + " dB, and in between exactly the original");
  }
  d.forget();
  ok(d.learning() && d.learned().links.empty() && d.hits() == 0, "forgotten: it learns again");
  d.undo();
  ok(!d.learning() && d.learned().links.size() == links, "Undo brings the map back");
  d.forget();

  {  // a part is left out while it learns; in Perform it is played on free pads, offered, and mapped
    const int last = m.s.slices.back().stem;
    std::vector<std::pair<double, int>> known, both;
    std::map<int, int> notes;
    for (auto& x : m.s.slices) {
      if (x.stem != last) known.push_back({x.at, pad[{x.stem, x.kind}]});
      else if (!notes.count(x.note)) { const int n = (int)notes.size(); notes[x.note] = 38 + n % 2 + n / 2 * 8; }
    }
    std::sort(known.begin(), known.end());
    known.erase(std::unique(known.begin(), known.end()), known.end());
    both = known;
    for (auto& x : m.s.slices) if (x.stem == last) both.push_back({x.at, notes[x.note]});
    std::sort(both.begin(), both.end());
    both.erase(std::unique(both.begin(), both.end()), both.end());
    auto rounds = [&](const std::vector<std::pair<double, int>>& one, int n) { std::vector<std::pair<double, int>> o; for (int i = 0; i < n; ++i) for (auto& x : one) o.push_back({x.first + i * m.s.len, x.second}); return o; };
    Deck e;
    e.load(loop); e.follow(0); e.play(true);
    run(e, turn * 2, m.a->rate, rounds(known, 2), 0, l, r);
    e.learn(false);
    const size_t before = e.learned().links.size();
    e.play(false); run(e, 1000, m.a->rate, {}, 0, l, r); e.play(true);
    // every free pad has to sound: the rings open while it plays
    const int far = (int)std::ceil(8 * 32 / m.s.len);
    run(e, turn * far, m.a->rate, rounds(both, far), 0, l, r);
    ok(e.offer().any(), "a part played on free pads is offered: " + e.offer().shape.name() + ", " + std::to_string(e.offer().links.size()) + " pads of " + std::to_string(notes.size()));
    const auto was = e.learned().links;
    e.map();
    ok(!e.offer().any() && e.learned().links.size() > before, "mapped: " + std::to_string(before) + " pads, now " + std::to_string(e.learned().links.size()));
    bool kept = true;
    for (size_t i = 0; i < was.size(); ++i) kept &= e.learned().links[i].pad == was[i].pad && e.learned().links[i].slices == was[i].slices;
    ok(kept, "and the pads from before keep their sounds");
    e.heard();
    run(e, turn, m.a->rate, both, 0, l, r);
    ok(e.playing() && e.lost() == 0, "it goes on without a stop");
    e.play(false); run(e, 1000, m.a->rate, {}, 0, l, r); e.play(true);
    e.heard();
    run(e, turn, m.a->rate, both, .015, l, r);
    int n = 0;
    for (int i = (int)fpb; i < turn - 200; ++i) n += l[(size_t)i] != wantL[(size_t)i];
    ok(n == 0, "all pads together give the song back: " + std::to_string(n) + " samples differ after the first beat");
  }

  // another rate of the sound card
  for (double to : {48000., 96000., 32000.}) {
    auto s = std::make_shared<Stems>();
    s->rate = 44100; s->frames = 44100; s->seamless = true;
    s->stem.resize(1);
    for (int i = 0; i < 44100; ++i) { const double x = i / 44100. * 2 * 3.14159265358979; s->stem[0].l.push_back((float)(.3 * std::sin(1000 * x) + .3 * std::sin(9000 * x))); }
    auto one = std::make_shared<fn::perform::Loop>();
    one->stems = s; one->song.bpm = 120; one->song.len = 2;
    one->song.slices.push_back({0, 0, 0, -1, 0, 2, 1});
    Deck e;
    e.load(one); e.play(true);
    run(e, (int)(to * 1.5), to, {}, 0, l, r);
    double worst = 0;
    for (int i = 2000; i < (int)(to * 1.5); ++i) {  // also over the loop's end
      const double x = i / to * 2 * 3.14159265358979;
      worst = std::max(worst, std::fabs(l[(size_t)i] - .3 * std::sin(1000 * x) - .3 * std::sin(9000 * x)));
    }
    ok(worst < 3e-4, "to " + num(to, 0) + " Hz: " + num(20 * std::log10(worst + 1e-12), 0) + " dB off at worst");
  }
}

// adapting in Perform: made hits, no sound
// ---- the parts of a song, one after the other
static void parts() {
  std::printf("\nthe parts of a song, one after the other\n");
  const MadeLoop m = made(true, true, true), q = made(true, false, true);
  auto loop = [](const MadeLoop& x, const char* name) { auto l = std::make_shared<fn::perform::Loop>(); l->name = name; l->stems = x.a; l->song = x.s; l->varied = x.v; return l; };
  const auto A = loop(m, "A"), B = loop(m, "B"), C = loop(q, "C");
  const auto wantL = sum(*m.a, false), wantR = sum(*m.a, true), otherL = sum(*q.a, false);
  const int turn = (int)m.a->frames;
  const double fpb = m.a->rate * 60 / m.s.bpm;
  auto run = [&](Deck& d, int frames, double rate, std::vector<std::pair<double, int>> at, std::vector<float>& l, std::vector<float>& r, int block = 256, bool tick = true) {
    l.assign((size_t)frames, 0); r = l;
    std::sort(at.begin(), at.end());
    size_t k = 0;
    long long t = 1000000000;
    for (int i = 0; i < frames;) {
      const int n = std::min(block, frames - i);
      for (; k < at.size() && at[k].first * fpb < i; ++k) d.hit(at[k].second, .6f, t - (long long)((i - at[k].first * fpb) / rate * 1e9));
      d.mix(&l[(size_t)i], &r[(size_t)i], n, rate, t);
      if (tick) d.tick();
      i += n; t += (long long)(n / rate * 1e9);
    }
  };
  auto off = [&](const std::vector<float>& x, const std::vector<float>& want, int from, int n, int at = 0) { double w = 0; for (int i = 0; i < n; ++i) w = std::max(w, (double)std::fabs(x[(size_t)(from + i)] - want[(size_t)((i + at) % turn)])); return w; };
  std::vector<float> l, r;
  for (int block : {64, 1024}) {
    Deck d;
    d.load(A);
    d.after(B);
    d.play(true);
    run(d, turn * 2, m.a->rate, {}, l, r, block);
    const double a = off(l, wantL, 0, turn * 2), b = off(r, wantR, 0, turn * 2);
    ok(a < 1e-6 && b < 1e-6 && d.loop() == B && !d.coming(), "the next part comes in to the sample, blocks of " + std::to_string(block) + " (" + num(std::max(a, b) * 1e6, 2) + " millionths beside it), and loop() is " + d.loop()->name);
  }
  {
    Deck d;
    d.load(A);
    d.after(C);
    d.play(true);
    run(d, turn * 3, m.a->rate, {}, l, r);
    const double a = off(l, wantL, 0, turn - 132), b = off(l, otherL, turn, turn * 2);
    ok(a == 0 && b < 1e-6 && d.loop() == C, "another part: the first to its end, then the other, which goes round (" + num(b * 1e6, 2) + ")");
    d.after(A, {}, 4);
    run(d, turn, m.a->rate, {}, l, r);
    ok(off(l, otherL, 0, (int)(4 * fpb) - 132) == 0 && off(l, wantL, (int)(4 * fpb), turn - (int)(4 * fpb)) < 1e-6 && d.loop() == A, "a jump waits for the bar only");
    d.after(C); d.after(nullptr);
    run(d, turn * 2, m.a->rate, {}, l, r);
    ok(d.loop() == A, "called off: it stays");
    d.after(C);
    run(d, 2000, m.a->rate, {}, l, r);
    d.play(false);
    run(d, turn * 2, m.a->rate, {}, l, r);
    ok(d.loop() == A && off(l, std::vector<float>((size_t)turn), 2000, turn) == 0, "stopped: silence, and no part comes");
  }
  {
    Deck d;
    d.load(A); d.after(C); d.end(true);
    d.play(true);
    run(d, turn * 3, m.a->rate, {}, l, r);
    ok(!d.playing() && d.ended() && !d.ended() && d.loop() == C && off(l, otherL, turn, turn - 132) < 1e-6 && off(l, std::vector<float>((size_t)turn), turn * 2, turn) == 0, "the last part ends: it stops, and says so once");
    d.play(true);
    run(d, 4000, m.a->rate, {}, l, r);
    ok(d.playing() && off(l, otherL, 0, 4000) == 0, "and starts again");
  }
  {  // one pad for each kind, the map goes along; the hands are 15 ms early, also for the first beat of the next part
    std::map<std::pair<int, int>, int> pad;
    std::vector<std::pair<double, int>> at;
    for (auto& x : m.s.slices) {
      const auto key = std::make_pair(x.stem, x.kind * 1000 + x.note);
      if (!pad.count(key)) { const int n = (int)pad.size(); pad[key] = n % 4 + n / 4 * 8; }
      at.push_back({x.at, pad[key]});
    }
    Deck d;
    d.load(A);
    d.play(true);
    run(d, turn, m.a->rate, at, l, r);
    d.learn(false);
    const Learned map = d.learned();
    d.follow(0);
    d.play(false); run(d, 1000, m.a->rate, {}, l, r);
    Learned gone;
    d.left = [&](auto& was, const Learned& x) { if (was == A) gone = x; };
    d.after(B, map);
    d.play(true);
    std::vector<std::pair<double, int>> two;
    for (int k = 0; k < 2; ++k) for (auto& [b, p] : at) two.push_back({std::max(0., b + 16 * k - .03), p});
    d.heard();
    run(d, turn * 2, m.a->rate, two, l, r);
    const auto said = d.heard();
    int wrong = 0, first = 0;
    for (auto& h : said) wrong += h.kind != Plays::Song, first += h.beat < .05;
    ok(d.loop() == B && map.links.size() == pad.size() && gone.links.size() == map.links.size() && d.learned().links.size() == map.links.size(), "the map goes along: " + std::to_string(d.learned().links.size()) + " pads");
    ok(!wrong && said.size() == at.size(), "every hit of the next part is a hit of the song: " + std::to_string(said.size()) + " of " + std::to_string(at.size()) + ", " + std::to_string(wrong) + " not");
    ok(first == 2 && d.lost() == 0, "an early first beat is the next part's: " + std::to_string(first) + " sounds");
    double quiet = 9;  // the first beat sounds in both rounds alike
    double e0 = 0, e1 = 0;
    for (int i = 0; i < 8000; ++i) e0 += l[(size_t)i] * l[(size_t)i], e1 += l[(size_t)(turn + i)] * l[(size_t)(turn + i)];
    quiet = e1 / e0;
    ok(quiet > .8 && quiet < 1.25, "and it sounds as strong as the first time (" + num(quiet, 2) + ")");
    const double s0 = step({l.begin(), l.begin() + turn}), s1 = step({l.begin() + turn - 2000, l.end()});
    ok(s1 < s0 * 1.05, "no click: the largest step is " + num(s1, 3) + ", " + num(s0, 3) + " in the first part");
  }
  {  // a map taken to another part
    fn::perform::Loop a, b;
    a.stemNames = {"kick", "bass", "chords"}; b.stemNames = {"bass", "kick", "lead"};
    a.song.slices = {{0, 0, 0, -1, 0, 1}, {1, 0, 0, -1, 1, 1}, {2, 0, 0, -1, 2.5, 1}, {3, 1, 4, 36, 0, 1}, {4, 1, 4, 43, 1, 1}, {5, 2, 5, 128, 0, 4}};
    b.song.slices = {{0, 0, 4, 43, 0, 1}, {1, 0, 4, 36, 1, 1}, {2, 0, 4, 34, 2, 1}, {3, 1, 0, -1, 0, 1}, {4, 1, 0, -1, 2.5, 1}, {5, 2, 6, 72, 0, 1}};
    a.song.len = b.song.len = 4;
    Learned x;
    x.late = .01;
    x.links = {{0, 0, 0, -1, 1, {0, 1, 2}, {0, 1}}, {1, 1, 4, 36, 1, {3}, {}}, {2, 1, 4, 43, 1, {4}, {}}, {3, 2, 5, 128, 1, {5}, {}}};
    const Learned y = fn::perform::carried(a, x, b);
    const Link *kick = y.of(0), *low = y.of(1), *high = y.of(2);
    ok(y.links.size() == 3 && !y.of(3) && y.late == .01, "a map for another part: pads whose sound is not there are free");
    ok(kick && kick->stem == 1 && kick->slices == std::vector<int>{3, 4} && kick->heads == std::vector<int>{3}, "the kick stays the kick, and what followed by itself still does");
    ok(low && low->stem == 0 && low->slices == std::vector<int>{1, 2} && low->note == -1 && high && high->slices == std::vector<int>{0} && high->note == 43, "the bass notes stay, a new one goes to the nearest");
  }
  {  // a card at another rate, and the app's thread late
    Deck d;
    d.load(A); d.after(C); d.play(true);
    run(d, (int)(turn * 48000. / 44100 * 1.5), 48000, {}, l, r, 256, false);
    ok(d.loop() == A, "the app's thread has not looked yet");
    d.tick();
    ok(d.loop() == C && d.beat() > 7.5 && d.beat() < 8.5, "then it knows: " + d.loop()->name + ", beat " + num(d.beat()));
  }
}

// ---- what a rehearsal tells
static void rehearsing() {
  std::printf("\nwhat a rehearsal tells\n");
  Section s;
  s.len = 8;
  for (int b = 0; b < 8; ++b) s.slices.push_back({b, 0, 0, -1, (double)b, .5}), s.slices.push_back({10 + b, 1, 4, 36, (double)b, .5});  // kick and bass together
  for (int b = 0; b < 4; ++b) s.slices.push_back({20 + b, 2, 1, -1, b * 2 + 1., .5});
  Learned l;
  l.links = {{0, 0, 0, -1, .9f, {0, 1, 2, 3, 4, 5, 6, 7}, {}}, {8, 1, 4, 36, .9f, {10, 11, 12, 13, 14, 15, 16, 17}, {}}, {3, 2, 1, -1, .9f, {20, 21, 22, 23}, {}}};
  auto d = doubts(s, l);
  ok(d.size() == 1 && d[0].a == 0 && d[0].b == 8, "kick and bass always together: one question, the snare is none");
  Learned x = l;
  if (!d.empty()) swapped(x, d[0]);
  ok(x.of(0) && x.of(0)->stem == 1 && x.of(8)->stem == 0 && doubts(s, x).empty(), "the other way round, and it is not asked again");
  x = l;
  if (!d.empty()) confirmed(x, d[0]);
  ok(x.of(0)->stem == 0 && doubts(s, x).empty(), "as it is, and it is not asked again");

  Rehearsal r;
  r.load(&s);
  bool news = false;
  for (int round = 0; round < 3; ++round)
    for (double b = 0; b < 8; b += 1) {
      const double t = round * 8 + b;
      news |= r.look(l, t - .1);
      const int i = (int)b;
      if (!(round == 1 && i >= 5)) r.hit(l, i, t - .02);  // the kick a little early; the second time it stops in bar 2
      r.hit(l, 10 + i, t);
      if (i % 2) r.hit(l, 20 + i / 2, t + .05);           // the snare late
      if (round == 1 && i == 1) ok(news && r.last().of == 20 && r.last().hit == 20, "a round without a miss: " + std::to_string(r.last().hit) + " of " + std::to_string(r.last().of));
      if (round == 2 && i == 1) ok(r.last().missed == 3 && r.last().bar == 1 && r.last().slice >= 5 && r.last().slice <= 7, "then three missed, in bar " + std::to_string(r.last().bar + 1));
    }
  const auto& f = r.feel();
  ok(f.size() == 20 && std::fabs(f.at(1).off + .02) < 1e-9 && std::fabs(f.at(21).off - .05) < 1e-9 && std::fabs(f.at(12).off) < 1e-9, "how each part was played: the kick early, the snare late, the bass in its place");
  ok(std::fabs(f.at(0).off + .02) < 1e-9, "also over the end of the loop");
  for (int i = 0; i < 8; ++i) r.hit(l, i, 24 + i);
  ok(r.finish(l) && r.last().hit == 8 && r.last().missed == 12 && !r.finish(l), "left at its end, the last round counts: " + std::to_string(r.last().hit) + " of " + std::to_string(r.last().of));
  r.begin();
  ok(!r.look(l, 3) && !r.look(l, 5) && r.last().any(), "started again in the middle: no round is told that was not played");
}

static void adapting() {
  std::printf("\nadapting in Perform\n");
  using fn::perform::Adapt;
  using fn::perform::Adapting;
  // 4 bars: a kick on every beat (pad 0), a hat on every half (pad 1), a lead of two notes that no pad has
  Section s;
  s.len = 16; s.bpm = 120;
  std::vector<Vary> v;
  int id = 0;
  for (int b = 0; b < 16; ++b) {
    s.slices.push_back({id++, 0, 0, 36, (double)b, .5, 1});
    s.slices.push_back({id++, 0, 2, 42, b + .5, .5, 1});
  }
  const int lead = id;
  for (int b = 0; b < 16; b += 4) for (int k = 0; k < 2; ++k) s.slices.push_back({id++, 1, 6, 60 + k * 3, b + .75 + k * 1.5, .5, 1});
  int vid = 1000;
  for (auto& x : s.slices) for (float a : {.2f, .4f, .6f, .8f}) v.push_back({vid++, x.id, a});
  Learned l;
  for (int p = 0; p < 2; ++p) {
    Link k; k.pad = p; k.stem = 0; k.kind = p * 2; k.sure = 1;
    for (auto& x : s.slices) if (x.stem == 0 && x.kind == p * 2) k.slices.push_back(x.id);
    l.links.push_back(k);
  }
  l.shapes = shapesOf({0, 1}, 8, 8);
  {
    Adapt a;
    a.load(&s, v);
    for (int r = 0; r < 4; ++r) for (auto& x : s.slices) if (x.stem == 0)  // the hat hand 14 ms behind, both 9 ms ahead
      a.hit(l, x.kind ? 1 : 0, r * 16 + x.at + (-.009 + (x.kind ? .014 : 0)) * 2 + (r + x.at < .1 ? .02 : 0), 120, Plays::Song, x.id, -1, 1);
    const double d = a.bias()->late[1] - a.bias()->late[0];
    ok(std::fabs(d - .014 * 24 / 32) < .002 && std::fabs(a.late(1) - a.late(0) - .014) < .002, "timing: a pad 14 ms behind the other is known (" + num(d * 1000) + " ms taken out)");
    a.set({true, false, true, true});
    ok(a.bias()->late[0] == 0 && a.bias()->late[1] == 0, "Timing off: at once nothing is taken out");
    a.set({true, true, true, true});
    ok(std::fabs(a.bias()->late[1] - a.bias()->late[0] - d) < 1e-6, "on again: what was measured is still there");
    a.set({false, true, true, true});
    ok(a.bias()->late[1] == 0, "Adapt off: all of it");
  }
  {
    Adapt a;
    a.load(&s, v);
    Table t(s, l, v, 8, 8);
    auto play = [&](int pad, double beat) { const auto q = t.hit(pad, beat, 0, .5f, 128, a.bias().get()); a.hit(l, pad, beat, 120, q.kind, q.play[0].slice, q.play[0].vary, 1, q.base); return q.play[0]; };
    auto same = [](auto x, auto y) { return x.slice == y.slice && x.vary == y.vary; };
    const int one = freePads(l, 8, 8)[0].pad, two = freePads(l, 8, 8)[1].pad;
    const double at[] = {4.02, 4.52, 6.02};
    fn::perform::Play heard[3], now[3];
    for (int r = 0; r < 3; ++r) for (int i = 0; i < 3; ++i) heard[i] = play(one, r * 16 + at[i]);
    a.hold(one, true);
    bool still = a.held(one), apart = true;
    for (int r = 3; r < 9; ++r) for (int i = 0; i < 3; ++i) {
      still &= same(play(one, r * 16 + at[i]), heard[i]);
      apart &= !same(play(two, r * 16 + at[i]), heard[i]);
    }
    ok(still, "a pad that is held plays the same in every round");
    ok(apart, "and the pads beside it still play something else");
    const auto first = play(one, 9 * 16 + 9.02);
    ok(same(play(one, 10 * 16 + 9.02), first) && same(play(one, 13 * 16 + 9.02), first), "held at a new place too");
    a.set({true, true, false, true});
    ok(same(play(one, 14 * 16 + at[0]), heard[0]), "Variants off: what is held stays");
    a.set({true, true, true, true});
    int liked = 0;
    for (auto& x : a.bias()->like) liked += x > 0;
    ok(liked > 1, "what is held is a favourite in the whole part (" + std::to_string(liked) + " variations)");
    a.hold(one, false);
    for (int i = 0; i < 3; ++i) now[i] = play(one, 15 * 16 + at[i]);
    ok(!a.held(one) && !same(play(one, 16 * 16 + at[0]), now[0]), "let go: the next one again in the next round");
  }
  {
    auto rounds = [&](Adapt& a, int from, int to, bool steady) {
      bool news = false;
      Rng g{std::mt19937(5)};
      for (int r = from; r < to; ++r) {
        for (int b = 0; b < 16; b += 4) for (int k = 0; k < 2; ++k) a.hit(l, 26 + k, steady ? r * 16 + b + .75 + k * 1.5 + g.n(.02) : r * 16 + g.u() * 16, 120, Plays::Variation, lead, -1, 1);
        news |= a.look(l, r * 16 + 15.9);
      }
      return news;
    };
    Adapt a;
    a.load(&s, v);
    ok(!rounds(a, 0, 2, true), "shapes: two rounds are no shape yet");
    ok(rounds(a, 2, 4, true) && a.offer().shape.pads == std::vector<int>({26, 27}) && a.offer().links.size() == 2 && a.offer().links[0].stem == 1, "the third makes an offer: " + a.offer().shape.name());
    bool own = true;
    for (auto& k : a.offer().links) for (int x : k.slices) own &= x >= lead;
    ok(own, "it takes nothing from the pads that are mapped");
    a.refuse();
    ok(!a.offer().any() && !rounds(a, 4, 9, true), "refused: not offered again");
    Adapt b;
    b.load(&s, v);
    ok(!rounds(b, 0, 12, false), "hits all over the place: no offer");
    Adapt c;
    c.load(&s, v);
    c.set({true, true, true, false});
    ok(!rounds(c, 0, 6, true), "Shapes off: no offer");
    Adapt e;
    e.load(&s, v);
    rounds(e, 0, 4, true);
    ok(e.look(l, 16 * 12.) && !e.offer().any(), "no longer played: the offer goes");
  }
}

int main(int argc, char** argv) {
  int songs = 200;
  for (int i = 1; i + 1 < argc; ++i) if (!std::strcmp(argv[i], "--songs")) songs = std::atoi(argv[i + 1]);
  shapes();
  links(songs);
  replay(songs);
  same();
  atBar();
  following();
  sound();
  unclear();
  deck();
  parts();
  rehearsing();
  adapting();
  std::printf("\n%d checks, %d failed\n", gAll, gBad);
  return gBad ? 1 : 0;
}
