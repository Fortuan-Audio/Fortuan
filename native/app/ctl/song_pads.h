// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a song played from the pads (the Push live performer, native/perform). It holds the deck that sounds beside the
// song, and the loops in "Push songs" in the settings folder: a folder each, with song.json, variations.json and their WAV files (32-bit
// float), as the song's own audio cut into parts. They are private files of whoever made them; the app brings none.
#pragma once
#include <array>
#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "ai/audio.h"
#include "ctl/own_song.h"
#include "perform/deck.h"
#include "perform/rehearse.h"

namespace fn::ctl {

// null and `err` when it can't be used
std::shared_ptr<const perform::Loop> readPadSong(const std::string& folder, std::string& err);

inline constexpr const char* kSongPadsName = "Shapeshift";  // working name (Ilja, 30 Dec 2026), may change: written here only

class SongPads {
 public:
  explicit SongPads(std::string dir) : fDir(std::move(dir)) {}
  ~SongPads();
  std::function<void(std::shared_ptr<perform::Deck>)> sounds;  // to the engine, once
  std::function<void()> routed;                                // the pads mean something else now

  bool on() const { return fOn; }
  void show(bool on);                 // on: the pads are the song's; off: it stops
  std::vector<std::string> songs() const;
  int at() const { return fAt; }
  void choose(int i);                 // reads it, on a thread of its own
  void open(const std::string& folder);
  bool loading() const { return fRead.valid(); }
  const std::string& error() const { return fErr; }
  const std::string& dir() const { return fDir; }
  // the map: which pad is which sound. It is kept beside the loop (map.json) and there again when the loop is opened
  void learn(bool on);                // Record: on = play along, what is hit is added; off = the pads play
  void forget();                      // empty; undo() brings it back
  void undo();
  bool canUndo() const { return ready() && fDeck->canUndo(); }
  bool hold(int pad);                 // a free pad keeps its variation, or takes the next one in each round again; true: held now

  // a song file cut into a loop (ctl/song_maker.h), on a thread of its own; then it opens. The loops there before stay
  enum class Step : int { None, Recording, Reading, Loading, Splitting, Cutting };
  using Split = std::function<bool(const ai::Audio& in, std::vector<ai::Audio>& out, const std::function<void(Step, double)>& say, const std::atomic<bool>& stop, std::string& err)>;
  Split split;                                                      // the app's stem splitter
  void make(const std::string& file, double start = -1);            // start: seconds, < 0: the loudest bars
  void again(double start) { if (!fSource.file.empty()) make(fSource.file, start); }  // the same song, other bars
  // the speed found can be half or double of what is meant, and a loop can be 4 bars: the same place, cut again
  static constexpr double kSlowest = 50, kFastest = 220;
  bool canScale(double k) const { return !fSource.file.empty() && fSource.bpm * k >= kSlowest && fSource.bpm * k <= kFastest; }
  void scaleSpeed(double k) { if (canScale(k) && !making()) recut(fSource.bpm * k, fSource.want); }
  void length(int bars) { if (!fSource.file.empty() && !making()) recut(fSource.set, bars); }
  // the song that is open in the app, its tracks rendered one by one: the loop that is on, else the section at the playhead
  std::function<std::unique_ptr<OwnRender>(bool whole, OwnRender::Done, std::string&)> record;
  void own(bool whole = false);       // whole: every section, one after the other
  // how it was played in Perform, into the open song's notes (an undo step of the song). Only for loops of the open song
  std::function<int(const std::vector<OwnTiming>&, std::string&)> timing;
  bool canKeepTiming() const;
  std::string keepTiming();            // what came of it, in words
  // the parts of a whole song (a folder with arrangement.json and a loop for each). They play in turn and end with the last; the map goes along
  struct Part { std::string folder, name; double beats = 0; };
  const std::vector<Part>& parts() const { return fParts; }
  int part() const { return fPart; }
  int next() const { return fNext; }   // the part that comes, -1: none
  bool jumps() const { return fGo >= 0; }
  void go(int k);                      // plays: at the next bar; stopped: at once
  bool stays() const { return fStay; }
  void stay(bool on);                  // this part goes round
  bool making() const { return fMake.valid() || fRender; }
  void stopMaking();
  Step step() const { return fRender ? Step::Recording : (Step)fStep.load(); }
  double done() const { return fRender ? fRender->progress() : fDone.load(); }                      // of this step, 0..1
  struct Source { std::string file, name; double secs = 0, from = 0, to = 0, bpm = 0; std::vector<float> peaks; double set = 0; int want = 8, bars = 8; };  // set: a speed chosen by hand (0: found); want: bars asked for  // the song that was cut last, and which bars
  const Source& source() const { return fSource; }

  bool tick();                        // app's thread, now and then; true: something to show
  bool ready() const { return fDeck->loop() != nullptr; }
  perform::Deck& deck() { return *fDeck; }
  const std::shared_ptr<perform::Deck>& shared() const { return fDeck; }

  // which effect stands under which thin button: row 0 the upper, 1 the lower. An effect stays in its row and on one button only
  perform::Macro slot(int dial, int row) const { return fSlot[(size_t)dial][(size_t)row]; }
  int dialOf(perform::Macro m) const;
  void put(int dial, int row, perform::Macro m);  // the two buttons change places; on or off stays with the button

