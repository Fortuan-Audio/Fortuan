// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once
#include <algorithm>
#include <map>
#include <set>

#include "song/engine.h"

namespace fn::rest {

struct HardwarePort {
  std::function<bool(const unsigned char*, int)> send;
  std::function<bool(const unsigned char*, int, int64_t)> early = nullptr;
};
using HardwarePorts = std::map<std::string, HardwarePort>;

// Only the MIDI sender's thread uses this state. Keep one release per missing port, channel and key.
class HardwareDelivery {
 public:
  bool waiting() const { return !fReleases.empty(); }

  void send(std::vector<song::Engine::HardwareNote>& wait, const HardwarePorts& ports, int64_t now) {
    for (auto it = fReleases.begin(); it != fReleases.end();) {
      if (const auto to = ports.find(it->first); to != ports.end()) {
        std::erase_if(it->second, [&](const auto& release) {
          const unsigned char message[]{release.first, release.second, 0};
          return to->second.send(message, 3);
        });
      }
      if (it->second.empty()) it = fReleases.erase(it);
      else ++it;
    }

    std::vector<std::string> behind;
    std::erase_if(wait, [&](const song::Engine::HardwareNote& n) {
      if (std::find(behind.begin(), behind.end(), n.port) != behind.end()) return false;
      const bool due = n.ns <= now + 200000 || n.ns >= now + 2000000000LL;
      const auto to = ports.find(n.port);
      const bool ready = to != ports.end() && !fReleases.contains(n.port);
      const int len = (n.b[0] & 0xe0) == 0xc0 ? 2 : 3;  // program and pressure are two bytes long
      if (ready && n.ns > now && n.ns < now + 20000000LL && to->second.early && to->second.early(n.b, len, n.ns))
        return true;
      if (!due) { behind.push_back(n.port); return false; }
      if (ready && to->second.send(n.b, len)) return true;
      if ((n.b[0] & 0xf0) == 0x80 || ((n.b[0] & 0xf0) == 0x90 && n.b[2] == 0))
        fReleases[n.port].emplace((unsigned char)(0x80 | (n.b[0] & 15)), n.b[1]);
      return true;
    });
  }

 private:
  std::map<std::string, std::set<std::pair<unsigned char, unsigned char>>> fReleases;
};

}  // namespace fn::rest
