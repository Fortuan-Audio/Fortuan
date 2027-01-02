// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Tutorials (see lessons.h): their texts, the runner's course and the commands. The marks and the box on the
// screen are guide.cpp, the hand hand.cpp, where things are places.cpp, the list and the ? menu help_menu.cpp.
#include "lessons/lessons.h"

#include "lessons/guide.h"
#include "lessons/runner.h"
#include "video/scorer.h"

namespace fn::lessons {

const std::vector<LessonDef>& all() {
  static const std::vector<LessonDef> L = [] {
    std::vector<LessonDef> v = {
      {"lm.rollingBass", "A rolling bass", 3, "Sound", {
        {"Play at 145", "clock", {
          {"tempo", "Tempo to 145", "Drag the big digits, or double-click and type 145."},
          {"playing", "Play", "Keep it playing. Space does it, too: every change is heard at once."}}},
        {"Fill gaps", "grid", {
          {"roll", "Three notes a beat", "Double-click each green 16th. The kick plays on the beat, the bass between."}}},
        {"Shape bass", "knob", {
          {"decay", "Shorter notes", "Turn Decay down, under one 16th. Longer notes run into each other.", true, false, 2.5},
          {"cutoff", "Change tone", "Turn Cutoff. Lower is rounder, higher brings out the bite.", true, true}}}}},
      {"lm.sidechain", "Sidechain kick and bass", 2, "Sound", {
        {"Kick ducks bass", "power", {
          {"playing", "Play", "Kick and bass share the low end. Listen to both."},
          {"pumpOn", "Pump on", "Switch on Sidechain on the Bass track: each kick lowers the bass.", true, false, 2.5},
          {"depth", "Set Depth", "Turn Depth to 50 to 80 %. It is the room the kick gets.", true, false, 2.5}}},
        {"Time it and compare", "curve", {
          {"release", "Set Shape", "Turn Shape until the bass is back after one 16th."},
          {"compare", "Off, then on", "Switch Sidechain off and on again.", true, true}}}}},
      {"lm.filterBuild", "A build with a filter sweep", 3, "Automation", {
        {"Set up Build", "loop", {
          {"loopBuild", "Loop Build", "Double-click Build section above tracks."},
          {"dark", "Cutoff down", "Start dark: turn Cutoff of the Bass under 200 Hz."}}},
        {"Record a sweep", "record", {
          {"writeOn", "Write on", "Click Automation. Every knob you move while the song plays is written now."},
          {"playing", "Play", "It writes from the moment you move a knob."},
          {"sweep", "Turn Cutoff up", "Turn it slowly from low to high while the Build plays."},
          {"writeOff", "Write off", "Click Automation again. Cutoff now moves by itself."}}}}},
      {"lm.mixDrop", "Mixing a drop", 4, "Mixing", {
        {"Set kick level", "level", {
          {"loopDrop", "Loop Drop and play", "Double-click the Drop section above the tracks, then press Play."},
          {"soloKick", "Solo kick", "Everything else is set against it.", true, false, 2.5},
          {"kickLevel", "Peak at -6 dB", "Drag the kick's level until Master peaks between -8 and -4."},
          {"unsolo", "Solo off", "Click Solo again: the whole drop is back."}}},
        {"Fit bass under kick", "sliders", {
          {"bassFit", "Bass 2 dB lower", "Pull the bass 2 dB or more under the kick."},
          {"pumpCheck", "Depth over 30 %", "Check pump: Sidechain on, Depth at 30 % or more."}}}}},
    };
    addMoreLessons(v);
    addFilmLessons(v);
    return v;
  }();
  return L;
}
const std::vector<const char*>& goals() {
  static const std::vector<const char*> G = {"First steps", "Writing", "Sound", "Arranging", "Automation", "Mixing", "Film"};
  return G;
}
const LessonDef* find(const std::string& id) {
  for (auto& l : all()) if (id == l.id || "lm." + id == l.id) return &l;
  return nullptr;
}
std::vector<const LessonDef*> ordered() {
  std::vector<const LessonDef*> v;
  for (auto* g : goals()) for (auto& l : all()) if (std::string(l.goal) == g) v.push_back(&l);
  return v;
}

std::string withKeys(AppCore& app, std::string s) {  // {file.export} = its key now
  for (size_t a; (a = s.find('{')) != std::string::npos;) {
    const size_t b = s.find('}', a);
    if (b == std::string::npos) break;
    const std::string id = s.substr(a + 1, b - a - 1), key = app.frame().cmds.keyText(id);
    const frame::CommandDef* d = app.frame().cmds.find(id);
    s.replace(a, b - a + 1, !key.empty() ? key : d ? "\"" + d->title + "\"" : id);
  }
  return s;
}

bool quick = false;
bool goesOn = true;

namespace { Runner* gRun = nullptr; }
Runner* runner() { return gRun; }
Runner* theRunner() { return gRun; }

const Work* workOf(const std::string& check) {
  static const std::map<std::string, Work> W = [] {
    std::map<std::string, Work> w;
    addFirstWorks(w);
    addMoreWorks(w);
    addFilmWorks(w);
    return w;
  }();
  auto it = W.find(check);
  return it == W.end() ? nullptr : &it->second;
}

bool Runner::filmAdded() const { return !film0 && app.video() && app.video()->sc.on && video::Scorer::practiceFilm(app.video()->sc.path); }

// ---- the course of a tutorial
void Runner::show() { if (guide) guide->refresh(); }
void Runner::leaveAct() {
  stopHand();
  if (backAt >= 0) pumpBack();
  level = 0;
  turn = false;
}
// what its actions opened or switched on goes only when the whole step ends: the notes stay open while they are looked at
void Runner::leaveStep() {
  leaveAct();
  const auto L = std::move(entered);
  entered.clear();
  for (auto w = L.rbegin(); w != L.rend(); ++w) if ((*w)->leave && S()) (*w)->leave(*this);
}
void Runner::pickExplanation(int delta) {
  cancelSuggestion();  // a late model choice must never undo a manual choice
  const int n = (int)variants.size();
  explanationIndex = (size_t)(((int)explanationIndex + delta + n) % n);
  whyOpen = lostHelp = tryAfterShow = false;
}

void Runner::resetLearningVisit() {
  clearTutor();
  preferred.clear();
  confused.clear();
  lost.clear();
  if (les && !variants.empty()) explanationIndex = learning.choose(*les, les->partAt(i), variants);
}

bool Runner::recordLearning(LearningData::Signal signal) {
  if (!learning.enabled()) return false;
  const int part = les->partAt(i);
  const int recapDay = signal == LearningData::Checked && partDone(part) ? tutorialDay() : 0;
  if (learning.record(*les, part, explanation().id, signal, recapDay)) return true;
  app.ui().notify("Can't save tutorial-learning.json in Settings folder", 0);
  return false;
}

void Runner::stepIn() {
  leaveAct();
  clearTutor();
  ok = was = false;
  whyOpen = lostHelp = tryAfterShow = false;
  const int part = les->partAt(i);
  const std::string previous = variants.empty() || explainingPart != part ? "" : explanation().id;
  variants = explanations(step());
  explanationIndex = learning.choose(*les, part, variants);
  for (size_t k = 0; k < variants.size(); ++k)
    if (previous == variants[k].id) { explanationIndex = k; break; }
  explainingPart = part;
  if (!S()) return;
  const Work* w = work();
  note.erase("aim");
  s0 = snap();
  if (w && w->enter) w->enter(*this);
  if (w && std::find(entered.begin(), entered.end(), w) == entered.end()) entered.push_back(w);
  const StepDef& st = step();
  if (!st.mustAct && check(st.check)) { ok = was = true; did.insert(i); }
  okAt = now();
  saveProgress(les->id, i);
  show();
  if (!ok && previous.empty()) requestExplanation();
}
int Runner::nextHere() const {  // the next action of this step that was not right yet; -1 = none
  for (int k = i + 1, end = les->parts[(size_t)les->partAt(i)].end; k < end; ++k) if (!did.count(k)) return k;
  return -1;
}
bool Runner::partDone(int part) const {
  const PartDef& q = les->parts[(size_t)part];
  for (int k = q.from; k < q.end; ++k) if (!did.count(k)) return false;
  return true;
}
void Runner::pass() {
  if (!les) return;
  if (ended || !S()) { show(); return; }
  // pump switches for the compare step
  Pump P;
  const int b = trk("bass");
  const int on = pump(b, P) ? (P.on ? 1 : 0) : -1;
  if (pumpWas >= 0 && on >= 0 && on != pumpWas) ++tog;
  pumpWas = on;
  const double t = now();
  if (auto* c = clipById(s0.clip); !c && step().check == std::string("roll"))  // a clip drawn during the step counts
    if (auto* n = clipOf(b)) s0.clip = n->id;
  goOn(t);
  while (!pk.empty() && pk.front().first < t - 3) pk.pop_front();
  if (!ok && !hand.on && check(step().check)) {
    const bool newCheck = did.insert(i).second;
    if (newCheck && learning.enabled() && !automated.count(i))
      recordLearning(LearningData::Checked);
    ok = true;
    turn = stay = tryAfterShow = false;
    okAt = t;
  }
  // on to the next action, once its tick was seen. Not in the middle of a drag, nor over an open menu
  if (ok && goesOn && !stay && !hand.on && t - okAt >= (was ? .4 : step().rest) && !app.ui().captured() && !app.ui().menuOpen(guide))
    if (const int k = nextHere(); k >= 0) { jump(k); return; }
  show();
}
void Runner::saveProgress(const std::string& id, int n) {
  frame::Prefs& P = app.frame().prefs;
  frame::Json j = frame::Json::parse(P.text("lessons.progress"));
  if (j.type != frame::Json::Obj) j = frame::Json::object();
  const frame::Json* cur = j.find(id);
  if (cur && cur->str() == "done") return;
  if (n < 0) j.set(id, frame::Json("done"));
  else if (!cur || cur->num(-1) < n) j.set(id, frame::Json(n));
  else return;
  P.set("lessons.progress", frame::Json(j.dump()));
}
void Runner::finish() {
  leaveStep();
  saveProgress(les->id, -1);
  ended = finished = true;
  show();
}

bool start(const std::string& id, int at) {
  Runner* R = gRun;
  const LessonDef* les = find(id);
  if (!R || !les) return false;
  if (!R->S()) R->app.frame().cmds.run("project.new");  // the first steps are for somebody without a song
  if (!R->S()) { R->app.ui().notify("Open a song first", 0); return false; }
  if (R->les) end();
  // what the last tutorial opened (Export, the window of a track that follows the chords) would lie over the places of this one
  auto* x = R->app.fileServices().exporter();
  for (ui::View* l : R->windows()) if (R->opened.count(l) && !(x && x->busy())) R->app.ui().closeLayer(l);
  R->opened.clear();
  R->stood = R->windows();
  R->les = les;
  R->i = std::clamp(at, 0, (int)les->steps.size() - 1);
  R->pk.clear();
  R->pumpWas = -1;
  R->backAt = -1;
  R->level = 0;
  R->mine.clear();
  R->note.clear();
  R->num.clear();
  R->did.clear();
  R->automated.clear();
  R->variants = explanations(R->step());
  R->resetLearningVisit();
  R->explainingPart = -1;
  R->whyOpen = R->lostHelp = R->tryAfterShow = false;
  R->entered.clear();
  R->stay = false;
  for (int k = 0; k < R->i; ++k) R->did.insert(k);  // gone on with later
  R->ended = R->finished = R->answered = false;
  R->atStart.clear();
  R->clips0.clear();
  R->film0 = R->app.video() && R->app.video()->sc.on;
  for (auto& t : R->S()->tracks) { R->atStart.insert(t.id); for (auto& c : t.clips) R->clips0.insert(c.id); }
  Guide::open(*R);
  R->stepIn();
  return true;
}
void end() {
  Runner* R = gRun;
  if (!R || !R->les) return;
  if (!R->ended) R->leaveStep();
  R->clearTutor();
  R->opened.clear();
  for (ui::View* l : R->windows()) if (!R->stood.count(l)) R->opened.insert(l);
  R->les = nullptr;
  R->ended = false;
  if (Guide* g = R->guide) { R->guide = nullptr; R->app.ui().closeLayer(g); }
}
void close() {
  if (!running()) return;
  if (!gRun->ended && (!gRun->added().empty() || gRun->filmAdded())) { gRun->leaveStep(); gRun->ended = true; gRun->show(); return; }  // asks what to do with them first
  end();
}
bool running() { return gRun && gRun->les; }
bool atEnd() { return running() && gRun->ended; }
std::string current() { return running() ? gRun->les->id : ""; }
int stepIndex() { return running() ? gRun->i : -1; }
int partIndex() { return running() ? gRun->les->partAt(gRun->i) : -1; }
bool stepOk() { return running() && gRun->ok; }
std::string liveLine() { return running() ? gRun->live(gRun->step().check) : ""; }
bool doIt() {
  if (!running() || gRun->ended || !gRun->step().fix) return false;
  if (gRun->hand.on || !gRun->S()) return false;
  gRun->automated.insert(gRun->i);
  return gRun->startHand(false);
}
bool showMe() {
  if (!running() || gRun->ended || !gRun->step().fix) return false;
  return gRun->startHand(true);
}
bool handBusy() { return running() && gRun->hand.on; }
void next() {
  if (!running() || gRun->ended) return;
  Runner* R = gRun;
  if (R->i + 1 >= (int)R->les->steps.size()) { R->finish(); return; }
  jump(R->i + 1);
}
void back() { if (running() && gRun->i > 0) jump(gRun->i - 1); }
void jump(int i) {
  if (!running() || gRun->ended || i < 0 || i >= (int)gRun->les->steps.size()) return;
  Runner* R = gRun;
  if (R->les->partAt(i) != R->les->partAt(R->i)) R->leaveStep();
  R->stay = false;
  R->i = i;
  R->stepIn();
}
void lookAt(int i) {
  if (!running() || gRun->ended) return;
  const bool again = gRun->did.count(i) > 0;
  jump(i);
  if (running() && gRun->i == i) gRun->stay = again;
}
void toPart(int part) {
  if (!running() || gRun->ended || part < 0 || part >= (int)gRun->les->parts.size()) return;
  const PartDef& q = gRun->les->parts[(size_t)part];
  for (int k = q.from; k < q.end; ++k) if (!gRun->did.count(k)) { jump(k); return; }
  lookAt(q.from);
}
void nextPart() {
  if (!running() || gRun->ended) return;
  const int k = partIndex() + 1;
  if (k >= (int)gRun->les->parts.size()) gRun->finish(); else toPart(k);
}
void backPart() { toPart(partIndex() - 1); }
void tick() { if (running()) gRun->pass(); }
void keep(bool yes) {
  if (!atEnd() || gRun->answered) return;
  Runner* R = gRun;
  R->answered = true;
  R->kept = yes;
  if (!yes && R->S()) {
    const size_t before = R->S()->history().undoSteps().size();
    for (auto& id : R->added()) if (const int t = R->trackOf(id); t >= 0) R->S()->deleteTrack(t);
    if (R->filmAdded()) {
      video::Scorer* V = R->app.video();
      if (R->num.count("take0")) V->useTake((int)R->num["take0"]);
      V->close();
      V->show(false);
    }
    R->S()->squashSince(before, "Tutorial: take away what it added");
    R->A()->edited(true);
  }
  R->show();
}
const LessonDef* nextOf(const std::string& id) {  // the next one that is not done yet, in the order of the list
  const auto L = ordered();
  size_t at = 0;
  for (size_t k = 0; k < L.size(); ++k) if (id == L[k]->id) at = k;
  for (size_t k = 1; k < L.size(); ++k) {
    const LessonDef* l = L[(at + k) % L.size()];
    if (progress(l->id) < (int)l->steps.size()) return l;
  }
  return nullptr;
}
void notePeak(double dbfs) { if (gRun && gRun->les) gRun->pk.push_back({gRun->now(), dbfs}); }

int progress(const std::string& id) {
  const LessonDef* les = find(id);
  if (!gRun || !les) return 0;
  const frame::Json all = frame::Json::parse(gRun->app.frame().prefs.text("lessons.progress"));
  const frame::Json* j = all.find(les->id);
  if (!j) return 0;
  if (j->str() == "done") return (int)les->steps.size();
  return std::clamp((int)j->num(0), 0, (int)les->steps.size() - 1);  // one saved before a tutorial got shorter is not done by that
}
int resumeAt(const std::string& id) {
  const LessonDef* les = find(id);
  const int p = progress(id);
  return !les || p >= (int)les->steps.size() ? 0 : les->parts[(size_t)les->partAt(p)].from;
}
int doneCount() { int n = 0; for (auto& l : all()) if (progress(l.id) == (int)l.steps.size()) ++n; return n; }

Runner* install(AppCore& app) {
  // Settings has a button for it, so every app gets it, not only the first (tests make several)
  if (!app.frame().cmds.find("help.learningData")) {
    frame::CommandDef data;
    data.id = "help.learningData";
    data.title = "Tutorial learning data…";
    data.group = "Developer";
    data.run = [a = &app] { openLearningData(*a); };
    app.frame().cmds.add(std::move(data));
  }
  if (gRun) return gRun;
  gRun = new Runner(app);  // lives with the app (one per process; tests make one app)
  frame::AppFrame& F = app.frame();
  F.prefs.define("lessons.progress", frame::Json("{}"));
  frame::Registry& R = F.cmds;
  auto C = [&](const std::string& id, const std::string& title, const std::string& kw, std::function<void()> run) {
    if (R.find(id)) return;
    frame::CommandDef d;
    d.id = id;
    d.title = title;
    d.group = "Help";
    d.keywords = kw;
    d.run = std::move(run);
    R.add(std::move(d));
  };
  AppCore* ap = &app;
  C("help.lessons", "Tutorials…", "learn lesson tutorial course", [ap] { openList(*ap); });
  C("help.tour", "Look around", "tour tutorial start help welcome guided", [] { start("lm.lookAround"); });
  C("help.menu", "Help menu", "question mark search help", [ap] { openHelpMenu(*ap); });
  for (auto& l : all()) {
    std::string id = l.id;
    C(id, std::string("Tutorial: ") + l.title, std::string("learn lesson ") + l.goal, [id] { start(id); });
  }
  if (ui::ArrangeScreen* A = app.arrangement()) {
    A->onHelp = [ap] { openHelpMenu(*ap); };
    auto old = A->onMeters;
    A->onMeters = [old](double beat, bool pl, const std::vector<std::pair<std::string, song::Meter>>* m) {
      if (old) old(beat, pl, m);
      if (!m) return;
      for (auto& [id, v] : *m)
        if (id == "@master") notePeak(20 * std::log10(std::max(1e-6, (double)std::max(v.l, v.r))));
    };
  }
  return gRun;
}

}  // namespace fn::lessons
