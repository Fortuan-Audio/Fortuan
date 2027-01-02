// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the small menu under the ? button and the Tutorials window (Ilja's picks HM3, HJ1 and LS2 of 26 Dec 2026). The
// menu: a search that finds tutorials, short films and commands, then the two ways: point at things, or tutorials. The window:
// every tutorial by what it is for, and the short films (tips/) under them.
#include <algorithm>
#include "core/safe_text.h"
#include "core/ui/win_tab.h"
#include "feedback/feedback.h"
#include "include/core/SkPathBuilder.h"
#include "lessons/coming.h"
#include "lessons/habits.h"
#include "lessons/path.h"
#include "lessons/report.h"
#include "lessons/find.h"
#include "lessons/runner.h"
#include "tips/stage.h"
#include "tips/tips_window.h"
#include "yoga/Yoga.h"

namespace fn::lessons {

using namespace fn::ui;

namespace {
SkPaint fillOf(SkColor c) { SkPaint p; p.setAntiAlias(true); p.setColor(c); return p; }
SkPaint lineOf(SkColor c, float w) { SkPaint p = fillOf(c); p.setStyle(SkPaint::kStroke_Style); p.setStrokeWidth(w); return p; }

// a line that can be clicked: a name, and at its right a key, a time or what it is
class HelpLine : public View {
 public:
  enum Mark { No, Open, Done, Film };
  HelpLine(const std::string& name, const std::string& right, std::function<void()> go, Mark m = No) : fGo(std::move(go)), fMark(m) {
    row().alignItems(1).gap(10);
    height(26);
    YGNodeStyleSetPadding(node(), YGEdgeLeft, m == No ? 8 : 28);
    YGNodeStyleSetPadding(node(), YGEdgeRight, 8);
    cursor = Cursor::Point;
    fName = add<Label>(name, 2, Label::Ink);
    fName->oneLine();
    fName->grow();
    fName->shrink(1);
    if (!right.empty()) { Label* r = add<Label>(right, 1, Label::Mut); r->oneLine(); r->shrink(0); }
  }
  void pick(bool on) { if (on != fPicked) { fPicked = on; invalidate(); } }
  // a small picture of what the tutorial is about: `kind` = its goal's place in goals(), `seed` varies it (roast r2-tutorials)
  void picture(int kind, size_t seed) {
    fPic = kind;
    fSeed = seed;
    YGNodeStyleSetPadding(node(), YGEdgeLeft, 66);
    height(30);
  }
  void drawPicture(SkCanvas* c) {
    static const uint32_t hue[] = {0xff3ecf8e, 0xff4c8dff, 0xffff9a3c, 0xfff5c84c, 0xffff7ac8, 0xff4cc9f0, 0xffb583ff};  // colour: the tutorial pictures' own hues, the same in every theme
    const SkRect b = SkRect::MakeXYWH(27, bounds().height() / 2 - 9, 30, 18);
    const SkColor col = hue[fPic % 7];
    SkPaint f = fillOf(col), l = lineOf(col, 1.6f);
    f.setAntiAlias(true);
    l.setAntiAlias(true);
    c->drawRRect(SkRRect::MakeRectXY(b, 3, 3), fillOf(withAlpha(col, .16f)));
    const float x = b.left() + 3, y = b.top() + 3, w = b.width() - 6, h = b.height() - 6;
    auto at = [&](int i) { return (float)((fSeed >> (i * 3)) % 7) / 6.f; };  // 0 .. 1
    SkPathBuilder p;
    switch (fPic % 7) {
      case 0:  // Play
        p.moveTo(x + 7, y).lineTo(x + 18, y + h / 2).lineTo(x + 7, y + h).close();
        c->drawPath(p.detach(), f);
        break;
      case 1:  // notes
        for (int i = 0; i < 4; ++i) c->drawRect(SkRect::MakeXYWH(x + i * 6, y + at(i) * (h - 3), 5, 3), f);
        break;
      case 2:  // a wave
        p.moveTo(x, y + h / 2);
        for (int i = 1; i <= 8; ++i) p.lineTo(x + w * i / 8, y + h / 2 + (i % 2 ? -1 : 1) * (h / 2) * (0.35f + 0.65f * at(i % 4)) * (i < 8));
        c->drawPath(p.detach(), l);
        break;
      case 3:  // clips on tracks
        for (int i = 0; i < 3; ++i) c->drawRect(SkRect::MakeXYWH(x + at(i) * 9, y + i * 4.5f, 9 + at(i + 1) * 6, 3), f);
        break;
      case 4:  // a drawn line that moves
        p.moveTo(x, y + h).lineTo(x + w * .35f, y + h - h * at(1)).lineTo(x + w * .65f, y + h * at(2)).lineTo(x + w, y);
        c->drawPath(p.detach(), l);
        break;
      case 5:  // faders
        for (int i = 0; i < 4; ++i) {
          const float fx = x + 3 + i * 6;
          c->drawRect(SkRect::MakeXYWH(fx, y, 1, h), f);
          c->drawRect(SkRect::MakeXYWH(fx - 2, y + at(i) * (h - 3), 5, 3), f);
        }
        break;
      default:  // film
        c->drawRect(SkRect::MakeXYWH(x, y + 2, w, h - 4), l);
        for (int i = 0; i < 5; ++i) { c->drawRect(SkRect::MakeXYWH(x + 1 + i * 5, y - 1, 3, 2), f); c->drawRect(SkRect::MakeXYWH(x + 1 + i * 5, y + h - 1, 3, 2), f); }
    }
  }
  void go() { if (fGo) fGo(); }
  void paint(SkCanvas* c, const Ctx& x) override {
    if (hovered() || fPicked) c->drawRRect(SkRRect::MakeRectXY(bounds(), ctlCorner(5), ctlCorner(5)), fillOf(withAlpha(x.th.ink, fPicked ? .13f : .08f)));
    const SkRect r = SkRect::MakeXYWH(8, bounds().height() / 2 - 6, 12, 12);
    if (fPic >= 0) drawPicture(c);
    if (fMark == Open) c->drawOval(r.makeInset(.5f, .5f), lineOf(x.th.mut, 1));
    if (fMark == Done) {
      c->drawOval(r, fillOf(x.th.ok));
      SkPathBuilder b;
      b.moveTo(r.left() + 3.2f, r.top() + 6.3f).lineTo(r.left() + 5.3f, r.top() + 8.3f).lineTo(r.left() + 8.9f, r.top() + 4);
      c->drawPath(b.detach(), lineOf(inkOn(x.th.ok), 1.5f));
    }
    if (fMark == Film) {
      SkPathBuilder b;
      b.moveTo(r.left() + 3, r.top() + 1.5f).lineTo(r.left() + 10.5f, r.centerY()).lineTo(r.left() + 3, r.bottom() - 1.5f).close();
      c->drawPath(b.detach(), fillOf(x.th.mut));
    }
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down) return e.button == 0;
    if (e.kind == PointerEvent::Up) { if (bounds().contains(p.x(), p.y())) go(); return true; }
    return false;
  }
  std::string describe() const override { return fName->text(); }

