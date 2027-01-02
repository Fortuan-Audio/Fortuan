// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 14): notifications. One gate in front of Window::notify (the page's NTQ rules, Ilja 15 Dec:
// "too many notifications"): errors and results show; tips show once; quiet ones go only to the bell list. A list of the
// last 100 notices (the bell). A screen reader says every shown one (core/ui/reader.h).
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "core/ui/widgets.h"
#include "frame/store.h"

namespace fn::frame {

class Notices {
 public:
  enum Mode { Auto, Loud, Quiet, Once };
  struct Entry { std::string text; int kind; bool shown; double time; std::function<void()> go = {}; };
  Notices(ui::Window& w, Prefs& p) : fWin(w), fPrefs(p) {}
  // true = a card was shown
  bool post(const std::string& text, int kind = 0, Mode m = Auto);
  // no card: a line under the bell that opens something when pressed. The same text again takes the older one's place
  void offer(const std::string& text, std::function<void()> go);
  const std::vector<Entry>& history() const { return fHist; }
  int unread() const { return fUnread; }
  void clear() { fHist.clear(); fUnread = 0; }
  void heard(const std::string& text, int kind);  // a card was shown: a warning or an error joins the list
  bool urgent() const { return fUrgent; }         // one that must not be missed came, and the list was not opened since
  ui::View* openList(SkPoint at = {0, 0});  // 0, 0 = under its button; the bell: every notice, newest first, filter by kind

 private:
  ui::Window& fWin;
  Prefs& fPrefs;
  std::vector<Entry> fHist;
  std::vector<std::string> fSeen;
  int fUnread = 0;
  bool fUrgent = false;
};

}  // namespace fn::frame
