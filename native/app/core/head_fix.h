// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: headphone correction without a head microphone (Ilja, 31 Dec 2026: "find ways for people who don't have it ...
// Be creative"; docs/native-ui/headphones.md). Each pair of headphones kept has a published curve of its model (OPRA, compiled in),
// what was matched by ear on it and on speakers (dsp/al_headfit.h does the sums), and the output it is for. It sounds only there,
// past every meter, never in an export. Kept in headphones.json in the settings folder.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "../dsp/al_headfit.h"

namespace fn {
class AppCore;
namespace frame { struct Json; }

struct HeadModel { std::string maker, model, by, bands; double pre = 0; std::string name() const { return maker + " " + model; } };

struct HeadSet {
  HeadModel model;                      // maker "" = headphones with no published curve
  std::string output;                   // the output's name they are plugged into
  double amount = 1;                    // 0..1
  double feed = 0.8;                    // crossfeed, 0..1: how much of the other side each ear gets
  al::head::Matches ears, speakers;     // rounds matched on them, and on speakers
  al::head::Lav lav;                    // what a microphone at the ear heard; once an ear has both, it counts in place of the matches
};

class HeadFix {
 public:
  explicit HeadFix(AppCore& app);
  std::function<void()> onChanged;

  // ---- the published curves
  const std::vector<HeadModel>& catalog();
  std::vector<int> search(const std::string& words, int most);  // every word somewhere in maker and model, any case

  // ---- the headphones kept
  const std::vector<HeadSet>& sets() const { return fSets; }
  int now() const { return fNow; }
  const HeadSet* set() const { return fNow >= 0 ? &fSets[(size_t)fNow] : nullptr; }
  void add(const HeadModel& m);         // for the output in use, and on
  void pick(int i);
  void remove();
  void setAmount(double a, bool keep = true);
  void useHere();                       // they are plugged into the output in use now
  void clearMatches();

  // ---- crossfeed: a little of each side in the other ear, as with speakers; also without a curve
  bool cross() const;                   // the setting head.cross
  void setCross(bool on);
  void setFeed(double a, bool keep = true);
  // to compare: the sound as it came, as loud as it is with the correction. Ends with the window
  bool without() const { return fWithout; }
  void setWithout(bool on);
  bool canCompare() const;              // something is added now

  // ---- the sound
  bool on() const;                      // the setting head.on
  void setOn(bool on);
  bool heard() const { return !fSent.empty() && fSent != kNone; }
  std::string why() const;              // on, and yet not heard: the reason; else ""
  std::vector<al::room::Bell> modelCurve() const;
  std::vector<al::room::Bell> fullCurve() const;  // model and ears together, amount taken into it
  void send(bool again = false);

  // ---- matching by ear: one band after the other, in chance order
  bool matching() const { return fStep >= 0; }
  bool onSpeakers() const { return fOnSpeakers; }
  int step() const { return fStep; }
  static int steps() { return al::head::kBands - 1; }
  int band() const { return matching() ? fOrder[(size_t)fStep] : al::head::kRef; }
  double gain() const { return fGain; }
  double level() const { return fLevel; }  // the 1 kHz noise, dB
  std::string begin(bool speakers);     // "" = it plays; else why not
  void nudge(double db);
  void louder(double db);               // both noises
  void same();                          // as loud: the next band
  void cancel();

 // ---- measuring with a microphone at the ear: one sweep for each ear and each of headphones and speakers
  bool measuring() const { return fEar >= 0; }
  std::string measure(int ear, bool speakers);  // "" = the sweep plays; else why not
  void stopMeasure();
  void clearMeasures();
  const std::string& measureTrouble() const { return fMeasureTrouble; }
  void event(const frame::Json& j);     // {"ev":"roomsweep"} while measuring

 private:
  static constexpr const char* kNone = "none";
  std::string out() const;
  std::string line(const std::vector<al::room::Bell>& v, double cross = 0) const;
  void tone();
  void changed();
  void load();
  void save() const;
  AppCore& fA;
  std::vector<HeadModel> fCatalog;
  std::vector<HeadSet> fSets;
  bool fWithout = false;
  int fNow = -1, fStep = -1, fEar = -1;
  bool fEarSpeakers = false;
  std::string fMeasureTrouble;
  bool fOnSpeakers = false;
  std::vector<int> fOrder;
  std::array<double, al::head::kBands> fRound{};
  double fGain = 0, fLevel = -34;
  unsigned fChance = 1;
  std::string fSent;
};

void openHeadWindow(AppCore& app);      // open = it closes
}  // namespace fn
