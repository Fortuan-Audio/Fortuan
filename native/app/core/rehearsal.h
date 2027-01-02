// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the show rehearsal (docs/native-ui/stage-safety.md). It plays the set before the show does: every song of the
// set list for a short while, with parts, holds, Mutes and macros pressed at random, several a second, and the change to the next
// song. What goes wrong there is said beforehand: a crash and what was pressed last, sound that came late, how close to the limit
// a song gets, plug-ins that stop or are not here, missing sounds, songs that cannot follow without a stop.
// It runs as a program of its own beside the app (this same program with --rehearse), silent, on copies of the songs and of the
// settings: whatever it does, the app, the songs and the settings stay as they are. It uses the sound card and the buffer of the
// show. It ends as soon as somebody plays. Nothing of it runs unless it is started.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fn {
class AppCore;
struct SetSong;
}
namespace fn::rehearse {

constexpr double kClose = 80;  // percent of the time a buffer has: from here on a song is worth a look

struct Result {                   // of one song
  enum State { Waits, Plays, Done } state = Waits;
  std::string path, name;
  double load = -1;               // the highest second, percent; -1 = not measured
  int presses = 0;
  std::vector<std::string> says;  // what to look at; empty = fine
};

class Run {
 public:
  explicit Run(AppCore& app);
  ~Run();
  static inline double seconds = 20;  // for each song
  static inline int seed = 0;         // 0 = other presses every time
  std::function<void()> onChange;     // the window
  // false = it cannot start now (said in a notification)
  bool start(const std::string& set, const std::vector<SetSong>& songs);
  void stop(const std::string& why);
  void frame();                       // UI thread: news of the program, and the end when somebody plays
  bool on() const;
  const std::vector<Result>& results() const { return fR; }
  const std::string& said() const { return fSaid; }  // why it ended before the end
  const std::string& set() const { return fSet; }
  int toLook() const;                 // songs with something to look at
  // the last whole rehearsal of this set in words, for the ready check: "" = there was none. fine: nothing to look at
  static std::string last(AppCore& app, const std::string& set, bool& fine);

 private:
  struct Sys;
  void launch(int from);
  void line(const std::string& l);
  void over(int code);
  void ended(const std::string& why);
  AppCore& fA;
  std::unique_ptr<Sys> fS;
  std::vector<Result> fR;
  std::string fSet, fSaid, fPress;
  int fAt = -1;
  bool fWhole = false, fNoCard = false;
};

// main() calls this first, as ai::splitChild: `--rehearse <folder>`. true = it ran, leave with `code`
bool child(int argc, const char* const* argv, int& code);
extern std::function<void(AppCore&, int song, int press)> onPress;  // tests: a fault in the middle of the show

}  // namespace fn::rehearse

namespace fn {
void openRehearsal(AppCore& app);  // the window; it starts when there is nothing to show yet
}
