// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Sound history, a part of the Time Machine. It finds the version where a few bars began to sound as they do
// now, and says what changed there. The older versions of those bars are rendered quietly and halved each time (64 versions
// take about 7 renders); a version whose song is the same in those bars is not rendered at all. Play, keys and recording go
// first; it carries on when they are done.
#pragma once
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/ui/view.h"

namespace fn {
class AppCore;
}
namespace al::mm {
struct Result;
}
namespace fm {
class Value;
}

namespace fn::rest {

namespace soundhist {
// what one hears differently from `was` to `is` ("" = the same to the ear), the largest change first; the first `lead`
// seconds are only there so that what rings on is right. names: track id -> name
std::string changed(const al::mm::Result& was, const al::mm::Result& is, double lead, const std::map<std::string, std::string>& names);

// The halving. at(0) is the version asked about, n - 1 the oldest. next() = the one to compare with at(0), -1 = done.
struct Search {
  explicit Search(int n) : hi(n) {}
  int lo = 0, hi;          // lo sounds the same, hi differs (hi = n: not known that any differs)
  bool old = false;        // the oldest was asked
  int next() const { return hi - lo <= 1 ? -1 : old ? (lo + hi) / 2 : hi - 1; }
  void tell(int i, bool same) { if (!old) { old = true; if (!same) hi = i; else lo = i; return; } (same ? lo : hi) = i; }
};
}  // namespace soundhist

class SoundHistory : public ui::View {  // a hidden view of the window's root
 public:
  struct Version { int id = 0; std::function<bool(fm::Value& song)> read; };
  struct Told {
    bool done = false;
    int id = 0;           // found: the version where it began (0 = none)
    std::string text;     // one line for the window
  };
  explicit SoundHistory(AppCore& app);
  ~SoundHistory() override;
  void find(std::vector<Version> line, std::function<void(const Told&)> tell);  // line: newest first, each grew from the next
  void stop();
  bool busy() const { return fRun != nullptr; }
  int renders() const { return fRenders; }
  void wake(double now) override;
  static inline double quietSec = 1;  // after Play, a key or an edit

 private:
  struct Heard;  // one version's bars: what it depends on, and how it sounds
  struct Run;
  void step();
  bool prepare(int i);
  void render(int i);
  void finish(int id, const std::string& text);
  void say(const std::string& text);
  AppCore& fApp;
  std::shared_ptr<Run> fRun;
  std::map<size_t, std::shared_ptr<al::mm::Result>> fKept;  // by content: asking again costs nothing
  int fRenders = 0;
};

}  // namespace fn::rest
