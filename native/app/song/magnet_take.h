// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a take recorded through Key Magnet keeps both notes of every key: the one that was pressed (n.p) and the one
// that sounded. n.kmPlayed = [pressed, sounded, how]: how 0 or none = plays as it sounded, 1 = as it was pressed, 2 = Key Magnet
// decides again with the track's settings of now. It stands in the note, so every copy, version, link and saved song has it.
// The engine reads the same three numbers (engine/mix/scene_load.h).
#pragma once
#include <string>
#include <vector>

#include "value.h"

namespace fn::song {
class Song;

enum class TakeAs { Heard, Pressed, Now };

struct MagnetTake {
  int notes = 0;      // of the clip that come from such a take, and still have the pitch that was pressed
  int moved = 0;      // ... and sounded at another one
  TakeAs as = TakeAs::Heard;  // of the first
  bool mixed = false;
};
bool takeNote(const fm::Value& note, int& pressed, int& heard, TakeAs& as);  // false = the note is not one of a take
int heardElsewhere(const fm::Value& note, int pitch);  // where a note now at `pitch` sounds as its take was heard, -1 = at its own
MagnetTake magnetTake(const fm::Value& clip);
bool recallsTakes(const fm::Value& kmag);  // the track's Key Magnet plays a take's sounded notes
int setMagnetTake(Song& s, const std::vector<std::string>& clips, TakeAs as);  // one undo step; how many clips changed
int writeHeard(Song& s, const std::vector<std::string>& clips);  // the sounded notes become the clips' own

}  // namespace fn::song
