// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: devices laid out by hand (Ilja, 22 Dec 2026: every instrument and effect easier to read, in the order
// the sound goes through it, with the dial sizes saying what matters).
// A design is one line of text per device (design.cpp). It only says WHERE every control stands and how big its dial is:
// no control is added, removed, renamed or given another key, so songs, presets, lanes and modulators are untouched.
//
//   tabs      "Tone> ... || Space> ..."      one tab needs no name
//   groups    "Level: ... | Timing: ..."     a group has a title and stands in its own sunk-in screen
//   columns   "a b + c d"                    side by side inside a group
//   rows      "a b / c d"                    stacked inside a column
//   a control its key: a small dial; "key*" = a medium dial, "key!" = the device's main dial (larger), "c:key" = a choice
//   "key=" = a one-line slider (name, bar and number in 18 pt): a column's sliders stand under each other in one stack.
//   "a ^ b" = a pair of times (attack and release): the two dials stand either side of the small curve they shape.
//   "a [] b" = a pair of cuts (low cut and high cut): the band they leave stands between, the second dial fills from its far end.
//   In a row that begins with a choice it stands in that row, a line of a table: "c:from c:to amount=".
//   For secondary settings where a stack fills a column that dials would leave half empty (Ilja, 23 Dec 2026: dials may
//   become sliders where that fits better). It does all a dial does (DevicePanel::wireSlider).
//   or switch; "c:@tools" = the row of small buttons that change the whole picture (InstPic::tools). A group named "~Name" floats: its dials stand free on the card, not in a sunk-in screen.
//   "{key} Name" = a group that shows only while that setting is on (not 0), "{!key} Name" = only while it is off. A control
//   may stand in two groups that never show together. "& Name" = a group under the one before it, in the same column.
//   "1 Catch" = a step: its number stands before the title. Only groups that are done in that order have one, at most six.
//   "_Name" = a group on a lighter ground in place of the outline: where its controls are black wells. One per device at most.
//   "$Listen: c:listen c:@compare c:@diff" = the listening buttons, in one strip along the device's foot. "@compare" switches the
//   effect off at the same loudness, "@diff" is Delta, which then leaves the side rail. Only where a device has more than
//   Difference to listen with. All of it: docs/native-ui/control-language.md.
//   "@clock Time" = a group with a small picture before its title (core/ui/menu_icons.cpp), coloured by what it sets: times,
//   frequencies and levels in the colour of their kind, all else in the device's. After every other mark of the group.
//   "#Heads: '_ '1 '2 / 'Place hp1 hp2" = a table: bars with their number alone. A word after ' is written as it is (_ = a
//   space): the first of a row is the row's name, a row of words alone is the heads of the columns.
//   "{mode=Heads} Heads > ..." = a tab that is there only while that setting is so.
//   The groups are packed into columns that use the card's whole height; the first column starts under the presets, the
//   others beside them (Ilja, 23 Dec 2026: compact, no empty room, around the preset button).
// A control the line forgets is not lost: it lands in a last group "More" (and designProblems() names it, so a test fails).
#pragma once
#include <string>
#include <vector>

#include "devices/catalog.h"

namespace fn::dev {

inline constexpr const char *kCompareCell = "@compare", *kDiffCell = "@diff";  // the two listening buttons every effect can have
inline constexpr const char* kListenCell = "@listen";  // the Limiter's own: Match, and Dry with its = (listen_keys.h)
inline constexpr const char* kToolsCell = "@tools";  // the row of the picture's tools, a "choice" that is no setting

void applyDesign(DeviceDef& d);  // replaces d.tabs when there is a design for d.type; else nothing changes
const char* designOf(const std::string& type, bool inst);  // the line, null = none
// every design against the catalog: keys that do not exist, controls named twice or forgotten. Empty = all fine
std::vector<std::string> designProblems(const std::vector<DeviceDef>& fx, const std::vector<DeviceDef>& inst);

}  // namespace fn::dev
