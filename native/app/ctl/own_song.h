// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the open song as a loop for the pads (ctl/song_pads.h). No AI splits it: 421Thalamus renders the mix and, beside it,
// each kind of track alone (a drum kit: kick, snare, hats and the rest apart), and the notes say where the parts are.
//   planOwn  what will be rendered (app's thread, the song is only read)     OwnRender  renders it; done() comes from Engine::poll()
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ctl/song_maker.h"

namespace fn::song { class Song; class Engine; }

namespace fn::ctl {

struct OwnBars { std::string name; double from = 0; int beats = 0; double bpm = 120, at = 0; };  // song beats; at: seconds from the first of them
struct OwnPlan {
  std::string name;                // the song's
  bool whole = false;              // the arrangement: its parts play one after the other
  std::vector<OwnBars> bars;       // one after the other, without a gap
  unsigned scale = 0xfff;          // the caller's
  struct Part { std::string name, kind; std::vector<PadNote> notes;  // from bars[0]
              bool recorded = false; std::string scene, autoList; };
  std::vector<Part> parts;
  std::string scene, autoList;     // the mix
};
inline constexpr int kOwnBeats = 32;  // a loop is 8 bars of 4 at most

// What is meant: the loop while it is on, else the section at `at`, else 8 bars from there
OwnBars ownStretch(const song::Song& s, double at);
// The whole song: its sections, a long one in pieces of 8 bars; between them, or without any, 8 bars each
std::vector<OwnBars> ownArrangement(const song::Song& s);
bool planOwn(const song::Song& s, std::vector<OwnBars> bars, OwnPlan& out, std::string& err);

// How it was played from the pads, into the song's notes: each part's distance from its place, in beats
struct OwnTiming {
  double from = 0; int beats = 0;  // of the loop in the song
  struct Hit { std::string part; double at = 0, off = 0; };
  std::vector<Hit> hits;
  std::string song;                // its name: a loop of another song has nothing to say here
  std::string folder;              // of the loop it was played with
};
// one undo step; how many notes moved. 0: none, and why. What all hits have in common is the way to the ear, not the playing: it is left out
int keepTiming(song::Song& s, const std::vector<OwnTiming>& parts, std::string& err);

struct OwnSound {  // the files go with it
  OwnPlan plan; std::string mix; std::vector<std::string> files; double before = 0; long long seed = -1;  // WAV files; before: seconds in them ahead of bars[0]
  ~OwnSound();
};
// bars[k] with a bar ahead and behind. `pos`: the sample (from bars[0]) where they begin; to the next one by what was cut, not by the
// clock, so each begins where the one before ends. false: a file is missing. Any thread
bool readOwn(const OwnSound& s, size_t k, long long& pos, ai::Audio& mix, std::vector<PadPart>& parts, PadGround& g, std::string& err);

class OwnRender {
 public:
  using Done = std::function<void(std::shared_ptr<OwnSound>, std::string err)>;
  OwnRender(song::Engine& e, const song::Song& s, OwnPlan p, std::string dir, Done done, std::function<void()> ended = {});
  ~OwnRender();                    // stops what it began; `ended` comes once the engine is free again, done() no more
  double progress() const;

 private:
  struct State;
  static void next(std::shared_ptr<State> s);
  std::shared_ptr<State> fS;
};

}  // namespace fn::ctl
