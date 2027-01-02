// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: see habits.h.
#include "lessons/habits.h"

#include "lessons/coming.h"

#include <ctime>
#include <memory>
#include <set>

#include "core/ui/view.h"
#include "core/ui/widgets.h"
#include "core/ui/win_tab.h"
#include "lessons/guide.h"
#include "lessons/help_ways.h"
#include "lessons/path.h"
#include "lessons/runner.h"
#include "yoga/Yoga.h"

namespace fn::lessons {

using namespace fn::ui;

namespace {
frame::Json recallOf(AppCore& app) {
  frame::Json j = frame::Json::parse(app.frame().prefs.text("lessons.recall"));
  return j.type == frame::Json::Obj ? j : frame::Json::object();
}
void keepRecall(AppCore& app, const frame::Json& j) { app.frame().prefs.set("lessons.recall", frame::Json(j.dump())); }
View* layerNamed(AppCore& app, const char* id) {
  for (View* l : app.ui().layers()) if (l->winId == id) return l;
  return nullptr;
}
// the action tomorrow asks for, and what it is called; null = none
const Explain* recalled(AppCore& app, std::string* id = nullptr, int* at = nullptr) {
  const frame::Json j = recallOf(app);
  const LessonDef* l = find(j.get("id"));
  const int i = (int)j.getNum("i", -1);
  if (!l || i < 0 || i >= (int)l->steps.size()) return nullptr;
  if (id) *id = l->id;
  if (at) *at = i;
  return explainFor(l->steps[(size_t)i].check);
}

// "Warm-up": one thing, two answers. It waits in the lower right corner and covers no more than its own card
class WarmCard : public Box {
 public:
  explicit WarmCard(AppCore& a, const std::string& goal) : Box(Box::Panel2, kWindowCorner, true), app(a) {
    width(260).padding(12).gap(6);
    outset = 14;
    winId = "help.warmUp";
    add<Label>("Warm-up · 30 seconds", 1, Label::Mut, 600);
    add<Label>(goal, 3, Label::Ink, 600)->lines(2);
    add<Label>("From last time. No help shown.", 1, Label::Lab)->lines(2);
    View* r = add<View>();
    r->row().gap(6);
    Button* go = r->add<Button>("Try", [this] { then([a = &app] { startWarmUp(*a); }); });
    go->setOn(true);
    go->menuMark = false;
    go->glows = false;
    r->add<Button>("Not now", [this] {
      then([a = &app] {
        frame::Json j = recallOf(*a);
        j.set("no", frame::Json(j.getNum("no") + 1));
        keepRecall(*a, j);
      });
    })->menuMark = false;
  }
  std::string describe() const override { return "Warm-up"; }
  bool key(const KeyEvent& e) override {
    if (e.key != Key::Escape) return false;
    window()->closeLayer(this);
    return true;
  }
  void wake(double) override {  // never inside a button's own click
    if (!fThen) return;
    auto then = std::move(fThen);
    window()->closeLayer(this);
    then();
  }

 private:
  void then(std::function<void()> f) { fThen = std::move(f); wakeAt(window()->now()); }
  AppCore& app;
  std::function<void()> fThen;
};

// one word: the term, and under it what it means
class WordLine : public View {
 public:
  WordLine(const Word& w, std::function<void()> go) : fGo(std::move(go)), fTerm(w.term) {
    padding(5, 8).gap(1);
    cursor = Cursor::Point;
    add<Label>(w.term, 2, Label::Ink, 600);
    add<Label>(w.means, 1, Label::Mut)->lines(3);
  }
  bool canFocus() const override { return true; }
  bool enterPresses() const override { return true; }
  bool key(const KeyEvent& e) override { if (e.key != Key::Enter) return false; fGo(); return true; }
  void paint(SkCanvas* c, const Ctx& x) override {
    if (!hovered() && !focused()) return;
    SkPaint p;
    p.setColor(withAlpha(x.th.ink, .08f));
    p.setAntiAlias(true);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), ctlCorner(5), ctlCorner(5)), p);
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down) return e.button == 0;
    if (e.kind == PointerEvent::Up) { if (bounds().contains(p.x(), p.y())) fGo(); return true; }
    return false;
  }
  std::string describe() const override { return fTerm; }

 private:
  std::function<void()> fGo;
  std::string fTerm;
};

