// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Tool Picker, the gesture. AppCore gives it every press, move, key and
// scroll before anything else in the app hears of it:
//   down      the middle is fixed there; the picker stands around it at once (or after Picker::delay)
//   flick     past 28 points and let go before it is on the screen: picked all the same
//   let go    on a slot: picked. In the middle: it stays open and a click picks. In a direction without a slot: closed
//   Escape, right click, a click in the middle: closed, nothing changed
// It can never stay in the hand: a lost release, another window, a dialog, another song and the end of the app all close it.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "picker/actions.h"
#include "picker/edit.h"
#include "picker/layer.h"
#include "picker/model.h"
#include "platform/platform.h"

namespace fn {
class AppCore;
}

namespace fn::picker {

extern double (*clock)();  // seconds; a test has its own

class System;
class Watch;
System*& systemOf();  // the app's, for the settings page; null while there is none

class System {
 public:
  System(AppCore& app, Actions::App a);
  ~System();

  // ---- the pickers. set() keeps them in the settings; the setting changed from outside is read by itself
  const Sets& sets() const { return fSets; }
  void set(Sets s);
  Actions& actions() { return fAct; }
  // Why this picker's button or key does not open it ("" = it does): an added mouse tool or an earlier picker has it. Whoever
  // had the button first keeps it, so nobody loses a set-up that works; the settings page says this line beside the trigger
  std::string clash(const Picker& p) const;
  void useHere(const std::string& id);  // whoever has its button gives it up: the added mouse tool goes, the other picker has none
  // Opens it as if its button was pressed and let go there (window points): a click picks. For a command and "Try it"
  bool show(const std::string& id, SkPoint at);
  // ---- changing the slots, right where the picker stands (picker/edit.h). slot: chosen at once, -1 = none
  Editor* edit(const std::string& id, SkPoint at, int slot = -1, std::function<void()> done = {});
  // "Watch me": what is done in the app becomes steps of that slot (picker/watch.h)
  void watch(const std::string& id, int slot, SkPoint at, const SkRect& card);
  Watch* watching() const { return *fWatch; }
  Editor* editLast();                    // the one used last, where it was; the first one at the pointer
  Editor* editor() const { return *fEditor; }

  // a click or a release on an empty slot, after the picker has closed. Null = the editor opens there
  std::function<void(const std::string& picker, int slot, SkPoint at)> onEmpty;

  // ---- what the app hands over. true = used up
  bool pointer(const PointerEvent& e);  // as the platform sends it
  bool scroll(const ScrollEvent& e);
  bool key(const KeyEvent& e);
  void handsChanged();  // another mouse, or none: the pickers of a new app follow it (mice/hands.h)
  bool ateText() const { return fAte; }  // the letter of a key that opened it is not text
  void mods(uint32_t m);                 // Shift, Cmd, Alt went down or up
  void timeUp();                         // Host::callLater
  void lost();                           // another window or program has the keyboard: no release comes any more
  void cancel();                         // closed, nothing picked

  bool open() const { return fState != State::Closed; }
  bool held() const { return fState == State::Held; }
  const Layer* layer() const { return fState == State::Closed ? nullptr : *fCell; }

 private:
  enum class State : uint8_t {
    Closed,
    Wait,  // "picker.wheel" = move: down, and still open whether the view moves or the picker opens
    Held,  // the button or key is down
    Open   // let go in the middle: it waits for a click
  };
  enum class Hand : uint8_t { None, Rows, Slide, Hold };  // what a press inside is doing
  void read();
  Place placeAt(SkPoint p) const;
  std::vector<std::string> dialsAt(SkPoint p) const;  // of the device under it, as the macro dials count them
  void tellOver(Layer& l) const;              // the layer says what it was opened over
  std::string trackAt(SkPoint p) const;       // the track under it by its id, "" = none
  int forPress(uint32_t mods, int button, Place here) const;  // which picker, -1 = none. One made for this place comes first
  int forKey(const KeyEvent& e, Place here) const;
  bool may(SkPoint p, bool byKey, int button) const;
  void begin(int i, SkPoint p);
  bool draw(int i);
  void move(SkPoint p, bool hold);
  void letGo(SkPoint p);
  void pressAsUsual(Key k, uint8_t pos);  // a tap of the picker's key goes to its command
  void press(SkPoint p, bool other);
  void pressEnd();
  void act(int slot, SkPoint p, bool other);  // a slot was chosen
  void openList(int slot, SkPoint p);
  void close(int chosen, SkPoint p, bool tell = true);
  void endHand();
  bool rests() const;                         // the middle has something to do now: the tool before this one
  void stays();                               // it waits for a click
  bool lastTool(SkPoint p);                   // and that is done
  void drop();                                // the layer goes now, without its last motion
  bool away(SkPoint p) const;
  bool alive();                               // false = the song or the layer went, or the window has another size: closed
  void pointAt(int slot);
  const Slot& slotAt(int i) const { return fNow.slots[(size_t)i]; }

  AppCore& fApp;
  ui::Window& W;
  Actions fAct;
  Sets fSets;
  int fToken = 0;
  std::shared_ptr<Layer*> fCell = std::make_shared<Layer*>(nullptr);
  std::shared_ptr<Editor*> fEditor = std::make_shared<Editor*>(nullptr);
  std::shared_ptr<Watch*> fWatch = std::make_shared<Watch*>(nullptr);
  void glance();                              // Watch looks as soon as the app has done what this press or key does
  std::string fLastId;                        // the picker that was open last, where and until when
  SkPoint fLastAt{0, 0};
  double fLastT = -1e9;
  State fState = State::Closed;
  Hand fHand = Hand::None;
  Picker fNow;                                // the open one, as it was when it opened
  Feel fFeel;
  Place fPlace = Place::Arrange;              // where it opened
  bool fOut = false;                          // the hand has left the middle since the press
  int fIndex = -1;
  SkPoint fAt{0, 0}, fP{0, 0};                // where it went down; where the hand is
  double fT = 0, fDwell = -1;                 // when it went down; when the pointed slot opens by itself, -1 = it does not
  PointerEvent fDown;                         // the press as it came, for "move at once = move the view"
  uint32_t fMods = 0, fEat = 0;               // buttons whose release is ours
  bool fByKey = false, fAte = false, fUsed = false;  // fUsed: a list was worked on with the left button
  struct Down { Key key = Key::Unknown; uint8_t pos = 0; bool is(const KeyEvent& e) const { return key != Key::Unknown && (e.key == key || e.pad == key || (e.pos && e.pos == pos)); } };
  Down fKey, fSpent;                          // the key that holds it; a key that is down still, whose picker is gone
  bool fPassing = false;
  int fSlot = -1;                             // of the hand's Slide or Hold
  SkPoint fFrom{0, 0};                        // where a slide began
  const void* fSong = nullptr;
  int fSongs = 0;
};

}  // namespace fn::picker
