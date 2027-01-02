// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Push live performer: a loop between the pads and the sound card. The app's thread loads, learns and shows; whoever has the hit (the
// MIDI system's own thread) says so with hit(); the sound thread runs mix(). Nothing waits for anything: a hit goes through one ring,
// a newly learned Set through one slot and the one before back through another, what sounded comes back through a second ring.
// While it learns, the song plays as it is and the pads are silent. Then the pads play it.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "common/performed_clock.h"
#include "perform/adapt.h"
#include "perform/macros.h"
#include "perform/stage.h"

namespace fn::perform {

struct Loop {
  std::string name;
  std::shared_ptr<const Stems> stems;
  Section song;
  std::vector<Vary> varied;
  std::vector<std::string> stemNames;
};

// A map learned in one part of a song, for another part of it: a pad keeps its sound (the same stem, kind and note), and what is new
// there goes to the pad of that instrument whose note is nearest. Pads whose sound does not play in `to` are left out
Learned carried(const Loop& from, const Learned& map, const Loop& to);

// The loop's rate to the sound card's: 64 points of a windowed sinc, .7 ms. At the same rate nothing goes through it.
class Rate {
 public:
  void make(double from);   // app's thread: takes memory
  void clear();
  // Source frames already made beyond the next output sample, at the same filter centre used in run().
  double ahead() const { return fHave - (TAPS / 2 - 1) - fPos; }
  // `more(l, r, n)` fills n frames of the loop's rate
  template <class F> void run(float* l, float* r, int n, double to, F&& more);

 private:
  static constexpr int TAPS = 64, PHASES = 256, SIZE = 256;  // SIZE > TAPS + CHUNK
  static constexpr int CHUNK = 32;
  std::array<std::vector<float>, 2> fTable;  // to a higher rate, to a lower one
  std::array<float, SIZE * 2> fL{}, fR{};    // twice, so a stretch never wraps
  double fFrom = 44100, fPos = 0;            // of the next frame, behind fRead
  int fHave = 0, fAt = 0;                    // frames ready from fAt
};

class Deck {
 public:
  // ---- app's thread
  void load(std::shared_ptr<const Loop> l);  // stops; what was learned belongs to the loop before
  const std::shared_ptr<const Loop>& loop() const { return fLoop; }
  void play(bool on);                        // from the loop's first beat
  bool playing() const { return fWant.load(std::memory_order_relaxed); }
  void learn(bool on);                       // on: the song as it is, hits are kept; off: the pads play
  bool learning() const { return fLearning; }
  void forget();                             // the map is empty, it learns
  bool canUndo() const { return !fUndo.links.empty() || !fUndo.shapes.empty(); }
  void undo();                               // the map before the last forget() or learn(true); again: back
  void restore(Learned l);                   // a map that was kept: the pads play at once
  // The part of the song that comes next: where this loop ends (every = 0), or at the next multiple of `every` beats, to the sample.
  // tick() says true once it plays, and loop() is it. Null: this loop goes round
  void after(std::shared_ptr<const Loop> l, Learned known = {}, double every = 0);
  std::function<void(const std::shared_ptr<const Loop>&, const Learned&)> left;  // in tick(): the part that is over, and its map
  void end(bool on) { fEnd.store(on, std::memory_order_relaxed); }  // nothing comes: it stops where this loop ends
  bool ended() { return fEnded.exchange(false); }  // it did, since the last call
  void know(Learned l);  // the map of loop(), while it plays: Learn or Perform stays as it is
  const std::shared_ptr<const Loop>& coming() const { return fComing; }
  bool tick();                               // now and then: takes what was hit, learns; true: links or shapes are new
  const Learned& learned() const { return fLearned; }
  // adapting while it plays (adapt.h)
  void adapt(Adapting a) { fAdapt.set(a); }
  const Adapting& adapting() const { return fAdapt.get(); }
  const Offer& offer() const { return fAdapt.offer(); }  // a new shape that could be mapped
  void map();                                // yes: it joins the others, what was mapped stays as it is
  void refuse() { fAdapt.refuse(); }
  const Adapt& adapted() const { return fAdapt; }
  size_t hits() const { return fHits.size(); }  // since the loop or the learning began
  bool hold(int pad);                        // a free pad plays the same in every round, or the next one again; true: it is held now
  bool held(int pad) const { return fAdapt.held(pad); }
  struct Heard { int pad = 0; float vel = 0; double beat = 0; Plays::Kind kind = Plays::Nothing; int slice = -1, vary = -1, base = -1; };
  std::vector<Heard> heard();                // since the last call, in loop()

