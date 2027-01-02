// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Tool Picker, how it is drawn and how it moves. One layer over the whole window that takes no pointer
// of its own: the gesture (picker/picker.h) tells it what is pointed at. Hits count from where things end up, never from where
// a motion has them. It asks for frames only while a spring moves, and redraws only the slots that change.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "core/ui/anim.h"
#include "core/ui/view.h"
#include "picker/actions.h"
#include "picker/layout.h"

namespace fn::picker {

// Every number of the look in one place (points, seconds)
struct Style {
  Metrics place;
  // slots, in the middle size
  float side = 44, icon = 18, text = 10.5f;
  float low = 28;                             // a slot of names alone, a row of a column
  float mostText = 92;
  float corner = 3;
  float mark = 5;                             // the corner mark of a slot that opens more
  float compass = 0.72f;                      // the slots between its four main ones
  float held = 0.09f;                         // the tool in the hand: its slot so much lighter
  // the name beside the pointed slot
  float tagH = 18, tagText = 11, tagPad = 6, tagGap = 7;
  // the second picker
  float listMin = 134, listMost = 280, listRow = 24, listHead = 28, listBar = 3, listGap = 9, swatch = 24;
  float fanW = 92, fanMost = 128, fanH = 22;  // as a fan: its boxes
  float colW = 30, colH = 112;                // as columns
  float edge = 24, run = 420;                 // held at its end it scrolls: how close, points a second
  // the slide
  float slideW = 46, slideH = 150;
  // motion: a spring's response in seconds and its damping
  float from = 0.6f, scaleFrom = 0.85f, bright = 1.8f;  // where the slots come from; how fast they are seen
  float open = 0.18f, openDamp = 0.86f, light = 0.11f, second = 0.16f, pop = 0.14f;
  double after = 0.014;                       // one by one: so long after the slot before it
  // what stands along a slot's outer edge: how far inside; a mark per step; the bar of a dial
  float inside = 6, dot = 3, dots = 6, bar = 3;
  int mostDots = 6;
  double each = 0.04, missed = 0.7;           // running, one mark after the other; how long a step that was not done is named
  float faded = 0.45f, numberText = 13;       // a dial in the hand: the other slots; its number in the middle
  float under = 20, underMost = 160, mark3 = 3;  // the name of the track or device it was opened over, with its colour
  // the pointed slot: lifted so far out, so much bigger; a band on its edge
  float lift = 5, bigger = 0.07f, band = 3;
  float below = 22, disc = 13;                // the name under the middle; the disc of the tool or the cross
  double pick = 0.11, others = 0.075, gone = 0.08;
  float shrink = 0.45f;                       // the picked slot on its way into the pointer
  float aside = 0.6f;                        // the first picker while the second one is open
  double twitch = 0.15;                       // a press shorter than this, moved less than a flick, is a tap
};
const Style& style();

float widthOf(const TextKit& t, const std::string& s, float size);
std::string fitted(const TextKit& t, const std::string& s, float size, float room);  // with … where it has no room

// One picker laid out: what the layer draws, and the picture of a picker in the settings
struct Board {
  Picker p;
  Feel feel;
  std::vector<Face> faces;
  std::vector<Kind> kinds;
  Layout L;

