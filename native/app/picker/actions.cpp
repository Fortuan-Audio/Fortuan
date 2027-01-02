// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "picker/actions.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include "arrange/snap.h"
#include "arrange/swatches.h"
#include "ctl/model.h"
#include "devices/catalog.h"
#include "picker/layer.h"
#include "song/song.h"

namespace fn::picker {
using ui::Family;
using Tool = ui::ArrangeScreen::Tool;
using NT = ui::PianoRoll::Tool;

namespace {
bool starts(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
std::string after(const std::string& s) { const size_t c = s.find(':'); return c == std::string::npos ? "" : s.substr(c + 1); }
Draw glyph(const std::string& name) {
  const ui::Glyph g = ui::glyphNamed(name);
  if (!g) return {};
  return [g](SkCanvas* c, const SkRect& r, SkColor col) { ui::drawGlyph(c, g, {r.centerX(), r.centerY()}, col, r.width()); };
}
Draw trackIcon(const song::Track& t) {  // only what the picture asks for: a track holds all its clips
  auto k = std::make_shared<song::Track>();
  k->name = t.name;
  k->kind = t.kind;
  k->group = t.group;
  k->bus = t.bus;
  return [k](SkCanvas* c, const SkRect& r, SkColor col) {
    SkAutoCanvasRestore back(c, true);
    const float z = r.width() / 20;  // drawn for 20 points
    c->translate(r.centerX(), r.centerY());
    c->scale(z, z);
    ui::drawTrackIcon(c, *k, SkRect::MakeLTRB(-10, -10, 10, 10), col, 1.4f / std::max(z, 0.5f));
  };
}
const ui::ToolInfo* toolOf(const std::string& id) {
  if (starts(id, "tool:")) for (auto& t : ui::arrangeTools()) if (t.tool != Tool::Menu && after(id) == t.id) return &t;
  return nullptr;
}
struct Smart { const char *id, *name, *glyph; Family family; char sign; };
constexpr Smart kSmart[] = {{"smart:solo", "Solo", "phones", Family::Sound, 'S'},     {"smart:mute", "Mute", "mute", Family::Sound, 'M'},
                            {"smart:arm", "Record arm", "record", Family::Danger, 'R'}, {"smart:track", "Select track", "tracks", Family::View, 0},
                            {"smart:part", "Go to part", "pin", Family::Time, 0},      {"smart:snap", "Snap", "grid", Family::Time, 0},
                            {"smart:color", "Track colour", "drop", Family::View, 0},  {"smart:last", "Last tool", "swap", Family::Plain, 0}};
const Smart* smartOf(const std::string& id) {
  for (auto& s : kSmart) if (id == s.id) return &s;
  return nullptr;
}
// pictures everybody reads without a word
bool plainPicture(const std::string& id) {
  static const char* const v[] = {"tool:pointer", "tool:pencil", "tool:scissors", "tool:eraser", "cmd:transport.play", "cmd:transport.stop", "cmd:transport.record",
                                  "cmd:transport.loop", "cmd:edit.undo", "cmd:edit.redo", "cmd:edit.delete", "cmd:edit.copy", "cmd:edit.cut", "cmd:project.save", "smart:solo", "smart:arm",
                                  "cmd:transport.metronome"};
  return std::any_of(std::begin(v), std::end(v), [&](const char* s) { return id == s; });
}
// the lamps of the track headers
constexpr SkColor kMuteLit = 0xffe0a03b, kArmLit = 0xffd8404a;  // colour: the same as in the headers (arrange/arrange_edit.cpp)
SkColor litOf(char sign) { return sign == 'S' ? ui::kSoloBlue : sign == 'M' ? kMuteLit : sign == 'R' ? kArmLit : 0; }
bool canArm(const song::Track& t) { return !t.group && !t.bus; }
bool pressed(const std::string& id) { return starts(id, "bar:") || starts(id, "spot:") || starts(id, "ui:"); }  // no command: the button itself
double setTo(const std::string& how) { return std::clamp(std::atof(how.c_str() + 4), 0.0, 1.0); }  // of "set:0.62"
bool automated(const song::Song& s, const std::string& pid) {
  const auto lane = s.pauto.find(pid);
  return lane != s.pauto.end() && !lane->second.empty() && !s.laneOff(pid);
}
constexpr float kPull = 180, kStep = 10;  // points: a whole knob; one step of what goes by steps
}  // namespace

Actions::Actions(App a) : A(std::move(a)), fDeck([this] {
  decks::Actions::App d = A.deck;
  d.notes = [this] { return fNotes; };
  return d;
}()) {}

bool Actions::flagOf(const std::string& id, Flag& f) {
  if (id == "smart:solo") f = Flag::Solo;
  else if (id == "smart:mute") f = Flag::Mute;
  else if (id == "smart:arm") f = Flag::Arm;
  else return false;
  return true;
}

int Actions::selected() const {
  const song::Song* S = song();
  const int t = A.deck.arr->selTrack;
  return S && t >= 0 && t < (int)S->tracks.size() ? t : -1;
}
int Actions::trackFor(const Slot& s) const {
  if (s.how == "selected") return selected();
  if (s.how == "here") return fHere.empty() || !song() ? -1 : song()->trackIndex(fHere);
  return starts(s.how, "this:") && song() ? song()->trackIndex(after(s.how)) : -1;
}

void Actions::noteTool() {
  std::string now;
  if (!fNotes) now = ui::toolInfo(A.deck.arr->tool).id;
  else for (const ui::ToolInfo& t : ui::arrangeTools()) if (NT n; now.empty() && ui::sameNoteTool(t.tool, n) && n == A.deck.arr->pianoRoll()->tool) now = t.id;
  if (now.empty() || now == fNow[fNotes]) return;
  fLast[fNotes] = fNow[fNotes];
  fNow[fNotes] = now;
}
Slot Actions::handTool() const { return {fNow[fNotes].empty() ? "" : "tool:" + fNow[fNotes], "", "", ""}; }
Slot Actions::lastTool() const { return {fLast[fNotes].empty() ? "" : "tool:" + fLast[fNotes], "", "", ""}; }

bool Actions::atOnce(const Slot& s) const {
  Flag f;
  const int t = s.how == "here" && flagOf(s.id, f) ? trackFor(s) : -1;
  return t >= 0 && (f != Flag::Arm || canArm(song()->tracks[(size_t)t]));
}

Kind Actions::kind(const Slot& s) const {
  if (s.empty()) return Kind::None;
  if (isSteps(s.id)) return stepsOf(s.id).empty() ? Kind::None : Kind::Do;
  if (starts(s.id, "picker:")) return Kind::Other;
  if (starts(s.id, "turn:") || starts(s.id, "knob:") || starts(s.id, "dial:")) return s.how == "reset" || starts(s.how, "set:") ? Kind::Do : Kind::Slide;
  if (starts(s.id, "cmd:")) return s.how == "held" ? Kind::Held : Kind::Do;
  if (Flag f; flagOf(s.id, f)) return s.how.empty() || s.how == "choose" || s.how == "here" ? Kind::More : Kind::Do;
  if (s.id == "smart:color") return Kind::More;
  if (s.id == "smart:track" || s.id == "smart:part" || s.id == "smart:snap") return s.how == "next" ? Kind::Do : Kind::More;
  return Kind::Do;
}

std::string Actions::knob(const Slot& s) const {
  if (starts(s.id, "knob:")) return after(s.id);
  const std::string t = after(s.id);
  if (starts(s.id, "dial:")) { const size_t i = (size_t)(std::atoi(t.c_str()) - 1); return i < fDials.size() ? fDials[i] : ""; }
  if (t == "master") return "ms";
  if (starts(t, "dev") && A.deck.follow) return A.deck.follow->resolve("@dev:" + std::to_string(std::atoi(t.c_str() + 3) - 1));
  const int k = selected();
  if (k < 0) return {};
  const std::string id = song()->tracks[(size_t)k].id;
  if (t == "vol") return "hd:" + id;
  if (t == "pan") return "hp:" + id;
  if (starts(t, "send")) {
    const auto r = A.deck.model->returns();
    const size_t q = (size_t)(std::atoi(t.c_str() + 4) - 1);
    if (q < r.size()) return "t:" + id + ":sd-" + r[q].first;
  }
  return {};
}

Face Actions::face(const Slot& s) {
  Face f;
  if (s.empty()) return f;
  const song::Song* S = song();
  auto smart = [&](const Smart& k) {
    f.text = k.name;
    f.icon = glyph(k.glyph);
    f.family = k.family;
    f.lit = litOf(k.sign);
    f.dim = !S;
  };
  if (const Smart* k = smartOf(s.id)) {
    smart(*k);
    const int sel = selected();
    if (Flag w; flagOf(s.id, w)) {
      const int t = trackFor(s);
      if (kind(s) == Kind::More && !atOnce(s)) {
        for (int i = 0; S && i < (int)S->tracks.size(); ++i) f.on |= A.deck.arr->flagOf(w, i);
      } else if (t < 0) f.dim = true;
      else {
        f.on = A.deck.arr->flagOf(w, t);
        f.value = S->tracks[(size_t)t].name;
        f.dim = w == Flag::Arm && !canArm(S->tracks[(size_t)t]);
      }
    } else if (s.id == "smart:track" || s.id == "smart:color") {
      if (sel < 0) f.dim = true;
      else f.value = S->tracks[(size_t)sel].name;
    } else if (s.id == "smart:part") {
      f.dim = !S || S->sections.empty();
      if (const int i = f.dim ? -1 : S->sectionAt(A.deck.arr->cursor()); i >= 0) f.value = S->sections[(size_t)i].name;
    } else if (s.id == "smart:snap") {
      f.value = ui::snapChoice(A.deck.arr->snap).button;
    } else if (s.id == "smart:last") {
      noteTool();
      const Slot last = lastTool();
      const Face l = face(last.empty() ? handTool() : last);
      f.value = l.text;
      if (l.icon) f.icon = l.icon;
    }
  } else if (const ui::ToolInfo* t = toolOf(s.id)) {
    f.text = t->name;
    f.icon = [k = t->tool](SkCanvas* c, const SkRect& r, SkColor col) { ui::drawToolIcon(c, k, r, col); };
    NT n{};
    const bool same = ui::sameNoteTool(t->tool, n);
    f.dim = fNotes && !same;
    f.on = fNotes ? same && A.deck.arr->pianoRoll()->tool == n : A.deck.arr->tool == t->tool;
    // Pointer, Marquee and Lasso are all Select there: only one of them is lit
    if (fNotes && n == NT::Select && t->tool != Tool::Pointer) f.on = false;
    f.key = A.deck.cmds->keyText(ui::toolCommand(t->tool));
  } else if (starts(s.id, "picker:")) {
    f.text = A.pickerName ? A.pickerName(after(s.id)) : "";
    f.icon = glyph("tiles");
    f.dim = f.text.empty();
    if (f.dim) f.text = "Tool Picker";
  } else if (isSteps(s.id)) {
    const std::vector<Slot> steps = stepsOf(s.id);
    f.icon = glyph("rows");
    f.dim = !steps.empty();
    std::vector<Draw> pics;
    for (size_t i = 0; i < steps.size(); ++i) {
      const Face k = face(steps[i]);
      f.dim = f.dim && k.dim;  // one that works is enough
      if (i < 2) f.text += (i ? " + " : "") + k.text;
      if (i < 2 && k.icon) pics.push_back(k.icon);
    }
    if (!pics.empty()) f.icon = stepsPicture(std::move(pics));
    if (steps.size() > 2) f.text += " +" + std::to_string(steps.size() - 2);
    f.steps = (int)steps.size();
    if (steps.empty()) f.text = "Steps";
    else f.value = std::to_string(steps.size()) + (steps.size() == 1 ? " step" : " steps");
  } else if (starts(s.id, "knob:") || starts(s.id, "dial:")) {
    const std::string pid = knob(s);
    const ctl::CParam p = pid.empty() ? ctl::CParam{} : A.deck.model->param(pid);
    f.text = p.valid() ? p.name : starts(s.id, "dial:") ? "Dial " + after(s.id) : "Knob";
    f.value = p.text;
    f.family = Family::Sound;
    f.dim = !p.valid();
    f.level = p.valid() ? (float)std::clamp(p.norm, 0.0, 1.0) : -1;
    f.icon = starts(s.id, "dial:") ? dialPicture(f.level) : glyph("knob");
    if (starts(s.id, "dial:") && p.valid()) {
      f.bar = true;
      f.middle = p.bipolar;
      if (const song::Knob k = song::findKnob(song::knobTracks(S->shown(), pid), pid); k.def) {
        f.of = k.def->kind();
        if (const double n = k.def->hi - k.def->lo + 1; k.def->count && n <= 16) f.ticks = (int)std::lround(n);
      }
      f.automated = automated(*S, pid);
    }
  } else if (pressed(s.id)) {
    const Ground g = ground();
    f.text = "Button";
    if (starts(s.id, "bar:")) { if (const ui::BarControl* k = A.deck.arr->findControl(after(s.id))) { f.text = k->name; f.on = k->button && k->button->on(); } }
    else if (starts(s.id, "ui:")) { const size_t a = s.id.find('|'), b = s.id.rfind('|'); if (a < b) f.text = s.id.substr(a + 1, b - a - 1); }
    if (const ui::Glyph q = ui::menuGlyph(s.label.empty() ? f.text : s.label)) f.icon = [q](SkCanvas* c, const SkRect& r, SkColor col) { ui::drawGlyph(c, q, {r.centerX(), r.centerY()}, col, r.width()); };
    f.dim = !g.win || !pressable(g, s.id);
    if (f.dim) f.value = "not on screen";
  } else {
    const decks::Face d = fDeck.face(s.id);
    f.text = d.text;
    f.value = d.value;
    f.icon = d.icon;
    f.on = d.on;
    f.dim = d.dim;
    f.level = d.level;
    if (starts(s.id, "cmd:")) {
      if (const frame::CommandDef* c = A.deck.cmds->find(after(s.id))) f.family = ui::menuGlyph(c->title).family;
      f.key = A.deck.cmds->keyText(after(s.id));
      if (s.id == "cmd:transport.metronome") f.text = "Metronome";  // the macro keys say "Click", where a name has no room
    } else f.family = Family::Sound;
    if (f.text.empty()) { f.text = "Not there"; f.dim = true; }  // of another version, or a command that went
  }
  f.clear = plainPicture(s.id) && f.icon;
  if (!s.label.empty()) f.text = s.label, f.clear = false;
  if (!s.icon.empty()) if (Draw own = glyph(s.icon)) f.icon = own;
  return f;
}

// ============================================================================================ several steps in one slot

std::vector<How> Actions::stepHows(const Slot& s, const std::string& track) {
  if (Flag f; flagOf(s.id, f)) {
    std::vector<How> v = hows(s.id, track);
    std::erase_if(v, [](const How& h) { return h.id == "choose"; });
    return v;
  }
  if (starts(s.id, "turn:") || starts(s.id, "knob:")) {
    const std::string pid = knob(s);
    const ctl::CParam p = pid.empty() ? ctl::CParam{} : A.deck.model->param(pid);
    if (!p.valid()) return {};
    char b[32];
    std::snprintf(b, sizeof b, "set:%.4f", std::clamp(p.norm, 0.0, 1.0));
    return {{b, "To " + p.text, "target"}, {"reset", "Reset", "back"}};
  }
  if (starts(s.id, "cmd:")) if (const frame::CommandDef* c = A.deck.cmds->find(after(s.id)); c && c->checked) return {{"", "Toggle", "swap"}, {"on", "On", "play"}, {"off", "Off", "stop"}};
  return {};
}

std::string Actions::stepWay(const Slot& s) {
  if (starts(s.how, "this:")) { const int t = trackFor(s); return t < 0 ? "Gone" : song()->tracks[(size_t)t].name; }
  if (starts(s.how, "set:")) { const std::string pid = knob(s); return pid.empty() ? "" : "To " + A.deck.model->paramText(pid, setTo(s.how)); }
  for (const How& h : stepHows(s)) if (h.id == s.how) return h.name;
  return {};
}

Slot Actions::asStep(const Slot& s, const std::string& track) {
  Slot q{s.id, "", "", ""};
  if (s.empty() || isSteps(s.id) || starts(s.id, "picker:") || starts(s.id, "dial:") || s.id == "smart:color") return {};
  if (s.id == "smart:track" || s.id == "smart:part" || s.id == "smart:snap") { q.how = "next"; return q; }
  const std::vector<How> v = stepHows(s, track);
  if (v.empty() && (starts(s.id, "turn:") || starts(s.id, "knob:"))) return {};  // it goes by steps, or it is not there: no value to keep
  if (!v.empty()) q.how = v[0].id;
  for (const How& h : v) if (h.id == s.how || (!track.empty() && h.id == "this:" + track)) q.how = h.id;  // the way it has; the button that was mapped
  return q;
}

float Actions::stepLevel(const Slot& s) const { return starts(s.how, "set:") ? (float)setTo(s.how) : -1; }
ui::ValueKind Actions::stepKind(const Slot& s) const {
  if (s.id == "turn:vol" || s.id == "turn:master" || starts(s.id, "turn:send") || starts(s.id, "knob:hd:") || s.id == "knob:ms" || (starts(s.id, "knob:t:") && s.id.ends_with(":vol"))) return ui::ValueKind::Level;
  const std::string pid = knob(s);
  if (pid.empty() || !song()) return ui::ValueKind::None;
  const song::Knob k = song::findKnob(song::knobTracks(song()->shown(), pid), pid);
  return k.def ? k.def->kind() : ui::ValueKind::Amount;
}
std::string Actions::stepPlace(const Slot& s) const {
  if (!starts(s.id, "knob:")) return {};
  const std::string l = A.deck.model->paramLabel(knob(s));  // "Bass, Filter: Cutoff"
  const size_t a = l.find(", "), b = l.rfind(": ");
  if (a == std::string::npos) return {};
  return b == std::string::npos || b < a ? l.substr(0, a) : l.substr(a + 2, b - a - 2) + " · " + l.substr(0, a);
}

bool Actions::runStep(const Slot& s) {
  if (const Face f = face(s); f.dim) { if (fFailed.empty()) fFailed = f.text; return false; }
  if (starts(s.id, "cmd:") && (s.how == "on" || s.how == "off")) { held(s, s.how == "on"); return true; }
  run(s);
  return true;
}

void Actions::runSteps(const Slot& s) {
  song::Song* S = song();
  const int opened = A.deck.arr->songsOpened();
  const size_t had = S ? S->history().undoSteps().size() : 0;
  const uint64_t dropped = S ? S->history().droppedSteps() : 0;
  auto same = [&] { return song() == S && A.deck.arr->songsOpened() == opened; };
  fRan.clear();
  fFailed.clear();
  for (const Slot& k : stepsOf(s.id)) {
    fRan.push_back(runStep(k));
    // a question on the screen, or another song: the rest was not meant for that
    if (!same() || (A.deck.arr->window() && A.deck.arr->window()->dialogOpen())) break;
  }
  if (S && same() && S->history().droppedSteps() == dropped && S->history().undoSteps().size() > had + 1) S->squashSince(had, s.label.empty() ? "Steps" : s.label);
}

void Actions::run(const Slot& s, bool other) {
  ui::ArrangeScreen* arr = A.deck.arr;
  if (isSteps(s.id)) { runSteps(s); return; }
  if (const ui::ToolInfo* t = toolOf(s.id)) {
    if (fNotes) {
      noteTool();
      if (NT n; ui::sameNoteTool(t->tool, n) && arr->pianoRoll()->tool != n) arr->pianoRoll()->setTool(n);
      noteTool();
      return;
    }
    noteTool();
    // Warp and Pitch open a view, and their command takes the tool out of the hand again when it is there
    if (t->tool == Tool::Warp || t->tool == Tool::Pitch) { if (arr->tool != t->tool) A.deck.cmds->run(ui::toolCommand(t->tool)); }
    else if (arr->tool != t->tool) arr->setTool(t->tool);
    noteTool();
    return;
  }
  if (starts(s.id, "cmd:")) { A.deck.cmds->tap(after(s.id)); return; }
  if (pressed(s.id)) { if (arr->window()) picker::press(ground(), s.id); return; }
  if (starts(s.id, "turn:") || starts(s.id, "knob:") || starts(s.id, "dial:")) {
    const std::string p = knob(s);
    if (p.empty() || !A.deck.model->param(p).valid()) return;
    A.deck.model->setParam(p, starts(s.how, "set:") ? setTo(s.how) : A.deck.model->paramDefault(p));
    A.deck.model->gestureEnd(p);
    return;
  }
  if (Flag f; flagOf(s.id, f)) {
    if (const int t = trackFor(s); t >= 0) arr->pressFlag(f, {t}, other);
    return;
  }
  if (s.id == "smart:last") { if (const Slot last = lastTool(); !last.empty()) run(last); return; }
  if (s.id == "smart:snap") A.deck.cmds->run("snap.next");
  if (s.id == "smart:track") A.deck.cmds->run("track.selNext");
  if (s.id == "smart:part") arr->goToSection(1);
}

void Actions::held(const Slot& s, bool on) {
  const frame::CommandDef* c = A.deck.cmds->find(after(s.id));
  if (!c) return;
  if (c->checked && c->checked() == on) return;  // something else switched it meanwhile
  A.deck.cmds->run(c->id);
}

List Actions::list(const Slot& s) {
  List l;
  const song::Song* S = song();
  const Smart* k = smartOf(s.id);
  if (!S || !k) return l;
  l.title = k->name;
  l.sign = k->sign;
  l.lit = litOf(k->sign);
  Flag f = Flag::Solo;
  l.toggles = flagOf(s.id, f);
  if (l.toggles || s.id == "smart:track") {
    l.tracks = true;
    const int sel = selected();
    for (int i = 0; i < (int)S->tracks.size(); ++i) {
      const song::Track& t = S->tracks[(size_t)i];
      if (l.toggles && f == Flag::Arm && !canArm(t)) continue;  // nothing to record there
      Row r{t.id, t.name, t.color, trackIcon(t), l.toggles ? A.deck.arr->flagOf(f, i) : i == sel, t.depth};
      l.any |= l.toggles && r.on;
      l.rows.push_back(std::move(r));
    }
  } else if (s.id == "smart:part") {
    std::vector<int> order;
    for (int i = 0; i < (int)S->sections.size(); ++i) if (!S->sections[(size_t)i].side) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return S->sections[(size_t)a].start < S->sections[(size_t)b].start; });
    const int now = S->sectionAt(A.deck.arr->cursor());
    for (int i : order) l.rows.push_back({std::to_string(i), S->sections[(size_t)i].name, S->sections[(size_t)i].color, {}, i == now, 0});
  } else if (s.id == "smart:snap") {
    const std::string now = ui::snapChoice(A.deck.arr->snap).id;
    for (const ui::SnapChoice& c : ui::snapChoices()) l.rows.push_back({c.id, c.menu, 0, {}, now == c.id, 0});
  } else if (s.id == "smart:color") {
    const int t = selected();
    l.swatches = true;
    if (t < 0) return l;
    const auto& all = ui::trackColors();
    for (size_t i = 0; i < all.size(); ++i)
      l.rows.push_back({std::to_string(i), "", all[i], {}, (all[i] & 0xffffff) == (S->tracks[(size_t)t].color & 0xffffff), 0});
  }
  return l;
}

