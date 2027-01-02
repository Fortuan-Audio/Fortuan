// Fortuan's terminal: what its two halves share.
#pragma once
#include <string>
#include <vector>

#include "terminal/terminal.h"

namespace fn::term {

struct State {
  AppCore* app = nullptr;
  std::vector<Line> lines;
  std::vector<std::string> history, pending;
  std::string at;  // the track "cd" went into ("" = the song)
};
State& state();
void trimLines();    // the transcript keeps its newest lines only
void closeWindow();  // "exit"

}  // namespace fn::term
