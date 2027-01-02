// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Push live performer: what goes on adapting to the player in Perform. Three kinds, each with its own switch, and one for all:
//   Timing    how early or late each pad is hit against the others: the clock that follows the player leaves it out
//   Variants  a variation that is held, and those like it in the same part, come up sooner on the other free pads
//   Shapes    free pads played the same way for three rounds are offered as a new shape. Nothing is mapped before map()
// Free pads take the next variation in every round (Table::variation). A pad that is held plays what it played last, in every round.
// Everything here is the app's thread; the sound thread only reads Bias.
#pragma once
#include <atomic>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "perform/links.h"

namespace fn::perform {

struct Adapting {
  bool on = true, timing = true, variants = true, shapes = true;
  bool operator==(const Adapting&) const = default;
};
struct Offer { Shape shape; std::vector<Link> links; bool any() const { return !links.empty(); } };

class Adapt {
 public:
  struct Timing { double late = 0; int n = 0; };  // of a pad
  void load(const Section* s, const std::vector<Vary>& v);  // another loop: all is forgotten. The section must stay
  void mapped();                                            // learned anew: nothing is held any more
  std::map<int, Timing> timings() const { return fPads; }
  void timings(std::map<int, Timing> t) { fPads = std::move(t); show(); }  // the same hands, in another part of the song
  void start();                                             // the loop begins again: its rounds count from 0. What is held stays
  void set(Adapting a) { fSet = a; if (!shapes()) fOffer = {}; show(); }
  const Adapting& get() const { return fSet; }
  void hold(int pad, bool on);                              // a free pad plays the same in every round, as it did last
  bool held(int pad) const { return pad >= 0 && pad < Bias::PADS && fBias && fBias->held[(size_t)pad].load(std::memory_order_relaxed) >= 0; }
  // one hit in Perform, beat as Deck::Heard says it
  void hit(const Learned& l, int pad, double beat, double bpm, Plays::Kind kind, int slice, int vary, float vel, int base = -1);
  bool look(const Learned& l, double beat);                 // now and then; true: there is an offer, or it is gone
  const Offer& offer() const { return fOffer; }
  Offer take(std::vector<Hit>& hits);                       // yes: its links, and what was played for them
  void refuse();
  const std::shared_ptr<Bias>& bias() const { return fBias; }
  double late(int pad) const { const auto it = fPads.find(pad); return it == fPads.end() ? 0 : it->second.late; }  // seconds, measured (also when it is switched off)

 private:
  bool timing() const { return fSet.on && fSet.timing; }
  bool variants() const { return fSet.on && fSet.variants; }
  bool shapes() const { return fSet.on && fSet.shapes; }
  void show();
  void like(float keep);
  void newRound(long long r);
  struct Pin { int base = 0, id = 0; long long round = 0; };  // id: as in Bias::pin
  void favour(int id);
  const Section* fSong = nullptr;
  Adapting fSet;
  std::shared_ptr<Bias> fBias;
  std::map<int, Timing> fPads;
  std::vector<double> fRecent;                  // the last hits' distance from their places, seconds
  std::map<int, std::vector<Pin>> fPins;        // by pad: what it played where, last
  std::vector<Vary> fVary;
  std::vector<float> fLike;
  std::vector<Hit> fFree;                       // on free pads, the last rounds
  std::set<std::vector<int>> fRefused;
  Offer fOffer;
  long long fRound = 0;
};

}  // namespace fn::perform
