// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Push live performer: the song follows the player ("reverse quantizing"). Two estimates run side by side: where the player is and how
// fast (a Kalman filter over the hits whose place in the song is known), and where the song is, whose speed is steered to the player.
// The song never jumps: only its speed changes. One fader, 0..2:
//   0 the song keeps its own time, the player is pulled to it    1 as played, the song goes with the player
//   between: shared    above 1: what is human in the playing grows; who plays perfectly gets a little sway
// When the speed changes: at once (as above), or at each bar line, one speed for the bar (atBar).
// It splits in two: song (0..2) and you (0..1, given to Table::hit). No memory is taken, nothing waits: safe on the sound thread.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace fn::perform {

class FollowYou {
 public:
  struct Fader { float song = 1, you = 0; };
  static Fader joined(float f) { f = std::clamp(f, 0.f, 2.f); return {f, std::max(0.f, 1 - f)}; }

  void start(double beat, double bpm) {
    fNominal = fHome = fRate = fSong = fSlow = bpm / 60;
    fAt = fPlayer = beat;
    fPp = 1e-3; fPr = sq(.04 * fNominal); fPpr = 0;
    fLean = 0; fSince = 0; fRun = 0; fLast = false; fA = fB = 0; fSpare = fMoves = 0;
    fBar = (long long)std::floor(beat / kBar); fHeld = fNominal;
  }
  // the song at another speed, by a knob: from here on this is its own speed
  void speed(double bpm) { fNominal = std::clamp(bpm, 20., 400.) / 60; fHome = fRate = fSlow = fHeld = fNominal; fPlayer = fAt; }
  // the same place, counted from a beat further on: what follows, in a part of the song that begins there
  void from(double beat, double bpm) {
    fAt -= beat; fPlayer -= beat;
    fBar = (long long)std::floor(fAt / kBar);
    const double k = std::clamp(bpm, 20., 400.) / 60 / fNominal;
    if (std::fabs(k - 1) < 1e-6) return;
    fNominal *= k; fHome *= k; fRate *= k; fSlow *= k; fHeld *= k; fSong *= k;
  }
  void fader(float song) { fFollow = std::clamp(song, 0.f, 2.f); }
  void atBar(bool on) {
    if (on && !fAtBar) fHeld = fSong, fBar = (long long)std::floor(fAt / kBar);
    fAtBar = on;
  }

  // the song goes on by dt seconds
  void go(double dt) {
    if (!(dt > 0)) return;
    fSince += dt;
    fSpare = std::max(0., fSpare - dt);
    const double gap = fPlayer - fAt;
    fPlayer += fRate * dt;
    // a player drifts: speed by about 0.5 % in a second, place by about 2 ms (more when it shows, see hit)
    const double qr = sq(.005 * fNominal) * dt, qp = sq(.002 * fNominal) * dt;
    fPp += 2 * fPpr * dt + fPr * dt * dt + qp; fPpr += fPr * dt; fPr += qr;
    fPr = std::min(fPr, sq(.15 * fNominal)); fPp = std::min(fPp, sq(.25));
    // Two who follow each other drift, a little in every bar (a loose hand: from 145 to 155 in three minutes). So a small difference leaks
    // away, back to the speed that was last meant; a clear one is meant, and becomes that speed.
    if (std::fabs(fRate / fHome - 1) > kMeant) fMoves = 4;
    if ((fMoves = std::max(0., fMoves - dt)) > 0) fHome += (fRate - fHome) * std::min(1., dt / .7);
    else fRate += (fHome - fRate) * std::min(1., dt / kLeak);
    fSlow += (fRate - fSlow) * std::min(1., dt / 4);

    const double g = std::min(1.f, fFollow), more = std::max(0.f, fFollow - 1);
    double r = fNominal + g * (fRate - fNominal) + g * std::clamp(gap * kPull, -.12 * fNominal, .12 * fNominal);
    if (more > 0) {  // two slow waves that never line up, a random walk in each, and the player's own leaning made larger
      fA += -fA * dt / 1.7 + noise() * std::sqrt(dt / 1.7); fB += -fB * dt / .45 + noise() * std::sqrt(dt / .45);
      r += more * fNominal * std::clamp(1.5 * (fRate / fSlow - 1) + .016 * fA + .013 * fB, -.08, .08);
    }
    if (fAtBar) {  // one speed per bar: the player's, plus what closes the gap over that bar
      if (const auto bar = (long long)std::floor(fAt / kBar); bar != fBar) {
        fBar = bar;
        const double steady = fNominal + g * (fRate - fNominal);
        fHeld = r - g * std::clamp(gap * kPull, -.12 * fNominal, .12 * fNominal) + g * std::clamp(gap * steady / kBar, -.12 * fNominal, .12 * fNominal);
      }
      r = g > 0 || more > 0 ? fHeld : fNominal;
    }
    r = std::clamp(r, .4 * fNominal, 2.2 * fNominal);
    fSong += (r - fSong) * std::min(1., dt / .03);  // no step in the speed
    fAt += fSong * dt;
  }