class WordsWin : public Box {
 public:
  explicit WordsWin(AppCore& a) : Box(Box::Panel2, kWindowCorner, true), app(a) {
    padding(12).gap(6);
    outset = 14;
    winId = "help.words";
    addFloatPill(this, "Words I've met");
    ScrollView* list = add<ScrollView>();
    const std::vector<Word> words = wordsMet(a);
    list->width(340).height(words.empty() ? 44.f : std::clamp(a.ui().size().height() - 190, 160.f, 520.f));  // empty: no tall blank window
    View* L = list->content();
    if (words.empty()) L->add<Label>("Empty. Words arrive as you do tutorial steps.", 2, Label::Mut)->lines(2);
    else L->add<Label>("Click a word to see it in Fortuan.", 1, Label::Mut)->padding(2, 8);
    for (const Word& w : words) L->add<WordLine>(w, [this, w] { fThen = [w] { showWord(w); }; wakeAt(window()->now()); });
  }
  std::string describe() const override { return "Words I've met"; }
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
  AppCore& app;
  std::function<void()> fThen;
};
}  // namespace

int today() {
  const std::time_t now = std::time(nullptr);
  std::tm t{};
#ifdef _WIN32
  localtime_s(&t, &now);
#else
  localtime_r(&now, &t);
#endif
  return (t.tm_year + 1900) * 1000 + t.tm_yday;
}

void noteRecall(Runner& R) {
  // an action of a first round that can be asked for again: it wants a change, or beforeAlone can undo it
  const std::string c = R.step().check;
  if (!explainFor(c) || !roundOf(R.les->id) || !(R.step().mustAct || c == "fs.mute" || c == "fs.unmute" || c == "rt.click" || c == "fb.loop")) return;
  frame::Json j = recallOf(R.app);
  j.set("id", frame::Json(std::string(R.les->id)));
  j.set("i", frame::Json(R.i));
  j.set("day", frame::Json(today()));
  j.set("no", frame::Json(0));
  keepRecall(R.app, j);
}

bool warmUpDue(AppCore& app) {
  const frame::Json j = recallOf(app);
  return recalled(app) && (int)j.getNum("day") < today() && (int)j.getNum("asked") < today() && j.getNum("no") < 2;
}

bool offerWarmUp(AppCore& app) {
  if (running() || layerNamed(app, "help.warmUp") || !warmUpDue(app)) return false;
  const Explain* e = recalled(app);
  frame::Json j = recallOf(app);
  j.set("asked", frame::Json(today()));  // once a day
  keepRecall(app, j);
  Window& W = app.ui();
  const SkSize s = W.size();
  W.openLayer(std::make_unique<WarmCard>(app, e->goal), {std::max(6.f, s.width() - 280), std::max(6.f, s.height() - 210)}, false, false);
  return true;
}

bool startWarmUp(AppCore& app) {
  std::string id;
  int at = 0;
  Runner* R = theRunner();
  if (!R || !recalled(app, &id, &at)) return false;
  R->nextAlone = true;
  if (!start(id, at)) return false;
  R->warm = true;
  if (const Work* w = R->work(); w && w->prepare) w->prepare(*R);  // what it needs in the song
  R->stepIn();
  if (R->ok) { endWarmUp(*R); return false; }  // it stands done already: nothing to ask
  return true;
}

void endWarmUp(Runner& R) {
  const bool did = R.ok && !R.byHand && !R.was;
  const int helped = R.helped;
  const Explain* e = explainFor(R.step().check);
  const std::string goal = e ? e->goal : "";
  AppCore& app = R.app;
  R.warm = false;
  R.leaveStep();
  R.ended = true;
  if (!R.added().empty()) keep(false);
  end();
  if (did) app.ui().notify((helped ? "Warm-up done, with help: " : "Still got it: ") + goal + ".", 1);
}

