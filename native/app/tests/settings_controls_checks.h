// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Every control of every Settings page, worked with the pointer (Ilja, 28 Dec 2026: "go through every setting in the software
// and the OS and make sure each one works and its number updates"). No list of rows is kept here: the pages are walked, so a
// new row is checked without a line added. Included by settings_test.cpp after Rig.
//   For every slider, switch, choice and number on a page: working it changes a setting, the control then says what is
//   stored, and what is on the screen (only the dirty parts painted anew) is what a whole new drawing would show.
#pragma once
#include <type_traits>

namespace {

// the app is built without RTTI: a control says what it is (View::describe)
template <class T> T* as(View* v) {
  const std::string d = v->describe();
  bool is = false;
  if constexpr (std::is_same_v<T, ui::Slider>) is = d == "Slider";
  else if constexpr (std::is_same_v<T, ui::Toggle>) is = d == "switch";
  else if constexpr (std::is_same_v<T, ui::NumberField>) is = d == "number";
  else if constexpr (std::is_same_v<T, SegRow>) is = d.rfind("choice ", 0) == 0;
  else is = d == "scroll";
  return is ? static_cast<T*>(v) : nullptr;
}

void collect(View* v, std::vector<View*>& out) {
  if (v->hidden()) return;
  if (as<ui::Slider>(v) || as<ui::Toggle>(v) || as<ui::NumberField>(v) || as<SegRow>(v)) out.push_back(v);
  for (auto& k : v->children()) collect(k.get(), out);
}

// the row a control stands in, by name; "" = a control of a page's own
std::string rowOf(View* v, const std::set<std::string>& names) {
  for (View* p = v->parent(); p; p = p->parent())
    if (const std::string d = p->describe(); names.count(d)) return d;
  return "";
}

void intoSight(Rig& r, View* v) {
  for (View* p = v->parent(); p; p = p->parent())
    if (auto* s = as<ui::ScrollView>(p)) {
      const SkRect a = s->winRect(), b = v->winRect();
      if (b.top() < a.top() + 4) s->scrollTo(s->offset() - (a.top() + 40 - b.top()));
      else if (b.bottom() > a.bottom() - 4) s->scrollTo(s->offset() + (b.bottom() - a.bottom() + 40));
      r.settle(0.2);
      return;
    }
}

// the rows of that name, top to bottom (not what stands inside one: its label says the name too)
void named(View* v, const std::string& name, std::vector<View*>& out) {
  if (v->hidden()) return;
  if (v->describe() == name) { out.push_back(v); return; }
  for (auto& k : v->children()) named(k.get(), name, out);
}

// what the screen shows inside `area` is what drawing everything anew shows there
bool painted(Rig& r, SkRect area) {
  r.settle(0.6);
  SkPixmap pm;
  if (!r.surf->peekPixels(&pm)) return true;
  SkIRect a = area.roundOut();
  if (!a.intersect(SkIRect::MakeWH(r.W, r.H))) return true;
  std::vector<uint32_t> was;
  for (int y = a.top(); y < a.bottom(); ++y) for (int x = a.left(); x < a.right(); ++x) was.push_back(*pm.addr32(x, y));
  SkBitmap before;
  before.allocPixels(pm.info());
  before.writePixels(pm);
  r.app->draw(r.surf->getCanvas(), r.W, r.H, 1, r.now, true);
  size_t i = 0, off = 0;
  for (int y = a.top(); y < a.bottom(); ++y)
    for (int x = a.left(); x < a.right(); ++x, ++i) {
      const uint32_t n = *pm.addr32(x, y);
      int d = 0;
      for (int s = 0; s < 32; s += 8) d = std::max(d, std::abs((int)((n >> s) & 255) - (int)((was[i] >> s) & 255)));
      off += d > 24;
    }
  if (off >= 12) {  // both pictures, to see what was left behind
    static int n = 0;
    std::printf("     differs in %zu points of %d x %d at %d,%d: stale-%d.png, anew-%d.png\n", off, a.width(), a.height(), a.left(), a.top(), n, n);
    SkFILEWStream f((r.out + "/stale-" + std::to_string(n) + ".png").c_str()), g((r.out + "/anew-" + std::to_string(n) + ".png").c_str());
    SkPngEncoder::Encode(&f, before.pixmap(), {});
    SkPngEncoder::Encode(&g, pm, {});
    ++n;
  }
  return off < 12;
}

void testEveryControl(const std::string& out) {
  const std::string dir = (fs::path(out) / "state" / "every").string();
  fs::remove_all(dir);
  Rig r(dir, out);
  r.W = 1100; r.H = 920;
  r.surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(r.W, r.H, SkColorSpace::MakeSRGB()));
  auto& P = r.fr().prefs;
  P.set("general.splash", Json(false));
  r.app->newSong("");
  r.settle(0.3);
  std::set<std::string> names;
  for (auto& t : settingsSchema()) for (auto& row : t.rows) if (row.kind != SettingRow::Header) names.insert(row.label);
  std::vector<std::string> changed;
  const int obs = P.observe([&](const std::string& id) { changed.push_back(id); });
  int worked = 0, inert = 0, wrong = 0, stale = 0;
  auto send = [&](PointerEvent::Kind k, float x, float y) { r.app->pointer({k, x, y, 0, 1, 0}); r.frame(); };
  for (auto& t : settingsSchema()) {
    if (const char* only = std::getenv("ONLY"); only && t.id != only) continue;
    const auto subs = settingSubPages(t.id);
    for (size_t sub = 0; sub < std::max<size_t>(1, subs.size()); ++sub) {
      const std::string page = t.title + (subs.empty() ? std::string() : " > " + subs[sub]);
      auto open = [&]() -> View* {
        r.closeAll();
        P.run["settings.page." + std::to_string(&t - settingsSchema().data())] = (int)sub;
        View* set = openSettings(r.win(), P, nullptr, t.id);
        r.settle(0.4);
        return set;
      };
      std::vector<View*> ctls;
      collect(open(), ctls);
      const size_t n = ctls.size();
      std::printf("     %s: %zu controls\n", page.c_str(), n);
      for (size_t i = 0; i < n; ++i) {
        ctls.clear();
        View* set = open();  // a change can rebuild a page: every control is found anew
        collect(set, ctls);
        if (i >= ctls.size()) break;
        View* v = ctls[i];
        if (!v->enabled()) continue;
        intoSight(r, v);
        const std::string row = rowOf(v, names);
        const std::string who = page + ": " + (row.empty() ? v->describe() + " " + std::to_string(i) : row);
        changed.clear();
        auto bad = [&](const std::string& what) { ++wrong; std::printf("FAIL %s: %s\n", who.c_str(), what.c_str()); };
        auto look = [&](SkRect a) { if (!painted(r, a)) { ++stale; std::printf("FAIL %s: the screen still shows the old value\n", who.c_str()); } };
        if (auto* s = as<ui::Slider>(v)) {
          const SkRect w = s->winRect(), b = s->bar();
          const float y = w.top() + b.centerY(), v0 = s->value();
          auto at = [&](float f) { return w.left() + b.left() + f * b.width(); };
          const float from = v0 < 0.5f ? 0.3f : 0.6f, to = v0 < 0.5f ? 0.65f : 0.15f;
          const std::string before = s->read();
          auto id = [&] {  // the setting the drag changed (others can follow it: a switch of the glass, a window's place)
            for (auto& c : changed) if (c == "performance.speed") return c;  // it sets three others, which are told first
            for (auto& c : changed) if (auto* f = findSetting(c); f && f->label == row) return c;  // the row's own, before one that follows it
            for (auto& c : changed) if (findSetting(c)) return c;
            return std::string();
          };
          auto says = [&](ui::Slider* sl, const char* when) {
            const std::string k = id();
            if (k.empty() || row.empty()) return;
            const std::string want = settingText(k, P.get(k)), has = sl->read().empty() ? sl->numberText() : sl->read();
            if (has != want) bad(std::string(when) + " it says '" + has + "', stored is '" + want + "'");
          };
          send(PointerEvent::Move, at(from), y);
          send(PointerEvent::Down, at(from), y);
          send(PointerEvent::Move, at((from + to) / 2), y);
          send(PointerEvent::Move, at(to), y);
          const bool resizes = row == "Interface size";  // its value counts when let go, and the window takes its new size
          if (!resizes && !id().empty()) { says(s, "while dragged"); look(w); }
          send(PointerEvent::Up, at(to), y);
          if (changed.empty()) { ++inert; std::printf("     %s: dragging it changes no setting (was '%s')\n", who.c_str(), before.c_str()); continue; }
          r.settle(0.3);
          ctls.clear();
          collect(set, ctls);
          if (auto* now = i < ctls.size() ? as<ui::Slider>(ctls[i]) : nullptr) { says(now, "let go"); look(now->winRect()); }
          if (resizes) P.reset("look.zoom");
        } else if (auto* tg = as<ui::Toggle>(v)) {
          const bool was = tg->on();
          r.click(v);
          r.settle(0.3);
          ctls.clear();
          if (changed.empty()) { ++inert; std::printf("     %s: a click changes no setting\n", who.c_str()); continue; }
          const std::string id = changed.front();
          collect(set, ctls);
          if (i < ctls.size())
            if (auto* now = as<ui::Toggle>(ctls[i])) {
              if (findSetting(id) && now->on() != P.flag(id)) bad("the switch and the stored value differ");
              else if (now->on() == was) bad("the switch did not turn");
              else look(now->winRect());
            }
        } else if (auto* seg = as<SegRow>(v)) {
          const SettingRow* sr = nullptr;
          for (auto& o : t.rows) if (o.kind == SettingRow::Choice && o.label == row && P.get(o.id).str() == seg->value()) { sr = &o; break; }
          if (!sr) continue;
          for (auto& o : sr->options) {
            const std::string val = o.substr(0, o.find('|'));
            if (val == seg->value()) continue;
            seg->pick(val);
            r.settle(0.2);
            ctls.clear();
            collect(set, ctls);
            auto* now = i < ctls.size() ? as<SegRow>(ctls[i]) : nullptr;
            for (View* c : ctls)  // a pick can show or hide rows: the row is found by its name, not its place
              if (auto* sg = as<SegRow>(c); sg && rowOf(c, names) == row) { now = sg; break; }
            if (P.text(sr->id) != val && now && now->value() == P.text(sr->id)) std::printf("     %s: %s is not taken here, stays on %s\n", who.c_str(), val.c_str(), now->value().c_str());
            else if (P.text(sr->id) != val) bad("picking " + val + " stores '" + P.text(sr->id) + "'");
            else if (now && now->value() != val) bad("picked " + val + ", shows " + now->value());
            else if (now) look(now->winRect());
            break;
          }
        } else if (auto* num = as<ui::NumberField>(v)) {
          const SkRect w = v->winRect();
          const double was = num->value();
          send(PointerEvent::Move, w.centerX(), w.centerY());
          send(PointerEvent::Down, w.centerX(), w.centerY());
          send(PointerEvent::Move, w.centerX(), w.centerY() - 30);
          send(PointerEvent::Move, w.centerX(), w.centerY() + (was > 0 ? 60 : -60));
          send(PointerEvent::Up, w.centerX(), w.centerY() + (was > 0 ? 60 : -60));
          if (changed.empty()) { ++inert; std::printf("     %s: dragging the number changes no setting\n", who.c_str()); continue; }
          const std::string id = changed.back();
          if (findSetting(id) && std::fabs(num->value() - P.number(id)) > 1e-6) bad("the number differs from the stored one");
          else look(num->winRect());
        } else {
          continue;
        }
        ++worked;
      }
      // changed from elsewhere (a key, a menu, another window): every row of the page says the new value
      View* set = open();
      for (auto& row : t.rows) {
        if (!hasValue(row) || row.id == "look.zoom" || row.id.rfind("glass.", 0) == 0) continue;
        if (!subs.empty() && settingSubPage(t.id, row.id) != (int)sub) continue;
        int nth = 0;  // rows can share a name ("Speed"): the same one among those of this page
        for (auto& o : t.rows) {
          if (&o == &row) break;
          if (o.label == row.label && (subs.empty() || settingSubPage(t.id, o.id) == (int)sub)) ++nth;
        }
        auto find = [&]() -> View* {
          std::vector<View*> all;
          named(set, row.label, all);
          return nth < (int)all.size() ? all[(size_t)nth] : nullptr;
        };
        View* rv = find();
        if (!rv) continue;
        intoSight(r, rv);
        const Json other = otherValue(row);
        P.set(row.id, other);
        r.settle(0.3);
        rv = find();
        if (rv) {
          std::vector<View*> in;
          collect(rv, in);
          for (View* c : in) {
            if (auto* s = as<ui::Slider>(c); s && s->read() != settingText(row.id, P.get(row.id))) {
              ++wrong;
              std::printf("FAIL %s: %s set from elsewhere says '%s', stored is '%s'\n", page.c_str(), row.label.c_str(), s->read().c_str(), settingText(row.id, P.get(row.id)).c_str());
            }
            if (!painted(r, c->winRect())) { ++stale; std::printf("FAIL %s: %s set from elsewhere is not drawn anew\n", page.c_str(), row.label.c_str()); }
          }
        }
        P.reset(row.id);
        r.settle(0.2);
      }
    }
  }
  P.unobserve(obs);
  r.closeAll();
  check(worked > 100, "Every control: " + std::to_string(worked) + " worked with the pointer, " + std::to_string(inert) + " change no setting");
  check(wrong == 0, "Every control says what is stored (" + std::to_string(wrong) + " wrong)");
  check(stale == 0, "Every control is drawn anew when its value changes (" + std::to_string(stale) + " stale)");
  r.fr().shutdown();
}

