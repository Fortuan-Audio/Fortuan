// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a microphone that listens along during a show (Ilja, 1 Jan 2027: "a live audio engineer";
// docs/native-ui/listening-mic.md). It compares what the speakers do now with the soundcheck and says what differs. It changes
// nothing. What it heard is measured in the engine (thalamus/parts/showwatch.inc); here: the soundcheck that is kept
// (showcheck.json in the settings folder), the list of what was said, the window.
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace fn {
class AppCore;
namespace frame { struct Json; }

class ShowEar {
 public:
  explicit ShowEar(AppCore& app);
  ~ShowEar();
  std::function<void()> onChanged;
  static constexpr int kBands = 22;        // thirds of an octave from 63 Hz, as the engine has them

  void setOn(bool on);
  bool on() const { return fOn; }
  void soundcheck();                       // how it sounds now is how it should be
  void samePlace();                        // the microphone was not moved after all
  bool hasCheck() const { return !fCheck.empty(); }
  const std::string& checkedAt() const { return fWhen; }
  bool waits() const { return fWaits; }    // for enough sound to take the soundcheck
  bool moved() const { return fMoved; }

  struct Band { double db = 0; bool sure = false; };
  const std::vector<Band>& bands() const { return fBands; }  // against the soundcheck, empty = nothing to compare
  double level() const { return fLevel; }
  double peak() const { return fPeak; }    // the microphone's own level, dB
  std::string state() const;               // in a few words
  struct Said { std::string when, what, tip; };
  const std::vector<Said>& said() const { return fSaid; }    // the newest first
  const std::vector<Said>& now() const { return fNow; }      // what stands at this moment
  void event(const frame::Json& j);        // {"ev":"showwatch"}

  static Said words(const std::string& id, double db);

 private:
  void start();
  AppCore& fA;
  bool fOn = false, fWaits = false, fMoved = false, fCompares = false;
  std::string fState, fError, fCheck, fWhen;  // fCheck: as the engine takes it
  double fLevel = 0, fPeak = -120, fShare = 0;
  std::vector<Band> fBands;
  std::vector<Said> fSaid, fNow;
};

void openShowEar(AppCore& app);            // open = it closes
}  // namespace fn
