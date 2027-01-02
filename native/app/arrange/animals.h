// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (Ilja, 30 Dec 2026): the assistant's animals, original line drawings (docs/assistant/team.md).
#pragma once
#include "include/core/SkColor.h"
#include "include/core/SkRect.h"

class SkCanvas;

namespace fn::ui {

enum class Animal { Fennec, Bat, Owl, Cat, Ibis, Jackal, Octopus, Axolotl,
  Falcon, Scarab, Cobra, Hippo, Croc, Frog, Hare, Raven, Bear, Spider, Bee, Dolphin, Whale, Elephant, Lyrebird, Tortoise, Peacock, Horse, Chameleon, Rooster, Woodpecker, Butterfly };

struct AnimalLook {
  SkColor ink = SK_ColorWHITE;
  bool big = false;   // the big drawing: thinner lines and the details
  bool tint = false;  // its closed shapes lightly filled
};

SkColor animalInk(Animal a);  // its own colour
// into the square r; `t` seconds into its movement (ears, wings or arms move and it blinks), -1 = it stands
void drawAnimal(SkCanvas* c, Animal a, const SkRect& r, const AnimalLook& look, float t = -1);

}  // namespace fn::ui
