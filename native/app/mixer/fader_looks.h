// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The Mixer's faders and the Mixer as other programs have it (right-click a fader, Settings > Mixer). Every one is flat and
// drawn by the channel itself. Ten are Fortuan's own; each of the others follows the habit of one program, in our shapes
// (Ilja, 29 Dec 2026: people who come from Ableton or Reaper should find their way at once; none of their artwork is used).
#pragma once
#include <iterator>
#include <string_view>

#include "include/core/SkCanvas.h"

namespace fn::ui {

// The numbers are what the settings keep (mixer.fader). Numbers under 38 that are not here were older designs: they show the
// Column now. Arrow right, Slim, Flat cap, Block, Zones, Number cap and Dots stay by Ilja's pick of 2 Jan 2027.
enum { kColumn = 7, kArrowRight = 25, kSlim = 28, kFlatCap = 31, kCap = 32, kBlock = 33, kLamps = 34, kZones = 35, kNumberCap = 36, kDots = 37, kFaderLive = 38, kFaderReaper, kFaderLogic, kFaderCubase, kFaderFl, kFaderBitwig, kFaderProTools, kFaderStudioOne };
// the order they are offered in
inline constexpr int kFaders[] = {kColumn, kCap, kLamps, kBlock, kZones, kNumberCap, kDots, kArrowRight, kSlim, kFlatCap, kFaderLive, kFaderReaper, kFaderLogic, kFaderCubase, kFaderFl, kFaderBitwig, kFaderProTools, kFaderStudioOne};
inline constexpr int kFaderLooks = (int)std::size(kFaders);
inline int faderAt(int place) { return place < 0 || place >= kFaderLooks ? kColumn : kFaders[place]; }  // 0..kFaderLooks - 1 -> the design
inline int offeredFader(int n) {
  for (int k : kFaders) if (k == n) return n;
  return kColumn;
}
const char* faderName(int n);

// How a channel's buttons stand and what colours they have, as one program has them (Settings > Mixer > Mixer like)
struct MixLike {
  const char* id;    // as the settings and keys.set name the program
  const char* name;
  int fader;
  SkColor mute, solo;  // 0 = Fortuan's own
  const char* order;   // the buttons: M mute, S solo, R record, T route
  bool side;           // in a column beside the fader, else in a row under it
  int activator;       // the mute button is lit while the channel sounds: 1 = it shows the channel's number, 2 = a dot
};
inline constexpr MixLike kMixLikes[] = {
    {"fortuan", "Fortuan", kColumn, 0, 0, "MSRT", false, 0},
    {"live", "Ableton Live", kFaderLive, 0xfff0c23c, 0xff4f9dff, "MSRT", false, 1},  // colour: the program's own Mute and Solo, the same in every theme
    {"reaper", "REAPER", kFaderReaper, 0xffe8575c, 0xffe8cf4a, "MSTR", true, 0},  // colour: the program's own Mute and Solo, the same in every theme
    {"logic", "Logic Pro", kFaderLogic, 0xff4fc6e8, 0xffecd34a, "MSRT", false, 0},  // colour: the program's own Mute and Solo, the same in every theme
    {"cubase", "Cubase", kFaderCubase, 0xffecd34a, 0xffe8575c, "MSTR", true, 0},  // colour: the program's own Mute and Solo, the same in every theme
    {"fl", "FL Studio", kFaderFl, 0xff8fd85a, 0xffef9a3c, "MRST", false, 2},  // colour: the program's own Mute and Solo, the same in every theme
    {"bitwig", "Bitwig", kFaderBitwig, 0xffef8a3c, 0xffecd34a, "SMRT", false, 0},  // colour: the program's own Mute and Solo, the same in every theme
    {"protools", "Pro Tools", kFaderProTools, 0xffef9a3c, 0xffd6dc52, "RSMT", true, 0},  // colour: the program's own Mute and Solo, the same in every theme
    {"studioone", "Studio One", kFaderStudioOne, 0xffe8575c, 0xffecd34a, "MSRT", false, 0},  // colour: the program's own Mute and Solo, the same in every theme
};
inline int mixLikeOf(const std::string_view id) {
  for (int i = 0; i < (int)std::size(kMixLikes); ++i) if (id == kMixLikes[i].id) return i;
  return 0;
}

// the two bars' width and the gap between them, on a channel and on the Master
struct ColumnSize {
  float bar, gap;
  float left = 13, right = 13;  // how far the fader's sign reaches from the middle of the bars, for the room beside them
  float on = 0, off = 0;        // the level in steps: lit and dark height, 0 = a plain bar
  float shift = 0;              // the bars stand this far right of the channel's middle
  float hh = 6;                 // half the height of the sign
  float reach = 13;             // where the sign ends on the right (left of the middle: a cap beside the bars)
};
inline ColumnSize columnSize(int n, bool) {
  switch (n) {
    case kCap: return {6, 1, 40, 13, 0, 0, 8, 16, -15};
    case kLamps: return {10, 2, 26, 15, 4, 2, 0, 6, 15};
    case kArrowRight: return {11, 2, 13, 24, 0, 0, 0, 6, 24};
    case kSlim: return {6, 1, 17, 13};
    case kFlatCap: return {11, 2, 19, 19, 0, 0, 0, 8, 19};
    case kBlock: return {19, 0, 20, 20, 0, 0, 0, 3, 20};
    case kZones: return {5, 0, 21, 21, 0, 0, 0, 3, 21};
    case kNumberCap: return {11, 2, 21, 21, 0, 0, 0, 9, 21};
    case kDots: return {6, 8, 17, 17, 5, 3, 0, 7, 17};
    case kFaderLive: return {6, 1, 9, 20, 0, 0, -4, 6, 20};
    case kFaderReaper: return {6, 1, 8, 30, 0, 0, -9, 20, 30};
    case kFaderLogic: return {6, 1, 29, 8, 0, 0, 8, 18, -10};
    case kFaderCubase: return {7, 2, 29, 9, 0, 0, 8, 17, -10};
    case kFaderFl: return {4, 1, 27, 6, 0, 0, 8, 9, -5};
    case kFaderBitwig: return {4, 0, 23, 13, 0, 0, 2, 6, 13};
    case kFaderProTools: return {6, 1, 25, 8, 0, 0, 7, 20, -11};
    case kFaderStudioOne: return {7, 2, 32, 9, 0, 0, 10, 9, -7};
    default: return {11, 2, 24, 13};
  }
}

// What a design draws: what stands behind the bars, its marks, and the sign at the height y where the fader stands.
// mid = the middle of the bars; top and bottom = the lane's.
struct ColumnInks { SkColor well, mark, bright, sign, cap, edge, track, ground; };
void paintColumnGround(SkCanvas* c, int n, bool master, float mid, float top, float bottom, float y, const ColumnInks& k);
void paintColumnSign(SkCanvas* c, int n, float mid, float y, const ColumnInks& k);

}  // namespace fn::ui