 private:
  std::function<void()> fGo;
  Mark fMark;
  Label* fName;
  bool fPicked = false;
  int fPic = -1;
  size_t fSeed = 0;
};

// one of the two ways: a small picture, its name and a line under it
class Door : public View {
 public:
  Door(bool point, std::function<void()> go) : fPoint(point), fGo(std::move(go)) {
    width(140).padding(9).gap(3);
    YGNodeStyleSetPadding(node(), YGEdgeTop, 76);
    cursor = Cursor::Point;
    add<Label>(point ? "Point at things" : "Tutorials", 2, Label::Ink, 600);
    add<Label>(point ? "Move over anything and read what it does." : "Step by step in your song, and short films.", 1, Label::Mut)->lines(2);
  }
  bool canFocus() const override { return true; }
  bool enterPresses() const override { return true; }
  bool key(const KeyEvent& e) override { if (e.key != Key::Enter) return false; fGo(); return true; }
  void paint(SkCanvas* c, const Ctx& x) override {
    const Theme& t = x.th;
    const float r = ctlCorner(8);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), r, r), fillOf(withAlpha(t.ink, hovered() ? .1f : .05f)));
    c->drawRRect(SkRRect::MakeRectXY(bounds().makeInset(.5f, .5f), r, r), lineOf(hovered() || focused() ? t.accent : withAlpha(t.ink, .12f), 1));
    c->save();
    const SkRect s = SkRect::MakeXYWH(9, 9, bounds().width() - 18, 60);
    c->clipRRect(SkRRect::MakeRectXY(s, ctlCorner(5), ctlCorner(5)), true);
    c->drawRect(s, fillOf(t.bg));
    auto bar = [&](float X, float Y, float W, float H, SkColor col, float q = 2) { c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(s.left() + X, s.top() + Y, W, H), q, q), fillOf(col)); };
    const SkColor soft = withAlpha(t.ink, .16f);
    if (fPoint) {
      for (int k = 0; k < 4; ++k) bar(8 + 18.f * k, 9, 14, 10, k == 1 ? t.accent : soft);
      bar(38, 27, 72, 26, t.tip | 0xff000000, 4);
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(s.left() + 38.5f, s.top() + 27.5f, 71, 25), 4, 4), lineOf(t.tipEdge, 1));
      bar(45, 33, 30, 4, withAlpha(t.tipInk, .85f));
      bar(45, 42, 56, 3, withAlpha(t.tipInk, .4f));
      tips::drawHand(c, Cursor::Arrow, {s.left() + 34, s.top() + 15}, .85f, pixelScale());
    } else {
      for (int k = 0; k < 4; ++k) bar(7, 9 + 12.f * k, 48, 8, soft);
      const SkRect ring = SkRect::MakeXYWH(s.left() + 5, s.top() + 19, 52, 12);
      for (int k = 0; k < 3; ++k) bar(10 + 15.f * k, 22, 11, 6, withAlpha(t.ok, .9f), 1.5f);
      c->drawRRect(SkRRect::MakeRectXY(ring, 3, 3), lineOf(t.accent, 1.6f));
      bar(68, 8, 45, 44, t.flat ? t.panel : t.panel2, 4);
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(s.left() + 68.5f, s.top() + 8.5f, 44, 43), 4, 4), lineOf(t.tipEdge, 1));
      bar(74, 15, 5, 5, t.ok, 2.5f);
      bar(83, 16, 24, 3, soft);
      bar(74, 24, 5, 5, t.accent, 2.5f);
      bar(83, 25, 20, 3, withAlpha(t.ink, .6f));
      bar(85, 38, 23, 8, t.accentFill, 2);
    }
    c->restore();
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down) return e.button == 0;
    if (e.kind == PointerEvent::Up) { if (bounds().contains(p.x(), p.y())) fGo(); return true; }
    return false;
  }
  std::string describe() const override { return fPoint ? "Point at things" : "Tutorials"; }

 private:
  bool fPoint;
  std::function<void()> fGo;
};

