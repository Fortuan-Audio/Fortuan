// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Tool Picker, what a slot shows and does (the words of a slot: picker/model.h). Commands and macro
// dials go through decks/actions.h, so a slot and a macro key do the same.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "core/ui/menu_icons.h"
#include "decks/actions.h"
#include "picker/control_at.h"
#include "picker/model.h"

namespace fn::picker {

using Draw = std::function<void(SkCanvas*, const SkRect&, SkColor)>;

struct Face {
  std::string text, value;  // "Snap", "1/4"
  std::string key;          // its shortcut, "" = none
  Draw icon;
  ui::Family family = ui::Family::Plain;
  SkColor lit = 0;          // the colour of its lamp while it is on (Solo blue ...), 0 = the accent
  bool on = false;          // the tool in the hand; a switch that is on
  bool dim = false;         // nothing to do now
  bool clear = false;       // the picture says it without a name (Labels::Mix)
  float level = -1;         // 0..1, -1 = none
  bool bar = false;         // a dial of a device: its level is a bar along the slot's outer edge, in the colour of its kind
  bool middle = false;      // the bar starts in its middle
  ui::ValueKind of = ui::ValueKind::None;
  int steps = 0;            // so many marks along the outer edge
  int ticks = 0;            // of a dial with fixed positions: so many
  bool automated = false;   // a lane moves it
};

enum class Kind : uint8_t {
  None,    // an empty place
  Do,      // picked, done
  Held,    // on for as long as the button is down on it
  More,    // opens a second picker
  Slide,   // pulled up and down
  Other    // opens another picker in this one's place
};

struct Row {
  std::string id, text;
  SkColor color = 0;  // the song's own; 0 = none
  Draw icon;
  bool on = false;
  int depth = 0;      // how many groups it is in
};
struct List {
  std::string title;
  std::vector<Row> rows;
  bool toggles = false;   // each row a switch: several can be slid over
  bool swatches = false;  // rows are colours without a name
  char sign = 0;          // the letter of its lamps: S, M, R
  SkColor lit = 0;
  bool any = false;       // one is on, so there is something to clear
  bool tracks = false;    // rows are tracks: it can stand as a fan or as columns, too
};

struct How { std::string id, name, glyph; };  // a small picture (menu_icons.h) with one or two words

class Actions {
 public:
  struct App {
    decks::Actions::App deck;  // `notes` is filled in here
    std::function<std::string(const std::string& picker)> pickerName;
  };
  explicit Actions(App a);

  // the pointer is over the note editor: tools are the note editor's, until the next call
  void overNotes(bool on) { fNotes = on; }
  bool overNotes() const { return fNotes; }
  // what it was opened over, until the next call: the track ("" = none) and the dials of the device (none = no device)
  void over(std::string track, std::vector<std::string> dials) { fHere = std::move(track); fDials = std::move(dials); }
  void noteTool();                                 // looks which tool is in the hand, for "last tool"
  Slot handTool() const;                           // the tool in the hand here, as a slot
  Slot lastTool() const;                           // the one before it, empty = there is none yet

  Face face(const Slot& s);
  Kind kind(const Slot& s) const;
  void run(const Slot& s, bool other = false);     // Do; other = with Cmd / Ctrl: solo adds, or alone
  void held(const Slot& s, bool on);               // Held
  // it opens a list, and let go on the slot itself it is done: Solo of the track it was opened over
  bool atOnce(const Slot& s) const;

  // what the last steps that ran have done: false = it could not be done here. failed(): the name of the first of these
  const std::vector<bool>& ran() const { return fRan; }
  const std::string& failed() const { return fFailed; }
  // a step that puts a dial somewhere: where (0..1, -1 = it is no such step) and what kind of value that is
  float stepLevel(const Slot& s) const;
  ui::ValueKind stepKind(const Slot& s) const;
  std::string stepPlace(const Slot& s) const;  // "Pluck", "Filter": whose it is, where the name does not say it

  // ---- steps (model.h). One undo step for all of them; one that can do nothing now is passed over
  // s as a step: with a way that needs no hand and no list. Empty = it cannot be one. track: as in hows()
  Slot asStep(const Slot& s, const std::string& track = "");
  // the ways a step can work, the first is the one asStep() takes
  std::vector<How> stepHows(const Slot& s, const std::string& track = "");
  std::string stepWay(const Slot& s);  // how it works, in words: "Pluck", "To 1.20 kHz". "" = there is only one way

  List list(const Slot& s);                        // More
  void pick(const Slot& s, const std::string& row, bool other = false);  // a row that is no switch
  // the switches of a list. From press to release one undo step; a row changes once, however often the hand passes it
  void press(const Slot& s, const std::string& row, bool other = false);
  void over(const std::string& row);
  void release();
  bool pressing() const { return !fPassed.empty(); }
  void clear(const Slot& s);                       // all of them off

  void slideStart(const Slot& s);                  // Slide
  void slideTo(float up);                          // points above the place it began
  void slideEnd();
  bool sliding() const { return !fSlide.id.empty(); }

  // ---- for the settings and the Map cable
  // What a slot with this action can be asked for, the first is the usual one. track: the one it was mapped from ("" = none).
  // One entry or none = no question
  std::vector<How> hows(const std::string& id, const std::string& track = "") const;
  // the action of a control of the bars (ArrangeScreen::controlAt), "" = it has none
  std::string ofControl(const std::string& control) const;
  // what the Map cable found, as a slot; track: whose button it was, "" = nobody's
  Slot slotOf(const Control& c, std::string& track) const;
  Ground ground() const { return {A.deck.arr->window(), A.deck.arr, A.deck.cmds, A.deck.model}; }
  std::string name(const Slot& s) { return face(s).text; }
  static const std::vector<std::string>& smart();  // every "smart:" there is

 private:
  using Flag = ui::ArrangeScreen::Flag;
  song::Song* song() const { return A.deck.arr->song(); }
  int selected() const;
  int trackFor(const Slot& s) const;               // of "this:", "selected" and "here", -1 = none
  void runSteps(const Slot& s);
  bool runStep(const Slot& s);
  std::string knob(const Slot& s) const;           // the parameter a Slide turns, "" = by steps
  static bool flagOf(const std::string& id, Flag& f);
  App A;
  bool fNotes = false;
  std::string fHere;
  std::vector<std::string> fDials;
  std::vector<bool> fRan;
  std::string fFailed;
  decks::Actions fDeck;
  std::string fNow[2], fLast[2];                    // tools by id: over the tracks, over the notes
  struct Slide { std::string id, pid; double from = 0; int steps = 0; } fSlide;
  Flag fFlag = Flag::Solo;
  std::vector<std::string> fPassed;                 // track ids of the press under way
};

}  // namespace fn::picker
