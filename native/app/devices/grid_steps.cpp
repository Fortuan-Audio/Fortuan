// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Grid's patch as steps, see grid_steps.h.
#include "devices/grid_steps.h"

#include <algorithm>
#include <set>

#include "include/core/SkCanvas.h"
#include "include/core/SkRRect.h"

namespace fn::dev {
using namespace grid;
using fm::Value;

namespace grid {
namespace {
const Kind* kindAt(const Patch& p, int i) { return i >= 0 ? kind(p.mods[(size_t)i].type) : nullptr; }
bool stays(const std::string& t) { return t == "in" || t == "nin" || t == "note" || t == "out" || t == "nout"; }  // the ways in and out
// the cable that brings a step what it works on; -1 = none
int mainCable(const Patch& p, int m) {
  const Kind* k = kindAt(p, m);
  const int in = k ? k->mainIn() : -1;
  if (in < 0) return -1;
  for (size_t i = 0; i < p.cables.size(); ++i) {
    const Cable& c = p.cables[i];
    const Kind* s = kindAt(p, p.find(c.a));
    if (c.b == p.mods[(size_t)m].id && c.bi == in && s && !s->mover()) return (int)i;
  }
  return -1;
}
bool feeds(const Patch& p, const std::string& id) { return std::any_of(p.cables.begin(), p.cables.end(), [&](const Cable& c) { return c.a == id; }); }
// a module and everything that then goes nowhere any more
void removeWith(Patch& p, const std::string& id, const std::string& keep) {
  const int i = p.find(id);
  if (i < 0) return;
  std::vector<std::string> from;
  for (auto& c : p.cables) if (c.b == id && c.a != keep) from.push_back(c.a);
  p.remove(i);
  for (auto& f : from)
    if (const int q = p.find(f); q >= 0 && !feeds(p, f) && !stays(p.mods[(size_t)q].type)) removeWith(p, f, keep);
}
}  // namespace

bool passes(const Kind& k) { return k.mainIn() >= 0 && !k.outs.empty() && !k.mover(); }

const std::vector<Step>& StepList::chainOf(int mod) const {
  return std::any_of(notes.begin(), notes.end(), [&](const Step& s) { return s.mod == mod; }) ? notes : steps;
}

StepList readSteps(const Patch& p) {
  StepList out;
  std::set<int> seen;
  auto last = [&](const char* type) {
    for (size_t i = 0; i < p.mods.size(); ++i) if (p.mods[i].type == type) return (int)i;
    return -1;
  };
  auto read = [&](int at, std::vector<Step>& to) {
    std::vector<int> chain, by;  // by: the cable that leads into it
    while (at >= 0 && seen.insert(at).second) {
      const int c = mainCable(p, at);
      chain.insert(chain.begin(), at);
      by.insert(by.begin(), c);
      at = c < 0 ? -1 : p.find(p.cables[(size_t)c].a);
    }
    for (size_t n = 0; n < chain.size(); ++n) {
      Step s;
      s.mod = chain[n];
      std::function<void(int, int, bool)> sides = [&](int m, int past, bool moves) {
        const Kind* k = kindAt(p, m);
        for (size_t i = 0; i < p.cables.size(); ++i) {
          const Cable& c = p.cables[i];
          const int a = p.find(c.a);
          const Kind* q = kindAt(p, a);
          if ((int)i == past || c.b != p.mods[(size_t)m].id || !q || !k || c.bi < 0 || c.bi >= (int)k->ins.size()) continue;
          const bool mv = moves || dev::grid::controls(k->ins[(size_t)c.bi]);
          if (!seen.insert(a).second) { if (a != m) s.also.push_back(q->name); continue; }
          s.sides.push_back({a, mv});
          sides(a, -1, mv);
        }
      };
      sides(s.mod, by[n], false);
      to.push_back(std::move(s));
    }
  };
  const int sound = last("out"), notes = last("nout");
  read(sound >= 0 ? sound : notes, out.steps);
  if (sound >= 0 && notes >= 0) read(notes, out.notes);
  for (size_t i = 0; i < p.mods.size(); ++i) out.loose += kindAt(p, (int)i) && !seen.count((int)i);
  return out;
}

std::string stepBefore(Patch& p, const std::string& id, const std::string& type) {
  const int to = p.find(id);
  const Kind *k = kind(type), *t = kindAt(p, to);
  if (!k || !t || t->mainIn() < 0 || k->outs.empty()) return {};
  const int in = t->mainIn(), c = mainCable(p, to);
  if (!plugs(*k, 0, *t, in) || (c >= 0 && !passes(*k))) return {};
  const Cable was = c >= 0 ? p.cables[(size_t)c] : Cable{};
  if (c >= 0 && !plugs(*kindAt(p, p.find(was.a)), was.ao, *k, k->mainIn())) return {};
  // room for it: what stands at its place or to the right moves on
  const double x = p.mods[(size_t)to].x, y = p.mods[(size_t)to].y;
  for (auto& m : p.mods) if (m.x >= x) m.x += k->w + 1;
  if (c >= 0) p.cables.erase(p.cables.begin() + c);
  const std::string n = p.mods[(size_t)p.add(type, x, y)].id;
  if (c >= 0) p.plug(was.a, was.ao, n, k->mainIn());
  p.plug(n, 0, id, in);
  return n;
}

bool stepSwap(Patch& p, const std::string& a, const std::string& b) {
  const int ia = p.find(a), ib = p.find(b);
  const Kind *ka = kindAt(p, ia), *kb = kindAt(p, ib);
  if (!ka || !kb || !passes(*ka) || !passes(*kb)) return false;
  const int cb = mainCable(p, ib), ca = mainCable(p, ia);
  if (ca < 0 || cb < 0 || p.cables[(size_t)cb].a != a || p.cables[(size_t)ca].a == b) return false;
  const StepList l = readSteps(p);
  const std::vector<Step>& row = l.chainOf(ib);
  int next = -1;
  for (size_t i = 0; i + 1 < row.size(); ++i) if (row[i].mod == ib) next = row[i + 1].mod;
  if (next < 0) return false;
  const int cn = mainCable(p, next);
  Cable in = p.cables[(size_t)ca], mid = p.cables[(size_t)cb], on = p.cables[(size_t)cn];
  p.cables[(size_t)ca] = {in.a, b, in.ao, mid.bi};
  p.cables[(size_t)cb] = {b, a, on.ao, in.bi};
  p.cables[(size_t)cn] = {a, on.b, mid.ao, on.bi};
  std::swap(p.mods[(size_t)ia].y, p.mods[(size_t)ib].y);
  Mod &A = p.mods[(size_t)ia], &B = p.mods[(size_t)ib];
  if (B.x > A.x) { const double x = A.x; A.x = B.x + kb->w - ka->w; B.x = x; }  // the two change places in the space they had
  else std::swap(A.x, B.x);
  return true;
}

void stepRemove(Patch& p, const std::string& id) {
  const int i = p.find(id);
  if (i < 0 || stays(p.mods[(size_t)i].type)) return;
  const int c = mainCable(p, i);
  const Cable in = c >= 0 ? p.cables[(size_t)c] : Cable{};
  std::vector<Cable> on;
  for (auto& q : p.cables) if (q.a == id) on.push_back(q);
  removeWith(p, id, in.a);
  if (c < 0) return;
  const Kind* s = kindAt(p, p.find(in.a));
  for (auto& q : on) {
    const Kind* t = kindAt(p, p.find(q.b));
    if (s && t && q.b != in.a && plugs(*s, in.ao, *t, q.bi)) p.plug(in.a, in.ao, q.b, q.bi);
  }
}

namespace {
int freeControl(const Patch& p, const std::string& id) {  // an FM input comes last: it wants an oscillator
  const Kind* k = kindAt(p, p.find(id));
  int best = -1;
  for (size_t i = 0; k && i < k->ins.size(); ++i) {
    if (!dev::grid::controls(k->ins[i])) continue;
    if (std::any_of(p.cables.begin(), p.cables.end(), [&](const Cable& c) { return c.b == id && c.bi == (int)i; })) continue;
    if (best < 0 || k->ins[(size_t)best] == "fm") best = (int)i;
  }
  return best;
}
}  // namespace
std::string noteStep(Patch& p, const std::string& type) {
  const Kind* k = kind(type);
  if (!k || k->cat != kNotes) return {};
  Patch q = p;
  auto the = [&](const char* t, double x, double y) {
    for (auto& m : q.mods) if (m.type == t) return m.id;
    return q.mods[(size_t)q.add(t, x, y)].id;
  };
  const SkRect b = q.bounds();  // a row of its own above the sound
  const double x = std::round(b.left() / kCell), y = std::round(b.top() / kCell) - 4;
  const bool fresh = std::none_of(q.mods.begin(), q.mods.end(), [](const Mod& m) { return m.type == "nin" || m.type == "nout"; });
  const std::string in = the("nin", x, y);
  std::string made;
  if (fresh && passes(*k)) {
    made = q.mods[(size_t)q.add(type, x + 4, y)].id;
    const std::string out = the("nout", x + 5 + k->w, y);
    q.plug(in, 0, made, k->mainIn());
    q.plug(made, 0, out, 0);
  } else {
    const std::string out = the("nout", x + 4, y);
    if (mainCable(q, q.find(out)) < 0) q.plug(in, 0, out, 0);
    made = passes(*k) ? stepBefore(q, out, type) : out;
  }
  if (!made.empty()) p = std::move(q);
  return made;
}
bool canMove(const Patch& p, const std::string& id) { return freeControl(p, id) >= 0; }

std::string stepMover(Patch& p, const std::string& id, const std::string& type) {
  const int to = p.find(id), in = freeControl(p, id);
  const Kind* k = kind(type);
  if (to < 0 || in < 0 || !k || !k->mover()) return {};
  const Kind& t = *kindAt(p, to);
  const std::string n = p.mods[(size_t)p.add(type, p.mods[(size_t)to].x, p.mods[(size_t)to].y + t.h + 1)].id;
  p.plug(n, 0, id, in);
  if (k->mainIn() >= 0)  // a Follower listens to the track
    for (auto& m : p.mods) if (m.type == "in") { p.plug(m.id, 0, n, k->mainIn()); break; }
  // at 0 it would move nothing
  for (const char* q : {t.ins[(size_t)in] == "fm" ? "fm" : "mod"})
    if (const Knob* a = t.knob(q)) if (p.mods[(size_t)to].num(*a) == 0) p.set(to, q, Value::num(a->p.def != 0 ? a->p.def : a->p.hi / 2));
  return n;
}
}  // namespace grid

namespace {
SkColor colorOf(const Kind& k) { return cats()[(size_t)k.cat].color; }

class Pic : public ui::View {  // what the module does, as in the cables
 public:
  Pic(std::string i, const Kind& k) : id(std::move(i)), fK(k) { width(46).height(20).shrink(0); }
  void paint(SkCanvas* c, const ui::Ctx&) override { modulePicture(c, m, fK, bounds()); }
  std::string describe() const override { return "step picture"; }
  std::string id;
  Mod m;