// words already sent in this run: the same search goes to the makers once
std::set<std::string>& sentSearches() {
  static std::set<std::string> s;
  return s;
}

class HelpMenu : public Box {
 public:
  explicit HelpMenu(AppCore& a) : Box(Box::Panel2, kWindowCorner, true), app(a) {
    width(310).padding(10).gap(8);
    movable = false;
    outset = 14;
    winId = "help.menu";
    fField = add<TextField>("", "Search help", 290);
    fField->onChange = [this](const std::string& t) { find(t); };
    fHits = add<View>();
    fHits->setHidden(true);
    fAsk = add<View>();
    fAsk->gap(4);
    fAsk->setHidden(true);
    fDoors = add<View>();
    fDoors->row().gap(10);
    fDoors->add<Door>(true, [this] { run("help.tutorial"); });
    fDoors->add<Door>(false, [this] { run("help.lessons"); });
    fFoot = add<View>();
    fFoot->row().gap(4);
    for (auto& [n, id] : {std::pair{"Keys", "help.shortcuts"}, std::pair{"What is new", "help.whatsNew"}, std::pair{"Feedback", "help.feedback"}}) {
      Button* b = fFoot->add<Button>(n, [this, id = std::string(id)] { run(id); });
      b->quiet = true;
      b->menuMark = false;
    }
  }
  void open() { window()->focus(fField); }
  TextField* searchField() const { return fField; }
  std::string describe() const override { return "Help"; }
  bool key(const KeyEvent& e) override {
    const int n = (int)fLines.size();
    if (e.key == Key::Escape) { tell(); window()->closeLayer(this); return true; }
    if ((e.key == Key::Down || e.key == Key::Up) && n) { pick((fAt + (e.key == Key::Down ? 1 : n - 1)) % n); return true; }
    if (e.key == Key::Enter && n && window()->focused() == fField) { fLines[(size_t)fAt]->go(); return true; }
    return false;
  }
  void wake(double) override {  // never inside the line's own click
    if (!fThen) {  // the typing has rested: a search without a tutorial may be told
      if (auto again = std::move(fAgain)) { again(); relayout(); invalidate(); }
      fAgain = nullptr;
      if (fTellAt > 0 && window()->now() >= fTellAt - .05) tell();
      else if (fTellAt > 0) wakeAt(fTellAt);
      return;
    }
    auto then = std::move(fThen);
    window()->closeLayer(this);
    then();
  }

