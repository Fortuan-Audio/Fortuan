// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the safety copy that is written while the song plays (Ilja, Roast Room round five, 31 Dec 2026). The screen's thread only
// takes hold of the song as it is now; a quiet thread of its own packs it, writes it to the disk and changes it over for the last copy. The
// sound threads have no part in it. One copy at a time; the thread is there only while it writes.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "song/song.h"

namespace fn {

class KeepBeside {
 public:
  struct Done { std::string id, err; uint64_t mark = 0; bool ok = false; };
  ~KeepBeside() { drop(); if (fT.joinable()) fT.join(); }
  bool busy() const { return fJob && !fJob->ended; }
  // id, mark: Song::keepId and keepMark() of what is written; side: the text of the .json beside it; wake: called from the thread at the end
  void start(song::Song::CopyJob job, const std::string& id, uint64_t mark, const std::string& file, const std::string& sideFile, const std::string& side, std::function<void()> wake);
  void drop();           // what is being written is old by now: it never reaches its place
  bool take(Done& out);  // it is there (or failed): once
  double slowS = 0;      // a check: the disk takes this long

 private:
  struct Job {
    song::Song::CopyJob song;
    Done done;
    std::string file, sideFile, side;
    std::function<void()> wake;
    std::mutex m;         // held while the file goes to its place
    bool dropped = false;
    double slowS = 0;
    std::shared_ptr<fm::pf::PieceCache> pieces;
    std::atomic<bool> ended{false};
  };
  static void work(const std::shared_ptr<Job>& j);
  std::shared_ptr<Job> fJob;
  std::shared_ptr<fm::pf::PieceCache> fPieces;  // of the last copy: what did not change since is not written out again
  std::string fPiecesOf;
  std::thread fT;
};

}  // namespace fn