 private:
  const Kind& fK;
};

class Card : public ui::View {
 public:
  Card(SkColor col, std::string name) : fCol(col), fName(std::move(name)) { padding(6, 8).gap(5).shrink(0); }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(x.th.panel);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), 6, 6), p);
    p.setColor(fCol);
    c->drawRect(SkRect::MakeXYWH(6, 0, bounds().width() - 12, 2), p);
  }
  std::string describe() const override { return "step " + fName; }

 private:
  SkColor fCol;
  std::string fName;
};
}  // namespace

StepsView::StepsView(GridHost host, bool big) : fHost(std::move(host)), fBig(big) {
  clips = true;
  padding(6).gap(6);
  if (!big) {
    ui::View* head = add<ui::View>();
    head->row().gap(6).alignItems(1).shrink(0);
    auto* say = head->add<ui::Label>("From left to right", 1, ui::Label::Mut);
    say->lines(1).grow().shrink(1);
    head->add<ui::Button>("Cables", [this] { if (onCables) onCables(); })->tip = "Every module and every cable. The same device";
    head->add<ui::Button>("Editor", [this] { if (fHost.bigEditor) fHost.bigEditor(); })->tip = "Open this device in its own large window";
  }
  auto* s = add<ui::ScrollView>();
  s->grow().shrink(1);
  fRow = s->content();
  fRow->row().wrap().gap(8).alignItems(1);
}

