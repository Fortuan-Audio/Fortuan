// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Picks (Settings > Developer). Every pick that waits, on one page: how many are left, what is new and what
// is done. A row opens the Lab it belongs to; the picks themselves stay where that Lab keeps them.
#pragma once
#include <string>
#include <vector>

namespace fn {
class AppCore;
}

namespace fn::rest {

struct Reg;
void installPicks(AppCore& app, Reg& C);
void openPicks(AppCore& app);

struct PickRow {
  std::string id, group, name, words;  // words: how much is left, as shown
  int left = -1;                       // -1 = a Lab that never ends
  bool fresh = false;                  // something here was not seen on this page yet
};
std::vector<PickRow> pickRows(AppCore& app);
}  // namespace fn::rest
