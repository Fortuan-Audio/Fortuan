// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: when the buttons of the top row and the transport bar move (live_icons.h draws them). Ilja, 25 Dec 2026.
#include <algorithm>
#include <cmath>

#include "arrange/arrange.h"
#include "arrange/frame_bars.h"
#include "arrange/bar_parts.h"
#include "arrange/live_icons.h"
#include "arrange/settings_mark.h"

namespace fn::ui {

void ArrangeScreen::lowLatencyShows() {
  const bool acts = latencyActive(), was = fLatBtn->on();
  fLatBtn->setOn(acts);
  MovingButton::calm = acts;
  if (fMark) fMark->overlayMoved();  // its blue dot
  if (fLiveBtn) fLiveBtn->invalidate();  // its bolt
  if (acts && !was && onNowAndThen) { fBoltDue = 0; onNowAndThen(); }
}

void ArrangeScreen::energyShows(bool there, bool paused, const std::string& tip) {
  if (!fLeaf) return;
  fLeaf->tip = tip;
  fLeaf->setPaused(paused);
  for (auto& k : fBarControls)
    if (k.id == "top.energy") {
      k.tip = tip;
      if (k.gone == there) { k.gone = !there; applyControls(); }
      return;
    }
}

void ArrangeScreen::accountShows(bool there, const std::string& tip, const std::string& initial) {
  if (!fAccountBtn) return;
  static_cast<AccountButton*>(fAccountBtn)->initial = initial;  // frame_bars.cpp builds it
  fAccountBtn->tip = tip;
  fAccountBtn->invalidate();
  for (auto& k : fBarControls)
    if (k.id == "top.account") {
      k.tip = tip;
      if (k.gone == there) { k.gone = !there; applyControls(); }
      return;
    }
}

// every change of the song has its number in the history: another number in the same song turns the hands back
void ArrangeScreen::historySeen() {
  const uint64_t seq = fSong->store().seq();
  if (fSeqOf == fSong.get() && seq != fSeqSeen) fHistB->turn();
  fSeqOf = fSong.get();
  fSeqSeen = seq;
}

// ---- now and then

double ArrangeScreen::nowAndThen(double clock, bool may) {
  auto between = [this](double a, double b) {
    fChance = fChance * 1664525u + 1013904223u;
    return a + (b - a) * ((fChance >> 8) & 0xffff) / 65535.0;
  };
  auto due = [&](double& at, double a, double b, bool first) {  // first = at once when it was not waiting yet
    if (at <= 0 && !first) { at = clock + between(a, b); return false; }
    if (clock < at - 0.02) return false;
    at = clock + between(a, b);
    return true;
  };
  const bool calm = latencyActive();
  if (due(fMarkDue, 27, 43, false) && may && !calm) fMark->stir();
  double next = fMarkDue;
  if (calm) {
    if (due(fBoltDue, 2.6, 3.4, true) && may && !stillNow) fBolt->pass();
    next = std::min(next, fBoltDue);
  } else fBoltDue = 0;
  if (fBell->urgent && fBell->urgent()) {  // a pause between two rings: nothing is drawn meanwhile
    if (due(fBellDue, 4.5, 4.5, false) && may) fBell->ring();
    next = std::min(next, fBellDue);
  } else fBellDue = 0;
  return std::max(0.05, next - clock);
}

}  // namespace fn::ui
