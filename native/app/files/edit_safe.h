// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: every edit is on the disk a moment after it was made, also while the song plays.
//  - the autosave (core/song_keep.cpp) writes a whole song every few minutes. In between, each edit goes to the end of a
//    small file in the settings folder ("edits", model/edit_log.h), with the sounds that are new since the last copy;
//  - the app only hands over the song's root, which never changes (model/value.h). What is different, the writing and the
//    disk are the work of one thread that comes after everything else; edits that come faster than it writes become one;
//  - the file goes as soon as the song is saved, or kept in "autosave". What still lies there at the next start was not:
//    back() makes a kept copy of it, and that comes back the way unsaved songs always do.
// Not in it: a dial still in the hand, and settings a plug-in has not told the app yet.
#pragma once
#include <memory>
#include <string>
#include <vector>

namespace fn::song { class Song; }

namespace fn::files {
void calm();  // this thread works after everything else, the sound first of all

class EditSafe {
 public:
  struct Back {               // one song that was brought back
    std::string kept, name, path;   // its copy in "autosave" (Song::keepId)
    std::string error;              // not empty: it could not be
    double at = 0;                  // the last edit, seconds since 1970
    bool apart = false;             // its file was saved elsewhere since: this is a song of its own
    std::vector<std::string> takes; // recordings that are in it (TakeSafe)
  };
  EditSafe();
  ~EditSafe();                                // what is still to be written is written first
  void open(const std::string& settingsDir);  // finds what was left behind; nothing is written before the first edit
  bool lost() const { return !fLost.empty(); }
  // makes kept copies of all of it. Touches nothing of the app, so it may run on another thread; once
  std::vector<Back> back(bool history, int undoSteps);

  // the song as it is now (it has a keepId). takes: recordings whose sound is in it. Costs next to nothing when nothing changed
  void note(const song::Song& s, std::vector<std::string> takes);
  void undone(const song::Song& s);           // back at what its file has, by Undo: nothing was written, so Redo needs every sound again
  void done(const song::Song& s);             // it is saved, kept, or as its file has it: its edits are not needed any more
  std::string trouble();                      // why nothing can be written, once per trouble; "" = all is well
  bool settle(double seconds);                // waits until all is written (tests)

 private:
  struct Work;
  struct Lost;
  std::string fRoot, fSettings;
  std::unique_ptr<Work> fWork;
  std::vector<std::unique_ptr<Lost>> fLost;
};

}  // namespace fn::files
