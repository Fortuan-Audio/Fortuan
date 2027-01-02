// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what the warp view edits beyond moving a marker (docs/native-ui/warp-kinds.md): a kind for each piece, the kinds'
// settings, hits by hand, the pitch line, from a marker on, and a clip that leads the song tempo.
//
// Leading: S.tlead = {c: the clip, a, z: the beats it leads, o: {bpm, ramp, tempo}: the tempo the song has without it}. Before every
// commit the tempo between a and z is worked out again from the clip's markers, so a dragged marker moves the song tempo and the
// recording plays unstretched. Outside a..z the song's own tempo stays and can be changed. Off, or the clip gone: `o` comes back.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "edits.h"
#include "song/song.h"

namespace fn::song {
using fm::Seg;
using fm::Value;
namespace {
constexpr double kEps = 1e-6;
double num(const Value& v, double d = 0) { return v.isNum() && std::isfinite(v.num()) ? v.num() : d; }
double r6(double v) { return std::round(v * 1e6) / 1e6; }
Value with(const Value& o, const char* k, Value v) { return fm::objWith(o, fm::key(k), std::move(v)); }
Value warpOf(const Value& c) { return c.get("warp").isObj() ? c.get("warp") : fm::emptyObj(); }

Value tempoValue(const std::vector<TempoPt>& L) {
  std::vector<Value> out;
  for (size_t i = 1; i < L.size(); ++i) {
    fm::ObjBuilder o;
    o.set(fm::key("b"), Value::num(r6(L[i].b)));
    o.set(fm::key("bpm"), Value::num(std::clamp(r6(L[i].bpm), 20.0, 999.0)));
    o.set(fm::key("ramp"), Value::boolean(L[i].ramp));
    out.push_back(o.build());
  }
  return fm::makeArr(std::move(out));
}
Value ownValue(const std::vector<TempoPt>& L) {  // reads like a song: tempoOf() takes it
  fm::ObjBuilder o;
  o.set(fm::key("bpm"), Value::num(r6(L[0].bpm)));
  o.set(fm::key("tempoRamp0"), Value::boolean(L[0].ramp));
  o.set(fm::key("tempo"), tempoValue(L));
  return o.build();
}
TempoMap mapOf(const std::vector<TempoPt>& L) {
  TempoMap m;
  m.set(L[0].bpm, L[0].ramp, {L.begin() + 1, L.end()});
  return m;
}

// `in` between a and z, `out` before and after it
std::vector<TempoPt> joined(const TempoMap& out, double a, double z, const std::vector<TempoPt>& in) {
  std::vector<TempoPt> L;
  for (const TempoPt& p : out.pts) if (p.b < a - kEps) L.push_back(p);
  if (!L.empty() && L.back().ramp && a - L.back().b > .01) L.push_back({a - .005, out.bpmAt(a), false});  // a glide ends where it was by then
  for (const TempoPt& p : in) L.push_back(p);
  bool ramp = false;
  for (const TempoPt& p : out.pts) if (p.b <= z + kEps) ramp = p.ramp;
  L.push_back({z, out.bpmAt(z), ramp});
  for (const TempoPt& p : out.pts) if (p.b > z + kEps) L.push_back(p);
  L.front().b = 0;
  std::vector<TempoPt> r;
  for (const TempoPt& p : L) if (r.empty() || r.back().ramp || p.ramp || std::fabs(r.back().bpm - p.bpm) > .005) r.push_back(p);
  return r;
}
std::vector<TempoPt> inside(const TempoMap& m, double a, double z) {
  std::vector<TempoPt> r{{a, m.bpmAt(a), false}};
  for (const TempoPt& p : m.pts) {
    if (p.b <= a + kEps) r[0].ramp = p.ramp;
    else if (p.b < z - kEps) r.push_back(p);
  }
  return r;
}
}  // namespace

// the tempo that plays the clip as it was recorded; empty = its markers give none
std::vector<TempoPt> Song::ledTempo(const Value& c, double& a, double& z) {
  const std::vector<WarpPt> w = warpPts(c.get("warp"));
  a = num(c.get("start"));
  z = a + num(c.get("len"), 4);
  std::vector<TempoPt> r;
  if (w.size() < 2 || z - a < kEps) return r;
  const double og = a - num(c.get("off"));
  for (size_t i = 0; i + 1 < w.size(); ++i) {
    const double b0 = i ? og + w[i].b : a, b1 = i + 2 < w.size() ? og + w[i + 1].b : z;  // the first and the last piece carried on
    if (b1 <= a + kEps || b0 >= z - kEps) continue;
    const double ds = w[i + 1].s - w[i].s, bpm = ds > 1e-6 ? 60 * (w[i + 1].b - w[i].b) / ds : 0;
    if (!(bpm > 0)) return {};
    r.push_back({std::max(a, b0), std::clamp(bpm, 20.0, 999.0), false});
  }
  return r;
}

namespace {
// what is laid on the sound of a clip (gain line, pitch line, spectral edits) counts in the same beats as its beginning
Value heldShape(Value e, double r) {
  for (const char* k : {"t0", "t1", "rt"}) if (e.get(k).isNum()) e = with(e, k, Value::num(num(e.get(k)) * r));
  if (const Value P = e.get("pts"); P.isArr()) {
    std::vector<Value> v;
    for (size_t i = 0; i < P.size(); ++i) v.push_back(P.at(i).size() >= 2 ? fm::makeArr({Value::num(num(P.at(i).at(0)) * r), P.at(i).at(1)}) : P.at(i));
    e = with(e, "pts", fm::makeArr(std::move(v)));
  }
  if (const Value P = e.get("parts"); P.isArr()) {
    std::vector<Value> v;
    for (size_t i = 0; i < P.size(); ++i) v.push_back(heldShape(P.at(i), r));
    e = with(e, "parts", fm::makeArr(std::move(v)));
  }
  return e;
}
Value heldLines(Value cd, double r) {
  for (const char* k : {"gl", "pl"})
    if (const Value L = cd.get(k); L.isArr() && L.size()) {
      std::vector<Value> v;
      for (size_t i = 0; i < L.size(); ++i) v.push_back(with(L.at(i), "x", Value::num(num(L.at(i).get("x")) * r)));
      cd = with(cd, k, fm::makeArr(std::move(v)));
    }
  if (const Value E = cd.get("sp").get("edits"); E.isArr() && E.size()) {
    std::vector<Value> v;
    for (size_t i = 0; i < E.size(); ++i) v.push_back(heldShape(E.at(i), r));
    cd = with(cd, "sp", with(cd.get("sp"), "edits", fm::makeArr(std::move(v))));
  }
  return cd;
}
}  // namespace

// where a recording that is not warped begins counts in beats of the first tempo: when that changes by r, the same sound stays at its edge
void Song::holdOffsets(fm::Tx& t, double r) {
  if (!(r > 0) || std::fabs(r - 1) < 1e-9) return;
  auto held = [&](const Value& C, std::vector<Value>& out) {
    bool any = false;
    for (size_t j = 0; j < C.size(); ++j) {
      Value c = C.at(j);
      const Value on = c.get("warp").get("on");
      if (c.get("buf").isStr() && !(on.isBool() && on.boolean())) {
        const Value was = c;
        if (num(c.get("off")) != 0) c = with(c, "off", Value::num(num(c.get("off")) * r));
        if (c.get("cd").isObj()) c = with(c, "cd", heldLines(c.get("cd"), r));
        any = any || !c.sameNode(was);
      }
      out.push_back(std::move(c));
    }
    return any;
  };
  const Value T = t.root().get("tracks");
  for (size_t i = 0; i < T.size(); ++i) {
    if (T.at(i).get("film").isBool() && T.at(i).get("film").boolean()) continue;  // holdToFilm has them
    const Seg tr = Seg::key(fm::key("tracks")), at = Seg::idx((uint32_t)i);
    std::vector<Value> cl;
    if (held(T.at(i).get("clips"), cl)) t.set({tr, at, Seg::key(fm::key("clips"))}, fm::makeArr(std::move(cl)));
    const Value V = T.at(i).get("tv").get("list");  // its other versions
    for (size_t v = 0; v < V.size(); ++v) {
      std::vector<Value> vc;
      if (held(V.at(v).get("clips"), vc)) t.set({tr, at, Seg::key(fm::key("tv")), Seg::key(fm::key("list")), Seg::idx((uint32_t)v), Seg::key(fm::key("clips"))}, fm::makeArr(std::move(vc)));
    }
  }
}

void Song::leadTempo(fm::Tx& t) const {
  const Value lead = t.root().get("tlead");
  if (!lead.isObj()) return;
  const std::string id = lead.get("c").isStr() ? std::string(lead.get("c").str()) : "";
  Value clip;
  const Value T = t.root().get("tracks");
  for (size_t i = 0; i < T.size() && clip.isNull(); ++i) {
    const Value C = T.at(i).get("clips");
    for (size_t j = 0; j < C.size(); ++j) if (C.at(j).get("id").isStr() && C.at(j).get("id").str() == id) { clip = C.at(j); break; }
  }
  const TempoMap now = tempoOf(t.root(), num(t.root().get("bpm"), 120)), old = tempo;
  TempoMap own = tempoOf(lead.get("o"), num(lead.get("o").get("bpm"), 120));
  const double a0 = num(lead.get("a")), z0 = num(lead.get("z"));
  if (z0 > a0 && now != old) own = mapOf(joined(now, a0, z0, inside(own, a0, z0)));  // the tempo was changed beside the clip
  double a = 0, z = 0;
  const bool on = clip.isObj() && clip.get("warp").get("on").isBool() && clip.get("warp").get("on").boolean();
  const std::vector<TempoPt> in = on ? ledTempo(clip, a, z) : std::vector<TempoPt>();
  const std::vector<TempoPt> L = in.empty() ? own.pts : joined(own, a, z, in);
  if (in.empty()) t.erase({}, fm::key("tlead"));
  else {
    const Value q = with(with(with(lead, "o", ownValue(own.pts)), "a", Value::num(r6(a))), "z", Value::num(r6(z)));
    if (!fm::equal(q, lead)) t.set({Seg::key(fm::key("tlead"))}, q);
  }
  const TempoMap next = mapOf(L);
  if (next == now) return;
  const double r = next.first() / now.first();
  holdOffsets(t, r);
  t.set({Seg::key(fm::key("bpm"))}, Value::num(std::clamp(r6(L[0].bpm), 20.0, 999.0)));
  t.set({Seg::key(fm::key("tempoRamp0"))}, Value::boolean(L[0].ramp));
  t.set({Seg::key(fm::key("tempo"))}, tempoValue(L));
  holdToFilm(t, now, next);
}

std::string Song::tempoLeader() const {
  const Value c = value().get("tlead").get("c");
  return c.isStr() ? std::string(c.str()) : "";
}

bool Song::setTempoLeader(const std::string& id) {
  if (id == tempoLeader()) return false;
  if (!id.empty()) {
    int ti, ci;
    if (!findClip(id, ti, ci) || tracks[ti].clips[ci].midi) return false;
    double a, z;
    if (tracks[ti].clips[ci].warpOn && ledTempo(clipValue(id), a, z).empty()) return false;
  }
  fm::Tx t = tx(id.empty() ? "Clip no longer leads tempo" : "Clip leads song tempo", false);
  const Value old = t.root().get("tlead");
  fm::ObjBuilder o;
  o.set(fm::key("c"), Value::str(id));  // no such clip: the song's own tempo comes back
  o.set(fm::key("o"), old.isObj() ? old.get("o") : ownValue(tempo.pts));
  if (old.isObj()) { o.set(fm::key("a"), old.get("a")); o.set(fm::key("z"), old.get("z")); }
  t.set({Seg::key(fm::key("tlead"))}, o.build());
  if (int ti, ci; !id.empty() && findClip(id, ti, ci) && !tracks[ti].clips[ci].warpOn) {
    const Value c = t.root().get("tracks").at(ti).get("clips").at(ci);
    Value W = with(warpOf(c), "on", Value::boolean(true));
    if (!W.get("mode").isStr()) W = with(W, "mode", Value::str("cx"));
    if (W.get("pts").size() < 2) W = with(W, "pts", warpPtsValue(plainWarp(tracks[ti].clips[ci])));
    t.set({Seg::key(fm::key("tracks")), Seg::idx((uint32_t)ti), Seg::key(fm::key("clips")), Seg::idx((uint32_t)ci)}, warpSwitched(c, with(c, "warp", W), tempo));
  }
  return done(t, false);
}

// ------------------------------------------------------------------------------------------------ kinds and their settings

bool Song::setWarpKind(const std::string& id, const std::vector<double>& pieces, const std::string& kind) {
  int ti, ci;
  if (!findClip(id, ti, ci)) return false;
  if (pieces.empty()) return setWarpMode(id, kind);
  std::vector<WarpPt> w = tracks[ti].clips[ci].warp;
  if (w.size() < 2) return false;
  const auto was = pieceKinds(w);
  for (double s : pieces) {
    size_t i = 0;
    while (i + 2 < w.size() && w[i + 1].s <= s) ++i;
    setPieceKind(w, i, kind);
  }
  if (pieceKinds(w) == was) return false;
  return editClip(id, "Stretch kind", [&](Value& v) { v = with(v, "warp", with(warpOf(v), "pts", warpPtsValue(w))); return true; }, false);
}

std::string Song::warpKindAt(const Clip& c, double sec) const {
  const auto k = pieceKinds(c.warp);
  size_t i = 0;
  while (i + 1 < k.size() && c.warp[i + 1].s <= sec) ++i;
  return k.empty() || k[i].empty() ? c.warpMode : k[i];
}

bool Song::setWarpHow(const std::string& id, const WarpHow& h, const char* label, bool live) {
  int ti, ci;
  if (!findClip(id, ti, ci) || tracks[ti].clips[ci].warpHow == h) return false;
  return editClip(id, label, [&](Value& v) { v = with(v, "warp", withHow(warpOf(v), h)); return true; }, live);
}

bool Song::setPitchLine(const std::string& id, const PitchLine& l, bool live) {
  int ti, ci;
  if (!findClip(id, ti, ci) || tracks[ti].clips[ci].midi) return false;
  const Value p = pitchLineValue(l);
  return editClip(id, p.isNull() ? "Clear pitch line" : "Pitch line", [&](Value& v) {
    const Value cd = v.get("cd").isObj() ? v.get("cd") : fm::emptyObj();
    v = with(v, "cd", p.isNull() ? (cd.find("pl") ? fm::objWithout(cd, fm::key("pl")) : cd) : with(cd, "pl", p));
    return true;
  }, live);
}

int Song::transposeClips(const std::vector<std::string>& ids, double semis) {
  fm::Tx t = tx("Transpose clip", false);
  int n = 0;
  for (const std::string& id : ids) {
    int ti, ci;
    if (!findClip(id, ti, ci) || tracks[ti].clips[ci].midi || tracks[ti].clips[ci].held) continue;
    const std::vector<Seg> at{Seg::key(fm::key("tracks")), Seg::idx((uint32_t)ti), Seg::key(fm::key("clips")), Seg::idx((uint32_t)ci)};
    const Value c = t.root().get("tracks").at(ti).get("clips").at(ci), cd = c.get("cd").isObj() ? c.get("cd") : fm::emptyObj();
    const double was = num(cd.get("st")), st = std::clamp(was + semis, -24.0, 24.0);
    if (st == was) continue;
    t.set(at, with(c, "cd", with(cd, "st", Value::num(st))));
    ++n;
  }
  return n && done(t, false) ? n : 0;
}

// ------------------------------------------------------------------------------------------------ from a marker on

bool Song::warpFrom(const std::string& id, double s, From what, const std::vector<double>* beats) {
  int ti, ci;
  if (!findClip(id, ti, ci)) return false;
  const Clip& c = tracks[ti].clips[ci];
  std::vector<WarpPt> w = c.warp;
  size_t i = 0;
  while (i < w.size() && std::fabs(w[i].s - s) > 1e-6) ++i;
  if (i + 1 >= w.size()) return false;
  const double og = c.start - c.off;

  if (what == From::BeatOne) {  // the recording slides until this marker lies on the closest bar line
    const double d = sigs.nearestBar(og + w[i].b) - (og + w[i].b);
    if (std::fabs(d) < 1e-6) return false;
    fm::Tx t = tx("This is beat 1", false);
    bool any = false;
    for (const std::string& q : warpGroup(id)) {
      int a, b;
      if (!findClip(q, a, b) || tracks[a].clips[b].held) continue;
      const Clip& k = tracks[a].clips[b];
      double off = k.off - d, start = k.start, len = k.len;
      if (off < 0) { start -= off; len += off; off = 0; }  // nothing was recorded before it: the clip begins later
      if (len < 1 / 16.0) continue;
      const std::vector<Seg> at{Seg::key(fm::key("tracks")), Seg::idx((uint32_t)a), Seg::key(fm::key("clips")), Seg::idx((uint32_t)b)};
      Value v = t.root().get("tracks").at(a).get("clips").at(b);
      v = with(with(with(v, "off", Value::num(r6(off))), "start", Value::num(r6(start))), "len", Value::num(r6(len)));
      if (v.get("wg").isObj()) v = with(v, "wg", with(v.get("wg"), "a", Value::num(num(v.get("wg").get("a"), k.start - k.off) + d)));
      t.set(at, v);
      any = true;
    }
    return any && done(t, false);
  }

  std::vector<WarpPt> n(w.begin(), w.begin() + (long)i + 1);
  WarpPt end = w.back();
  end.o = NAN;
  if (what == From::Own) end.b = tempo.beatOf(tempo.secOf(og + w[i].b) + (end.s - w[i].s)) - og;
  if (what == From::Beats) {
    if (!beats || beats->empty()) return false;
    double ps = w[i].s, pb = w[i].b, per = 0;
    for (double q : *beats) {  // rising seconds, one a beat
      if (q <= ps + .05 || q >= end.s - .02) continue;
      per = q - ps;
      n.push_back({q, pb + 1, NAN, true});
      ps = q; pb += 1;
    }
    if (n.size() == i + 1) return false;
    end.b = pb + (end.s - ps) / per;
    // a marker that the ones beside it place within 4 ms by themselves is not needed
    for (size_t k = i + 1; k + 1 < n.size();) {
      const double at = n[k - 1].s + (n[k + 1].s - n[k - 1].s) * (n[k].b - n[k - 1].b) / (n[k + 1].b - n[k - 1].b);
      if (std::fabs(at - n[k].s) < .004) n.erase(n.begin() + (long)k); else ++k;
    }
  }
  n.push_back(end);
  carryKinds(w, n);
  if (n.size() == w.size() && std::fabs(n.back().b - w.back().b) < 1e-9 && what != From::Beats) return false;
  return editClip(id, what == From::Straight ? "Straight from here" : what == From::Own ? "Song tempo from here" : "Find beats from here", [&](Value& v) {
    Value W = with(warpOf(v), "pts", warpPtsValue(n));
    if (what != From::Straight) for (const char* k : {"qg", "qa", "gr"}) if (W.find(k)) W = fm::objWithout(W, fm::key(k));
    v = with(v, "warp", W);
    return true;
  }, false);
}
}  // namespace fn::song
