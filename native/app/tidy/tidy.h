// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: File > Clean Up Project (docs/native-ui/tidy.md). A song made in a hurry gets names, colours, an order, folder
// groups and an archive of its leftovers, and the sound stays the same: the window renders the song before and after and takes
// the clean-up back when they differ. What was there before is kept as a layout of its own ("my layout"), apart from the sound,
// and can be put back at any time, also over what a collaborator sent.
// This header and tidy.cpp work on the song's value only: no windows, no engine.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "../../model/value.h"

namespace fn::tidy {

enum class Family { Drums, Bass, Music, Vocals, Fx, Other };
struct FamilyInfo { const char* name; const char* color; };
const FamilyInfo& info(Family f);
Family familyOf(const std::string& role);
const char* labelOf(const std::string& role);  // "kick" -> "Kick"

struct Options {
  bool keepMine = true;  // keep the order and the colour habits the song already has, fill the gaps only
  bool names = true, colours = true, order = true, groups = true, leftovers = true;
};

// one track or group of the song as Clean Up sees it
struct Item {
  std::string id, was, name, role, why;  // why: where the role came from: "name", "instrument", "clips", "sound", "notes", "you", ""
  Family family = Family::Other;
  std::string color;
  bool group = false, archive = false;
  bool unsure = false;  // guessed from the sound or the notes, or not known: the window asks
};
struct Plan {
  std::vector<Item> items;           // in the song's order, without returns
  std::vector<Family> folders;       // the folder groups that would be made
  int renamed = 0, recoloured = 0, archived = 0;
  bool moves = false;
};

bool defaultName(const std::string& name);  // "Audio 7", "Instrument", "": nobody typed it
// heard: id -> role found by listening; chosen: id -> role the person picked
Plan plan(const fm::Value& song, const Options& o, const std::map<std::string, std::string>& heard = {},
          const std::map<std::string, std::string>& chosen = {});

// names, colours, order and folders of the plan laid into the song. Archiving is the caller's (Song::archiveTrack)
fm::Value apply(const fm::Value& song, const Plan& p, const Options& o);

// ---- layouts: the names, colours, order and folders, apart from the sound
fm::Value layoutOf(const fm::Value& song);
// the song with this layout on it. Tracks the layout does not know (a collaborator's) go behind the closest of the known ones
// and are told in added. Nothing that sounds is changed
fm::Value withLayout(const fm::Value& song, const fm::Value& layout, std::vector<std::string>* added = nullptr);
// a group that does nothing to the sound: only a folder
bool plainGroup(const fm::Value& song, const fm::Value& track);

}  // namespace fn::tidy
