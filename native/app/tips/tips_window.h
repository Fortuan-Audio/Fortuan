// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Tips window (Ilja, 24 Dec 2026: "in the tutorial mode button, a tips button where we have all these
// functions with the visualizations, so you can learn in there how to use them and that they exist"). A list on the left; on the
// right the picked function on the real thing (stage.h), its keys, which light up as they are pressed, and what it does.
// Commands: help.tips. Opened from the Tutorial bar, the ? button's menu, the Help menu and the palette.
#pragma once
#include <string>

namespace fn {
class AppCore;
}
namespace fn::ui {
class View;
class Window;
}

namespace fn::tips {
class Stage;
struct Tip;
std::string displayText(const Tip& tip);
void install(AppCore& app);
ui::View* open(ui::Window& w, const std::string& id = "");  // "" = the one shown last
Stage* stageOf(ui::View* window);                          // tests
void pick(ui::View* window, const std::string& id);
}  // namespace fn::tips
