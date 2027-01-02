// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the other end of a sign-in in the web browser: one port of this computer (127.0.0.1 only, picked by the
// system) that waits for the browser to come back with the code.
#pragma once
#include <functional>
#include <string>

namespace fn::splice {

class Loopback {
 public:
  Loopback();
  ~Loopback();
  Loopback(const Loopback&) = delete;
  Loopback& operator=(const Loopback&) = delete;
  int port() const { return fPort; }  // 0 = no port could be opened
  // waits for GET <path>?...; returns what stands behind the "?", "" = given up (stop, or the time is over). `say`: the
  // sentence the browser's page shows for that query (it may take its time: the page waits); without it, Splice's words
  std::string wait(double seconds, const std::function<bool()>& stop, const std::string& path = "/callback",
                   const std::function<std::string(const std::string& query)>& say = {});

 private:
  long long fSock = -1;
  int fPort = 0;
  bool fUp = false;
};

std::string queryValue(const std::string& query, const std::string& name);  // decoded
std::string urlEncode(const std::string& s);

}  // namespace fn::splice
