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

struct OwnPlan {
  std::string name;                // of the part: the section's, or its bars
  double from = 0, bpm = 120;      // song beats
  int beats = 0;
  unsigned scale = 0xfff;          // the caller's
  struct Part { std::string name, kind; std::vector<PadNote> notes; std::string scene, autoList; };
  std::vector<Part> parts;
  std::string scene, autoList;     // the mix
};
inline constexpr int kOwnBeats = 32;  // a loop is 8 bars of 4 at most

// The stretch that is meant: the loop while it is on, else the section at `at`, else 8 bars from there
void ownStretch(const song::Song& s, double at, double& from, double& to, std::string& name);
bool planOwn(const song::Song& s, double from, double to, OwnPlan& out, std::string& err);

struct OwnSound { OwnPlan plan; std::string mix; std::vector<std::string> files; double before = 0; long long seed = -1; };  // WAV files; before: seconds in them ahead of the loop
// false: a file is missing. Reads and deletes them. Any thread
bool readOwn(const OwnSound& s, ai::Audio& mix, std::vector<PadPart>& parts, PadGround& g, std::string& err);
void dropOwn(const OwnSound& s);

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
