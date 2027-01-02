// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: where speakers and the seat would sound better (Ilja, 1 Jan 2027: "give suggestions to move the speakers a certain
// way to have better outcome ... even if they're mixed different type of speakers"; docs/native-ui/speaker-setups.md, "The window").
// Only arithmetic: the room is a plain box, its walls send the bass back (mirror images), and every move a person can make by hand
// is tried: one thing, straight on or to the side, up to 60 cm. So it is an estimate, and the app says so. Metres; x from the left
// wall, y from the wall in front of you, z from the floor. No screen, no engine: tests/speaker_advice_test.cpp.
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

namespace fn::place {
constexpr double kPi = 3.14159265358979;

// what a speaker is: typical values, used until the person types their own
struct Kind {
  const char *id, *name;
  double low;       // Hz, about where its bass ends
  double beam;      // degrees off its axis the highs stay even
  double behind;    // metres of air it wants behind it: panels and ribbons play backwards, too
  double from = 0, upto = 0;  // Hz: the part of the sound it starts with, 0 = no end
  double least = 0;           // Hz: lower notes than this can break it. Never less, whatever is typed
  bool driver = false;        // one driver of a speaker, on an amplifier of its own
};
inline const std::vector<Kind>& kinds() {
  static const std::vector<Kind> all = {
      {"monitor", "Studio monitor", 48, 20, 0.1},     {"hifi", "Hi-fi speaker", 45, 20, 0.1},   {"stage", "Stage speaker", 52, 30, 0.1},
      {"small", "Small or portable", 75, 30, 0.05},   {"panel", "Electrostatic panel", 42, 8, 0.9}, {"ribbon", "Open ribbon", 45, 12, 0.8},
      {"sub", "Subwoofer", 25, 180, 0.05, 0, 80},
      {"woofer", "Woofer alone", 38, 60, 0.1, 0, 300, 0, true}, {"mid", "Midrange alone", 300, 30, 0.1, 300, 3000, 100, true},
      {"tweeter", "Tweeter alone", 3000, 15, 0.1, 3000, 0, 1000, true},
  };
  return all;
}
inline const Kind& kind(const std::string& id) {
  for (const Kind& k : kinds()) if (id == k.id) return k;
  return kinds()[0];
}

enum Job { Left, Right, Both, BackLeft, BackRight, Bass, Alone };  // Both: left and right together; Alone: only tracks that are sent to it
struct Spot { double x = 0, y = 0, z = 1.2; };
struct Speaker { std::string kind = "monitor"; Job job = Left; Spot at; double turn = 0; bool stays = false; };  // turn: degrees from straight into the room, above 0 towards the right wall
struct Room { double w = 4, d = 4.5, h = 2.5; Spot seat{2, 2, 1.2}; bool seatStays = false; std::vector<Speaker> speakers; double wide = 0, deep = 0; };  // wide, deep: the audience, its middle is the seat; 0 = you alone
// where people sit: the seat, and with an audience four more, well inside its edges
inline std::vector<Spot> ears(const Room& r) {
  std::vector<Spot> v = {r.seat};
  if (r.wide > 0 || r.deep > 0) for (double x : {-0.35, 0.35}) for (double y : {-0.35, 0.35}) v.push_back({r.seat.x + x * r.wide, r.seat.y + y * r.deep, r.seat.z});
  return v;
}

inline double apart(const Spot& a, const Spot& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }
// where it stands as you see it: 0 = straight ahead, above 0 to your right, 180 behind you
inline double bearing(const Room& r, const Spot& s) { return std::atan2(s.x - r.seat.x, r.seat.y - s.y) * 180 / kPi; }
// the turn that aims it at the seat
inline double aimed(const Room& r, const Spot& s) { return std::atan2(r.seat.x - s.x, r.seat.y - s.y) * 180 / kPi; }
// the first that plays this; of several drivers the one with the bass
inline int first(const Room& r, Job j) {
  int any = -1;
  for (size_t i = 0; i < r.speakers.size(); ++i) if (r.speakers[i].job == j) { if (kind(r.speakers[i].kind).least == 0) return (int)i; if (any < 0) any = (int)i; }
  return any;
}
// two drivers of one speaker: they move together
inline bool together(const Speaker& a, const Speaker& b) { return a.job == b.job && (kind(a.kind).driver || kind(b.kind).driver) && std::hypot(a.at.x - b.at.x, a.at.y - b.at.y) < 0.6; }

// ---- the bass at the seat
constexpr int kTones = 46;
constexpr double toneHz(int i) { return 35 + 5.0 * i; }  // 35 to 260 Hz
// one speaker heard at the seat, for each tone, 1 = in the open at 1 m
inline void hear(const Room& r, const Speaker& s, std::complex<double>* out) {
  if (s.job == Alone || kind(s.kind).least > 0) { std::fill(out, out + kTones, 0.0); return; }  // nothing of the song itself
  constexpr double kBack = 0.88;  // how much of a bass wave a house's wall sends back
  constexpr double k0 = 2 * kPi * toneHz(0) / 343, step = 2 * kPi * 5 / 343;
  double back[16], re[kTones] = {}, im[kTones] = {};
  back[0] = 1;
  for (int i = 1; i < 16; ++i) back[i] = back[i - 1] * kBack;
  for (int nx = -2; nx <= 2; ++nx)
    for (int ny = -2; ny <= 2; ++ny)
      for (int nz = -1; nz <= 1; ++nz)
        for (int m = 0; m < 8; ++m) {
          const int px = m & 1, py = m >> 1 & 1, pz = m >> 2 & 1;
          const double dx = 2 * nx * r.w + (px ? -s.at.x : s.at.x) - r.seat.x, dy = 2 * ny * r.d + (py ? -s.at.y : s.at.y) - r.seat.y, dz = 2 * nz * r.h + (pz ? -s.at.z : s.at.z) - r.seat.z;
          const double way = std::max(0.2, std::sqrt(dx * dx + dy * dy + dz * dz));
          const int hits = std::abs(2 * nx - px) + std::abs(2 * ny - py) + std::abs(2 * nz - pz);
          const double c = std::cos(step * way), q = -std::sin(step * way);  // from one tone to the next: a turn
          double x = back[hits] / way * std::cos(k0 * way), y = -back[hits] / way * std::sin(k0 * way);
          for (int i = 0; i < kTones; ++i) {
            re[i] += x, im[i] += y;
            const double t = x * c - y * q;
            y = x * q + y * c, x = t;
          }
        }
  const double low = kind(s.kind).low;
  for (int i = 0; i < kTones; ++i) {
    const double q = std::pow(low / toneHz(i), 4), g = 1 / std::sqrt(1 + q * q);  // below its own end it plays little
    out[i] = {re[i] * g, im[i] * g};
  }
}
using Heard = std::vector<std::complex<double>>;  // kTones for each speaker
inline Heard hearAll(const Room& r) {  // one place after the other (ears())
  const auto at = ears(r);
  const size_t one = r.speakers.size() * kTones;
  Heard h(one * at.size());
  Room q = r;
  for (size_t k = 0; k < at.size(); ++k) { q.seat = at[k]; for (size_t i = 0; i < r.speakers.size(); ++i) hear(q, r.speakers[i], &h[k * one + i * kTones]); }
  return h;
}
// how uneven the bass is at the seat, dB (0 = a straight line)
inline double unevenAt(const Room& r, const std::complex<double>* h) {
  if (std::none_of(r.speakers.begin(), r.speakers.end(), [](const Speaker& s) { return s.job != Alone && kind(s.kind).least == 0; })) return 0;
  double low = 1e9;
  for (const Speaker& s : r.speakers) if (s.job != Alone && kind(s.kind).least == 0) low = std::min(low, kind(s.kind).low);
  double v[kTones];
  int from = 0;
  while (from < kTones - 8 && toneHz(from) < low * 1.1) ++from;  // what no speaker plays is nobody's fault
  for (int i = 0; i < kTones; ++i) {
    std::complex<double> both = 0;
    double power = 0;
    for (size_t k = 0; k < r.speakers.size(); ++k) { const auto x = h[k * kTones + (size_t)i]; both += x; power += std::norm(x); }
    v[i] = 10 * std::log10((toneHz(i) < 100 ? std::norm(both) : power) + 1e-9);  // deep bass is the same in both, higher up it is not
  }
  // each octave counts alike, and a dip narrower than the ear minds is smoothed over
  double mean = 0, all = 0, e = 0, s[kTones];
  for (int i = from; i < kTones; ++i) {
    const int wide = std::max(1, (int)std::lround(toneHz(i) * 0.06 / 5));
    double a = 0;
    int n = 0;
    for (int j = std::max(0, i - wide); j <= std::min(kTones - 1, i + wide); ++j) a += v[j], ++n;
    s[i] = a / n;
    mean += s[i] / toneHz(i), all += 1 / toneHz(i);
  }
  mean /= all;
  for (int i = from; i < kTones; ++i) e += (s[i] - mean) * (s[i] - mean) / toneHz(i);
  return std::sqrt(e / all);
}
// at every place people sit, the same mean for all
inline double uneven(const Room& r, const Heard& h) {
  const size_t one = r.speakers.size() * kTones, n = one ? h.size() / one : 0;
  double all = 0;
  for (size_t k = 0; k < n; ++k) { const double v = unevenAt(r, &h[k * one]); all += v * v; }
  return n ? std::sqrt(all / (double)n) : 0;
}
// the front row against the last one: how much louder, dB. Straight from the speakers, the room's own sound evens it out a little
inline double rows(const Room& r, double* front = nullptr) {
  double v[2] = {0, 0};
  for (int k = 0; k < 2; ++k) {
    for (const Speaker& s : r.speakers) if (s.job != Alone && s.job != Bass && s.kind != "sub") {
      const double way = std::max(0.3, apart(s.at, {std::clamp(s.at.x, r.seat.x - r.wide / 2, r.seat.x + r.wide / 2), r.seat.y + (k ? r.deep / 2 : -r.deep / 2), r.seat.z}));
      v[k] += 1 / (way * way);
    }
    v[k] = v[k] > 0 ? 10 * std::log10(v[k]) : 0;
  }
  if (front) *front = v[0];
  return v[0] - v[1];
}
// the one of the audience nearest to a speaker, metres
inline double nearestEar(const Room& r, const Speaker& s) { return apart(s.at, {std::clamp(s.at.x, r.seat.x - r.wide / 2, r.seat.x + r.wide / 2), std::clamp(s.at.y, r.seat.y - r.deep / 2, r.seat.y + r.deep / 2), r.seat.z}); }
// what else counts, in the same dB: the triangle, the same way from left and right, room behind panels, the seat off the walls
inline double shape(const Room& r) {
  double bad = 0;
  const int l = first(r, Left), q = first(r, Right);
  const auto over = [](double v, double free) { return std::max(0.0, std::fabs(v) - free); };
  if (l >= 0 && q >= 0) {
    const Spot &a = r.speakers[(size_t)l].at, &b = r.speakers[(size_t)q].at;
    bad += 0.12 * over((bearing(r, b) - bearing(r, a)) / 2 - 30, 4);       // 60 degrees between them
    bad += 0.06 * over(bearing(r, b) + bearing(r, a), 3);                  // you look at their middle
    bad += 0.05 * over((apart(a, r.seat) - apart(b, r.seat)) * 100, 2);        // the same way to you
    bad += 1.0 * over(a.x - (r.w - b.x), 0.15);                            // the same wall on both sides
  }
  for (const Speaker& s : r.speakers) {
    const double b = bearing(r, s.at), want = s.job == BackLeft ? -110 : s.job == BackRight ? 110 : 0;
    if (want != 0) bad += 0.03 * over(std::remainder(b - want, 360), 12);
    bad += 3 * std::max(0.0, kind(s.kind).behind - s.at.y) * (s.job == BackLeft || s.job == BackRight ? 0 : 1);
    bad += 4 * std::max(0.0, 0.8 - apart(s.at, r.seat)) * (s.job == Bass ? 0 : 1);
  }
  bad += 2 * std::max(0.0, 0.5 - (r.d - r.seat.y));
  return bad;
}

// ---- the one move that helps most
struct Move {
  enum What { None, Pair, One, Seat, Turn } what = None;
  int speaker = -1;                    // One and Turn
  double dx = 0, dy = 0, turn = 0;     // metres, as the right one of a pair moves (the left one mirrors dx); turn: where it should point
  double before = 0, after = 0;        // how uneven the bass is, dB
  double gain = 0;                     // all in all
  explicit operator bool() const { return what != None; }
  bool same(const Move& o) const { return what == o.what && speaker == o.speaker && std::fabs(dx - o.dx) < 0.01 && std::fabs(dy - o.dy) < 0.01 && std::fabs(turn - o.turn) < 1; }
};
inline Room moved(Room r, const Move& m) {
  const std::vector<Speaker> was = r.speakers;
  if (m.what == Move::Seat) r.seat.x += m.dx, r.seat.y += m.dy;
  if (m.what == Move::One && m.speaker < (int)r.speakers.size()) r.speakers[(size_t)m.speaker].at.x += m.dx, r.speakers[(size_t)m.speaker].at.y += m.dy;
  if (m.what == Move::Turn && m.speaker < (int)r.speakers.size()) r.speakers[(size_t)m.speaker].turn = m.turn;
  if (m.what == Move::Pair) {
    const int l = first(r, Left), q = first(r, Right);
    if (l >= 0 && q >= 0) r.speakers[(size_t)l].at.x -= m.dx, r.speakers[(size_t)l].at.y += m.dy, r.speakers[(size_t)q].at.x += m.dx, r.speakers[(size_t)q].at.y += m.dy;
  }
  for (size_t i = 0; i < was.size(); ++i) for (size_t k = 0; k < was.size(); ++k) {
    const double dx = r.speakers[i].at.x - was[i].at.x, dy = r.speakers[i].at.y - was[i].at.y, turn = r.speakers[i].turn - was[i].turn;
    if (i == k || (dx == 0 && dy == 0 && turn == 0) || !together(was[i], was[k]) || apart(r.speakers[k].at, was[k].at) > 0 || r.speakers[k].turn != was[k].turn) continue;
    r.speakers[k].at.x += dx, r.speakers[k].at.y += dy, r.speakers[k].turn += turn;
  }
  return r;
}
inline bool fits(const Room& r) {
  const auto in = [&](const Spot& s, double edge) { return s.x >= edge && s.x <= r.w - edge && s.y >= edge && s.y <= r.d - edge; };
  for (const Speaker& s : r.speakers) if (!in(s.at, 0.14)) return false;
  for (size_t i = 0; i < r.speakers.size(); ++i)
    for (size_t k = i + 1; k < r.speakers.size(); ++k) if (!together(r.speakers[i], r.speakers[k]) && std::hypot(r.speakers[i].at.x - r.speakers[k].at.x, r.speakers[i].at.y - r.speakers[k].at.y) < 0.25) return false;
  return r.seat.x - r.wide / 2 >= 0.3 - 1e-9 && r.seat.x + r.wide / 2 <= r.w - 0.3 + 1e-9 && r.seat.y - r.deep / 2 >= 0.3 - 1e-9 && r.seat.y + r.deep / 2 <= r.d - 0.3 + 1e-9;
}
// skip: moves the person said no to
inline Move best(const Room& r, const std::vector<Move>& skip = {}) {
  Move top;
  if (r.speakers.empty()) return top;
  const Heard now = hearAll(r);
  const double was = uneven(r, now), bad = was + shape(r);
  const auto wanted = [&](const Move& m) { return std::none_of(skip.begin(), skip.end(), [&](const Move& s) { return s.same(m); }); };
  // one that points past you: the cheapest move there is, so it goes first
  for (size_t i = 0; i < r.speakers.size(); ++i) {
    const Speaker& s = r.speakers[i];
    const double off = std::fabs(std::remainder(s.turn - aimed(r, s.at), 360));
    Move m;
    m.what = Move::Turn; m.speaker = (int)i; m.turn = std::round(aimed(r, s.at)); m.before = m.after = was; m.gain = off;
    if (!s.stays && off > kind(s.kind).beam && wanted(m) && off > top.gain) top = m;
  }
  if (top) return top;
  const int l = first(r, Left), q = first(r, Right);
  const bool pair = l >= 0 && q >= 0 && !r.speakers[(size_t)l].stays && !r.speakers[(size_t)q].stays;
  const auto attempt = [&](Move m) {
    const Room t = moved(r, m);
    if (!fits(t) || !wanted(m)) return;
    Heard h = now;
    const auto at = ears(t);
    Room here = t;
    for (size_t k = 0; k < at.size(); ++k) for (size_t i = 0; i < t.speakers.size(); ++i)
      if (m.what == Move::Seat || (m.what == Move::One && (int)i == m.speaker) || (m.what == Move::Pair && ((int)i == l || (int)i == q))) { here.seat = at[k]; hear(here, t.speakers[i], &h[(k * t.speakers.size() + i) * kTones]); }
    m.before = was;
    m.after = uneven(t, h);
    const double way = std::hypot(m.dx, m.dy);
    m.gain = bad - m.after - shape(t) - 0.3 * way - (m.what == Move::Pair ? 0.1 : 0);  // the shorter way, one thing rather than two, when it is nearly as good
    if (m.gain > std::max(0.35, top.gain)) top = m;
  };
  const bool crowd = r.wide > 0 || r.deep > 0;  // five places to listen from: fewer steps, so that a drag never waits for it
  for (double by : crowd ? std::vector<double>{0.25, 0.5} : std::vector<double>{0.1, 0.2, 0.3, 0.45, 0.6})
    for (int way = 0; way < 4; ++way) {
      Move m;
      m.dx = way == 0 ? by : way == 1 ? -by : 0;
      m.dy = way == 2 ? by : way == 3 ? -by : 0;
      if (!r.seatStays) { m.what = Move::Seat; attempt(m); }
      if (pair) { m.what = Move::Pair; attempt(m); }
      for (size_t i = 0; i < r.speakers.size(); ++i) if (!r.speakers[i].stays && kind(r.speakers[i].kind).least == 0) { m.what = Move::One; m.speaker = (int)i; attempt(m); }
      m.speaker = -1;
    }
  return top;
}

// ---- how loud, at most
// at the seat with full-scale sound, dB SPL: sens = dB at 1 W and 1 m, level = what Fortuan takes off (below 0)
inline double loudest(double sens, double watts, double metres, double level) { return sens + 10 * std::log10(std::max(watts, 0.01)) + level - 20 * std::log10(std::max(metres, 0.3)); }
// the most a speaker may get when its amplifier is stronger than it is: its own share, 3 dB under it
inline double most(double speakerWatts, double ampWatts) { return speakerWatts > 0 && ampWatts > speakerWatts ? 10 * std::log10(speakerWatts / ampWatts) - 3 : 0; }
// a start: as far apart as from you, in front, mirrored
inline void arrange(Room& r) {
  const double side = std::min(1.6, r.w * 0.45), y = std::min(0.4, r.d * 0.15);
  r.seat = {r.w / 2, std::min(r.d - 0.6, y + side * 0.866), 1.2};
  int others = 0;
  for (Speaker& s : r.speakers) {
    const double wide = std::min(1.5, r.w / 2 - 0.2);
    switch (s.job) {
      case Left: s.at = {r.w / 2 - side / 2, y, 1.2}; break;
      case Right: s.at = {r.w / 2 + side / 2, y, 1.2}; break;
      case BackLeft: s.at = {r.w / 2 - wide, std::min(r.d - 0.2, r.seat.y + wide * 0.36), 1.4}; break;
      case BackRight: s.at = {r.w / 2 + wide, std::min(r.d - 0.2, r.seat.y + wide * 0.36), 1.4}; break;
      case Bass: s.at = {r.w * 0.25, 0.3, 0.25}; break;
      case Alone:
      case Both: s.at = {std::min(r.w - 0.2, r.w / 2 + 0.3 * others++), y, 1.2}; break;
    }
    s.turn = std::round(aimed(r, s.at));
  }
}
}  // namespace fn::place