void Actions::pick(const Slot& s, const std::string& row, bool other) {
  song::Song* S = song();
  ui::ArrangeScreen* arr = A.deck.arr;
  if (!S || row.empty()) return;
  if (Flag f; flagOf(s.id, f)) { press(s, row, other); release(); return; }
  if (s.id == "smart:track") {
    if (const int t = S->trackIndex(row); t >= 0) A.deck.model->selectTrack(t);
  } else if (s.id == "smart:part") {
    const size_t i = (size_t)std::atoi(row.c_str());
    if (i >= S->sections.size()) return;
    const double at = S->sections[i].start;
    arr->selectSection((int)i);
    arr->locate(at);
  } else if (s.id == "smart:snap") {
    if (arr->setPref) arr->setPref("arrange.snap", row);
  } else if (s.id == "smart:color") {
    const size_t i = (size_t)std::atoi(row.c_str());
    if (i >= ui::trackColors().size() || !S->setTrackColor(selected(), ui::trackColors()[i])) return;
    arr->timeline()->dropPictures();
    arr->edited(false);
  }
}

void Actions::press(const Slot& s, const std::string& row, bool other) {
  release();
  const int t = song() ? song()->trackIndex(row) : -1;
  if (t < 0 || !flagOf(s.id, fFlag)) return;
  fPassed.push_back(row);
  A.deck.arr->pressFlag(fFlag, {t}, other, true);
}

