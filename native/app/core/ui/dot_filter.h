// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the colour fringes of a QD-OLED screen (Ilja, 2 Jan 2027). Green sits high in a pixel of that screen,
// red and blue low, so an edge shows green above and purple below. With the setting on, green is dimmed where the pixel
// above is darker and red and blue where the pixel below is darker, mixed as light (not as stored numbers). Nothing else
// changes: a flat area stays bit for bit, and no colour ever gets brighter.
// It works on the finished picture (Window::present), only on a QD-OLED that shows it pixel by pixel, and only when the
// user switched it on. It never switches itself on.
#pragma once
#include "core/ui/screen_profile.h"

namespace fn::ui {

inline float fringeCut = 0;  // how much of the step is taken, 0 = off; frame/screens.cpp sets it from the setting
inline float fringeNow() { return screenProfile.perColour() ? fringeCut : 0; }
inline float fringeCutOf(const auto& choice) { return choice == "soft" ? 0.25f : choice == "medium" ? 0.4f : choice == "strong" ? 0.6f : 0.f; }

}  // namespace fn::ui
