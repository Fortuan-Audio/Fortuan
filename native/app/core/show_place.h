// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: after a crash or a power cut the song goes on where it was (2 Jan 2027, docs/native-ui/stage-safety.md).
//  - while the song plays, a small file in the settings folder ("playing.json") says which song, where, which part of Live and which
//    place in the set list: every 2 s, and at once when the part or the song changes. A thread of its own writes it;
//  - the next start offers "Continue at Bar 65" before anything else. One press (or Enter): the song opens without the splash and
//    plays from the start of that bar. It never plays by itself: nobody may be ready for the sound;
//  - a crash report waits until the show is over.
// What was edited since the last save comes back on its own (files/edit_safe.h).
#pragma once
#include <memory>
#include <string>

namespace fn {
class AppCore;

class ShowPlace {
 public:
  explicit ShowPlace(AppCore& app);
  ~ShowPlace();
  // ---- the start
  bool offers() const { return fHas; }   // the last run ended while a song played
  std::string button() const;            // "Continue at Bar 65"
  std::string words() const;             // "“Tour” was playing when Fortuan stopped."
  void choose(bool goesOn);              // what was pressed
  bool going() const { return fGoing; }  // the song is being opened to go on
  const std::string& path() const { return fP.path; }
  const std::string& kept() const { return fP.kept; }
  const std::string& name() const { return fP.name; }
  void started();                        // the songs of the last time are back
  // ---- every frame, and when a call asked for with Host::callLater comes back: next to nothing
  void step();
  void settle();                         // waits until the file is written (tests)

 private:
  struct Place {
    std::string path, kept, name, part, partName;
    double beat = 0, at = 0;             // at: seconds since 1970
    int bar = 1, set = -1, song = -1;
    bool live = false;
  };
  struct Writer;
  void note(bool now);
  void begin();
  AppCore& fA;
  Place fP;
  bool fHas = false, fGoing = false, fOnDisk = false, fReady = false, fReport = false;
  double fNext = 0, fSince = -1, fQuiet = -1;
  std::string fKey;                      // song, part and set place as last written
  std::unique_ptr<Writer> fW;
};

}  // namespace fn
