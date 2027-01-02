// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (Ilja, 23 Dec 2026): the transport bar after his picks from the proposal page.
//   - BottomBar: one row of smoked glass with no outline, with a left, a centre and a right part. As a Settings choice it
//     shows as three islands; the arrangement then shows and takes the pointer between them.
//   - PlayStop: Play and Stop in one button; the triangle turns into a square while the song plays.
//   - AskButton: the assistant as a speech bubble with its tail at the right.
//   - AutoPill: Back to automation, Record automation and an arrow for how it writes.
//   - BarShelf / ShelfGrip: a second row that comes up on demand. It holds the switches that left the bar, and what a narrow
//     window has no room for.
//   - MapHandle: a tab grown out of the bar's edge that shows and hides the Map.
// Cost (docs/perf/cpu-rules.md): nothing here owns a timer. A part moves on the window's frame clock (animate, Tween) only
// while it changes, paints its own small rectangle, and asks for no frame at rest. No light engine, no see-through faces.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "arrange/frame_bars.h"
#include "arrange/live_icons.h"
#include "core/ui/anim.h"

namespace fn::ui {

// the narrow arrow at a button's right that opens what belongs to it, always over the bar: it points up (down on the top row)
class ArrowButton : public WebButton {
 public:
  explicit ArrowButton(std::function<void()> click = {});

 protected:
  void picture(SkCanvas* c, const Ctx& x, const SkRect& r, SkColor ink) const override;
};

class BottomBar : public View {
 public:
  static constexpr float kH = 42, kPad = 8, kRadius = 13;
  static constexpr float kJoin = 18, kTight = 9;  // the least room between two islands' parts, and on one bar: as between two groups
  static constexpr float kApart = 13;             // more room before the first part of a group, for its line
  BottomBar();
  // A window too narrow for everything: these parts take their small form or go to the second row, one after the other,
  // until the bar fits. Nothing is lost.
  // saves = the points it frees; parts = what leaves the bar, so that is what it frees, measured before it folds
  struct Fold { float saves; std::function<void(bool)> set; std::vector<View*> parts; bool on = false; };
  std::vector<Fold> folds;
  View *gapL = nullptr, *gapR = nullptr;  // the free room between the islands
  // What belongs together (Ilja's pick of 28 Dec 2026): a thin line stands between two neighbours of different groups, wherever the
  // user put them, and nowhere else.
  std::vector<std::vector<const View*>> groups;
  const View *linkA = nullptr, *linkB = nullptr;  // two boxes a short line joins while they stand side by side (Mixer, loudness)
  int isleOf(const View* part) const;     // 0 left, 1 centre, 2 right; -1: not on the bar
  bool mayFold = true;                    // Settings > Look > Shrink the transport bar
  // Settings > Look > Bar as three islands. Off (the standard, Ilja 24 Dec 2026): one bar from edge to edge; its
  // left, centre and right part stand as on the islands, with free room between them.
  bool islands = false;
  void glassPanes(std::vector<SkRRect>& out) const override;
  std::vector<SkRect> isles() const;      // the glass panes, own points: the three islands, or the one bar
  std::vector<float> lines() const;       // where a line stands between two groups, own points
  int wanted() const;                     // how many folds the bar needs at its width
  int folded() const { int n = 0; for (auto& f : folds) n += f.on; return n; }
  bool tick(double) override;
  void paint(SkCanvas* c, const Ctx& x) override;
  bool hitSelf(SkPoint p) const override;
  std::function<void()> onEmptyRight;     // a right-click that no part of the bar took
  bool pointer(const PointerEvent& e, SkPoint p) override;

 private:
  int groupOf(const View* part) const;
  float join() const { return islands ? kJoin : kTight; }
  std::vector<const View*> starts() const;                       // the parts that begin a group right after another one
  float need(const std::vector<View*>& without = {}) const;      // how wide it has to be for what is on it
  float wantRoom() const;  // the left gap that puts the middle island in the middle of the window
  bool leftOff() const;    // the left gap is not where it should be
  float fRoom = -1;
  std::vector<const View*> fStarts;                              // those that have their room now
};

// The transport's buttons that can be on (Ilja's picks B4 and W2, 25 Dec 2026). What runs, Play and Record, is a solid block
// of its colour; what is only switched on, the loop, a soft tint of it. It fades in and out within a tenth of a second and
// has the same size on and off. Play and Record have a strip along the bottom in a darker tone that shows something real.
class TransportButton : public WebButton {
 public:
  using WebButton::WebButton;
  float lit() const { return fLit.to; }
  void paint(SkCanvas* c, const Ctx& x) override;
  bool tick(double now) override;
  void stilled() override { fLit.end(); }
  virtual void settle();  // the state right now, without the way there (the benchmark, before it measures a still screen)
  static constexpr double kFade = 0.12;

 protected:
  virtual void over(SkCanvas*, const Ctx&, bool /*on*/) {}  // drawn on the face: its own sign, its strip
  // a piece of the strip, from..to = 0..1 of the button's width; strong = the part that counts
  void strip(SkCanvas* c, const Ctx& x, float from, float to, bool strong) const;
  void strip(SkCanvas* c, const Ctx& x, float from, float to, SkColor col) const;

