// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: View > Helper Computer… (docs/native-ui/helper.md): a second computer runs heavy plug-ins for this one. Both ends
// are in this window: being a helper, and using one. The work is in engine/plug/apart.h.
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "arrange/arrange.h"
#include "devices/plug_marks.h"
#include "devices/song_link.h"
#include "plugins/plugins.h"
#include "rest/analysis.h"
#include "rest/helper_plan.h"
#include "rest/one_place.h"
#include "rest/rest.h"
#include "rest/rest_util.h"
#include "rest/standby.h"
#include "song/engine.h"
#include "song/song.h"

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

std::set<std::string> gTogether;  // makers of which the open song sends one to the helper: all of theirs go
int gAgain = 0;                   // goes up when those that came back here should try the helper once more

// the helper, as it answered last
struct Asked {
  Abilities is;
  std::string why;     // why it did not answer
  std::string who;     // address and code it was asked at
  bool asking = false;
  int no = 0;          // a late answer about another address counts no more
};
Asked gAsked;

bool helperSet(frame::Prefs& P) { return !P.text("helper.at").empty() && fullCode(P.text("helper.peer")); }

// the plug-ins that run over there, as the engine is told
void useHelper(AppCore& app) {
  plug::PluginHost* H = plug::PluginHost::current();
  if (!H) return;
  frame::Prefs& P = app.frame().prefs;
  std::vector<std::string> files = onHelper(parts(P.text("helper.files")), gHeld, H->list().plugins);
  for (const plug::Found& f : H->list().plugins)  // chosen by track: also where no track is known, as in the browser's preview
    if (const std::string m = oneAtATime(f.vendor); !m.empty() && gTogether.count(m) && !gHeld.count(m)) files.push_back(f.path + "|" + f.uid);
  H->engine().setHelper(P.text("helper.at"), P.text("helper.peer"), files, gAgain);
}

// does the helper lack this one, as far as it is known
bool lacking(const plug::Found& f) { return gAsked.is.ok && (!gAsked.is.same || !hasPlugin(gAsked.is.plugins, f.path, f.uid)); }

// does a plug-in of this song run on the helper now (Song::plugAway). asked: its track is sent there
bool awayNow(AppCore& app, const song::Song& s, const std::string& path, const std::string& uid, bool asked) {
  plug::PluginHost* H = plug::PluginHost::current();
  if (!H || !helperSet(app.frame().prefs)) return false;
  const auto& list = H->list().plugins;
  const plug::Found* f = hasPlugin(list, path, uid);
  if (!f || f->ara || lacking(*f)) return false;  // ARA reads the song's audio here
  const std::vector<std::string> chosen = parts(app.frame().prefs.text("helper.files"));
  const std::string maker = oneAtATime(f->vendor);
  if (maker.empty()) return asked || std::find(chosen.begin(), chosen.end(), f->path + "|" + f->uid) != chosen.end();
  // all of theirs in this song there, or none
  bool any = false, can = !gHeld.count(maker);
  for (const std::string& c : chosen) any = any || makerOf(c, list) == maker;
  for (const song::Song::PlugAt& p : s.plugList())
    if (const plug::Found* g = hasPlugin(list, p.path, p.uid); g && oneAtATime(g->vendor) == maker) {
      any = any || s.toHelper(p.track);
      can = can && !lacking(*g) && !g->ara;
    }
  if ((any && can) != (gTogether.count(maker) > 0)) {
    if (any && can) gTogether.insert(maker); else gTogether.erase(maker);
    useHelper(app);
  }
  return any && can;
}

