// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task WLP stream 1, Ilja 21 Dec 2026): the web app's frame around the arrangement, in the native app.
//   - the top tab bar: song tab, ＋, Samples, the status line, Grid, Overlap, the two tool picks, Auto, Archive,
//     undo/redo, Time Machine, help, notices (the page's #ptabs)
//   - the bottom transport bar: logo, assistant, loop start/end, home/cycle/stop/play/record, capture, keyboard,
//     tempo, metronome, BAR position, time, follow, Map, the Arrangement/Clips/Live switch, Dock, LATENCY, the native
//     Mixer button and the native CPU meter (the page's #tr, with the parts Ilja kept from the native app)
//   - the Map under it: map_panel.h
// Look only: every control runs what the native app already does. Drawing rules (docs/perf/cpu-rules.md): no timers.
#pragma once
#include <array>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "core/ui/anim.h"
#include "core/ui/materials.h"
#include "core/ui/widgets.h"
#include "song/engine.h"

namespace fn::song { class Song; struct Section; }
namespace fn::ui {

class ArrangeScreen;

// an icon as the page's SVG: path data in a square view box; stroke width 0 = filled
struct IconPart {
  const char* d;
  float stroke;  // 0 = fill
  float alpha = 1;
};
struct Icon {
  float box = 16;
  std::vector<IconPart> parts;
};
void drawIcon(SkCanvas* c, const Icon& ic, const SkRect& r, SkColor col);
const Icon& chevronIcon();  // the small arrow of a button with a list

// a button drawn in the page's look (its label child stays hidden; Button keeps clicks, keys, tips and on/off)
struct BarPicture;
// another picture the user chose for this button (arrange/bar_pics.h), null = its own
struct BarLook {
  const BarPicture* picture = nullptr;
  float t = 0;  // seconds it has moved, 0 = it stands
};
bool drawWorn(SkCanvas* c, const BarLook& l, const SkRect& box, SkColor ink);  // false = there is none: the button draws its own

// The transport bar's parts are all this high, and every word under a sign stands on one line: capitals exactly 6 points high and
// whole points from the edge, so that no letter is blurred (Ilja's picks, 30 Dec 2026)
constexpr float kBarTall = 32, kWordSize = 11, kWordCap = 8;  // 11 points: 8.25 was too small to read (Ilja, 2 Jan 2027)
inline float wordLine(const SkRect& b) { return std::round(b.centerY()) + kBarTall / 2 - 3; }  // the word's foot in a part whose middle is the bar's

class WebButton : public Button {
 public:
  enum Style { Seg, Lcd, Plain, Tab };
  WebButton(std::string text, const Icon* icon, std::function<void()> onClick = {});
  Style style = Seg;
  BarLook worn;
  SkColor ink = 0xff8a8e99;       // icon / text colour
  SkColor onInk = 0;              // colour while on (0 = ink)
  SkColor litTop = 0, litBot = 0; // the face while on (0 = the page's blue)
  SkColor textInk = 0xffe8f1ff;   // a label next to an icon (the page's <b>)
  bool chevron = false, first = false, showText = true;
  // an icon with its name in very small text under it (Ilja, 24 Dec 2026: the bar's switches as icons, "maybe with very
  // small text"). The name is the button's text.
  bool stacked = false;
  // The words (Settings > Look > Words on the bar). Off, as it comes (Ilja, 28 Dec 2026: "no words"): the picture alone, larger, in the
  // middle. A name the user gave stays in sight.
  static bool words;
  // The five buttons at the right end (Ilja's pick, 30 Dec 2026): always with their word, in one gray; open = the whole face is blue
  bool captioned = false;
  std::function<bool()> partOn;
  bool worded() const { return (words || named || captioned) && bounds().height() >= 24; }  // the top row has no room for words
  bool named = false;
  float signTall = 17;            // the picture's height without words
  SkColor tinyInk = 0xffa3a7b3;
  const Icon* icon() const { return fIcon; }
  bool pictured = false;          // it draws its picture itself (picture() below; arrange/live_icons.h)
  void setIcon(const Icon* i) { if (i != fIcon) { fIcon = i; invalidate(); } }
  float textSize = 11;
  int textWeight = 600;
  std::function<bool()> onFn;     // on/off read when drawn (a command's checked state)
  std::function<void(SkCanvas*, const Ctx&, const SkRect&)> extra;  // more drawing (the capture box, the logo)
  void paint(SkCanvas* c, const Ctx& x) override;
  std::string describe() const override { return fLabel->text().empty() ? tip : fLabel->text(); }
  void speak(Spoken& s) const override { Button::speak(s); if (onFn) { s.on = onFn(); s.chosen = false; } }
  void drawPicture(SkCanvas* c, const Ctx& x, const SkRect& r, SkColor ink) const { picture(c, x, r, ink); }  // its picture somewhere else
  // takes part in the light engine: shines while on, catches the light of its neighbours. Off on the top bar, the tools over
  // the tracks and the bottom bar: flat faces only (Ilja, 22 and 23 Dec 2026)
  bool lit = false;
  // where it stands in the flat look: on its group's control grey (Own), on a bar with no face until the pointer is over it
  // (Ghost), or in a sunk row where the chosen one is a solid block (Well)
  enum Ground { Own, Ghost, Well };
  Ground ground = Own;
  // the flat look: the face while on is a tint of its colour and not the solid colour, so that a red mark on it stays red
  bool tinted = false;
  // the flat look: a switch or a window that is on shows it in its sign alone, in the accent; the face stays as it is. A solid
  // block is for what runs or records (Ilja's pick, 28 Dec 2026)
  bool signLit = false;
  SkColor signOn = 0;  // the flat look: its icon on the solid face (0 = white or black, whichever can be read)