  // ---- any thread
  void shown(bool on) { fShown.store(on, std::memory_order_relaxed); }  // its pads are out: somebody may play
  bool shown() const { return fShown.load(std::memory_order_relaxed) || active(); }
  void hit(int pad, float vel, int64_t ns);  // ns: steady clock, when the finger came down
  // the pads of one column (pad % 8) choose an effect while its dial is held: they are not played. -1: all play, kAll: none does
  static constexpr int kAll = -2;
  void pick(int col) { fPick.store(col, std::memory_order_relaxed); }
  void follow(float f) { fFollow.store(f, std::memory_order_relaxed); }   // 0 the player is pulled .. 1 the song follows .. 2 more than that
  void reach(float x) { fReach.store(x, std::memory_order_relaxed); }
  void fixed(bool on) { fFixed.store(on, std::memory_order_relaxed); }  // every hit as loud as the original, however hard
  bool homing() const { return fHoming.load(std::memory_order_relaxed); }  // the home pad was hit, the bar is still to come
  void band(bool on) { fBand.store(on, std::memory_order_relaxed); }
  void rescue(bool on) { fRescue.store(on, std::memory_order_relaxed); }
  void atBar(bool on) { fAtBar.store(on, std::memory_order_relaxed); }  // the song changes speed at bar lines, not at once
  // free pads open up while you play: those beside yours first, a ring more after every 8 bars in which you played
  int open() const { return fOpen.load(std::memory_order_relaxed); }
  Macros& macros() { return fMacros; }       // the effects on the dials
  const Macros& macros() const { return fMacros; }
  void target(int stem) { fTarget.store(stem, std::memory_order_relaxed); }  // what they work on: one part, or -1: the whole song
  int target() const { return fTarget.load(std::memory_order_relaxed); }
  double beat() const { return fBeat.load(std::memory_order_relaxed); }   // of the song, goes on over the loop's end
  double bpm() const { return fBpm.load(std::memory_order_relaxed); }
  int lost() const { return fLost.load(std::memory_order_relaxed); }

  // ---- the sound thread
  bool active() const { return fWant.load(std::memory_order_relaxed) || fRuns.load(std::memory_order_relaxed); }
  al::PerformedClock beginBlock(double rate, int64_t ns);  // first output sample of the upcoming mix()
  void mix(float* l, float* r, int frames, double rate, int64_t ns);  // adds; ns: now, or 0
  // how it is played: hits that were played so far, how hard the newest was and its row (0 the lowest .. 1). Any thread
  uint32_t played(float& vel, float& high) const {
    const uint32_t n = fPlayed.load(std::memory_order_acquire);
    vel = fPlayedVel.load(std::memory_order_relaxed); high = fPlayedHigh.load(std::memory_order_relaxed);
    return n;
  }
  ~Deck();

 private:
  struct Turn { std::shared_ptr<const Loop> loop; std::unique_ptr<Set> set; std::unique_ptr<Rate> rate; std::shared_ptr<const Bias> bias; bool fresh = false; double every = 0; int part = 0; };  // fresh: from the first beat; every, part: after()
  void give(bool fresh);
  void arrive();
  void turnOver();
  bool prepareBlock();
  void make(float* l, float* r, int n);
  template <class T, int N> struct Ring {
    std::array<T, N> v{};
    std::atomic<uint32_t> w{0}, r{0};
    bool put(const T& x) { const uint32_t a = w.load(std::memory_order_relaxed); if (a - r.load(std::memory_order_acquire) >= N) return false; v[a % N] = x; w.store(a + 1, std::memory_order_release); return true; }
    bool take(T& x) { const uint32_t a = r.load(std::memory_order_relaxed); if (a == w.load(std::memory_order_acquire)) return false; x = v[a % N]; r.store(a + 1, std::memory_order_release); return true; }
  };
  std::atomic<bool> fShown{false};
  struct Finger { int pad = 0; float vel = 0; int64_t ns = 0; };

  // app's thread
  std::shared_ptr<const Loop> fLoop;
  std::vector<Hit> fHits;
  std::vector<Heard> fHeard;
  Learned fLearned;
  Adapt fAdapt;
  bool fLearning = true;
  void relearn();
  void again();         // what is hit from now on is added to what is known
  Learned fBase, fUndo;
  size_t fLearnedAt = 0;
  double fLearnBeat = 0, fLookBeat = 0;
  int fNextShape = 1;
  uint32_t fStarts = 0;
  std::shared_ptr<const Loop> fComing;
  Learned fComingMap;
  int fPart = 0, fParts = 0;  // of fLoop, and the newest given to after()

  // between
  std::mutex fHitM;     // two keyboards at once; never the sound thread
  Ring<Finger, 256> fIn;
  struct Told { Heard h; uint32_t start = 0; int part = 0; };
  Ring<Told, 512> fOut;
  std::atomic<Turn*> fNext{nullptr}, fBack{nullptr}, fThen{nullptr}, fThenBack{nullptr};
  std::atomic<int> fPlaying{0};  // part
  std::atomic<bool> fWant{false}, fRuns{false}, fBand{true}, fRescue{false}, fAtBar{false}, fFixed{false}, fHoming{false}, fEnd{false}, fEnded{false};
  std::atomic<float> fFollow{1}, fReach{.5f};
  std::atomic<double> fBeat{0}, fBpm{0};
  std::atomic<uint32_t> fSaid{0}, fPlayed{0};
  std::atomic<float> fPlayedVel{0}, fPlayedHigh{0};
  std::atomic<int> fLost{0}, fOpen{1}, fTarget{-1}, fPick{-1};

  // the sound thread
  Turn* fTurn = nullptr;
  Stage fStage, fLeft;       // fLeft: the part before, while it goes out
  Turn *fAfter = nullptr, *fLeaving = nullptr;
  bool fEnding = false;
  Macros fMacros;
  int fApart = -1;      // the part the effects work on now
  bool fPrepared = false, fBlockWant = false;  // beginBlock and mix run on the same thread
  al::SteadyTempo fTempo;  // what effects go by
  float fGain = 0;
  int fHomed = 0;
  uint32_t fStart = 0;
  static constexpr double OPENS = 32;  // beats
  long long fOpens = -1;              // of OPENS beats, the last one with a hit
};

}  // namespace fn::perform
