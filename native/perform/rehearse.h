// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Push live performer: what a rehearsal tells. Two things, both on the app's thread, nothing that sounds depends on them:
//   doubts()   two sounds that always come together (kick and bass) can't be told apart by when they are hit: the map went by the
//              pads' places. Each such pair is a question: as it is, or the other way round?
//   Rehearsal  each round of the loop against the map: what was hit, which bar had the most misses and which part, and how far from
//              its place each part was played (the player's own timing, song/own_timing)
#pragma once
#include <map>
#include <string>
#include <vector>

#include "perform/links.h"

namespace fn::perform {

struct Doubt { int a = -1, b = -1; bool any() const { return a >= 0; } };  // two pads
// pairs whose sounds have the same moments. A pad that was confirmed (sure = 1) is in none
std::vector<Doubt> doubts(const Section& s, const Learned& l);
void swapped(Learned& l, const Doubt& d);    // the two pads change their sounds; both are confirmed then
void confirmed(Learned& l, const Doubt& d);

class Rehearsal {
 public:
  void load(const Section* s);                // the section must stay. Another loop, or another map: it begins again
  void begin() { fRound = -1; fFull = false; fGot.clear(); }  // the loop begins again: what was told stays
  void hit(const Learned& l, int slice, double beat);  // Plays::Song, the slice that was meant and when the finger came down (beat of the song)
  bool look(const Learned& l, double beat);   // now and then; true: a round is over, last() is new
  bool finish(const Learned& l);              // the loop is left at its end: its last round counts, too
  struct Round { int of = 0, hit = 0, bar = -1, missed = 0, slice = -1; bool any() const { return of > 0; } };  // bar: with the most misses, from 0; slice: one that was missed there
  const Round& last() const { return fLast; }
  int rounds() const { return fRounds; }      // told since it exists
  struct Feel { double off = 0; int n = 0; };  // beats from its place, over the last rounds
  const std::map<int, Feel>& feel() const { return fFeel; }  // by slice

 private:
  const Section* fSong = nullptr;
  void tell(const Learned& l);
  long long fRound = -1;
  bool fFull = false;                         // it was there from the round's beginning
  std::map<int, int> fGot;                    // slice -> hits, in this round
  Round fLast;
  int fRounds = 0;
  std::map<int, Feel> fFeel;
};

}  // namespace fn::perform