 protected:
  virtual void picture(SkCanvas* c, const Ctx& x, const SkRect& r, SkColor ink) const;  // in the icon's place
  void drawFlat(SkCanvas* c, const Ctx& x, bool on);  // all of it in the flat look, on or off
  SkRect flatCell() const;  // its face there: as high as its group, the first one and the last one up to the group's ends

 private:
  void flatPaint(SkCanvas* c, const Theme& th, bool on);
  SkColor flatOn(const Theme& th) const;  // its solid colour while on
  void content(SkCanvas* c, const Ctx& x, bool on);
  void light(SkCanvas* c, const Ctx& x, bool on, float rad);
  const Icon* fIcon;
};

// the face and the word of the five buttons at the right end of the transport bar; b = the whole face
void openFace(SkCanvas* c, const Theme& th, const SkRect& b, bool on, bool hot, bool down);
SkColor wordInk(const Ctx& x);

// who is signed in: a small round avatar with their initial (Ilja's pick, 31 Dec 2026); a person while a sign-in is on its way
class AccountButton : public WebButton {
 public:
  using WebButton::WebButton;
  std::string initial;  // "" = nobody signed in yet

 protected:
  void picture(SkCanvas* c, const Ctx& x, const SkRect& r, SkColor ink) const override;
};

// the page's .cb button group: one rounded face, the buttons side by side with hairlines between
class WebGroup : public View {
 public:
  explicit WebGroup(bool top) : fTop(top) { row(); padding(1); clips = false; card = top ? 5 : 4; }
  void paint(SkCanvas* c, const Ctx& x) override;
  WebButton::Ground ground = WebButton::Own;  // the flat look: what its buttons stand on
  bool hitSelf(SkPoint) const override { return false; }
  bool bare = false;  // no face: what is in it stands on the bar itself
  virtual SkRect face() const { return bounds(); }

 private:
  bool fTop;
};

// task EASE: the grey line in the top bar: what the thing under the pointer does, else the sound engine's state. " · "
// divides the hint; a part that begins with "Shift: ", "Mod: " or "Alt: " is bright while that key is held
class HintLine : public View {
 public:
  static constexpr const char* kSoundOn = "Sound On";  // what it says while the engine plays the song
  HintLine();
  const std::string& text() const { return fStatus; }
  void setText(const std::string& status);
  void setHint(const std::string& hint, uint32_t mods);
  const std::string& hint() const { return fHint; }
  bool on = true;  // Settings > General: off = only the engine's state
  bool hitSelf(SkPoint) const override { return false; }
  void paint(SkCanvas* c, const Ctx& x) override;
  std::string describe() const override { return fHint.empty() ? fStatus : fHint; }