  // adapting in Perform (perform/adapt.h): the same switches in the window and on the Push
  const perform::Adapting& adapting() const { return fAdapt; }
  void adapt(perform::Adapting a);
  std::function<void(const perform::Adapting&)> keep;  // to the settings
  // the song follows a new speed at once, or at the next bar line (follow_you.h)
  bool atBar() const { return fAtBar; }
  void atBar(bool on);
  std::function<void(bool)> keepBar;                   // to the settings
  // Fortuan leads (the song keeps its own time, as follow at 0) or follows the player, which is the standard
  bool leads() const { return fFollow < .005f; }
  void lead(bool on);
  std::function<void(bool)> keepLead;                  // to the settings
  void answer(bool map);                               // the shape on offer: it is mapped, or not offered again
  // rehearsing: a question about the map (two sounds that always come together), answered with answer() while no shape is on offer: yes = they change places
  perform::Doubt doubt() const { return fDeck->offer().any() || fDoubts.empty() || fDeck->learning() ? perform::Doubt{} : fDoubts[0]; }
  std::string askText() const;                         // "New shape: Row of 3, lead", or "Swap kick and bass?"; empty: nothing is asked
  const char* yesText() const { return doubt().any() ? "Swap" : "Map"; }
  const char* noText() const { return doubt().any() ? "Keep" : "Dismiss"; }
  const std::string& roundText() const { return fRound; }                       // "46 of 48 hits. Missed: snare, bar 6"; empty: no round was played
  std::string offerText() const;                       // "Row of 3, lead"; empty: none
  std::function<void()> changed;                       // the window: a switch moved or an offer came or went

  // the dials with Shift; from the third on they are switches, and the thin button above them too
  static constexpr int DIALS = 8;
  static const char* dialName(int i);
  std::string dialText(int i) const;
  void turn(int i, int clicks);
  void press(int i);
  void follow(float f);
  float follow() const { return fFollow; }

  // what a pad is, for its light. Meaning only: the look is made in push_song_light.h
  enum class Says : uint8_t { Empty, Heard, Learning, Linked, Next, Now, Variation, Held, Home, OffSong };
  struct Pad { Says says = Says::Empty; float level = 0; int stem = -1; int look = -1; };  // Next: level .5 a beat before, 1 half a beat before. Home: 1 until its bar comes. look: whose colour, a shape has one
  Pad pad(int i, double sinceHit) const;

 private:
  void learned();
  void save();
  void keepMap(const std::string& folder, const perform::Loop& l, const perform::Learned& m);
  std::string made(const OwnSound& s, std::string& err);
  void openPart(int k);
  void prepare();
  bool arrived();
  void requeue();
  std::vector<OwnTiming> played() const;
  perform::Learned mapFor(const std::string& folder, const perform::Loop& l) const;
  perform::Learned kept(const std::string& folder, const perform::Loop& l) const;
  std::string fFolder, fKept, fOpening;
  int fHome = -1;
  void flip(int i, bool on);
  bool flag(int i) const;
  perform::Adapting fAdapt;
  std::string fOffered;
  std::vector<perform::Doubt> fDoubts;
  perform::Rehearsal fRehearsal;
  int fRounds = 0;
  std::string fRound;                    // roundText()
  void told();
  bool takeHeard();
  std::shared_ptr<const perform::Loop> fRehearsed;
  std::string fRehearsedIn, fOwnSong;
  std::string fDir, fErr;
  std::shared_ptr<perform::Deck> fDeck = std::make_shared<perform::Deck>();
  std::future<std::pair<std::shared_ptr<const perform::Loop>, std::string>> fRead;
  void recut(double bpm, int bars);
  std::string place(const std::string& tmp, std::string name, double bpm, int beats, std::string& err) const;
  std::unique_ptr<OwnRender> fRender;
  std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
  struct Made { Source from; std::shared_ptr<const ai::Audio> sound; std::string folder, err, own; };
  std::future<Made> fMake;
  std::atomic<bool> fStopMake{false};
  std::atomic<int> fStep{0};
  std::atomic<float> fDone{0};
  Source fSource;
  std::shared_ptr<const ai::Audio> fSound;  // of fSource: other bars need no reading
  bool fOn = false, fTold = false;
  int fAt = 0;
  std::vector<Part> fParts;
  int fPart = 0, fNext = -1, fGo = -1;
  bool fStay = false, fQueuedJump = false, fMapped = false;  // fMapped: the map of this part was changed here
  std::future<std::pair<std::shared_ptr<const perform::Loop>, std::string>> fAhead;
  std::string fAheadOf;
  std::vector<OwnTiming> fPlayed;        // of the parts before this one
  double fOwnFrom = -1;                  // the loop's first beat in the open song; -1: it is not from one
  std::shared_ptr<const perform::Loop> fAheadLoop, fQueued, fWasLoop;
  perform::Learned fWasMap;              // of fWasLoop, the part before
  std::vector<std::pair<std::string, std::string>> fGone;  // maps that Clear took from the other parts
  float fFollow = 1, fReach = .5f;
  bool fAtBar = false;
  float fBefore = 1;  // the Follow value before Fortuan led
  bool fBand = true, fRescue = false;  // Ilja, 30 Dec 2026: a part you leave stays silent
  int fClicks = 0;
  std::array<std::array<perform::Macro, 2>, perform::kMacroDials> fSlot = [] {
    std::array<std::array<perform::Macro, 2>, perform::kMacroDials> a{};
    for (int d = 0; d < perform::kMacroDials; d++) a[(size_t)d] = {perform::macroAt(d, 0), perform::macroAt(d, 1)};
    return a;
  }();
  struct Known { int stem = -1, look = -1; float sure = 0; bool linked = false; int ring = 0; std::vector<double> at; };
  std::array<Known, 64> fKnown;
  std::array<perform::Deck::Heard, 64> fSaid;
};

}  // namespace fn::ctl
