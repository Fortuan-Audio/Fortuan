// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task WCN): the top of a window, one design language for every window. Fortuan's own (Ilja, 28 Dec 2026: "I did
// not want every window to look like a Mac window. Put back my normal Windows system"), and calmer than it was: nothing stands
// out above a window's edge and nothing hides. At the left the name; at the right the window's own buttons, the gear, the
// full size sign (only where the window can use the room) and the X, quiet grey signs that light up under the pointer. Where
// the window's first row has room, this top is that row; otherwise it is a bar of its own over the content. Full size fills the
// app between the song tabs and the transport bar. The gear, and a right-click on the title, open the window's menu; there it
// also folds to its title. Dragging the title moves the window, as does every empty place in a window and the few points around
// it (Window::route); a double-click on it is full size, where there is none it folds.
// As Ilja picked it (28 Dec 2026, "Window tops"): every top is 28 points and a little lighter than the window, a small picture
// stands before the name, and a window's own buttons have a grey box.
// (The Mac's three round buttons are only on the web window of Fortuan OS: tools/own-system, userChrome.css.)
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "core/ui/widgets.h"

namespace fn::ui {

// a window's own button in its tab
struct TabTool {
  std::string name;                                    // describe(); its text when it has no picture
  void (*icon)(SkCanvas*, SkRect, SkColor) = nullptr;  // drawn into a square
  std::function<void()> run;
  std::string tip;
  std::function<std::string()> live;                   // a text that follows something (a preset's name): read when it is drawn
  float wide = 0;                                      // the room of such a text; what is longer ends in …
  std::function<int()> dot;                            // a red dot before that text: 0 none, 1 a ring, 2 filled (Live)
  std::function<bool()> lit;                           // shown as on while this says so
  bool tab = false;                                    // one of several places (Console, Focus, Stage): no box, a line under it while on
  SkColor lamp = 0;                                    // not 0: while on it is a lit button of the light engine in this colour, the same size on and off
  int half = 0;                                        // 1 the left, 2 the right half of one switch of two signs
  bool arrow = false;                                  // a text that opens a menu: a small arrow at its right end
  std::function<bool()> square;                        // a square button with only an arrow that opens something under the title:
                                                       // down while this says closed, up while it says open (the Mixer's compare bar)
  // A window too narrow for all its buttons lets go of some, one step after the other (WinTab::fit). What goes stands in the
  // menu of the title's "…" button, so nothing is out of reach. Steps count from 1, 0 = never.
  int goes = 0;                                        // from this step on it is in the "…" menu
  bool folds = false;                                  // ... or not there either: another button stands in for it
  int comes = 0;                                       // the one that stands in: shown from this step on
  int briefAt = 0;                                     // from this step on it is `brief` wide and says `briefLive`
  float brief = 0;
  std::function<std::string()> briefLive;
  std::function<bool()> there;                         // shown only while this says so (call WinTab::refit when it changes)
  std::string say;                                     // its entry in the "…" menu, where that is not its name
  std::function<void(SkCanvas*, const SkRect&, const Ctx&, bool hot)> draw;  // it draws itself, `wide` (or `brief`) wide
  std::function<void()> menu;                          // a right-click on it
  std::function<std::string()> hint;                   // its tip, where that follows something
  std::function<std::vector<MenuItem>()> also;         // further entries under it there (what a right-click on it opens)
};
void tabIconMeters(SkCanvas* c, SkRect r, SkColor ink);
void tabIconCables(SkCanvas* c, SkRect r, SkColor ink);
void tabIconSpeaker(SkCanvas* c, SkRect r, SkColor ink);
void tabIconPower(SkCanvas* c, SkRect r, SkColor ink);
void tabIconPrev(SkCanvas* c, SkRect r, SkColor ink);
void tabIconNext(SkCanvas* c, SkRect r, SkColor ink);

class WinTab : public View {
 public:
  // Its parts are 18 points high. kBar: a bar of its own. kInset: the gear's distance from the window's edge in a first row;
  // kEnds: from the window's sides in a bar; kSplit: between two of its groups.
  static constexpr float kH = 18, kBar = 28, kInset = 6, kEnds = 7, kSplit = 10, kMaxName = 260, kPicture = 19;
  static float corner() { return windowCorner(); }    // every window's corner radius, all four corners: the theme's
  WinTab(std::string name, std::function<void()> close, std::function<std::vector<MenuItem>()> own, bool inside);
  bool inside() const { return fInside; }
  void setName(const std::string& n);
  void setPicture(const std::string& glyph);     // before the name, from core/ui/menu_icons ("plug"); by itself it goes by the window's name
  const std::string& name() const { return fName; }
  float nameWidth() const;                       // from its text, also before the first layout
  void leadIn(View* row);                        // inside: the name stands first in this row
  View* lead = nullptr;                          // the name there
  float leadWidth() const;                       // its text's width
  std::function<SkColor()> ground;               // the window's own ground, where that is not the theme's panel
  // Full size and folded. A window that is a layer folds and fills by itself; canFill() gives it the full size sign. One that is
  // not, or that has a better way, says so here: onAway instead of the fold with what isAway answers, onFull with what isFull answers.
  WinTab* canFill();
  std::function<void()> onAway;
  std::function<void(bool on)> onFull;
  std::function<bool()> isFull, isAway;
  bool full() const;
  bool folded() const;
  void putAway();                                // folds to its top; on a folded window: opens again
  void fill();                                   // full size; again: its own
  float fullWidth() const;                       // with every button out
  // A bar stays inside its window's width: the buttons with a step go first, then the name gets shorter.
  // The gear, full size and the X always stay. The layout calls it; a window that sets its own width may do so at once.
  void fit(float room);
  void refit() { if (fRoom > 0) fit(fRoom); }
  float leastWidth() const;                      // with every step taken
  int step() const { return fStep; }
  int nameGoes = 0;                              // from this step on the name is not shown (0 = it only gets shorter)
  Button* more = nullptr;                        // "…": what had to go, shown only while something did
  std::vector<MenuItem> moreItems() const;
  const View* standIn(const View* tool) const { return tool && tool->hidden() && more && !more->hidden() ? more : tool; }  // where to open what a button opens
  void laidOut() override;
  Button* addTool(TabTool t);                    // the window's own piece, in the order they are added
  Button* addSideTool(TabTool t);                // in a bar: next to the name (a plug-in's on/off and presets)
  Button* addEndTool(TabTool t);                 // at the right end, before the gear (the Mixer's A, B, compare and Ref)
  Button* addGearTool(TabTool t);                // in a bar: just before the gear (a plug-in's CPU)
  std::vector<MenuItem> menu();                  // what the gear shows
  void openMenuAt(SkPoint at);
  void close() { if (auto f = fClose) f(); }     // the close function may free this view
  Button *gear = nullptr, *sizer = nullptr, *shut = nullptr;  // describe() "Window menu", "Full size" and "Close"
  std::function<void(SkPoint at)> onGear;        // a window with its own settings pop-up in place of the menu
  void noGear();                                 // a window without settings of its own (Settings): a right-click on the title
                                                 // still opens the window's menu
  void plain();                                  // on something that is not a window (an editor inside a clip): a name and an X at the right,
                                                 // no gear, no menu, and it moves nothing
  void drawPicture(SkCanvas* c, float left, float midY, SkColor ink) const;
  View* rowRoom = nullptr;                       // the free place at the end of the window's first row

