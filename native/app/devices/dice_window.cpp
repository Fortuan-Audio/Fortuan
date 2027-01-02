// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the small window of an instrument's dice (see dice_window.h).
#include "devices/dice_window.h"

#include <cmath>
#include <map>

#include "core/ui/win_tab.h"

namespace fn::dev {
using namespace fn::ui;

namespace {
// kept while the app runs: how far, and what is locked in each kind of instrument
float& howFar() { static float f = 0.35f; return f; }
std::map<std::string, std::set<std::string>>& allLocks() { static std::map<std::string, std::set<std::string>> m; return m; }
}  // namespace

std::set<std::string>& DiceWindow::locks() { return allLocks()[fD ? fD->type : std::string()]; }

DiceWindow::DiceWindow() : Box(Box::Panel, 6, true) {
  width(320).padding(10).gap(8);
  addFloatPill(this, "Randomize", [this] { if (onClose) onClose(); }, [this] {
    std::vector<ui::MenuItem> m = {{"Lock all groups", [this] { for (auto& g : fGroups) locks().insert(g.first); sync(); }}, {"Unlock all groups", [this] { locks().clear(); sync(); }}};
    for (ui::MenuItem& i : m) i.disabled = fGroups.empty();
    return m;
  });
  setGlass("dice");
  fName = add<Label>("", 2, Label::Ink, 700);
  fName->oneLine();
  View* row = add<View>();
  row->row();
  fFar = row->add<Slider>(150);
  fFar->grow();
  fFar->setLook(Slider::Text, "Amount");
  fFar->tip = "How much changes. Left: a few dials move a little. Right: a completely different sound";
  fFar->onChange = [this](float v) { howFar() = v; sync(); };
  fSays = add<Label>("", 1, Label::Mut);
  fLocks = add<View>();
  fLocks->row().wrap().gap(4);
  fRoll = add<Button>("Randomize", [this] { if (onRoll) onRoll(howFar(), locks()); });
  fRoll->height(30);
  fRoll->tip = "New values for this instrument's dials. One undo brings the sound back";
  sync();
}

void DiceWindow::setInstrument(const DeviceDef* d) {
  if (d == fD && (d || fName->text() != "")) return;
  fD = d;
  fLocks->clearChildren();
  fGroups.clear();
  if (d)
    for (const DiceGroup& g : diceGroups(*d)) {
      Button* b = fLocks->add<Button>(g.name, [this, n = g.name] { if (!locks().erase(n)) locks().insert(n); sync(); });
      fGroups.push_back({g.name, b});
    }
  fName->setText(!d ? "No instrument here" : d->name);
  sync();
}

void DiceWindow::sync() {
  const float f = howFar();
  fFar->setValue(f);
  fFar->setRead(std::to_string((int)std::lround(f * 100)) + "%");
  size_t held = 0;
  for (auto& [n, b] : fGroups) {
    const bool on = locks().count(n) > 0;
    held += on;
    b->setOn(on);
    b->tip = on ? n + " is locked and stays as it is. Click to unlock it" : "Lock " + n + ": it stays as it is";
  }
  fSays->setText(fGroups.empty() ? (fD ? "Nothing to randomize in this instrument." : "Pick a track with an instrument.")
                 : held == fGroups.size() ? "Everything is locked."
                 : std::string("Locked groups stay as they are:"));
  fFar->setEnabled(!fGroups.empty());
  fRoll->setEnabled(held < fGroups.size());
  invalidate();
}

bool DiceWindow::key(const KeyEvent& e) {
  if (!e.down || e.key != Key::Escape) return false;
  if (auto f = onClose) f();  // (frees this view)
  return true;
}

}  // namespace fn::dev