// A switch or choice changed while the app runs shows what a start with that value shows. Catches a setting that is stored and
// read but not listened for, so that it only "works" after a restart (Words on transport bar, 30 Dec 2026).
void testLive(const std::string& out) {
  const std::string root = (fs::path(out) / "state" / "live").string();
  auto start = [&](const std::string& dir, const std::string& id, const Json& v) {
    fs::remove_all(dir);
    fs::create_directories(dir);
    {
      Prefs p(dir);
      defineSettings(p);
      p.set("setup.done", Json("done"));
      p.set("general.splash", Json(false));
      p.set("look.reduceMotion", Json(true));  // no picture taken half way through a fade
      p.set("look.sketches", Json(false));     // a different drawing each time
      if (!id.empty()) p.set(id, v);
      p.save();
    }
    auto r = std::make_unique<Rig>(dir, out);
    r->fr().prefs.load();
    r->app->newSong("beat", 128);
    r->fr().showStartup();
    r->settle(6);  // notices are gone
    // Without a sound card no level lines come, so the Mixer button draws its first columns only after a change: one and back
    // here, else every row that lays the bar out anew looks different from a start (11 did, 2 Jan 2027)
    if (id != "look.barWords") {
      r->fr().prefs.set("look.barWords", Json(true));
      r->settle(0.4);
      r->fr().prefs.reset("look.barWords");
    } else {
      r->fr().prefs.set("look.barIslands", Json(true));
      r->settle(0.4);
      r->fr().prefs.reset("look.barIslands");
    }
    r->settle(1);
    return r;
  };
  auto picture = [](Rig& r) {
    r.app->draw(r.surf->getCanvas(), r.W, r.H, 1, r.now, true);
    SkPixmap pm;
    r.surf->peekPixels(&pm);
    std::vector<uint32_t> v((size_t)r.W * r.H);
    for (int y = 0; y < r.H; ++y) std::memcpy(&v[(size_t)y * r.W], pm.addr32(0, y), (size_t)r.W * 4);
    return v;
  };
  auto differ = [](const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    size_t n = 0;
    for (size_t i = 0; i < a.size(); ++i)
      for (int s = 0; s < 32; s += 8)
        if (std::abs((int)((a[i] >> s) & 255) - (int)((b[i] >> s) & 255)) > 24) { ++n; break; }
    return n;
  };
  // one app at a time: what a part keeps outside its app (a look shared by all) must not come from another one
  const auto plain = picture(*start(root + "/a", "", Json()));
  const auto again = picture(*start(root + "/b", "", Json()));
  const size_t noise = differ(plain, again);
  std::printf("     two starts differ in %zu points\n", noise);
  int seen = 0, late = 0;
  for (auto& t : settingsSchema())
    for (auto& row : t.rows) {
      if (!(row.kind == SettingRow::Toggle || row.kind == SettingRow::Choice) || row.restart || !hasValue(row)) continue;
      if (row.id.rfind("general.", 0) == 0 || row.id == "look.reduceMotion" || row.id == "look.sketches" || row.id == "performance.hud") continue;  // about the next start, or measured times
      const Json v = otherValue(row);
      if (v.str() == "x") continue;
      const auto want = picture(*start(root + "/fresh", row.id, v));
      if (differ(plain, want) <= noise + 40) continue;  // nothing of it on the main screen
      ++seen;
      std::vector<uint32_t> got;
      {
        auto one = start(root + "/one", "", Json());
        one->fr().prefs.set(row.id, v);
        one->settle(6);
        got = picture(*one);
      }
      const size_t off = differ(got, want);
      if (off <= noise + 40) continue;
      ++late;
      std::printf("     %s › %s (%s): %zu points off when changed while running\n", t.title.c_str(), row.label.c_str(), row.id.c_str(), off);
      if (std::getenv("PICS")) {
        auto png = [&](const std::vector<uint32_t>& px, const std::string& n) {
          SkFILEWStream f((out + "/" + row.id + "-" + n + ".png").c_str());
          SkPngEncoder::Encode(&f, SkPixmap(SkImageInfo::MakeN32Premul(1280, 800), px.data(), 1280 * 4), {});
        };
        png(got, "live");
        png(want, "start");
      }
    }
  check(seen > 10, "Live: " + std::to_string(seen) + " switches and choices show on the main screen");
  check(late == 0, "Live: each looks the same changed while running as at a start (" + std::to_string(late) + " do not)");
}

