// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Push live performer: the song in slices, played by the pads and by itself. One Stage makes the sound from the hits:
//   what no pad took over plays on (backing); a linked pad plays its slices; a free pad plays a variation.
//   Every stem is one line of sound: what starts in it ends what was sounding in it. So no voice can hang.
//   The clock follows the player (follow_you.h). Every slice starts on its beat: when the song goes faster the one before is cut,
//   when it goes slower the held part of a slice goes round, and long sounds are spliced where the wave looks the same. Nothing is
//   resampled, so the pitch stays, and at the song's own speed nothing is touched: every sample is the original's.
// Two slices side by side in the song that meet within 0.4 ms are one sound, without any fade.
// render() and hit() take no memory and never wait: they belong to the sound thread. The Set is made ahead on another thread.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "perform/follow_you.h"
#include "perform/links.h"

namespace fn::perform {

struct Sound {
  std::vector<float> l, r;       // r empty: mono
  int hold0 = 0, hold1 = 0;      // the part that may go round, from the sound's first sample; the same: none
  bool alike = true;             // its two ends resemble each other
};

struct Stems {  // the loop's audio, all at one rate; together the stems are the song
  double rate = 48000;
  long long frames = 0;          // of the loop
  long long pre = 0;             // samples in each stem before the loop's first beat (at least `lead`, unless seamless)
  int lead = 0;                  // a slice's sound begins this much before its beat; variations begin and end there too
  bool seamless = false;         // the loop's end runs into its own beginning
  std::vector<Sound> stem;       // by Slice::stem
  std::vector<std::pair<int, Sound>> varied;           // by Vary::id, rising
  std::vector<float> match;      // of each of them: as loud as what it stands for (matchVaried); empty: as they are
  struct Hold { int slice = 0, a = 0, b = 0; bool alike = true; };
  std::vector<Hold> holds;       // of the slices themselves, rising
};

// how much louder or softer each variation has to be to sound as loud as its original (ITU-R BS.1770 weighting). Once, before it is played
void matchVaried(Stems& a, const Section& s, const std::vector<Vary>& v);

// a hit's strength, 0..1, as gain. The middle is exactly 1: a normal hit gives the original's samples
inline float strength(float vel) {
  constexpr float lo = .45f, hi = .8f;
  vel = std::clamp(vel, 0.f, 1.f);
  return vel < lo ? std::pow(10.f, -.7f * (lo - vel) / lo) : vel > hi ? std::pow(10.f, .15f * (vel - hi) / (1 - hi)) : 1.f;  // -14 dB .. +3 dB
}

struct Set {  // everything the sound thread needs
  struct Seg { int slice = -1, stem = 0, kind = 0; long long from = 0, to = 0, hold0 = 0, hold1 = 0; bool alike = true, taken = false, large = false; int pad = -1; long long run = 0; };  // run: how far behind the hit it follows
  std::shared_ptr<const Stems> stems;
  Section song;
  Table table;
  double late = 0, fpb = 24000;
  std::vector<double> loud;               // of each stem: mean square
  std::vector<Seg> segs;                  // by stem, then place; side by side, they fill their stem
  std::vector<std::pair<int, int>> byId;  // slice id -> seg, rising
  std::array<float, Table::PADS> calm{};  // beats without a hit after which the song plays the pad's part again
  std::vector<int> first;                 // of each stem in segs, and one behind the last
  // null when the stems do not fit the song
  static std::unique_ptr<Set> make(std::shared_ptr<const Stems> a, Section s, const Learned& l, const std::vector<Vary>& v, int cols, int rows);
};

class Stage {
 public:
  static constexpr int STEMS = 16;
  void start(Set* s);                  // from the loop's first beat; the caller keeps the Set alive
  // Another part of the song comes in where this one is left, at beat `at`, to the sample: both run for a moment. enter() is called on
  // a copy of the stage that leave() is called on, `lead` and a chunk before `at` at least
  void enter(Set* s, double at);
  void leave(double at);
  void cut() { fLeaveAt = 0; for (auto& x : fLane) { x.left = true; for (auto& v : x.v) v.on = false; } }
  bool gone() const;                   // left, and nothing of it sounds any more
  void swap(Set* s);                   // the same song and stems, newly learned: nothing stops
  void fader(float f) { const auto x = FollowYou::joined(f); fader(x.song, x.you); }
  void fader(float song, float you) { fClock.fader(song); fYou = you; }
  void push(double bpm) { fClock.speed(bpm); }  // another speed by hand
  void atBar(bool on) { fClock.atBar(on); }    // the speed changes at bar lines only
  void band(bool on) { fBand = on; }     // off: only what the pads play is heard
  void reach(float x) { fReach = x; }    // how far the free pads go from the song: 0 near, .5 as the pad lies, 1 far
  void open(int ring) { fOpen = ring; }  // free pads up to this ring sound (Free::ring)
  void bias(const Bias* b, bool variants) { fBias = b; fBiasVary = variants; }  // what adapting changed (adapt.h); the caller keeps it alive
  void rescue(bool on) { fRescue = on; }  // a part whose pad is left alone for a while is played by the song again, until the next hit
  void strict(bool on) { fStrict = on; }  // a linked pad away from its moments: nothing
  struct Said { Plays::Kind kind = Plays::Nothing; double beat = 0; int slice = -1, vary = -1, base = -1; };
  Said hit(int pad, int at = 0, double ago = 0, float vel = .6f);  // at: frames into the next render(); ago: seconds since the finger came down
  void render(float* l, float* r, int frames) { render(l, r, frames, -1, l, r); }  // adds to l and r
  void render(float* l, float* r, int frames, int apart, float* al, float* ar);     // that stem to al and ar instead
  // on the next bar the song is back as it was: its own speed, all its parts, each until its pad is hit again
  void home();
  bool homing() const { return fHomeAt >= 0; }
  int homed() const { return fHomed; }  // how often it was
  double beat() const { return fClock.beat(); }
  double bpm() const { return fClock.bpm(); }
  double ahead() const { return fClock.ahead(); }
  int voices() const { int n = 0; for (auto& x : fLane) for (auto& v : x.v) n += v.on; return n; }
  long long splices() const { return fSplices; }
  long long holds() const { return fHolds; }
  long long lost() const { return fLost; }  // hits that found no room (never seen)

