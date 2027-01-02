// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the folder through which a Lab (Settings > Developer) stays in step with the same Lab on the web.
// <settings>/labs/<id>/ : site/ the page as it is on the web, in.json everything saved there, out/ what was picked here and
// is not there yet, one file each. Fortuan only adds files to out/; the helper page Fortuan Link takes them to the web,
// writes in.json anew and then deletes them, so a pick is never only in flight.
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace fn::labs {

class LabFolder {
 public:
  LabFolder(const std::string& settingsDir, const std::string& id);
  bool ready() const;                       // the page is here
  std::string file(const std::string& path) const;  // a file of the page; "" = not one of its files
  std::string in() const;                   // in.json, "" = nothing yet
  std::vector<std::string> out() const;     // what waits, oldest first
  bool put(const std::string& text);        // one more pick
  bool changed();                           // since the last call
  double linkAge() const;                   // seconds since Fortuan Link was last at work, -1 = never
  static std::string mime(const std::string& path);
  static std::function<void(const std::string&)> onPut;  // told of every pick put (rest/pick_send.h)

 private:
  std::string fDir, fStamp;
  int fCount = 0;
};

}  // namespace fn::labs