// Ilja, 28 Dec 2026: every setting works. Two more things that has to mean, checked for every row with a value (also the
// sliders, numbers and texts): what was chosen is still there after a start (no code at start-up writes over it), and it goes
// back when reset, on the screen too (a part that listens for the change but not for the way back keeps the old look).
void testKeptAndReset(const std::string& out) {
  const std::string root = (fs::path(out) / "state" / "kept").string();
  // set other settings by themselves, so what they set is not what was chosen
  auto sets = [](const std::string& id) { return id == "performance.speed" || id == "mixer.like" || id == "audio.use" || id == "export.preset"; };
  auto start = [&](const std::string& dir, bool others) {
    fs::remove_all(dir);
    fs::create_directories(dir);
    {
      Prefs p(dir);
      defineSettings(p);
      p.set("setup.done", Json("done"));
      p.set("general.splash", Json(false));
      p.set("look.reduceMotion", Json(true));
      p.set("look.sketches", Json(false));
      if (others)
        for (auto& t : settingsSchema())
          for (auto& row : t.rows)
            if (hasValue(row) && !sets(row.id) && otherValue(row).str() != "x") p.set(row.id, otherValue(row));
      p.save();
    }
    auto r = std::make_unique<Rig>(dir, out);
    r->fr().prefs.load();
    r->app->newSong("beat", 128);
    r->fr().showStartup();
    r->settle(6);
    return r;
  };
  auto picture = [](Rig& r) {
    r.app->draw(r.surf->getCanvas(), r.W, r.H, 1, r.now, true);
    SkPixmap pm;
    r.surf->peekPixels(&pm);
    std::vector<uint32_t> v((size_t)r.W * r.H);
    for (int y = 0; y < r.H; ++y) std::memcpy(&v[(size_t)y * r.W], pm.addr32(0, y), (size_t)r.W * 4);
    return v;
  };
  auto differ = [](const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    size_t n = 0;
    for (size_t i = 0; i < a.size(); ++i)
      for (int s = 0; s < 32; s += 8)
        if (std::abs((int)((a[i] >> s) & 255) - (int)((b[i] >> s) & 255)) > 24) { ++n; break; }
    return n;
  };
  {  // kept: every row at another value, then a start
    auto r = start(root + "/all", true);
    auto& P = r->fr().prefs;
    int n = 0, lost = 0;
    for (auto& t : settingsSchema())
      for (auto& row : t.rows) {
        if (!hasValue(row) || sets(row.id) || otherValue(row).str() == "x") continue;
        ++n;
        if (P.get(row.id).dump() == otherValue(row).dump()) continue;
        ++lost;
        std::printf("     %s › %s (%s): chosen %s, after a start %s\n", t.title.c_str(), row.label.c_str(), row.id.c_str(), otherValue(row).dump().c_str(), P.get(row.id).dump().c_str());
      }
    check(lost == 0, "Kept: " + std::to_string(n) + " settings are still as chosen after a start (" + std::to_string(lost) + " are not)");
    // and Reset every setting puts all of them back, with nothing writing its own value in again
    SettingsBackups(P, "test").resetAll(false);
    r->settle(2);
    int left = 0;
    for (auto& t : settingsSchema())
      for (auto& row : t.rows)
        if (hasValue(row) && !ownData(P, row.id) && !P.isDefault(row.id)) { ++left; std::printf("     after Reset every setting: %s is %s\n", row.id.c_str(), P.get(row.id).dump().c_str()); }
    check(left == 0, "Reset every setting: every row is back at its default (" + std::to_string(left) + " are not)");
  }
  // back on the screen: one app, each row changed and reset in turn
  int stuck = 0, seen = 0;
  for (const bool mixer : {false, true}) {
    auto open = [&] {
      auto r = start(root + (mixer ? "/mixer" : "/main"), false);
      if (mixer) { r->fr().cmds.run("view.mixer"); r->settle(3); }
      // one change and back first: some parts draw their first levels only then (the Mixer button, without a sound card)
      r->fr().prefs.set("look.barWords", Json(true));
      r->settle(0.4);
      r->fr().prefs.reset("look.barWords");
      r->settle(0.8);
      r->closeAll();
      return r;
    };
    auto r = open();
    const auto fresh = picture(*r);
    r->settle(1);
    const size_t noise = differ(fresh, picture(*r));
    auto was = picture(*r);
    for (auto& t : settingsSchema())
      for (auto& row : t.rows) {
        if (!hasValue(row) || row.restart || otherValue(row).str() == "x") continue;
        if (row.id.rfind("general.", 0) == 0 || row.id == "look.reduceMotion" || row.id == "look.sketches" || row.id == "performance.hud") continue;
        if (mixer && row.id.rfind("mixer.", 0) != 0 && row.id.rfind("look.", 0) != 0 && row.id.rfind("glass.", 0) != 0) continue;
        auto& P = r->fr().prefs;
        P.set(row.id, otherValue(row));
        r->settle(0.4);
        const bool shows = differ(was, picture(*r)) > noise + 40;
        P.reset(row.id);
        if (sets(row.id)) {  // what it set goes back too; this test's own rows stay as they were
          SettingsBackups(P, "test").resetAll(false);
          P.set("setup.done", Json("done"));
          P.set("general.splash", Json(false));
          P.set("look.reduceMotion", Json(true));
          P.set("look.sketches", Json(false));
        }
        r->settle(0.8);
        r->closeAll();  // a window the row opened (headphones, room) and notices are not what is compared
        seen += shows;
        const auto now = picture(*r);
        if (differ(was, now) <= noise + 40) continue;
        // only what shows with the row counts: notices and the like come and go on their own
        if (shows) {
          ++stuck;
          std::printf("     %s › %s (%s)%s: %zu points still off after reset\n", t.title.c_str(), row.label.c_str(), row.id.c_str(), mixer ? " in the Mixer" : "", differ(was, now));
          if (std::getenv("PICS")) {
            auto png = [&](const std::vector<uint32_t>& px, const std::string& name) {
              SkFILEWStream f((out + "/" + row.id + "-" + name + ".png").c_str());
              SkPngEncoder::Encode(&f, SkPixmap(SkImageInfo::MakeN32Premul(1280, 800), px.data(), 1280 * 4), {});
            };
            png(was, "before");
            png(now, "after-reset");
          }
        }
        r = open();  // from a clean app again
        was = picture(*r);
      }
  }
  check(seen > 10, "Reset: " + std::to_string(seen) + " changes showed on the screen");
  check(stuck == 0, "Reset: the screen is back as it was (" + std::to_string(stuck) + " rows are not)");
}

}  // namespace