void StepsView::change(const std::function<bool(Patch&)>& f, const std::string& key) {
  Patch p = Patch::read(fHost.patch ? fHost.patch() : Value());
  if (!f(p) || !fHost.edit) return;
  fHost.edit(p.write(), key);
  refresh();
  if (onEdited) onEdited();
}

void StepsView::refresh() {
  const Patch p = Patch::read(fHost.patch ? fHost.patch() : Value());
  std::string shape;
  for (auto& m : p.mods) {
    shape += m.id + " " + m.type;
    if (const Kind* k = kind(m.type)) for (auto& q : k->knobs) if (!q.number()) shape += " " + m.word(q);
    shape += "\n";
  }
  for (auto& c : p.cables) shape += c.a + " " + std::to_string(c.ao) + " " + c.b + " " + std::to_string(c.bi) + "\n";
  if (shape != fShape) { fShape = shape; build(p); }
  for (auto& d : fDials) {
    const int i = p.find(d.id);
    if (i >= 0 && !d.dial->held()) d.dial->setValue((float)d.k->p.toNorm(p.mods[(size_t)i].num(*d.k)));
  }
  for (ui::View* v : fPics) {
    Pic* q = static_cast<Pic*>(v);
    const int i = p.find(q->id);
    if (i >= 0 && !q->m.raw.sameNode(p.mods[(size_t)i].raw)) { q->m = p.mods[(size_t)i]; q->invalidate(); }
  }
}