// what this computer does, from the settings; "" or why it can't help
std::string apply(AppCore& app) {
  plug::PluginHost* H = plug::PluginHost::current();
  if (!H) return {};
  frame::Prefs& P = app.frame().prefs;
  song::Engine& e = H->engine();
  useHelper(app);
  const bool on = P.text("helper.on") == "on" && !H->safeMode();
  std::map<std::string, std::string> here;
  if (on) for (const plug::Found& f : H->list().plugins) here[f.uid + "\n" + f.path] = f.path;
  std::string err;
  const auto& I = app.frame().info;
  e.serveHelp(on, P.text("helper.key"), here, err,
              on ? abilitiesText(I.product.empty() ? I.version : I.product, I.platform, (int)std::thread::hardware_concurrency(), H->list().plugins) : std::string());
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

void redraw() {  // the window, when it is open: its rows, and the one that draws them again
  if (Sheet* s = findSheet("helper")) if (s->body && s->body->children().size() == 2) static_cast<Redraw*>(s->body->children()[1].get())->soon();
}

// asks the helper what it can do; the answer comes later, and never to another question
void ask(AppCore& app) {
  plug::PluginHost* H = plug::PluginHost::current();
  const int no = ++gAsked.no;
  const std::string who = app.frame().prefs.text("helper.at") + "\n" + app.frame().prefs.text("helper.peer");
  if (who != std::exchange(gAsked.who, who)) gAsked.is = {};  // the same one: what it said counts until it answers again
  gAsked.why.clear();
  gAsked.asking = false;
  if (!H || !helperSet(app.frame().prefs)) return;
  const auto f = H->engine().askHelper();
  if (!f) return;
  gAsked.asking = true;
  background(app, [f, no, at = app.frame().prefs.text("helper.at"), key = app.frame().prefs.text("helper.peer")]() -> std::function<void()> {
    bool same = false;
    std::string err;
    const std::string text = f(at, key, same, err);
    return [no, same, err, is = readAbilities(text, same)] {
      if (no != gAsked.no) return;
      gAsked.asking = false;
      gAsked.is = is;
      gAsked.why = is.ok ? "" : err.empty() ? "The helper's answer can't be read" : err;
      redraw();
    };
  });
}

// the song's tracks with plug-ins
std::vector<HelperTrack> tracksOf(AppCore& app) {
  std::vector<HelperTrack> out;
  const song::Song* s = songOf(app);
  plug::PluginHost* H = plug::PluginHost::current();
  if (!s || !H) return out;
  const std::vector<std::string> chosen = parts(app.frame().prefs.text("helper.files"));
  for (const song::Song::PlugAt& p : s->plugList()) {
    auto it = std::find_if(out.begin(), out.end(), [&](const HelperTrack& t) { return t.id == p.track; });
    if (it == out.end()) {
      HelperTrack t;
      t.id = p.track;
      const int i = s->trackIndex(p.track);
      t.name = i >= 0 ? s->tracks[(size_t)i].name : "Master";
      t.there = s->toHelper(p.track);
      t.byHand = app.arrangement()->armed(p.track);
      t.recorded = s->standbyHas(p.track);
      it = out.insert(out.end(), std::move(t));
    }
    plug::Found f;
    if (const plug::Found* g = hasPlugin(H->list().plugins, p.path, p.uid)) f = *g;
    else { f.path = p.path; f.uid = p.uid; f.name = p.name; }
    it->there = it->there || std::find(chosen.begin(), chosen.end(), f.path + "|" + f.uid) != chosen.end();
    it->plugs.push_back(f);
    const ui::DeviceLoad l = app.loadOf(p.track, p.id);
    if (l.state != ui::DeviceLoad::Unknown && l.state != ui::DeviceLoad::Stopped) it->pct = std::max(it->pct, 0.) + l.pct;
  }
  return out;
}

// one track goes to the helper or comes back, and with a plug-in of a maker that must stay together all its tracks
void sendTrack(AppCore& app, const std::string& id, bool on) {
  song::Song* s = songOf(app);
  plug::PluginHost* H = plug::PluginHost::current();
  if (!s || !H) return;
  const auto& list = H->list().plugins;
  frame::Prefs& P = app.frame().prefs;
  std::vector<std::string> chosen = parts(P.text("helper.files"));
  std::set<std::string> makers, tracks = {id};
  const auto all = s->plugList();
  for (const auto& p : all)
    if (const plug::Found* f = hasPlugin(list, p.path, p.uid); f && p.track == id) {
      if (const std::string m = oneAtATime(f->vendor); !m.empty()) makers.insert(m);
      if (!on) chosen = choose(chosen, f->path + "|" + f->uid, false, list);
    }
  for (const auto& p : all)
    if (const plug::Found* f = hasPlugin(list, p.path, p.uid); f && makers.count(oneAtATime(f->vendor))) tracks.insert(p.track);
  if (on) for (const std::string& m : makers) gHeld.erase(m);
  for (const std::string& t : tracks) s->setToHelper(t, on);
  std::string files;
  for (const std::string& x : chosen) files += x + "\n";
  if (files != P.text("helper.files")) P.set("helper.files", frame::Json(files));
}

// the song goes to the engine again: what moves, moves with its settings
void moved(AppCore& app) {
  apply(app);
  if (song::Song* s = songOf(app)) s->readStandby();
  if (plug::PluginHost* H = plug::PluginHost::current(); H && H->onReload) H->onReload();
  if (app.standby()) app.standby()->look();  // a recording that can take over is made when the song stands
}

void readLoaded(std::shared_ptr<Shown> shown) {
  if (plug::PluginHost* H = plug::PluginHost::current())
    H->loaded([shown](std::vector<plug::Loaded> l, std::string) { shown->loaded = std::move(l); redraw(); });
}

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
  a->add<Label>(on ? "Code for other computer: " + dashed(P.text("helper.key")) : "Off", 2, Label::Ink);
  View* s = row(to);
  const bool spare = P.text("spare.on") == "on";
  s->add<ui::Toggle>(spare, [ap, again](bool v) {
    frame::Prefs& P = ap->frame().prefs;
    if (v && P.text("helper.key").empty()) P.set("helper.key", frame::Json(plug::PluginHost::current()->engine().newHelperKey()));
    P.set("spare.on", frame::Json(std::string(v ? "on" : "off")));
    again->soon();
  })->tip = "Plays other computer's song silently, and is heard when that one stops making sound";
  s->add<Label>(spare ? "Spare, code " + dashed(P.text("helper.key")) : "Take over if other computer stops", 2, Label::Ink);
  if (spare) to->add<Label>(H->engine().spareState() + ". Switch off to work here again.", 1, Label::Mut);
  if (!err.empty()) to->add<Label>(err, 1, Label::Accent);

  to->add<Label>("Use a helper", 2, Label::Ink, 600);
  View* f = row(to);
  auto* at = f->add<ui::TextField>(P.text("helper.at"), "Its address, like 192.168.1.20", 210.f);
  auto* key = f->add<ui::TextField>(dashed(P.text("helper.peer")), "Its code", 170.f);
  auto typed = [ap](const char* id) {
    return [ap, id](const std::string& v) {
      if (ap->frame().prefs.text(id) == v) return;
      ap->frame().prefs.set(id, frame::Json(v));
      apply(*ap);
      ask(*ap);
    };
  };
  at->onChange = typed("helper.at");
  key->onChange = typed("helper.peer");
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
      ask(*ap);
      again->soon();
    })->setOn(P.text("helper.at") == ip);
  }

  const Abilities& there = gAsked.is;
  std::vector<plug::Found> wanted;
  const std::vector<HelperTrack> tracks = tracksOf(app);
  for (const HelperTrack& t : tracks) for (const plug::Found& p : t.plugs) if (!p.ara) wanted.push_back(p);
  if (gAsked.asking) to->add<Label>("Asking helper...", 1, Label::Mut);
  else if (!gAsked.why.empty()) {
    View* r = row(to);
    r->add<Label>(static_cast<char>(std::toupper(static_cast<unsigned char>(gAsked.why[0]))) + gAsked.why.substr(1), 1, Label::Accent)->grow().shrink(1);
    r->add<Button>("Ask again", [ap, again] { ask(*ap); again->soon(); });
  } else if (there.ok) {
    std::string t = systemName(there.platform) + ", " + std::to_string(there.cores) + " cores, Fortuan " + there.version;
    if (!there.same) t += ". Needs same version as here";
    Label* l = to->add<Label>(t, 1, there.same ? Label::Mut : Label::Accent);
    std::string tip;
    int n = 0;
    for (const Lack& k : lacks(H->list().plugins, there)) if (k.there.empty() && ++n <= 20) tip += (tip.empty() ? "" : "\n") + k.name;
    l->tip = n ? std::to_string(n) + " plug-ins of this computer are not there:\n" + tip + (n > 20 ? "\n..." : "") : "It has every plug-in of this computer";
  }

  // what the song needs and the helper has not, before a track goes
  if (there.ok && there.same)
    for (const Lack& k : lacks(wanted, there)) {
      View* r = row(to);
      r->add<Label>(k.there.empty() ? "Not on helper: " + k.name : k.name + ": " + k.here + " here, " + k.there + " there", 1, k.there.empty() ? Label::Accent : Label::Mut)->grow().shrink(1);
      if (const std::string site = dev::plugMakerOf(k.vendor, k.name).site; k.there.empty() && !site.empty())
        r->add<Button>("Get", [ap, site] { ap->host().openUrl("https://" + site); })->tip = "Opens " + site;
    }

  to->add<Label>("Tracks with plug-ins", 2, Label::Ink, 600);
  if (tracks.empty()) { to->add<Label>("None in this song", 1, Label::Mut); return; }
  // why a track can't go now; "" = it can
  auto no = [ap, H]() -> std::string {
    if (!helperSet(ap->frame().prefs)) return "Give helper's address and code first";
    if (gAsked.asking) return "Asking helper. Try again in a moment";
    if (!gAsked.is.ok) return "Helper does not answer. Is it switched on over there?";
    if (!gAsked.is.same) return "Helper needs same Fortuan version as this computer";
    return H->safeMode() ? "Plug-ins are off in safe mode" : "";
  };
  auto say = [](const std::string& t) { if (Sheet* s = findSheet("helper")) s->note->setText(t); };
  View* b = row(to);
  b->add<Button>("Heavy ones to helper", [ap, no, say, again, shown] {
    if (const std::string w = no(); !w.empty()) return say(w);
    const std::vector<HelperTrack> now = tracksOf(*ap);
    const std::vector<std::string> go = worthSending(now, gAsked.is);
    if (go.empty())
      return say(std::any_of(now.begin(), now.end(), [](const HelperTrack& t) { return t.pct >= 0; }) ? "No heavy track can go now" : "Play the song first: that measures its plug-ins");
    for (const std::string& id : go) sendTrack(*ap, id, true);
    moved(*ap);
    readLoaded(shown);
    say(std::to_string(go.size()) + (go.size() == 1 ? " track" : " tracks") + " on helper");
    again->soon();
  })->tip = "Tracks that need " + std::to_string((int)kHeavyTrack) + "% of a core or more. Armed tracks stay here";
  b->add<Button>("All here", [ap, again, shown, say] {
    for (const HelperTrack& t : tracksOf(*ap)) if (t.there) sendTrack(*ap, t.id, false);
    moved(*ap);
    readLoaded(shown);
    say("All plug-ins run here");
    again->soon();
  });
  bool home = !gHeld.empty();
  for (const plug::Loaded& l : shown->loaded) home = home || l.home;
  if (home) b->add<Button>("Back to helper", [ap, again, shown] {
    helperAgain(*ap);
    readLoaded(shown);
    again->soon();
  })->tip = "Its plug-ins run here because helper was gone";

  auto* list = to->add<ui::ScrollView>();
  list->height(std::min(216.f, 36.f * (float)tracks.size()));
  bool together = false;
  for (const HelperTrack& t : tracks) {
    View* r = list->content()->add<View>();
    r->row().alignItems(1).gap(8);
    r->height(36);
    std::string names;
    for (const plug::Found& p : t.plugs) { names += (names.empty() ? "" : ", ") + p.name; together = together || !oneAtATime(p.vendor).empty(); }
    Label* l = r->add<Label>(t.name + ": " + names, 2);
    l->oneLine();
    l->grow().shrink(1);
    l->tip = names;
    std::string more = t.pct >= 0 ? std::to_string((int)std::lround(t.pct)) + "%" : "";
    if (t.byHand) more += (more.empty() ? "" : ", ") + std::string("armed");
    if (t.there && t.recorded) more += (more.empty() ? "" : ", ") + std::string("recording ready");
    if (!more.empty()) {
      Label* m = r->add<Label>(more, 1, Label::Mut);
      m->shrink(0);
      m->tip = t.there && t.recorded ? "Its recording plays on at once if helper stops" : "CPU of its plug-ins, of one core";
    }
    Button* go = r->add<Button>(t.there ? "On helper" : "Here", [ap, t, no, say, again, shown] {
      if (!t.there) {
        if (const std::string w = no(); !w.empty()) return say(w);
        const int n = runnable(t, gAsked.is);
        if (!n) return say("None of its plug-ins can run on helper");
        if (n < (int)t.plugs.size()) say("Those not on helper stay here");
      }
      sendTrack(*ap, t.id, !t.there);
      moved(*ap);
      readLoaded(shown);
      again->soon();
    });
    go->setOn(t.there);
    go->shrink(0);
  }
  if (together) to->add<Label>("Native Instruments moves together: its licence allows one computer at a time", 1, Label::Mut);
}
}  // namespace

void helperAgain(AppCore& app) {
  gHeld.clear();
  ++gAgain;
  ask(app);
  moved(app);
}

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
  song::Song::plugAway = [ap](const song::Song& s, const std::string& path, const std::string& uid, bool asked) { return awayNow(*ap, s, path, uid, asked); };
  gAsked = {};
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
    ask(*ap);
    again->soon();
    readLoaded(shown);
  });
}

}  // namespace fn::rest
