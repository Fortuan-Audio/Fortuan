// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Tool Picker, Watch me. Edit mode goes, the app works as always, and what is done in it becomes a step of one
// slot: a command, a tool, Mute, Solo or Record arm of a track, a dial (to where it stands at the end). A small list shows them;
// Stop brings edit mode back with them in the slot. It looks after a click, a key and a command (System), never by itself: no frame,
// no timer while nothing is done.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "picker/layer.h"

namespace fn::picker {

class System;

class Watch : public ui::View {
 public:
  Watch(System& sys, ui::Window& w, std::string picker, int slot, SkPoint at, const SkRect& beside, std::shared_ptr<Watch*> cell);
  ~Watch() override;
  void look();                            // what is another one than before
  void command(const std::string& id);    // it ran
  void stop();                            // the steps into the slot, and edit mode again
  const std::vector<Slot>& steps() const { return fSteps; }
  SkRect card() const { return fCard; }
  SkRect stopRect() const;

  void fitTo(SkSize s) override;
  bool hitSelf(SkPoint p) const override { return fCard.contains(p.x(), p.y()); }
  std::string describe() const override { return "Watching"; }
  void paint(SkCanvas* c, const ui::Ctx& x) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;

 private:
  struct Now { std::map<std::string, int> flags; std::string tool, knob; double at = -1; };
  Now seen() const;
  void add(const Slot& s);
  void lay();
  System& P;
  Actions& A;
  std::shared_ptr<Watch*> fCell;
  std::string fPicker;
  int fSlot;
  SkPoint fAt;
  SkRect fBeside, fCard = SkRect::MakeEmpty();
  SkSize fRoom, fFit{-1, -1};
  size_t fHad;                            // steps the slot had before
  Now fWas;
  std::vector<Slot> fSteps;               // the new ones
  bool fHot = false, fGone = false;
};

}  // namespace fn::picker