  struct Pose {
    float open = 1;                // 0 .. 1
    int hover = -1;
    const std::vector<float>* heat = nullptr;  // how lit each slot is, 0 .. 1; null: the hover, at once
    const std::vector<float>* each = nullptr;  // one by one: how far each slot is, instead of `open`
    bool picked = false;           // the slot that was taken, on its way: solid, whatever a pointed one looks like
    int only = -1, but = -1;       // one slot alone; all but one
    int held = -1;                 // its dial is in the hand
    int ran = -1, lit = 0;         // the slot whose steps run, and how many of them have
    const std::vector<bool>* done = nullptr;  // which of them could be done
    int sel = -1;                  // the slot that is worked on: a line around it
    bool marks = true;             // the arrows, corners and lamps
    bool hub = true;               // what stands in the middle
  };
  Board() = default;
  Board(const Picker& p, Actions& a, const ui::Theme& th, const TextKit& text, SkPoint at, SkSize room, const Feel& feel = {});
  void refresh(Actions& a, const TextKit& text);  // what is on changed: the slots stay where they are
  bool named(int i) const;         // its name stands on it
  void paint(SkCanvas* c, const ui::Ctx& x, const Pose& pose) const;
  // the name of a slot that does not say it, with what it is now and its key: beside it, over no other slot
  void tag(SkCanvas* c, const ui::Ctx& x, int i) const;
  // "Back to Pencil": what the middle does while the picker stays open. Empty = nothing
  std::string rest;
  SkRect restRect() const { return fRest; }
  void paintRest(SkCanvas* c, const ui::Ctx& x) const;
  SkRect tagRect(int i) const { return i >= 0 && i < (int)tags.size() ? tags[(size_t)i] : SkRect::MakeEmpty(); }
  SkRect area(int i) const;        // all that a slot may touch, pointed at or not
  // a place for something of this size next to a slot: on its way out, over no slot, on the screen. `without`: what else to keep clear of
  SkRect beside(int i, SkSize z, float gap = 7, const SkRect& without = SkRect::MakeEmpty()) const;

 private:
  std::vector<SkRect> tags;
  SkRect fRest = SkRect::MakeEmpty();
  Draw fHub;                       // the tool in the middle
  SkSize fRoom{0, 0};
  bool wedged() const { return p.look != Look::Boxes; }
  bool grounds() const { return p.look == Look::Boxes || p.look == Look::Joined; }  // every slot has its own
  SkRect kept(SkRect r) const;     // on the screen
  bool covers(const SkRect& r, float gap) const;  // it is over a slot
  SkRect middleTag(int i, SkSize z) const;
  void plate(SkCanvas* c, const ui::Ctx& x, float open) const;
  void hub(SkCanvas* c, const ui::Ctx& x, float open) const;
 public:
  void ground(SkCanvas* c, const ui::Ctx& x, float open) const;  // dials round the pointer: a dark disc, for they stand over a device full of words
 private:
  void slot(SkCanvas* c, const ui::Ctx& x, int i, const Pose& pose, float heat) const;
  void rim(SkCanvas* c, const ui::Ctx& x, int i, const Pose& pose, const std::function<SkPoint(float)>& at, float length) const;
};

Draw stepsPicture(std::vector<Draw> pics);  // several steps in one slot: the pictures of the first two
Draw dialPicture(float level);  // a dial of a device: how far it is turned. Below 0 = it is not there
void drawShape(SkCanvas* c, const SkRect& r, Shape s, bool joined, SkColor col);  // a small drawing of a shape (settings)

// The second picker
struct ListBox {
  static constexpr int kNone = -1, kClear = -2;
  List list;
  Tracks form = Tracks::List;
  int slot = -1;
  SkRect r = SkRect::MakeEmpty(), from = SkRect::MakeEmpty();  // the panel; what it stands beside
  float scroll = 0, most = 0;
  bool left = false;  // it stands to the left of its slot
  // want: the form tracks shall have. A fan needs a round picker and room for all of them; without it, it is a list
  void build(List l, int slot, SkRect from, bool leftward, const ui::Theme& th, const TextKit& text, SkSize room, Tracks want, const Layout& L);
  SkRect rows() const;
  SkRect row(int i) const;
  SkRect clear() const;
  int at(SkPoint p) const;        // a row, kClear, kNone
  bool holds(SkPoint p) const;    // on it, or on the way to it
  float pull(SkPoint p) const;    // held at one of its ends: which way it scrolls, -1, 0, 1
  void paint(SkCanvas* c, const ui::Ctx& x, int hover) const;

