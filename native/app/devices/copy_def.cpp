// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "devices/copy_def.h"

#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>

namespace fn::dev {
namespace {
constexpr std::string_view kSign = "pcopy~", kFxSign = "fcopy~";  // (as long as each other)
std::string safe(const std::string& s) {
  std::string o;
  for (unsigned char c : s) {
    if (c > 32 && c != '%' && c != '~' && c != '|' && c != ';' && c != '"' && c != '\\') { o += (char)c; continue; }
    char b[8];
    std::snprintf(b, sizeof b, "%%%02X", c);
    o += b;
  }
  return o;
}
std::string plain(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) { o += (char)std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
    else o += s[i];
  }
  return o;
}
std::vector<std::string> split(const std::string& s, char by) {
  std::vector<std::string> v;
  for (size_t a = 0;;) {
    const size_t e = s.find(by, a);
    v.push_back(s.substr(a, e == std::string::npos ? e : e - a));
    if (e == std::string::npos) return v;
    a = e + 1;
  }
}
std::string num(double v) { char b[40]; std::snprintf(b, sizeof b, "%.9g", v); return b; }
}  // namespace

bool isCopy(std::string_view t) { return t.substr(0, kSign.size()) == kSign; }
bool isFxCopy(std::string_view t) { return t.substr(0, kFxSign.size()) == kFxSign; }

std::string copyType(const CopyFace& f) {
  char col[16];
  std::snprintf(col, sizeof col, "%08x", (unsigned)f.color);
  std::string s = std::string(f.fx ? kFxSign : kSign) + safe(f.name) + "~" + col + "~";
  for (size_t i = 0; i < f.dials.size(); ++i) {
    const CopyDial& d = f.dials[i];
    s += (i ? ";" : "") + safe(d.k) + "|" + safe(d.label) + "|" + safe(d.unit) + "|" + num(d.lo) + "|" + num(d.hi) + "|" + num(d.def) + "|" + (d.log ? "1" : "0");
  }
  s += "~";
  for (size_t i = 0; i < f.versions.size(); ++i) s += (i ? ";" : "") + safe(f.versions[i]);
  if (f.off >= 0) s += "~" + num(std::round(f.off * 10) / 10);  // (an older Fortuan does not read this far)
  return s;
}

std::string closeText(bool fx, double off) {
  if (off < 0) return "";
  return fx ? off >= 35 ? "close" : off >= 18 ? "alike" : "rough" : off < 3.5 ? "close" : off < 7 ? "alike" : "rough";
}
std::string kindText(const CopyFace& f) {
  const std::string c = closeText(f.fx, f.off), n = std::to_string((int)std::lround(f.off));
  if (f.fx) return c.empty() ? "Copy of an effect. These dials still turn" : "Learned copy, " + c + ": its error lies " + n + " dB under sound";
  if (f.dials.empty()) return f.versions.empty() ? "Recorded: plays back as recorded" : "Recorded: plays and blends its versions";
  return "As recorded: same sound. Dials turned: " + (c.empty() ? "blended between recordings" : c + ", about " + n + " dB off");
}

bool readCopyType(const std::string& t, CopyFace& f) {
  if (!isCopy(t) && !isFxCopy(t)) return false;
  const std::vector<std::string> p = split(t.substr(kSign.size()), '~');
  if (p.size() < 3) return false;
  f = CopyFace();
  f.fx = isFxCopy(t);
  f.name = plain(p[0]);
  f.color = (SkColor)std::strtoul(p[1].c_str(), nullptr, 16) | 0xff000000u;
  if (!p[2].empty())
    for (const std::string& one : split(p[2], ';')) {
      const std::vector<std::string> q = split(one, '|');
      if (q.size() < 7 || f.dials.size() >= 8) continue;
      CopyDial d;
      d.k = plain(q[0]); d.label = plain(q[1]); d.unit = plain(q[2]);
      d.lo = std::atof(q[3].c_str()); d.hi = std::atof(q[4].c_str()); d.def = std::atof(q[5].c_str());
      d.log = q[6] == "1" && d.lo > 0;
      if (!d.k.empty() && d.hi > d.lo) f.dials.push_back(d);
    }
  if (p.size() > 3 && !p[3].empty())
    for (const std::string& v : split(p[3], ';')) if (f.versions.size() < 4) f.versions.push_back(plain(v));
  if (p.size() > 4 && !p[4].empty()) f.off = std::atof(p[4].c_str());
  return true;
}

