// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the song as a computer without any plug-in plays it (docs/native-ui/changeable-copies.md, "Rehearsal"). One rule for
// what is heard in a plug-in's place: withoutPlugs() tells it, bareSong() makes it. It is the rule of copies::stepIn (copies/copies.cpp)
// and standbyInScene (song/standby.cpp), so the rehearsal is what the other computer will play. Nothing of the song is changed.
#include <algorithm>
#include <cmath>

#include "devices/song_link.h"
#include "edits.h"
#include "scene.h"
#include "song/song.h"

namespace fn::song {
using fm::Value;
namespace {
std::string text(const Value& v) { return v.isStr() ? std::string(v.str()) : std::string(); }
Value with(const Value& o, const char* k, Value v) { return fm::objWith(o, fm::key(k), std::move(v)); }
bool isOn(const Value& d) { return !(d.get("on").isBool() && !d.get("on").boolean()); }
double offIn(const Value& c) { const Value v = c.get("off"); return v.isNum() ? std::fabs(v.num()) : -1; }
Value leftOut(const Value& fx) { return fm::objWithout(with(fx, "on", Value::boolean(false)), fm::key("sx")); }  // (sx: a section's mix would keep it there)
}  // namespace

std::vector<Song::Lost> Song::withoutPlugs() const {
  std::vector<Lost> out;
  for (int i = 0; i < (int)tracks.size(); ++i) {
    if (tracks[(size_t)i].frozen) continue;  // it plays its own recording already
    const std::string& id = tracks[(size_t)i].id;
    const Value t = trackValue(i), I = t.get("inst"), F = t.get("fx");
    const bool rec = standbyHas(id), bus = tracks[(size_t)i].bus || tracks[(size_t)i].group;
    const size_t from = out.size();
    std::vector<bool> held;  // would the track's recording hold it
    if (isCopy(i)) {
      if (const Value p = dev::songPlug(I.get("orig")); p.isObj()) { out.push_back({i, "", text(p.get("name")), Away::Copy, offIn(I.get("cp"))}); held.push_back(true); }
    } else if (const Value p = dev::songPlug(I); p.isObj()) {
      const bool old = spareOld(i), use = hasSpare(i) && !(old && rec);
      out.push_back({i, "", text(p.get("name")), use ? old ? Away::OldCopy : Away::Copy : Away::Silent, use ? offIn(I.get("spare").get("cp")) : -1});
      held.push_back(true);
    }
    const int live = bus || fm::scene::truthy(t.get("fxByp")) ? 0 : liveFxFrom(i, Render::Post);
    for (size_t k = 0; k < F.size() && !fm::scene::truthy(t.get("fxByp")); ++k) {
      const Value f = F.at(k);
      const std::string fx = text(f.get("id"));
      const Value p = fxPlug(i, fx);
      if (!p.isObj() || !isOn(f)) continue;
      const bool in = (int)k < live;
      if (isFxCopy(i, fx)) out.push_back({i, fx, text(p.get("name")), Away::Copy, offIn(f.get("p").get("fc"))});
      else {
        const bool old = fxSpareOld(i, fx), use = hasFxSpare(i, fx) && !(old && rec);
        out.push_back({i, fx, text(p.get("name")), use ? old ? Away::OldCopy : Away::Copy : Away::Left, use ? offIn(f.get("spare").get("p").get("fc")) : -1});
      }
      held.push_back(in);
    }
    // one plug-in without a copy is enough: the track's recording plays, for all that it holds
    bool miss = false;
    for (size_t k = from; k < out.size(); ++k) miss |= held[k - from] && (out[k].how == Away::Silent || out[k].how == Away::Left);
    if (miss && rec && !bus)
      for (size_t k = from; k < out.size(); ++k) if (held[k - from]) { out[k].how = Away::Recording; out[k].off = -1; }
  }
  const Value M = value().get("mfx");
  for (size_t k = 0; k < M.size(); ++k)
    if (const Value p = dev::songPlug(M.at(k)); p.isObj() && isOn(M.at(k))) out.push_back({-1, text(M.at(k).get("id")), text(p.get("name")), Away::Left, -1});
  return out;
}

Value Song::bareSong(const Value& song) const {
  const std::vector<Lost> all = withoutPlugs();
  if (all.empty()) return song;
  const Value T = song.get("tracks"), M = song.get("mfx");
  std::vector<Value> ts, ms;
  fm::ObjBuilder rec;
  for (size_t i = 0; i < T.size(); ++i) {
    Value t = T.at(i);
    const int ti = trackIndex(text(t.get("id")));
    bool plays = false;
    std::vector<Value> fx;
    for (size_t k = 0; k < t.get("fx").size(); ++k) fx.push_back(t.get("fx").at(k));
    bool turned = false;
    for (const Lost& l : all) {
      if (l.track != ti || ti < 0) continue;
      const bool copy = l.how == Away::Copy || l.how == Away::OldCopy;
      plays |= l.how == Away::Recording;
      if (l.fx.empty()) {
        if (copy && isCopy(ti)) continue;
        const Value c = copy ? spareInst(ti) : Value();
        t = with(t, "inst", c.isObj() ? c : with(fm::emptyObj(), "preset", Value::str("pcopy")));  // a copy of nothing is silent
        continue;
      }
      for (Value& f : fx) {
        if (text(f.get("id")) != l.fx || (copy && isFxCopy(ti, l.fx))) continue;
        const Value c = copy ? spareFx(ti, l.fx) : Value();
        f = c.isObj() ? with(c, "on", Value::boolean(isOn(f))) : leftOut(f);
        turned = true;
      }
    }
    if (turned) t = with(t, "fx", fm::makeArr(std::move(fx)));
    if (plays) rec.set(fm::key(tracks[(size_t)ti].id), Value::boolean(true));
    ts.push_back(t);
  }
  for (size_t k = 0; k < M.size(); ++k) ms.push_back(dev::songPlug(M.at(k)).isObj() ? leftOut(M.at(k)) : M.at(k));
  return with(with(with(song, "tracks", fm::makeArr(std::move(ts))), "mfx", fm::makeArr(std::move(ms))), "bare", rec.build());
}

}  // namespace fn::song
