// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Time Machine. Versions of every song on disk (made by themselves a few seconds after an edit, at each
// save, by hand, and before going back), kept as a tree: going back to an old version and carrying on grows a fork.
// The window is the web app's: a timeline with forks, a slider, the song's picture at that moment, hearts, stars, names.
#pragma once
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/ui/widgets.h"
#include "frame/json.h"

namespace fn::frame {

struct Snapshot {
  int id = 0;
  double time = 0;    // unix seconds
  std::string label;  // "Before update", "Saved", a name the user gave
  double bytes = 0;   // on disk
  std::string song;   // the song it belongs to: its file, or its name while it has none
  std::string name;   // the song's name then
  std::string kind = "auto";  // auto, open, save, manual (named or made by hand), before (the safety copy before going back)
  int parent = 0;             // the version it grew from (0 = none)
  bool head = false;          // the version the song is at now
  bool fav = false;
  int stars = 0;
  int tracks = -1, clips = 0, notes = 0;  // -1 = not known (older versions)
  double bpm = 0;
  std::string hash;  // of the song: an unchanged song makes no new version
  std::string node;  // its id in the song's file (.421): the same on every computer
  bool away = false;     // its data is only in the song's file
  bool earlier = false;  // from the app before this one: never thinned out
};

class TimeMachine {
 public:
  TimeMachine(std::string dir, int keep = 100);
  const std::vector<Snapshot>& list() const { return fSnaps; }  // oldest first
  std::vector<Snapshot> listOf(const std::string& song) const;
  Snapshot add(const std::string& label, const std::string& data, double now);
  // `s` brings label, kind, song, name and the counts; the version grows from the song's head and becomes it
  Snapshot add(Snapshot s, const std::string& data, double now);
  bool read(int id, std::string* data) const;
  const Snapshot* find(int id) const;
  void change(const Snapshot& s);  // label, kind, heart, stars
  void remove(int id);             // later versions connect to the one before it
  void setHead(int id);
  // A song was opened: the versions in its file join the list. Those the list has already (by `node`) stay as they are;
  // `parents` = the node each one grew from, `now` = the node the song is at ("" = unknown), `hash` = songHash of it.
  void takeIn(const std::string& song, std::vector<Snapshot> found, const std::vector<std::string>& parents, const std::string& now, const std::string& hash);
  bool store(int id, const std::string& data);  // an `away` version gets its own copy in the settings folder
  std::function<bool(const Snapshot&, std::string* data)> fetch;  // reads an `away` version out of the open song's file
  static std::string songHash(const std::string& data);
  void moveSong(const std::string& from, const std::string& to);  // the song got its file: its versions go with it
  void setKeep(int n) { fKeep = n; prune(); }
  // Over `keep` versions of a song: thinned so that recent work stays dense and old work sparse. The newest, the current
  // one, named ones, hearts, stars and forks stay; safety copies go last.
  void prune();
  uint64_t rev = 0;  // counts changes (the open window looks at it)

 private:
  Snapshot* get(int id);
  void drop(int id);
  void saveIndex();
  std::string file(int id) const { return fDir + "/" + std::to_string(id) + ".snap"; }
  std::string fDir;
  std::vector<Snapshot> fSnaps;
  int fKeep, fNext = 1;
};

// what the window draws of a version
struct SongSketch {
  struct Clip { double start, len; bool mute; };
  struct Track { std::string name; SkColor color; std::vector<Clip> clips; };
  struct Part { double start, len; SkColor color; };
  std::vector<Track> tracks;
  std::vector<Part> parts;
  double bpm = 120, end = 16;
  int clips = 0, notes = 0;
};
bool sketchSong(const std::string& data, SongSketch& out);  // data = the song's file on line one, then the song as text

struct TimeMachineHooks {
  std::string song, name;                                                  // which song's versions
  std::function<bool()> pending;                                           // changes wait for the next version
  std::function<void()> moved;                                             // another version is looked at, or the list changed
  std::function<void()> snapNow;                                           // "Snapshot now"
  std::function<void(const Snapshot&, const std::string& data)> restore;   // go back (keeps the present first)
  std::function<void(const Snapshot&, const std::string& data)> copy;      // open it as a song of its own
  // where the bars at the playhead began to sound as they do in line[0]; line = that version, the one it grew from, and so on.
  // tell(done, id, text): a line to show, and at the end the version (0 = none)
  std::function<void(const std::vector<int>& line, std::function<void(bool done, int id, const std::string& text)> tell)> findSound;
  std::function<void()> stopSound;
  std::function<Json()> place;                                             // where the window was: [x, y, w, h]
  std::function<void(const Json&)> setPlace;
};
ui::View* openTimeMachine(ui::Window& w, TimeMachine& tm, TimeMachineHooks hooks);  // open already = closes it (nullptr)

}  // namespace fn::frame
