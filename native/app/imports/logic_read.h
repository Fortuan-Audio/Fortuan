// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: reads a Logic Pro project (.logicx) into the neutral project of foreign.h.
#pragma once
#include <string>

#include "imports/foreign.h"

namespace fn::imports {

bool isLogicProject(const std::string& path);  // the .logicx folder, or the ProjectData inside it
// the ProjectData a .logicx opens: the one saved last ("" = none). A folder's own time does not move when it is saved.
std::string logicData(const std::string& path);
// deep false: only what a list of its tracks needs (no notes, no sounds looked for)
bool readLogic(const std::string& path, Project& out, std::string& err, bool deep = true);

}  // namespace fn::imports
