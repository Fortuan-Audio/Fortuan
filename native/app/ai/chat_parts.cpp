// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "ai/chat_parts.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "ai/ai.h"
#include "ai/studio.h"
#include "core/safe_text.h"
#include "core/ui/label_text.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkRRect.h"
#include "song/song.h"
#include "yoga/Yoga.h"

namespace fn::ai {

using ui::Button;
using ui::Label;
using ui::View;

namespace {

// colour: the assistant is the same dark panel in every theme
constexpr SkColor kInk = 0xffe8eaf0, kSoft = 0xff9aa0b0, kGround = 0xff1c1f28, kRaised = 0xff262a36, kMark = 0xff8fb8ff, kWarn = 0xfff2b35a;  // colour: the same dark panel

Label* word(View* to, const std::string& text, SkColor col, int size = 1, int weight = 400) {
  auto* l = to->add<Label>(text, size, Label::Custom, weight);
  l->colorFn = [col](const ui::Theme&) { return col; };
  return l;
}
void block(SkCanvas* c, const SkRect& r, SkColor fill, float rad) {
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(fill);
  c->drawRRect(SkRRect::MakeRectXY(r, rad, rad), p);
}
// what stands behind the chat hides only behind the part itself
void coversItself(const View* v, std::vector<SkRRect>& out) {
  const float q = ui::cardCorner(8) * v->winScale();
  out.push_back(SkRRect::MakeRectXY(v->winRect(), q, q));
}

// a track's colour, a small square
class Square : public View {
 public:
  explicit Square(SkColor col) : fCol(col) { width(7).height(7); }
  void paint(SkCanvas* c, const ui::Ctx&) override { block(c, bounds(), fCol, 2); }
  bool hitSelf(SkPoint) const override { return false; }

 private:
  SkColor fCol;
};

// a small pressable card: the song, the loop, a track
class Chip : public View {
 public:
  Chip(std::string name, std::function<void()> press) : fName(std::move(name)), fPress(std::move(press)) {
    row().alignItems(1).gap(5).padding(4, 8);
    if (fPress) cursor = fn::Cursor::Point;
  }
  bool current = false;
  void paint(SkCanvas* c, const ui::Ctx&) override {
    block(c, bounds(), current ? kRaised : kGround, ui::ctlCorner(5));
    if (current) block(c, SkRect::MakeXYWH(bounds().left() + 8, bounds().bottom() - 2, bounds().width() - 16, 2), kMark, 1);
    else if (hovered()) block(c, bounds(), SkColorSetARGB(16, 255, 255, 255), ui::ctlCorner(5));  // colour: the same dark panel
  }
  bool canFocus() const override { return (bool)fPress; }
  bool key(const KeyEvent& e) override {
    if (!fPress || (e.key != fn::Key::Enter && e.key != fn::Key::Space)) return false;
    run();
    return true;
  }
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (!fPress || e.button != 0) return false;
    if (e.kind == PointerEvent::Down) return true;
    if (e.kind != PointerEvent::Up) return false;
    run();
    return true;
  }
  std::string describe() const override { return fName; }
  void speak(ui::Spoken& s) const override { s.role = ui::Role::Button; s.chosen = current; }

 private:
  void run() { const auto f = fPress; f(); }  // a press may build the row again
  std::string fName;
  std::function<void()> fPress;
};

class Cross : public View {
 public:
  Cross(std::string name, std::function<void()> press) : fName(std::move(name)), fPress(std::move(press)) { width(11).height(11); cursor = fn::Cursor::Point; tip = "Close this tab"; }
  void paint(SkCanvas* c, const ui::Ctx&) override {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(hovered() ? kInk : kSoft);
    p.setStrokeWidth(1.2f);
    const SkRect r = bounds().makeInset(2.5f, 2.5f);
    c->drawLine(r.left(), r.top(), r.right(), r.bottom(), p);
    c->drawLine(r.right(), r.top(), r.left(), r.bottom(), p);
  }
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (e.button != 0) return false;
    if (e.kind == PointerEvent::Down) return true;
    if (e.kind != PointerEvent::Up) return false;
    const auto f = fPress;
    f();
    return true;
  }
  std::string describe() const override { return "close tab " + fName; }

