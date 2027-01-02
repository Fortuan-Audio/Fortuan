// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a song as a neutral project, and its tracks as sounds other programs can play (see unbuild.h).
#include "imports/unbuild.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "devices/catalog.h"
#include "core/safe_text.h"
#include "files/audio.h"
#include "files/files.h"
#include "imports/als_write.h"
#include "json.h"
#include "scene.h"
#include "song/knobs.h"
#include "song/shape.h"
#include "song/song.h"
#include "song/song_key.h"

namespace fn::imports {
namespace {
using fm::Value;
std::string text(const Value& v) { return v.isStr() ? std::string(v.str()) : std::string(); }
bool on(const Value& v) { return v.isBool() ? v.boolean() : v.isNum() && v.num() != 0; }
uint32_t argb(SkColor c) { return 0xff000000u | (c & 0xffffff); }
std::string many(size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

// what is done inside a clip of a recording that no other program does the same
bool edited(const Value& clip) {
  const Value cd = clip.get("cd");
  for (const char* k : {"rev", "pe", "sp", "fx", "gl", "fm", "mono", "swap", "pol"})
    if (const Value q = cd.get(k); q.isObj() || q.isArr() ? q.size() > 0 : on(q)) return true;
  return false;
}
double pitchOf(const Value& clip) {
  const Value cd = clip.get("cd");
  return (cd.get("st").isNum() ? cd.get("st").num() : 0) + (cd.get("ct").isNum() ? cd.get("ct").num() : 0) / 100;
}
bool laneOf(const song::Song& s, const std::string& pid) {
  const auto a = s.pauto.find(pid);
  return a != s.pauto.end() && !a->second.empty() && !on(s.value().get("pautoOff").get(pid));
}
bool activeFx(const song::Track& t, const Value& v) {
  return !on(v.get("fxByp")) && std::any_of(t.fx.begin(), t.fx.end(), [](const song::Fx& f) { return f.on; });
}

FClip notesClip(const song::Song& s, const song::Clip& c) {
  FClip f;
  f.midi = true;
  f.name = c.name;
  f.start = c.start; f.len = c.len; f.off = c.off;
  f.mute = c.mute;
  for (const song::Song::ENote& n : song::Song::notesFrom(s.clipValue(c.id).get("notes"))) {
    if (n.s + n.l <= c.off + 1e-6 || n.s >= c.off + c.len - 1e-6) continue;  // outside the clip: never heard
    FNote q;
    q.s = n.s; q.l = n.l; q.p = n.p; q.v = n.v; q.mute = n.m;
    f.notes.push_back(q);
  }
  return f;
}
bool soundClip(const song::Song& s, const song::Clip& c, const GoingOut& how, FClip& f) {
  const auto au = s.audio.find(c.buf);
  if (au == s.audio.end() || au->second.sr <= 0) return false;
  f.midi = false;
  f.name = c.name;
  f.file = how.recording ? how.recording(c.buf) : s.wavPath(c.buf);
  f.fileName = c.name;
  if (f.file.empty()) return false;
  f.start = c.start; f.len = c.len; f.off = c.off;
  f.mute = c.mute;
  f.gain = std::pow(10, c.gain / 20);
  f.fi = c.fi; f.fo = c.fo;
  f.pitch = pitchOf(s.clipValue(c.id));
  f.warped = c.warpOn && c.warp.size() >= 2;
  if (f.warped) {
    f.warpMode = c.warpMode;
    for (auto& w : c.warp) f.warp.push_back({w.s, w.b});
  } else if (std::fabs(f.pitch) > 0.005) {
    // a recording that is not warped is transposed there by playing it faster: markers that change nothing keep its speed
    song::Clip k = c;
    k.warpOn = false;
    k.dur = (double)au->second.len / au->second.sr;
    f.off = c.start - s.recStart(c);
    f.warped = true;
    f.warpMode = "cx";
    for (auto& w : s.plainWarp(k)) f.warp.push_back({w.s, w.b});
  }
  return true;
}
}  // namespace

std::string infoText(const Tag& l) {
  return "fortuan:" + l.track + (l.role == Role::Sound ? ":sound" : l.role == Role::Notes ? ":notes" : l.role == Role::Dry ? ":dry" : "");
}
bool readInfo(const std::string& info, Tag& l) {
  const size_t a = info.find("fortuan:");
  if (a == std::string::npos) return false;
  size_t b = a + 8;
  while (b < info.size() && (std::isalnum((unsigned char)info[b]) || info[b] == '_' || info[b] == '-')) ++b;
  if (b == a + 8) return false;
  l.track = info.substr(a + 8, b - a - 8);
  l.role = info.compare(b, 6, ":sound") == 0 ? Role::Sound : info.compare(b, 6, ":notes") == 0 ? Role::Notes : info.compare(b, 4, ":dry") == 0 ? Role::Dry : Role::Whole;
  return true;
}

bool goesAsItself(const song::Song& s, int i) {
  const song::Track& t = s.tracks[(size_t)i];
  if (t.group || t.kind == "return") return t.group;
  if (t.clips.empty()) return true;
  const Value v = s.trackValue(i);
  if (t.inst || t.frozen || activeFx(t, v) || t.split || !t.vca.empty() || (t.hasNotes() && t.hasAudio())) return false;
  if (t.hasNotes()) return true;  // notes nothing plays: they make no sound here either
  if (laneOf(s, "t:" + t.id + ":vol") || laneOf(s, "t:" + t.id + ":pan")) return false;
  for (auto& c : t.clips) if (!c.env.empty() || edited(s.clipValue(c.id))) return false;
  return true;
}

std::set<std::string> recordingsFor(const song::Song& s) {
  std::set<std::string> r;
  for (auto& t : s.tracks) if (t.sound()) for (auto& c : t.clips) if (!c.midi && !c.buf.empty()) r.insert(c.buf);
  return r;
}

std::vector<std::string> soundsFor(const song::Song& s) {
  std::vector<std::string> v;
  for (int i = 0; i < (int)s.tracks.size(); ++i)
    if (const song::Track& t = s.tracks[(size_t)i]; !t.group && !t.bus && !t.clips.empty() && !goesAsItself(s, i)) v.push_back(t.id);
  return v;
}
std::vector<std::string> returnsFor(const song::Song& s) {
  std::vector<std::string> v;
  for (const song::Track& r : s.tracks) {
    if (r.kind != "return" || r.mute) continue;
    const bool fed = std::any_of(s.tracks.begin(), s.tracks.end(), [&](const song::Track& t) {
      return t.id != r.id && !t.mute && std::any_of(t.sends.begin(), t.sends.end(), [&](auto& x) { return x.first == r.id && x.second > 0; });
    });
    if (fed || std::any_of(s.pauto.begin(), s.pauto.end(), [&](auto& a) { const std::string k = ":sd-" + r.id; return !a.second.empty() && a.first.size() > k.size() && a.first.compare(a.first.size() - k.size(), k.size(), k) == 0; })) v.push_back(r.id);
  }
  return v;
}
std::string recordingName(const song::Song& s, const std::string& buf) {
  std::string n;
  for (auto& t : s.tracks) for (auto& c : t.clips) if (n.empty() && c.buf == buf) n = c.name;
  return files::exportFileName(n.empty() ? "Recording" : utf8::cut(n, 60), "") + " " + buf + ".wav";
}

Unbuilt unbuild(const song::Song& s, const GoingOut& how) {
  Unbuilt u;
  Project& P = u.project;
  const Value S = s.value();
  P.app = "Fortuan";
  P.name = s.name;
  P.bpm = s.tempo.first();
  if (const song::ChosenKey k = song::chosenKey(S); k.root >= 0) P.keyRoot = k.root, P.keyScale = k.scale;
  if (s.tempo.on()) {
    P.tempoRamp0 = s.tempo.pts[0].ramp;
    for (size_t i = 1; i < s.tempo.pts.size(); ++i) P.tempo.push_back({s.tempo.pts[i].b, s.tempo.pts[i].bpm, s.tempo.pts[i].ramp});
  }
  size_t sigs = 0;
  if (!s.sigs.list.empty()) { P.sigN = s.sigs.list[0].n; P.sigD = s.sigs.list[0].d; }
  if (abletonSig(P.sigN, P.sigD) < 0) { P.sigN = P.sigD = 4; ++sigs; }
  for (size_t i = 1; i < s.sigs.list.size(); ++i) {
    const song::SigPt& q = s.sigs.list[i];
    if (abletonSig(q.n, q.d) < 0) ++sigs; else P.sigs.push_back({q.b, q.n, q.d});
  }
  for (auto& c : s.sections) if (!c.side) P.markers.push_back({c.start, c.name, argb(c.color)});
  P.sections = !P.markers.empty();
  for (auto& m : s.markers) P.markers.push_back({m.b, m.name, argb(m.color)});
  std::stable_sort(P.markers.begin(), P.markers.end(), [](const FMarker& a, const FMarker& b) { return a.b < b.b; });
  P.masterVol = s.masterDb <= -60 ? 0 : std::pow(10, s.masterDb / 20);
  P.loopOn = s.loopOn; P.loopA = s.loopA; P.loopB = s.loopB;

  std::map<std::string, int> groupAt;
  std::vector<std::string> silent;
  size_t devices = 0, busFx = !s.masterFx.empty(), sends = 0, lanes = 0, envelopes = 0, moved = 0, missing = 0;
  const std::vector<std::string> fed = returnsFor(s);
  std::vector<std::pair<int, std::string>> wants;  // its group, once all of them have a place
  auto add = [&](FTrack t, const song::Track& of, Role role) {
    t.id = of.id;
    t.color = argb(of.color);
    t.info = infoText({of.id, role});
    if (of.kind != "return" && !of.grp.empty() && of.out != "master") wants.push_back({(int)P.tracks.size(), of.grp});
    u.tags.push_back({of.id, role});
    P.tracks.push_back(std::move(t));
  };
  auto finished = [&](const song::Track& t, Role role) {
    const auto w = how.sounds.find(t.id);
    if (w == how.sounds.end() || w->second.file.empty() || w->second.secs <= 0) return false;
    FTrack f;
    f.kind = FTrack::Audio;
    f.name = t.name;
    f.mute = t.mute;
    FClip c;
    c.midi = false;
    c.warped = false;
    c.loop = false;
    c.name = t.name;
    c.file = w->second.file;
    c.start = c.off = 0;
    c.len = s.tempo.beatOf(w->second.secs);
    f.clips.push_back(std::move(c));
    add(std::move(f), t, role);
    return true;
  };
  for (int i = 0; i < (int)s.tracks.size(); ++i) {
    const song::Track& t = s.tracks[(size_t)i];
    const Value v = s.trackValue(i);
    const bool fx = activeFx(t, v), whole = goesAsItself(s, i);
    const std::string own = "t:" + t.id + ":";
    if (!t.group && std::any_of(t.sends.begin(), t.sends.end(), [](auto& x) { return x.second > 0; })) ++sends;
    if (!t.out.empty() && t.out != "master" && t.out != t.grp) ++moved;
    if (t.group) {
      busFx += fx;
      FTrack g;
      g.kind = FTrack::Group;
      g.name = t.name;
      g.vol = t.vol * s.vcaGain(t); g.pan = t.panMid(); g.mute = t.mute;
      lanes += laneOf(s, own + "vol") || laneOf(s, own + "pan");
      groupAt[t.id] = (int)P.tracks.size();
      add(std::move(g), t, Role::Whole);
      continue;
    }
    if (t.kind == "return") {
      if (!finished(t, Role::Sound) && std::count(fed.begin(), fed.end(), t.id)) silent.push_back(t.name);
      continue;
    }
    FTrack notes, rec;
    notes.kind = FTrack::Midi;
    rec.kind = FTrack::Audio;
    for (const song::Clip& c : t.clips) {
      if (c.midi || c.buf.empty()) notes.clips.push_back(notesClip(s, c));
      else if (FClip f; soundClip(s, c, how, f)) rec.clips.push_back(std::move(f));
      else ++missing;
      envelopes += !c.env.empty();
    }
    if (whole) {
      FTrack f = t.hasAudio() || (t.clips.empty() && t.audioKind()) ? std::move(rec) : std::move(notes);
      f.name = t.name;
      f.vol = t.vol; f.pan = t.pan; f.mute = t.mute;
      add(std::move(f), t, Role::Whole);
      continue;
    }
    devices += t.inst || fx;
    const bool sound = finished(t, Role::Sound);
    if (!sound) silent.push_back(t.name);
    if (!notes.clips.empty()) {
      notes.name = t.name + " notes";
      notes.vol = t.vol; notes.pan = t.pan;
      notes.mute = t.mute;
      add(std::move(notes), t, Role::Notes);
    }
    if (!rec.clips.empty()) {
      rec.name = t.name + " dry";
      rec.vol = t.vol; rec.pan = t.pan;
      rec.mute = sound || t.mute;  // without its finished sound the recordings are better than nothing
      add(std::move(rec), t, Role::Dry);
    }
  }
  for (auto& [i, g] : wants) if (auto f = groupAt.find(g); f != groupAt.end() && f->second != i) P.tracks[(size_t)i].parent = f->second;

  if (devices) u.left.push_back("Instruments and effects of " + many(devices, "track", "tracks") + ". Finished sound is there");
  if (!silent.empty()) {
    std::string n;
    for (size_t i = 0; i < silent.size() && i < 4; ++i) n += (i ? ", " : "") + silent[i];
    u.left.push_back("No finished sound: " + n + (silent.size() > 4 ? " and " + std::to_string(silent.size() - 4) + " more" : ""));
  }
  if (busFx) u.left.push_back("Effects on groups and Master");
  if (sends) u.left.push_back("Sends. What returns play is there as audio");
  size_t other = 0;
  for (auto& [pid, pts] : s.pauto) other += !pts.empty();
  if (other || lanes) u.left.push_back("Automation other than tempo");
  if (envelopes) u.left.push_back("Envelopes inside " + many(envelopes, "clip", "clips"));
  size_t launch = 0;
  for (auto& [t, row] : s.ses.slots) launch += row.size();
  if (launch) u.left.push_back(many(launch, "launcher clip", "launcher clips"));
  if (moved) u.left.push_back("Own outputs of " + many(moved, "track", "tracks"));
  if (sigs) u.left.push_back(many(sigs, "time signature", "time signatures") + " Live does not have");
  if (missing) u.left.push_back(many(missing, "audio clip", "audio clips") + " without a sound file");
  return u;
}

// what goes from each side to each side: the engine's law (dsp/al_mix.h, splitGains), whose own sine and cosine are not here
struct Sides { float ll = 1, lr = 0, rl = 0, rr = 1; };
static Sides sidesOf(double l, double r, double pan) {
  auto at = [&](double x) { return ((pan > 0 ? x + pan * (1 - x) : x + pan * (1 + x)) + 1) * 0.7853981633974483; };
  return {(float)std::cos(at(l)), (float)std::sin(at(l)), (float)std::cos(at(r)), (float)std::sin(at(r))};
}
// a song of another program pans as it does there (al::PanLaw::at in dsp/al_mix.h)
static double lawAt(const Level& l, double p) {
  const double x = (std::clamp(p, -1.0, 1.0) + 1) / 2, k = l.lawK;
  switch (l.law) {
    case 1: return p == 0 ? 1 : (4 * l.lawMid - k) * x + (2 * k - 4 * l.lawMid) * x * x;
    case 2: return std::pow(std::min(1.0, 2 * x), k);
    case 3: return k * std::pow(std::sin(x * 1.5707963267948966), 2 * std::log2(k));
    case 4: return std::pow(std::min(1.0, 2 * x), 2);
    case 5: return std::min(1.0, 2 * x);
    default: return 1;
  }
}
std::string Level::key() const {
  std::string k = track.empty() ? "" : "l";
  char b[96];
  auto num = [&](double v) { std::snprintf(b, sizeof b, " %.9g", v); k += b; };
  for (double v : {vol, vca, pan, split ? panL : -1, split ? panR : 1, (double)law, lawK, lawMid}) num(v);
  for (auto* L : {&volLane, &panLane}) { k += "|"; for (auto& p : *L) { num(p.b); num(p.v); num(p.c); k += p.s; } }
  return k;
}
Level levelOf(const song::Song& s, const std::string& track) {
  Level l;
  const int i = s.trackIndex(track);
  if (i < 0) return l;
  const song::Track& t = s.tracks[(size_t)i];
  l.track = t.id;
  l.vol = t.vol; l.vca = s.vcaGain(t); l.pan = t.pan;
  l.split = t.split; l.panL = t.panL; l.panR = t.panR;
  const std::string vid = "t:" + t.id + ":vol", pid = "t:" + t.id + ":pan";
  if (laneOf(s, vid)) l.volLane = s.pauto.at(vid);
  if (laneOf(s, pid)) l.panLane = s.pauto.at(pid);
  if (const Value w = s.value().get("panLaw"); w.isArr() && w.size() >= 2) {
    l.law = std::clamp((int)w.at(0).num(), 0, 5); l.lawK = std::clamp(w.at(1).num(), 1.0, 4.0); l.lawMid = w.size() > 2 ? w.at(2).num() : 1;
  }
  l.tempo = std::make_shared<song::TempoMap>(s.tempo);
  return l;
}
void applyLevel(const Level& l, files::Pcm& p) {
  if (l.track.empty()) return;
  if (p.R.empty()) p.R = p.L;
  const bool vl = !l.volLane.empty(), pl = !l.panLane.empty();
  song::Knob vk, pk;
  vk.kind = song::Knob::Vol;
  pk.kind = song::Knob::Pan;
  auto gains = [&](double sec, float& g) {
    const double b = vl || pl ? l.tempo->beatOf(sec) : 0;
    const double vol = vl ? vk.real(song::ptsAt(l.volLane, b, 0)) : l.vol, pan = pl ? pk.real(song::ptsAt(l.panLane, b, 0.5)) : l.pan;
    g = (float)(vol * l.vca);
    if (l.law && !l.split) return Sides{(float)lawAt(l, -pan), 0, 0, (float)lawAt(l, pan)};
    return sidesOf(l.split ? l.panL : -1, l.split ? l.panR : 1, std::clamp(pan, -1.0, 1.0));  // (with -1 and 1 it is the ordinary pan)
  };
  constexpr size_t kStep = 128;  // a lane moves in steps this small, with straight lines between them
  float g0 = 0;
  Sides a = gains(0, g0);
  for (size_t n = 0; n < p.L.size(); n += kStep) {
    const size_t len = std::min(kStep, p.L.size() - n);
    float g1 = g0;
    Sides b = a;
    if (vl || pl) b = gains((double)(n + len) / p.sr, g1);
    for (size_t k = 0; k < len; ++k) {
      const float f = (float)(k + 1) / (float)len, g = g0 + (g1 - g0) * f, x = p.L[n + k], y = p.R[n + k];
      p.L[n + k] = g * (x * (a.ll + (b.ll - a.ll) * f) + y * (a.rl + (b.rl - a.rl) * f));
      p.R[n + k] = g * (x * (a.lr + (b.lr - a.lr) * f) + y * (a.rr + (b.rr - a.rr) * f));
    }
    a = b;
    g0 = g1;
  }
}

std::string returnScene(const song::Song& s, double rate, const std::string& audioDir, const std::string& ret) {
  // everything that is no part of the return plays into a group nobody hears; what it sends goes on
  const std::string hole = "forOthersNowhere";
  Value S = s.value();
  const Value T = S.get("tracks");
  std::vector<Value> out;
  for (size_t i = 0; i < T.size(); ++i) {
    Value t = fm::objWith(T.at(i), fm::key("solo"), Value::boolean(false));
    const std::string id = text(t.get("id")), kind = text(t.get("kind")), to = text(t.get("out"));
    if (id == ret) t = fm::objWith(fm::objWith(t, fm::key("out"), Value::str("master")), fm::key("mute"), Value::boolean(false));
    else if (to == "master" || (to.empty() && text(t.get("grp")).empty())) t = fm::objWith(t, fm::key("out"), Value::str(hole));
    out.push_back(std::move(t));
  }
  fm::ObjBuilder h;
  h.set(fm::key("id"), Value::str(hole));
  h.set(fm::key("kind"), Value::str("group"));
  h.set(fm::key("name"), Value::str(""));
  h.set(fm::key("vol"), Value::num(0));
  h.set(fm::key("pan"), Value::num(0));
  h.set(fm::key("fx"), fm::makeArr({}));
  h.set(fm::key("clips"), fm::makeArr({}));
  out.push_back(h.build());
  S = fm::objWith(fm::objWithout(S, fm::key("mfx")), fm::key("tracks"), fm::makeArr(std::move(out)));
  Value sc;
  std::string err;
  const std::string made = s.sceneJsonOf(S, rate, audioDir);
  if (!fm::json::read(made, sc, err) || !sc.isObj()) return made;
  return fm::json::toText(fm::objWith(sc, fm::key("master"), Value::num(1)));  // before the Master's fader and headroom
}

}  // namespace fn::imports
