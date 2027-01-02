// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Touch Bar of a MacBook Pro with the T1 chip on Linux (touchbar/strip.h), through T1Bridge's hardware
// service (github.com/standardagents/t1bridge, docs/interfaces.md, "Touch Bar hardware IPC v1"): pictures go to it in shared
// memory, touches and the Fn key come back over a socket. The service takes one program at a time; T1Bridge's own keys are
// another one and are asked to leave when Fortuan comes (the session of tools/own-system brings them back when it ends).
#pragma once
#include <string>

#include "touchbar/strip.h"

namespace fn::tbar {
struct T1Options {
  std::string socket = "/run/t1bridge/touchbar.sock";
  std::string darkFile;         // while this file exists the computer's screen is dark (fortuan-awake writes it)
  std::string sys = "/sys/class";  // where Linux says how bright the screen and the keys are
  std::string leave;            // the command that makes the program leave that has the Touch Bar now, "" = wait for it
  double sweepAfter = 3;        // seconds after the start until the glass is timed once, < 0 = never
};
std::unique_ptr<Strip> makeT1Strip(const T1Options& o);
}  // namespace fn::tbar
