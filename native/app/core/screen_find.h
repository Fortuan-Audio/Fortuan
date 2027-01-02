// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: which kind of screen this is, found without asking (Ilja, 30 Dec 2026; docs/native-ui/screens.md).
// A screen tells its maker, model, size and colours (its EDID), not where its red, green and blue dots stand. So:
// the list of known screens first, then what the screen says of its technology, then its colours. Nothing leaves the computer.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/ui/screen_profile.h"

namespace fn {

struct ScreenInfo {           // what the platform knows of the screen under the window
  std::string id;             // the same after a restart
  std::string name, code;     // "Odyssey G80SD", "SAME030": where the system gives them without the EDID
  std::vector<uint8_t> edid;  // as the screen sent it; empty = the system keeps it
  double pxPerMm = 0;         // pixels Fortuan draws in a real millimetre
  float scale = 0;            // device pixels a point at 100 %
  int high = 0;               // device pixels down the screen (its shorter side, so an upright screen counts the same), 0 = not said
  bool laptop = false;        // the computer's own screen
  bool lcd = false;           // the system is sure that it is an LCD
  bool resampled = false;     // the system enlarges or shrinks the finished picture
  std::string sharp;          // the resolution at which it does not, as the system's own settings call it: "1440 x 900"
};

struct Readout {              // an EDID, read
  bool ok = false;
  std::string code, name;
  int px = 0, py = 0;         // the screen's own pixels
  float mmW = 0, mmH = 0;     // 0 = not said, or a size that cannot be
  float rx = 0, ry = 0, gx = 0, gy = 0, bx = 0, by = 0;  // its colours (CIE xy)
  int tech = 0;               // 1 LCD, 2 OLED, 0 not said
};
Readout readEdid(const std::vector<uint8_t>& e);

enum class Sure { No, Likely, Yes };  // Likely: only its colours say so
struct ScreenKind { ui::ScreenDots dots = ui::ScreenDots::Unknown; Sure sure = Sure::No; std::string name; };
ScreenKind screenKind(const ScreenInfo& s);
// pixels in a real millimetre, or 0 where the system's size and the screen's own cannot be believed
double density(const ScreenInfo& s);
int knownScreens();
std::string codeOf(uint32_t maker, uint32_t model);  // the numbers a system gives: "SAME030"

}  // namespace fn