void Actions::over(const std::string& row) {
  if (fPassed.empty() || std::find(fPassed.begin(), fPassed.end(), row) != fPassed.end()) return;
  const int t = song() ? song()->trackIndex(row) : -1;
  if (t < 0) return;
  fPassed.push_back(row);
  // "one track at a time" is for a click: a hand that goes on over more of them wants them together
  const bool alone = fFlag == Flag::Solo ? A.deck.arr->soloOne : fFlag == Flag::Arm && A.deck.arr->armOne;
  A.deck.arr->pressFlag(fFlag, {t}, alone, true);
}

void Actions::release() {
  if (fPassed.empty()) return;
  fPassed.clear();
  A.deck.arr->swipeEnd();
}

void Actions::clear(const Slot& s) {
  song::Song* S = song();
  Flag f;
  if (!S || !flagOf(s.id, f)) return;
  if (f == Flag::Solo) { A.deck.arr->clearSolos(); return; }
  if (f == Flag::Mute) { A.deck.cmds->run("track.clearMutes"); return; }
  std::vector<int> on;
  for (int i = 0; i < (int)S->tracks.size(); ++i) if (A.deck.arr->flagOf(f, i)) on.push_back(i);
  if (!on.empty()) A.deck.arr->pressFlag(f, on, A.deck.arr->armOne);
}

