// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Grow on the pads. The clip's variations (perform/grow.h) stand on the 64 pads: the bottom row is the clip as
// it was, each column a grower, each row up further from it. A pad writes its notes and knobs into the clip, at the next bar
// while the song plays. Nothing regrows by itself, so a pad keeps its meaning. What you change by hand while a pad plays stays
// with that pad; on the bottom row it becomes the clip. The clip carries all of it (its key "grow"), so it is there next time.
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

#include "ctl/model.h"

namespace fn::ctl {

class GrowPads {
 public:
  explicit GrowPads(Model& m) : fM(m) {}
  std::string open(int track);        // "" = open; else why not
  void close();
  bool on() const { return fOn; }
  const std::string& clipName() const { return fName; }
  std::string heard() const;          // what it took from the song around the clip, "" = nothing to say

  static constexpr int ORIGINAL = -1;
  static constexpr int PAGE = perform::grow::kGrowers * perform::grow::kSteps;  // the drop moves' cells follow the variations'
  int cellOf(int pad) const { return pad < 8 ? ORIGINAL : pad - 8 + (fDrop ? PAGE : 0); }  // pad 0 = bottom left
  bool dropPage() const { return fDrop; }
  void dropPage(bool on) { fDrop = on; }
  bool offers(int pad) const;         // something happens when it is pressed
  bool kept(int pad) const { return pad >= 8 && fKept.count(cellOf(pad)) > 0; }
  int playing() const { return fPlaying; }  // a cell, ORIGINAL = the clip as it was
  int queued() const { return fQueued; }    // NONE = nothing waits
  static constexpr int NONE = -2;

  void press(int pad, double now);    // `now` in seconds
  // held for HOLD and heard: letting go brings back what played before (at the next bar while the song plays)
  static constexpr double HOLD = .5;
  void release(int pad, double now);
  void letGo(double now);             // the pads are taken away (mode change, unplug): a held one ends at once
  void keep(int pad);                 // kept or not: in Live only the kept ones are offered, when there are any
  std::string grow(int pad);          // the pads grow out of this one (Build)
  std::string back();                 // out of the one before again
  void tick();                        // the app's thread: a waiting pad starts at its bar
  void reread();                      // the clip was changed from outside (undo, an edit): take that in

  const perform::grow::Steer& steer() const { return fSteer; }
  static constexpr int DIALS = 6;
  static const char* dialName(int i);
  float dial(int i) const;
  bool turn(int i, int clicks);       // false: Live, the pads stay as they are
  void live(bool on);
  void lock(int what);                // 0 rhythm, 1 notes, 2 sound
  bool locked(int what) const;

 private:
  void make();                        // the bank anew
  void collect();                     // what was changed by hand since the last write
  void apply(int cell);
  perform::grow::Child shown(int cell) const;  // what a cell plays
  std::string saved(const perform::grow::Child& now) const;
  bool load(const std::string& text, const CGrow& g);

  Model& fM;
  bool fOn = false;
  std::string fClip, fName;
  int fTrack = -1;
  perform::grow::Clip fOrigin;
  perform::grow::Child fFrom, fLast;  // what the bank grows out of; what was written last
  std::vector<perform::grow::Child> fBefore;
  std::vector<perform::grow::Other> fOthers;
  perform::grow::Steer fSteer;
  perform::grow::Bank fBank, fDrops;
  bool fDrop = false;
  std::map<int, perform::grow::Child> fHeld;  // pads that no longer follow the dials
  std::set<int> fKept, fYours;        // marked with Select; changed by hand (unmarking must not lose that)
  std::vector<std::pair<int, perform::grow::Child>> fWritten;  // what was written, to know an undo from a change by hand
  int fDown = -1, fDownCell = NONE, fBackTo = ORIGINAL;  // the pad under your finger
  double fDownAt = 0;
  bool fStarted = false;              // it has been heard
  bool heldLong(double now) const { return fDown >= 0 && fStarted && now - fDownAt >= HOLD && fBackTo != fDownCell; }
  void go(int cell);                  // now, or at the next bar while the song plays
  int fPlaying = ORIGINAL, fQueued = NONE, fBar = 0;
  uint32_t fSeed = 1;
};

}  // namespace fn::ctl
