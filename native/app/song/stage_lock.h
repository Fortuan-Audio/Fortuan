// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Stage lock (Settings > Live, off by default; docs/native-ui/stage-safety.md): while Live is on and the song plays, no press can
// end the sound by accident. Stop, Live and Stop all sound want a second press; what would change the song, the sound card or the
// app waits until the song has stopped. What the app does by itself (the set list, another app's clock, an unplugged card) passes.
#pragma once
#include <chrono>
#include <functional>
#include <string>

namespace fn::song {

class StageLock {
 public:
  using Clock = std::chrono::steady_clock;
  std::function<bool()> on;                            // switched on, Live is on and the song plays
  std::function<void(const std::string& text)> say;
  std::function<Clock::time_point()> now;              // tests
  int kept = 0;                                        // presses that were held back

  bool active() const { return on && on(); }

  // Stop and its like: true = go on. The first press only says what a second one does
  bool again(const std::string& what) {
    if (!active()) return true;
    const auto t = now ? now() : Clock::now();
    if (fWhat == what && t - fAt < std::chrono::seconds(3)) { fWhat.clear(); return true; }
    fWhat = what;
    fAt = t;
    ++kept;
    if (say) say("Stage lock: press again to " + what);
    return false;
  }
  // everything else that would end the sound: true = not now
  bool holds() {
    if (!active()) return false;
    ++kept;
    if (say) say("Stage lock: stop the song first");
    return true;
  }

 private:
  std::string fWhat;
  Clock::time_point fAt{};
};

}  // namespace fn::song