 private:
  std::string fName;
  std::function<void()> fPress;
};

const std::string kMaster = "__master";

const Card* lastMix(AiServices& ai) {
  const auto& m = ai.assistant.messages();
  for (size_t i = m.size(); i-- > 0;) if (m[i].card && m[i].card->kind == Card::Mix) return m[i].card.get();
  return nullptr;
}
std::string bars(double a, double b) {
  const int from = (int)std::floor(a / 4) + 1, to = std::max(from, (int)std::ceil(b / 4 - 1e-6));
  return from == to ? "Bar " + std::to_string(from) : "Bars " + std::to_string(from) + "-" + std::to_string(to);
}
std::string f1(double v) { char b[32]; std::snprintf(b, sizeof b, "%.1f", v); return b; }

std::string lowered(std::string s) {
  for (auto& ch : s) ch = (char)std::tolower((unsigned char)ch);
  return s;
}
std::vector<std::string> wordsOf(const std::string& s) {
  std::string clean;
  for (const char ch : lowered(s)) clean += std::isalnum((unsigned char)ch) || (unsigned char)ch >= 128 ? ch : ' ';
  std::istringstream in(clean);
  std::vector<std::string> out;
  for (std::string w; in >> w;) out.push_back(w);
  return out;
}
// every typed word starts a word of the sentence
bool fits(const std::vector<std::string>& typed, const std::string& sentence) {
  const auto have = wordsOf(sentence);
  for (auto& w : typed)
    if (std::none_of(have.begin(), have.end(), [&](const std::string& h) { return h.rfind(w, 0) == 0; })) return false;
  return !typed.empty();
}

class PickRow : public View {
 public:
  PickRow(const Pick& p, bool lit, std::function<void()> press) : fText(p.text), fLit(lit), fPress(std::move(press)) {
    row().alignItems(1).gap(8).padding(5, 8);
    cursor = fn::Cursor::Point;
    word(this, p.text, kInk, 2)->typed(p.insert).oneLine().shrink(1);
    add<View>()->grow();
    word(this, p.group, kSoft);
  }
  void paint(SkCanvas* c, const ui::Ctx&) override {
    if (fLit || hovered()) block(c, bounds(), kRaised, ui::ctlCorner(5));
  }
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (e.button != 0) return false;
    if (e.kind == PointerEvent::Down) return true;
    if (e.kind != PointerEvent::Up) return false;
    const auto f = fPress;
    f();
    return true;
  }
  std::string describe() const override { return "match " + fText; }

 private:
  std::string fText;
  bool fLit;
  std::function<void()> fPress;
};

}  // namespace

// ======================================================================= the drawer

std::vector<Pick> picksFor(AiServices& ai, const std::string& typed, size_t max) {
  std::vector<Pick> out;
  const song::Song* s = ai.studio->song();
  auto add = [&](const std::string& text, const std::string& group, bool insert = false) {
    if (out.size() >= max) return;
    for (auto& p : out) if (lowered(p.text) == lowered(text)) return;
    out.push_back({text, group, insert});
  };
  if (const size_t at = typed.rfind('@'); at != std::string::npos) {
    const std::string frag = lowered(typed.substr(at + 1));
    if (s)
      for (auto& t : s->tracks) if (lowered(t.name).find(frag) != std::string::npos) add(t.name, "Track", true);
    return out;
  }
  const auto words = wordsOf(typed);
  size_t letters = 0;
  for (auto& w : words) letters += w.size();
  if (letters < 2) return out;
  // what can be done with a track that is named (each answered without an AI)
  if (s)
    for (auto& t : s->tracks) {
      const std::string n = lowered(t.name);
      if (n.size() < 2) continue;
      for (const std::string& line : {"What does the " + t.name + " sound like?", "Widen " + t.name, "Make " + t.name + " mono"})
        if (fits(words, line) && std::any_of(words.begin(), words.end(), [&](const std::string& w) { return w.size() > 1 && n.find(w) != std::string::npos; }))
          add(line, "Track");
    }
  for (int first = 1; first >= 0; --first)  // sentences that begin as typed come before those that only contain it
    for (auto& sk : ai.skills.list()) {
      auto take = [&](const std::string& line, const std::string& group) {
        if (fits(words, line) && (lowered(line).rfind(words[0], 0) == 0) == (first == 1) && lowered(line) != lowered(typed)) add(line, group);
      };
      for (auto& m : sk.menu) take(m.phrase, m.tab);
      for (auto& c : sk.chips) take(c, "Ask");
    }
  return out;
}

