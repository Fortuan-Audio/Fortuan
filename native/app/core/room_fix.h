// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: room correction in the normal version (Ilja, 27 Dec 2026: "connect a microphone and start doing room correction
// for the location that you're in or a venue"; docs/native-ui/room-correction.md). A place is what was heard at up to nine spots,
// the settings, and what came of them when Apply was pressed: that, and only that, sounds from then on, behind the master, on the
// output it was measured with. Measuring a spot again, or another setting, changes the curves on screen at once and the sound at
// the next Apply. The engine plays and hears the sweeps (engine/mix/np_room.h), dsp/al_roomsolve.h works out what to do,
// core/room_window.cpp shows it. Never in an export, a recording or the song's file; places are kept in rooms.json in the settings folder.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../dsp/al_roomsolve.h"
#include "core/room_kinds.h"

namespace fn {
class AppCore;
class PhoneMic;
namespace frame { struct Json; }

enum RoomAim { kAimSpeakers = 0, kAimAway = 1, kAimUp = 2 };  // where a microphone that hears one way points

struct RoomPlace {
  static constexpr int kMostSpots = 9;
  std::string name, output;               // the output's name, "" until something is measured
  std::string kind = "bedroom";           // core/room_kinds.h
  int who = 0;                            // 0 one seat, 1 a few people, 2 the whole room
  int count = 5;                          // spots asked for: 5, 7 or 9, as who hears it asks
  int speakers = 2;                       // 1 = a single box
  int target = 1;                         // 0 even, 1 warm (as the kind of room says), 2 more bass
  double amount = 1;                      // 0..1
  bool timing = false;                    // line up the phase of the speakers' crossovers: everything 25 ms later
  std::string mic = "omni", micName;      // al::room::micKinds(); the name of its own file
  al::room::Mic micCurve;                 // from that file
  struct Take { al::room::Spot aim[3]; };
  std::vector<Take> spots = std::vector<Take>(kMostSpots);  // a spot that was not measured has a fault
  std::string applied;                    // what Apply gave the engine, "" = never
  std::string same;                       // the same worked out again from what rooms.json keeps: rounding makes it differ a hair
  double loud = 0;                        // by how much that made it louder, dB
  al::room::Fit fit;                      // made of the above, never kept
  al::room::Spot spot(int i) const;       // its aims joined
};

struct RoomLive {                         // while it measures or listens
  int spot = -1, aim = 0, pass = 0, passes = 1, speaker = 0;
  bool check = false;                     // through the correction
  std::string step;                       // "quiet", "sweep", "work", "listen"
  bool rush = false;                      // noise plays, not the rising tone: every pitch at once, hz is 0
  double at = 0, hz = 0, peak = -120, rms = -120;  // 0..1 of all passes; dB
  std::vector<std::vector<double>> db;    // each speaker's curve so far, NAN where the sweep has not been
  std::vector<double> noise;              // the room alone
};

class RoomFix {
 public:
  explicit RoomFix(AppCore& app);
  ~RoomFix();
  std::function<void()> onChanged;        // anything the window shows
  std::function<void()> onLive;           // 25 times a second while it measures or listens: only live() changed

  // ---- places
  const std::vector<RoomPlace>& places() const { return fPlaces; }
  int now() const { return fNow; }        // -1 = none
  const RoomPlace* place() const { return fNow >= 0 ? &fPlaces[(size_t)fNow] : nullptr; }
  void add();                             // a new one, empty, with this one's settings
  void pick(int i);
  void rename(const std::string& name);
  void remove();

  // ---- settings of this place: the curves follow, the sound at Apply
  void setKind(const std::string& id);
  void setWho(int w);                     // and with it the number of spots: 5, 7 or 9
  void setCount(int n);
  void setSpeakers(int n);
  void setTarget(int t);
  void setAmount(double a, bool keep = true);
  void setTiming(bool on);
  void setMic(const std::string& id);
  bool setMicFile(const std::string& path);  // false = no curve in it; "" takes it away

  // ---- measuring: any spot, in any order, as often as you like
  void measure(int spot, int passes = 1, bool more = false, RoomAim aim = kAimSpeakers);  // more: added to what the spot has, else in its place
  void check(int spot = 0);               // one more sweep, through the correction as it is applied; checked() has it
  void stop();
  void resetSpot(int i);
  void resetAll();
  void listen(bool on);                   // only the microphone's level, live().peak
  bool measuring() const { return fMeasuring; }
  const RoomLive& live() const { return fLive; }
  const std::string& trouble() const { return fTrouble; }  // why the last sweep did not count
  // a phone as microphone, in place of the input (core/phone_mic.h). false: this build has no network
  bool usePhone(bool on);
  PhoneMic* phone() const { return fPhone.get(); }
  void pump();                            // what the network brought
  double level = -20;                     // dB, how loud the sweep is

  // ---- what a spot is worth
  int takes(int i, int aim = -1) const;   // how many sweeps are in it (-1: every aim)
  int grade(int i) const;                 // 0 not measured, 1 noisy, 2 fair, 3 good
  std::string hint(int i) const;          // something to do better, in a few words, or ""
  bool noise() const;                     // measured with noise: this microphone changes its loudness by itself, by its kind or caught at it
  bool aims() const;                      // this microphone hears one way: at speakers and away make a spot
  int measured() const;                   // how many of the spots asked for
  double spread() const;                  // dB by which the spots differ in the bass
  double worth(double* was = nullptr) const;  // dB off the target at a place nobody measured, and before (0 = fewer than three spots)
  const al::room::Spot& checked() const { return fChecked; }

  // ---- the sound
  bool canApply() const;                  // something new to apply
  bool applied() const;                   // this place has a correction
  bool stale() const { return applied() && canApply(); }  // measured or set differently since
  void apply();                           // and on
  bool on() const;                        // the setting room.on
  void setOn(bool on);
  void preview(bool on);                  // hear what is on screen before Apply
  bool previews() const { return fPreview; }
  void compare(bool without);             // without the correction, as loud as with it; ends with false
  bool compares() const { return fCompare; }
  bool heard() const { return !fSent.empty() && fSent != kNone; }  // it changes the sound now
  std::string why() const;                // on, and yet not heard: the reason in a few words; else ""

  void send(bool again = false);          // to the engine, if it differs from what that has
  void event(const frame::Json& j);       // {"ev":"roomsweep"}, {"ev":"roomlive"}

 private:
  static constexpr const char* kNone = "none";
  RoomPlace* mine() { return fNow >= 0 ? &fPlaces[(size_t)fNow] : nullptr; }
  void refit(RoomPlace& p) const;
  std::string line(const RoomPlace& p) const;
  void seat(const RoomPlace* p, const std::string& line);
  bool differs(const RoomPlace& p) const;
  void set(bool keep = true);             // a setting changed
  void changed();
  void sweep();
  void phoneGone();
  std::string input() const;              // the microphone, for the engine's line
  void fail(const std::string& why);
  void load();
  void save() const;
  AppCore& fA;
  std::unique_ptr<PhoneMic> fPhone;
  std::string fMicBefore;                 // the kind to go back to after the phone
  std::vector<RoomPlace> fPlaces;
  int fNow = -1;
  RoomLive fLive;
  al::room::Spot fNew, fChecked;          // the passes so far
  bool fMore = false, fMeasuring = false, fListen = false, fPreview = false, fCompare = false;
  std::string fTrouble, fSent, fSways;    // fSways: the input that was caught changing its loudness
};

void openRoomWindow(AppCore& app);        // open = it closes
void openRoomPhone();                     // in the open window: a phone as microphone, with its code
}  // namespace fn
