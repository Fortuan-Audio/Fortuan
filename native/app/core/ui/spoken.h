// Fortuan Native: what a view says of itself to a screen reader (docs/native-ui/screen-reader.md). Read only when the reader
// asks (core/ui/reader.h), so none of it costs anything while no screen reader runs.
#pragma once
#include <string>

#include "include/core/SkRect.h"

namespace fn::ui {

enum class Role : uint8_t { None, Group, Window, Menu, Text, Button, Switch, Slider, Field, MenuItem, Row };

struct Spoken {
  Role role = Role::None;  // None = the reader works it out from the view (describe(), tip, canFocus()...)
  std::string name;        // "Cutoff"; "" = found the same way
  std::string value;       // "1.20 kHz", "bars 5 to 9"
  int on = -1;             // 1 on, 0 off, -1 it is nothing that is on or off
  bool chosen = false;     // the picked one of a list
  bool enabled = true;
};

// something a view paints itself, with no view of its own (a track's name, a clip); a press on it is a click on its middle
struct SpokenPart {
  std::string id;          // stays the same for the same thing
  Spoken say;
  SkRect r;                // the view's own points
};

}  // namespace fn::ui
