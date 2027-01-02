// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Tool Picker (Ilja, 28 Dec 2026: "hold middle click or any other modifier, and then all your tools appear
// above your cursor in like a circle around it"). What is kept of it: several pickers, each with its own button or key, shape
// and slots, in ONE setting ("picker.sets"). The Tool Bar (left, right and added mouse tools) stays and works beside it.
//   model.h    what is kept, its text, the pickers it comes with
//   layout.h   where every slot stands and what a point means: sums only
//   actions.h  what a slot shows and does
//   control_at.h  which control is under a point, for the Map cable, and pressing it later
//   layer.h    how it is drawn and how it moves
//   picker.h   the gesture: a button goes down, comes up, a flick, a click
//   edit.h     changing its slots right where it stands: drag, the tray, the Map cable, the question
#pragma once
#include <string>
#include <vector>

#include "arrange/mouse_tools.h"
#include "frame/json.h"

namespace fn::picker {

// Slots are counted from the left, clockwise: slot 0 points left, in the half circle and in the circle. So a half circle that
// becomes a circle keeps the direction of every tool, and the hand does not learn again
enum class Shape : uint8_t { Half, Circle, Fan, Grid, Column, Row, Rings, Honey, Compass };
enum class Labels : uint8_t { Mix, Icons, Text, Both };  // Mix: a name only where the picture does not say it
// every slot a box of its own, one panel cut into slots, one plate under all of them, or no ground at all
enum class Look : uint8_t { Boxes, Joined, Plate, Bare };
// Where its button opens it. Pickers of different places can share one button: over the notes and the Mixer it opens theirs
enum class Place : uint8_t { Any, Arrange, Notes, Mixer, Device };  // Device: over a device that has dials

// How all of them feel in the hand (Ilja, 28 Dec 2026: "Let's add all of the shapes and the settings")
enum class Motion : uint8_t { Spring, Unfold, Pop, Each, None };  // how it comes: out of the middle, like a hand fan, as a whole, slot by slot
enum class Pointing : uint8_t { Fill, Lift, Line, Edge };         // how the pointed slot shows it
enum class Middle : uint8_t { Dot, Name, Tool, Cross };           // what stands in the middle
enum class By : uint8_t { Both, LetGo, Click, Through };          // what picks: Through = Both, and passing the slot's outer edge
enum class Tracks : uint8_t { List, Fan, Columns };               // the second picker of Solo, Mute and the like
enum class Asks : uint8_t { Pictures, Words, Nothing };           // the question after Map
struct Feel {
  Motion motion = Motion::Spring;
  Pointing pointing = Pointing::Lift;
  Middle middle = Middle::Name;
  By by = By::Both;
  Tracks tracks = Tracks::List;
  Asks asks = Asks::Pictures;
  bool last = true;  // the middle once more, while it stays open: the tool before this one
  bool operator==(const Feel&) const = default;
};

// What a slot does, as a short text. The words of the macro keys (decks/actions.h) and a few more:
//   tool:<id>        a mouse tool                     cmd:<id>     a command of the registry
//   turn:<id>        what a macro dial turns: vol pan master tempo zoom ...
//   knob:<pid>       a knob of the song (song/knobs.h)
//   smart:solo mute arm    the tracks as a second picker (how: which track)
//   smart:track part snap color    choices as a second picker; color = the selected track's
//   smart:last       the tool before this one         picker:<id>  another picker, at the same place
//   bar: spot: ui:   a button that has no command, pressed where it stands (picker/control_at.h)
//   dial:<1..>       a dial of the device the picker was opened over, by its place in that device
//   steps:<lines>    several of these, done one after the other: stepsOf()
struct Slot {
  std::string id;     // "" = empty
  std::string label;  // the user's own name, "" = its usual one
  std::string icon;   // a picture of core/ui/menu_icons.h by name, "" = its usual one
  std::string how;    // "" = the first of hows(): "choose", "this:<track id>", "selected", "here"
                      // (the track it was opened over), "slide", "reset", "next", "held". Of a step also "on", "off", "set:<0..1>"
  bool empty() const { return id.empty(); }
  bool operator==(const Slot&) const = default;
};

// The user's own macro: one slot that does several things in their order. They are kept in its id, one on a line, so an older app
// keeps them as they are and shows the slot dim. A step is a slot without a name or picture of its own; no steps inside steps
constexpr int kMostSteps = 12;
bool isSteps(const std::string& id);
std::vector<Slot> stepsOf(const std::string& id);
std::string stepsId(const std::vector<Slot>& steps);

struct Picker {
  std::string id;    // "tools"; stays when the name changes, so that a slot can open it
  std::string name;  // "Tools"
  ui::MouseTrigger on = noTrigger();
  Place place = Place::Any;
  Shape shape = Shape::Half;
  Labels labels = Labels::Mix;
  Look look = Look::Joined;
  float size = 0.82f;  // 0.75 .. 1.6
  double delay = 0;  // seconds until it is drawn; the flick works from the first moment
  std::vector<Slot> slots;

  static ui::MouseTrigger noTrigger() { return {0, -1}; }
  bool hasTrigger() const { return on.button >= 0; }
  bool sameTrigger(const Picker& o) const { return hasTrigger() && on == o.on && place == o.place; }
  bool operator==(const Picker&) const = default;
};

struct Sets {
  std::vector<Picker> all;
  Feel feel;
  const Picker* find(const std::string& id) const;
  bool operator==(const Sets&) const = default;
};

constexpr const char* kPref = "picker.sets";    // the pickers
constexpr const char* kWheel = "picker.wheel";  // the middle button moved at once: "picker" or "move" (the view goes along)
constexpr int kMostSlots = 40, kMostPickers = 12;

struct ShapeInfo {
  Shape shape;
  const char *id, *name;
  int usual;  // slots a new one has
  int first;  // as many fit in its first ring, row or column
};
const std::vector<ShapeInfo>& shapes();
const ShapeInfo& shapeInfo(Shape s);

// The choices by their words in the settings, the usual one first
template <class T> struct Word { T v; const char *id, *name; };
extern const std::vector<Word<Look>> kLooks;
extern const std::vector<Word<Labels>> kLabels;
extern const std::vector<Word<Place>> kPlaces;
extern const std::vector<Word<Motion>> kMotions;
extern const std::vector<Word<Pointing>> kPointings;
extern const std::vector<Word<Middle>> kMiddles;
extern const std::vector<Word<By>> kBys;
extern const std::vector<Word<Tracks>> kTracks;
extern const std::vector<Word<Asks>> kAsks;
template <class T> T wordOf(const std::vector<Word<T>>& all, const std::string& id) {
  for (const Word<T>& w : all) if (id == w.id) return w.v;
  return all[0].v;
}
template <class T> const char* idOf(const std::vector<Word<T>>& all, T v) {
  for (const Word<T>& w : all) if (w.v == v) return w.id;
  return all[0].id;
}

Sets defaults();
// Another shape: every slot keeps its place in the list. Going to a bigger one adds empty places up to its usual number, going to
// a smaller one takes empty places off the end, never a slot that does something
void setShape(Picker& p, Shape s);
std::string newId(const Sets& s);  // an id no picker has

frame::Json toJson(const Sets& s);
// A set written before there was one for devices (v 1) gets it, on the button of the others.
// Never fails: what it does not know becomes the usual value, a slot of a newer version is kept as it is, and text that is no
// list of pickers at all gives the pickers the app comes with
Sets fromJson(const frame::Json& j);

}  // namespace fn::picker
