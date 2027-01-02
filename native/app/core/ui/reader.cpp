#include "core/ui/reader.h"

#include <algorithm>
#include <cctype>
#include <chrono>

#include "core/lang.h"
#include "core/ui/widgets.h"

namespace fn::ui {

namespace {
constexpr double kGap = 0.1;  // seconds between two walks through the tree

void trim(std::string& s) {
  while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
  size_t a = 0;
  while (a < s.size() && (unsigned char)s[a] <= ' ') ++a;
  s.erase(0, a);
}
// signs that stand for a picture (arrows, crosses, dots) are not words
bool signAt(const std::string& s, size_t i, size_t& n) {
  const unsigned char c = (unsigned char)s[i];
  n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
  if (n == 3 && i + 2 < s.size()) {
    const int u = (c & 15) << 12 | ((unsigned char)s[i + 1] & 63) << 6 | ((unsigned char)s[i + 2] & 63);
    return (u >= 0x2190 && u < 0x2c00) || (u >= 0xe000 && u < 0xf900) || (u >= 0xff01 && u <= 0xff0f) || u == 0x203a || u == 0x2039 || u == 0x2026;
  }
  return n == 4;
}
std::string wordsOnly(const std::string& s) {
  std::string out;
  for (size_t i = 0, n = 0; i < s.size(); i += n) {
    const bool sign = signAt(s, i, n);
    if (!sign) out += s[i] == '\n' ? " " : s.substr(i, n);
  }
  trim(out);
  bool word = false;
  for (unsigned char c : out) word |= c >= 0x80 || std::isalnum(c);
  return word ? out : std::string();
}
// what the basic widgets call themselves for the tests: no name of a control
bool kindOnly(const std::string& s) {
  for (const char* k : {"switch", "dial", "Slider", "number", "scroll", "twin button"}) if (s == k) return true;
  return false;
}
// "Open" says nothing alone: the reader hears its row too
bool bareVerb(const std::string& s) {
  for (const char* k : {"Open", "Save", "Choose", "Change", "Reset", "Show", "Edit", "Add", "Remove", "Back up", "Set", "Start", "Try"}) if (s == k) return true;
  return false;
}
// the lines of a painted view, top to bottom, each from left to right: a track with all that is its own, then the next one
void inReadingOrder(std::vector<ReaderNode>& all) {
  std::stable_sort(all.begin(), all.end(), [](const ReaderNode& a, const ReaderNode& b) { return a.rect.top() < b.rect.top(); });
  for (size_t a = 0, b; a < all.size(); a = b) {
    for (b = a + 1; b < all.size() && all[b].rect.top() < all[a].rect.top() + 6;) ++b;
    std::stable_sort(all.begin() + (long)a, all.begin() + (long)b, [](const ReaderNode& x, const ReaderNode& y) { return x.rect.left() < y.rect.left(); });
  }
}
std::string firstLabel(const View* v) {
  if (v->hidden()) return {};
  if (const Label* l = v->asLabel()) return wordsOnly(l->text());
  for (auto& k : v->children()) if (std::string s = firstLabel(k.get()); !s.empty()) return s;
  return {};
}
// the words that stand before it in its row, or after it (a tick box)
std::string besideOf(const View* v) {
  const View* at = v;
  for (int up = 0; up < 4 && at->parent(); ++up, at = at->parent()) {
    const auto& kids = at->parent()->children();
    size_t i = 0;
    while (i < kids.size() && kids[i].get() != at) ++i;
    for (size_t k = i; k-- > 0;) if (std::string s = firstLabel(kids[k].get()); !s.empty() && s.size() < 90) return s;
    const std::string own = at->parent()->describe();
    if (!own.empty() && !kindOnly(own) && at->parent()->parent() && kids.size() < 8 && own.size() < 90) return own;
    if (i + 1 < kids.size()) if (std::string s = firstLabel(kids[i + 1].get()); !s.empty() && s.size() < 90) return s;
  }
  return {};
}
bool control(Role r) { return r == Role::Button || r == Role::Switch || r == Role::Slider || r == Role::Field || r == Role::MenuItem || r == Role::Row; }
bool holds(Role r) { return r == Role::Group || r == Role::Window || r == Role::Menu; }
}  // namespace

std::string spokenWords(const std::string& tip) {
  std::string s = tip.substr(0, std::min({tip.find(". "), tip.find('\n'), tip.find('|'), tip.find(" ("), tip.size()}));
  // "Follow: the view goes with..." explains, "Left-click tool: Pointer" says what it stands at
  if (const size_t at = s.find(": "); at != std::string::npos && (s.size() - at > 18 || std::islower((unsigned char)s[at + 2]))) s.resize(at);
  return wordsOnly(s);
}

double Reader::clock() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

Reader::Reader(Window& w) : fW(w) {
  fW.onNotice = [this](const std::string& text, int) { say(text); };
}

int Reader::add(ReaderNode n, int parent) {
  const Spot key{n.view, n.part};
  auto was = fWas.find(key);
  n.id = was != fWas.end() ? was->second : fNext++;
  fIds[key] = n.id;
  n.parent = parent;
  if (ReaderNode* p = find(parent)) p->kids.push_back(n.id);
  else fTop.push_back(n.id);
  const float z = fW.zoom();
  if (n.role != Role::Row) {  // a row is a name of the song; "Mute, Bass" is one of ours and one of the song's
    const size_t at = n.role == Role::Button ? n.name.find(", ") : std::string::npos;
    n.name = at == std::string::npos ? lang::shown(n.name) : lang::shown(n.name.substr(0, at)) + n.name.substr(at);
  }
  n.rect = SkRect::MakeLTRB(n.rect.left() * z, n.rect.top() * z, n.rect.right() * z, n.rect.bottom() * z);
  fIndex[n.id] = fAll.size();
  fAll.push_back(std::move(n));
  return fAll.back().id;
}

ReaderNode* Reader::find(int id) {
  auto i = fIndex.find(id);
  return i == fIndex.end() ? nullptr : &fAll[i->second];
}

void Reader::walk(View* v, int parent, bool inControl, SkRect clip) {
  if (v->hidden() || v->alpha <= 0.01f || v == fW.tooltip()) return;
  const SkRect r = v->winRect();
  if (r.isEmpty() && v->children().empty()) return;
  if (!r.isEmpty() && !SkRect::Intersects(r, clip)) return;  // folded away or beside the window

  Spoken s;
  v->speak(s);
  const std::string group = groupOf ? groupOf(v) : std::string();
  if (!group.empty()) { s = Spoken(); s.role = Role::Group; s.name = group; }
  const bool layer = fW.hasLayer(v);  // build() has said it already
  const bool big = r.width() > 420 || r.height() > 160;
  const bool presses = v->enterPresses() || v->cursor == Cursor::Point || !v->cmd.empty();
  const Label* label = v->asLabel();
  if (s.role == Role::None) {
    if (label) s.role = inControl ? Role::None : Role::Text;
    else if (presses && !big) s.role = Role::Button;
    else if (v->canFocus()) s.role = big ? Role::Group : Role::Button;
    else if (!v->tip.empty() && v->children().empty() && !inControl) s.role = Role::Text;  // a picture or a read-out with an explanation
  }
  std::string name = wordsOnly(s.name);
  if (s.role != Role::None && name.empty()) {
    name = v->describe();
    name = kindOnly(name) ? std::string() : name == v->tip ? spokenWords(name) : wordsOnly(name);
    if (name.empty()) name = spokenWords(v->tip);
    if (name.empty() && !v->cmd.empty() && commandName) name = wordsOnly(commandName(v->cmd));
    if (name.empty() && control(s.role)) name = besideOf(v);
    if (!name.empty()) name[0] = (char)std::toupper((unsigned char)name[0]);
    if (s.role == Role::Button && bareVerb(name)) if (const std::string of = besideOf(v); !of.empty() && of != name) name += ", " + of;
  }
  int me = parent;
  bool in = inControl;
  if (!layer && s.role != Role::None && (!name.empty() || control(s.role)) && !r.isEmpty()) {
    ReaderNode n;
    n.role = s.role;
    n.name = name;
    n.value = s.value;
    n.help = v->tip == name ? std::string() : v->tip;
    n.on = s.on;
    n.chosen = s.chosen;
    n.enabled = s.enabled;
    for (const View* p = v; p && n.enabled; p = p->parent()) n.enabled = p->enabled();
    n.focusable = v->canFocus();
    n.presses = s.role == Role::Button || s.role == Role::Switch || s.role == Role::MenuItem || s.role == Role::Row;
    n.steps = s.role == Role::Slider;
    n.rect = r;
    n.view = v;
    const int id = add(std::move(n), parent);
    if (holds(s.role)) me = id;
    else in |= control(s.role) || s.role == Role::Text;  // what stands in it goes beside it: a control holds nothing
  }
  // what is scrolled out of sight is still there for a reader; what a closed fold hides is not
  if (v->clips) {
    if (v->scrolls) clip = SkRect::MakeLTRB(-1e6f, -1e6f, 1e6f, 1e6f);
    else if (!clip.intersect(r)) return;
  }
  const size_t before = fAll.size();
  bool late = false;
  for (auto& k : v->children()) k->spokenLast() ? void(late = true) : walk(k.get(), me, in, clip);
  if (late) for (auto& k : v->children()) if (k->spokenLast()) walk(k.get(), me, in, clip);

  // what it paints itself
  const float k = v->winScale();
  auto place = [&](const SkRect& q) { return SkRect::MakeXYWH(r.left() + q.left() * k, r.top() + q.top() * k, q.width() * k, q.height() * k); };
  auto taken = [&](const SkRect& q) {  // a control of its own stands there already
    const float z = fW.zoom();
    for (size_t i = before; i < fAll.size(); ++i)
      if (control(fAll[i].role) && fAll[i].rect.contains(q.centerX() * z, q.centerY() * z)) return true;
    return false;
  };
  std::vector<ReaderNode> painted;
  auto part = [&](const std::string& id, const SkRect& q, Spoken say, const std::string& help = {}) {
    ReaderNode n;
    n.role = say.role;
    n.name = wordsOnly(say.name);
    n.value = say.value;
    n.help = help;
    n.on = say.on;
    n.chosen = say.chosen;
    n.enabled = say.enabled && v->enabled();
    n.steps = say.role == Role::Slider;
    n.presses = control(say.role) && !n.steps;
    n.focusable = n.presses || n.steps;
    n.rect = q;
    n.view = v;
    n.part = id;
    if (!n.name.empty()) painted.push_back(std::move(n));
  };
  std::vector<SpokenPart> parts;
  v->spokenParts(parts);
  for (auto& p : parts) if (!p.r.isEmpty()) part("p:" + p.id, place(p.r), p.say);
  std::vector<View::ActionSpot> actions;
  v->actionSpots(actions);
  for (auto& a : actions) {
    const SkRect q = place(a.r);
    if (a.r.isEmpty() || taken(q)) continue;
    Spoken say;
    say.role = Role::Button;
    say.name = a.name;
    if (actionOn) say.on = actionOn(a.id);
    part("a:" + a.id, q, say);
  }
  std::vector<View::KnobSpot> knobs;
  if (knob) v->knobSpots(knobs);
  for (auto& a : knobs) {
    const SkRect q = place(a.r);
    if (a.r.isEmpty() || taken(q)) continue;
    Spoken say;
    say.role = Role::Slider;
    if (knob(a.pid, say)) part("k:" + a.pid, q, say);
  }
  inReadingOrder(painted);
  for (ReaderNode& n : painted) add(std::move(n), me);
}

void Reader::build() {
  ++builds;
  fWas = std::move(fIds);
  fIds.clear();
  fAll.clear();
  fTop.clear();
  fIndex.clear();
  fFocus = 0;
  if (fW.layoutPending()) fW.layoutNow();
  const SkRect win = SkRect::MakeWH(fW.size().width(), fW.size().height());
  const std::vector<View*> layers = fW.layers();
  bool under = true;  // a question on top: nothing below it can be used
  for (size_t i = layers.size(); i-- > 0 && under;) {
    View* l = layers[i];
    if (l == fW.tooltip() || l->hidden()) continue;
    Spoken s;
    l->speak(s);
    ReaderNode n;
    n.role = s.role == Role::Menu ? Role::Menu : Role::Window;
    n.name = fW.isNotice(l) ? "Notice" : wordsOnly(s.name);
    if (n.name.empty()) n.name = wordsOnly(Window::layerName(l));
    if (n.name.empty()) n.name = firstLabel(l);
    if (n.name.empty()) n.name = "Window";
    n.rect = l->winRect();
    n.view = l;
    n.part = "layer";
    const int id = add(std::move(n), 0);
    walk(l, id, false, win);
    under = !fW.modalLayer(l);
  }
  if (under && fW.root()) walk(fW.root(), 0, false, win);
  fWas.clear();

  // an open menu: the row the arrow keys are on. Else what has the focus, or the part of the window the keys work on
  const ReaderNode* first = nullptr;
  for (int id : fTop) if (const ReaderNode* n = find(id); n && n->name != "Notice") { first = n; break; }
  if (first && first->role == Role::Menu) {
    fFocus = first->id;
    for (const ReaderNode& n : fAll) if (n.role == Role::MenuItem && n.chosen && n.parent == first->id) { fFocus = n.id; break; }
  }
  View* f = View::alive(fW.focused()) ? fW.focused() : fW.activeArea() ? fW.activeArea() : usual ? usual() : nullptr;
  for (; f && !fFocus; f = f->parent())
    if (auto i = fIds.find({f, ""}); i != fIds.end()) fFocus = i->second;
  if (!fFocus && first && first->role == Role::Window) fFocus = first->id;
  if (fHand) {
    if (find(fHand) && fW.focused() == fHandOver && !(first && first->role == Role::Menu)) fFocus = fHand;
    else fHand = 0;
  }
  fStale = false;
  fBuilt = clock();
}

void Reader::fresh() {
  if (fBuilt < 0 || (fStale && clock() - fBuilt >= kGap)) build();
}

const std::vector<int>& Reader::top() { fresh(); return fTop; }
const ReaderNode* Reader::node(int id) { fresh(); return find(id); }
const std::vector<ReaderNode>& Reader::all() { fresh(); return fAll; }
int Reader::focus() { fresh(); return fFocus; }

int Reader::at(SkPoint p) {
  fresh();
  for (int t : fTop) {
    const ReaderNode* best = nullptr;
    // fAll is in tree order: the ones of this top node follow it until the next one
    for (size_t i = fIndex[t]; i < fAll.size() && (fAll[i].id == t || fAll[i].parent); ++i) {
      const ReaderNode& n = fAll[i];
      if (!n.rect.contains(p.x(), p.y())) continue;
      if (!best || n.rect.width() * n.rect.height() <= best->rect.width() * best->rect.height()) best = &n;
    }
    if (best) return best->id;
  }
  return 0;
}

bool Reader::click(View* v, SkRect win, int button) {
  const SkPoint c{win.centerX(), win.centerY()};
  View* on = fW.viewAt(c);
  while (on && on != v) on = on->parent();
  if (!on) {  // something floats over it, or it is out of sight: the view alone hears of it
    PointerEvent e;
    e.kind = PointerEvent::Down;
    e.x = c.x();
    e.y = c.y();
    e.button = button;
    const bool took = v->pointer(e, v->toLocal(c));
    if (!took || !View::alive(v)) return took;
    e.kind = PointerEvent::Up;
    v->pointer(e, v->toLocal(c));
    return true;
  }
  const SkPoint was = fW.pointerPos();
  const float z = fW.zoom();
  auto send = [&](PointerEvent::Kind kind, SkPoint p) {
    PointerEvent e;
    e.kind = kind;
    e.x = p.x() * z;
    e.y = p.y() * z;
    e.button = button;
    fW.pointer(e);
  };
  send(PointerEvent::Move, c);
  send(PointerEvent::Down, c);
  send(PointerEvent::Up, c);
  send(PointerEvent::Move, was);
  return true;
}

// scrolls it into sight; where it is then
static SkRect intoSight(Window& w, View* v, const SkRect& win) {
  const SkRect first = v->winRect();
  auto now = [&] { const SkRect at = v->winRect(); return win.makeOffset(at.left() - first.left(), at.top() - first.top()); };
  for (View* p = v->parent(); p; p = p->parent()) {
    p->reveal(now());
    w.layoutNow();
  }
  return now();
}

bool Reader::press(int id) {
  build();
  const ReaderNode* n = find(id);
  if (!n || !n->enabled) return false;
  View* v = n->view;
  fStale = true;
  if (n->role == Role::Slider || n->role == Role::Field) return focusOn(id);
  if (!n->presses) return false;
  if (n->part.empty() && v->enterPresses()) {
    KeyEvent e;
    e.key = Key::Enter;
    return v->key(e);
  }
  const float z = fW.zoom();
  const SkRect win = SkRect::MakeLTRB(n->rect.left() / z, n->rect.top() / z, n->rect.right() / z, n->rect.bottom() / z);
  return click(v, intoSight(fW, v, win), 0);
}

bool Reader::menu(int id) {
  build();
  const ReaderNode* n = find(id);
  if (!n) return false;
  View* v = n->view;
  fStale = true;
  const float z = fW.zoom();
  const SkRect win = SkRect::MakeLTRB(n->rect.left() / z, n->rect.top() / z, n->rect.right() / z, n->rect.bottom() / z);
  return click(v, intoSight(fW, v, win), 1);
}

bool Reader::step(int id, int dir) {
  build();
  const ReaderNode* n = find(id);
  if (!n || !n->steps || !n->enabled) return false;
  fStale = true;
  if (n->part.rfind("k:", 0) == 0) return stepKnob && stepKnob(n->part.substr(2), dir);
  KeyEvent e;
  e.key = dir > 0 ? Key::Up : Key::Down;
  return n->part.empty() && n->view->key(e);
}

bool Reader::focusOn(int id) {
  build();
  const ReaderNode* n = find(id);
  if (!n) return false;
  View* v = n->view;
  if (!n->part.empty()) {
    if (!n->presses && !n->steps) return false;
    fHand = id;
    fHandOver = fW.focused();
    fStale = true;
    fW.presentNext();
    fW.host().requestFrame();
    return true;
  }
  if (!n->focusable) return false;
  fHand = 0;
  intoSight(fW, v, v->winRect());
  fW.keyFocus = true;
  fW.focus(v);
  fStale = true;
  return true;
}

bool Reader::key(const KeyEvent& e) {
  if (!fHand || !e.down || e.mods) return false;
  if (fW.focused() != fHandOver || fW.dialogOpen()) { fHand = 0; return false; }
  switch (e.key) {
    case Key::Up: case Key::Right: return step(fHand, 1);
    case Key::Down: case Key::Left: return step(fHand, -1);
    case Key::Enter: return press(fHand);
    case Key::Space: { const ReaderNode* n = node(fHand); return n && n->presses && press(fHand); }  // on a slider it stays play and stop
    case Key::Escape: fHand = 0; fStale = true; return true;
    default: return false;
  }
}

void Reader::frame(double now) {
  fStale = true;
  if (!listening || !tell) return;
  const double left = kGap - (clock() - fBuilt);
  if (fBuilt >= 0 && left > 0) {  // the last change is told too when no frame follows by itself
    if (fW.root()) fW.wakeAt(fW.root(), now + left + 0.01);
    return;
  }
  build();
  // the windows and the parts of the window: which are there
  size_t shape = fTop.size();
  for (const ReaderNode& n : fAll) if (holds(n.role)) shape = shape * 1000003 + (size_t)n.id;
  if (shape != fToldShape) {
    fToldShape = shape;
    tell(Told::Layout, 0, {});
  }
  const ReaderNode* f = find(fFocus);
  const std::string state = f ? stateOf(*f) : std::string();
  if (fFocus != fToldFocus) tell(Told::Focus, fFocus, {});
  else if (state != fToldValue) tell(Told::Value, fFocus, {});
  // what the keys work on inside it: the picked clip, the picked note
  View* of = View::alive(fW.focused()) ? fW.focused() : fW.activeArea() ? fW.activeArea() : usual ? usual() : nullptr;
  std::string what;
  for (; of; of = of->parent()) if (what = of->spokenNow(); !what.empty()) break;
  if (!what.empty() && (what != fToldNow || of != fToldNowOf)) tell(Told::Say, 0, what);
  fToldFocus = fFocus;
  fToldValue = state;
  fToldNow = what;
  fToldNowOf = of;
}

}  // namespace fn::ui
