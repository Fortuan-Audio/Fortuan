// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Grow on the Push 1 (docs/native-ui/controllers.md, "Grow"). Shift + Double opens and leaves it. The bottom
// row is the clip as it was; each column is a grower, each row up further from it. A pad plays at the next bar. Select + pad
// keeps it, Shift + pad grows the pads out of it, Left goes back. Upper row: the three locks, Back, Build, Live. Dials: Far,
// Identity, Busy, Loose, Bright, Space.
#include <algorithm>
#include <cmath>

#include "ctl/grow_pads.h"
#include "ctl/push1.h"

namespace fn::ctl {
using namespace p1;
namespace grow = perform::grow;

namespace {
constexpr uint32_t kColumn[grow::kGrowers] = {0x30c0ff, 0x8090a0, 0xffa020, 0x30e060, 0xc060ff, 0xffd030, 0x20d0b0, 0xff4040};
}

bool Push1::growOn() const { return fGrow && fGrow->on(); }

void Push1::showGrow(bool on) {
  if (on == growOn()) return;
  if (on) {
    const int sel = fM.selectedTrack();
    if (sel < 0) { sayLine("Grow needs a track"); paint(); return; }
    releasePads();
    closeBrowser();
    closeView();
    endMotion();
    fArp.setOn(false, fHub.now());
    fGrow = std::make_unique<GrowPads>(fM);
    if (const std::string why = fGrow->open(sel); !why.empty()) { fGrow.reset(); sayLine(why); }
    else if (const std::string heard = fGrow->heard(); !heard.empty()) sayLine(heard);
  } else {
    fGrow->letGo(fHub.now());
    fGrow->close();
  }
  fGrowSelect = false;
  paint();
  fHub.rewake();
}

void Push1::growPad(int i, bool on) {
  if (!on) fGrow->release(i, fHub.now());
  else if (fGrowSelect) fGrow->keep(i);
  else if (fShift) sayLine(fGrow->grow(i));
  else fGrow->press(i, fHub.now());
  fHub.rewake();
}

void Push1::growDial(int i, int clicks) {
  if (i < GrowPads::DIALS && !fGrow->turn(i, clicks)) sayLine("Live: pads stay as they are");
  fHub.rewake();
}

void Push1::growButton(int cc, bool down) {
  if (cc == Shift) { press(cc, down); return; }
  if (cc == Select) { fGrowSelect = down; paint(); return; }
  if (!down) return;
  if (cc >= Row1 && cc < Row1 + 8) {
    switch (cc - Row1) {
      case 0: case 1: case 2: fGrow->lock(cc - Row1); break;
      case 3: fGrow->dropPage(!fGrow->dropPage()); break;
      case 5: sayLine(fGrow->back()); break;
      case 6: fGrow->live(false); break;
      case 7: fGrow->live(true); break;
      default: break;
    }
  } else if (cc == Left) sayLine(fGrow->back());
  else if (cc == Play) { if (fM.playing()) fM.stop(); else fM.play(); }
  else if (cc == Undo) { fM.undo(); fGrow->reread(); }
  fHub.rewake();
}

void Push1::wantGrow(Want& w) {
  GrowPads& g = *fGrow;
  const double beat = fM.edgeBeat();
  const bool blink = beat * 2 - std::floor(beat * 2) < .5;
  for (int i = 0; i < 64; i++) {
    const int cell = g.cellOf(i);
    const uint32_t rgb = cell == GrowPads::ORIGINAL ? 0xffffff : g.kept(i) ? 0xff60b0 : kColumn[i % 8];
    const bool here = cell == g.playing() && (cell != GrowPads::ORIGINAL || i == 0);
    int step = 0;
    if (g.offers(i)) step = here ? fLv.flash : cell == GrowPads::ORIGINAL || g.kept(i) ? fLv.info : fLv.mark;
    if (cell == g.queued() && (cell != GrowPads::ORIGINAL || i == 0)) step = blink ? fLv.flash : 0;
    lit(w, i, here ? 0xffffff : rgb, step);
  }
  w.btn.fill(kOff);
  w.btn[Double] = kFull;
  w.btn[Play] = fM.playing() ? kFull : kLit;
  w.btn[Undo] = kLit;
  w.btn[Select] = fGrowSelect ? kFull : kLit;
  w.btn[Shift] = kLit;
  w.btn[Left] = kLit;
  for (int k = 0; k < 3; k++) w.btn[Row1 + k] = g.locked(k) ? kFull : kDim;
  w.btn[Row1 + 3] = g.dropPage() ? kFull : kDim;
  w.btn[Row1 + 5] = kLit;
  w.btn[Row1 + 6] = g.steer().live ? kDim : kFull;
  w.btn[Row1 + 7] = g.steer().live ? kFull : kDim;
  w.glow.clear();
  std::vector<std::string> dials, values, columns;
  for (int k = 0; k < GrowPads::DIALS; k++) {
    dials.push_back(GrowPads::dialName(k));
    values.push_back(std::to_string((int)std::lround(g.dial(k) * 100)) + "%");
  }
  dials.push_back("Clip"), values.push_back(shortName(g.clipName().empty() ? "Clip" : g.clipName(), 8));
  for (int k = 0; k < grow::kGrowers; k++)
    columns.push_back(!g.dropPage() ? grow::name((grow::Grower)k) : k < grow::kDropMoves ? grow::name((grow::DropMove)k) : "");
  auto mark = [&](int k, const char* name) { return std::string(g.locked(k) ? "*" : "") + name; };
  w.line = {cells8(dials), cells8(values), cells8(columns), cells8({mark(0, "Rhythm"), mark(1, "Notes"), mark(2, "Sound"), g.dropPage() ? "*Drop" : "Drop", "", "Back", "Build", "Live"})};
  if (fSayT >= 0 && fHub.now() - fSayT < 1.8) w.line[2] = fSay;
  for (auto& l : w.line) l.resize(68, ' ');
}

}  // namespace fn::ctl
