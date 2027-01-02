// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: makers whose licence lets their plug-ins run on one computer at a time (docs/native-ui/helper.md). With a
// helper computer, all of such a maker's plug-ins run there, or all of them here.
#pragma once
#include <cctype>
#include <set>
#include <string>
#include <vector>

#include "plugins/plugins.h"

namespace fn::rest {

// the maker's name in small letters if its plug-ins must stay together, else "". Native Instruments: two or three computers,
// "not allowed to use your installations simultaneously" (their support page, 2027-01-02)
inline std::string oneAtATime(const std::string& vendor) {
  std::string v;
  for (const char c : vendor) v += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return v.find("native instruments") != std::string::npos ? "native instruments" : "";
}
inline std::string makerOf(const std::string& file, const std::vector<plug::Found>& list) {  // file: "path|uid"
  for (const plug::Found& f : list)
    if (f.path + "|" + f.uid == file) return oneAtATime(f.vendor);
  return {};
}
// what runs on the helper: the chosen files, and with one of such a maker all of that maker's, also ones installed later.
// held: makers kept here for now, because one of theirs could not run there
inline std::vector<std::string> onHelper(const std::vector<std::string>& chosen, const std::set<std::string>& held,
                                         const std::vector<plug::Found>& list) {
  std::set<std::string> out, makers;
  for (const std::string& file : chosen) {
    const std::string m = makerOf(file, list);
    if (held.count(m)) continue;
    out.insert(file);
    if (!m.empty()) makers.insert(m);
  }
  for (const plug::Found& f : list)
    if (makers.count(oneAtATime(f.vendor))) out.insert(f.path + "|" + f.uid);
  return {out.begin(), out.end()};
}
// the choice of one plug-in changed: Here takes all of its maker's with it
inline std::vector<std::string> choose(const std::vector<std::string>& chosen, const std::string& file, bool helper,
                                       const std::vector<plug::Found>& list) {
  const std::string maker = makerOf(file, list);
  std::vector<std::string> out;
  for (const std::string& x : chosen)
    if (x != file && (helper || maker.empty() || makerOf(x, list) != maker)) out.push_back(x);
  if (helper) out.push_back(file);
  return out;
}

}  // namespace fn::rest
