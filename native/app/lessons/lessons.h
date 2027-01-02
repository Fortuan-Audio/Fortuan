// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Tutorials (they began as the page's lessons, LM_LESSONS). Short courses on the open song. Each step checks the
// song while you work (every 0.15 s on the window's frame clock, no timer of its own) and shows a live line with what it looks at.
// A box stands beside the thing the step is about, with a ring and the result in green; a hand can show it ("Show me": done, then
// put back) or do it ("Do it for me", one undo step). Ilja's picks of 26 Dec 2026: docs/native-ui/tutorials.md. Progress is kept
// in the settings (lessons.progress). Commands: help.menu (the ? menu), help.lessons (the list), lm.<id> (start one).
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace fn {
class AppCore;
}

namespace fn::lessons {

struct StepDef {
  const char* check;   // the check / live line / fix key
  const char* title;
  const char* body;    // one line: how. {file.export} = that command's key
  bool fix = true;     // has "Show me" and "Do it for me"
  bool mustAct = false;  // already true at the start does not count: the step wants a change
  double rest = .9;      // seconds its tick is seen (and the result heard) before the box goes on to the next action
};

// Few steps, each with its actions (Ilja, 27 Dec 2026: start and stop are one step). A step is what you learn and one stop in the
// list at the side of the box; an action is one StepDef, with its own check, place and hand. The box goes from one action to the
// next by itself, from step to step by the arrows. The runner counts actions: LessonDef::steps is all of them in a row
struct PartDef {
  const char* title;
  const char* icon;  // a name for ui::glyphNamed
  std::vector<StepDef> acts;
  int from = 0, end = 0;  // its actions in LessonDef::steps: [from, end)
};

struct LessonDef {
  const char* id;  // "lm.rollingBass"
  const char* title;
  int minutes;
  const char* goal;  // what for: one of goals()
  std::vector<PartDef> parts;  // the steps
  std::vector<StepDef> steps;  // their actions, all in a row
  LessonDef(const char* i, const char* t, int m, const char* g, std::vector<PartDef> p) : id(i), title(t), minutes(m), goal(g), parts(std::move(p)) {
    for (auto& q : parts) {
      q.from = (int)steps.size();
      steps.insert(steps.end(), q.acts.begin(), q.acts.end());
      q.end = (int)steps.size();
    }
  }
  int partAt(int action) const { for (size_t k = 0; k < parts.size(); ++k) if (action < parts[k].end) return (int)k; return (int)parts.size() - 1; }
};

const std::vector<LessonDef>& all();
const std::vector<const char*>& goals();         // the headings of the list, in their order
std::vector<const LessonDef*> ordered();         // all, as the list shows them
const LessonDef* find(const std::string& id);
const LessonDef* nextOf(const std::string& id);  // what to go on with; null = all are done

// the runner (one per app); tests drive it through these
class Runner;
Runner* install(AppCore& app);
Runner* runner();
extern bool quick;       // tests: the hand does everything at once
extern bool goesOn;      // from one action of a step to the next by itself (tests that look at every action turn it off)

bool start(const std::string& id, int at = 0);
void close();            // the X: asks first when tracks were added
void end();              // at once
bool running();
bool atEnd();            // the last step is done: the box shows the end
void keep(bool yes);     // there: the tracks it added stay, or go (one undo step)
std::string current();   // tutorial id ("" = none)
int stepIndex();         // the action it is at
int partIndex();         // the step it is at
bool stepOk();           // the current action's check passed
std::string liveLine();  // the current step's live line
bool doIt();             // "Do it for me" for the current step
bool showMe();           // "Show me"
bool handBusy();         // the hand is at it
void next();             // the next action
void back();
void jump(int action);
void lookAt(int action); // a click on it: one that is done stays, to be seen again
void toPart(int part);   // that step: its first action that is not done yet
void nextPart();         // the arrows. Past the last step: the end
void backPart();
void tick();             // one check pass now (the box does it every 0.15 s)
int progress(const std::string& id);  // actions done (steps.size() = done)
int resumeAt(const std::string& id);  // where to go on: the first action of the step it was in (0 when it is done)
int doneCount();
// more than one way to explain, "Still lost" and "Try alone" (help_ways.cpp; the first rounds, path.h)
enum LostAt { LostNone, LostAsk, LostFind, LostHear, LostWord, LostView, LostChat };  // LostChat: ask in the chat
int way();                  // Way (help_ways.h): how the step is explained
void setWay(int way);
void lost(LostAt what);     // "Still lost": LostAsk = which way
LostAt lostAt();
std::string lostSays();
void lostFix();             // the answer's button
bool alone();               // help is hidden
void tryAlone();            // at the end: once more, without help
void wantHelp();            // alone: help for this action
int helped();               // how often help was wanted in the try
bool faded();               // done twice before: no marks until they wait or ask (path.h)

void notePeak(double dbfs);           // a master peak reading (the arrangement's meters feed it)

// help_menu.cpp
void openHelpMenu(AppCore& app);      // under the ? button: search, Point at things, Tutorials, Keys, What is new
void openList(AppCore& app);          // Tutorials by goal, and the short films

}  // namespace fn::lessons
