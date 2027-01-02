// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: does the microphone stand as it did in the old take? ("Same as last time"; docs/native-ui/same-as-last-time.md)
// Both are measured the same way and only a clear difference is told. What is sung may differ, so the limits are as wide as one
// voice differs from itself between two sentences (tools/same-take/check.cpp measured them on 25 recorded voices).
// The room: how steeply the sound falls when a syllable ends. Further from the microphone the room fills that gap. In a dead room
// there is nothing to fill it, so there only the level is told. Pure functions, they run on a job thread.
#pragma once
#include <string>
#include <vector>

#include "ai/audio.h"

namespace fn::ai {

struct TakeLook {
  double secs = 0;              // seconds with sound in them
  double level = -120;          // dB: the median loudness while it sounds
  double noise = -120;          // dB: between the phrases
  double fall = 0;              // dB in 40 ms, the steepest ends of syllables (negative)
  double low = 0, high = 0;     // dB against the middle: under 250 Hz, over 3 kHz
  bool ok() const { return secs >= 2.5; }
};
// how much two sentences of one voice at one place differ at most, 97 times in 100
constexpr double kTakeFall = 3.5, kTakeLevel = 4.5, kTakeNoise = 12, kTakeLow = 6, kTakeHigh = 7;
TakeLook lookAt(const Audio& a);

struct TakeDiff { std::string what, how; };    // "Louder", "by 6 dB"
// what differs now from the old take, the most useful first; empty = the same as far as it can be told
std::vector<TakeDiff> differs(const TakeLook& old, const TakeLook& now);

}  // namespace fn::ai