// a module's words, its line of maths and its dials; all: a device's every one of them
struct Tools {
  const GridHost& host;
  std::weak_ptr<int> alive;                                                        // of the view they stand in
  std::function<void(const std::function<bool(Patch&)>&, const std::string&)> change;
  std::function<void()> turned;
};
static void moduleControls(ui::View* to, const Mod& m, const Kind& k, bool all, std::shared_ptr<Tools> t, std::vector<ModuleDial>& out) {
  ui::View* words = nullptr;
  for (auto& q : k.knobs) {
    if (q.number() || (q.more && !all)) continue;
    if (!words) { words = to->add<ui::View>(); words->row().gap(4).alignItems(1); if (all) words->wrap(); }
    const std::string now = m.word(q);
    auto* b = words->add<ui::Button>(q.sound ? soundName(t->host, now) : (all ? q.p.label + ": " : std::string()) + q.says(now));
    b->tip = q.p.label;
    auto put = [t, id = m.id, k = q.p.k](const std::string& s) {
      if (!t->alive.expired()) t->change([&](Patch& g) { const int i = g.find(id); if (i >= 0) g.set(i, k, Value::str(s)); return i >= 0; }, "g");
    };
    if (q.formula) { b->onClick = [b, put, now] { if (b->window()) askFormula(*b->window(), now, put); }; continue; }
    b->drop();
    b->onClick = [b, t, put, q = &q, now] {
      const SkRect r = b->winRect();
      const SkPoint at{r.left(), r.bottom() + 2};
      if (!b->window()) return;
      if (q->sound) { askSound(*b->window(), t->host, now, at, put); return; }
      std::vector<ui::MenuItem> items;
      for (auto& o : q->opts) {
        ui::MenuItem it{q->says(o), [put, o] { put(o); }};
        it.check = true;
        it.checked = o == now;
        items.push_back(std::move(it));
      }
      openMenu(*b->window(), std::move(items), at);
    };
  }
  ui::View* dials = nullptr;
  for (auto& q : k.knobs) {
    if (!q.number() || (q.more && !all)) continue;
    if (!dials) { dials = to->add<ui::View>(); dials->row().gap(8).alignItems(0); if (all) dials->wrap(); }
    const ParamDef def = q.p;
    auto* d = dials->add<ui::Dial>(def.label, ui::Dial::kTrim);
    d->color = colorOf(k);
    d->bipolar = def.lo < 0 && def.hi > 0;
    d->defaultValue = (float)def.toNorm(def.def);
    d->format = [def](float t) { return def.format(def.fromNorm(t)); };
    d->setValue((float)def.toNorm(m.num(q)));
    d->refresh();
    d->onChange = [t, id = m.id, def](float v) {
      Patch g = Patch::read(t->host.patch());
      const int i = g.find(id);
      if (i < 0 || !t->host.edit) return;
      g.set(i, def.k, Value::num(def.fromNorm(v)));
      t->host.edit(g.write(), "gk:" + std::to_string(i) + ":" + def.k);
      t->turned();
    };
    d->onMenu = [d, t, id = m.id, k = def.k](SkPoint at) {
      if (!d->window()) return;
      const Patch g = Patch::read(t->host.patch());
      const bool on = g.onFront(id, k);
      ui::MenuItem it{on ? "Take Off Front" : "Put on Front", [t, id, k] {
        if (!t->alive.expired()) t->change([&](Patch& q) { return q.toggleFront(id, k); }, "gpos");
      }};
      it.disabled = !on && g.frontItems().size() >= kFront;
      openMenu(*d->window(), {it}, at);
    };
    out.push_back({d, m.id, &q});
  }
}

