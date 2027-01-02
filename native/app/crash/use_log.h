// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the use log (Ilja, 30 Dec 2026: "everything that I do in the program gets recorded, but doesn't take up a lot
// of room as well. So you can check crashes, or if something goes wrong"). docs/native-ui/use-log.md.
// Off unless Settings > Developer > "Record what I do" is on. Every press, key, command and edit (with its new value), every
// message, slow picture, stall and sound gap is one short line in a file that is mapped into memory, as crash.h does it: a line
// costs a copy of a few bytes, no disk call and no thread, and what is in it survives whatever ends the program. It stays on
// this computer. Never in it: typed text, names of songs, tracks and clips, sound. UI thread only.
// While that is off, the same lines go round in one small file, and only the last half minute before a fault is kept: the black
// box (beginBox, keep). A program that ended by a crash leaves its half minute behind, and the next start puts it away.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "../../model/ops.h"

namespace fn::use {

constexpr int kFile = 1 << 20, kFiles = 40;  // one file, and how many are kept: never more than 40 MB
constexpr int kLineMax = 280, kPerSecond = 200;  // more lines than that in a second are counted, not written

constexpr int kBox = 192 << 10;       // the black box: one file, used again and again
constexpr uint32_t kBoxMs = 30000;    // what is kept of it
constexpr int kKept = 20;             // faults kept; crashes stay longest

bool on();     // lines are taken, by the log or by the box
bool isLog();  // by the log
bool begin(const std::string& dir, const std::string& about);  // dir = where the files go; false = not possible here (Windows, web, a full disk)
bool beginBox(const std::string& dir, const std::string& about);  // dir: its file, and a text for every fault
void keepIn(const std::string& dir);  // where keep() puts its texts ("" = it keeps nothing); beginBox says it too
std::string keep(const std::string& why);  // something went wrong: the last half minute as a text; the same `why` at most once a minute. "" = not kept
void end();
void line(std::string_view kind, std::string_view text);  // "press", "key", "do", "edit", "says", "slow", "stall", "gap", "stat"...
void clean(std::string_view kind, const std::string& text);  // the same, the user's names taken out first (crash::names)
void merge(std::string_view kind, const std::string& id, const std::string& text);  // as long as `id` stays the same only the last text counts: a drag is one line
void edited(const std::string& label, double step, bool back, const std::vector<fm::Op>& ops);  // back: an undo or a redo led here
std::string valuesOf(const std::vector<fm::Op>& ops);  // "tracks.2.vol=0.71 tracks.2.name=(text)": numbers and switches only

// Around everything the UI thread does. While it lasts the file says so, so a script beside the app sees that it hangs; what
// took longer than a tenth of a second is a line of its own.
struct Busy {
  explicit Busy(const char* what);
  ~Busy();
  Busy(const Busy&) = delete;
  Busy& operator=(const Busy&) = delete;
 private:
  const char* fWhat = nullptr;
  uint32_t fFrom = 0;
};

}  // namespace fn::use
