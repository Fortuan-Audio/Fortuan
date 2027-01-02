// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Grid's patch as steps (Ilja's pick BL3): the sound, or the notes, from left to right as a row of
// cards. What moves a step stands in its card ("Moved by LFO"), what is mixed in too. It is the same patch as the cables
// show: a step that is added, moved or taken away changes modules and cables, and nothing is hidden (what stands on its own
// is counted at the end). It draws only when something changed and has no timer.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/ui/widgets.h"
#include "devices/grid_view.h"

namespace fn::dev {
namespace grid {

struct Side { int mod = -1; bool moves = false; };          // moves: on a control input, else mixed in
struct Step { int mod = -1; std::vector<Side> sides; std::vector<std::string> also; };  // also: what comes in from another card
struct StepList {
  std::vector<Step> steps;
  int loose = 0;
  std::vector<Step> notes;                                  // an instrument's note steps, from Notes In to Notes Out; they come before its sound
  const std::vector<Step>& chainOf(int mod) const;          // the row that module is a step of (steps, if none)
};  // from the first to the Output; loose: modules nothing here hears
StepList readSteps(const Patch& p);

bool passes(const Kind& k);                                  // sound or notes go through it: it can stand between two steps
// a module before that step, on its cable. "" = it does not fit there; else its id
std::string stepBefore(Patch& p, const std::string& id, const std::string& type);
bool stepSwap(Patch& p, const std::string& a, const std::string& b);  // a, then b: now b, then a
void stepRemove(Patch& p, const std::string& id);            // the cable goes on past it; what only moved it goes with it
// an instrument's note step: before its Notes Out, with Notes In and Notes Out when they are not there yet. "" = it does not fit
std::string noteStep(Patch& p, const std::string& type);
std::string stepMover(Patch& p, const std::string& id, const std::string& type);  // an LFO, a Dice... on its free control input
bool canMove(const Patch& p, const std::string& id);         // it has a control input that is free

}  // namespace grid

struct ModuleDial { ui::Dial* dial; std::string id; const grid::Knob* k; };

class StepsView : public ui::View {
 public:
  StepsView(GridHost host, bool big);
  void refresh();                          // the song changed
  std::function<void()> onEdited;
  std::function<void()> onCables;          // small view: show the cables
  void paint(SkCanvas* c, const ui::Ctx& x) override;
  std::string describe() const override { return "grid steps"; }
  int builds = 0;                          // tests

 private:
  void build(const grid::Patch& p);
  void controls(ui::View* to, const grid::Patch& p, int mod);
  void change(const std::function<bool(grid::Patch&)>& f, const std::string& key = "g");
  void stepMenu(const std::string& id, SkPoint at);
  void addMenu(const std::string& before, bool source, SkPoint at);
  void noteMenu(SkPoint at);                // the first note step of an instrument
  void row(const grid::Patch& p, const std::vector<grid::Step>& steps);
  std::shared_ptr<int> fAlive = std::make_shared<int>(0);  // menus outlive the view
  GridHost fHost;
  bool fBig;
  std::string fShape;
  ui::View* fRow = nullptr;
  std::vector<ModuleDial> fDials;
  std::vector<ui::View*> fPics;
};

}  // namespace fn::dev
