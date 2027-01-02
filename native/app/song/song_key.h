// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the whole song to another key (number 36 of the shortcuts list, 24 Dec 2026). Every note of the tracks that
// take part moves by the same number of half steps, wherever it is kept (clips, their versions and takes, step clips, the
// Clips view, the Live pages, the Stash, archived tracks), and with them the chord lane, the song's key, and the devices of
// those tracks that hold a key of their own. Drums, casts and slices stay: there a note is a sound, not a pitch.
#pragma once
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "value.h"

namespace fn::song {
class Song;

// Why a track does not take part unless it is ticked: "" = it moves. offer = it can be ticked.
struct KeyStay {
  std::string why;
  bool offer = true;
};
KeyStay keyStay(const fm::Value& track);
// Groups, returns and buses have no notes; an audio track without a clip has nothing to move.
bool keyTrack(const fm::Value& track);

// The key the user chose for the song (S.prKey: the note editor, the Song key window, the Push). All that asks for "the
// song's key" asks here first and guesses from the notes only when none is chosen.
struct ChosenKey {
  int root = -1;        // 0 = C; -1 = none chosen
  bool minor = false;   // a minor third and no major one
  std::string scale;    // as the song writes it: "dorian", "major", …
};
ChosenKey chosenKey(const fm::Value& song);

// The key these notes (pitch, length in beats) fit best: Krumhansl's profiles, a long note counts for 4 beats at most.
// The one guess behind the assistant's tools, Start me a loop and "Fits this song"; each decides how good a fit it asks for.
struct HeardKey {
  int root = 0;       // 0 = C
  bool minor = false;
  double fit = -2;    // the correlation, -1..1
};
HeardKey keyFromNotes(const std::vector<std::pair<int, double>>& notes);

// How far everything was moved so far: the song and each track count their half steps ("kmv"), so a drag, a tick and Undo
// always know where they are, and a note is never rounded or cut off on the way.
int keyMoved(const fm::Value& songOrTrack);

// The room these tracks have from where they are now: no note leaves 0..127, no audio clip its 24 half steps.
struct KeyRoom {
  int lo = -127, hi = 127;
  std::string low, high;  // the track that ends the room there
};
KeyRoom keyRoom(const Song& s, const std::set<std::string>& tracks);
}  // namespace fn::song
