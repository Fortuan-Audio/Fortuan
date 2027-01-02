// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Live follows what you play (docs/native-ui/play-goes.md). You play the riff of another part over the one that goes
// round; once it is clear which part it is (song/part_ear.h), that part takes over at the next bar line, at the bar you are in.
// Only while Live plays and nothing waits. What you click always wins, and Live: stay in this part calls it off.
#pragma once
#include <string>

#include "song/live_play.h"
#include "song/part_ear.h"

namespace fn::song {

class PlayGoes {
 public:
  bool on = false;                     // the setting live.playGoes
  void songChanged() { fOld = true; }  // its notes are read again at the next note
  void heard(const LivePlay& p, int pitch, double beat);  // a played note, at the beat of the song it was heard at
  // after a note; true = a part was sent for. bps: beats a second now
  bool look(const Song& s, LivePlay& p, double bps);
  static void parts(const Song& s, std::vector<PartEar::Part>& out);

 private:
  double place(const LivePlay& p, double beat) const;  // beats since the playing part began, its rounds added up
  PartEar fEar;
  bool fOld = true, fNew = false, fSent = false;
  double fFull = -1e9;   // the last bar that was full when it asked
  uint32_t fNo = 0;                    // the part the notes were played over
};

}  // namespace fn::song
