// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "tidy/tidy.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <regex>
#include <set>

#include "../../model/edits.h"
#include "../../model/json.h"
#include "ai/studio.h"

namespace fn::tidy {
using fm::Value;

namespace {
Value with(const Value& o, const char* k, Value v) { return fm::objWith(o, fm::key(k), std::move(v)); }
Value without(const Value& o, const char* k) { return o.find(k) ? fm::objWithout(o, fm::key(k)) : o; }
Value S(const std::string& s) { return Value::str(s); }
std::string text(const Value& v) { return std::string(v.str()); }
std::vector<Value> items(const Value& a) {
  std::vector<Value> o;
  for (size_t i = 0; i < a.size(); ++i) o.push_back(a.at(i));
  return o;
}
std::string lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
std::string idOf(const Value& t) { return text(t.get("id")); }
std::string kindOf(const Value& t) { return text(t.get("kind")); }
bool truth(const Value& v) { return v.boolean() || (v.isNum() && v.num() != 0); }

// the role a free text names ("Kick_01.wav"), "" = none
std::string roleOfText(const std::string& s) {
  if (s.empty()) return "";
  const Value t = with(with(fm::emptyObj(), "name", S(s)), "kind", S("audio"));
  const std::string r = ai::roleOf(t);
  return r == "audio" ? "" : r;
}

// the roles of a track, best source first
void roleFor(const Value& t, const std::map<std::string, std::string>& heard, const std::map<std::string, std::string>& chosen, Item& it) {
  const std::string id = idOf(t);
  if (auto c = chosen.find(id); c != chosen.end()) { it.role = c->second; it.why = "you"; return; }
  if (!defaultName(it.was))
    if (const std::string r = roleOfText(it.was); !r.empty()) { it.role = r; it.why = "name"; return; }
  const Value clips = t.get("clips");
  std::map<std::string, int> votes;
  for (size_t i = 0; i < clips.size(); ++i)
    if (const std::string r = roleOfText(text(clips.at(i).get("name"))); !r.empty()) ++votes[r];
  if (!votes.empty()) {
    it.role = std::max_element(votes.begin(), votes.end(), [](auto& a, auto& b) { return a.second < b.second; })->first;
    it.why = "clips";
    return;
  }
  // the instrument; a plain saw or square is what a new track has, so it says nothing
  const std::string preset = text(t.get("inst").get("preset"));
  if (t.get("inst").isObj() && preset != "saw" && preset != "square") {
    const std::string r = ai::roleOf(with(with(t, "name", S("")), "kind", S("inst")));
    if (r != "synth") { it.role = r; it.why = "instrument"; return; }
  }
  it.unsure = true;
  if (auto h = heard.find(id); h != heard.end()) { it.role = h->second; it.why = "sound"; return; }
  // the notes: low = bass, several at once = chords, else a lead
  int n = 0, together = 0;
  double pitch = 0;
  for (size_t i = 0; i < clips.size(); ++i) {
    const Value notes = clips.at(i).get("notes");
    double last = -1;
    for (size_t k = 0; k < notes.size(); ++k) {
      const Value x = notes.at(k);
      pitch += x.get("p").num();
      together += x.get("s").num() == last;
      last = x.get("s").num();
      ++n;
    }
  }
  if (n) {
    it.role = pitch / n < 48 ? "bass" : together * 2 > n ? "chords" : "lead";
    it.why = "notes";
    return;
  }
  it.role = "";
}

// is the track named by something else: an output, a sidechain
bool referred(const Value& song, const std::string& id) {
  const std::string q = "\"" + id + "\"";
  const Value T = song.get("tracks");
  for (size_t i = 0; i < T.size(); ++i) {
    const Value t = T.at(i);
    if (idOf(t) == id) continue;
    for (const char* k : {"fx", "inst", "out", "mods"})
      if (t.find(k) && fm::json::toText(t.get(k)).find(q) != std::string::npos) return true;
  }
  return song.find("mfx") && fm::json::toText(song.get("mfx")).find(q) != std::string::npos;
}
bool automated(const Value& song, const std::string& id) {
  const Value P = song.get("pauto");
  const std::string own = "t:" + id + ":";
  if (const fm::ObjRep* o = P.obj())
    for (uint32_t i = 0; i < o->size(); ++i)
      if (fm::keyText(o->keyAt(i)).rfind(own, 0) == 0 && o->valAt(i).size()) return true;
  return false;
}
bool leftover(const Value& song, const Value& t) {
  if (kindOf(t) == "group" || kindOf(t) == "return" || truth(t.get("frozen"))) return false;
  const std::string id = idOf(t);
  if (referred(song, id)) return false;
  if (truth(t.get("mute")) && !truth(t.get("solo"))) return true;  // silent as it is
  const Value slots = song.get("ses").get("sl").get(id);
  return !t.get("clips").size() && !slots.size() && !automated(song, id);
}

// a track's name, with the labels of its automation lanes
void rename(Value& song, Value& t, const std::string& name) {
  const std::string was = text(t.get("name"));
  if (was == name) return;
  t = with(t, "name", S(name));
  Value L = song.get("pautoL");
  const fm::ObjRep* o = L.obj();
  if (!o) return;
  const std::string own = "t:" + idOf(t) + ":", old = was + " \xC2\xB7 ";
  Value N = L;
  for (uint32_t i = 0; i < o->size(); ++i) {
    const std::string lab = text(o->valAt(i));
    if (fm::keyText(o->keyAt(i)).rfind(own, 0) != 0 || lab.rfind(old, 0) != 0) continue;
    N = fm::objWith(N, o->keyAt(i), S(name + " \xC2\xB7 " + lab.substr(old.size())));
  }
  song = with(song, "pautoL", N);
}

// tracks in the order of `want`, every group followed by what is in it; returns stay at the end
std::vector<Value> arranged(const std::vector<Value>& T, const std::vector<std::string>& want) {
  std::map<std::string, size_t> at, rank;
  for (size_t i = 0; i < T.size(); ++i) at[idOf(T[i])] = i;
  for (size_t i = 0; i < want.size(); ++i) rank.emplace(want[i], i);
  std::map<std::string, std::vector<size_t>> in;  // group id ("" = top) -> members
  std::vector<size_t> returns;
  for (size_t i = 0; i < T.size(); ++i) {
    if (kindOf(T[i]) == "return") { returns.push_back(i); continue; }
    std::string g = text(T[i].get("grp"));
    if (!at.count(g)) g = "";
    in[g].push_back(i);
  }
  auto r = [&](size_t i) { auto f = rank.find(idOf(T[i])); return f == rank.end() ? want.size() + i : f->second; };
  std::vector<Value> out;
  std::set<size_t> done;
  std::function<void(const std::string&)> lay = [&](const std::string& g) {
    auto v = in[g];
    std::stable_sort(v.begin(), v.end(), [&](size_t a, size_t b) { return r(a) < r(b); });
    for (size_t i : v) {
      if (!done.insert(i).second) continue;
      out.push_back(T[i]);
      if (kindOf(T[i]) == "group") lay(idOf(T[i]));
    }
  };
  lay("");
  for (size_t i = 0; i < T.size(); ++i) if (kindOf(T[i]) != "return" && !done.count(i)) out.push_back(T[i]);  // a broken chain: kept
  for (size_t i : returns) out.push_back(T[i]);
  return out;
}

double numOr(const Value& v, double d) { return v.isNum() ? v.num() : d; }
}  // namespace

const FamilyInfo& info(Family f) {
  static const FamilyInfo k[] = {{"Drums", "#ff6b6b"}, {"Bass", "#ff9a3c"}, {"Music", "#3ecf8e"}, {"Vocals", "#4c8dff"}, {"FX", "#ff7ac8"}, {"Other", "#9aa0ad"}};
  return k[(int)f];
}
Family familyOf(const std::string& r) {
  if (ai::isDrumRole(r)) return Family::Drums;
  if (r == "bass" || r == "sub") return Family::Bass;
  if (r == "lead" || r == "pluck" || r == "pad" || r == "chords" || r == "keys" || r == "synth") return Family::Music;
  if (r == "vocal") return Family::Vocals;
  if (r == "fx") return Family::Fx;
  return Family::Other;
}
const char* labelOf(const std::string& r) {
  static const std::pair<const char*, const char*> k[] = {{"kick", "Kick"}, {"snare", "Snare"}, {"hats", "Hats"}, {"perc", "Perc"},
      {"drums", "Drums"}, {"sub", "Sub"}, {"bass", "Bass"}, {"vocal", "Vocal"}, {"lead", "Lead"}, {"pluck", "Pluck"}, {"pad", "Pad"},
      {"chords", "Chords"}, {"keys", "Keys"}, {"synth", "Synth"}, {"fx", "FX"}};
  for (auto& [a, b] : k) if (r == a) return b;
  return "";
}

bool defaultName(const std::string& n) {
  static const std::regex re("^\\s*(audio|midi|instrument|inst|track|synth|group|clip|sample|new track|untitled)?[ _#-]*[0-9]*\\s*$",
                             std::regex::icase);
  return std::regex_match(n, re);
}

bool plainGroup(const Value& song, const Value& t) {
  if (kindOf(t) != "group") return false;
  if (t.get("fx").size() || t.get("sends").size() || t.get("mods").size() || !text(t.get("out")).empty() || !text(t.get("vca")).empty()) return false;
  if (std::abs(numOr(t.get("vol"), 1) - 1) > 1e-3 || std::abs(numOr(t.get("pan"), 0)) > 1e-3 || truth(t.get("mute")) || truth(t.get("solo"))) return false;
  for (const char* k : {"width", "phase", "bmono", "split", "sp"}) if (t.find(k)) return false;
  return !automated(song, idOf(t));
}

Plan plan(const Value& song, const Options& o, const std::map<std::string, std::string>& heard, const std::map<std::string, std::string>& chosen) {
  Plan p;
  const Value T = song.get("tracks");
  std::vector<Value> tracks;
  for (size_t i = 0; i < T.size(); ++i) if (kindOf(T.at(i)) != "return") tracks.push_back(T.at(i));
  for (const Value& t : tracks) {
    Item it;
    it.id = idOf(t);
    it.was = it.name = text(t.get("name"));
    it.color = text(t.get("color"));
    it.group = kindOf(t) == "group";
    if (!it.group) {
      roleFor(t, heard, chosen, it);
      it.family = familyOf(it.role);
      it.archive = o.leftovers && leftover(song, t);
      if (it.archive) it.unsure = false;
    }
    p.items.push_back(std::move(it));
  }
  // a group is of the family most of its tracks are of
  for (int pass = 0; pass < 4; ++pass)
    for (size_t i = 0; i < p.items.size(); ++i) {
      if (!p.items[i].group) continue;
      std::map<Family, int> n;
      for (size_t k = 0; k < p.items.size(); ++k)
        if (text(tracks[k].get("grp")) == p.items[i].id && !p.items[k].archive) ++n[p.items[k].family];
      if (!n.empty()) p.items[i].family = std::max_element(n.begin(), n.end(), [](auto& a, auto& b) { return a.second < b.second; })->first;
    }
  // ---- names: only those nobody typed, numbered when there are several
  std::set<std::string> taken;
  for (const Item& it : p.items) if (!defaultName(it.was)) taken.insert(lower(it.was));
  for (Item& it : p.items) {
    if (!o.names || it.archive || !defaultName(it.was)) continue;
    std::string base = it.group ? info(it.family).name : labelOf(it.role);
    if (base.empty() || (it.group && it.family == Family::Other)) continue;
    std::string name = base;
    for (int n = 2; taken.count(lower(name)); ++n) name = base + " " + std::to_string(n);
    taken.insert(lower(name));
    it.name = name;
    p.renamed += name != it.was;
  }
  // ---- colours: one per family; a colour the song already gives most of a family stays
  if (o.colours) {
    std::map<Family, std::map<std::string, int>> used;
    std::map<Family, int> of;
    for (const Item& it : p.items) if (!it.group && !it.archive) { ++used[it.family][lower(it.color)]; ++of[it.family]; }
    for (Item& it : p.items) {
      if (it.archive || it.family == Family::Other) continue;
      std::string c = info(it.family).color;
      if (o.keepMine)
        for (auto& [col, n] : used[it.family]) if (!col.empty() && n >= 2 && n * 5 >= of[it.family] * 3) c = col;
      p.recoloured += lower(c) != lower(it.color);
      it.color = c;
    }
  }
  // ---- folders: spread tracks of one family that are in no group
  if (o.groups) {
    std::map<Family, int> loose;
    for (size_t i = 0; i < p.items.size(); ++i) {
      const Item& it = p.items[i];
      if (!it.group && !it.archive && it.family != Family::Other && text(tracks[i].get("grp")).empty()) ++loose[it.family];
    }
    for (auto& [f, n] : loose) {
      const bool has = std::any_of(p.items.begin(), p.items.end(), [f = f](const Item& x) { return x.group && x.family == f; });
      if (n >= 2 && !has) p.folders.push_back(f);
    }
  }
  for (const Item& it : p.items) p.archived += it.archive;
  p.moves = o.order || !p.folders.empty();
  return p;
}

Value apply(const Value& song, const Plan& p, const Options& o) {
  Value R = song;
  std::vector<Value> T = items(R.get("tracks"));
  std::map<std::string, const Item*> by;
  for (const Item& it : p.items) by[it.id] = &it;
  for (Value& t : T) {
    auto f = by.find(idOf(t));
    if (f == by.end() || f->second->archive) continue;
    const Item& it = *f->second;
    const std::string was = text(t.get("name"));
    rename(R, t, it.name);
    if (it.color != text(t.get("color")) && !it.color.empty()) t = with(t, "color", S(it.color));
    // its clips that carry no name of their own take the track's
    if (o.names && t.get("clips").size()) {
      std::vector<Value> C = items(t.get("clips"));
      bool any = false;
      for (Value& c : C) {
        const std::string n = text(c.get("name"));
        if (it.name != n && (defaultName(n) || n == was) && !defaultName(it.name)) { c = with(c, "name", S(it.name)); any = true; }
      }
      if (any) t = with(t, "clips", fm::makeArr(std::move(C)));
    }
  }
  // ---- the order of the families: as they first come in the song, or the usual one
  std::vector<Family> fam;
  if (o.keepMine)
    for (const Item& it : p.items) { if (!it.archive && !std::count(fam.begin(), fam.end(), it.family)) fam.push_back(it.family); }
  for (int f = 0; f <= (int)Family::Other; ++f) if (!std::count(fam.begin(), fam.end(), (Family)f)) fam.push_back((Family)f);
  std::vector<std::string> want;
  if (o.order)
    for (Family f : fam) for (const Item& it : p.items) { if (it.family == f) want.push_back(it.id); }
  else
    for (const Item& it : p.items) want.push_back(it.id);
  for (Family f : p.folders) {
    const std::string gid = "t" + fm::edits::newId();
    fm::ObjBuilder g;
    auto set = [&](const char* k, Value v) { g.set(fm::key(k), std::move(v)); };
    set("id", S(gid));
    set("kind", S("group"));
    set("name", S(info(f).name));
    set("color", S(info(f).color));
    set("vol", Value::num(1));
    set("rel", Value::num(1));
    set("pan", Value::num(0));
    set("mute", Value::boolean(false));
    set("solo", Value::boolean(false));
    set("fx", fm::emptyArr());
    set("clips", fm::emptyArr());
    set("fold", Value::boolean(false));
    set("tidy", Value::num(1));  // made by Clean Up: the other layout takes it away again
    size_t first = want.size();
    for (Value& t : T) {
      auto it = by.find(idOf(t));
      if (it == by.end() || it->second->group || it->second->archive || it->second->family != f || !text(t.get("grp")).empty()) continue;
      t = with(t, "grp", S(gid));
      first = std::min(first, (size_t)(std::find(want.begin(), want.end(), idOf(t)) - want.begin()));
    }
    want.insert(want.begin() + (std::ptrdiff_t)first, gid);
    T.push_back(g.build());
  }
  return with(R, "tracks", fm::makeArr(arranged(T, want)));
}

Value layoutOf(const Value& song) {
  const Value T = song.get("tracks");
  fm::ObjBuilder tracks, clips;
  std::vector<Value> order, folders;
  for (size_t i = 0; i < T.size(); ++i) {
    const Value t = T.at(i);
    Value e = fm::emptyObj();
    for (const char* k : {"name", "color", "grp", "fold"}) if (t.find(k)) e = with(e, k, t.get(k));
    tracks.set(fm::key(idOf(t)), e);
    order.push_back(S(idOf(t)));
    if (plainGroup(song, t)) folders.push_back(t);
    const Value C = t.get("clips");
    for (size_t c = 0; c < C.size(); ++c)
      if (C.at(c).find("name")) clips.set(fm::key(idOf(C.at(c))), C.at(c).get("name"));
  }
  fm::ObjBuilder o;
  o.set(fm::key("tracks"), tracks.build());
  o.set(fm::key("order"), fm::makeArr(std::move(order)));
  o.set(fm::key("folders"), fm::makeArr(std::move(folders)));
  o.set(fm::key("clips"), clips.build());
  return o.build();
}

Value withLayout(const Value& song, const Value& L, std::vector<std::string>* added) {
  Value R = song;
  const Value known = L.get("tracks"), clipNames = L.get("clips");
  std::vector<Value> T = items(R.get("tracks"));
  // folders Clean Up made that this layout does not have go, while they are still only folders
  std::map<std::string, std::string> gone;  // folder -> the group it stood in
  for (const Value& t : T)
    if (truth(t.get("tidy")) && !known.find(idOf(t)) && plainGroup(song, t)) gone[idOf(t)] = text(t.get("grp"));
  T.erase(std::remove_if(T.begin(), T.end(), [&](const Value& t) { return gone.count(idOf(t)) > 0; }), T.end());
  // folders the layout has and the song does not
  std::set<std::string> there;
  for (const Value& t : T) there.insert(idOf(t));
  const Value F = L.get("folders");
  for (size_t i = 0; i < F.size(); ++i)
    if (there.insert(idOf(F.at(i))).second) T.push_back(F.at(i));
  std::map<std::string, Family> familyKnown;
  for (Value& t : T) {
    const std::string id = idOf(t);
    std::string g = text(t.get("grp"));
    for (int deep = 0; gone.count(g) && deep < 16; ++deep) g = gone[g];
    const Value e = known.get(id);
    if (e.isObj()) {
      rename(R, t, text(e.get("name")));
      if (e.find("color")) t = with(t, "color", e.get("color"));
      if (e.find("fold")) t = with(t, "fold", e.get("fold"));
      const std::string mine = text(e.get("grp"));
      // a group that does something to the sound stays as it is; only folders move tracks
      const bool sounding = !g.empty() && std::any_of(T.begin(), T.end(), [&](const Value& x) { return idOf(x) == g && !plainGroup(song, x) && there.count(g); });
      if (!sounding) g = there.count(mine) ? mine : "";
      if (kindOf(t) != "group") familyKnown[id] = familyOf(ai::roleOf(t));
    } else if (added && kindOf(t) != "return") {
      added->push_back(id);
    }
    if (!g.empty() && !there.count(g)) g = "";
    t = g.empty() ? without(t, "grp") : with(t, "grp", S(g));
    if (t.get("clips").size()) {
      std::vector<Value> C = items(t.get("clips"));
      bool any = false;
      for (Value& c : C)
        if (const Value* n = clipNames.find(idOf(c)); n && text(c.get("name")) != text(*n)) { c = with(c, "name", *n); any = true; }
      if (any) t = with(t, "clips", fm::makeArr(std::move(C)));
    }
  }
  std::vector<std::string> want;
  const Value order = L.get("order");
  for (size_t i = 0; i < order.size(); ++i) want.push_back(text(order.at(i)));
  // a new track stands behind the last known one of its family
  for (const Value& t : T) {
    const std::string id = idOf(t);
    if (known.find(id) || kindOf(t) == "return" || std::count(want.begin(), want.end(), id)) continue;
    const Family f = familyOf(ai::roleOf(t));
    size_t at = want.size();
    for (size_t i = 0; i < want.size(); ++i)
      if (auto k = familyKnown.find(want[i]); k != familyKnown.end() && k->second == f) at = i + 1;
    want.insert(want.begin() + (std::ptrdiff_t)at, id);
  }
  return with(R, "tracks", fm::makeArr(arranged(T, want)));
}

}  // namespace fn::tidy
