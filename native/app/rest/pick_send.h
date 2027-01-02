// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: picks go to Claude by themselves (Ilja, 1 Jan 2027). What is picked in Fortuan (a Lab's window, sound
// rounds, Scaling Lab, Artist Name Lab) waits in a file, and after a quiet minute goes in one message to a Claude routine
// ("fire" address, one key in the Keychain). Nothing shows while it works; when a pick cannot arrive, a notification that
// stays says why. Only on a computer that has a key or Fortuan Link: everywhere else it does nothing. docs/native-ui/picks.md.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ai/net.h"

namespace fn {
class AppCore;
namespace frame { class Prefs; }
}

namespace fn::rest {

class PickSend {
 public:
  static constexpr double kQuiet = 60, kLongest = 300, kLinkOff = 300;  // seconds
  static constexpr const char* kKeyAccount = "claude-picks";
  PickSend(std::string settingsDir, frame::Prefs& prefs, std::unique_ptr<ai::Http> http, std::unique_ptr<ai::KeyStore> keys);
  ~PickSend();

  bool can() const { return fHttp != nullptr; }  // this system can send at all
  bool on() const;                               // a key is here, or Fortuan Link is (this computer sends picks)
  bool hasKey() const;
  bool setKey(const std::string& pasted);        // "trig_… sk-ant-…" as one paste; false = not both in it
  void add(const std::string& line);             // one pick, made now
  void putByLab(const std::string& text);        // what a Lab's window wrote (labs/lab_folder.h)
  void tick(double now);                         // now = wall seconds. Looks for new picks, sends, notes problems
  void wait();                                   // tests: until the request in flight is answered
  size_t waiting() const { return fLines.size(); }
  std::string problem() const { return fProblem; }  // "" = all is well
  std::string state() const;                        // one line for the Picks page

  std::function<void(const std::string&)> onProblem;  // "" = gone

 private:
  void load();
  void keep() const;
  void look();
  void send(double now);
  void judge(double now);
  std::string fDir, fRoutine, fProblem, fSendError;
  frame::Prefs& fPrefs;
  std::unique_ptr<ai::Http> fHttp;
  std::unique_ptr<ai::KeyStore> fKeys;
  std::vector<std::string> fLines;
  std::vector<std::pair<std::string, std::string>> fSeen;  // a watched setting as it was last looked at
  double fFirst = 0, fLast = 0, fRetry = 0, fSent = 0, fNow = 0;
  int fNoAnswer = 0;
  bool fBusy = false;
  std::unique_ptr<ai::Jobs> fJobs;
};

void installPickSend(AppCore& app);
void picksTimeUp(AppCore& app);    // AppCore::timeUp: the next look, when it is time
PickSend* pickSend(AppCore& app);  // null before installPickSend

}  // namespace fn::rest
