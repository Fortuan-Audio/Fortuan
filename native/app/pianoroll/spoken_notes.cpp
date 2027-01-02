// Fortuan Native: the note editor in words, for a screen reader (core/ui/reader.h): the picked note, or how many.
#include <cstdio>

#include "core/note_name.h"
#include "pianoroll/piano_roll.h"

namespace fn::ui {

std::string PianoRoll::spokenNow() const {
  int n = 0, at = -1;
  for (size_t i = 0; i < sel.size() && i < notes.size(); ++i) if (sel[i]) { ++n; at = (int)i; }
  if (!n) return std::to_string(notes.size()) + (notes.size() == 1 ? " note" : " notes") + ", none picked";
  if (n > 1) return std::to_string(n) + " notes";
  char b[96];
  std::snprintf(b, sizeof b, ", beat %.4g, length %.4g, velocity %d", notes[(size_t)at].s - clipOff + 1, notes[(size_t)at].l, (int)(notes[(size_t)at].v * 127 + .5));
  return noteName(notes[(size_t)at].p) + b;
}

}  // namespace fn::ui
