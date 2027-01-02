// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Freeze that keeps dials, the song's side (docs/native-ui/changeable-copies.md). The track's instrument becomes a
// recorded copy, {preset: "pcopy~...", cp: what was recorded (native/instruments/pcopy.cpp), its dials by the keys they had,
// orig: the instrument itself}. Lanes and modulators name a dial by its key, so they go on moving it, before and after.
#include <algorithm>
#include <cmath>

#include "devices/copy_def.h"
#include "devices/song_link.h"
#include "edits.h"
#include "json.h"
#include "scene.h"
#include "song/song.h"

namespace fn::song {
using fm::Value;
namespace {
Value N(double d) { return Value::num(d); }
Value with(const Value& o, const char* k, Value v) { return fm::objWith(o, fm::key(k), std::move(v)); }
Value atValue(const std::map<std::string, double>& at) {
  fm::ObjBuilder b;
  for (const auto& [k, v] : at) b.set(fm::key(k), N(std::round(v * 1e4) / 1e4));
  return b.build();
}
}  // namespace

std::string Song::copyScene(int ti, const Value& inst, const std::vector<CopyNote>& notes, double sr) const {
  if (ti < 0 || ti >= (int)tracks.size()) return "";
  std::vector<Value> ns;
  double end = 1;
  for (const CopyNote& n : notes) {
    const double a = tempo.beatOf(n.at), b = tempo.beatOf(n.at + n.len);
    fm::ObjBuilder o;
    o.set(fm::key("p"), N(n.p));
    o.set(fm::key("s"), N(a));
    o.set(fm::key("l"), N(b - a));
    o.set(fm::key("v"), N(n.v));
    ns.push_back(o.build());
    end = std::max(end, b);
  }
  fm::ObjBuilder c;
  c.set(fm::key("id"), Value::str("cpnotes"));
  c.set(fm::key("start"), N(0));
  c.set(fm::key("len"), N(std::ceil(end + 1)));
  c.set(fm::key("notes"), fm::makeArr(std::move(ns)));
  const Value was = trackValue(ti);
  fm::ObjBuilder t;
  for (const char* k : {"id", "name", "kind"}) if (!was.get(k).isNull()) t.set(fm::key(k), was.get(k));
  t.set(fm::key("vol"), N(1));
  t.set(fm::key("pan"), N(0));
  t.set(fm::key("inst"), inst);
  t.set(fm::key("fx"), fm::emptyArr());
  t.set(fm::key("clips"), fm::makeArr({c.build()}));
  Value one = with(fm::objWithout(value(), fm::key("hg")), "tracks", fm::makeArr({t.build()}));
  one = with(with(one, "mfx", fm::emptyArr()), "noStandby", Value::boolean(true));
  one = with(fm::objWithout(one, fm::key("space")), "master", N(1));
  return fm::json::toText(with(sceneFrom(one, sr, fAudioDir), "master", N(1)));  // no headroom, no master
}

bool Song::isCopy(int ti) const { return ti >= 0 && ti < (int)tracks.size() && dev::isCopy(trackValue(ti).get("inst").get("preset").str()); }

bool Song::keepDials(int ti, const Value& copy) {
  if (ti < 0 || ti >= (int)tracks.size() || isCopy(ti) || !copy.isObj()) return false;
  return editTracks({ti}, "Freeze and keep dials", [&](Value& t) { t = with(t, "inst", with(copy, "orig", t.get("inst"))); });
}

bool Song::dropCopy(int ti, std::string* plug, std::vector<std::pair<std::string, double>>* moved) {
  if (!isCopy(ti)) return false;
  const Value I = trackValue(ti).get("inst");
  Value o = I.get("orig");
  dev::CopyFace f;
  if (!o.isObj() || !dev::readCopyType(std::string(I.get("preset").str()), f)) return false;
  const Value p = dev::songPlug(o);
  if (p.isObj() && plug) *plug = std::string(p.get("key").str());
  if (p.isObj() && plugPlace) {  // the song may have come from another computer since
    const PlugPlace at = plugPlace(std::string(p.get("path").str()), std::string(p.get("uid").str()), std::string(p.get("name").str()));
    if (!at.path.empty() && at.path != p.get("path").str()) o = with(o, "vst3", with(p, "path", Value::str(at.path)));
  }
  for (const dev::CopyDial& d : f.dials) {
    const Value v = I.get(d.k);
    if (!v.isNum()) continue;
    const Value st = I.get("stands").get(d.k);  // where the plug-in itself stands: since the copy was made it was turned, too
    if (std::fabs(v.num() - (st.isNum() ? d.lo + (d.hi - d.lo) * st.num() : d.def)) <= (st.isNum() ? 2e-4 : 1e-6) * (d.hi - d.lo)) continue;  // not touched
    if (p.isObj()) { if (moved) moved->push_back({d.k, (v.num() - d.lo) / (d.hi - d.lo)}); }
    else o = fm::objWith(o, fm::key(d.k), v);
  }
  if (p.isObj()) {  // the copy stays with the plug-in, with its dials as they stand
    std::map<std::string, double> at;
    const Value was = I.get("at");
    for (uint32_t i = 0; was.isObj() && i < was.obj()->size(); ++i) at[fm::keyText(was.obj()->keyAt(i))] = was.obj()->valAt(i).num();
    if (!at.empty()) {
      for (const dev::CopyDial& d : f.dials) if (const Value v = I.get(d.k); v.isNum()) at[d.k] = (v.num() - d.lo) / (d.hi - d.lo);
      o = with(o, "spare", with(fm::objWithout(fm::objWithout(I, fm::key("orig")), fm::key("stands")), "at", atValue(at)));
    }
  }
  return editTracks({ti}, "Unfreeze track", [&](Value& t) { t = with(t, "inst", o); });
}

// ---- the copy that rests beside a plug-in
bool Song::hasSpare(int ti) const { return ti >= 0 && ti < (int)tracks.size() && trackValue(ti).get("inst").get("spare").isObj(); }

bool Song::keepSpare(int ti, const Value& copy, const std::map<std::string, double>& at) {
  if (ti < 0 || ti >= (int)tracks.size() || isCopy(ti) || !copy.isObj()) return false;
  if (!editTracks({ti}, "Copy for missing plug-in", [&](Value& t) { t = with(t, "inst", with(t.get("inst"), "spare", with(copy, "at", atValue(at)))); })) return false;
  followSpare(ti, at);
  return true;
}
bool Song::dropSpare(int ti) {
  return hasSpare(ti) && editTracks({ti}, "Remove copy", [&](Value& t) { t = with(t, "inst", fm::objWithout(t.get("inst"), fm::key("spare"))); });
}

void Song::followSpare(int ti, const std::map<std::string, double>& now) {
  if (!hasSpare(ti) || now.empty()) return;
  const Value S = trackValue(ti).get("inst").get("spare");
  noteSpare(tracks[(size_t)ti].id, std::string(S.get("preset").str()), S.get("at"), now);
}
void Song::noteSpare(const std::string& id, const std::string& type, const Value& was, const std::map<std::string, double>& now) {
  dev::CopyFace f;
  if (!was.isObj() || !dev::readCopyType(type, f)) return;
  bool old = false;
  std::map<std::string, double> dials;
  for (const auto& [k, v] : now) {
    const bool kept = std::any_of(f.dials.begin(), f.dials.end(), [&](const dev::CopyDial& d) { return d.k == k; });
    if (kept) { dials[k] = std::round(v * 1e4) / 1e4; continue; }
    const Value w = was.get(k);
    if (w.isNum() && std::fabs(w.num() - v) > .004) old = true;  // (some say it a hair differently each time)
  }
  fm::ObjBuilder b;
  b.set(fm::key("old"), Value::boolean(old));
  b.set(fm::key("at"), atValue(dials));
  const Value one = b.build(), V = fFile.view.get("spares");
  if (fm::json::toText(V.get(id)) == fm::json::toText(one)) return;
  setViewValue("spares", fm::objWith(V.isObj() ? V : fm::emptyObj(), fm::key(id), one), false);
}
bool Song::spareOld(int ti) const { return hasSpare(ti) && fm::scene::truthy(fFile.view.get("spares").get(tracks[(size_t)ti].id).get("old")); }

Value Song::spareInst(int ti) const {
  if (!hasSpare(ti)) return {};
  const Value I = trackValue(ti).get("inst"), at = fFile.view.get("spares").get(tracks[(size_t)ti].id).get("at");
  Value c = I.get("spare");
  dev::CopyFace f;
  if (!dev::readCopyType(std::string(c.get("preset").str()), f)) return {};
  for (const dev::CopyDial& d : f.dials) if (const Value v = at.get(d.k); v.isNum()) c = fm::objWith(c, fm::key(d.k), N(d.lo + (d.hi - d.lo) * std::clamp(v.num(), 0., 1.)));
  c = with(with(c, "orig", fm::objWithout(I, fm::key("spare"))), "stands", at.isObj() ? at : fm::emptyObj());
  return c;
}
bool Song::useSpare(int ti) {
  const Value c = spareInst(ti);
  return c.isObj() && editTracks({ti}, "Copy plays for missing plug-in", [&](Value& t) { t = with(t, "inst", c); });
}
bool Song::spareIn(int ti) const { return isCopy(ti) && trackValue(ti).get("inst").get("stands").isObj(); }
bool Song::plugHere(int ti) const {
  if (ti < 0 || ti >= (int)tracks.size()) return false;
  const Value I = trackValue(ti).get("inst"), p = dev::songPlug(isCopy(ti) ? I.get("orig") : I);
  return p.isObj() && (!plugPlace || plugPlace(std::string(p.get("path").str()), std::string(p.get("uid").str()), std::string(p.get("name").str())).here);
}

}  // namespace fn::song