 private:
  std::string fStatus, fHint;
  uint32_t fMods = 0;
  bool fHear = false;  // the hint says what a turned dial does to the sound: a small grey bulb before it
};

// the page's .lcd: a dark sunk-in read-out
void drawLcd(SkCanvas* c, const SkRect& r, float radius = 9);

// loop start / end read-out (bars. beats. sixteenths. ticks)
class LocatorLcd : public View {
 public:
  LocatorLcd(ArrangeScreen* s, bool end) : fS(s), fEnd(end) { height(kBarTall); cursor = Cursor::SizeV; card = 9; themeChanged(); }
  void themeChanged() override { width(fBoth ? (fNarrow ? kBothSmall : kBothW) : flatLook() ? kFlatW : kW); }
  static constexpr float kW = 124, kBothW = 196, kBothSmall = 150, kFlatW = 69;  // the flat look has no box around it
  void paint(SkCanvas* c, const Ctx& x) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;  // drag up/down: whole bars
  bool holdsPointer() const override { return true; }
  std::string describe() const override { return fBoth ? "loop in the song" : fEnd ? "loop end" : "loop start"; }
  Cursor cursorAt(SkPoint p, uint32_t mods) const override;
  // one box with the whole song, the loop lit in it (Ilja's picks LP 3 and LE 2, 30 Dec 2026); the right locator is put away
  void setBoth(bool on);
  bool both() const { return fBoth; }
  void setNarrow(bool on) { if (fNarrow != on) { fNarrow = on; themeChanged(); invalidate(); } }  // a narrow window: a shorter song before it is put away
  SkPoint flagAt(bool end) const;  // the middle of an end's flag, local points
  void speak(Spoken& s) const override;
  double beat() const;
  const song::Section* part() const;  // the part of the song (section) it lies in, null = none
  std::function<void(SkPoint)> onMenu;  // right-click
  // where the part's colour shows: a dot before its name, a short line at the outer end, or the flag alone
  enum Look { Dot, Line, Flag };
  static int look;

 private:
  void paintFlat(SkCanvas* c, const Ctx& x);
  void paintBoth(SkCanvas* c, const Ctx& x);
  bool pointerBoth(const PointerEvent& e, SkPoint p);
  int hitBoth(SkPoint p) const;  // 1 / 2 = its start / end, 3 = the lit piece, 0 = beside it
  SkRect songRect() const;
  double span() const;
  bool fBoth = false, fNarrow = false, fMoved = false;
  int fHot = 0, fGrab = 0;
  double fA0 = 0, fZ0 = 0, fEnd0 = 0;
  SkPoint fDown{0, 0};
  ArrangeScreen* fS;
  bool fEnd;
  float fY0 = 0;
  double fB0 = 0;
};

// the tempo read-out: drag, arrows and typing as the native number field, drawn as the page's LCD
class TempoLcd : public NumberField {
 public:
  // the web app's tempo box with − and + beside the number (one BPM a click; the middle drags or types as before)
  // The number (Ilja, 24 Dec 2026: "doesn't flicker and move around", the decimals "smaller and faded", "more precise"):
  // the whole number large, always three decimals behind it, smaller and fainter, and every digit in a place of its own,
  // so nothing moves whatever the tempo is. A drag on the whole number moves whole BPM and leaves the decimals alone, a
  // drag on the decimals moves hundredths; Shift makes either ten times finer.
  TempoLcd() : NumberField(120, 20, 999, "BPM", kDecimals) { screen = true; width(92); height(kBarTall); step = 1; }
  static constexpr int kDecimals = 3;
  bool boxed = false;  // it stands in a box that draws the screen (with the metronome beside it)
  void paint(SkCanvas* c, const Ctx& x) override;
  bool tick(double now) override;
  void stilled() override { fShown = -1; fTickAt = -1; fDrawn = -1; fOpen.end(); }
  float opened() const { return fOpen.to; }  // 1 = −, + and the ruler show (under the pointer, while it is changed)
  double shown() const { return fShown < 0 ? value() : fShown; }  // where the ruler stands now (it glides to the tempo)
  bool pointer(const PointerEvent& e, SkPoint p) override;
  std::function<void(SkPoint)> onMenu;  // task RST-A: right-click
  std::string hintAt(SkPoint) const override;
  std::function<void()> onGrab, onDrop;  // a drag starts and ends (one undo step)
  bool dragging() const;                 // the number is held: nothing else may write into it
  // four lights walk along with the beat under the number (Ilja's pick VE 2, 30 Dec 2026); the ruler takes their place
  void setLights(bool on);
  bool lights() const { return fLights; }
  void beatAt(int beat, int of);  // the beat of the bar at the playhead
  float pointX() const { return fPointX; }  // where the decimals start, from the box's left edge
  static constexpr float kStepW = 15;
  int hot = 0;  // -1 / 1: the pointer is over − / +