 private:
  Glide fLit;
  bool fWasLit = false;
};

class PlayStop : public TransportButton {
 public:
  explicit PlayStop(std::function<void()> click);
  float square() const { return fAt.to; }  // 1 = the square (playing)
  void beatAt(int beat, int of);           // the song is in this beat of a bar with so many; 0 = it stands
  int beat() const { return fBeat; }
  int beats() const { return fOf; }
  void paint(SkCanvas* c, const Ctx& x) override;
  bool tick(double now) override;
  void stilled() override { TransportButton::stilled(); fAt.end(); }
  void settle() override;
  std::string describe() const override { return fOn ? "Stop" : "Play"; }

 private:
  void over(SkCanvas* c, const Ctx& x, bool on) override;
  Glide fAt;
  bool fWas = false;
  int fBeat = 0, fOf = 0;
};

class RecordButton : public TransportButton {
 public:
  RecordButton(const Icon* icon, std::function<void()> click) : TransportButton("", icon, std::move(click)) {}
  void levelAt(float v);  // 0..1, the loudest track that records
  float level() const { return fLevel; }
  // the input while nothing records: 0..1, below 0 = none is open. A very faint strip says that the microphone works
  void heardAt(float v);
  float heard() const { return fHeard; }
  void paint(SkCanvas* c, const Ctx& x) override;

 private:
  void over(SkCanvas* c, const Ctx& x, bool on) override;
  float fLevel = 0, fHeard = -1;
};

// The loop (Ilja's picks 4 and 15, 25 Dec 2026): one wide loop that runs into its own arrow, on a soft tint of the
// ruler's loop. While the song plays inside the loop the tint gets stronger from the left as far as the pass has come, and the
// arrow runs round the sign, one turn a bar.
class LoopButton : public TransportButton {
 public:
  explicit LoopButton(std::function<void()> click);
  // from the playhead's step, 30 a second at most: no frames of its own. pass 0..1 through the loop, below 0 = not looping
  // now; turns = how often the arrow goes round in one pass (whole, so it is back at its place when the song jumps)
  void passAt(double pass, int turns);
  float filled() const { return fFill; }  // points of its face, 0 = at rest
  float turned() const { return fTurn; }  // 0..1 of the way round
  void paint(SkCanvas* c, const Ctx& x) override;
  std::function<void(bool)> onHover;  // the ruler shows what it would loop
  void hoverChanged() override { TransportButton::hoverChanged(); if (onHover) onHover(hovered()); }

 private:
  void over(SkCanvas* c, const Ctx& x, bool on) override;
  float fFill = 0, fTurn = 0;
};

// Live: a plate with the word, red while it is on. The small bolt beside the word: Low latency acts
class LiveButton : public TransportButton {
 public:
  explicit LiveButton(std::function<void()> click);
  std::function<bool()> quick;
  void paint(SkCanvas* c, const Ctx& x) override;

 private:
  void over(SkCanvas* c, const Ctx& x, bool on) override;
};

// The keyboard piano (Ilja's pick of 28 Dec 2026): the button makes the computer's keys play notes, and the narrow arrow beside it,
// always there, opens the window with the keys. Two faces that touch, as at every button with an arrow on the bar.
class KeysPart : public WebGroup {
 public:
  KeysPart();
  SkRect face() const override { return bounds().makeOutset(1, 1); }  // as high as a group of the bar
  static constexpr float kMain = 60, kArrow = 15;  // "Keyboard" at 11 points
  void paint(SkCanvas* c, const Ctx& x) override;  // on: one blue face and edge round the button and its arrow
  KeysButton* play;
  WebButton* win;
  SkRect windowPlace() const { return win->winRect(); }  // window points
  bool hitSelf(SkPoint) const override { return false; }
};

// the metronome at the left end of the tempo box (Ilja's pick BP5): its arm swings in time while it is on and the song plays
class MetroButton : public WebButton {
 public:
  explicit MetroButton(std::function<void()> click);
  void beatAt(double beat, bool swing);  // from the playhead's step, 30 a second at most: no frames of its own
  float arm() const { return fArm; }     // degrees from upright
  void paint(SkCanvas* c, const Ctx& x) override;
  void hoverChanged() override;          // it swings over and back once
  bool tick(double now) override;
  void stilled() override { fHover = false; fArm = kRest; }
  static constexpr double kOnce = 1.0;   // seconds for that swing

