// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what stands on the touch strip above the keyboard (Ilja, 26 Dec 2026: pick TB2, then PB1 AU3 LK3 AB3). From left
// to right: Esc, or in Live its sign (Ilja: "a live on escape"), Play, Record, the button with the list of pages, the page, in Live
// the countdown and the lock, and volume, screen light and key light: a touch on their left or right half is one step down or up, a
// finger that slides or stays opens a slider under itself (Ilja, 27 Dec 2026). The page follows what the person works at (touchbar/place.h) and is the
// Stage in Live and while the Stage window is open; one picked by hand stays until that changes. While Fn is held there are buttons
// for Fortuan, the last of them shows F1 to F12. The pages are touchbar/page.h, the way to the glass is touchbar/strip.h.
// On macOS Esc, volume and what Fn shows are the system's; there the list of pages has the Fn row too. docs/native-ui/touch-bar.md
// Drawing rules (docs/perf/cpu-rules.md): no loop and no timer of its own. frame() runs with the app's own frames, compares, and
// draws only the part that changed, 60 times a second at most, under a finger at once; while nothing changes nothing is drawn or sent.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "include/core/SkSurface.h"
#include "touchbar/page.h"
#include "touchbar/strip.h"

namespace fn::tbar {

class Bar {
 public:
  Bar(ui::Window& w, App a, std::unique_ptr<Strip> s, std::function<void()> wakeFromThread);
  ~Bar();
  void frame();  // UI thread, with the app's frames and after every wake
  void pump();   // UI thread: the strip said something (Host::wakeFromThread)
  std::vector<std::string> report() const;  // what the strip measured on the glass

  static constexpr float kHigh = 30, kEscW = 52, kMoreW = 42, kLiveW = 50, kLeftW = 112, kGap = 6, kLampW = 72;
  Strip& strip() { return *fStrip; }  // the light of the screen and the keys, for whoever else wants to change it
  bool sliding() const { return fSliding; }
  bool locked() const { return fLocked; }
  Kind kind() const { return fKind; }
  SkRect room() const;           // where the page is, in points
  SkRect where(const std::string& name) const;  // tests: a button by its words, empty = it is not there
  const SkSurface* picture() const { return fSurf.get(); }  // tests

 private:
  class Wake;
  enum What : uint8_t { None, Esc, Volume, Screen, Keys, ThePage, Play, Record, LiveSign, Left, Pages, Lock, FKeys, Tools,
                       F1, Pick = F1 + 12, Do = Pick + kKinds };  // F1 + 0..11; Pick + a page; Do + a command of the Fn row
  struct Button { int what; SkRect r; };
  struct Doing { const char* id; const char* name; };
  static const std::vector<Doing>& doings(bool live);
  float left() const;            // where Play begins
  float right() const;           // where what stands at the right end begins, the lock and the lights
  bool counts() const { return fLive && fKind != Kind::Stage; }  // the Stage page says it itself
  int fits(float w) const;       // how many commands of the Fn row have room
  std::string words(int what) const;
  bool lit(int what) const;
  bool dead(int what) const { return fLocked && what != Esc && what != LiveSign && what != Left && what != Lock && !lamp(what); }  // the lock is shut
  static bool lamp(int what) { return what >= Volume && what <= Keys; }
  int lamps() const { return fPlain ? 0 : 1 + fStrip->has(Light::Screen) + fStrip->has(Light::Keys); }
  float level(int what) const;   // 0..1
  void setLevel(int what, float v);
  void open(int what, int finger, float px);  // the slider under a finger
  void shut();
  SkRect over() const;           // what the open slider covers
  uint64_t look(const Button& b) const;  // another number = it looks different
  void again(const SkRect& r);   // points: has to be drawn
  bool dirtyAt(const SkRect& r) const;
  void go(Kind k);
  void follow();
  std::vector<Button> buttons() const;
  void put(const Input& in);
  void press(int what, float px);
  void forget();                 // every finger, without what lifting would do
  void pressables();             // tells the strip which buttons light under a finger
  void draw();
  void button(SkCanvas* c, const ui::Ctx& x, const Button& b);
  void later(double t);
  double now() const;

  ui::Window& fWin;
  App fApp;
  std::unique_ptr<Strip> fStrip;
  std::unique_ptr<Page> fPage;
  std::unique_ptr<Wake> fWake;
  sk_sp<SkSurface> fSurf;
  struct Touch { int what = None; float x = 0, y = 0, x0 = 0; double t = 0; };
  std::map<int, Touch> fOn;      // the fingers on the glass and what each came down on
  int fCount = 0;
  float fScale = 2, fWide = 0;
  bool fFn = false, fDark = false, fToldDark = false, fAll = true, fNow = false, fSwallow = false;
  bool fPageTouched = false;
  double fDrawn = -1, fUsed = -100, fListT = 0, fWakeAt = 0;
  SkRegion fDirty;               // pixels to draw
  bool fSliding = false, fTheirs = false;  // a slider is open; the strip moves it itself
  Slide fSlide;
  int fSlideOf = None;
  float fSlideX = 0;             // pixels
  Kind fKind = Kind::Song, fWant = Kind::Song;  // the page that shows; the one that belongs to what the person works at
  bool fPlain, fList = false, fTools = false, fKeys = false, fLive = false, fLocked = false;  // the system shows Esc and volume itself (macOS); the list of pages; the Fn row picked from it (macOS); F1 to F12 in the Fn row; Live is on; the lock
  double fLockT = 0, fSignT = 0;  // since when a finger holds the lock, the sign of Live; 0 = none does
  std::string fLeft;             // Live's countdown
  bool fWaits = false, fSigned = false;  // a part waits; the sign stands in the place of the system's Esc
  std::map<int, uint64_t> fLooks;  // how each button looked when it was drawn
  std::vector<SkIRect> fPressable;  // what the strip was last told
};

}  // namespace fn::tbar