Drawer::Drawer(std::function<void(const Pick&, bool)> take) : fTake(std::move(take)) {
  padding(4).gap(1);
  setHidden(true);
}
void Drawer::set(std::vector<Pick> picks) {
  const bool had = !fPicks.empty();
  fPicks = std::move(picks);
  fAt = -1;
  if (!had && fPicks.empty()) return;
  show();
}
void Drawer::show() {
  clearChildren();
  for (size_t i = 0; i < fPicks.size(); ++i) {
    const Pick p = fPicks[i];
    add<PickRow>(p, (int)i == fAt, [this, p] { fTake(p, false); });
  }
  if (!fPicks.empty()) word(this, "Up, Down choose. Enter sends. Tab fills in. Esc closes.", kSoft)->margin(4);
  setHidden(fPicks.empty());
  relayout();
}
bool Drawer::key(const KeyEvent& e) {
  if (!open() || !e.down) return false;
  const int n = (int)fPicks.size();
  if (e.key == fn::Key::Down || e.key == fn::Key::Up) {
    fAt = e.key == fn::Key::Down ? (fAt + 1) % n : (fAt <= 0 ? n - 1 : fAt - 1);
    show();
    return true;
  }
  if (e.key == fn::Key::Tab) { const Pick p = fPicks[(size_t)std::max(0, fAt)]; fTake(p, true); return true; }
  if (e.key == fn::Key::Enter && fAt >= 0) { const Pick p = fPicks[(size_t)fAt]; fTake(p, false); return true; }
  if (e.key == fn::Key::Escape) { close(); return true; }
  return false;
}
void Drawer::paint(SkCanvas* c, const ui::Ctx&) {
  block(c, bounds(), 0xff14161d, ui::cardCorner(8));  // colour: the same dark panel
  SkPaint p;
  p.setAntiAlias(true);
  p.setStyle(SkPaint::kStroke_Style);
  p.setColor(SkColorSetARGB(40, 255, 255, 255));  // colour: the same dark panel
  c->drawRRect(SkRRect::MakeRectXY(bounds().makeInset(.5f, .5f), ui::cardCorner(8), ui::cardCorner(8)), p);
}
void Drawer::covers(std::vector<SkRRect>& out) const {
  if (open()) coversItself(this, out);
}

// ======================================================================= the row on top

ContextRow::ContextRow(AiServices& ai, std::function<void(const std::string&)> send, std::function<void(const std::string&)> mention)
    : fAi(ai), fSend(std::move(send)), fMention(std::move(mention)) {
  row().wrap().gap(4);
}

void ContextRow::covers(std::vector<SkRRect>& out) const {
  for (auto& k : children()) coversItself(k.get(), out);
}

int ContextRow::shown() const { return fAi.studio->song() && fAi.bridge.shownTrack ? fAi.bridge.shownTrack() : -1; }
std::string ContextRow::shownId() const {
  const song::Song* s = fAi.studio->song();
  const int t = shown();
  if (!s || t < 0) return "";
  return t >= (int)s->tracks.size() ? kMaster : s->tracks[(size_t)t].id;
}