void StepsView::controls(ui::View* to, const Patch& p, int mod) {
  const Mod& m = p.mods[(size_t)mod];
  auto t = std::make_shared<Tools>(Tools{fHost, fAlive, [this](const std::function<bool(Patch&)>& f, const std::string& key) { change(f, key); }, [this] { refresh(); if (onEdited) onEdited(); }});
  moduleControls(to, m, *kind(m.type), false, t, fDials);
  if (!kind(m.type)->dev) return;
  auto* more = to->add<ui::Button>("All Dials\xE2\x80\xA6");
  more->tip = "Every dial and choice of this device";
  more->onClick = [this, more, id = m.id] {
    const SkRect r = more->winRect();
    if (window()) openAllDials(*window(), fHost, id, {r.left(), r.bottom() + 2}, fAlive, [this] { refresh(); if (onEdited) onEdited(); });
  };
}

namespace {
// every dial of a device in the patch; it closes with a click outside or Esc
class AllDials : public ui::View {
 public:
  AllDials(const GridHost& h, std::string id, std::function<void()> edited) : fHost(h), fId(std::move(id)), fEdited(std::move(edited)) {
    padding(12).gap(10).width(560);
    coversMeters = true;
    movable = false;
    build();
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(x.th.panel2);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), 10, 10), p);
  }
  bool canFocus() const override { return true; }
  std::string describe() const override { return "all dials"; }

 private:
  void build() {
    clearChildren();
    fDials.clear();
    const Patch p = Patch::read(fHost.patch ? fHost.patch() : Value());
    const int i = p.find(fId);
    const Kind* k = i >= 0 ? kind(p.mods[(size_t)i].type) : nullptr;
    if (!k) return;
    add<ui::Label>(k->name, 2, ui::Label::Ink, 600);
    auto t = std::make_shared<Tools>(Tools{fHost, fAlive, [this](const std::function<bool(Patch&)>& f, const std::string& key) {
      Patch q = Patch::read(fHost.patch ? fHost.patch() : Value());
      if (!f(q) || !fHost.edit) return;
      fHost.edit(q.write(), key);
      if (fEdited) fEdited();
      if (key == "g") { build(); relayout(); invalidate(); }
    }, [this] { if (fEdited) fEdited(); }});
    moduleControls(this, p.mods[(size_t)i], *k, true, t, fDials);
  }
  std::shared_ptr<int> fAlive = std::make_shared<int>(0);
  GridHost fHost;
  std::string fId;
  std::function<void()> fEdited;
  std::vector<ModuleDial> fDials;
};
}  // namespace

void openAllDials(ui::Window& w, const GridHost& h, const std::string& id, SkPoint at, std::weak_ptr<int> owner, std::function<void()> onEdited) {
  GridHost safe;
  safe.patch = [f = h.patch, owner] { return owner.expired() || !f ? Value() : f(); };
  safe.edit = [f = h.edit, owner](const Value& g, const std::string& key) { if (!owner.expired() && f) f(g, key); };
  safe.make = h.make;
  w.openLayer(std::make_unique<AllDials>(safe, id, [owner, f = std::move(onEdited)] { if (!owner.expired()) f(); }), at, false, true)->focus();
}

