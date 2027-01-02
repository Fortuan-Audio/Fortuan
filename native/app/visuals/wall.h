// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Visuals in the app. The command "Visuals on Second Screen" asks the platform for a window on the other
// screen; the notes played on the Push, a keyboard or the computer's keys go to the Show and to the video's Reel, and the
// window asks for a picture only while something moves. The video set is kept in the song, and the last one for new songs.
#pragma once
#include <string>
#include <vector>

#include "visuals/show.h"

namespace fn {
class AppCore;
namespace ui { class View; }
namespace visuals {

class Wall {
 public:
  explicit Wall(AppCore& app) : fApp(app) {}
  void install();           // the commands and the ear on the played notes
  bool on() const { return fOn; }
  void set(bool on);        // says so when there is no second screen
  void closed() { fOn = false; showPreview(); }  // the platform: its screen was unplugged
  void screensChanged();    // a screen came or went: asks once whether to start them on it
  void poke();              // the song started: the preview moves too
  ui::View* preview() const { return fPreview; }  // the small picture on the own screen, while they run
  bool needsFrame(double now) const;
  bool moving(double now) const;
  void draw(SkCanvas* c, float w, float h, double now);  // the second screen
  void drawPreview(SkCanvas* c, float w, float h);       // the same picture, small
  Show show;
  Reel reel;

  // ---- the setup (visuals/setup.cpp)
  void openSetup();
  Set& videos();                 // the song's set, read again when the song or an undo changed it
  void videosChanged();          // keep it, and show it
  void addClips(const std::vector<std::string>& paths);
  bool takesDrop(const std::vector<std::string>& paths, float x, float y);  // video files over the setup window (window points)
  void tryHit(const std::string& sound);  // rehearse without a Push
  std::vector<std::string> partNames() const;
  std::string words() const;  // the text on the picture now ("" = none)

 private:
  AppCore& fApp;
  bool fOn = false;
  std::string fScreen;  // the second screen that is there now ("" = none)
  ui::View* fPreview = nullptr;
  void showPreview();
  void drawTitle(SkCanvas* c, float w, float h) const;
  struct Heard { int pitch; float vel; bool drum; double age; SkColor track = 0; };
  std::vector<Heard> fHeard;  // since the last picture
  double fNow = 0;            // of the last picture
  double fBeatNow = 0;
  std::string fPartNow;
  const void* fSong = nullptr;  // whose set is loaded, and which value of it
  const void* fValue = nullptr;
  std::string fPref;
};

}  // namespace visuals
}  // namespace fn
