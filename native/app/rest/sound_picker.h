// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Sound Lab (View > Sound Lab). Rounds of the app's own presets: hear one, rate it with one key,
// now and then choose the better of two. The keys are one of seven layouts, drawn on a keyboard at the foot of the window.
#pragma once
#include <memory>
#include <string>
#include <vector>

namespace fn {
class AppCore;
}
namespace fn::ui {
class View;
}
namespace fn::frame {
class Prefs;
}

namespace fn::rest {

struct Reg;
void installPicker(AppCore& app, Reg& C);
void openPicker(AppCore& app, bool newest = false);  // newest: only the latest release's presets
int soundsLeft(const frame::Prefs& p, bool newest);  // presets with no rating yet

// what the headless test reads
struct PickerState {
  bool open = false, end = false, duel = false, playing = false;
  int at = 0, size = 0, system = 0;
  std::string key, mark;  // the sound that is up ("inst:saw/pad"), its mark
};
PickerState pickerState();

// the key systems, in menu order (0 = Numbers, the standard)
enum PickerAct {
  kWeak, kOkay, kGreat, kAmazing, kSwitch, kLoop, kHalf, kTwice, kStart, kRepeat, kDry, kBeat, kFavorite, kTweak, kMelody,
  kBack, kLater, kDislike, kBroken, kLast, kLike, kPickerActs
};
}  // namespace fn::rest