void Actions::slideStart(const Slot& s) {
  slideEnd();
  fSlide = {s.id, knob(s), 0, 0};
  if (fSlide.pid.empty()) { if (starts(s.id, "dial:")) fSlide = {}; return; }
  const ctl::CParam p = A.deck.model->param(fSlide.pid);
  if (!p.valid()) { fSlide = {}; return; }
  fSlide.from = p.norm;
}
void Actions::slideTo(float up) {
  if (fSlide.id.empty()) return;
  if (fSlide.pid.empty()) {
    const int n = (int)std::lround(up / kStep);
    if (n == fSlide.steps) return;
    fDeck.turn(fSlide.id, n - fSlide.steps);
    fSlide.steps = n;
    return;
  }
  if (!fSlide.steps) { if (std::fabs(up) < 2) return; A.deck.model->gestureBegin(fSlide.pid); fSlide.steps = 1; }  // a hand that only rests changes nothing
  A.deck.model->setParam(fSlide.pid, std::clamp(fSlide.from + up / kPull, 0.0, 1.0));
}
void Actions::slideEnd() {
  const Slide s = std::exchange(fSlide, {});
  if (!s.pid.empty() && s.steps) A.deck.model->gestureEnd(s.pid);
}

std::vector<How> Actions::hows(const std::string& id, const std::string& track) const {
  if (Flag f; flagOf(id, f)) {
    std::vector<How> v{{"choose", "Choose track", "tracks"}, {"selected", "Selected track", "select"}};
    if (!track.empty()) v.push_back({"this:" + track, "This track", "target"});
    v.push_back({"here", "Under pointer", "move"});
    return v;
  }
  if (starts(id, "dial:")) return {{"slide", "Slide", "updown"}, {"reset", "Reset", "back"}};
  if (starts(id, "turn:") || starts(id, "knob:")) {
    std::vector<How> v{{"slide", "Slide", "updown"}};
    if (Slot s{id, "", "", ""}; starts(id, "knob:") || !knob(s).empty()) v.push_back({"reset", "Reset", "back"});
    return v;
  }
  if (id == "smart:track" || id == "smart:part" || id == "smart:snap") return {{"choose", "Choose", "rows"}, {"next", "Next one", "redo"}};
  if (starts(id, "cmd:")) if (const frame::CommandDef* c = A.deck.cmds->find(after(id)); c && c->checked) return {{"", "Toggle", "swap"}, {"held", "While held", "down"}};
  return {};
}