 private:
  static constexpr int CHUNK = 32;
  struct Voice {
    bool on = false, own = false;       // own: the stem's player began it
    int seg = -1;
    const Sound* var = nullptr;
    long long var0 = 0;                 // where the variation lies in the loop
    long long pos = 0, to = 0;          // in the loop
    long long hold0 = 0, hold1 = 0;
    bool alike = true;
    double ref = 0, slip = 0;           // the song frame its beginning belongs to; how far from it the pad was
    long long old = 0; int cross = 0, crossLen = 1; bool equal = false;  // a jump: the place it leaves, frames left
    int in = 0, inLen = 1;
    int out = 0, outLen = 0;            // outLen > 0: something else took the stem
    int ring = -1;                      // behind its end
    float gain = 1, goal = 1;
  };
  struct Due { bool on = false; long long frame = -1; double at = 0, ref = 0; int seg = 0; const Sound* var = nullptr; float gain = 1; };  // frame, or song frame `at`
  struct Lane {
    std::array<Voice, 6> v;
    int now = -1;
    std::array<Due, 24> due;
    double want = 0, have = 0;          // energy of the original and of what was played, the last seconds
    float fix() const;                  // so much louder or softer the next variation comes, that the stem stays as loud as the song's
    int next = 0; long long round = 0;  // the stem's own player: the seg it comes to
    bool left = false;
  };
  void lane(Lane& x, int stem, float* l, float* r, int n);
  void begin(Lane& x, int seg, const Sound* var, bool onBeat, double ref, double now, float gain = 1);
  void mix(Lane& x, int stem, float* l, float* r, int a, int b);
  void weigh(Lane& x, int stem, const float* l, const float* r, int n);
  void keepUp(Lane& x, int stem, double now, int n);
  void look(const Voice& v, int stem, long long p, float& l, float& r) const;
  bool goesOn(const Voice& v, const Set::Seg& g, long long p, int ahead) const;
  double turn() const { return fSet->song.len * fSet->fpb; }

  Set* fSet = nullptr;
  FollowYou fClock;
  float fYou = 0, fReach = .5f;
  int fOpen = Table::PADS;
  const Bias* fBias = nullptr;
  bool fBiasVary = true;
  bool fBand = true, fRescue = false, fStrict = false;
  std::array<double, Table::PADS> fLast{};  // the beat of each pad's last hit
  std::array<bool, Table::PADS> fBack{};    // the song plays this pad's part until it is hit
  struct Hold { double place = -1e18; float gain = 1; };
  std::array<Hold, Table::PADS> fHit{};     // each pad's last hit in the song: what follows it until the next hit comes by itself
  double fHomeAt = -1;                  // song frame of that bar
  int fHomed = 0;
  long long fLeaveAt = -1;              // song frame where the next part is
  double fSpeed = 1;
  long long fFrame = 0;                 // rendered since start
  std::array<Lane, STEMS> fLane;
  long long fSplices = 0, fHolds = 0, fLost = 0;
};

}  // namespace fn::perform
