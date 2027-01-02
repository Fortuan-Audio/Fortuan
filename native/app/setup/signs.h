// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the small signs of the app, on a page of the setup (Ilja, 2 Jan 2027: "This corner means you can
// right-click the button. It should be clear for the user", "you should be able to actually right-click the illustrations").
// Each row is one sign on a real control of the app, so what one tries here is what it does everywhere: the corner mark
// opens a real menu, the arrow a real list, the dial turns, the hint line reads what is under the pointer. A row one has
// tried gets a tick; nothing has to be tried. docs/native-ui/setup.md, "Small signs".
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "core/ui/widgets.h"

namespace fn::setup {

class Signs : public ui::View {
 public:
  explicit Signs(ui::Window& w);
  ~Signs() override;

  enum Sign { Corner, Arrow, Turn, Hint, kTried };  // the ones with something to try
  bool tried(Sign s) const { return fTried[s]; }
  int triedCount() const { int n = 0; for (bool t : fTried) n += t; return n; }
  ui::Button* corner() const { return fCorner; }
  ui::Button* arrow() const { return fArrow; }
  ui::Dial* dial() const { return fDial; }
  const std::string& hint() const { return fHint; }         // what the small hint line shows now
  std::vector<ui::MenuItem> cornerMenu();                   // what a right-click on the corner button opens
  std::vector<ui::MenuItem> arrowList();                    // what a click on the arrow button opens
  static int rows();                                        // how many signs the page shows
  std::string describe() const override { return "Small signs"; }

 private:
  void done(Sign s);
  ui::Window& fWin;
  std::function<void(const std::string&, uint32_t)> fWas;  // the window's own hint line: it still gets every hint
  bool fTried[kTried] = {};
  bool fExample = false, fOther = true;
  std::string fGrid = "1/16", fHint;
  ui::Button* fCorner = nullptr;
  ui::Button* fArrow = nullptr;
  ui::Dial* fDial = nullptr;
  ui::View* fLine = nullptr;
  std::vector<ui::View*> fRows;
};

}  // namespace fn::setup