 private:
  SkRect lightsRect() const;
  void paintLights(SkCanvas* c, const Ctx& x, float alpha) const;
  bool fLights = false;
  int fBeat = 0, fOf = 4;
  double fShown = -1;   // the tempo the ruler shows; -1 = the tempo itself
  double fTickAt = -1;  // the last step's time
  double fDrawn = -1;   // where the ruler stood in the last picture
  enum Part { None, Whole, Decimals };
  Part fHeld = None, fOver = None;
  double fFrom = 0, fBy = 1;  // the drag: the tempo it counts from and what one step is worth
  float fFromY = 0, fPointX = 46;
  Glide fOpen;
  double fNow = 0;
};

// a time in seconds as the clock shows it: hms 00:01:02.345, ms 1:02.345, tc 00:01:02:10 (30 frames a second)
std::string clockText(double seconds, const std::string& format);

// BAR position and the time, T+, stacked in one box: the bars on top, the time under them (Ilja, 28 Dec 2026: this form at every
// width). The tick strip at the foot scrolls with the playhead.
class ArrClock : public View {
 public:
  static constexpr float kW = 150, kTall = kBarTall;
  ArrClock();
  BarLook worn;  // the sign before the time
  std::function<void()> onBar;  // a click on the BAR box
  void set(double beat, const song::Song* song);
  // T+ while the song stands; while it plays a moon goes round its planet, once in four bars, and the one becomes the other
  void playing(bool on);
  float orbit() const { return fOrbit.to; }
  void settle() { fOrbit.end(); fOrbit.w.dur = 0; invalidate(); }  // the sign takes its end shape at once
  void stilled() override { fOrbit.end(); }
  void paint(SkCanvas* c, const Ctx& x) override;
  bool tick(double now) override;  // rolls the tick strips toward the playhead (only while they still have a way to go)
  bool pointer(const PointerEvent& e, SkPoint p) override;
  std::function<void(SkPoint)> onMenu;
  void setFormat(const std::string& f) { fFormat = f; }
  const std::string& format() const { return fFormat; }
  const std::string& timeText() const { return fTime; }
  const std::string& barText() const { return fBars; }
  // ---- versions (bar_versions.cpp), from Settings > Arrange > Bar read-outs or the right-click menu
  enum class Bar { All, Beat, Part, Lights, InPart };
  enum class Time { Played, Left, Both, Next, Song };
  static Bar barOf(const std::string& id);
  static Time timeOf(const std::string& id);
  void setShows(const std::string& bar, const std::string& time);
  struct Piece { float a = 0, b = 0; SkColor col = 0; bool operator==(const Piece&) const = default; };  // a part of the song, 0..1 of it
  struct Said {  // what the version shows now
    std::string bar, name, of, played, left, next, in2;
    SkColor col = 0, nextCol = 0;
    int beat = 0, beats = 4, in = 0, place = 0;
    std::vector<Piece> pieces;
    bool operator==(const Said&) const = default;
  };
  Time timeShows() const { return fTimeAs; }
  void setDots(bool on) { if (fDots != on) { fDots = on; invalidate(); } }  // off while the tempo counts the beats
  bool countsBeats() const { return dotted() || fBar == Bar::Lights; }
  const Said& said() const { return fSaid; }
  std::function<void(int beat, int of)> onBeat;  // the beat of the bar at the playhead