 private:
  void later(std::function<void()> f) { tell(); fThen = std::move(f); wakeAt(window()->now()); }
  // with "Always tell makers" on: the words of a search without a tutorial, once
  void tell() {
    fTellAt = 0;
    if (fMissed.empty() || !app.frame().prefs.flag("general.sendSearches") || !sentSearches().insert(fMissed).second || sentSearches().size() > 20) return;
    feedback::sendSearch(app, fMissed, fOther);
  }
  // under the hits, when no tutorial and no film was found: one press asks for it
  void offer(const std::string& words) {
    fAsk->clearChildren();
    fAsk->setHidden(words.empty());
    fMissed = words;
    if (words.empty()) { fTellAt = 0; return; }
    const bool always = app.frame().prefs.flag("general.sendSearches");
    View* r = fAsk->add<View>();
    r->row().gap(8).alignItems(1);
    const bool told = sentSearches().count(words) > 0;
    if (told) r->add<Label>("Makers have it. Thank you", 2, Label::Mut)->padding(5, 8);
    else if (!always) {
      r->add<Button>(fOther ? "Ask for tutorial" : "Ask for it", [this] {
        const std::string w = fMissed;
        sentSearches().insert(w);
        AppCore* a = &app;
        feedback::sendSearch(app, w, fOther, [a, w](bool ok) {
          if (!ok) sentSearches().erase(w);
          a->frame().notices.post(ok ? "Makers have it. Thank you" : "Not sent. No connection?", ok ? 1 : 2, frame::Notices::Loud);
        });
        then([this] { offer(fMissed); });
      });
      r->add<Label>("Sends only these words", 1, Label::Mut);
    }
    Button* t = fAsk->add<Button>(always ? "Always telling makers: stop" : "Always tell makers", [this, always] {
      app.frame().prefs.set("general.sendSearches", frame::Json(!always));
      then([this] { offer(fMissed); });
    });
    t->quiet = true;
    t->menuMark = false;
    if (always) { fTellAt = window()->now() + 3; wakeAt(fTellAt); }
  }
  void then(std::function<void()> again) { fAgain = std::move(again); wakeAt(window()->now()); }  // never inside a button's own click
  void run(const std::string& id) { AppCore* a = &app; later([a, id] { a->frame().cmds.run(id); }); }
  void pick(int k) { for (int i = 0; i < (int)fLines.size(); ++i) fLines[(size_t)i]->pick(i == k); fAt = k; }
  void find(const std::string& typed) {
    const Query q = readQuery(typed);
    fLines.clear();
    fHits->clearChildren();
    auto line = [&](const std::string& n, const std::string& right, std::function<void()> go) { fLines.push_back(fHits->add<HelpLine>(n, right, std::move(go))); };
    AppCore* a = &app;
    std::set<std::string> seen, films, cmds;
    int k = 0;
    auto lessonsBy = [&](bool steps, bool loose) {  // by name, or by what its steps teach
      for (const LessonDef* l : ordered()) {
        std::string in = l->title;
        if (steps) {
          in += std::string(" ") + l->goal;
          for (auto& p : l->parts) {
            in += std::string(" ") + p.title;
            for (auto& s : p.acts) in += std::string(" ") + s.title + " " + s.body;
          }
        }
        if (seen.size() < 3 && !seen.count(l->id) && matches(q, in, loose)) { seen.insert(l->id); line(l->title, "Tutorial · " + std::to_string(l->minutes) + " min", [this, id = std::string(l->id)] { run(id); }); }
      }
    };
    auto filmsBy = [&](bool all, bool loose) {
      for (auto& t : tips::all())
        if (films.size() < 3 && !films.count(t.id) && matches(q, std::string(t.title) + (all ? std::string(" ") + t.text : ""), loose)) { films.insert(t.id); line(t.title, "Short film", [this, a, id = std::string(t.id)] { later([a, id] { tips::open(a->ui(), id); }); }); }
    };
    auto commandsBy = [&](bool loose) {
      auto take = [&](const frame::CommandDef& c) {
        if (k >= 4 || c.id.rfind("lm.", 0) == 0 || c.id == "help.menu" || cmds.count(c.id) || !matches(q, c.title + " " + c.keywords, loose)) return;
        ++k;
        cmds.insert(c.id);
        line(c.title, app.frame().cmds.keyText(c.id), [this, id = c.id] { run(id); });
      };
      for (auto& m : app.frame().cmds.search(typed, 60)) take(*m.cmd);  // the best ones first
      for (auto& m : app.frame().cmds.search("", 4000)) take(*m.cmd);   // then what other words find
    };
    if (!q.empty()) {
      lessonsBy(false, false);
      filmsBy(false, false);
      commandsBy(false);
      lessonsBy(true, false);
      filmsBy(true, false);
      if (fLines.empty()) { lessonsBy(false, true); filmsBy(false, true); commandsBy(true); }  // a wrong letter
    }
    const bool taught = !seen.empty() || !films.empty();
    fOther = !fLines.empty();
    if (!q.empty() && fLines.empty()) {  // no text has every word: the nearest ones, the best first
      std::vector<std::pair<int, std::function<void()>>> closest;
      for (const LessonDef* l : ordered()) {
        std::string in = l->goal;
        for (auto& s : l->steps) in += std::string(" ") + s.title;
        if (int n = nearness(q, l->title, in)) closest.push_back({n, [&, l] { line(l->title, "Tutorial · " + std::to_string(l->minutes) + " min", [this, id = std::string(l->id)] { run(id); }); }});
      }
      for (auto& t : tips::all())
        if (int n = nearness(q, t.title, t.text)) closest.push_back({n, [&, p = &t] { line(p->title, "Short film", [this, a, id = std::string(p->id)] { later([a, id] { tips::open(a->ui(), id); }); }); }});
      for (auto& m : app.frame().cmds.search("", 4000)) {
        const frame::CommandDef& c = *m.cmd;
        if (c.id.rfind("lm.", 0) == 0 || c.id == "help.menu") continue;
        if (int n = nearness(q, c.title, c.keywords)) closest.push_back({n, [&, p = m.cmd] { line(p->title, app.frame().cmds.keyText(p->id), [this, id = p->id] { run(id); }); }});
      }
      std::stable_sort(closest.begin(), closest.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
      for (size_t i = 0; i < closest.size() && i < 4; ++i) closest[i].second();
    }
    if (!q.empty() && fLines.empty()) fHits->add<Label>("Nothing found", 2, Label::Mut)->padding(5, 8);
    fHits->setHidden(q.empty());
    offer(q.empty() || taught ? std::string() : safeWords(typed));
    fDoors->setHidden(!q.empty());
    fFoot->setHidden(!q.empty());
    pick(0);
    relayout();
    invalidate();
  }
  AppCore& app;
  TextField* fField;
  View *fHits, *fAsk, *fDoors, *fFoot;
  std::string fMissed;  // the words of the search, when no tutorial was found
  bool fOther = false;  // something else was
  double fTellAt = 0;
  std::function<void()> fAgain;
  std::vector<HelpLine*> fLines;
  int fAt = 0;
  std::function<void()> fThen;
};

// Tutorials by what they are for, then the short films by their area
class ListWin : public Box {
 public:
  explicit ListWin(AppCore& a) : Box(Box::Panel2, kWindowCorner, true), app(a) {
    padding(12).gap(6);
    outset = 14;
    winId = "help.lessons";
    addFloatPill(this, "Tutorials");
    const float H = std::clamp(a.ui().size().height() - 190, 240.f, 610.f);
    fList = add<ScrollView>();
    fList->width(400).height(H);
    View* L = fList->content();
    YGNodeStyleSetPadding(L->node(), YGEdgeRight, 10);  // the scroll bar's own room
    auto head = [&](const std::string& t) { L->add<Label>(t, 1, Label::Mut, 600)->padding(8, 8); };
    const std::vector<std::string> first = myRounds();  // path.h: the rounds stand first, in this person's order
    std::vector<const LessonDef*> order;
    for (auto& id : first) order.push_back(find(id));
    for (const LessonDef* l : ordered()) if (!roundOf(l->id)) order.push_back(l);
    for (const LessonDef* l : order) {  // one big button for the next tutorial not yet done
      const int p = progress(l->id), n = (int)l->steps.size();
      if (p >= n) continue;
      auto* go = L->add<Button>(std::string("Start Here: ") + l->title, [this, id = std::string(l->id)] { later([id] { lessons::start(id, lessons::resumeAt(id)); }); });
      go->setOn(true);
      go->height(42);
      break;
    }
    auto row = [&](const LessonDef& l, const std::string& before) {
      const int p = progress(l.id), n = (int)l.steps.size();
      const std::string id = l.id;
      int kind = 0;
      for (auto* g : goals()) { if (std::string(l.goal) == g) break; ++kind; }
      L->add<HelpLine>(l.title, before + (p > 0 && p < n ? "Step " + std::to_string(l.partAt(p) + 1) + " of " + std::to_string(l.parts.size()) : std::to_string(l.minutes) + " min"),
                   [this, id] { later([id] { lessons::start(id, lessons::resumeAt(id)); }); }, p >= n ? HelpLine::Done : HelpLine::Open)
          ->picture(kind, std::hash<std::string>{}(id));
    };
    // after the first day: yesterday's one thing, the words met, and how long a go is (habits.h)
    AppCore* self = &app;
    if (warmUpDue(a)) L->add<HelpLine>("Warm-up", "30 s", [this, self] { later([self] { startWarmUp(*self); }); }, HelpLine::Open);
    L->add<HelpLine>("Words I've met", std::to_string(wordsMet(a).size()), [this, self] { later([self] { openWords(*self); }); });
    L->add<HelpLine>("From another program", "one page", [this, self] { later([self] { openComing(*self); }); }, HelpLine::Open);
    View* how = L->add<View>();
    how->row().gap(4).alignItems(1).wrap().padding(2, 8);
    how->add<Label>("Pause after", 2, Label::Lab);
    for (int n : {0, 1, 3, 5}) {
      Button* b = how->add<Button>(n ? std::to_string(n) : std::string("Never"));
      b->menuMark = b->glows = false;
      b->setOn(pauseAfter(a) == n);
      b->tip = n ? "Tutorial stops for a breath after " + std::to_string(n) + (n == 1 ? " step done" : " steps done") : "Tutorial goes on by itself";
      fPauses.push_back({n, b});
      b->onClick = [this, n] {
        setPauseAfter(app, n);
        for (auto& [m, q] : fPauses) q->setOn(m == n);
      };
    }
    Button* quiet = how->add<Button>("Quiet view");
    quiet->menuMark = quiet->glows = false;
    quiet->setOn(quietView(a));
    quiet->tip = "Tutorial dims all but the step. Everything can still be pressed";
    quiet->onClick = [this, quiet] { setQuietView(app, !quietView(app)); quiet->setOn(quietView(app)); };
    head("First rounds");
    for (size_t k = 0; k < first.size(); ++k) row(*find(first[k]), "Round " + std::to_string(k + 1) + " · ");
    for (auto* g : goals()) {
      bool any = false;
      for (auto& l : all()) any = any || (std::string(l.goal) == g && !roundOf(l.id));
      if (any) head(g);
      for (auto& l : all()) if (std::string(l.goal) == g && !roundOf(l.id)) row(l, "");
    }
    L->add<HelpLine>("Tutorial report", "where you got stuck", [this] { later([a = &app] { openReport(*a); }); }, HelpLine::Open);
    AppCore* ap = &app;
    std::string area;
    for (auto& t : tips::all()) {
      if (area != t.area) head("Short films · " + (area = t.area));
      L->add<HelpLine>(t.title, "", [this, ap, id = std::string(t.id)] { later([ap, id] { tips::open(ap->ui(), id); }); }, HelpLine::Film);
    }
  }
  std::string describe() const override { return "Tutorials"; }
  bool key(const KeyEvent& e) override {
    if (e.key != Key::Escape) return false;
    window()->closeLayer(this);
    return true;
  }
  void wake(double) override {
    if (!fThen) return;
    auto then = std::move(fThen);
    window()->closeLayer(this);
    then();
  }

