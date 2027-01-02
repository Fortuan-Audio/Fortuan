// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Where speakers would sound better (core/speaker_advice.h): numbers alone, no window and no sound.
//   fortuan_native_speaker_advice_test     (exit 0 = every check passed)
#include <chrono>
#include <cstdio>

#include "core/speaker_advice.h"

using namespace fn::place;
static int fails = 0, checks = 0;
static void check(bool ok, const char* what, double a = 0, double b = 0) { ++checks; if (!ok) ++fails; std::printf("%s %s  %.2f %.2f\n", ok ? "ok  " : "FAIL", what, a, b); }
static Room pair(double w, double d) { Room r; r.w = w; r.d = d; r.speakers.resize(2); r.speakers[1].job = Right; arrange(r); return r; }
static double cost(const Room& r) { return uneven(r, hearAll(r)) + shape(r); }

int main() {
  {
    const Room r = pair(4, 4.5);
    const double angle = bearing(r, r.speakers[1].at) - bearing(r, r.speakers[0].at);
    check(std::fabs(angle - 60) < 1 && std::fabs(apart(r.speakers[0].at, r.seat) - apart(r.speakers[1].at, r.seat)) < 1e-9, "the start is an even triangle", angle);
    check(fits(r) && shape(r) < 0.3, "and it has nothing wrong", shape(r));
  }
  {  // in the open there is one way for the sound: 6 dB less for twice as far, and no dips
    Room r = pair(4000, 4000);
    r.h = 4000; r.speakers.resize(1);
    r.speakers[0].at = {2000, 1998, 2000}; r.seat = {2000, 2000, 2000}; r.speakers[0].kind = "sub";
    std::complex<double> a[kTones], b[kTones];
    hear(r, r.speakers[0], a);
    r.seat.y = 2002;
    hear(r, r.speakers[0], b);
    check(std::fabs(20 * std::log10(std::abs(a[15]) / std::abs(b[15])) - 6.02) < 0.3, "twice as far is 6 dB less", 20 * std::log10(std::abs(a[15]) / std::abs(b[15])));
  }
  {  // one wall behind the speaker: the first dip is where its way there and back is half a wave
    Room r = pair(4000, 4000);
    r.h = 4000; r.speakers.resize(1);
    r.speakers[0].at = {2000, 0.8, 2000}; r.seat = {2000, 3, 2000}; r.speakers[0].kind = "sub";
    std::complex<double> a[kTones];
    hear(r, r.speakers[0], a);
    int low = 0;
    for (int i = 0; i < kTones; ++i) if (std::abs(a[i]) < std::abs(a[low])) low = i;
    check(std::fabs(toneHz(low) - 343 / (4 * 0.8)) < 8, "the dip of the wall behind", toneHz(low), 343 / 3.2);
  }
  int helped = 0, rooms = 0;
  double slow = 0;
  for (double w : {3.0, 3.4, 4.0, 5.0}) for (double d : {3.5, 4.1, 5.5}) {
    Room r = pair(w, d);
    const double start = cost(r);
    double last = start;
    bool down = true;
    for (int step = 0; step < 6; ++step) {
      const auto t = std::chrono::steady_clock::now();
      const Move m = best(r);
      slow = std::max(slow, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
      if (!m) break;
      r = moved(r, m);
      const double c = cost(r);
      down = down && c < last && fits(r);
      last = c;
    }
    ++rooms;
    helped += last < start - 0.3;
    if (!down) check(false, "a move made it worse", w, d);
  }
  check(helped >= rooms / 2, "one move after the other makes most rooms better, none worse", helped, rooms);
  check(slow < 60, "a look for the best move is quick (ms)", slow);
  {
    Room r = pair(4, 4.5);
    r.speakers[1].at.x += 0.35;  // the right one too far out
    const double was = shape(r);
    const Move m = best(r);
    check(m && shape(moved(r, m)) < was, "an uneven pair: the move makes it more even", was, shape(moved(r, m)));
    for (Speaker& s : r.speakers) s.stays = true;
    const Move n = best(r);
    check(!n || n.what == Move::Seat, "speakers that can't move are left alone", n.what);
    r.seatStays = true;
    check(!best(r), "nothing can move: no advice");
  }
  {
    Room r = pair(4, 4.5);
    r.speakers[0].turn = 0;  // straight ahead, 30 degrees past the seat
    const Move m = best(r);
    check(m.what == Move::Turn && m.speaker == 0 && std::fabs(m.turn - 30) < 2, "one that points past you is turned first", m.turn);
    check(!best(r, {m}) || best(r, {m}).what != Move::Turn, "said no to: not offered again");
    r.speakers[0].turn = aimed(r, r.speakers[0].at);
    r.speakers[0].kind = r.speakers[1].kind = "panel";
    Room back = r;
    for (Speaker& s : back.speakers) s.at.y = 0.9;
    check(shape(r) - shape(back) > 0.5, "a panel close to the wall behind it counts as worse", shape(r), shape(back));
  }
  {  // a small speaker is not blamed for bass it can't play
    Room r = pair(3.4, 4.1);
    r.speakers.resize(1);
    r.speakers[0].job = Both; r.speakers[0].kind = "small";
    arrange(r);
    check(std::isfinite(cost(r)) && cost(r) < 12, "one small speaker", cost(r));
  }
  check(std::fabs(loudest(88, 100, 2, 0) - 102) < 0.1 && std::fabs(loudest(88, 100, 2, -12) - 90) < 0.1, "how loud at the seat", loudest(88, 100, 2, 0));
  check(most(100, 50) == 0 && std::fabs(most(50, 200) + 9.02) < 0.01, "an amplifier stronger than the speaker is held back", most(50, 200));
  {  // a speaker of two drivers, each on its own amplifier: one thing on the map
    Room r = pair(3.4, 4.1);
    const double alone = cost(r);
    for (int i = 0; i < 2; ++i) { Speaker t = r.speakers[(size_t)i]; t.kind = "tweeter"; r.speakers.insert(r.speakers.begin(), t); }
    check(std::fabs(cost(r) - alone) < 0.01 && kind(r.speakers[(size_t)first(r, Left)].kind).least == 0, "a tweeter changes nothing in the bass, and is not the one that is moved", cost(r), alone);
    Move m;
    m.what = Move::Pair; m.dx = 0.1; m.dy = 0.2;
    const Room t = moved(r, m);
    bool all = true;
    for (size_t i = 0; i < r.speakers.size(); ++i) all = all && std::fabs(t.speakers[i].at.y - r.speakers[i].at.y - 0.2) < 1e-9 && std::fabs(t.speakers[i].at.x - r.speakers[i].at.x - (r.speakers[i].job == Left ? -0.1 : 0.1)) < 1e-9;
    check(all, "its drivers move together, once");
    for (const Kind& k : kinds()) if (k.driver && std::string(k.id) == "tweeter") check(k.least >= 1000 && k.from >= k.least, "a tweeter never starts without its lower end", k.from);
  }
  {  // an audience: every place counts, the front row is the loudest
    Room r = pair(8, 12);
    r.seat = {4, 6, 1.6};
    check(ears(r).size() == 1 && std::fabs(rows(r)) < 1e-9, "you alone: one place, no rows");
    r.wide = 5, r.deep = 7;
    const double by = rows(r);
    check(ears(r).size() == 5 && by > 5 && by < 14, "the front row gets more than the last one", by);
    Room high = r;
    for (Speaker& s : high.speakers) s.at.z = 4;
    check(rows(high) < by - 2, "speakers hung higher even that out", rows(high), by);
    check(nearestEar(r, r.speakers[0]) < apart(r.speakers[0].at, r.seat), "who stands nearest counts for how loud it may get", nearestEar(r, r.speakers[0]));
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 6; ++i) { Speaker s = r.speakers[(size_t)(i % 2)]; s.at.y = 2 + i; r.speakers.push_back(s); }
    for (Speaker& s : r.speakers) s.turn = aimed(r, s.at);
    const Move m = best(r);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    check(ms < 1500, "eight speakers and an audience: worked out in time, ms", ms, m.what);
  }
  check(!best(Room()), "no speakers, no advice");
  std::printf("%d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
