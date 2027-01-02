// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan's own model on this computer. It is part of the program but runs as a process of its own (llama.cpp's
// llama-server, on 127.0.0.1 only, behind a key made at each start), at a low priority: sound never waits for it, and if
// it dies the song does not. Its files lie in <settings>/models/fortuan-4b/. Also here: what it got wrong (kept on this
// computer as lessons) and the self-test.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ai/child.h"
#include "ai/net.h"
#include "frame/json.h"
#include "value.h"

namespace fn::ai {

class Brain {
 public:
  Brain(Jobs& jobs, Http* http, std::string settingsDir);
  ~Brain();
  bool installed() const;
  bool running() const;
  // one question; done(answer, what went wrong, seconds) on the UI thread. Starts the helper when it does not run.
  void ask(const std::string& user, std::function<void(std::string, std::string, double)> done);
  void unload();       // ends the helper and gives its memory back
  double memoryGb() const;  // what the helper holds now, 0 = not known
  std::function<void()> wake;  // after a job was given: the pump looks for its result

  std::string folder() const { return fDir + "/models/fortuan-4b"; }
  std::vector<std::string> program;  // tests: this instead of llama-server

 private:
  bool start();
  Jobs& fJobs;
  Http* fHttp;
  std::string fDir, fUrl, fKey;
  std::unique_ptr<Child> fServer;
  std::shared_ptr<std::atomic<bool>> fEnded;
};

// what it got wrong: one line of JSON per mistake in <settings>/own-ai/misses.jsonl. It never leaves the computer.
void keepMiss(const std::string& settingsDir, const std::string& why, const std::string& request, const std::string& state,
              const std::string& answer);

// the self-test: fixed requests on a made-up song, each with the calls that would be right
struct OwnCase {
  std::string request, right;  // right: a JSON list of calls; "ask" = it must ask back and change nothing
};
const std::vector<OwnCase>& ownCases();
fm::Value ownTestSong();
// did the answer end where the right calls end?
bool ownRight(const fm::Value& song, const OwnCase& c, const std::string& answer);

}  // namespace fn::ai
