// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Grow: variations of a MIDI clip for the Push pads, as real notes and real device knobs, never as rendered sound. Rule based
// and made ahead: a bank of eight growers (columns) by seven steps (rows), each step further from the clip as it was.
// Build takes chances. Live makes "no surprises" variations only: nothing added that was not in the clip (no new notes, no new
// pitches outside the key, nothing louder), the bar's first notes and the lowest drum stay, knobs move a hair and only those
// of tone, space and length. safe() says whether a variation keeps to that; a Live bank holds no other.
// The same clip, settings and seed always give the same bank. No app, no drawing: everything here is tested alone.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fn::perform::grow {

struct Note {
  double s = 0, l = .25;  // beats from the clip's start
  int p = 60;
  float v = .8f;
  std::string extra;      // the app's own keys of the note (chance, ratchet, glide): they travel along
};

// what a knob does to the sound, by its name. None: Grow never moves it (level, pitch, resonance, feedback, drive ...)
enum class Role : uint8_t { None, Tone, Space, Length, Move };
Role roleOf(const std::string& name);

struct Knob { std::string id; Role role = Role::None; float v = 0; };  // v: 0..1

struct End { double at = 0; bool section = false; };  // where a phrase or a section of the song ends

struct Chord { double from = 0, to = 0; unsigned mask = 0; };  // what sounds around the clip from..to: pitch classes, bit 0 = C

struct Clip {
  std::vector<Note> notes;
  std::vector<Knob> knobs;
  double len = 4;
  double bar = 4;              // beats of a bar
  int root = 0;                // the key: 0 = C
  unsigned mask = 0xfff;       // pitch classes of the key, bit 0 = C
  bool drums = false;
  // the song around it. A bass line's `ties` are the kick hits it plays with: notes on them stay on them
  std::vector<double> ties;
  std::vector<Chord> harmony;  // the chord lane's chords, else what the other tracks play together
  std::vector<End> ends;       // inside the clip, rising; empty: its own end is one
  bool mid = false;            // with no ends: the clip stops inside a phrase (or repeats), nothing turns around there
};

enum class Grower : uint8_t { Near, Less, Answer, Rhythm, Melody, Sound, Yours, Wild };
constexpr int kGrowers = 8, kSteps = 7;
const char* name(Grower g);

struct Steer {
  float howFar = .5f, busy = .5f, loose = .15f, bright = .5f, space = .5f;  // busy, bright, space: .5 = as the clip is
  float identity = .5f;  // how much of what makes the clip itself stays as it is: its beats, accents and recurring notes
  bool live = false;
  bool keepRhythm = false, keepNotes = false, keepSound = false;
};

struct Child {
  std::vector<Note> notes;
  std::vector<float> knobs;  // one for each of the clip's knobs
  bool ok = false;           // false: nothing to offer here (the pad stays dark)
};

// Another clip of the song, whose rhythm "Yours" borrows.
struct Other { std::vector<double> onsets; double len = 4; };

Child grow(const Clip& c, Grower g, int step, const Steer& s, const std::vector<Other>& others, uint32_t seed);
// what a Live variation must keep to, against the clip it came from
bool safe(const Clip& c, const Child& v);
Child same(const Clip& c);  // the clip as it is

struct Bank {
  std::array<Child, kGrowers * kSteps> cell;  // by step * kGrowers + grower
  const Child& at(int grower, int step) const { return cell[(size_t)(step * kGrowers + grower)]; }
};
// The drop moves (the ones "Keep going into drop" offers, song/carry.h, here on one clip): they change only the end of the clip, or
// what leads to the first section end inside it. Each row up reaches further back; Live keeps to a bar at most. Nothing new is
// played: they repeat, thin or silence the clip's own hits, never louder
enum class DropMove : uint8_t { Echo, Returns, Thinner, GoesOn };
constexpr int kDropMoves = 4, kLiveDropRows = 3;
const char* name(DropMove m);
Child drop(const Clip& c, DropMove m, int row, bool live);
Bank drops(const Clip& origin, const Child& from, const Steer& s);  // columns 0..3 by DropMove, the others empty

// `origin` is the clip as it first was, `from` what the bank grows out of (the same, or a variation of it). In Live the origin
// is what safety is measured against.
Bank bank(const Clip& origin, const Child& from, const Steer& s, const std::vector<Other>& others, uint32_t seed);

}  // namespace fn::perform::grow
