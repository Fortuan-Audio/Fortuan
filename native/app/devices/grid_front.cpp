// Fortuan Native: the front of an own device, see grid_front.h.
#include "devices/grid_front.h"
#include "core/safe_text.h"
#include "devices/grid_share.h"

#include <algorithm>
#include <map>
#include <set>

#include "clips/clips.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkRRect.h"
#include "value.h"

namespace fn::dev {
using namespace grid;
using fm::Value;

namespace {
const SkColor kColors[] = {0xffb583ff, 0xff4cc9f0, 0xff3ecf8e, 0xffff9a3c, 0xffff4d6d, 0xfff5c84c};  // colour: the 6 front colours a maker picks, the same in every theme
const char* const kColorNames[] = {"Violet", "Blue", "Green", "Orange", "Red", "Yellow"};
constexpr size_t kMaxMods = 128, kMaxCables = 512;

Value with(const Value& o, const char* k, Value v) {
  return fm::objWith(o.isObj() ? o : fm::ObjBuilder().build(), fm::key(k), std::move(v));
}
int colorOf(const Value& front) {
  const Value c = front.get("color");
  return c.isNum() ? std::clamp((int)c.num(), 0, 5) : 0;
}
// the ids of the modules whose signal reaches an Output
// (an instrument has both kinds: with sound its note steps alone are not enough)
std::set<std::string> heard(const Patch& p, bool sound = false) {
  std::set<std::string> s;
  for (auto& m : p.mods) if (m.type == "out" || (!sound && m.type == "nout")) s.insert(m.id);
  for (bool more = true; more;) {
    more = false;
    for (auto& k : p.cables) if (s.count(k.b) && s.insert(k.a).second) more = true;
  }
  return s;
}
bool wired(const Patch& p, const std::string& type) {
  const std::set<std::string> s = heard(p);
  return std::any_of(p.mods.begin(), p.mods.end(), [&](const Mod& m) { return m.type == type && s.count(m.id); });
}
// anything but the Output feeds the Output
bool feeds(const Patch& p, bool sound = false) {
  const std::set<std::string> s = heard(p, sound);
  return std::any_of(p.mods.begin(), p.mods.end(), [&](const Mod& m) { return m.type != "out" && m.type != "nout" && s.count(m.id); });
}
}  // namespace

std::vector<std::string> deviceProblems(const Value& g, Make make) {
  const Patch p = Patch::read(g);
  std::vector<std::string> out;
  if (!feeds(p, make == Make::Instrument)) out.push_back(make == Make::Notes ? "Nothing reaches Notes Out" : "Nothing reaches Output");
  else if (make == Make::Effect && !wired(p, "in")) out.push_back("Track's sound is not used");
  else if (make == Make::Notes && !wired(p, "nin")) out.push_back("Track's notes are not used");
  for (auto& m : p.mods) if (m.type == "samp" && m.raw.get("p").get("buf").str().empty()) { out.push_back("Sample has no sound"); break; }
  if (p.front.get("name").str().empty()) out.push_back("No name");
  if (p.frontItems().empty()) out.push_back("No dials on front");
  return out;
}

Value deviceFix(const Value& g, Make make) {
  Patch p = Patch::read(g);
  auto first = [&p](const char* type) {
    for (auto& m : p.mods) if (m.type == type) return m.id;
    const int i = p.add(type, p.mods.empty() ? 0 : p.bounds().right() / kCell + 1, 1);
    return i < 0 ? std::string() : p.mods[i].id;
  };
  if (make != Make::Instrument && !feeds(p)) {  // the track's sound, or its notes, straight through
    const std::string in = first(make == Make::Notes ? "nin" : "in"), o = first(make == Make::Notes ? "nout" : "out");
    if (!in.empty() && !o.empty()) p.plug(in, 0, o, 0);
  }
  if (p.front.get("name").str().empty()) p.front = with(p.front, "name", Value::str(make == Make::Notes ? "My note effect" : make == Make::Effect ? "My effect" : "My instrument"));
  if (p.frontItems().empty()) {
    const std::set<std::string> s = heard(p);
    for (auto& m : p.mods) {  // one dial of each module that is heard, four at most
      const Kind* k = kind(m.type);
      if (!k || m.type == "out" || !s.count(m.id) || p.frontItems().size() >= 4) continue;
      for (auto& q : k->knobs)
        if (q.number()) { p.toggleFront(m.id, q.p.k); break; }
    }
    for (auto& m : p.mods)  // only the Output has a dial: its level
      if (m.type == "out" && p.frontItems().empty()) p.toggleFront(m.id, "lvl");
  }
  return p.write();
}

SkColor frontColor(const Value& front) { return kColors[colorOf(front)]; }

std::string deviceText(const Value& song, Make make, const SoundText& soundOut, const std::string& demo) {
  if (!song.isObj()) return {};
  Value g = song;
  const Value front = cleanFront(song.get("front"));  // without what only this song needs to know
  if (front.isObj()) g = with(g, "front", front);
  fm::ObjBuilder o;
  o.set(fm::key("fortuan"), Value::str("device"));
  o.set(fm::key("v"), Value::num(1));
  o.set(fm::key("kind"), Value::str(make == Make::Notes ? "notes" : make == Make::Effect ? "effect" : "instrument"));
  // what a page of devices shows without looking into the patch
  for (auto& [to, from] : {std::pair{"name", "name"}, {"maker", "maker"}, {"text", "text"}, {"from", "from"}, {"license", "lic"}})
    if (const Value v = front.get(from); v.isStr() || v.isArr()) o.set(fm::key(to), v);
  if (!demo.empty()) o.set(fm::key("demo"), Value::str(demo));
  o.set(fm::key("g"), g);
  if (soundOut) {
    fm::ObjBuilder all;
    std::set<std::string> in;
    for (auto& m : Patch::read(g).mods) {
      const std::string id(m.raw.get("p").get("buf").str());
      if (id.empty() || !in.insert(id).second) continue;
      if (std::string s = soundOut(id); !s.empty()) all.set(fm::key(id), Value::str(s)); else in.erase(id);
    }
    if (!in.empty()) o.set(fm::key("sounds"), all.build());
  }
  return fm::json::toText(o.build());
}

std::optional<Make> deviceKind(const std::string& text) {
  Value j;
  std::string err;
  if (text.size() > kDeviceBytes || !fm::json::read(text, j, err) || j.get("fortuan").str() != "device") return {};
  const std::string_view is = j.get("kind").str();
  return is == "notes" ? Make::Notes : is == "effect" ? Make::Effect : Make::Instrument;
}

Value deviceFrom(const std::string& text, Make make, std::string* why, const SoundText& soundIn) {
  auto no = [&](const char* w) {
    if (why) *why = w;
    return Value();
  };
  Value j;
  std::string err;
  if (text.size() > kDeviceBytes || !fm::json::read(text, j, err) || j.get("fortuan").str() != "device") return no("This is not a device file.");
  if (j.get("v").num() != 1) return no("This device was made with a newer Fortuan.");
  const std::string_view is = j.get("kind").str();
  if (const Make m = is == "notes" ? Make::Notes : is == "effect" ? Make::Effect : Make::Instrument; m != make)
    return no(m == Make::Notes ? "This is a note effect. Open it in a Grid Notes device." : m == Make::Effect ? "This is an effect. Open it in a Grid FX device." : "This is an instrument. Open it in a Grid track.");
  const Value g = j.get("g");
  if (!g.get("mods").isArr() || !g.get("cables").isArr() || g.get("mods").size() > kMaxMods || g.get("cables").size() > kMaxCables)
    return no("This device file is damaged.");
  Patch p = Patch::read(g);
  std::map<std::string, std::string> here;  // the file's sounds under the names this song gives them
  for (size_t i = 0; i < p.mods.size(); ++i) {
    const std::string id(p.mods[i].raw.get("p").get("buf").str());
    if (id.empty() || !soundIn) continue;
    if (!here.count(id)) { const Value s = j.get("sounds").get(id); here[id] = s.isStr() ? soundIn(std::string(s.str())) : std::string(); }
    p.set((int)i, "buf", Value::str(here[id]));
  }
  p.front = cleanFront(p.front);
  if (!p.front.isObj()) p.front = fm::ObjBuilder().build();
  p.front = with(p.front, "was", p.front.get("name").isStr() ? p.front.get("name") : Value::str(""));  // whose it is, until it is changed
  p.front = with(p.front, "mark", Value::str(deviceMark(p)));
  return p.write();
}

FrontView::FrontView(GridHost host, bool inWindow) : fHost(std::move(host)), fWindow(inWindow) {
  row().padding(6, 10).gap(12).alignItems(1);
  build();
}

void FrontView::write(Patch p, const std::string& key) {
  if (fHost.edit) fHost.edit(p.write(), key);
  refresh();
  if (onEdited) onEdited();
}

void FrontView::refresh() {
  const Patch p = Patch::read(fHost.patch ? fHost.patch() : Value());
  std::string shape = std::string(p.front.get("name").str()) + "\n" + std::to_string(colorOf(p.front)) + std::string(p.front.get("scr").str());
  fLook = p.front;
  const auto items = p.frontItems();
  for (auto& f : items) shape += "\n" + f.m + " " + f.k + " " + f.n;
  if (shape != fShape) {
    const size_t had = fCount;
    build();
    if ((had == 0) != (fCount == 0) && onFrontChanged) onFrontChanged();
    return;
  }
  for (size_t i = 0; i < items.size() && i < fDials.size(); ++i) {
    const Mod& m = p.mods[p.find(items[i].m)];
    const Knob& q = *kind(m.type)->knob(items[i].k);
    if (!fDials[i]->held()) fDials[i]->setValue((float)q.p.toNorm(m.num(q)));
  }
  invalidate();
}

void FrontView::build() {
  clearChildren();
  fDials.clear();
  fScreen = nullptr;
  const Patch p = Patch::read(fHost.patch ? fHost.patch() : Value());
  const auto items = p.frontItems();
  fCount = items.size();
  fColor = kColors[colorOf(p.front)];
  std::string name(p.front.get("name").str());
  fShape = name + "\n" + std::to_string(colorOf(p.front)) + std::string(p.front.get("scr").str());
  fLook = p.front;
  for (auto& f : items) fShape += "\n" + f.m + " " + f.k + " " + f.n;

  ui::View* left = add<ui::View>();
  left->gap(4).width(124).shrink(0);
  if (fWindow && items.empty()) left->row().width(230);  // the front is one line high
  auto* title = left->add<ui::Button>(name.empty() ? std::string("Name Device") : name);
  title->tip = "Rename this device";
  title->onClick = [this, name] {
    if (!window()) return;
    ui::askText(*window(), "Device name", name, [this, w = std::weak_ptr<int>(fAlive)](const std::string& n) {
      if (w.expired()) return;
      Patch q = Patch::read(fHost.patch());
      q.front = with(q.front, "name", Value::str(n.substr(0, 40)));
      write(q, "gpos");
    });
  };
  auto* file = left->add<ui::Button>("Device\xE2\x80\xA6");
  file->tip = "Colour, picture, share, open a device file";
  file->onClick = [this, file] { const SkRect r = file->winRect(); fileMenu({r.left(), r.bottom() + 2}); };
  if (!fWindow) {
    auto* in = left->add<ui::Button>("Inside", [this] { if (fHost.bigEditor) fHost.bigEditor(); });
    in->tip = "Open patch behind this front";
  }

  if (const std::string scr(p.front.get("scr").str()); !scr.empty() && (fWindow || items.size() <= 5)) fScreen = add<FrontScreen>(scr, fColor);
  if (items.empty()) {
    auto* hint = add<ui::Label>("Right-click a dial in the patch and pick Put on Front. Or drag it up to here.", 0, ui::Label::Mut);
    hint->lines(2).grow().shrink(1);
  }
  for (auto& f : items) {
    const Mod& m = p.mods[p.find(f.m)];
    const Knob& q = *kind(m.type)->knob(f.k);
    const ParamDef def = q.p;
    auto* d = add<ui::Dial>(f.n, ui::Dial::kStd);
    d->color = fColor;
    d->defaultValue = (float)def.toNorm(def.def);
    d->setValue((float)def.toNorm(m.num(q)));
    d->format = [def](float t) { return def.format(def.fromNorm(t)); };
    d->refresh();
    d->onChange = [this, id = f.m, def](float t) {
      Patch g = Patch::read(fHost.patch());
      const int i = g.find(id);
      if (i < 0) return;
      g.set(i, def.k, Value::num(def.fromNorm(t)));
      if (fHost.edit) fHost.edit(g.write(), "gk:" + std::to_string(i) + ":" + def.k);
      if (onEdited) onEdited();
    };
    d->onMenu = [this, id = f.m, k = def.k](SkPoint at) { dialMenu(id, k, at); };
    fDials.push_back(d);
  }
  invalidate();
}

void FrontView::dialMenu(const std::string& m, const std::string& k, SkPoint at) {
  if (!window()) return;
  auto change = [this, w = std::weak_ptr<int>(fAlive), m, k](int how, const std::string& name) {
    if (w.expired()) return;
    Patch q = Patch::read(fHost.patch());
    auto items = q.frontItems();
    const auto it = std::find_if(items.begin(), items.end(), [&](const Patch::Front& f) { return f.m == m && f.k == k; });
    if (it == items.end()) return;
    const size_t i = (size_t)(it - items.begin());
    if (how == 0) it->n = utf8::cut(name, 16);
    else if (how < 0 && i > 0) std::swap(items[i], items[i - 1]);
    else if (how == 1 && i + 1 < items.size()) std::swap(items[i], items[i + 1]);
    else if (how == 2) items.erase(it);
    q.setFront(items);
    write(q, "gpos");
  };
  std::string now;
  for (auto& f : Patch::read(fHost.patch()).frontItems()) if (f.m == m && f.k == k) now = f.n;
  std::vector<ui::MenuItem> items;
  items.push_back({"Rename\xE2\x80\xA6", [this, change, now] {
    if (window()) ui::askText(*window(), "Dial name", now, [change](const std::string& n) { change(0, n); });
  }});
  items.push_back({"Move Left", [change] { change(-1, {}); }});
  items.push_back({"Move Right", [change] { change(1, {}); }});
  items.push_back({"Take Off Front", [change] { change(2, {}); }});
  openMenu(*window(), items, at);
}

void FrontView::fileMenu(SkPoint at) {
  if (!window()) return;
  std::vector<ui::MenuItem> items;
  const int now = colorOf(Patch::read(fHost.patch()).front);
  for (int i = 0; i < 6; ++i) {
    ui::MenuItem it{kColorNames[i], [this, i] {
      Patch q = Patch::read(fHost.patch());
      q.front = with(q.front, "color", Value::num(i));
      write(q, "gpos");
    }};
    it.checked = i == now;
    items.push_back(std::move(it));
  }
  auto set = [this](const char* k, std::string v) {
    return [this, k, v] {
      Patch q = Patch::read(fHost.patch());
      q.front = with(q.front, k, Value::str(v));
      if (std::string(k) == "pic" && v != "photo") q.front = with(q.front, "photo", Value::str(""));
      write(q, "gpos");
    };
  };
  const Value front = Patch::read(fHost.patch()).front;
  auto choices = [&](const char* title, const char* k, const char* const (&ids)[4], const char* const (&names)[4]) {
    ui::MenuItem m{title, {}};
    for (int i = 0; i < 4; ++i) {
      ui::MenuItem it{names[i], set(k, ids[i])};
      it.check = true;
      it.checked = front.get(k).str() == ids[i];
      m.kids.push_back(std::move(it));
    }
    return m;
  };
  ui::MenuItem colors{"Colour", {}};
  std::swap(colors.kids, items);
  items.push_back(std::move(colors));
  ui::MenuItem pic = choices("Picture", "pic", kPictures, {"None", "Dunes", "Moon", "Waves"});
  if (deviceMaker().loadPhoto) {
    ui::MenuItem own{"Own Picture\xE2\x80\xA6", [this, w = std::weak_ptr<int>(fAlive)] {
      deviceMaker().loadPhoto([this, w](const std::string& jpeg) {
        if (w.expired() || jpeg.empty()) return;
        Patch q = Patch::read(fHost.patch());
        q.front = with(with(q.front, "pic", Value::str("photo")), "photo", Value::str(jpeg));
        write(q, "gpos");
      });
    }};
    own.check = true;
    own.checked = front.get("pic").str() == "photo";
    pic.kids.push_back(std::move(own));
  }
  items.push_back(std::move(pic));
  items.push_back(choices("Moving Screen", "scr", kScreens, {"None", "Wave", "Rings", "Bars"}));
  items.push_back({"Check Device", [this] { check(); }});
  if (fHost.saveFile) items.push_back({"Share Device\xE2\x80\xA6", [this, w = std::weak_ptr<int>(fAlive)] {
    if (window()) openShare(*window(), fHost, w, [this] { refresh(); if (onEdited) onEdited(); });
  }});
  if (fHost.saveFile) items.push_back({"Save Device as File\xE2\x80\xA6", [this] { save(); }});
  if (deviceMaker().keep) items.push_back({"Keep in My Devices", [this] {
    const Value g = fHost.patch();
    deviceMaker().keep(std::string(g.get("front").get("name").str()), deviceText(g, fHost.make, fHost.soundOut));
  }});
  if (fHost.openFile) items.push_back({"Open Device File\xE2\x80\xA6", [this, w = std::weak_ptr<int>(fAlive)] {
    fHost.openFile([this, w](const std::string& text) {
      if (w.expired()) return;
      std::string why;
      if (const auto is = deviceKind(text); is && *is != fHost.make && deviceMaker().open) { deviceMaker().open(text); return; }  // another kind goes where it belongs
      const Value g = deviceFrom(text, fHost.make, &why, fHost.soundIn);
      if (g.isObj()) { if (fHost.edit) fHost.edit(g, "g"); refresh(); }
      else if (window()) ui::openDialog(*window(), "Can't open device", why, {"OK"}, [](int) {});
    });
  }});
  openMenu(*window(), items, at);
}

void FrontView::save() {
  auto write = [this](const GridHost& host) {
    const Value g = host.patch();
    const std::string name(g.get("front").get("name").str());
    const std::string text = deviceText(g, host.make, host.soundOut);
    if (text.size() > kDeviceBytes) { if (window()) ui::openDialog(*window(), "Can't save device", "Its sounds are too long for one file. Use shorter ones.", {"OK"}, [](int) {}); return; }
    host.saveFile(name.empty() ? "My device" : name, text);
  };
  const std::vector<std::string> bad = deviceProblems(fHost.patch(), fHost.make);
  if (bad.empty() || !window()) { write(fHost); return; }
  std::string text;
  for (auto& s : bad) text += (text.empty() ? "" : "\n") + s;
  ui::openDialog(*window(), "Check device", text, {"Fix and save", "Save anyway", "Cancel"},
                 [this, write, w = std::weak_ptr<int>(fAlive)](int i) {
    if (w.expired() || i < 0 || i > 1) return;
    if (i == 0 && fHost.edit) { fHost.edit(deviceFix(fHost.patch(), fHost.make), "g"); refresh(); }
    write(fHost);
  });
}

void FrontView::check() {
  if (!window()) return;
  const std::vector<std::string> bad = deviceProblems(fHost.patch(), fHost.make);
  if (bad.empty()) { ui::openDialog(*window(), "Check device", "Ready to share", {"OK"}, [](int) {}); return; }
  std::string text;
  for (auto& s : bad) text += (text.empty() ? "" : "\n") + s;
  ui::openDialog(*window(), "Check device", text, {"Fix", "Cancel"}, [this, w = std::weak_ptr<int>(fAlive)](int i) {
    if (w.expired() || i != 0 || !fHost.edit) return;
    fHost.edit(deviceFix(fHost.patch(), fHost.make), "g");
    refresh();
  });
}

void FrontView::heard(const std::vector<NoteIn>& in, float level, bool stopped) {
  if (fScreen) fScreen->heard(in, level, stopped);
}

void FrontView::paint(SkCanvas* c, const ui::Ctx& x) {
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(x.th.panel);
  c->drawRRect(SkRRect::MakeRectXY(bounds(), 6, 6), p);
  if (!fLook.get("pic").str().empty()) {  // under a veil: the names on it stay readable
    SkAutoCanvasRestore keep(c, true);
    c->clipRRect(SkRRect::MakeRectXY(bounds(), 6, 6), true);
    drawFrontPicture(c, bounds(), fLook, fColor);
    p.setColor(ui::withAlpha(x.th.panel, .55f));
    c->drawRect(bounds(), p);
  }
  p.setColor(ui::withAlpha(fColor, .10f));
  c->drawRRect(SkRRect::MakeRectXY(bounds(), 6, 6), p);
  p.setColor(fColor);
  c->drawRect(SkRect::MakeXYWH(6, 0, bounds().width() - 12, 2), p);
}

}  // namespace fn::dev