ui::MenuItem devicePresets(const DeviceDef& d, std::function<void(const Value&)> done) {
  ui::MenuItem all{"Presets", {}};
  for (auto& p : d.presets) {
    if (p.twin >= 0) continue;
    auto* to = &all.kids;
    if (!p.folder.empty()) {
      auto it = std::find_if(all.kids.begin(), all.kids.end(), [&](const ui::MenuItem& m) { return !m.kids.empty() && m.label == p.folder; });
      if (it == all.kids.end()) { all.kids.push_back(ui::MenuItem{p.folder, {}}); it = all.kids.end() - 1; }
      to = &it->kids;
    }
    to->push_back({p.name, [&d, &p, done] { done(devicePreset(d, p)); }});
  }
  return all;
}

void StepsView::build(const Patch& p) {
  ++builds;
  fDials.clear();
  fPics.clear();
  fRow->clearChildren();
  const StepList l = readSteps(p);
  const bool both = fHost.make == Make::Instrument && !l.steps.empty();
  auto head = [&](const char* t) { fRow->add<ui::Label>(t, 1, ui::Label::Mut, 600)->lines(1).widthPct(100).shrink(0); };  // it takes the whole line: the steps begin under it
  if (both) {
    head("Notes");
    if (l.notes.empty()) {
      auto* plus = fRow->add<ui::Button>("+ Note step");
      plus->drop();
      plus->tip = "Change notes before they reach the sound";
      plus->onClick = [this, plus] { const SkRect r = plus->winRect(); noteMenu({r.left(), r.bottom() + 2}); };
    }
    row(p, l.notes);
    head("Sound");
  }
  row(p, l.steps);
  if (l.loose || l.steps.empty()) {
    const std::string what = l.steps.empty() ? "No Output yet" : std::to_string(l.loose) + (l.loose == 1 ? " module" : " modules") + " not connected";
    auto* t = fRow->add<ui::Label>(what + ". Cables shows them.", 0, ui::Label::Mut);
    t->lines(2);
  }
  relayout();
  invalidate();
}

void StepsView::row(const Patch& p, const std::vector<grid::Step>& steps) {
  for (size_t n = 0; n < steps.size(); ++n) {
    const grid::Step& s = steps[n];
    const Mod& m = p.mods[(size_t)s.mod];
    const Kind& k = *kind(m.type);
    const bool fed = n > 0;
    if (k.mainIn() >= 0) {
      auto* plus = fRow->add<ui::Button>("+");
      plus->tip = fed ? "Add a step here" : "Choose what comes in here";
      plus->onClick = [this, plus, id = m.id, fed] { const SkRect r = plus->winRect(); addMenu(id, !fed, {r.left(), r.bottom() + 2}); };
    }
    auto* card = fRow->add<Card>(colorOf(k), k.name);
    card->row().gap(12).alignItems(0);
    ui::View* own = card->add<ui::View>();
    own->gap(5);
    ui::View* head = own->add<ui::View>();
    head->row().gap(6).alignItems(1);
    auto* name = head->add<ui::Button>(k.name);
    name->drop();
    name->tip = "Move, remove or modulate this step";
    name->onClick = [this, name, id = m.id] { const SkRect r = name->winRect(); stepMenu(id, {r.left(), r.bottom() + 2}); };
    if (!k.knobs.empty()) {
      auto* pic = head->add<Pic>(m.id, k);
      pic->m = m;
      fPics.push_back(pic);
    }
    controls(own, p, s.mod);
    for (auto& a : s.also) own->add<ui::Label>("Also from " + a, 1, ui::Label::Mut);
    for (auto& q : s.sides) {
      const Mod& x = p.mods[(size_t)q.mod];
      const Kind& xk = *kind(x.type);
      ui::View* side = card->add<ui::View>();
      side->gap(5);
      auto* b = side->add<ui::Button>((q.moves ? "Moved by " : "Mixed with ") + xk.name);
      b->drop();
      b->tip = q.moves ? "What moves this step" : "What is mixed into this step";
      b->onClick = [this, b, id = x.id] {
        if (!window()) return;
        const SkRect r = b->winRect();
        openMenu(*window(), {{"Remove", [this, w = std::weak_ptr<int>(fAlive), id] {
          if (!w.expired()) change([&](Patch& g) { stepRemove(g, id); return true; });
        }}}, {r.left(), r.bottom() + 2});
      };
      controls(side, p, q.mod);
    }
  }
}

