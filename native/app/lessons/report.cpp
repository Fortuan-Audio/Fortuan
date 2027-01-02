// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the friend-test report and teach mode (report.h).
#include "lessons/report.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/ui/win_tab.h"
#include "lessons/guide.h"
#include "lessons/help_ways.h"
#include "lessons/runner.h"

namespace fn::lessons {

namespace {
frame::Json read(frame::Prefs& P) {
  frame::Json j = frame::Json::parse(P.text("lessons.report"));
  return j.type == frame::Json::Obj ? j : frame::Json::object();
}
// one entry for "lesson/action"; change = what to do with it
void change(Runner& R, const std::function<void(frame::Json&)>& f) {
  if (!R.les) return;
  frame::Prefs& P = R.app.frame().prefs;
  frame::Json all = read(P);
  const std::string key = std::string(R.les->id) + "/" + R.step().check;
  const frame::Json* cur = all.find(key);
  frame::Json one = cur ? *cur : frame::Json::object();
  f(one);
  all.set(key, std::move(one));
  P.set("lessons.report", frame::Json(all.dump()));
}
void add(frame::Json& o, const char* k, double by) {
  const frame::Json* v = o.find(k);
  o.set(k, frame::Json(std::round((v ? v->num(0) : 0) + by)));
}
double val(const frame::Json& o, const char* k) {
  const frame::Json* v = o.find(k);
  return v ? v->num(0) : 0;
}
}  // namespace

void noteRight(Runner& R) {
  const double secs = R.now() - R.since;
  change(R, [&](frame::Json& o) { add(o, "done", 1); add(o, "secs", secs); });
}
void notePress(Runner& R, SkPoint at) {
  if (!R.les || R.ended) return;
  const double t = R.now(), quiet = t - R.touched;
  R.touched = t;
  if (quiet >= kPause && !R.ok) change(R, [](frame::Json& o) { add(o, "pause", 1); });
  if (R.ok || R.alone || R.hand.on || !R.guide || R.app.ui().menuOpen(R.guide) || R.app.ui().dialogOpen()) return;
  const Place& p = R.guide->marks();
  if (p.r.isEmpty() || R.guide->boxRect().contains(at.x(), at.y())) return;
  auto by = [&](const SkRect& r) { return !r.isEmpty() && r.makeOutset(12, 12).contains(at.x(), at.y()); };
  if (by(p.r) || by(p.around) || std::any_of(p.ghost.begin(), p.ghost.end(), by)) return;
  change(R, [](frame::Json& o) { add(o, "miss", 1); });
}
void noteHandDid(Runner& R) { change(R, [](frame::Json& o) { add(o, "hand", 1); }); }
void noteGaveUp(Runner& R) { change(R, [](frame::Json& o) { add(o, "quit", 1); }); }

bool teaching(Runner& R) { return R.app.frame().prefs.flag("developer.teach"); }
void preferWay(Runner& R) {
  if (!R.les || R.ended || !explainOf(R)) return;
  const std::string way = wayName(R.way);
  change(R, [&](frame::Json& o) { o.set("liked", frame::Json(way)); o.set("seen", frame::Json(R.seenWays())); });
}
bool preferred(Runner& R) {
  if (!R.les || R.ended) return false;
  const frame::Json all = read(R.app.frame().prefs);
  const frame::Json* one = all.find(std::string(R.les->id) + "/" + R.step().check);
  const frame::Json* v = one ? one->find("liked") : nullptr;
  return v && v->str() == wayName(R.way);
}
void sayBack(Runner& R, const std::string& words) {
  if (!R.les) return;
  frame::Prefs& P = R.app.frame().prefs;
  frame::Json all = read(P);
  const std::string key = std::string(R.les->id) + "/said";
  if (words.empty()) return;
  all.set(key, frame::Json(words.substr(0, 400)));
  P.set("lessons.report", frame::Json(all.dump()));
}

std::string cardOf(AppCore& app, const std::string& lesson) {
  const frame::Json all = frame::Json::parse(app.frame().prefs.text("lessons.cards"));
  const frame::Json* v = all.find(lesson);
  return v ? std::string(v->str()) : std::string();
}
void keepCard(AppCore& app, const std::string& lesson, const std::string& words) {
  frame::Prefs& P = app.frame().prefs;
  frame::Json all = frame::Json::parse(P.text("lessons.cards"));
  if (all.type != frame::Json::Obj) all = frame::Json::object();
  all.set(lesson, frame::Json(words));
  P.set("lessons.cards", frame::Json(all.dump()));
}

std::string reportText(AppCore& app) {
  const frame::Json all = read(app.frame().prefs), lost = frame::Json::parse(app.frame().prefs.text("lessons.lost"));
  struct Row { double bad; std::string text; };
  std::vector<Row> rows;
  std::string said;
  for (const LessonDef* l : ordered()) {
    for (const StepDef& st : l->steps) {
      const std::string key = std::string(l->id) + "/" + st.check;
      double asked = 0;
      std::string how;
      for (const char* w : {"find", "hear", "word", "view", "alone"})
        if (const frame::Json* n = lost.find(key + "/" + w)) { asked += n->num(0); how += std::string(how.empty() ? "" : ", ") + w; }
      const frame::Json* o = all.find(key);
      if (!o && !asked) continue;
      const frame::Json none = frame::Json::object(), &x = o ? *o : none;
      const double done = val(x, "done"), secs = done ? val(x, "secs") / done : 0, miss = val(x, "miss"), pause = val(x, "pause"), hand = val(x, "hand"), quit = val(x, "quit");
      std::string line = std::string(l->title) + " · " + st.title + ":";
      auto part = [&](double n, const std::string& what) { if (n > 0) line += " " + what + " " + fmt("%.0f", n) + ","; };
      part(secs, "seconds");
      part(miss, "wrong presses");
      part(pause, "long pauses");
      part(asked, "lost (" + how + ")");
      part(hand, "done by Fortuan");
      part(quit, "gave up here");
      if (const frame::Json* v = x.find("liked")) line += " liked " + std::string(v->str()) + " of " + std::string(x.find("seen") ? x.find("seen")->str() : "") + ",";
      if (line.back() == ',') line.pop_back();
      if (line.back() == ':') line += " right at once";
      rows.push_back({quit * 100 + hand * 20 + asked * 20 + miss * 5 + pause * 10 + secs / 10, line});
    }
    if (const frame::Json* v = all.find(std::string(l->id) + "/said")) said += std::string(l->title) + ": " + std::string(v->str()) + "\n";
  }
  if (rows.empty() && said.empty()) return "Nothing noted yet.";
  std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.bad > b.bad; });
  std::string out = rows.empty() ? "" : "Hardest steps first\n";
  for (auto& r : rows) out += r.text + "\n";
  if (!said.empty()) out += "\nIn their own words\n" + said;
  return out;
}
void clearReport(AppCore& app) {
  app.frame().prefs.set("lessons.report", frame::Json("{}"));
  app.frame().prefs.set("lessons.lost", frame::Json("{}"));
}