  // a hit whose place in the song is known. sure: 0..1; late: seconds the player always is behind (Learned::late)
  // ago: seconds since the finger came down (a block is handled at its end)
  // room: beats to half way to the next place it could have meant. A hit near that says nothing about the speed
  void hit(double place, double sure = 1, double late = 0, double ago = 0, double room = 1) {
    late += fLean;
    const double z = place + (late + ago) * fRate - fPlayer;
    sure *= std::clamp((.8 - std::fabs(z) / std::max(room, 1e-3)) / .4, 0., 1.);
    if (fSpare > 0) sure *= std::max(0., 1 - fSpare / kFill);
    if (std::fabs(z) > .6 || sure <= .02) return;  // another place in the song: not a matter of speed
    if (fSince < .025 && fLast) return;          // fingers of one stroke
    const double R = sq(.016 * fNominal) / sq(std::max(.2, sure));
    // three or more on one side by more than chance: the speed really changes, believe it sooner
    const double beyond = z / std::sqrt(fPp + R);
    fRun = beyond > .8 ? std::max(1, fRun + 1) : beyond < -.8 ? std::min(-1, fRun - 1) : 0;
    if (std::abs(fRun) >= 3) { fPr += sq(.03 * fNominal); fPp += sq(.01 * fNominal); }
    const double S = fPp + R, kp = fPp / S, kr = fPpr / S;
    fPlayer += kp * z;
    fRate = std::clamp(fRate + kr * z, .45 * fNominal, 2. * fNominal);
    const double pp = fPp, ppr = fPpr;
    fPp = (1 - kp) * pp; fPpr = (1 - kp) * ppr; fPr = std::max(1e-9, fPr - kr * ppr);
    // Two who follow each other run away together: a hand that is always 10 ms early, taken for haste, doubles the speed in three
    // minutes, because the player follows the song in turn. So what stays the same for seconds is a habit of the hand, not a wish;
    // unless the speed itself is changing: then being early or late is the message.
    const double off = (place + (late + ago) * fRate - fAt) / fSong;
    fLean = std::clamp(fLean - off * std::min(1., fSince / kHabit) / (1 + sq(sq((fRate / fSlow - 1) / kTurn))), -.04, .04);
    fSince = 0; fLast = true;
  }
  // a hit on a pad of the song that has no place in it: a fill. For a moment places are taken for chance
  void spare() { fSpare = kFill; }
  double lean() const { return fLean; }  // seconds, on top of Learned::late

  double beat() const { return fAt; }               // of the song
  double bpm() const { return fSong * 60; }
  double playerBpm() const { return fRate * 60; }
  double ahead() const { return (fPlayer - fAt) / fSong; }  // seconds the player is before the song

 private:
  static constexpr double kPull = 3;  // 1/s: how fast the song closes up
  static constexpr double kHabit = 4;  // s
  static constexpr double kTurn = .02;
  static constexpr double kMeant = .03, kLeak = 10;
  static constexpr double kFill = .8;  // s
  static constexpr double kBar = 4;    // beats
  static double sq(double x) { return x * x; }
  double noise() {  // about normal, the same each time
    double s = 0;
    for (int i = 0; i < 4; ++i) { fSeed ^= fSeed << 13; fSeed ^= fSeed >> 7; fSeed ^= fSeed << 17; s += (double)(fSeed >> 40) / (double)(1 << 24) - .5; }
    return s * 1.732;
  }
  double fHome = 2, fMoves = 0, fNominal = 2, fRate = 2, fSong = 2, fSlow = 2, fAt = 0, fPlayer = 0;
  double fPp = 1e-3, fPr = 1e-3, fPpr = 0;  // how unsure place and speed are
  double fSpare = 0, fLean = 0, fSince = 0, fA = 0, fB = 0;
  int fRun = 0;
  bool fLast = false, fAtBar = false;
  long long fBar = 0;
  double fHeld = 2;
  float fFollow = 1;
  uint64_t fSeed = 0x9E3779B97F4A7C15ull;
};

}  // namespace fn::perform