std::string ContextRow::key() const {
  const song::Song* s = fAi.studio->song();
  if (!s) return "-";
  std::ostringstream k;
  k << shownId() << '|' << s->bpm << '|' << s->loopOn << '|' << s->loopA << '|' << s->loopB << '|' << (const void*)lastMix(fAi);
  for (auto& id : fAi.tabs) k << '|' << id;
  for (auto& t : s->tracks) k << '|' << t.id << t.name << t.color;
  return k.str();
}

void ContextRow::follow() {
  // a newly selected track opens its tab
  if (const std::string now = shownId(); now != fLast) {
    fLast = now;
    auto& tabs = fAi.tabs;
    if (!now.empty() && std::find(tabs.begin(), tabs.end(), now) == tabs.end()) {
      tabs.push_back(now);
      if (tabs.size() > 6) tabs.erase(tabs.begin());
    }
  }
  if (const std::string k = key(); k != fKey) {
    fKey = k;
    build();
    relayout();
  }
}

void ContextRow::songMenu(View* at) {
  const song::Song* s = fAi.studio->song();
  if (!s || !window()) return;
  std::vector<ui::MenuItem> items;
  auto fact = [&](const std::string& t) {
    ui::MenuItem it{t, {}};
    it.disabled = true;
    items.push_back(it);
  };
  fact(std::to_string((int)s->tracks.size()) + " tracks, " + std::to_string((int)std::ceil(s->endBeat / 4 - 1e-6)) + " bars");
  fact(s->loopOn ? "Loop: " + bars(s->loopA, s->loopB) : "Loop off");
  if (const Card* m = lastMix(fAi); m && !m->rows.empty()) fact("Last mix check: " + f1(m->rows.back().lufs) + " LUFS, peak " + f1(m->rows.back().peak) + " dB");
  items.push_back({"-", {}});
  items.push_back({"Check My Mix", [send = fSend] { send("Check my mix"); }});
  ui::openMenu(*window(), items, {at->winRect().left(), at->winRect().bottom()});
}

void ContextRow::build() {
  clearChildren();
  const song::Song* s = fAi.studio->song();
  if (!s) return;
  const Card* mix = lastMix(fAi);
  {
    const std::string bpm = std::to_string((int)std::lround(s->bpm)) + " BPM";
    std::shared_ptr<Chip*> me = std::make_shared<Chip*>(nullptr);
    *me = add<Chip>("Song " + bpm, [this, me] { songMenu(*me); });
    word(*me, "Song", kInk, 1, 600);
    word(*me, bpm, kSoft);
    (*me)->tip = "Facts about this song";
  }
  auto named = [&](const std::string& id, std::string& name, SkColor& col) {
    if (id == kMaster) { name = "Master"; col = 0xffc8ccd8; return (int)s->tracks.size(); }  // colour: the same dark panel
    for (size_t i = 0; i < s->tracks.size(); ++i)
      if (s->tracks[i].id == id) { name = s->tracks[i].name; col = s->tracks[i].color; return (int)i; }
    return -1;
  };
  auto flagged = [&](const std::string& id) {
    if (mix)
      for (auto& r : mix->rows) if (r.id == id) return r.flagged;
    return false;
  };
  auto& tabs = fAi.tabs;
  tabs.erase(std::remove_if(tabs.begin(), tabs.end(), [&](const std::string& id) { std::string n; SkColor c; return named(id, n, c) < 0; }), tabs.end());
  const std::string now = shownId();
  for (const std::string& id : tabs) {
    std::string name;
    SkColor col = 0;
    const int at = named(id, name, col);
    auto* c = add<Chip>("tab " + name, [this, at] { if (fAi.bridge.showTrack) fAi.bridge.showTrack(at); });
    c->current = id == now;
    c->add<Square>(col);
    word(c, utf8::cut(name, 14), id == now ? kInk : kSoft)->typed();
    if (flagged(id)) c->tip = "Mix check named this track";
    if (flagged(id)) word(c, "mix", kWarn);
    c->add<Cross>(name, [this, id] {
      fAi.tabs.erase(std::remove(fAi.tabs.begin(), fAi.tabs.end(), id), fAi.tabs.end());
      follow();
    });
  }
  if (s->loopOn && s->loopB > s->loopA) {
    const std::string where = bars(s->loopA, s->loopB);
    auto* c = add<Chip>(where, [send = fMention, where] { send(where); });
    word(c, where, kSoft);
    c->tip = "Loop. Press to put these bars into your question";
  }
  int more = 0;
  if (mix)
    for (auto& r : mix->rows) {
      if (!r.flagged || std::find(tabs.begin(), tabs.end(), r.id) != tabs.end() || more >= 3) continue;
      std::string name;
      SkColor col = 0;
      const int at = named(r.id, name, col);
      if (at < 0) continue;
      ++more;
      auto* c = add<Chip>(name + " mix", [this, at] { if (fAi.bridge.showTrack) fAi.bridge.showTrack(at); });
      c->add<Square>(col);
      word(c, utf8::cut(name, 14), kSoft)->typed();
      word(c, "mix", kWarn);
      c->tip = "Mix check named this track. Press to select it";
    }
}


