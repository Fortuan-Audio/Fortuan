// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: how a pad of a song looks on the Push (SongPads::Pad says what it means). Nothing else decides it, so another look
// goes here. Lights change on half beats and hits only: the Push 1 flickers when they are streamed.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>

#include "ctl/push_light.h"
#include "ctl/song_pads.h"

namespace fn::ctl {

inline uint32_t songColour(const std::string& part, int stem) {
  // checked as red-green blind eyes see them: any two differ in brightness too
  static constexpr struct { const char* id; uint32_t rgb; } known[] = {{"kick", 0xff3010}, {"drums", 0xff3010}, {"tops", 0xffb000}, {"bass", 0x1060ff}, {"synth", 0xd890ff}, {"vocals", 0xff40a0}, {"rest", 0x20d060},
      // parts of the open song (ctl/own_song.h)
      {"snare", 0xffe070}, {"hats", 0xff9000}, {"perc", 0xa04000}, {"chords", 0x9040ff}, {"lead", 0x80f0ff}, {"fx", 0x008070}};
  for (auto& k : known) if (part == k.id) return k.rgb;
  static constexpr uint32_t more[] = {0x00d0c0, 0xff7000, 0x60ff20, 0x8060ff};
  return stem < 0 ? 0xffffff : more[stem & 3];
}

inline PadLight songLight(const SongPads::Pad& p, uint32_t rgb, const PadLevels& lv) {
  using S = SongPads::Says;
  auto at = [&](uint32_t c, int step) { return PadLight{c, (int8_t)step}; };
  switch (p.says) {
    case S::Empty: return at(0, 0);
    case S::Heard: return at(0xffffff, 1);                                           // hit, not known yet
    case S::Learning: return at(rgb, std::max(2, (int)std::lround(p.level * lv.info)));  // the surer, the brighter
    case S::Linked: return at(rgb, std::max(2, (int)std::lround(p.level * lv.mark)));     // Ilja's pick: known well is bright, a guess is dim
    case S::Next: return at(rgb, p.level < 1 ? lv.mark + 1 : lv.info + 1);              // it grows until it is time, brighter than any that waits
    case S::Now: return at(p.stem < 0 ? 0xffffff : rgb, lv.flash);                    // Ilja's pick: the colour always says which part it is
    case S::Variation: return at(0, 0);                                              // Ilja's pick: a dot in the Push window, the real pad stays dark
    case S::Held: return at(rgb, 1);
    case S::Home: return at(0xffffff, p.level > 0 ? lv.flash : 2);
    case S::OffSong: return at(0xffffff, 2);
  }
  return at(0, 0);
}

}  // namespace fn::ctl
