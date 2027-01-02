// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a program that works for the app in the background (Cortex's training helper). It gets commands on its
// stdin and answers with lines on its stdout; its stderr goes to a file. It runs at the lowest priority, gets none of the
// app's other open files, and ends with the app.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fn::ai {

class Child {
 public:
  Child();
  ~Child();  // ends the program if it still runs
  Child(const Child&) = delete;
  Child& operator=(const Child&) = delete;
  // args[0] = the program's full path. onLine and onEnd (its exit code) come from the reading thread.
  bool start(const std::vector<std::string>& args, const std::string& errFile, std::function<void(const std::string&)> onLine,
             std::function<void(int)> onEnd);
  bool gentle = true;  // at the lowest priority; false = as the app itself (a rehearsal measures what the sound costs)
  void say(const std::string& line);
  void closeInput();  // nothing more to say: a program that reads to the end goes on
  void kill();
  int64_t id() const;  // its process number, 0 = it does not run
  // Runs a program to its end; -1 = not started, or ended because `stop` went up.
  static int run(const std::vector<std::string>& args, const std::atomic<bool>& stop);

 private:
  struct Sys;
  std::unique_ptr<Sys> fS;
  std::thread fRead;
};

}  // namespace fn::ai