std::vector<Word> wordsMet(AppCore& app) {
  (void)app;
  std::vector<Word> out;
  std::set<std::string> seen;
  for (const std::string& id : myRounds()) {
    const LessonDef* l = find(id);
    if (!l) continue;
    const int reached = progress(id);  // actions before the one it is at
    for (int i = 0; i < (int)l->steps.size() && i <= reached && reached > 0; ++i) {
      const Explain* e = explainFor(l->steps[(size_t)i].check);
      if (!e) continue;
      // "Track: one row. Play: starts song." -> one entry each; a sentence without "Term:" stays with the one before
      const std::string s = e->words;
      for (size_t a = 0; a < s.size();) {
        size_t b = s.find(". ", a);
        b = b == std::string::npos ? s.size() : b + 1;
        const std::string line = s.substr(a, b - a);
        a = b + 1;
        const size_t colon = line.find(": ");
        if (colon == std::string::npos) {
          if (!out.empty() && out.back().lesson == id && out.back().action == i) out.back().means += " " + line;
          continue;
        }
        Word w{line.substr(0, colon), line.substr(colon + 2), id, i};
        if (!w.means.empty()) w.means[0] = (char)std::toupper((unsigned char)w.means[0]);
        if (seen.insert(w.term).second) out.push_back(std::move(w));
      }
    }
  }
  return out;
}

void openWords(AppCore& app) {
  Window& W = app.ui();
  if (View* v = layerNamed(app, "help.words")) { W.closeLayer(v); return; }
  W.openLayer(std::make_unique<WordsWin>(app), {std::max(10.f, W.size().width() / 2 - 182), 86}, false, true);
}

bool showWord(const Word& w) {
  if (!start(w.lesson, w.action)) return false;
  return showMe();
}

int pauseAfter(AppCore& app) { return (int)app.frame().prefs.number("lessons.pause"); }
void setPauseAfter(AppCore& app, int n) { app.frame().prefs.set("lessons.pause", frame::Json(n)); }
bool quietView(AppCore& app) { return app.frame().prefs.flag("lessons.quiet"); }
void setQuietView(AppCore& app, bool on) { app.frame().prefs.set("lessons.quiet", frame::Json(on)); }

void defineHabits(AppCore& app) {
  frame::AppFrame& F = app.frame();
  F.prefs.define("lessons.recall", frame::Json("{}"));
  F.prefs.define("lessons.pause", frame::Json(0));
  F.prefs.define("lessons.quiet", frame::Json(false));
  F.prefs.define("lessons.cards", frame::Json("{}"));  // sentences kept as cards (report.h)
  AppCore* ap = &app;
  auto C = [&](const char* id, const char* title, const char* words, std::function<void()> run) {
    if (F.cmds.find(id)) return;
    frame::CommandDef d;
    d.id = id;
    d.title = title;
    d.group = "Help";
    d.keywords = words;
    d.run = std::move(run);
    F.cmds.add(std::move(d));
  };
  C("help.coming", "Coming From Another Program…", "daw switch ableton live fl studio logic cubase pro tools bitwig reaper reason studio one keys words", [ap] { openComing(*ap); });
  C("help.words", "Words I've Met", "terms glossary dictionary meaning learned", [ap] { openWords(*ap); });
  C("help.warmUp", "Warm-Up", "recall practice yesterday again remember", [ap] {
    frame::Json j = recallOf(*ap);  // asked for by hand: today's "not now" does not count
    j.set("asked", frame::Json(0));
    j.set("no", frame::Json(0));
    keepRecall(*ap, j);
    if (!offerWarmUp(*ap)) ap->ui().notify("Nothing to warm up yet. It comes the day after a tutorial.", 1);
  });
  F.warmUp = [ap] { offerWarmUp(*ap); };
}

}  // namespace fn::lessons