 private:
  static constexpr float kRest = 28, kWide = 36;
  void to(float a);
  float fArm = kRest;
  bool fSwing = false, fHover = false;   // with the song; once, under the pointer
  double fFrom = -1;
};

// the dark screen the metronome and the tempo stand in
class TempoBox : public View {
 public:
  TempoBox();
  void paint(SkCanvas* c, const Ctx& x) override;
  std::string describe() const override { return "tempo box"; }
};

class AskButton : public WebButton {
 public:
  static constexpr float kW = 34;
  explicit AskButton(std::function<void()> click);
  void paint(SkCanvas* c, const Ctx& x) override;
  void hoverChanged() override;
  bool tick(double now) override;
  void stilled() override { fHover.end(); fMove = fDrawn = -1; fMoves = false; }
  // the main animal (the axolotl) moves its gills while the assistant thinks, and only then (Ilja's pick, 31 Dec 2026)
  void think(bool on);
  bool stirs() const { return fMoves; }
  std::string describe() const override { return "Ask assistant"; }

 private:
  Glide fHover;
  double fNow = 0, fMove = -1, fDrawn = -1;  // when the move began, and its last picture
  bool fMoves = false;
};

// Back | arm | arrow. The button that writes automation stays the same button, on or off; the arrow lists how it writes. Back shows
// while a lane is off (a knob was moved by hand).
class AutoPill : public WebGroup {
 public:
  AutoPill();
  WebButton *back = nullptr, *arm = nullptr, *mode = nullptr;
  std::function<int()> lanesOff;
  static constexpr float kBack = 28, kArm = 36, kArrow = 15;
  std::function<bool(const char* id)> userHides;  // the user hid this control (ui.hide.<id>)
  std::function<void()> resized;
  void sync(bool force = false);  // shows the parts that are needed now, and is as wide as they are

 private:
  float fW = -1;
};

// The second row: a solid tray that lies over everything beside the bar's middle (a child of the window's root, as the
// Map while it peeks). The strip itself is nothing; its tray holds the buttons and wraps when the window is narrow.
class BarShelf : public View {
 public:
  static constexpr float kH = 38;
  BarShelf();
  View* tray() const { return fTray; }
  void open(bool on);
  bool isOpen() const { return fOpen; }
  bool pinned = false;  // opened by a click on the grip: it stays until the next click
  bool tick(double now) override;
  void stilled() override { fFade.end(); alpha = fFade.to; if (!fOpen) setHidden(true); }
  bool hitSelf(SkPoint) const override { return false; }
  std::string describe() const override { return "second row of the transport bar"; }
  void covers(std::vector<SkRRect>& out) const override;

 private:
  View* fTray = nullptr;
  bool fOpen = false;
  Glide fFade;
};

class ShelfGrip : public View {
 public:
  // a wide place to rest the pointer on, and a faint line in it (Ilja, 24 Dec 2026: bigger, but less visible)
  static constexpr float kW = 112, kTall = 10, kLine = 64;
  ShelfGrip();
  std::function<void()> onClick;
  bool lit = false;    // the row is up
  bool below = false;  // the bar is above the tracks: the grip is at its lower edge
  void paint(SkCanvas* c, const Ctx& x) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;
  void hoverChanged() override { invalidate(); }
  std::string describe() const override { return "more buttons"; }
};

class MapHandle : public View {
 public:
  // Ilja's pick MT1 (24 Dec 2026): a taller tab in the bar's colour that grows out of the bar's edge towards the Map, and
  // stays there whether the Map shows, is hidden or is only up under the pointer. It only clicks: the Map's height is the
  // Map's whole edge (pick MR1, ArrMapPanel). kHid: hidden with no room beyond the bar, it stands in the bar's free edge.
  static constexpr float kW = 36, kTall = 14, kHid = 8;
  static constexpr float kOnEdge = 3;  // no bar beside the Map: this much of it stands before the Map's edge
  MapHandle();
  std::function<void()> onClick;
  std::function<void(SkPoint)> onMenu;
  bool open = false;      // the Map shows
  MapSide side = MapSide::Bottom;  // where the Map is: beside the tracks the tab stands upright
  bool keeps = false;     // the Map is only up under the pointer: a click keeps it
  bool lowRound = false;  // it hangs down from what it belongs to: its lower corners are the free ones (upright: its right ones)
  bool inBar = false;     // it stands inside the bar's free edge
  // Faint until the pointer comes near it (Ilja, 25 Dec 2026). Mixed into its colours, so it needs no layer of its own.
  static constexpr float kRest = 0.38f, kNear = 24;
  void setNear(bool on);
  float strength() const { return fClear.at(fNow); }
  void paint(SkCanvas* c, const Ctx& x) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;
  void hoverChanged() override;
  bool tick(double now) override;
  void stilled() override { fT0 = -1; fClear.end(); }
  bool nodding() const { return fT0 >= 0; }
  std::string describe() const override { return keeps ? "keep the Map" : open ? "hide the Map" : "show the Map"; }
  void covers(std::vector<SkRRect>& out) const override { if (strength() >= 1) out.push_back(SkRRect::MakeRectXY(winRect(), 5, 5)); }

 private:
  static constexpr double kNods = 2 / 1.4;  // seconds: it nods twice, then rests
  double fT0 = -1, fNow = 0;
  bool fDown = false;
  bool fRested = false;  // it has nodded since the pointer came
  Glide fClear{Tween{kRest, kRest}, kRest};
};

}  // namespace fn::ui