 private:
  static constexpr float kBarY = 13, kTimeY = 24;  // the two lines the numbers stand on
  static constexpr float kDotsW = 30;  // the room of the beat dots
  bool dotted() const { return fDots && fBar != Bar::Lights && fTimeAs != Time::Both && fTimeAs != Time::Next; }
  static constexpr float kFrom = 36;  // where the numbers begin when they do not end at the right
  bool reckon(double beat, const song::Song* S);
  void paintBar(SkCanvas* c, const Ctx& x) const;
  void paintTime(SkCanvas* c, const Ctx& x) const;
  Bar fBar = Bar::All;
  bool fDots = true;
  Time fTimeAs = Time::Played;
  Said fSaid;
  std::string fBars, fTime, fFormat = "hms";
  int fSix = 0, fCells = 16, fPer = 4;  // sixteenths in the bar, and in one of its beats
  // the tick strip (10 points a beat, a long tick every bar) scrolls with the playhead: it rolls by how far it moved, at most 3 points a frame (bigger steps would look like jitter or like running backwards)
  double fPrev = -1, fPend = 0, fPos = 0;
  float stripSpan() const { return std::max(2.5f, fCells * 2.5f); }  // one bar in points
  double fBeat = 0, fNow = 0;
  Glide fOrbit;
  SkRect signRect() const;
  View* fBarBox = nullptr;
  SkRect strip() const;
};

// the native CPU meter (Ilja, 30 Dec): its last seconds as a wave, CPU and one number under it; a new reading at most once a second
class CpuMeter : public Button {
 public:
  static constexpr float kW = 62;
  CpuMeter() : Button("") { width(kW); height(kBarTall); fLabel->setHidden(true); }
  void set(double pct) { int v = (int)std::lround(pct); if (v != fV) { fV = v; invalidate(); } }
  int value() const { return fV; }  // -1 = nothing to measure
  static constexpr int kPast = 27;  // readings in its wave, one a second, two points apart
  int past(int ago) const { return ago < fCount ? fPast[(size_t)((fNext + kPast - 1 - ago) % kPast)] : -1; }  // 0 = the newest
  // the engine's load, 0..100 (-1 = none); asked at most once a second: while frames are drawn and a few seconds after Stop
  std::function<double()> read;
  void sample(bool playing);
  std::function<bool()> falls;                    // the engine goes to rest soon: read on until it does, for a while
  void look() { fAsked = true; if (window()) wakeAt(now()); }  // something changed that is not in a frame
  std::function<bool()> playing;
  void wake(double now) override {
    if (fAt >= 0 && now - fAt < 0.95) {
      if (fAsked || fLeft > 0) wakeAt(fAt + 1);  // look() came too soon after a reading: it waits, and the next one is not lost
    }
    else sample(playing && playing());
  }
  void paint(SkCanvas* c, const Ctx& x) override;
  std::string describe() const override { return "CPU " + (fV < 0 ? std::string("-") : std::to_string(fV) + "%"); }

 private:
  void keep();
  std::array<int, kPast> fPast{};
  int fNext = 0, fCount = 0;
  int fV = -1, fLeft = 0;
  bool fAsked = false;  // look() was called after the last reading
  double fAt = -1;
};

// MIDI In / Out Display (Settings > Record and MIDI): an arrow down for in and one up for out, and MIDI under them. In: a message came from a keyboard or
// controller. Out: one went to a control surface, or the MIDI clock runs. Drawn again only when a light goes on or off.
class MidiLights : public Button {
 public:
  static constexpr float kW = 40, kLit = 0.14f;  // seconds a light stays on after the last message
  MidiLights() : Button("") { width(kW); height(kBarTall); fLabel->setHidden(true); menuMark = false; }
  void light(bool out);
  bool lit(bool out) const { return fOn[out]; }
  void wake(double now) override;
  void paint(SkCanvas* c, const Ctx& x) override;
  std::string describe() const override { return "MIDI In / Out lights"; }

 private:
  double fAt[2] = {-10, -10};
  bool fOn[2] = {false, false};
};

// Ableton Link: there while it is Enabled. Two dots with a line between them and how many others play along; yellow while Play waits for
// the bar. Drawn again only when one of these changes.
class LinkSign : public Button {
 public:
  static constexpr float kW = 38;
  LinkSign() : Button("") { width(kW); height(kBarTall); fLabel->setHidden(true); menuMark = false; }
  void show(int others, bool waits);
  int others() const { return fOthers; }
  bool waits() const { return fWaits; }
  void paint(SkCanvas* c, const Ctx& x) override;
  std::string describe() const override { return "Ableton Link, " + std::to_string(fOthers) + (fOthers == 1 ? " other" : " others"); }

 private:
  int fOthers = 0;
  bool fWaits = false;
};

}  // namespace fn::ui

#include "arrange/map_panel.h"  // the Map: it builds on the buttons above
