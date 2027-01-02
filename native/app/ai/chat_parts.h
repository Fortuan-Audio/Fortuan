// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (Ilja, 2 Jan 2027): three parts of the assistant's window from the December design. A row on top with the
// song, a tab for every track you selected (press = select it in the song, × closes) and what the last mix check named; a
// drawer that fills with matches while you type; and the cards under an answer (ai/cards.h).
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/ui/widgets.h"

namespace fn::ai {

struct AiServices;
struct Card;

// ---- the row on top
class ContextRow : public ui::View {
 public:
  ContextRow(AiServices& ai, std::function<void(const std::string&)> send, std::function<void(const std::string&)> mention);
  void follow();  // after the selection or the song changed, and after an answer
  void covers(std::vector<SkRRect>& out) const override;
  std::string describe() const override { return "song and track tabs"; }

 private:
  void build();
  std::string key() const;  // what the row shows: it is built again only when this changes
  int shown() const;
  std::string shownId() const;
  void songMenu(ui::View* at);
  AiServices& fAi;
  std::function<void(const std::string&)> fSend, fMention;
  std::string fKey, fLast;  // fLast: the selection as last seen, so a closed tab stays closed
};

// ---- the drawer
struct Pick {
  std::string text;    // the sentence, or a track's name
  std::string group;   // "Mix", "Track"
  bool insert = false; // a name: it goes into the field where "@" was typed, nothing is sent
};
// what fits what is typed, best first, at most `max`. "@ba" = tracks by name; words = commands and what can be done with a track
std::vector<Pick> picksFor(AiServices& ai, const std::string& typed, size_t max = 6);

// the field: while the drawer is open the arrows, Tab, Enter and Escape belong to it
class AskField : public ui::TextField {
 public:
  using ui::TextField::TextField;
  std::function<bool(const KeyEvent&)> first;
  bool key(const KeyEvent& e) override { return (first && first(e)) || ui::TextField::key(e); }
};

class Drawer : public ui::View {
 public:
  explicit Drawer(std::function<void(const Pick&, bool fill)> take);
  void set(std::vector<Pick> picks);
  void close() { set({}); }
  bool open() const { return !fPicks.empty(); }
  bool key(const KeyEvent& e) override;  // true = it was the drawer's key
  void paint(SkCanvas* c, const ui::Ctx& x) override;
  void covers(std::vector<SkRRect>& out) const override;
  std::string describe() const override { return "matches while typing"; }

 private:
  void show();
  std::function<void(const Pick&, bool)> fTake;
  std::vector<Pick> fPicks;
  int fAt = -1;  // the highlighted one; -1 = Enter sends what is typed
};

// ---- the card under an answer. `redraw`: something in it changed the song
std::unique_ptr<ui::View> makeCard(AiServices& ai, const std::shared_ptr<Card>& card, std::function<void(const std::string&)> send);
// the sentences offered after an answer that changed the song ("Next")
std::vector<std::string> nextAfter(const Card& card);

}  // namespace fn::ai
