// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what you use often comes first (Ilja, Roast Room round five, 31 Dec 2026; docs/design/fewer-things.md). Each use counts
// one, and what was counted fades as other things are used: half of it is gone after HALF uses. So a week with the mixer moves the
// mixer's commands up, and they step back by themselves. Ids only, in the session file on this computer; nothing is sent.
#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "frame/json.h"

namespace fn::frame {

class Often {
 public:
  static constexpr double HALF = 120, ENOUGH = 1.4;  // twice lately is often; once is not
  static constexpr size_t MOST = 80;
  void used(const std::string& id) {
    if (id.empty()) return;
    for (auto& k : fN) k.second *= kFade();
    fN[id] += 1;
    if (fN.size() > MOST) fN.erase(std::min_element(fN.begin(), fN.end(), [&](auto& a, auto& b) { return a.first != id && (b.first == id || a.second < b.second); }));
  }
  double score(const std::string& id) const { auto it = fN.find(id); return it == fN.end() || it->second < ENOUGH ? 0 : it->second; }
  std::vector<std::string> top(size_t most) const {  // the most used first
    std::vector<std::pair<double, std::string>> v;
    for (auto& k : fN) if (k.second >= ENOUGH) v.push_back({-k.second, k.first});
    std::sort(v.begin(), v.end());
    std::vector<std::string> r;
    for (auto& k : v) if (r.size() < most) r.push_back(k.second);
    return r;
  }
  Json toJson() const {
    Json j = Json::object();
    for (auto& k : fN) if (k.second > 0.05) j.set(k.first, Json(std::round(k.second * 1000) / 1000));
    return j;
  }
  void from(const Json* j) {
    fN.clear();
    if (!j || j->type != Json::Obj) return;
    for (auto& [id, v] : j->o) if (v.num() > 0 && v.num() < 1e4 && fN.size() < MOST) fN[id] = v.num();
  }

 private:
  static double kFade() { static const double f = std::pow(0.5, 1 / HALF); return f; }
  std::map<std::string, double> fN;
};

Often& oftenSettings();  // the settings changed by hand in the Settings window (settings.cpp)

}  // namespace fn::frame
