// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what another computer can do for this one, and which tracks it should take (docs/native-ui/helper.md). Plain
// functions: no window, no network. lacks() is the one list of plug-ins another computer does not have.
#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "frame/json.h"
#include "plugins/plugins.h"

namespace fn::rest {

// what a computer says about itself to one that knows its code
struct Abilities {
  bool ok = false;          // it answered
  bool same = false;        // the same Fortuan: only then it can run plug-ins for this one
  std::string version, platform;
  int cores = 0;
  std::vector<plug::Found> plugins;  // path: only its format counts ("x.vst3"), never a place on that computer
};

inline std::string abilitiesText(const std::string& version, const std::string& platform, int cores, const std::vector<plug::Found>& list) {
  frame::Json j = frame::Json::object(), L = frame::Json::array();
  j.set("v", 1).set("version", version).set("platform", platform).set("cores", cores);
  for (const plug::Found& f : list) {
    frame::Json p = frame::Json::object();
    p.set("uid", f.uid).set("name", f.name).set("vendor", f.vendor).set("version", f.version).set("format", plug::formatOf(f.path));
    L.push(std::move(p));
  }
  j.set("plugins", std::move(L));
  return j.dump();
}
inline Abilities readAbilities(const std::string& text, bool same) {
  Abilities a;
  bool ok = false;
  const frame::Json j = frame::Json::parse(text, &ok);
  if (!ok || j.type != frame::Json::Obj || j.getNum("v") < 1) return a;
  a.ok = true;
  a.same = same;
  a.version = j.get("version");
  a.platform = j.get("platform");
  a.cores = (int)std::clamp(j.getNum("cores"), 0., 1024.);
  if (const frame::Json* L = j.find("plugins"))
    for (const frame::Json& p : L->a) {
      plug::Found f;
      f.uid = p.get("uid"); f.name = p.get("name"); f.vendor = p.get("vendor"); f.version = p.get("version");
      const std::string k = p.get("format");
      f.path = k == "au" ? "au:" : "x." + k;
      a.plugins.push_back(std::move(f));
    }
  return a;
}

inline const plug::Found* hasPlugin(const std::vector<plug::Found>& list, const std::string& path, const std::string& uid) {
  const std::string k = plug::formatOf(path);
  for (const plug::Found& f : list) if (f.uid == uid && plug::formatOf(f.path) == k) return &f;
  return nullptr;
}
struct Lack { std::string name, vendor, here, there; };  // there: "" = not installed, else its version there, which differs from `here`

// of `wanted`, what the other computer does not have or has in another version
inline std::vector<Lack> lacks(const std::vector<plug::Found>& wanted, const Abilities& other) {
  std::vector<Lack> out;
  for (const plug::Found& w : wanted) {
    const plug::Found* f = hasPlugin(other.plugins, w.path, w.uid);
    if (f && (f->version == w.version || f->version.empty() || w.version.empty())) continue;
    const Lack l{w.name, w.vendor, w.version, f ? f->version : std::string()};
    bool known = false;
    for (const Lack& o : out) known = known || (o.name == l.name && o.there == l.there);
    if (!known) out.push_back(l);
  }
  return out;
}

// one track with plug-ins, as the window shows it
struct HelperTrack {
  std::string id, name;
  std::vector<plug::Found> plugs;
  bool there = false;      // it is sent to the helper
  bool byHand = false;     // armed: somebody may play it
  bool recorded = false;   // its recording is ready to take over
  double pct = -1;         // of one core, all its plug-ins; -1 = not measured
};
constexpr double kHeavyTrack = 15;  // from here on a trip over the network pays

inline int runnable(const HelperTrack& t, const Abilities& h) {
  int n = 0;
  for (const plug::Found& p : t.plugs) n += !p.ara && hasPlugin(h.plugins, p.path, p.uid);
  return n;
}
// the tracks worth sending, the heaviest first. Those played by hand stay, and those the helper cannot run whole
inline std::vector<std::string> worthSending(const std::vector<HelperTrack>& all, const Abilities& h) {
  std::vector<const HelperTrack*> v;
  if (h.ok && h.same)
    for (const HelperTrack& t : all)
      if (!t.there && !t.byHand && t.pct >= kHeavyTrack && !t.plugs.empty() && runnable(t, h) == (int)t.plugs.size()) v.push_back(&t);
  std::stable_sort(v.begin(), v.end(), [](auto* a, auto* b) { return a->pct > b->pct; });
  std::vector<std::string> out;
  for (auto* t : v) out.push_back(t->id);
  return out;
}
inline std::string systemName(const std::string& platform) {
  const std::string p = platform.substr(0, 3);
  return p == "mac" ? "Mac" : p == "win" ? "Windows" : p == "lin" ? "Linux" : platform;
}
inline bool fullCode(const std::string& code) {  // 12 letters and digits, dashes aside
  return std::count_if(code.begin(), code.end(), [](unsigned char c) { return std::isalnum(c); }) == 12;
}

}  // namespace fn::rest
