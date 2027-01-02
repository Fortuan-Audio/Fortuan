// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the recordings of tracks with plug-ins that lie in the song (docs/native-ui/plugins.md, "Recordings that stand
// in"). A song opened where a plug-in is missing plays them; on Fortuan OS they also stand by for a plug-in that crashes, and
// everywhere for one that runs on the helper computer.
//  - the sound: part "standby/<track>.flac" of the file. What it is of: view value "standby" = {track: {sig, g, n, last, sr}}.
//    It is no part of the undo history, and making one is no edit of the song.
//  - the app makes them while nothing plays (rest/standby.h), the engine plays them (engine/mix/stand_in.h, "rec" of a node).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "devices/song_link.h"
#include "edits.h"
#include "json.h"
#include "scene.h"
#include "sha256.h"
#include "song/song.h"
#include "zip.h"

namespace fn::song {
using fm::Value;
std::function<PlugPlace(const std::string&, const std::string&, const std::string&)> Song::plugPlace;
bool Song::standbyAll = false;

namespace {
std::string text(const Value& v) { return v.isStr() ? std::string(v.str()) : std::string(); }
bool on(const Value& d) { return !(d.get("on").isBool() && !d.get("on").boolean()); }
bool gone(const Value& plug) {
  return plug.isObj() && Song::plugPlace && !Song::plugPlace(text(plug.get("path")), text(plug.get("uid")), text(plug.get("name"))).here;
}
std::string partOf(const std::string& id) {
  std::string s = "standby/";
  for (char c : id) s += std::isalnum((unsigned char)c) || c == '_' || c == '-' ? c : '_';
  return s + ".flac";
}
// what another computer or another start writes differently, though the track sounds the same
std::string plain(const std::string& s) {
  std::string o;
  o.reserve(s.size());
  const std::string away = ",\"away\":true";  // on the helper computer it sounds the same
  for (size_t i = 0; i < s.size();) {
    if (s.compare(i, away.size(), away) == 0) { i += away.size(); continue; }
    bool cut = false;
    for (const char* k : {"\"open\":", "\"path\":", "\"maker\":", "\"from\":", "\"key\":"}) {
      const size_t n = std::char_traits<char>::length(k);
      if (s.compare(i, n, k) != 0) continue;
      size_t e = i + n;
      if (e < s.size() && s[e] == '"') { for (++e; e < s.size() && s[e] != '"'; ++e) if (s[e] == '\\') ++e; ++e; }
      else while (e < s.size() && s[e] != ',' && s[e] != '}') ++e;
      i = std::min(e, s.size());
      cut = true;
      break;
    }
    if (!cut) o += s[i++];
  }
  return o;
}
}  // namespace

// the plug-ins a recording of this track would hold: its instrument and its effects up to the first one that stays live
std::vector<Value> Song::standbyPlugs(int ti) const {
  std::vector<Value> out;
  if (ti < 0 || ti >= (int)tracks.size() || tracks[ti].bus || tracks[ti].group || tracks[ti].frozen) return out;
  const Value t = trackValue(ti), F = t.get("fx");
  if (const Value p = dev::songPlug(t.get("inst")); p.isObj()) out.push_back(p);
  if (!fm::scene::truthy(t.get("fxByp")))
    for (int i = 0, n = liveFxFrom(ti, Render::Post); i < n; ++i)
      if (const Value p = dev::songPlug(F.at((size_t)i)); p.isObj() && on(F.at((size_t)i))) out.push_back(p);
  return out;
}

bool Song::plugsMissing(int ti) const {
  for (auto& p : standbyPlugs(ti)) if (gone(p)) return true;
  return false;
}

bool Song::standsBy(int ti) const {
  if (standbyAll) return true;
  if (!plugAway || ti < 0 || ti >= (int)tracks.size()) return false;
  const bool asked = toHelper(tracks[(size_t)ti].id);
  for (auto& p : standbyPlugs(ti)) if (plugAway(*this, text(p.get("path")), text(p.get("uid")), asked)) return true;
  return false;
}

std::vector<std::string> Song::plugNames(bool missingOnly) const {
  std::vector<std::string> out;
  auto add = [&](const Value& p) {
    if (!p.isObj() || (missingOnly && !gone(p))) return;
    const std::string n = text(p.get("name"));
    if (std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
  };
  const Value T = value().get("tracks"), M = value().get("mfx");
  for (size_t i = 0; i < T.size(); ++i) {
    add(dev::songPlug(T.at(i).get("inst")));
    for (size_t k = 0; k < T.at(i).get("fx").size(); ++k) add(dev::songPlug(T.at(i).get("fx").at(k)));
  }
  for (size_t k = 0; k < M.size(); ++k) add(dev::songPlug(M.at(k)));
  return out;
}

std::string Song::standbySig(const std::string& scene, const std::string& autoList, double to) {
  return fm::Sha256::hex(plain(scene) + "|" + autoList + "|" + std::to_string(to)).substr(0, 24);
}

bool Song::standbyHas(const std::string& track, const std::string& sig) const {
  const Value s = fFile.view.get("standby").get(track);
  return s.isObj() && (sig.empty() || text(s.get("sig")) == sig);
}

std::string Song::standbyBytes(const std::string& track) const {
  const std::string part = partOf(track);
  for (auto& p : fNewParts) if (p.name == part) return p.bytes;
  if (fFile.bytes.empty() || fFile.isAudiolab) return "";
  fm::zip::Reader z;
  std::string out, e;
  return z.open(fFile.bytes, e) && z.get(part, (size_t)2 << 30, out, e) ? out : "";
}

void Song::putStandby(const std::string& track, const Standby& s) {
  const std::string part = partOf(track);
  fNewParts.erase(std::remove_if(fNewParts.begin(), fNewParts.end(), [&](auto& p) { return p.name == part; }), fNewParts.end());
  fm::pf::SaveInfo::Part p;
  p.name = part;
  p.bytes = s.flac;
  fNewParts.push_back(std::move(p));
  fm::ObjBuilder o;
  o.set(fm::key("sig"), Value::str(s.sig));
  o.set(fm::key("g"), Value::num(s.gain));
  o.set(fm::key("n"), Value::num(s.fx));
  o.set(fm::key("last"), Value::str(s.last));
  o.set(fm::key("sr"), Value::num(s.sr));
  const Value V = fFile.view.get("standby");
  setViewValue("standby", fm::objWith(V.isObj() ? V : fm::emptyObj(), fm::key(track), o.build()), false);
  fStandWav.erase(track);
  readStandby();
}

void Song::tidyStandby() {
  const Value V = fFile.view.get("standby");
  if (!V.isObj()) return;
  fm::ObjBuilder b;
  uint32_t kept = 0;
  for (uint32_t i = 0; i < V.obj()->size(); ++i) {
    const int ti = trackIndex(fm::keyText(V.obj()->keyAt(i)));
    if (standbyPlugs(ti).empty()) continue;
    b.set(V.obj()->keyAt(i), V.obj()->valAt(i));
    ++kept;
  }
  if (kept != V.obj()->size()) setViewValue("standby", b.build(), false);
}

std::vector<std::string> Song::standbyDropped() const {
  std::vector<std::string> out;
  if (fFile.bytes.empty() || fFile.isAudiolab) return out;
  std::set<std::string> keep;
  if (const Value V = fFile.view.get("standby"); V.isObj())
    for (uint32_t i = 0; i < V.obj()->size(); ++i) keep.insert(partOf(fm::keyText(V.obj()->keyAt(i))));
  fm::zip::Reader z;
  std::string e;
  if (!z.open(fFile.bytes, e)) return out;
  for (auto& x : z.entries()) if (x.name.rfind("standby/", 0) == 0 && !keep.count(x.name)) out.push_back(x.name);
  return out;
}

// the recordings that are wanted now as sound files the engine reads (as writeAudio does for the clips)
void Song::readStandby() {
  const Value V = fFile.view.get("standby");
  if (!V.isObj() || fAudioDir.empty()) return;
  for (uint32_t i = 0; i < V.obj()->size(); ++i) {
    const std::string id = fm::keyText(V.obj()->keyAt(i));
    const int ti = trackIndex(id);
    if (ti < 0 || fStandWav.count(id) || !(standsBy(ti) || plugsMissing(ti))) continue;
    const std::string bytes = standbyBytes(id);
    if (bytes.empty()) continue;
    Audio a;
    a.part = "x.flac";
    std::vector<float> L, R;
    double rate = 48000;
    std::string e;
    if (!decodeSound(bytes, a, L, R, rate, e)) continue;
    std::error_code ec;
    std::filesystem::create_directories(fAudioDir, ec);
    const std::string name = "st_" + partOf(id).substr(8, partOf(id).size() - 13) + "_" + text(V.obj()->valAt(i).get("sig")).substr(0, 12) + ".wav";
    if (writeSound(fAudioDir + "/" + name, L, R, (int)std::lround(rate))) fStandWav[id] = name;
  }
}

Value Song::standbyInScene(const Value& sc, bool recording) const {
  const Value V = fFile.view.get("standby"), N = sc.get("nodes");
  if (!V.isObj() || fStandWav.empty()) return sc;
  std::vector<Value> nodes;
  bool any = false;
  for (size_t i = 0; i < N.size(); ++i) {
    Value n = N.at(i);
    const std::string id = text(n.get("id"));
    const auto w = fStandWav.find(id);
    const Value s = V.get(id);
    const int ti = w == fStandWav.end() ? -1 : trackIndex(id);
    const bool clips = n.get("clips").size() > 0 || n.get("aclips").size() > 0;
    if (ti >= 0 && s.isObj() && clips && !standbyPlugs(ti).empty() && ((!recording && standsBy(ti)) || plugsMissing(ti))) {
      const Value F = n.get("fx");
      size_t holds = std::min((size_t)std::max(0.0, s.get("n").num()), F.size());
      const std::string last = text(s.get("last"));
      for (size_t k = 0; k < F.size() && !last.empty(); ++k) if (text(F.at(k).get("id")) == last) holds = k + 1;
      fm::ObjBuilder r;
      r.set(fm::key("f"), Value::str(fAudioDir + "/" + w->second));
      r.set(fm::key("g"), Value::num(s.get("g").isNum() ? s.get("g").num() : 1));
      r.set(fm::key("n"), Value::num((double)holds));
      n = fm::objWith(n, fm::key("rec"), r.build());
      any = true;
    }
    nodes.push_back(n);
  }
  return any ? fm::objWith(sc, fm::key("nodes"), fm::makeArr(std::move(nodes))) : sc;
}
}  // namespace fn::song
