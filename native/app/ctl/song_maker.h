// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a song file -> a loop for the pads (ctl/song_pads.h): finds the speed and where bar 1 is, splits the bars that are
// wanted into drums, bass and the rest, takes the kick out of the drums, cuts everything into parts and makes the variations. The parts
// add up to the song (44.1 kHz, 16 bit) sample for sample: what is played as it was is the song itself. One steady speed is assumed.
// The same as tools/push-loop (Python), which was measured on real songs. Not real-time code: on a thread of its own.
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "ai/audio.h"

namespace fn::ctl {

struct SongCut {
  std::string name;
  double start = -1;  // seconds: bar 1 of the loop is the beat nearest to it. < 0: the loudest bars
  int bars = 8;       // 4 when the song is too short
  double bpm = 0;     // 0: found
};
struct SongGrid { double bpm = 0, first = 0; int bars = 0; float steady = 0; };  // first: the sample of the loop's bar 1

// in: 44.1 kHz stereo. out: drums, bass, other, vocals, as long as `in`
using SongSplit = std::function<bool(const ai::Audio& in, std::vector<ai::Audio>& out, std::string& err)>;

double songSpeed(const std::vector<float>& mono, double rate);  // beats a minute, 70..180
bool makePadSong(const ai::Audio& song, const SongCut& cut, const std::string& folder, const SongSplit& split,
                 const std::function<void(double)>& say, const std::atomic<bool>& cancel, SongGrid& grid, std::string& err);

// Your own song, as it stands in the app (ctl/own_song.h): each track's sound alone, and its notes. Nothing is guessed: the parts are
// the notes, and a variation stays in the song's key. The mix less the tracks is a part of its own ("rest"), so together they are the mix.
struct PadNote { double at = 0, len = 0; int pitch = 60; std::string clip = {}; int index = -1; };  // beats from the loop's start
struct PadPart { std::string name, kind; ai::Audio sound; std::vector<PadNote> notes; bool recorded = true; };  // kind: kick snare hat perc bass chord lead vocal fx. Recorded, and no notes: cut on the beat
struct PadGround {
  std::string name;
  double bpm = 120, first = 0;  // first: the sample of the loop's first beat in the sounds; a bar at least lies before it and behind the end
  int beats = 32;
  unsigned scale = 0xfff;       // the notes of its key, bit 0 = C
  int most = 9;                 // variations of a part
};
inline constexpr int kChordNote = 128;  // Slice::note of the first chord: chords have numbers, not notes
bool makePadParts(const ai::Audio& mix, std::vector<PadPart> parts, const PadGround& g, const std::string& folder,
                  const std::function<void(double)>& say, const std::atomic<bool>& cancel, std::string& err, std::vector<std::vector<int>>* chords = nullptr);  // chords: shared by the parts of one song, so the same chord has the same number

}  // namespace fn::ctl
