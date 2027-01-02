// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a choice of two to five things shown side by side in one sunk-in row, the chosen one lit in the device's
// colour. The ways an echo can come back (Echo Tape) are drawn, the name of the chosen one stands over them. Wave shapes are drawn instead of written. Used by the redesigned devices (design.h) where a list button used to
// hide what the other choices are.
#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "core/ui/anim.h"
#include "core/ui/view.h"
#include "include/core/SkColor.h"

namespace fn::dev {

class ChoiceStrip : public ui::View {
 public:
  ChoiceStrip(std::string name, std::vector<std::pair<std::string, std::string>> opts, SkColor color);
  void setValue(const std::string& v);
  const std::string& value() const { return fValue; }
  void bare();  // without its name: the group it stands in says the same
  std::function<void(const std::string& value)> onPick;
  std::function<void(SkPoint at)> onMenu;  // right click, window coordinates: the same choice as a list
  static bool fits(const std::vector<std::pair<std::string, std::string>>& opts);  // few and short enough to stand side by side
  void paint(SkCanvas* c, const ui::Ctx& x) override;
  bool tick(double now) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;
  bool scroll(const ScrollEvent& e, SkPoint p) override;
  void hoverChanged() override { fHot = -1; invalidate(); }
  std::string hintAt(SkPoint p) const override;
  SkPoint placeOf(const std::string& v) const;  // the middle of that choice, window points
  std::string describe() const override { return "choice " + fName; }
  void speak(ui::Spoken& s) const override { s.role = ui::Role::Group; s.name = fName; }
  void spokenParts(std::vector<ui::SpokenPart>& out) const override;

  // the chosen block shines on the edges near it (Lit::kChoice), and its light takes this long to go over to the next one
  static constexpr double kFade = 0.12;

 private:
  int at(SkPoint p) const;
  int chosen() const;  // its place in the list
  void openPics();     // the list with pictures
  void choose(const std::string& v, bool byHand);  // the light goes over to the new block
  float title() const;  // the room its name takes
  SkRect cell(int i) const;
  std::string fName, fValue;
  std::vector<std::pair<std::string, std::string>> fOpts;
  std::vector<float> fW;
  SkColor fColor;
  bool fWaves = false, fEchoes = false, fBare = false, fPics = false;
  int fHot = -1;
  float fAcc = 0;
  int fFrom = -1;     // the block the light leaves (-1: none)
  ui::Glide fGo;      // 0 = on fFrom, 1 = on the chosen one
};

}  // namespace fn::dev