namespace {
using namespace fn::ui;
class ReportWin : public Box {
 public:
  explicit ReportWin(AppCore& a) : Box(Box::Panel2, kWindowCorner, true), app(a) {
    padding(12).gap(8);
    outset = 14;
    winId = "help.report";
    addFloatPill(this, "Tutorial report");
    add<Label>("Stays on this computer. Copy it to send it.", 2, Label::Mut);
    fList = add<ScrollView>();
    fList->width(460);
    View* foot = add<View>();
    foot->row().gap(6);
    fCopy = foot->add<Button>("Copy", [this] { window()->host().setClipboardText(reportText(app)); app.ui().notify("Report copied", 0); });
    fEmpty = foot->add<Button>("Empty it", [this] { clearReport(app); fill(); relayout(); invalidate(); });
    fill();
  }
  std::string describe() const override { return "Tutorial report"; }
  bool key(const KeyEvent& e) override {
    if (e.key != Key::Escape) return false;
    window()->closeLayer(this);
    return true;
  }

 private:
  void fill() {
    View* L = fList->content();
    L->clearChildren();
    std::string s = reportText(app);
    const bool nothing = s == "Nothing noted yet.";
    const size_t own = s.find("In their own words\n");  // those stand below, each with its button
    if (own != std::string::npos) s.resize(own);
    for (size_t a = 0; a < s.size();) {
      size_t b = s.find('\n', a);
      if (b == std::string::npos) b = s.size();
      L->add<Label>(s.substr(a, b - a), 2, Label::Lab)->lines(3);
      a = b + 1;
    }
    const frame::Json all = read(app.frame().prefs);
    bool head = false;
    for (const LessonDef* l : ordered()) {
      const std::string id = l->id, card = cardOf(app, id);
      const frame::Json* v = all.find(id + "/said");
      const std::string said = v ? std::string(v->str()) : std::string();
      if (said.empty() && card.empty()) continue;
      if (!head) L->add<Label>("In their own words", 1, Label::Mut, 600)->padding(0, 8);
      head = true;
      // a newer sentence than the card's may take its place
      const bool kept = !card.empty() && (said.empty() || said == card);
      L->add<Label>(std::string(l->title) + ": " + (kept ? card : said), 2, Label::Lab)->lines(6);
      Button* b = L->add<Button>(kept ? "Remove card" : "Make card");
      b->menuMark = b->glows = false;
      b->tip = "Tutorial shows this sentence at its start, marked as a beginner's";
      b->onClick = [this, id, said, kept] {
        keepCard(app, id, kept ? std::string() : said);
        wakeAt(window()->now());  // not inside the press of a button that is taken away
      };
    }
    const bool none = nothing && !head;  // an empty report: a short window, and nothing to copy or empty
    fList->height(none ? 30.f : std::clamp(app.ui().size().height() - 260, 160.f, 440.f));
    fCopy->setEnabled(!none);
    fEmpty->setEnabled(!none);
  }
  void wake(double) override { fill(); relayout(); invalidate(); }
  AppCore& app;
  ScrollView* fList;
  Button *fCopy = nullptr, *fEmpty = nullptr;
};
}  // namespace

void openReport(AppCore& app) {
  ui::Window& W = app.ui();
  for (ui::View* l : W.layers()) if (l->winId == "help.report") { W.closeLayer(l); break; }
  W.openLayer(std::make_unique<ReportWin>(app), {std::max(10.f, W.size().width() / 2 - 242), 86}, false, true);
}

}  // namespace fn::lessons