const DeviceDef* copyDef(const std::string& t) {
  if (!isCopy(t) && !isFxCopy(t)) return nullptr;
  static std::mutex m;  // scenes are built beside the UI too
  static std::map<std::string, std::unique_ptr<DeviceDef>> made;
  std::lock_guard<std::mutex> l(m);
  if (const auto it = made.find(t); it != made.end()) return it->second.get();
  CopyFace f;
  if (!readCopyType(t, f)) return made[t].get();
  auto d = std::make_unique<DeviceDef>();
  d->type = t;
  d->name = f.name;
  d->group = "Copies";
  d->desc = kindText(f);
  d->inst = !f.fx;
  d->offered = false;
  d->color = f.color;
  d->family = f.fx ? Family::Drive : Family::Sampler;
  auto par = [&](const char* k, const char* label, const char* unit, double lo, double hi, double def, bool log, const char* tip) {
    ParamDef p;
    p.k = k; p.label = label; p.unit = unit; p.lo = lo; p.hi = hi; p.def = def; p.log = log; p.tip = tip;
    d->params.push_back(p);
  };
  Tab tab;
  tab.name = "Main";
  if (!f.dials.empty()) {
    Section s;
    const std::string close = closeText(f.fx, f.off);
    s.name = f.name + (close.empty() ? "" : " · copy, " + close);
    for (const CopyDial& c : f.dials) { par(c.k.c_str(), c.label.c_str(), c.unit.c_str(), c.lo, c.hi, c.def, c.log, f.fx ? "Learned in steps, blended between" : "Recorded in steps, blended between"); s.params.push_back(c.k); }
    tab.sections.push_back(s);
  }
  if (!f.versions.empty()) {
    Section s;
    s.name = "Versions";
    for (size_t i = 0; i < f.versions.size(); ++i) {
      const std::string k = "cpv" + std::to_string(i + 1);
      par(k.c_str(), f.versions[i].c_str(), "%", 0, 100, 0, false, "How much of this version is in the sound");
      s.params.push_back(k);
    }
    tab.sections.push_back(s);
  }
  if (f.fx) {
    par("cpmix", "Mix", "%", 0, 100, 100, false, "Between the sound as it comes in and the copy");
    Section own;
    own.name = "Copy";
    own.params = {"cpmix"};
    tab.sections.push_back(own);
    d->tabs.push_back(tab);
    return (made[t] = std::move(d)).get();
  }
  par("cpcut", "Filter", "Hz", 60, 20000, 20000, true, "Takes away what is above");
  par("cpatk", "Attack", "s", 0, 3, 0, false, "Fades each note in");
  par("cprel", "Release", "x", .1, 8, 1, true, "How long notes ring, against original");
  par("cpdrv", "Drive", "%", 0, 100, 0, false, "Warm distortion");
  par("cpspc", "Space", "%", 0, 100, 0, false, "A small room");
  Section own;
  own.name = "Shape";
  own.params = {"cpcut", "cpatk", "cprel", "cpdrv", "cpspc"};
  ChoiceDef mono;
  mono.k = "cpmono"; mono.label = "One note"; mono.check = true; mono.def = "0"; mono.tip = "A new note ends the one before";
  d->choices.push_back(mono);
  own.choices = {"cpmono"};
  tab.sections.push_back(own);
  d->tabs.push_back(tab);
  return (made[t] = std::move(d)).get();
}

}  // namespace fn::dev