  void paint(SkCanvas* c, const Ctx& x) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;
  std::string describe() const override { return fName; }
  WinTab* asWinTab() override { return this; }
  void covers(std::vector<SkRRect>&) const override {}  // the window it stands in does
  void lay(View* win);                     // puts the lighter ground into a window (addWinTab and addFloatPill do it)
  void thin();                             // its first row is kBar high at the window's upper edge
  float bandHeight() const { return fBandH; }
  View* firstRow = nullptr;
  View* band = nullptr;                    // the lighter ground, behind everything
  bool titlePress(const PointerEvent& e);  // on the name: a right-click, a double-click

 private:
  void bandToRow();
  float fBandH = kBar;
  std::string fPicture;
  struct Held { Button* b; View* seg; TabTool t; };
  void hold(Button* b, View* seg, TabTool t);
  bool out(const Held& h, int step) const;       // it shows at that step
  float needAt(int step, float name) const;
  int lastStep() const;
  std::vector<Held> fHeld;
  float fRoom = 0, fNameMost = kMaxName, fNameWas = 0;  // the width to keep, the name's most room, its width as last laid out
  int fStep = 0;
  std::string shown(float* width) const;         // the name, shortened when it is very long
  View* layer() const;
  void settings(SkPoint at);
  void signs();                                  // the full size sign: there, and as the window is now
  std::string fName;
  std::function<void()> fClose;
  std::function<std::vector<MenuItem>()> fOwn;
  bool fInside, fPlain = false, fCanFill = false;
  View *fNameRoom = nullptr, *fTools = nullptr, *fNameSeg = nullptr, *fBtnSeg = nullptr, *fSide = nullptr, *fEndSeg = nullptr;
};

// A button in the title's look: only its name in the same writing, and where it opens and closes something a small
// arrow at its right end. The arrow shows the state (down = open, right = closed). While the pointer is over it, it shows
// where a click takes it: closed, it turns up; open, it stays down (the Devices button; Ilja, 23 Dec 2026).
class PillButton : public Button {
 public:
  PillButton(std::string name, std::function<void()> click, bool arrow);
  void setOpen(bool open);
  bool open() const { return fOpen; }
  void paint(SkCanvas* c, const Ctx& x) override;
  void paintOver(SkCanvas*, const Ctx&) override {}
  void hoverChanged() override;
  bool tick(double now) override;
  std::string describe() const override { return fName; }
  void onlyArrow(float w, float h);  // a small tab with the arrow alone: down = a click folds away, up = it opens

 private:
  float wide(const TextKit* text) const;
  std::string fName;
  bool fArrow, fOpen = true, fSized = false, fTab = false;
  float fTurn = 0;  // 0 = as its state says, 1 = turned to what a click does
  double fLast = 0;
};

// Puts the top on a window. addWinTab: in its first row, where that has room: the name becomes the first
// thing in `row`, and the row keeps the room for the signs free at its right end (null = the window leaves its first kBar points
// empty itself). addFloatPill (named after what stood there before): a bar of its
// own over the content. close = null: closes the layer.
WinTab* addWinTab(View* win, View* row, const std::string& name, std::function<void()> close = {},
                  std::function<std::vector<MenuItem>()> own = {});
WinTab* addFloatPill(View* win, const std::string& name, std::function<void()> close = {},
                     std::function<std::vector<MenuItem>()> own = {});
WinTab* winTabOf(View* win);  // the top of an open window, or null

}  // namespace fn::ui