 private:
  bool buildFan(const TextKit& text, SkSize room, const Layout& L);
  void drawRow(SkCanvas* c, const ui::Ctx& x, int i, const SkRect& r, bool lit) const;
  void drawColumn(SkCanvas* c, const ui::Ctx& x, int i, const SkRect& r, bool lit) const;
  void lamp(SkCanvas* c, const ui::Ctx& x, const SkRect& k, bool on, bool lit) const;
  std::vector<SkRect> fan;        // Clear first where there is one, then the rows
  SkPoint mid{0, 0};
  float rim = 0;                  // where the picker ends, from its middle
};

class Layer : public ui::View {
 public:
  Layer(const Picker& p, Actions& a, ui::Window& w, SkPoint at, std::shared_ptr<Layer*> cell, const Feel& feel = {});
  ~Layer() override;

  const Board& board() const { return fB; }
  const ListBox* list() const { return fListOn ? &fBox : nullptr; }
  int hover() const { return fHover; }
  int row() const { return fRow; }
  bool drawn() const { return fDrawn; }        // it has been on the screen
  bool leaving() const { return fLeaving; }
  bool moving() const { return fMoves; }

  void point(int slot);                        // -1 = none
  void openList(int slot, List l, SkPoint pointer);
  void closeList();
  void pointRow(int row);
  void renewList(List l);                      // what is on changed
  bool wheel(float dy);
  void edgeRun(float speed);                   // the pointer is held at an end of the list: points a second, 0 = no
  void slide(int slot, bool on);               // the slider beside a slot
  int slider() const { return fSlide; }        // whose it is, -1 = none
  bool onSlider(SkPoint p) const { return fSlide >= 0 && slideArea().makeOutset(8, 8).contains(p.x(), p.y()); }
  // what it was opened over: its row in the window (empty = none to outline), its colour and its name
  void over(const SkRect& row, SkColor col, const std::string& name);
  void ran(std::vector<bool> done, const std::string& failed);  // after leave(): the marks light up, then it goes
  SkRect overRect() const { return fUnder; }
  void rest(const std::string& says);          // it stays open: what the middle does now
  void renew();                                // what a slot shows changed
  SkSize room() const { return fRoom; }        // the window it was laid out for
  void wakeUp();                               // it moves until everything stands
  void leave(int chosen, SkPoint pointer);     // picked (or -1: closed), it goes by itself

  void fitTo(SkSize s) override;
  bool hitSelf(SkPoint) const override { return false; }
  std::string describe() const override { return "Tool Picker"; }
  bool tick(double now) override;
  void paint(SkCanvas* c, const ui::Ctx& x) override;

 private:
  SkRect all() const;
  SkRect slideArea() const;
  void paintSlide(SkCanvas* c, const ui::Ctx& x) const;
  void paintOver(SkCanvas* c, const ui::Ctx& x) const;
  Actions& A;
  Board fB;
  std::shared_ptr<Layer*> fCell;
  SkSize fRoom;
  SkSize fFit{-1, -1};
  int fHover = -1, fRow = ListBox::kNone, fSlide = -1, fChosen = -1;
  std::vector<ui::Spring> fHeat, fEach;
  std::vector<float> fHeatNow, fEachNow;
  double fBegan = -1;                          // one by one: when the first slot went
  ui::Spring fOpen, fSecond;
  ui::Glide fGone;
  bool fListOn = false, fDrawn = false, fLeaving = false, fMoves = false;
  float fRun = 0;
  double fRunAt = -1;
  ListBox fBox;
  SkPoint fTo{0, 0};
  SkRect fOverRow = SkRect::MakeEmpty(), fUnder = SkRect::MakeEmpty();
  SkColor fOverCol = 0;
  std::string fOverName, fFailed;
  std::vector<bool> fRan;
  double fRanAt = -1;                          // when the first mark lit
  int fLit = 0;
};

}  // namespace fn::picker
