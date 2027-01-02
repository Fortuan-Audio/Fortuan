// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: "what is different here" for somebody who knows another program (coming.h).
#include "lessons/coming.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "core/app_core.h"
#include "core/ui/win_tab.h"
#include "ease/key_sets.h"
#include "frame/frame.h"
#include "lessons/runner.h"
#include "yoga/Yoga.h"

namespace fn::lessons {

namespace {
using namespace fn::ui;

struct Program {
  const char* id;    // as in keys.set
  const char* open;  // the command that opens its projects; "" = none
  std::vector<std::pair<const char*, const char*>> words;  // their word, ours
};
const std::vector<Program>& programs() {
  static const std::vector<Program> P = {
      {"live", "file.importAbleton", {{"Set", "Song"}, {"Arrangement View", "Arrangement"}, {"Device View", "Devices"}, {"Warping", "Warp"}}},
      {"fl", "file.importFlStudio", {{"Playlist", "Arrangement"}, {"Pattern", "Clip, on one track"}, {"Channel", "Track"}, {"Plugin", "Device"}}},
      {"logic", "file.importLogic", {{"Project", "Song"}, {"Region", "Clip"}, {"Channel Strip", "Mixer strip"}, {"Plug-in", "Device"}}},
      {"cubase", "file.importCubase", {{"Project", "Song"}, {"Part or Event", "Clip"}, {"MixConsole", "Mixer"}, {"Insert", "Device"}}},
      {"protools", "file.importProTools", {{"Session", "Song"}, {"Edit window", "Arrangement"}, {"Mix window", "Mixer"}, {"Insert", "Device"}}},
      {"bitwig", "file.importBitwig", {{"Project", "Song"}, {"Arranger", "Arrangement"}, {"Device Panel", "Devices"}}},
      {"studioone", "file.importStudioOne", {{"Event", "Clip"}, {"Console", "Mixer"}, {"Insert", "Device"}}},
      {"reaper", "file.importReaper", {{"Project", "Song"}, {"Item", "Clip"}, {"FX Chain", "Devices"}}},
      {"reason", "", {{"Rack", "Devices"}, {"Sequencer", "Arrangement"}}},
  };
  return P;
}

class ComingWin : public Box {
 public:
  explicit ComingWin(AppCore& a) : Box(Box::Panel2, kWindowCorner, true), app(a) {
    padding(12).gap(6);
    outset = 14;
    winId = "help.coming";
    addFloatPill(this, "Coming from another program");
    // the one the keys or the mixer were taken from, else the first
    frame::Prefs& P = a.frame().prefs;
    for (const std::string& had : {P.text("keys.set"), P.text("mixer.like")})
      for (size_t i = 0; i < programs().size(); ++i)
        if (fAt < 0 && had == programs()[i].id) fAt = (int)i;
    fAt = std::max(fAt, 0);
    fList = add<ScrollView>();
    fList->width(400).height(std::clamp(a.ui().size().height() - 190, 160.f, 540.f));
    fill();
  }
  std::string describe() const override { return "Coming from another program"; }
  bool key(const KeyEvent& e) override {
    if (e.key != Key::Escape) return false;
    window()->closeLayer(this);
    return true;
  }
  void wake(double) override {  // not inside the press of a button that is taken away
    fill();
    relayout();
    invalidate();
  }

 private:
  void again() { wakeAt(window()->now()); }
  void line(View* to, const std::string& left, const std::string& right) {
    View* r = to->add<View>();
    r->row().gap(8).padding(1, 8);
    Label* a = r->add<Label>(left, 2, Label::Lab);
    a->width(170);
    a->shrink(0);
    Label* b = r->add<Label>(right, 2, Label::Ink);
    b->lines(2);
    b->grow();
    b->shrink(1);
  }
  void fill() {
    View* L = fList->content();
    L->clearChildren();
    YGNodeStyleSetPadding(L->node(), YGEdgeRight, 10);  // the scroll bar's own room
    const Program& p = programs()[(size_t)fAt];
    const std::string name = ease::keySetName(p.id);
    View* chips = L->add<View>();
    chips->row().gap(4).wrap().padding(0, 4);
    for (size_t i = 0; i < programs().size(); ++i) {
      Button* b = chips->add<Button>(ease::keySetName(programs()[i].id));
      b->menuMark = b->glows = false;
      b->setOn((int)i == fAt);
      b->onClick = [this, i] { fAt = (int)i; again(); };
    }
    auto head = [&](const std::string& t) { L->add<Label>(t, 1, Label::Mut, 600)->padding(8, 8); };
    head("Same thing, other name");
    for (auto& [theirs, ours] : p.words) line(L, theirs, ours);
    head("Keys now");
    auto& C = app.frame().cmds;
    for (const char* id : {"transport.play", "transport.record", "transport.loop", "view.mixer", "view.devices", "view.browser", "view.pianoRoll",
                           "track.newInstrument", "track.newAudio", "clip.split", "clip.duplicate", "edit.undo", "file.export"}) {
      const frame::CommandDef* d = C.find(id);
      if (!d) continue;
      const std::string k = C.keyText(id);
      line(L, d->title, k.empty() ? "No key" : k);
    }
    const bool theirKeys = app.frame().prefs.text("keys.set") == p.id;
    Button* keys = L->add<Button>(theirKeys ? std::string("Back to Fortuan keys") : "Use " + name + " keys");
    keys->menuMark = keys->glows = false;
    keys->tip = "Keys you set yourself stay. Also in Settings, Shortcuts";
    keys->onClick = [this, theirKeys, id = std::string(p.id)] {
      app.frame().prefs.set("keys.set", frame::Json(theirKeys ? std::string("fortuan") : id));
      again();
    };
    if (*p.open && C.find(p.open)) {
      head("Your old work");
      Button* o = L->add<Button>("Open " + name + " project…");
      o->menuMark = o->glows = false;
      o->onClick = [this, id = std::string(p.open)] { app.frame().cmds.run(id); };
    }
  }
  AppCore& app;
  ScrollView* fList;
  int fAt = -1;
};
}  // namespace

void openComing(AppCore& app) {
  ui::Window& W = app.ui();
  for (ui::View* l : W.layers()) if (l->winId == "help.coming") { W.closeLayer(l); break; }
  W.openLayer(std::make_unique<ComingWin>(app), {std::max(10.f, W.size().width() / 2 - 212), 86}, false, true);
}

}  // namespace fn::lessons
