// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "ai/cards.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ai/song_edit.h"
#include "devices/catalog.h"

namespace fn::ai {
namespace {

bool same(const Value& a, const Value& b) {
  if (a.sameNode(b)) return true;
  if (a.tag() != b.tag()) return false;
  if (a.isStr()) return a.str() == b.str();
  if (a.isArr()) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (!same(a.at(i), b.at(i))) return false;
    return true;
  }
  if (a.isObj()) {
    const auto* A = a.obj();
    if (A->size() != b.obj()->size()) return false;
    for (uint32_t i = 0; i < A->size(); ++i) {
      const Value* v = b.find(A->keyAt(i));
      if (!v || !same(A->valAt(i), *v)) return false;
    }
    return true;
  }
  return false;
}
std::string idOf(const Value& v) { return v.isObj() ? textOf(v.get("id")) : std::string(); }
Value byId(const Value& list, const std::string& id) {
  for (size_t i = 0; i < list.size(); ++i) if (idOf(list.at(i)) == id) return list.at(i);
  return {};
}
bool isOn(const Value& v) { return v.isNull() || v.boolean(); }

// ---------------------------------------------------------------------------------------------------- the amount
struct Range { double lo = -1e12, hi = 1e12; bool ratio = false; };  // ratio: halfway is the geometric middle (Hz, gain factors)
Range rangeOf(const std::string& key, const dev::DeviceDef* def) {
  if (def)
    if (const dev::ParamDef* p = def->param(key)) return {p->lo, p->hi, p->log};
  if (key == "vol") return {0, 1.25, true};
  if (key == "pan") return {-1, 1};
  if (key == "trim") return {-24, 24};
  if (key == "master") return {-60, 6};
  if (key == "f") return {10, 22000, true};
  if (key == "g") return {-24, 24};
  if (key == "q") return {0.05, 40};
  return {};
}
Value numAt(double b, double w, double a, const Range& r) {
  const double v = r.ratio && b > 0 && w > 0 ? b * std::pow(w / b, a) : b + (w - b) * a;
  return vNum(std::round(std::clamp(v, std::min(r.lo, std::min(b, w)), std::max(r.hi, std::max(b, w))) * 1e4) / 1e4);
}

Value at(const Value& b, const Value& w, double a, const std::string& key, const dev::DeviceDef* def);

// a Pro EQ band that was not there starts doing nothing where it ended up: a cut at the edge, a bell at 0 dB
Value neutralBand(const Value& band) {
  const std::string type = textOf(band.get("t"));
  Value n = band;
  if (type == "highpass") n = fm::objWith(n, fm::key("f"), vNum(20));
  else if (type == "lowpass") n = fm::objWith(n, fm::key("f"), vNum(20000));
  else n = fm::objWith(n, fm::key("g"), vNum(0));
  return n;
}
// an EQ an answer added: the same with every band doing nothing
Value neutralFx(const Value& fx) {
  std::vector<Value> bands = listOf(fx.get("p").get("bands"));
  for (auto& x : bands) x = neutralBand(x);
  Value p = fx.get("p");
  p = fm::objWith(p.isObj() ? p : fm::emptyObj(), fm::key("bands"), fm::makeArr(std::move(bands)));
  if (const Value out = p.get("out"); out.isNum()) p = fm::objWith(p, fm::key("out"), vNum(0));
  return fm::objWith(fx, fm::key("p"), p);
}

Value atList(const Value& b, const Value& w, double a, const std::string& key, const dev::DeviceDef* def) {
  std::vector<Value> out;
  const bool ids = w.size() && !idOf(w.at(0)).empty();
  for (size_t i = 0; i < w.size(); ++i) {
    const Value x = w.at(i);
    Value was = ids ? byId(b, idOf(x)) : i < b.size() ? b.at(i) : Value();
    if (was.isNull() && (key == "fx" || key == "mfx") && textOf(x.get("type")) == "eq") was = neutralFx(x);
    if (was.isNull() && key == "bands") was = neutralBand(x);
    out.push_back(was.isNull() ? x : at(was, x, a, key, def));
  }
  return fm::makeArr(std::move(out));
}

Value at(const Value& b, const Value& w, double a, const std::string& key, const dev::DeviceDef* def) {
  if (same(b, w)) return w;
  if (w.isNum()) return numAt(b.isNum() ? b.num() : key == "vol" ? 1 : 0, w.num(), a, rangeOf(key, def));
  if (w.isArr() && b.isArr()) return atList(b, w, a, key, def);
  if (w.isObj() && b.isObj()) {
    if (const std::string type = textOf(w.get("type")); !type.empty() && w.find("p")) def = dev::Catalog::get().fx(type);
    Value out = w;
    const auto* W = w.obj();
    for (uint32_t i = 0; i < W->size(); ++i) {
      const std::string k(fm::keyText(W->keyAt(i)));
      if (k == "id") continue;
      Value was;
      if (const Value* v = b.find(W->keyAt(i))) was = *v;
      else if (k == "trim" || k == "pan" || k == "master") was = vNum(0);
      else if (k == "vol") was = vNum(1);
      else if (k == "sends") was = fm::emptyObj();
      else if (const dev::ParamDef* p = def ? def->param(k) : nullptr) was = vNum(p->def);
      else if (W->valAt(i).isNum() && key == "sends") was = vNum(0);
      else continue;
      out = fm::objWith(out, W->keyAt(i), at(was, W->valAt(i), a, k == "sends" ? "sends" : key == "sends" ? "send" : k, def));
    }
    return out;
  }
  return w;  // words and switches are as applied for any amount above none
}

// ---------------------------------------------------------------------------------------------------- in words
std::string fmt(double v, int digits = 1) {
  char t[32];
  std::snprintf(t, sizeof t, "%.*f", digits, v);
  std::string s = t;
  if (s.find('.') != std::string::npos) { while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); }
  return s == "-0" ? "0" : s;
}
std::string db(double v) { return (v >= 0.05 ? "+" : "") + fmt(v) + " dB"; }
std::string hz(double v) { return v >= 1000 ? fmt(v / 1000) + " kHz" : fmt(v, 0) + " Hz"; }
double gainDb(double lin) { return 20 * std::log10(std::max(1e-6, lin)); }
std::string panWord(double p) { return std::fabs(p) < .005 ? std::string("centre") : fmt(std::fabs(p) * 100, 0) + (p < 0 ? " left" : " right"); }