 private:
  void later(std::function<void()> f) { fThen = std::move(f); wakeAt(window()->now()); }
  AppCore& app;
  ScrollView* fList;
  std::vector<std::pair<int, Button*>> fPauses;
  std::function<void()> fThen;
};

View* layerCalled(AppCore& app, const char* id) {
  for (View* l : app.ui().layers()) if (l->winId == id) return l;
  return nullptr;
}
}  // namespace

Place helpPlace(Runner& R, const char* cmd, const char* typed) {
  Place p;
  if (View* v = layerCalled(R.app, "help.menu")) {
    HelpMenu* m = static_cast<HelpMenu*>(v);
    const frame::CommandDef* d = R.app.frame().cmds.find(cmd);
    p.r = viewRect(R, findView(m, [&](View* q) { return q != m && d && q->describe() == d->title; }));
    if (p.r.isEmpty()) { p.r = viewRect(R, m->searchField()); p.type = typed; }
    p.around = m->winRect();
  } else if (R.A()->helpButton()) p.r = viewRect(R, R.A()->helpButton());
  return p;
}

void openHelpMenu(AppCore& app) {
  Window& W = app.ui();
  if (View* v = layerCalled(app, "help.menu")) { W.closeLayer(v); return; }
  auto m = std::make_unique<HelpMenu>(app);
  HelpMenu* p = m.get();
  SkRect r = SkRect::MakeXYWH(W.size().width() - 60, 6, 30, 24);
  if (ArrangeScreen* A = app.arrangement(); A && A->helpButton() && !A->helpButton()->winRect().isEmpty()) r = A->helpButton()->winRect();
  const bool low = r.centerY() > W.size().height() / 2;  // the bars can stand at the foot
  W.openLayer(std::move(m), {std::clamp(r.right() - 310, 6.f, std::max(6.f, W.size().width() - 316)), low ? r.top() - 280 : r.bottom() + 6}, false, true);
  p->open();
}

void openList(AppCore& app) {
  Window& W = app.ui();
  if (View* v = layerCalled(app, "help.lessons")) { W.closeLayer(v); return; }
  W.openLayer(std::make_unique<ListWin>(app), {std::max(10.f, W.size().width() / 2 - 212), 86}, false, true);
}

}  // namespace fn::lessons
