// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "picker/model.h"

#include <algorithm>
#include <cmath>

namespace fn::picker {
using frame::Json;

namespace {
std::vector<Slot> slotsOf(std::initializer_list<const char*> ids) {
  std::vector<Slot> v;
  for (const char* id : ids) v.push_back({id, "", "", ""});
  return v;
}
// the 8 first dials of the device under the pointer, as the macro devices and the Push have them
Picker devicePicker() {
  Picker p;
  p.id = "device";
  p.name = "Device";
  p.on = {0, 2};
  p.place = Place::Device;
  p.shape = Shape::Circle;
  p.labels = Labels::Text;  // its value is the bar at the edge
  p.slots = slotsOf({"dial:1", "dial:2", "dial:3", "dial:4", "dial:5", "dial:6", "dial:7", "dial:8"});
  return p;
}
// Solo over a track is that track at once; rested on, it opens all of them
std::vector<Slot> mixerSlots(const char* how) { return {{"smart:solo", "", "", how}, {"smart:mute", "", "", how}, {"turn:vol", "", "", ""}, {"smart:arm", "", "", how}, {"cmd:edit.undo", "", "", ""}}; }
}  // namespace

bool isSteps(const std::string& id) { return id.rfind("steps:", 0) == 0; }
std::vector<Slot> stepsOf(const std::string& id) {
  std::vector<Slot> v;
  if (!isSteps(id)) return v;
  for (size_t at = 6; at < id.size() && (int)v.size() < kMostSteps;) {
    const size_t end = std::min(id.find('\n', at), id.size()), tab = id.find('\t', at);
    const std::string what = id.substr(at, std::min(tab, end) - at);
    if (!what.empty() && !isSteps(what)) v.push_back({what, "", "", tab < end ? id.substr(tab + 1, end - tab - 1) : ""});
    at = end + 1;
  }
  return v;
}
std::string stepsId(const std::vector<Slot>& steps) {
  auto line = [](std::string s) { std::erase_if(s, [](char c) { return c == '\n' || c == '\t'; }); return s; };
  std::string s = "steps:";
  int n = 0;
  for (const Slot& k : steps) {
    if (k.empty() || isSteps(k.id) || n >= kMostSteps) continue;
    if (n++) s += '\n';
    s += line(k.id);
    if (!k.how.empty()) s += '\t' + line(k.how);
  }
  return s;
}

const std::vector<Word<Look>> kLooks{{Look::Joined, "joined", "Wedges"}, {Look::Boxes, "boxes", "Buttons"}, {Look::Plate, "plate", "One plate"}, {Look::Bare, "bare", "No ground"}};
const std::vector<Word<Labels>> kLabels{{Labels::Mix, "mix", "Smart mix"}, {Labels::Icons, "icons", "Icons"}, {Labels::Text, "text", "Words"}, {Labels::Both, "both", "Both"}};
const std::vector<Word<Place>> kPlaces{{Place::Any, "any", "Everywhere"}, {Place::Arrange, "arrange", "Tracks"}, {Place::Notes, "notes", "Notes"}, {Place::Mixer, "mixer", "Mixer"}, {Place::Device, "device", "Devices"}};
const std::vector<Word<Motion>> kMotions{{Motion::Spring, "spring", "Spring out"}, {Motion::Unfold, "unfold", "Unfold"}, {Motion::Pop, "pop", "Pop"}, {Motion::Each, "each", "One by one"}, {Motion::None, "none", "None"}};
const std::vector<Word<Pointing>> kPointings{{Pointing::Lift, "lift", "Lift"}, {Pointing::Fill, "fill", "Fill"}, {Pointing::Line, "line", "Line"}, {Pointing::Edge, "edge", "Edge"}};
const std::vector<Word<Middle>> kMiddles{{Middle::Name, "name", "Name"}, {Middle::Dot, "dot", "Dot"}, {Middle::Tool, "tool", "Tool"}, {Middle::Cross, "cross", "Cross"}};
const std::vector<Word<By>> kBys{{By::Both, "both", "Both"}, {By::LetGo, "letgo", "Let go"}, {By::Click, "click", "Click"}, {By::Through, "through", "Pass through"}};
const std::vector<Word<Tracks>> kTracks{{Tracks::List, "list", "List"}, {Tracks::Fan, "fan", "Fan"}, {Tracks::Columns, "columns", "Columns"}};
const std::vector<Word<Asks>> kAsks{{Asks::Pictures, "pictures", "Drawings"}, {Asks::Words, "words", "Words"}, {Asks::Nothing, "nothing", "Nothing"}};

const std::vector<ShapeInfo>& shapes() {
  static const std::vector<ShapeInfo> v{
      {Shape::Half, "half", "Half circle", 5, 7},  {Shape::Circle, "circle", "Circle", 8, 12}, {Shape::Compass, "compass", "Compass", 8, 8},
      {Shape::Fan, "fan", "Fan", 5, 5},            {Shape::Rings, "rings", "Two rings", 12, 6}, {Shape::Honey, "honey", "Honeycomb", 6, 6},
      {Shape::Grid, "grid", "Grid", 8, 8},         {Shape::Column, "column", "Column", 8, 10}, {Shape::Row, "row", "Row", 8, 10}};
  return v;
}
const ShapeInfo& shapeInfo(Shape s) {
  for (auto& i : shapes()) if (i.shape == s) return i;
  return shapes()[0];
}

const Picker* Sets::find(const std::string& id) const {
  for (const Picker& p : all) if (p.id == id) return &p;
  return nullptr;
}

Sets defaults() {
  Sets s;
  Picker tools;
  tools.id = "tools";
  tools.name = "Tools";
  tools.on = {0, 2};
  tools.slots = slotsOf({"tool:scissors", "tool:pencil", "tool:pointer", "tool:marquee", "tool:eraser"});
  Picker edit;
  edit.id = "edit";
  edit.name = "Mix and edit";
  edit.shape = Shape::Grid;
  edit.slots = slotsOf({"smart:solo", "smart:mute", "smart:arm", "cmd:edit.undo", "cmd:edit.redo", "smart:part", "cmd:transport.loop", "turn:vol"});
  Picker mine;
  mine.id = "mine";
  mine.name = "My buttons";
  mine.shape = Shape::Circle;
  mine.slots.resize(8);
  // the same button, other slots where other things are done. What both have keeps its direction
  Picker notes;
  notes.id = "notes";
  notes.name = "Notes";
  notes.on = {0, 2};
  notes.place = Place::Notes;
  notes.slots = slotsOf({"tool:scissors", "tool:pencil", "tool:pointer", "tool:mute", "tool:eraser"});
  Picker mixer;
  mixer.id = "mixer";
  mixer.name = "Mixer";
  mixer.on = {0, 2};
  mixer.place = Place::Mixer;
  mixer.slots = mixerSlots("here");
  s.all = {std::move(tools), std::move(edit), std::move(mine), std::move(notes), std::move(mixer), devicePicker()};
  return s;
}

void setShape(Picker& p, Shape s) {
  p.shape = s;
  const size_t usual = (size_t)shapeInfo(s).usual;
  // the tools' half circle goes on below, where nobody has put something else
  static const std::vector<Slot> below = slotsOf({"tool:glue", "tool:mute", "tool:fade"});
  const bool part = s == Shape::Half || s == Shape::Fan;
  if (!part && p.id == "tools" && p.slots.size() == 5) p.slots.insert(p.slots.end(), below.begin(), below.end());
  else if (part && p.id == "tools" && p.slots.size() == 8 && std::equal(below.begin(), below.end(), p.slots.begin() + 5)) p.slots.resize(5);
  while (p.slots.size() > usual && p.slots.back().empty()) p.slots.pop_back();
  if (p.slots.size() < usual) p.slots.resize(usual);
}

std::string newId(const Sets& s) {
  for (int i = 1;; ++i)
    if (const std::string id = "p" + std::to_string(i); !s.find(id)) return id;
}

Json toJson(const Sets& s) {
  Json list = Json::array();
  for (const Picker& p : s.all) {
    Json j = Json::object();
    j.set("id", p.id).set("name", p.name).set("on", p.hasTrigger() ? ui::writeTrigger(p.on) : "").set("place", idOf(kPlaces, p.place)).set("shape", shapeInfo(p.shape).id);
    j.set("labels", idOf(kLabels, p.labels)).set("look", idOf(kLooks, p.look)).set("size", (double)std::round(p.size * 100) / 100).set("delay", p.delay);
    Json slots = Json::array();
    for (const Slot& k : p.slots) {
      Json o = Json::object();
      o.set("do", k.id);
      if (!k.label.empty()) o.set("label", k.label);
      if (!k.icon.empty()) o.set("icon", k.icon);
      if (!k.how.empty()) o.set("how", k.how);
      slots.push(std::move(o));
    }
    j.set("slots", std::move(slots));
    list.push(std::move(j));
  }
  Json f = Json::object();
  f.set("motion", idOf(kMotions, s.feel.motion)).set("pointing", idOf(kPointings, s.feel.pointing)).set("middle", idOf(kMiddles, s.feel.middle)).set("by", idOf(kBys, s.feel.by));
  f.set("tracks", idOf(kTracks, s.feel.tracks)).set("asks", idOf(kAsks, s.feel.asks)).set("last", s.feel.last);
  return Json::object().set("v", 2).set("feel", std::move(f)).set("pickers", std::move(list));
}

Sets fromJson(const Json& j) {
  const Json* list = j.find("pickers");
  if (!list || list->type != Json::Arr) return defaults();
  Sets s;
  if (const Json* f = j.find("feel"); f && f->type == Json::Obj) {
    s.feel = {wordOf(kMotions, f->get("motion")), wordOf(kPointings, f->get("pointing")), wordOf(kMiddles, f->get("middle")), wordOf(kBys, f->get("by")),
              wordOf(kTracks, f->get("tracks")), wordOf(kAsks, f->get("asks")), true};
    if (const Json* l = f->find("last"); l && l->type == Json::Bool) s.feel.last = l->b;
  }
  for (const Json& o : list->a) {
    if (o.type != Json::Obj || (int)s.all.size() >= kMostPickers) continue;
    Picker p;
    p.id = o.get("id");
    if (p.id.empty() || s.find(p.id)) p.id = newId(s);
    p.name = o.get("name", "Picker");
    if (ui::MouseTrigger t; ui::readTrigger(o.get("on"), t)) p.on = t;
    const std::string shape = o.get("shape");
    for (const ShapeInfo& i : shapes()) if (shape == i.id) p.shape = i.shape;
    p.place = wordOf(kPlaces, o.get("place"));
    p.labels = wordOf(kLabels, o.get("labels"));
    p.look = wordOf(kLooks, o.get("look"));
    const double size = o.getNum("size", 0.82), delay = o.getNum("delay", 0);
    p.size = std::isfinite(size) ? (float)std::clamp(size, 0.75, 1.6) : 0.82f;
    p.delay = std::isfinite(delay) ? std::clamp(delay, 0.0, 1.0) : 0;
    if (const Json* v = o.find("slots"); v && v->type == Json::Arr)
      for (const Json& k : v->a) {
        if ((int)p.slots.size() >= kMostSlots) break;
        if (k.type == Json::Str) p.slots.push_back({k.s, "", "", ""});  // written by hand: "tool:pencil"
        else p.slots.push_back({k.get("do"), k.get("label"), k.get("icon"), k.get("how")});  // no object: an empty place, the others stay where they are
      }
    s.all.push_back(std::move(p));
  }
  if (j.getNum("v", 1) < 2) {
    for (Picker& p : s.all) if (p.id == "mixer" && p.slots == mixerSlots("")) p.slots = mixerSlots("here");  // as it came: as it comes now
    if (const Picker* t = s.find("mixer"); t && t->hasTrigger() && !s.find("device") && (int)s.all.size() < kMostPickers) {
      Picker d = devicePicker();
      d.on = t->on;
      s.all.push_back(std::move(d));
    }
  }
  return s;
}

}  // namespace fn::picker
