// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Grid's patch (the instrument's part "g": modules and cables), as the old web app kept and laid it out.
// The modules with their knobs, where every knob, socket and small screen of a module sits, and the edits of a patch.
// Nothing here draws or keeps a window: grid_view.h does.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "devices/catalog.h"
#include "include/core/SkRect.h"

namespace fn::dev::grid {

constexpr float kCell = 30;  // a module's place and size are whole cells (Alt = any place)

// what a patch makes: an instrument (Grid), an effect (Grid FX) or a note effect (Grid Notes)
enum class Make { Instrument, Effect, Notes };
Make makeOf(const std::string& device, bool inst);  // "grid", "grfx", "grnt"
bool isGrid(const std::string& device, bool inst);  // one of the three
extern const char* const kWorkshop;                 // the builder's shown name: only here (Ilja has not decided it yet)
const char* makeName(Make m);                       // "Instrument", "Sound Effect", "Note Effect"
const char* deviceName(Make m);                     // "Grid", "Grid FX", "Grid Notes"

struct Knob {
  ParamDef p;                          // a number
  std::vector<std::string> opts;       // or a list of words (then p only has its key and name)
  bool formula = false;                // or a line of maths (common/formula.h)
  bool sound = false;                  // or one of the song's sounds (its id)
  std::vector<std::string> names;      // what the words are called on screen (empty: as they are)
  bool more = false;                   // a device has many: this one shows only under All Dials
  std::string says(const std::string& word) const;
  bool list() const { return !opts.empty(); }
  bool number() const { return opts.empty() && !formula && !sound; }
};
struct Kind {
  std::string type, name;
  int cat = 0;                         // index into cats()
  std::vector<std::string> ins, outs;  // the sockets' names
  std::vector<Knob> knobs;
  int w = 4, h = 3;                    // cells
  const char* icon = "";
  const DeviceDef* dev = nullptr;      // a whole device of the app as a module (type "fx:<its type>")
  int in = 3;                          // the kinds of device it is for: 1 instrument, 2 effect, 4 notes
  bool fits(Make m) const { return in >> (int)m & 1; }
  bool mover() const { return !outs.empty() && outs[0] == "cv"; }  // it moves other modules
  int mainIn() const;                  // the input its sound or its notes come in by, -1 = none: it makes them itself
  const Knob* knob(const std::string& k) const;
};
struct Cat { const char* name; SkColor color; };
const std::vector<Cat>& cats();
constexpr int kSounds = 7;                    // the category of Rosetta's sounds
constexpr int kNotes = 8;                     // the note effects' modules
constexpr int kDevices = 9;                   // from here on: whole devices
bool controls(const std::string& socket);     // an input that is moved, not one that is heard
bool plugs(const Kind& a, int ao, const Kind& b, int bi);  // a note cable fits a note input only, and the other way round
const std::vector<Kind>& kinds();             // in the order of the "+ Module" list
const Kind* kind(const std::string& type);    // null: unknown (kept in the song, not shown)

// a device's settings with one of its presets, and with one of its words changed (some words are numbers in the song)
fm::Value devicePreset(const DeviceDef& d, const Preset& p);
fm::Value deviceWord(const DeviceDef& d, const fm::Value& p, const std::string& k, const std::string& word);

struct Mod {
  std::string id, type;
  double x = 0, y = 0;  // cells
  fm::Value raw;        // the module as the song has it
  double num(const Knob& k) const;        // the value, or the module's default
  std::string word(const Knob& k) const;
};
struct Cable { std::string a, b; int ao = 0, bi = 0; };

// the device's own front (own devices): a name, a colour and the dials its maker chose, at most kFront (the Push has eight)
constexpr size_t kFront = 8;
struct Patch {
  std::vector<Mod> mods;
  std::vector<Cable> cables;
  fm::Value front;  // {name, color, items:[{m: module id, k: knob, n: its name on the front}]}; not an object: no front yet
  static Patch read(const fm::Value& g);  // patches of older versions had rows of equal modules: they are spread out
  fm::Value write() const;
  std::string look;  // "steps" or "cables": how its maker left it; "": as this kind of device starts
  bool steps(Make m) const { return look.empty() ? m != Make::Instrument : look == "steps"; }
  int find(const std::string& id) const;  // -1 = none
  void set(int m, const std::string& k, const fm::Value& v);
  int add(const std::string& type, double x, double y);  // at the nearest free place; its index
  int copy(int m);                                       // under the module; its index
  void remove(int m);                                    // with its cables
  void plug(const std::string& a, int ao, const std::string& b, int bi);  // an input takes one cable, a note input as many as come
  SkRect bounds() const;  // of every module, points
  struct Front { std::string m, k, n; };
  std::vector<Front> frontItems() const;                    // those whose module and knob are still there
  void setFront(const std::vector<Front>& items);
  bool onFront(const std::string& m, const std::string& k) const;
  bool toggleFront(const std::string& m, const std::string& k);  // false: the front is full or there is no such dial
};

// where the parts of a module sit, points of the patch
struct Ctl {
  enum What { Opt, Big, Med, Text, Maths, Sound } what = Big;
  const Knob* k = nullptr;
  std::string word;                    // Opt: what a click chooses
  float x = 0, y = 0, r = 0;           // the dial's middle
  SkRect hit = SkRect::MakeEmpty();
};
struct Layout {
  SkRect box = SkRect::MakeEmpty(), screen = SkRect::MakeEmpty();  // screen empty: none
  std::vector<SkPoint> ins, outs;
  std::vector<Ctl> ctls;
};
Layout layout(const Mod& m, const Kind& k);

// the value of a live key "gk:<module>:<knob>" and the name the engine has for it ("g3_cut"); false: no such number
bool liveNumber(const fm::Value& g, const std::string& key, std::string& name, double& v);

}  // namespace fn::dev::grid
