// Fortuan's terminal (Ilja, 31 Dec 2026): a command line inside the app, for advanced work and for fixes one sends to
// somebody who pastes them. It runs FORTUAN commands only, never the computer's (Ilja picked "Only Fortuan"): its own
// words below, and every command of the one registry by its id. Pasting more than one line never runs anything: the lines
// are shown first, "run" does them all as one undo step.
//   view: window.cpp · language: shell.cpp · test: tests/terminal_test.cpp
#pragma once
#include <string>
#include <vector>

namespace fn {
class AppCore;
}

namespace fn::term {

enum class Ink : unsigned char { Text, Mut, Acc, Ok, Warn, Bad, Path };
struct Span {
  std::string text;
  Ink ink = Ink::Text;
  bool bold = false;
  std::string click;  // a line a click on it runs ("" = plain text)
};
using Line = std::vector<Span>;

void install(AppCore& app);  // the command app.terminal (Help menu and the palette)

// what was said so far; it stays while the app runs, also when the window is closed
const std::vector<Line>& transcript();
const std::vector<std::string>& history();
void submit(const std::string& line);       // one typed line: echoed, then run
void paste(const std::string& text);        // several lines: listed, nothing runs before "run"
bool waiting();                             // pasted lines wait for "run" or "cancel"
Line prompt();                              // what stands before the typed text
std::string suggest(const std::string& typed);  // the rest of the word or of an earlier line ("" = none)

}  // namespace fn::term
