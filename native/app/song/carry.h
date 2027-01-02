// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: "Keep going into the drop" (wishes on the song, docs/native-ui/wishes.md). A marked build is carried over
// its end: the last pattern of each track goes on without a gap, and its knobs stay where the build ended instead of being
// reset by the new part.
#pragma once
#include <string>

#include "song/range_work.h"

namespace fn::song {

struct CarryDone {
  double from = 0, until = 0;  // song beats that were written (from < the range's end when a gap before it was closed)
  int tracks = 0, lanes = 0;   // tracks carried on, knobs held
  bool gap = false;            // there was a silence before the end and it was filled
  int left = 0;                // tracks left as they are: an effect drawn over its note's length
  double unit = 0;             // the longest stretch that repeats, beats
  std::string why;             // nothing done: why
};

// how far to carry from `b`: to the end of the section that starts or runs there, else eight bars
double carryUntil(const Song& s, double b);

// works on `w` only (write it with w.write, or read w.cl / w.pa). rise: the knobs go on moving for the first half
bool carryOn(RangeWork& w, const RangeSel& r, double until, bool rise, CarryDone& done);

// other ways into the drop, heard beside the user's own (each false: it would sound like nothing here, `w` is then not used)
bool carryEcho(RangeWork& w, const RangeSel& r, double until);  // only the last beat echoes on and fades
bool carryBack(RangeWork& w, const RangeSel& r, double until);  // silent at the drop, back after up to 4 bars
bool carryThin(RangeWork& w, const RangeSel& r, double until);  // carried with its off-beat notes left out, softer

// what was done, in words
std::string carrySaid(const Song& s, const CarryDone& d, double b, bool rise);

}  // namespace fn::song