std::string Actions::ofControl(const std::string& control) const {
  static const std::pair<const char*, const char*> k[] = {{"track.solo", "smart:solo"}, {"track.mute", "smart:mute"}, {"rec.arm", "smart:arm"}, {"track.arm", "smart:arm"},
                                                          {"transport.tempo", "turn:tempo"}, {"top.snap", "smart:snap"}, {"snap.menu", "smart:snap"},
                                                          {"top.undo", "cmd:edit.undo"}, {"top.redo", "cmd:edit.redo"}, {"top.follow", "cmd:view.follow"}, {"transport.mixer", "cmd:view.mixer"}};
  for (auto& [c, a] : k) if (control == c) return a;
  for (auto& t : ui::arrangeTools()) if (const std::string c = ui::toolCommand(t.tool); !c.empty() && c == control) return std::string("tool:") + t.id;
  return A.deck.cmds->find(control) ? "cmd:" + control : "";
}

Slot Actions::slotOf(const Control& c, std::string& track) const {
  Slot s;
  track.clear();
  if (starts(c.id, "track:")) {
    const size_t at = c.id.find(":@");
    s.id = "smart:" + c.id.substr(6, at - 6);
    track = at == std::string::npos ? "" : c.id.substr(at + 2);
    return s;
  }
  s.id = c.id;
  if (starts(c.id, "cmd:") || starts(c.id, "bar:")) if (const std::string known = ofControl(after(c.id)); !known.empty()) s.id = known;
  if (starts(c.id, "spot:")) s.label = c.name.substr(0, c.name.find(", "));  // it is asked for by its number, not by its name
  return s;
}

const std::vector<std::string>& Actions::smart() {
  static const std::vector<std::string> v = [] {
    std::vector<std::string> all;
    for (auto& s : kSmart) all.push_back(s.id);
    all.push_back("turn:vol");
    return all;
  }();
  return v;
}

}  // namespace fn::picker
