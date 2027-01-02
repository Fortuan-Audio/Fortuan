// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: View > Helper Computer… (docs/native-ui/helper.md): a second computer runs heavy plug-ins for this one. Both ends
// are in this window: being a helper, and using one. The work is in engine/plug/apart.h.
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "plugins/plugins.h"
#include "rest/one_place.h"
#include "rest/rest.h"
#include "rest/rest_util.h"
#include "song/engine.h"

namespace fn::rest {

using ui::Button;
using ui::Label;

namespace {
std::vector<std::string> parts(const std::string& s) {
  std::vector<std::string> o;
  for (size_t i = 0; i < s.size();) { const size_t e = std::min(s.find('\n', i), s.size()); if (e > i) o.push_back(s.substr(i, e - i)); i = e + 1; }
  return o;
}
std::string dashed(const std::string& k) { return k.size() == 12 ? k.substr(0, 4) + "-" + k.substr(4, 4) + "-" + k.substr(8) : k; }
View* row(View* to) {
  View* r = to->add<View>();
  r->row().alignItems(1).gap(8);
  return r;
}

std::set<std::string> gHeld;  // makers kept here until asked for again or Fortuan starts again (one_place.h)

// what this computer does, from the settings; "" or why it can't help
std::string apply(AppCore& app) {
  plug::PluginHost* H = plug::PluginHost::current();
  if (!H) return {};
  frame::Prefs& P = app.frame().prefs;
  song::Engine& e = H->engine();
  e.setHelper(P.text("helper.at"), P.text("helper.peer"), onHelper(parts(P.text("helper.files")), gHeld, H->list().plugins));
  const bool on = P.text("helper.on") == "on" && !H->safeMode();
  std::map<std::string, std::string> here;
  if (on) for (const plug::Found& f : H->list().plugins) here[f.uid + "\n" + f.path] = f.path;
  std::string err;
  e.serveHelp(on, P.text("helper.key"), here, err);
  // the spare: the same code and address. A maker whose licence allows one computer at a time is not loaded there
  std::vector<std::string> leave;
  for (const plug::Found& f : H->list().plugins) if (!oneAtATime(f.vendor).empty()) leave.push_back(f.path);
  const bool spare = P.text("spare.on") == "on";
  if (!e.spare(spare, P.text("helper.key"), leave) && err.empty()) err = "Port 4214 is taken: another Fortuan here?";
  e.spareLead(!spare && P.text("spare.keep") == "on" ? P.text("helper.at") : "", P.text("helper.peer"));
  return err;
}

// what the window shows
struct Shown {
  std::vector<std::string> found;  // "name\taddress"; one empty one: looked, none
  std::vector<plug::Loaded> loaded;
};

// draws the window's rows again in the next frame: the button that was clicked is one of them
class Redraw : public View {
 public:
  std::function<void()> run;
  std::string was;  // the spare's state the window shows
  std::function<std::string()> look;  // what changes by itself
  bool asked = false;
  void soon() { asked = true; if (window()) window()->wakeAt(this, window()->now()); }
  void wake(double) override {
    const std::string is = look ? look() : std::string();
    if (asked || is != was) { asked = false; was = is; if (run) run(); }
    if (!is.empty() && window()) window()->wakeAt(this, window()->now() + .5);
  }
};

void fill(AppCore& app, View* to, Redraw* again, std::shared_ptr<Shown> shown) {
  AppCore* ap = &app;
  frame::Prefs& P = app.frame().prefs;
  plug::PluginHost* H = plug::PluginHost::current();
  to->clearChildren();
  if (!H) return;
  const std::string err = apply(app);

  to->add<Label>("This computer helps", 2, Label::Ink, 600);
  View* a = row(to);
  const bool on = P.text("helper.on") == "on";
  a->add<ui::Toggle>(on, [ap, again](bool v) {
    frame::Prefs& P = ap->frame().prefs;
    if (v && P.text("helper.key").empty()) P.set("helper.key", frame::Json(plug::PluginHost::current()->engine().newHelperKey()));
    P.set("helper.on", frame::Json(std::string(v ? "on" : "off")));
    again->soon();
  })->tip = "Another computer with the code can run its plug-ins here";
  a->add<Label>("Run plug-ins for another computer", 2, Label::Ink);  // named for the thing: a tick called "Off" could be read both ways
  if (on) to->add<Label>("Code for other computer: " + dashed(P.text("helper.key")), 2, Label::Accent);
  View* s = row(to);
  const bool spare = P.text("spare.on") == "on";
  s->add<ui::Toggle>(spare, [ap, again](bool v) {
    frame::Prefs& P = ap->frame().prefs;
    if (v && P.text("helper.key").empty()) P.set("helper.key", frame::Json(plug::PluginHost::current()->engine().newHelperKey()));
    P.set("spare.on", frame::Json(std::string(v ? "on" : "off")));
    again->soon();
  })->tip = "Plays other computer's song silently, and is heard when that one stops making sound";
  s->add<Label>("Take over if other computer stops", 2, Label::Ink);
  if (spare) to->add<Label>("Spare, code " + dashed(P.text("helper.key")), 2, Label::Accent);
  if (spare) to->add<Label>(H->engine().spareState() + ". Switch off to work here again.", 1, Label::Mut);
  if (!err.empty()) to->add<Label>(err, 1, Label::Accent);

  to->add<Label>("Use a helper", 2, Label::Ink, 600);
  View* f = row(to);
  auto* at = f->add<ui::TextField>(P.text("helper.at"), "Its address, like 192.168.1.20", 210.f);
  auto* key = f->add<ui::TextField>(dashed(P.text("helper.peer")), "Its code", 170.f);
  at->onChange = [ap](const std::string& v) { ap->frame().prefs.set("helper.at", frame::Json(v)); apply(*ap); };
  key->onChange = [ap](const std::string& v) { ap->frame().prefs.set("helper.peer", frame::Json(v)); apply(*ap); };
  f->add<Button>("Find", [H, again, shown] {
    shown->found = H->engine().findHelpers();
    if (shown->found.empty()) shown->found.push_back("");
    again->soon();
  })->tip = "Looks for computers on this network that help now";
  View* k = row(to);
  k->add<ui::Toggle>(P.text("spare.keep") == "on", [ap, again](bool v) {
    ap->frame().prefs.set("spare.keep", frame::Json(std::string(v ? "on" : "off")));
    again->soon();
  })->tip = "Sends the song, Play, Stop, dials and played notes to that computer's spare";
  k->add<Label>("Keep it as a spare", 2, Label::Ink);
  if (P.text("spare.keep") == "on") {
    const std::string state = H->engine().spareState();
    to->add<Label>(state.empty() ? "Give its address and code" : state, 1, Label::Mut);
  }
  for (const std::string& one : shown->found) {
    if (one.empty()) { to->add<Label>("None found. Is it switched on over there?", 1, Label::Mut); continue; }
    const size_t tab = one.find('\t');
    const std::string name = one.substr(0, tab), ip = one.substr(tab + 1);
    View* r = row(to);
    r->add<Label>(name + "  " + ip, 2)->grow();
    r->add<Button>("Use", [ap, ip, again] {
      ap->frame().prefs.set("helper.at", frame::Json(ip));
      again->soon();
    })->setOn(P.text("helper.at") == ip);
  }

  to->add<Label>("Plug-ins of this song", 2, Label::Ink, 600);
  if (shown->loaded.empty()) to->add<Label>("None loaded", 1, Label::Mut);
  const std::vector<std::string> files = onHelper(parts(P.text("helper.files")), gHeld, H->list().plugins);
  std::set<std::string> seen;
  for (const plug::Loaded& l : shown->loaded) {
    const std::string file = l.path + "|" + l.uid;
    if (l.path.empty() || !seen.insert(file).second) continue;
    const bool there = std::find(files.begin(), files.end(), file) != files.end();
    View* r = row(to);
    r->add<Label>(l.name, 2)->grow().shrink(1);
    r->add<Button>(there ? "On Helper" : "Here", [ap, H, file, there, again] {
      frame::Prefs& P = ap->frame().prefs;
      if (!there && (P.text("helper.at").empty() || P.text("helper.peer").empty())) {
        if (Sheet* s = findSheet("helper")) s->note->setText("Give helper's address and code first");
        return;
      }
      std::string all;
      for (const std::string& x : choose(parts(P.text("helper.files")), file, !there, H->list().plugins)) all += x + "\n";
      if (!there) gHeld.erase(makerOf(file, H->list().plugins));
      P.set("helper.files", frame::Json(all));
      apply(*ap);
      if (H->onReload) H->onReload();  // the song goes to the engine again: it moves over, with its settings
      again->soon();
    })->setOn(there);
  }
  for (const plug::Loaded& l : shown->loaded)
    if (!oneAtATime(l.vendor).empty()) {
      to->add<Label>("Native Instruments moves together: its licence allows one computer at a time", 1, Label::Mut);
      break;
    }
}
}  // namespace

// a plug-in could not run over there and runs here. Of a maker that must stay together, the others come back too
bool helperFellBack(AppCore& app, const std::string& file) {
  plug::PluginHost* H = plug::PluginHost::current();
  if (!H) return false;
  const std::string maker = makerOf(file, H->list().plugins);
  if (maker.empty() || !gHeld.insert(maker).second) return !maker.empty();
  apply(app);
  if (H->onReload) H->onReload();
  return true;
}

void installHelper(AppCore& app, Reg& C) {
  AppCore* ap = &app;
  frame::Prefs& P = app.frame().prefs;
  for (const char* id : {"helper.on", "helper.key", "helper.at", "helper.peer", "helper.files", "spare.on", "spare.keep"}) P.define(id, frame::Json(std::string()));
  apply(app);
  static char owner;
  if (plug::PluginHost* H = plug::PluginHost::current()) H->watch(&owner, [ap] {
    frame::Prefs& P = ap->frame().prefs;  // the list changed: what helps, and a maker's new plug-in joins its others
    if (P.text("helper.on") == "on" || P.text("spare.on") == "on" || !P.text("helper.files").empty()) apply(*ap);
  });

  C("helper.panel", "Helper computer…", "View", "second computer helper spare backup redundant take over heavy plug-ins vst farm network cable offload processor", [ap] {
    Sheet* sh = openSheet(*ap, "helper", std::make_unique<Sheet>("Helper computer", 520));
    sh->note->setText("Same Fortuan and same plug-ins on both. Use a cable. Not encrypted: network you trust.");
    View* rows = sh->body->add<View>();
    rows->gap(8);
    Redraw* again = sh->body->add<Redraw>();
    auto shown = std::make_shared<Shown>();
    again->run = [ap, rows, again, shown] { fill(*ap, rows, again, shown); };
    fill(*ap, rows, again, shown);
    again->look = [] { plug::PluginHost* H = plug::PluginHost::current(); return H ? H->engine().spareState() : std::string(); };
    again->soon();
    if (plug::PluginHost* H = plug::PluginHost::current())
      H->loaded([ap, shown](std::vector<plug::Loaded> l, std::string) {
        shown->loaded = std::move(l);
        if (Sheet* s = findSheet("helper")) if (s->body && s->body->children().size() == 2) static_cast<Redraw*>(s->body->children()[1].get())->soon();
      });
  });
}

}  // namespace fn::rest
