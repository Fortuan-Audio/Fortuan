// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the setup of a new app (Ilja's picks FM1 PR4 CC2 WL2 LS2 AG2 LA2, 28 Dec 2026; docs/native-ui/setup.md): four
// short questions on a card beside the part of the app each one is about. On the first start the app is nearly empty and every
// question adds its part, over a small example song. "More" in a question opens the rest of its settings. The same card comes
// back with "Set up again", where each group is kept or goes back to its default first.
// A first start asks who is there before that. Somebody new to music programs gets three short pages and sound they play
// themselves, then the first tutorial over the example song; somebody who uses a DAW gets the four questions.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/ui/anim.h"
#include "core/ui/widgets.h"
#include "setup/items.h"

namespace fn::setup {

void install(AppCore& app);  // the commands and the first start

class Tiles;
class Stage;
class Signs;
class Setup;
Setup* openSetup(AppCore& app, bool first, bool unasked = false);  // first: with the example song and the covers; else "Set up again"
Setup* current();                            // the open one, or null

class Setup : public ui::View {
 public:
  Setup(AppCore& app, bool first);
  ~Setup() override;

  static constexpr int kAgain = -1, kLast = 4;
  static constexpr int kWho = -2, kKnow = -3, kHear = -4;  // the pages before the questions, on a first start
  static constexpr int kSigns = -5;                       // the small signs (signs.h): after the first sound, or before the questions
  static constexpr int kNone = -100;                       // no page is waited for
  bool welcome() const { return fStep <= kWho; }
  void level(const std::string& v);                        // "never", "little" or "daw"
  void knows(const std::string& what, bool on);            // "play", "read", "tech", "dj"
  void pad(int i, bool down);                              // a pad of the sound page: the example song's drums
  int padsHeard() const { return fPads; }
  Signs* signs() const { return fSigns; }                  // the page of small signs, while it shows
  int step() const { return fStep; }                 // kAgain, 0..3 the questions, kLast the last page
  bool first() const { return fFirst; }
  bool moreOpen() const { return fMore; }
  const Step& now() const { return steps()[(size_t)fStep]; }
  AppCore& app() const { return fApp; }

  enum Do { None, Next, Back, More, Close, Finish, Tour, Rebuild, Heard, SeeSigns };
  void act(Do a) { fDo = a; wakeAt(window()->now()); }  // on the next frame, never inside a button's own click
  void go(int step) { fTo = step; act(Rebuild); }
  void wearLook(const std::string& program);
  bool lookToo() const;
  void chosen(const std::string& item, const std::string& value);  // an option was picked on the card
  void point(const std::string& item);                              // the question whose later place is shown
  void drop(const ui::View* in);                                    // rows of choices under it are about to go
  void grown();                                                     // the card's content changed its height
  const std::string& pointed() const { return fPointed; }
  void keep(const std::string& item, bool on) { fBackTo[item] = !on; }  // "Set up again": yours, or the standard one
  bool keeps(const std::string& item) const { auto it = fBackTo.find(item); return it == fBackTo.end() || !it->second; }

  SkRect cardRect() const { return fCard->winRect(); }
  float cardScale() const { return fCard->fitScale(); }
  int cardColumns() const { return fCols; }
  bool cardScrolls() const { return fScroll && fScroll->content()->frame().height() > fScroll->frame().height() + 1; }
  SkRect part() const;                               // what the question is about, window points; empty = the whole app
  SkRect later() const;                              // the button of the pointed question; empty = it is not on the screen
  enum Cover { Middle, Heads, Top, Foot, kCovers };
  bool covered(Cover c) const { return fCover[c].to > 0; }
  SkRect coverRect(Cover c) const;

  void fitTo(SkSize s) override { if (s != fFit) { fFit = s; width(s.width()).height(s.height()); } }  // a size asks for a layout: said again in every layout, the window would draw for ever
  bool hitSelf(SkPoint p) const override;
  bool canFocus() const override { return true; }
  bool ownsSpace() const override { return true; }
  bool pointer(const PointerEvent& e, SkPoint p) override;
  bool scroll(const ScrollEvent&, SkPoint) override { return true; }
  bool key(const KeyEvent& e) override;
  bool text(const TextEvent&) override { return true; }
  void veils(std::vector<SkRRect>& out) const;
  void paint(SkCanvas* c, const ui::Ctx& x) override;
  bool tick(double now) override;
  void wake(double now) override;
  void cardLaid();  // after every layout of the card
  std::string describe() const override { return "Setup"; }

 private:
  friend Setup* openSetup(AppCore&, bool, bool);
  bool fUnasked = false;  // it opened by itself: the choice, then done
  SkSize fFit{0, 0};
  void build();
  void buildAgain();
  void buildStep();
  void buildWelcome();
  void newcomer();  // the end of the three pages: the simple app, the example song kept, the first tutorial
  void buildLast();
  void addItem(ui::View* to, const std::string& id);
  void addTest(ui::View* to, std::function<void()> after = {});
  void stand();
  void flowIn(ui::View* v, float pad);
  void columns(int n);
  void uncover(bool atOnce);
  void showNotes(bool on);
  void end(bool tour);
  void toneOff();
  AppCore& fApp;
  bool fFirst, fMore = false;
  bool shareTicked() const;
  void shareChosen();
  int fShare = -1;  // the share tick: -1 = not switched yet, else 0 / 1
  int fLookAsked = -1;  // "Its look and mixer too": -1 = not switched yet, else 0 / 1
  int fStep = 0, fTo = kNone, fObs = 0;
  int fPads = 0;
  Signs* fSigns = nullptr;
  int fSignsFrom = kWho;  // the page the signs came after: kWho (a DAW user), kHear (somebody new) or kLast (asked for)
  bool fNoSound = false;  // "No sound" on the sound page: the speakers are listed
  Do fDo = None;
  std::string fPointed;
  std::map<std::string, bool> fBackTo;
  std::vector<Tiles*> fTiles;
  ui::Box* fCard;
  ui::ScrollView* fScroll = nullptr;
  SkRect fStands = SkRect::MakeEmpty(), fSeen = SkRect::MakeEmpty(), fPart = SkRect::MakeEmpty(), fLater = SkRect::MakeEmpty();
  ui::Glide fCover[kCovers];
  ui::Glide fMoveX, fMoveY, fCue;  // the card gliding to its place; the pointer line: 1 = new, 0 = quiet
  double fFresh = 0, fCueAt = 0;  // when the bright line starts to fade
  int fCued = -9;
  float fMost = -1;  // the tallest the card may be: the window less its margins, in its own units
  int fReached = 0;
  ui::View* fFlow = nullptr;  // whose children stand in the columns
  float fFlowPad = 0;
  int fCols = 1, fChapter = 0;
  Stage* fStage = nullptr;
  ui::Toggle* fRemember = nullptr;  // "Remember where I wrote last"
  bool fDrag = false, fByHand = false;  // the card under the hand, and whether it was ever moved by it
  SkPoint fGrab{0, 0}, fHand{0, 0};
};

}  // namespace fn::setup