// ======================================================================= the cards

namespace {

class CardBox : public View {
 public:
  explicit CardBox(std::string name) : fName(std::move(name)) { padding(8, 10).gap(4); }
  void paint(SkCanvas* c, const ui::Ctx&) override {
    block(c, bounds(), kGround, ui::cardCorner(8));
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setColor(SkColorSetARGB(30, 255, 255, 255));  // colour: the same dark panel
    c->drawRRect(SkRRect::MakeRectXY(bounds().makeInset(.5f, .5f), ui::cardCorner(8), ui::cardCorner(8)), p);
  }
  void covers(std::vector<SkRRect>& out) const override { coversItself(this, out); }
  std::string describe() const override { return fName; }

 private:
  std::string fName;
};

View* line(View* to) {
  View* r = to->add<View>();
  r->row().alignItems(1).gap(8);
  return r;
}

void mixBody(CardBox* card, const Card& c, const std::function<void(const std::string&)>& send) {
  View* head = line(card);
  word(head, "Mix check", kInk, 2, 600);
  head->add<View>()->grow();
  word(head, c.heard, kSoft);
  auto cells = [&](const std::string& name, const std::string& a, const std::string& b, const std::string& d, SkColor col, bool typed) {
    View* r = line(card);
    auto* n = word(r, utf8::cut(name, 22), col);
    n->typed(typed).oneLine().grow().shrink(1);
    for (const std::string* v : {&a, &b, &d}) {
      View* cell = r->add<View>();
      cell->width(48).row();
      cell->add<View>()->grow();
      word(cell, *v, col)->mono();
    }
  };
  cells("Track", "Peak", "LUFS", "Crest", kSoft, false);
  const size_t n = c.rows.size();
  for (size_t i = 0; i < n; ++i) {
    const Card::Row& r = c.rows[i];
    if (n > 13 && i + 1 < n && !r.flagged) continue;  // a long song: the named tracks and the mix
    cells(r.name, f1(r.peak), f1(r.lufs), f1(r.crest), r.flagged ? kWarn : kInk, i + 1 < n);
  }
  for (size_t i = 0; i < c.found.size(); ++i) {
    View* r = card->add<View>();
    r->row().gap(6);
    word(r, std::to_string(i + 1), c.found[i].level == 0 ? kWarn : kMark, 1, 700)->width(12);
    word(r, c.found[i].text, kInk)->shrink(1);
  }
  if (c.found.empty()) word(card, "Nothing to fix.", kSoft);
  if (!c.fixes.empty()) {
    View* r = card->add<View>();
    r->row().wrap().gap(4);
    for (auto& f : c.fixes) r->add<Button>(f, [send, f] { send(f); })->tip = "One Undo step";
  }
}

void appliedBody(AiServices& ai, CardBox* box, const std::shared_ptr<Card>& c) {
  View* head = line(box);
  word(head, c->was ? "Hearing before" : "Applied", c->was ? kWarn : kInk, 2, 600);
  head->add<View>()->grow();
  word(head, std::to_string((int)c->changes.size()) + (c->changes.size() == 1 ? " change" : " changes"), kSoft);
  const auto now = c->was || std::fabs(c->amount - 1) > 1e-9 ? songChanges(c->before, c->shown, nullptr) : c->changes;
  std::string where;
  size_t n = 0;
  for (const Change& x : now) {
    if (++n > 9) { word(box, "and " + std::to_string(now.size() - 9) + " more", kSoft); break; }
    View* r = line(box);
    word(r, x.where == where ? std::string() : utf8::cut(x.where, 14), kSoft)->typed().width(86);
    where = x.where;
    word(r, x.what, kInk)->shrink(1);
  }
  const bool can = ai.assistant.canRevise(*c);
  if (!can) return;
  View* r = line(box);
  AiServices* A = &ai;
  // `amount` of what was applied, or the song from before, as part of the answer's own undo step
  // on the next frame: the chat is built again, and the control that asked is part of it
  auto put = [A, c](double amount, bool before) {
    A->jobs.post([A, c, amount, before] { A->assistant.revise(*c, [A, c, amount, before] {
      song::Song* s = A->studio->song();
      if (!s) return;
      const fm::Value want = before ? c->before : songAtAmount(c->before, c->after, amount);
      c->amount = amount;
      c->was = before;
      const fm::Value live = s->store().root();
      A->studio->commit(mergeChange(c->shown, want, live), before ? "Compare" : "Amount");
      c->shown = want;
    }); });
    A->kick();
  };
  if (c->adjustable) {
    auto* sl = r->add<ui::Slider>(200.f);
    sl->setLook(ui::Slider::Named, "Amount");
    sl->grow().shrink(1);
    sl->onRelease = true;
    sl->stops = {1 / 1.5f};
    sl->defaultValue = 1 / 1.5f;
    sl->format = [](float v) { return std::to_string((int)std::lround(v * 150)) + " %"; };
    sl->setValue((float)(c->amount / 1.5));
    sl->onChange = [put](float v) { put(std::fabs(v * 150 - 100) < 2 ? 1.0 : std::round(v * 150) / 100.0, false); };
    sl->tip = "How much of this change is in the song, 0 to 150 %";
  } else r->add<View>()->grow();
  auto* ab = r->add<Button>("A/B", [put, c] { put(c->amount, !c->was); });
  ab->setOn(c->was);
  ab->tip = "Hear song before this answer, press again to go back";
}

}  // namespace

std::unique_ptr<View> makeCard(AiServices& ai, const std::shared_ptr<Card>& c, std::function<void(const std::string&)> send) {
  auto box = std::make_unique<CardBox>(c->kind == Card::Mix ? "mix check card" : "applied card");
  if (c->kind == Card::Mix) mixBody(box.get(), *c, send);
  else appliedBody(ai, box.get(), c);
  return box;
}

std::vector<std::string> nextAfter(const Card& c) {
  if (c.kind != Card::Applied) return {};
  bool master = false, level = false;
  for (auto& x : c.changes) {
    master = master || x.where == "Master";
    level = level || x.what.rfind("gain ", 0) == 0 || x.what.rfind("fader ", 0) == 0;
  }
  std::vector<std::string> out{"Check my mix"};
  if (level) out.push_back("Unmask with EQ");
  if (!master) out.push_back("Master it");
  return out;
}

}  // namespace fn::ai
