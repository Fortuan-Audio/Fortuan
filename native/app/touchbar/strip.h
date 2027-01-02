// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the way to a touch strip above the keyboard (the Touch Bar of a MacBook Pro). A Strip takes finished pictures
// and says where fingers are; it knows nothing of what is on them. touchbar/bar.h draws the pages and knows nothing of the
// driver, so the same pages work on every system that has a Strip:
//   t1bridge.cpp   Linux on a MacBook with the T1 chip, through T1Bridge (tools/own-system)
//   strip_mac.mm   macOS, through Apple's NSTouchBar
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "include/core/SkPixmap.h"
#include "include/core/SkRect.h"
#include "include/core/SkRegion.h"
#include "include/core/SkSize.h"
#include "touchbar/slide.h"

namespace fn::tbar {

struct Finger { int id = 0; float x = 0, y = 0; };  // pixels of the strip
struct Input {
  std::vector<Finger> down;  // every finger on the glass now
  bool fn = false;           // the Fn key is held
};
enum class Light : uint8_t { Screen, Keys };

class Strip {
 public:
  virtual ~Strip() = default;
  std::function<void()> tell;                      // any thread: there is something for take(), or size() or dark() changed. Set before start()
  virtual void start() = 0;
  // the rest on the UI thread
  virtual SkISize size() const = 0;                // pixels; empty = it is not there now
  virtual int connection() const = 0;              // another number: it came back and knows no picture yet
  virtual bool dark() const { return false; }      // the computer's screen went dark because nobody uses it
  virtual bool plain() const { return false; }     // the system itself shows Esc, volume, brightness and the F keys beside it
  // where the system keeps Esc for itself: words stand in its place, nullptr = Esc again. signShown(): the glass has them
  virtual void sign(const char* /*words*/, uint32_t /*colour*/) {}
  virtual bool signShown() const { return false; }
  virtual void show(const SkPixmap& whole, const SkRegion& changed) = 0;  // copied; only the newest picture counts
  virtual bool take(Input& in) = 0;                // the next thing the fingers did, false = nothing more
  virtual void key(int code) = 0;                  // a key pressed and let go for the whole computer: Linux input numbers (kEsc, kF)
  virtual bool has(Light) const { return false; }
  virtual float level(Light) const { return 0; }   // 0..1, even steps for the eye
  virtual void setLevel(Light, float) {}
  // An open slider. true = from now on the strip moves it itself with every report of that finger, and changes the light; false =
  // the bar does. nullptr = it closed
  virtual bool slide(const Slide*) { return false; }
  // The buttons that light under a finger, in pixels. A strip with its own thread lights them the moment it hears of the finger,
  // without waiting for the window; the bar's own picture of the pressed button follows.
  virtual void pressable(const std::vector<SkIRect>&) {}
  // what was measured on the glass, one line each (Help > Performance report)
  virtual std::vector<std::string> report() const { return {}; }
};
constexpr int kEsc = 1;
constexpr int kF[12] = {59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 87, 88};

std::unique_ptr<Strip> makeStrip();  // nullptr = this computer has none

}  // namespace fn::tbar
