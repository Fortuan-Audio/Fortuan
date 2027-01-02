// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: your speakers (Ilja, 1 Jan 2027: "I can tell you which channels or which speakers, which type of speakers there
// are ... the wattage, how they're angled"; docs/native-ui/speaker-setups.md, "The window"). A setup is a room seen from above, its
// speakers, each on an output of a sound card, and the seat. Switched on, the engine gives each output its speaker's share of the
// song (engine/mix/np_cards.h), never above the setup's level limit. core/speaker_advice.h says what to move. Kept in speakers.json
// in the settings folder, never in a song; never in an export.
#pragma once
#include <array>
#include <functional>
#include <string>
#include <vector>

#include "core/speaker_advice.h"

namespace fn {
class AppCore;
namespace frame { struct Json; }
namespace ui { struct MenuItem; }

struct SpeakerSetup {
  static constexpr double kSafe = -12;    // dB: where a new speaker starts
  struct One {
    std::string id, name;                 // name: what the person calls it, its model
    std::string card;                     // "" = the main output
    int out = 0;                          // which output of that card, 0 = the first
    double watts = 0, sens = 0, amp = 0;  // 0 = not said. sens: dB at 1 W and 1 m; amp: its amplifier's watts
    double from = 0, upto = 0;            // Hz: the part of the sound it gets, 0 = no end (place::Kind::least holds whatever is typed)
    double trim = 0, later = 0;           // what lining up gave it: dB (0 or less), ms
    // what the microphone heard: how much further away it sounds than the nearest, in metres; its first push is a pull
    bool heard = false, flipped = false;
    double further = 0;
    std::vector<std::array<double, 3>> cuts;  // its own curve, as it was measured: Hz, dB (below 0), Q
    bool curved = false, stale = false;       // measured; and something moved since
  };
  std::string name = "Room 1", output;    // output: the main output it was made for, "" = not switched on yet
  place::Room room;                       // room.speakers[i] is where speaker i stands
  std::vector<One> speakers;
  double level = kSafe;                   // dB: nothing gets above it
  bool curves = true;                     // each speaker's own curve is heard
};

class SpeakerSet {
 public:
  explicit SpeakerSet(AppCore& app);
  std::function<void()> onChanged;
  static constexpr int kMost = 16;

  const std::vector<SpeakerSetup>& setups() const { return fSetups; }
  int now() const { return fNow; }
  const SpeakerSetup& setup() const { return fSetups[(size_t)fNow]; }
  void addSetup();
  void pick(int i);
  void rename(const std::string& name);
  void remove();

  void addPair();                         // left and right on the first two free outputs
  void addOne(place::Job job);
  void removeSpeaker(int i);
  void edit(const std::function<void(SpeakerSetup&)>& f, bool keep = true);  // keep: false while something is being dragged
  void mark();                            // before a move: undo() comes back here
  void undo();
  bool canUndo() const { return !fBefore.empty(); }

  bool on() const { return fOn; }
  void setOn(bool on);
  std::string why() const;                // on, and yet not in use: the reason; else ""
  const std::string& error(const std::string& id) const;  // why this speaker does not play, "" = it plays
  double limit() const;                   // dB: the level, or less where an amplifier is stronger than its speaker
  double loudest(int i) const;            // dB SPL at the seat with the loudest sound there is, 0 = not enough is known
  bool risky(int i) const;                // a driver that lows can break, on an output that plays the whole song when speakers are off: it stays silent
  bool clash(int i) const;                // another speaker has the same output

  place::Move advice() const { return fAdvice; }
  void accept();                          // the person moved it: the map follows
  void refuse();                          // not that one: the next best
  std::string advised() const;            // "Front speakers: 20 cm into the room"
  std::vector<std::string> notes() const; // what else is worth knowing, the most important first

  void find(int i);                       // soft noise from this one alone
  void lineUp();
  void measure();                         // a curve for each speaker, one after the other, from one microphone
  void stop();                            // the line-up or the measuring
  bool busy() const { return fLining || fCurving; }
  bool measuring() const { return fCurving; }
  bool curved() const;                    // any speaker has a curve
  std::string curvesWhy() const;          // measured and on, and yet not heard: the reason; else ""
  const std::string& note() const { return fNote; }
  void ask();
  void apply(bool again = false);
  void event(const frame::Json& j);       // {"ev":"speakerline"}, {"ev":"speakerroom"}

  // a track or a group to one speaker alone, or to a pair (docs/native-ui/speaker-setups.md, stage 2): four places at most in a song
  std::vector<ui::MenuItem> items(int track);
  std::string sentTo(int i) const;        // the tracks that go to this speaker, "" = none

  static std::string jobName(place::Job j);
  std::string title(int i) const;         // its name, or its job
  struct Output { std::string card, name; int out = 0; };
  std::vector<Output> outputs() const;    // every output of every card, the main one's first
  std::string outputName(int i) const;

 private:
  void load();
  void save() const;
  void changed(bool keep = true);
  void think();
  void take(const std::string& answer);
  bool ready(std::string& input);         // a microphone may listen now; input: which, for the command
  void sendCurves();
  struct Sent { int l = -1, r = -1; };    // both the same: one speaker gets left and right together
  Sent sent(const std::string& where) const;  // "3" or "3+4"; l < 0: there is no such speaker here
  std::vector<std::string> places() const;  // what the song asks for, in its order, the first four that are there
  void fetchCurves();                     // what was just measured
  bool wholeSong(const std::string& card, int out) const;
  void free(SpeakerSetup::One& s, bool risky = false) const;  // gives it an output nobody has
  AppCore& fA;
  std::vector<SpeakerSetup> fSetups;
  int fNow = 0, fNext = 1;
  bool fOn = false, fLining = false, fCurving = false, fAside = false, fSentAny = false;
  place::Move fAdvice;
  std::vector<place::Move> fRefused;
  std::vector<place::Room> fBefore;
  // fAside: subwoofers wait while the others are lined up
  std::vector<std::pair<std::string, std::string>> fErrors;
  std::string fSent, fNote, fCurvesSent, fRoutes;
};

void openSpeakersWindow(AppCore& app);    // open = it closes
}  // namespace fn
