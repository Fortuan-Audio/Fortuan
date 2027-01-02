// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: ready-made tunings, special pitches and your own presets as one quiet menu (Ilja, 30 Dec 2026: other musical traditions
// "without it being in your face", moods, and songs at a certain frequency). The Tuning window has it, and the scale menus of the note
// editor and the keyboard end with one row "Tuning". Every tuning is also a command, so the search finds "maqam", "432" or "horror".
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "../../model/json.h"
#include "../../model/ops.h"
#include "arrange/arrange.h"
#include "clips/clips.h"
#include "core/note_name.h"
#include "core/safe_text.h"
#include "include/core/SkCanvas.h"
#include "keyboard/key_piano.h"
#include "pianoroll/piano_roll.h"
#include "rest/tuning_window.h"
#include "song/tuning.h"

namespace fn::rest {
using fm::Value;
using song::Tuning;
using ui::MenuItem;

namespace {
constexpr const char *kMine = "tuning.mine", *kNew = "tuning.new";  // settings: your presets (a list), the tuning a new song starts with

song::Song* songIn(ui::ArrangeScreen* a) { return a->song() && !a->song()->empty() ? a->song() : nullptr; }
Tuning now(ui::ArrangeScreen* a) { song::Song* S = songIn(a); return S ? Tuning::of(S->value().get("tun")) : Tuning::equal(); }

// one round of the scale as marks; the short ones stand where the usual twelve do
void drawScale(SkCanvas* c, const ui::Ctx& x, const SkRect& r, bool lit, const Tuning& t) {
  SkPaint p;
  p.setAntiAlias(true);
  const float w = r.width() - 2, base = std::round(r.centerY() + 6);
  p.setColor(ui::withAlpha(lit ? x.th.onAccent : x.th.mut, .55f));
  const double round = std::max(1.0, t.round());
  for (int i = 0; i * 100 <= round; ++i) c->drawRect(SkRect::MakeXYWH(r.left() + w * (float)(i * 100 / round), base - 3, 1, 3), p);
  p.setColor(lit ? x.th.onAccent : x.th.accent);
  for (int i = 0; i <= t.steps(); ++i) {
    const double v = i == t.steps() ? round : t.at(i);
    c->drawRect(SkRect::MakeXYWH(r.left() + w * (float)std::clamp(v / round, 0.0, 1.0), base - 12, 1.5f, 8), p);
  }
}
void apply(ui::ArrangeScreen* a, const Tuning& t, const std::function<void()>& after) {
  if (song::Song* S = songIn(a); S && S->setTuning(t.value(), false)) a->edited(true);
  if (after) after();
}
// a scale starts on the song's key; without one on its own usual key, unless the user moved it
int startOf(ui::ArrangeScreen* a, const song::ReadyTuning& r, const Tuning& cur) {
  if (r.key >= 12) return r.key - 12;
  song::Song* S = songIn(a);
  const Value k = S ? S->value().get("prKey") : Value();
  if (k.isObj() && k.get("root").isNum()) return (((int)k.get("root").num()) % 12 + 12) % 12;
  const song::ReadyTuning* was = song::readyTuning(cur.name);
  const bool moved = !cur.usual() && !(was && (was->key >= 12 ? was->key - 12 : std::max(0, was->key)) == cur.root);
  return moved ? cur.root : r.key < 0 ? cur.root : r.key;
}
void choose(ui::ArrangeScreen* a, const song::ReadyTuning& r, const std::function<void()>& after) {
  const Tuning cur = now(a);
  Tuning t = r.make();
  t.root = startOf(a, r, cur);
  t.a4 = cur.a4;
  apply(a, t, after);
}
bool choose(ui::ArrangeScreen* a, const song::ReadyPitch& p, const std::function<void()>& after) {
  Tuning t = now(a);
  if (p.a4 > 0) t.a4 = p.a4;
  else if (t.hear(p.hz) < 0) return false;
  apply(a, t, after);
  return true;
}
bool isAt(const Tuning& cur, const song::ReadyPitch& p) {
  if (p.a4 > 0) return std::fabs(cur.a4 - p.a4) < 1e-6;
  Tuning t = cur;
  return t.hear(p.hz) >= 0 && std::fabs(t.a4 - cur.a4) < 1e-4;
}
std::vector<Value> mine(const TuningKeep& k) {
  std::vector<Value> l;
  Value v;
  std::string err;
  if (k.get && fm::json::read(k.get(kMine), v, err)) for (size_t i = 0; i < v.size() && i < 200; ++i) if (v.at(i).isObj() && v.at(i).get("c").size()) l.push_back(v.at(i));
  return l;
}
void keepMine(const TuningKeep& k, std::vector<Value> l) { k.set(kMine, l.empty() ? "" : fm::json::toText(fm::makeArr(std::move(l)))); }
std::string textOf(const Tuning& t) { const Value v = t.value(); return v.isNull() ? "" : fm::json::toText(v); }

MenuItem scaleRow(const std::string& name, const std::string& what, const Tuning& t, bool on, std::function<void()> run) {
  MenuItem i;
  i.label = name;
  i.sub = what;
  i.check = true;
  i.checked = on;
  i.sideW = 84;
  i.side = [t](SkCanvas* c, const ui::Ctx& x, const SkRect& r, bool lit) { drawScale(c, x, r, lit, t); };
  i.run = std::move(run);
  return i;
}
}  // namespace

std::string tunedKey(const Tuning& t, int key) {
  char b[48];
  const double f = t.hz(key);
  std::snprintf(b, sizeof b, std::fabs(f - std::round(f)) < .005 ? "%.0f" : f < 100 ? "%.2f" : "%.1f", f);
  return noteName(key) + " = " + b + " Hz";
}

void addPitches(std::vector<MenuItem>& to, ui::ArrangeScreen* a, const TuningKeep& keep, std::function<void()> after) {
  const Tuning cur = now(a);
  for (const song::ReadyPitch& p : song::readyPitches()) {
    MenuItem i;
    i.label = p.name;
    i.sub = p.what;
    i.check = true;
    i.checked = isAt(cur, p);
    i.run = [a, p, after] { choose(a, p, after); };
    to.push_back(std::move(i));
  }
  to.push_back({"-"});
  MenuItem o;
  o.label = "Other frequency…";
  o.sub = "Nearest key gets it";
  o.run = [a, keep, after] {
    ui::askText(*a->window(), "Frequency in Hz", "", [a, keep, after](const std::string& s) {
      std::string n = s;
      std::replace(n.begin(), n.end(), ',', '.');
      const double f = std::strtod(n.c_str(), nullptr);
      Tuning t = now(a);
      const int k = t.hear(f);
      if (k < 0) { if (keep.say) keep.say("Type 20 to 20000 Hz"); return; }
      apply(a, t, after);
      if (keep.say) keep.say(tunedKey(t, k));
    });
  };
  to.push_back(std::move(o));
}

void addTunings(std::vector<MenuItem>& to, ui::ArrangeScreen* a, const TuningKeep& keep, std::function<void()> after) {
  const Tuning cur = now(a);
  std::vector<MenuItem> groups;
  for (const song::ReadyTuning& r : song::readyTunings()) {
    MenuItem i = scaleRow(r.name, r.what, r.make(), cur.name == r.name, [a, &r, after] { choose(a, r, after); });
    if (!*r.group) { to.push_back(std::move(i)); continue; }
    if (groups.empty() || groups.back().label != r.group) { MenuItem g; g.label = r.group; groups.push_back(std::move(g)); }
    if (i.checked) groups.back().value = r.name;  // the closed group says which of its scales is on
    groups.back().kids.push_back(std::move(i));
  }
  if (keep.get) {
    MenuItem g, d;
    g.label = "My Tunings";
    d.label = "Delete";
    const std::vector<Value> l = mine(keep);
    for (size_t n = 0; n < l.size(); ++n) {
      const Tuning t = Tuning::of(l[n]);
      const bool on = textOf(t) == textOf(cur);
      if (on) g.value = t.name;
      g.kids.push_back(scaleRow(t.name, "", t, on, [a, t, after] { apply(a, t, after); }));
      MenuItem x;
      x.label = t.name;
      x.run = [keep, name = t.name] { auto m = mine(keep); m.erase(std::remove_if(m.begin(), m.end(), [&](const Value& v) { return v.get("name").str() == name; }), m.end()); keepMine(keep, std::move(m)); };
      d.kids.push_back(std::move(x));
    }
    if (!g.kids.empty()) { g.kids.push_back({"-"}); g.kids.push_back(std::move(d)); groups.push_back(std::move(g)); }
  }
  for (MenuItem& g : groups) to.push_back(std::move(g));
  to.push_back({"-"});
  MenuItem p;
  p.label = "Concert Pitch";
  { char b[24]; std::snprintf(b, sizeof b, "A %.1f", cur.a4); p.value = b; }
  addPitches(p.kids, a, keep, after);
  to.push_back(std::move(p));
  if (!keep.get) return;
  to.push_back({"-"});
  MenuItem s, n;
  s.label = "Save as My Tuning…";
  s.disabled = cur.usual();
  s.run = [a, keep, after] {
    ui::askText(*a->window(), "Name of this tuning", now(a).name, [a, keep, after](const std::string& name) {
      Tuning t = now(a);
      if (name.empty() || t.usual()) return;
      t.name = utf8::cut(name, 60);
      auto m = mine(keep);
      m.erase(std::remove_if(m.begin(), m.end(), [&](const Value& v) { return v.get("name").str() == t.name; }), m.end());
      m.push_back(t.value());
      keepMine(keep, std::move(m));
      apply(a, t, after);
    });
  };
  n.label = "Use for New Songs";
  n.check = true;
  n.checked = keep.get(kNew) == textOf(cur);
  n.run = [a, keep] { const std::string t = textOf(now(a)); keep.set(kNew, keep.get(kNew) == t ? "" : t); };
  to.push_back(std::move(s));
  to.push_back(std::move(n));
}

TuningKeep tuningKeep(AppCore& app) {
  AppCore* ap = &app;
  TuningKeep k;
  k.get = [ap](const char* id) { return ap->frame().prefs.text(id); };
  k.set = [ap](const char* id, const std::string& v) { if (v.empty()) ap->frame().prefs.reset(id); else ap->frame().prefs.set(id, frame::Json(v)); };
  k.say = [ap](const std::string& s) { ap->ui().notify(s, 0); };
  return k;
}

Value withNewTuning(AppCore& app, Value song) {
  const std::string t = app.frame().prefs.text(kNew);
  Value v;
  std::string err;
  if (t.empty() || !song.isObj() || song.get("tun").isObj() || !fm::json::read(t, v, err)) return song;
  const Value tun = Tuning::of(v).value();
  return tun.isNull() ? song : fm::objWith(song, fm::key("tun"), tun);
}

void installTuningMenus(AppCore& app, Reg& C) {
  AppCore* ap = &app;
  ui::ArrangeScreen* a = app.arrangement();
  auto more = [ap, a](std::vector<MenuItem>& to) {
    if (!songIn(a)) return;
    MenuItem t;
    t.label = "Tuning";
    if (const Tuning cur = now(a); !cur.usual()) t.value = cur.name;
    addTunings(t.kids, a, tuningKeep(*ap));
    t.kids.push_back({"-"});
    t.kids.push_back({"Tuning Window…", [ap] { openTuning(*ap); }});
    to.push_back({"-"});
    to.push_back(std::move(t));
  };
  a->pianoRoll()->moreKey = more;
  app.keyPiano()->moreScale = more;
  const auto add = [&](const std::string& id, const std::string& title, const std::string& words, std::function<bool()> run) {
    C(id.c_str(), title.c_str(), "Edit", words.c_str(), [ap, a, run] {
      if (!songIn(a)) { needSong(*ap); return; }
      if (run()) { const Tuning t = now(a); char b[24]; std::snprintf(b, sizeof b, "%.5g", t.a4); ap->ui().notify("Tuning: " + t.name + ", A " + b + " Hz", 0); }
    });
  };
  const auto idOf = [](const std::string& s) { std::string o; for (char c : s) if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) o += c; else if (c >= 'A' && c <= 'Z') o += (char)(c + 32); return o; };
  for (const song::ReadyTuning& r : song::readyTunings())
    add("tuning." + idOf(r.name), std::string("Tuning: ") + r.name, std::string(r.words) + " scale tuning " + r.group, [a, &r] { choose(a, r, nullptr); return true; });
  for (const song::ReadyPitch& p : song::readyPitches())
    add("pitch." + idOf(p.name), std::string("Concert pitch: ") + p.name, std::string(p.what) + " frequency hz tuning vibration a4", [a, p] { return choose(a, p, nullptr); });
}

}  // namespace fn::rest
