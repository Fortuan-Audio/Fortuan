// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a device of another app as Fortuan's device that comes closest (see foreign.h for the whole road).
// One rule per device of the other app, all in translate.cpp. A rule reads the numbers the file holds under the file's
// own names, writes a Fortuan device and says how close it is:
//   Same    the same thing, every setting carried
//   Close   Fortuan's device of that kind, the main settings carried; it can sound a little different
//   StandIn something plays so the notes are heard, but it is another sound
//   Left    nothing of it is in the song
// The rules are the place where the sound is matched: each one is checked against a recording from the other app
// (docs/imports/README.md says how).
#pragma once
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "imports/foreign.h"
#include "value.h"

namespace fn::imports {

enum class Grade { Same, Close, StandIn, Left };

// what an import says afterwards, in plain sentences
struct Report {
  std::string app;                      // "Ableton Live 12.2.7"
  std::map<std::string, int> same, close, standIn, left;  // a device's name -> how often
  std::vector<std::string> notes;       // other things that are not as they were
  double tempo = 120;                   // the song's at its start, for devices whose speed is in milliseconds
  int tracks = 0, clips = 0, notesN = 0, sounds = 0, soundsMissing = 0, autos = 0;
  std::vector<std::string> missing;     // the sounds that were not found, by name
  std::vector<std::string> lines() const;  // for the window after opening
};

struct Link {                            // a knob of the file's device moves this dial of ours
  std::string from, key;
  std::function<double(double)> conv;    // the file's value -> our value
};

struct Sound {                           // a sound a made device plays: the builder loads it and writes its id where `mark` stands
  std::string mark, file, name;
};

struct Made {
  const FDevice* src = nullptr;
  bool inst = false, noteFx = false;
  fm::Value value;                       // an effect {id, type, on, p}, an instrument {preset, ...}
  std::string id;                        // an effect's id
  std::vector<Link> links;
  std::vector<Sound> sounds;
  std::map<int, int> keys;               // a kit: the file's key -> the key that plays that pad here
  int shift = 0;                         // semitones its notes move by (a synth's octave, Live's Pitch)
  std::string plugKey, plugState;        // a plug-in: its settings for Song::setPlugState (raw bytes)
};

// the devices of a chain, in order. An instrument comes first when there is one
void translateChain(const std::vector<FDevice>& chain, bool wantsInstrument, std::vector<Made>& out, Report& rep);

}  // namespace fn::imports