void StepsView::noteMenu(SkPoint at) {
  if (!window()) return;
  std::vector<ui::MenuItem> items;
  for (auto& k : kinds())
    if (k.cat == kNotes && passes(k)) items.push_back({k.name, [this, w = std::weak_ptr<int>(fAlive), t = k.type] {
      if (!w.expired()) change([&](Patch& g) { return !noteStep(g, t).empty(); });
    }});
  openMenu(*window(), std::move(items), at);
}

void StepsView::stepMenu(const std::string& id, SkPoint at) {
  if (!window()) return;
  const Patch p = Patch::read(fHost.patch());
  const int me = p.find(id);
  if (me < 0) return;
  const StepList l = readSteps(p);
  std::string before, after;
  const std::vector<grid::Step>& row = l.chainOf(me);
  for (size_t i = 0; i < row.size(); ++i)
    if (row[i].mod == me) {
      if (i > 0) before = p.mods[(size_t)row[i - 1].mod].id;
      if (i + 1 < row.size()) after = p.mods[(size_t)row[i + 1].mod].id;
    }
  auto can = [&](const std::string& a, const std::string& b) { Patch q = p; return !a.empty() && !b.empty() && stepSwap(q, a, b); };
  auto run = [this, w = std::weak_ptr<int>(fAlive)](std::function<bool(Patch&)> f) { return [this, w, f] { if (!w.expired()) change(f); }; };
  std::vector<ui::MenuItem> items;
  ui::MenuItem left{"Move Left", run([before, id](Patch& g) { return stepSwap(g, before, id); })};
  left.disabled = !can(before, id);
  ui::MenuItem right{"Move Right", run([after, id](Patch& g) { return stepSwap(g, id, after); })};
  right.disabled = !can(id, after);
  items.push_back(std::move(left));
  items.push_back(std::move(right));
  ui::MenuItem mod{"Modulate With", {}};
  for (auto& k : kinds())
    if (k.mover() && k.fits(fHost.make)) mod.kids.push_back({k.name, run([id, t = k.type](Patch& g) { return !stepMover(g, id, t).empty(); })});
  mod.disabled = !canMove(p, id);
  items.push_back(std::move(mod));
  if (const Kind* k = kind(p.mods[(size_t)me].type); k->dev)
    if (ui::MenuItem pre = devicePresets(*k->dev, [this, w = std::weak_ptr<int>(fAlive), id](const Value& v) {
          if (!w.expired()) change([&](Patch& g) { const int i = g.find(id); if (i >= 0) g.mods[(size_t)i].raw = fm::objWith(g.mods[(size_t)i].raw, fm::key("p"), v); return i >= 0; });
        }); !pre.kids.empty()) items.push_back(std::move(pre));
  ui::MenuItem del{"Remove Step", run([id](Patch& g) { stepRemove(g, id); return true; })};
  del.danger = true;
  const std::string& t = p.mods[(size_t)me].type;
  del.disabled = t == "in" || t == "nin" || t == "note" || t == "out" || t == "nout";
  items.push_back(std::move(del));
  openMenu(*window(), std::move(items), at);
}

void StepsView::addMenu(const std::string& before, bool source, SkPoint at) {
  if (!window()) return;
  const Patch p = Patch::read(fHost.patch());
  std::vector<ui::MenuItem> items;
  for (size_t c = 0; c < cats().size(); ++c) {
    ui::MenuItem cat{cats()[c].name, {}};
    for (auto& k : kinds()) {
      if (k.cat != (int)c || !k.fits(fHost.make) || !(passes(k) || (source && k.mainIn() < 0 && !k.mover()))) continue;
      Patch q = p;
      if (stepBefore(q, before, k.type).empty()) continue;
      cat.kids.push_back({k.name, [this, w = std::weak_ptr<int>(fAlive), before, t = k.type] {
        if (!w.expired()) change([&](Patch& g) { return !stepBefore(g, before, t).empty(); });
      }});
    }
    if (!cat.kids.empty()) items.push_back(std::move(cat));
  }
  if (items.size() == 1) items = std::vector<ui::MenuItem>(items[0].kids);
  openMenu(*window(), std::move(items), at);
}

void StepsView::paint(SkCanvas* c, const ui::Ctx& x) {
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(ui::withAlpha(x.th.ink, .04f));
  c->drawRRect(SkRRect::MakeRectXY(bounds(), 6, 6), p);
}

}  // namespace fn::dev