struct Walk {
  std::vector<Change> out;
  bool values = false, built = false;  // a value moved; something was added or taken out that has no half way
  void say(const std::string& where, const std::string& what) { out.push_back({where, what}); }

  void eqBands(const std::string& where, const std::string& name, const Value& was, const Value& now) {
    const Value A = was.get("p").get("bands"), B = now.get("p").get("bands");
    for (size_t i = 0; i < B.size(); ++i) {
      const Value y = B.at(i), x = i < A.size() ? A.at(i) : neutralBand(y);
      if (same(x, y)) continue;
      const std::string type = textOf(y.get("t"));
      const double f = numOf(y.get("f"), 1000), g = numOf(y.get("g"));
      if (!isOn(y.get("on"))) { if (isOn(x.get("on")) && i < A.size()) say(where, name + " band " + std::to_string(i + 1) + " off"); continue; }
      if (type == "highpass") say(where, name + " low cut " + hz(f));
      else if (type == "lowpass") say(where, name + " high cut " + hz(f));
      else say(where, name + " " + db(g) + " at " + hz(f));
      values = true;
    }
  }
  void chain(const std::string& where, const Value& was, const Value& now) {
    for (size_t i = 0; i < now.size(); ++i) {
      const Value y = now.at(i);
      const std::string type = textOf(y.get("type"));
      const dev::DeviceDef* def = dev::Catalog::get().fx(type);
      const std::string name = def ? def->name : type;
      Value x = byId(was, idOf(y));
      if (x.isNull()) {
        if (type != "eq") { built = true; say(where, name + " added"); continue; }
        x = neutralFx(y);
        const size_t n = out.size();
        eqBands(where, name, x, y);
        if (out.size() == n) say(where, name + " added");
        continue;
      }
      if (same(x, y)) continue;
      if (isOn(x.get("on")) != isOn(y.get("on"))) { built = true; say(where, name + (isOn(y.get("on")) ? " on" : " off")); }
      if (type == "eq") eqBands(where, name, x, y);
      const Value A = x.get("p"), B = y.get("p");
      if (!B.isObj()) continue;
      for (uint32_t k = 0; k < B.obj()->size(); ++k) {
        const std::string key(fm::keyText(B.obj()->keyAt(k)));
        if (key == "bands") continue;
        const Value v = B.obj()->valAt(k);
        const Value* o = A.isObj() ? A.find(B.obj()->keyAt(k)) : nullptr;
        if (o && same(*o, v)) continue;
        const dev::ParamDef* p = def ? def->param(key) : nullptr;
        if (p && v.isNum()) {
          if (!o && std::fabs(v.num() - p->def) < 1e-9) continue;
          values = true;
          say(where, name + " " + p->label + " " + p->format(v.num()));
        } else {
          built = true;
          say(where, name + (key == "sc" || key == "src" ? " keyed" : " " + key + " changed"));
        }
      }
    }
    for (size_t i = 0; i < was.size(); ++i)
      if (byId(now, idOf(was.at(i))).isNull()) {
        const dev::DeviceDef* def = dev::Catalog::get().fx(textOf(was.at(i).get("type")));
        built = true;
        say(where, (def ? def->name : textOf(was.at(i).get("type"))) + " removed");
      }
  }
  void song(const Value& a, const Value& b) {
    const Value A = a.get("tracks"), B = b.get("tracks");
    for (size_t i = 0; i < B.size(); ++i) {
      const Value y = B.at(i), x = byId(A, idOf(y));
      const std::string name = textOf(y.get("name"));
      if (x.isNull()) { built = true; say(name, "new track"); continue; }
      if (same(x, y)) continue;
      const double v0 = numOf(x.get("vol"), 1), v1 = numOf(y.get("vol"), 1);
      if (std::fabs(v0 - v1) > 1e-6) { values = true; say(name, "fader " + db(gainDb(v1) - gainDb(v0))); }
      const double t0 = numOf(x.get("trim")), t1 = numOf(y.get("trim"));
      if (std::fabs(t0 - t1) > 1e-6) { values = true; say(name, "gain " + db(t1 - t0)); }
      const double p0 = numOf(x.get("pan")), p1 = numOf(y.get("pan"));
      if (std::fabs(p0 - p1) > 1e-6) { values = true; say(name, "pan " + panWord(p1)); }
      for (const char* k : {"mute", "solo"})
        if (x.get(k).boolean() != y.get(k).boolean()) { built = true; say(name, std::string(k) + (y.get(k).boolean() ? " on" : " off")); }
      if (const Value s = y.get("sends"); s.isObj() && !same(s, x.get("sends")))
        for (uint32_t k = 0; k < s.obj()->size(); ++k) {
          const Value* o = x.get("sends").isObj() ? x.get("sends").find(s.obj()->keyAt(k)) : nullptr;
          const double was = o ? o->num() : 0, now = s.obj()->valAt(k).num();
          if (std::fabs(was - now) < 1e-6) continue;
          const Value to = byId(B, std::string(fm::keyText(s.obj()->keyAt(k))));
          values = true;
          say(name, "send to " + textOf(to.get("name")) + " " + fmt(now * 100, 0) + " %");
        }
      chain(name, x.get("fx"), y.get("fx"));
      if (!same(x.get("clips"), y.get("clips"))) {
        built = true;
        const size_t n0 = x.get("clips").size(), n1 = y.get("clips").size();
        say(name, n1 > n0 ? std::to_string(n1 - n0) + (n1 - n0 == 1 ? " new clip" : " new clips") : std::string("clips changed"));
      }
      for (const char* k : {"out", "grp", "inst", "name"})
        if (!same(x.get(k), y.get(k))) { built = true; say(name, std::string(k) == "inst" ? "instrument changed" : std::string(k) == "name" ? "renamed" : "routing changed"); }
    }
    for (size_t i = 0; i < A.size(); ++i)
      if (byId(B, idOf(A.at(i))).isNull()) { built = true; say(textOf(A.at(i).get("name")), "removed"); }
    chain("Master", a.get("mfx"), b.get("mfx"));
    const double m0 = numOf(a.get("master")), m1 = numOf(b.get("master"));
    if (std::fabs(m0 - m1) > 1e-6) { values = true; say("Master", "volume " + db(m1 - m0)); }
    const double q0 = numOf(a.get("bpm"), 120), q1 = numOf(b.get("bpm"), 120);
    if (std::fabs(q0 - q1) > 1e-6) { built = true; say("Song", "tempo " + fmt(q1, 2) + " BPM"); }
    for (const char* k : {"pauto", "sections", "chords"})
      if (!same(a.get(k), b.get(k))) {
        built = true;
        say("Song", std::string(k) == "pauto" ? "automation written" : std::string(k) == "sections" ? "sections changed" : "chords written");
      }
  }
};

}  // namespace

fm::Value songAtAmount(const fm::Value& before, const fm::Value& after, double a) {
  a = std::clamp(a, 0.0, 1.5);
  if (a <= 0) return before;
  if (std::fabs(a - 1) < 1e-9) return after;
  Value out = after;
  for (const char* k : {"tracks", "mfx", "master"}) {
    const Value w = after.get(k);
    if (w.isNull()) continue;
    const Value b = before.get(k);
    out = fm::objWith(out, fm::key(k), at(b.isNull() ? (std::string(k) == "master" ? vNum(0) : fm::makeArr({})) : b, w, a, k, nullptr));
  }
  return out;
}

std::vector<Change> songChanges(const fm::Value& before, const fm::Value& now, bool* adjustable) {
  Walk w;
  w.song(before, now);
  if (adjustable) *adjustable = w.values && !w.built;
  return w.out;
}

bool makeApplied(Card& c, const fm::Value& before, const fm::Value& after, size_t since) {
  c.kind = Card::Applied;
  c.before = before;
  c.after = c.shown = after;
  c.since = since;
  c.changes = songChanges(before, after, &c.adjustable);
  return !c.changes.empty();
}

}  // namespace fn::ai
