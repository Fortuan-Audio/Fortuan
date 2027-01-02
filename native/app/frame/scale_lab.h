// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Scaling Lab (Ilja, 29 and 30 Dec 2026): a ruler that has to match a real one, the interface size in steps
// of whole pixels, and picks of how sharp things are drawn, made on the real screen. A pick counts for the whole app at once.
// The questions end; the next ones follow from the picks. It opens from Settings > Developer only (Ilja, 30 Dec 2026).
#pragma once
#include <string>
#include <vector>

namespace fn {
class Host;
namespace ui { class Window; class View; }
}
namespace fn::frame {
class AppFrame;
class Prefs;

struct ScaleVotes { std::string best, last; int votes = 0; };  // best = the last real pick, last = the last answer ("" = not sure)
ScaleVotes scaleVotes(const Prefs& p, const std::string& question);  // "IC", "IW", "LN", "WV", "DH", "MX", "GV" and follow-ups
void scaleVote(Prefs& p, const std::string& question, const std::string& code, double size);  // code "" = not sure
void applyScalePicks(const Prefs& p);  // what was picked, in use
int scaleOpen(const Prefs& p);  // questions the Scaling Lab still asks
void openScaleLab(AppFrame& f, Host& host, ui::Window& w);
void addScaleLab(AppFrame& f, Host& host, ui::Window& w);
}  // namespace fn::frame
