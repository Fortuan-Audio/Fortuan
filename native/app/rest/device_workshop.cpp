// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Device Builder (Ilja, 2 Jan 2027: one place to build anything: instruments, sound effects, note effects).
// What to make, what to start with, and the devices kept on this computer. A click puts the device into the song and opens its
// editor (devices/grid_view.h). My Devices is a folder of device files (docs/native-ui/device-file.md).
#include <algorithm>
#include <filesystem>
#include <map>

#include "cmds/more_commands.h"
#include "core/track_presets.h"
#include "devices/dock.h"
#include "devices/grid_front.h"
#include "devices/song_link.h"
#include "edits.h"
#include "frame/store.h"
#include "rest/device_maker.h"
#include "rest/rest.h"
#include "rest/rest_util.h"

namespace fn::rest {
namespace fs = std::filesystem;
using dev::grid::Make;
using fm::Value;
using ui::Button;
using ui::Label;

namespace {
const Make kMakes[] = {Make::Instrument, Make::Effect, Make::Notes};
const char* const kSays[] = {"Plays notes, on a new track. Note steps and effects fit inside it too.", "Changes the sound of the selected track.",
                             "Changes notes before the selected track's instrument plays them."};

// an instrument to start from that shows all three in one: a chord step, a sound, an effect
const char* const kAllInOne = R"({"mods":[{"id":"nin","type":"nin","x":0,"y":0,"p":{}},{"id":"chord","type":"nchord","x":4,"y":0,"p":{}},{"id":"nout","type":"nout","x":11,"y":0,"p":{}},
{"id":"env","type":"adsr","x":0,"y":8,"p":{"a":0.01,"d":0.5,"s":0.6,"r":0.5}},{"id":"osc","type":"super","x":0,"y":4,"p":{}},{"id":"filt","type":"filt","x":6,"y":4,"p":{"type":"lowpass","cut":1800,"res":1,"mod":30}},
{"id":"amp","type":"vca","x":12,"y":4,"p":{}},{"id":"echo","type":"delay","x":15,"y":4,"p":{"time":0.3,"fb":35}},{"id":"out","type":"out","x":20,"y":4,"p":{"lvl":0.5}}],
"cables":[{"a":"nin","ao":0,"b":"chord","bi":0},{"a":"chord","ao":0,"b":"nout","bi":0},{"a":"osc","ao":0,"b":"filt","bi":0},{"a":"env","ao":0,"b":"filt","bi":1},{"a":"filt","ao":0,"b":"amp","bi":0},
{"a":"env","ao":0,"b":"amp","bi":1},{"a":"amp","ao":0,"b":"echo","bi":0},{"a":"echo","ao":0,"b":"out","bi":0}],"v":3,"look":"steps",
"front":{"name":"","color":1,"items":[{"m":"chord","k":"a","n":"2nd note"},{"m":"filt","k":"cut","n":"Cutoff"},{"m":"echo","k":"fb","n":"Echo"}]}})";

const dev::DeviceDef* defOf(Make m) { return m == Make::Instrument ? dev::Catalog::get().inst("grid") : dev::Catalog::get().fx(m == Make::Notes ? "grnt" : "grfx"); }

struct Start { std::string name; Value g; };
std::vector<Start> startsOf(Make m) {
  std::vector<Start> out;
  const dev::DeviceDef* d = defOf(m);
  if (!d) return out;
  if (m == Make::Instrument) {
    Value g;
    std::string err;
    if (fm::json::read(kAllInOne, g, err)) out.push_back({"Notes, sound, effect", g});
    for (const char* id : {"init", "basic", "supersaw", "pluck", "sub", "juno", "kick"})
      for (auto& p : d->presets) if (p.id == id && p.full.get("g").isObj()) out.push_back({p.name, fm::objWith(p.full.get("g"), fm::key("look"), Value::str("steps"))});
    return out;
  }
  for (auto& p : d->presets) {
    if (p.twin >= 0) continue;
    if (const Value g = dev::grid::devicePreset(*d, p).get("g"); g.isObj()) out.push_back({p.name, g});
  }
  std::stable_partition(out.begin(), out.end(), [](const Start& s) { return s.name == "Empty"; });
  return out;
}

// ---- My Devices
struct Kept { std::string path, name, maker; Make make = Make::Instrument; };
std::vector<Kept> keptDevices(AppCore& app) {
  struct Read { fs::file_time_type when; uintmax_t size = 0; bool ok = false; Kept k; };
  static std::map<std::string, Read> known;  // a file is read again only when it changed
  std::vector<Kept> out;
  std::error_code ec;
  for (fs::directory_iterator it(fs::u8path(devicesFolder(app)), ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().extension() != ".421d") continue;
    std::error_code e1, e2;
    const auto when = it->last_write_time(e1);
    const auto size = it->file_size(e2);
    if (e1 || e2 || size > dev::kDeviceBytes) continue;
    const auto u = it->path().u8string();
    const std::string path(u.begin(), u.end());
    Read& r = known[path];
    if (r.when != when || r.size != size || !r.ok) {
      r = {when, size, false, {path, "", "", Make::Instrument}};
      std::string text, err;
      Value j;
      if (!frame::readFile(path, &text)) continue;
      const auto make = dev::deviceKind(text);
      if (!make || !fm::json::read(text, j, err)) continue;
      r.ok = true;
      r.k.make = *make;
      r.k.maker = j.get("maker").isStr() ? std::string(j.get("maker").str()) : "";
      const auto stem = it->path().stem().u8string();
      r.k.name = std::string(stem.begin(), stem.end());
    }
    out.push_back(r.k);
  }
  std::sort(out.begin(), out.end(), [](const Kept& a, const Kept& b) { return a.name < b.name; });
  return out;
}

std::function<void()> gRefresh;  // the open window's list

void keepDevice(AppCore& app, const std::string& typed, const std::string& text) {
  AppCore* a = &app;
  if (text.empty()) return;
  if (text.size() > dev::kDeviceBytes) { app.ui().notify("Not kept: its sounds are too long for one file", 3); return; }
  std::string name = trackpresets::safeName(typed);
  if (name.empty()) name = "My device";
  const fs::path dir = fs::u8path(devicesFolder(app));
  auto write = [a, text, dir](const std::string& n) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    const auto u = (dir / fs::u8path(n + ".421d")).u8string();
    const bool ok = frame::writeFileAtomic(std::string(u.begin(), u.end()), text);
    a->ui().notify(ok ? "Kept in My Devices: " + n : "Not kept: could not write to the settings folder", ok ? 1 : 3);
    if (ok && gRefresh && findSheet("workshop")) gRefresh();
  };
  std::error_code ec;
  if (!fs::exists(dir / fs::u8path(name + ".421d"), ec)) { write(name); return; }
  ui::openDialog(app.ui(), "Replace “" + name + "”?", "My Devices has one with this name.", {"Cancel", "Keep both", "Replace"}, [write, dir, name](int i) {
    if (i == 2) write(name);
    if (i != 1) return;
    std::error_code e;
    for (int n = 2; n < 1000; ++n)
      if (const std::string next = name + " " + std::to_string(n); !fs::exists(dir / fs::u8path(next + ".421d"), e)) { write(next); return; }
  });
}
}  // namespace

std::string devicesFolder(AppCore& app) { return app.host().settingsDir() + "/devices"; }

// why a device of this kind has no place now; "" = it has one
static std::string noPlace(AppCore& app, Make make) {
  song::Song* S = songOf(app);
  ui::ArrangeScreen* A = app.arrangement();
  if (!A || !A->song()) return "Open a song first";
  if (make == Make::Instrument) return {};
  const int t = A->selTrack;
  if (!S || (!A->masterSelected() && (t < 0 || t >= (int)S->tracks.size()))) return "Select a track first";
  if (make == Make::Notes && (A->masterSelected() || !S->value().get("tracks").at((size_t)t).get("inst").isObj()))
    return "Select an instrument track first: a note effect needs notes";
  return {};
}

std::string addDevice(AppCore& app, Make make, const Value& g) {
  ui::ArrangeScreen* A = app.arrangement();
  const dev::DeviceDef* d = defOf(make);
  if (const std::string why = noPlace(app, make); !why.empty()) return why;
  if (!d || !g.isObj()) return "Could not add this device";
  std::string id = "inst";
  if (make == Make::Instrument) {
    Value inst = fm::objWith(fm::objWith(dev::newInst(*d), fm::key("preset"), Value::str("grid")), fm::key("g"), g);
    inst = fm::objWith(inst, fm::key("ipk"), Value::str(""));  // not the preset a new Grid starts with
    const std::string name(g.get("front").get("name").str());
    const int t = cmds::addInstrumentTrack(app, "grid", "Add an instrument track", [&](Value& T) {
      T = fm::objWith(T, fm::key("inst"), inst);
      if (!name.empty()) T = fm::objWith(T, fm::key("name"), Value::str(name));
    });
    if (t < 0) return "Open a song first";
    A->selectTrack(t);
  } else {
    id = "fx" + fm::edits::newId();
    const Value f = dev::newFx(*d, id);
    const Value set = fm::objWith(f, fm::key("p"), fm::objWith(f.get("p"), fm::key("g"), g));
    if (!cmds::addEffect(app, A->selTrack, d->type, &set)) return "Select a track first";
  }
  app.showDevices(true);
  if (dev::DevicesDock* D = app.devicesDock()) {
    D->showClip(false);
    D->gridEditor(id);
  }
  return {};
}

std::string openDeviceText(AppCore& app, const std::string& text) {
  const auto make = dev::deviceKind(text);
  std::string why;
  dev::DevicesDock* D = app.devicesDock();
  // the patch alone first: its sounds go into the song only when there is a place for the device
  if (!make || dev::deviceFrom(text, *make, &why).isNull()) return why.empty() ? "This is not a device file." : why;
  if (why = noPlace(app, *make); !why.empty()) return why;
  const Value g = dev::deviceFrom(text, *make, &why, D ? D->soundIn : dev::SoundText{});
  return g.isObj() ? addDevice(app, *make, g) : why;
}

void openDeviceFile(AppCore& app, const std::string& path) {
  std::string text;
  std::error_code ec;
  const auto size = fs::file_size(fs::u8path(path), ec);
  const std::string why = ec ? "Could not read this file" : size > dev::kDeviceBytes ? "This file is too big for a device" : !frame::readFile(path, &text) ? "Could not read this file" : openDeviceText(app, text);
  if (!why.empty()) app.ui().notify(why, 2);
}

void installWorkshop(AppCore& app, Reg& C) {
  AppCore* ap = &app;
  dev::deviceMaker().keep = [ap](const std::string& name, const std::string& text) { keepDevice(*ap, name, text); };
  dev::deviceMaker().open = [ap](const std::string& text) {
    if (const std::string why = openDeviceText(*ap, text); !why.empty()) ap->ui().notify(why, 2);
  };
  C("device.workshop", "Device Builder…", "Insert",
    "device builder workshop sdk build make create own instrument synth effect note effect midi max for live reaktor grid patch modules my devices share", [ap] {
    static Make make = Make::Instrument;  // as it was left
    Sheet* sh = openSheet(*ap, "workshop", std::make_unique<Sheet>(dev::grid::kBuilder, 480));
    sh->body->gap(8);
    ui::View* kinds = sh->body->add<ui::View>();
    kinds->row().gap(6);
    auto* says = sh->body->add<Label>("", 1, Label::Mut);
    says->lines(2);
    sh->body->add<Label>("Start with", 2, Label::Ink, 600);
    ui::View* starts = sh->body->add<ui::View>();
    starts->row().wrap().gap(6);
    ui::View* head = sh->body->add<ui::View>();
    head->row().alignItems(1).gap(8);
    head->add<Label>("My Devices", 2, Label::Ink, 600)->grow();
    auto* file = head->add<Button>("Open device file…", [ap] {
      ap->host().openFileDialog([ap](std::vector<std::string> paths) { if (!paths.empty()) openDeviceFile(*ap, paths[0]); });
    });
    file->tip = "A .421d file, of any kind";
    auto* scroll = sh->body->add<ui::ScrollView>();
    ui::View* list = scroll->content();
    list->gap(4);

    std::vector<Button*> tabs;
    for (Make m : kMakes) tabs.push_back(kinds->add<Button>(dev::grid::makeName(m)));
    auto fillStarts = [=] {
      for (size_t i = 0; i < tabs.size(); ++i) tabs[i]->setOn(kMakes[i] == make);
      says->setText(kSays[(int)make]);
      starts->clearChildren();
      for (const Start& s : startsOf(make))
        starts->add<Button>(s.name, [ap, g = s.g, m = make] {
          const std::string why = addDevice(*ap, m, g);
          if (!why.empty()) ap->ui().notify(why, 2);
        })->tip = make == Make::Instrument ? "New track with this device, and its editor" : "Onto the selected track, and its editor";
    };
    for (size_t i = 0; i < tabs.size(); ++i) tabs[i]->onClick = [fillStarts, i] { make = kMakes[i]; fillStarts(); };
    gRefresh = [ap, list, scroll] {
      list->clearChildren();
      const std::vector<Kept> all = keptDevices(*ap);
      if (all.empty()) list->add<Label>("None yet. Build one above, then in it: Device… > Keep in My Devices.", 1, Label::Mut)->lines(2);
      for (const Kept& k : all) {
        ui::View* r = list->add<ui::View>();
        r->row().alignItems(1).gap(8);
        r->add<Label>(k.name, 2)->typed().lines(1).grow().shrink(1);
        r->add<Label>(k.maker.empty() ? dev::grid::makeName(k.make) : std::string(dev::grid::makeName(k.make)) + " by " + k.maker, 1, Label::Mut)->lines(1).shrink(0);
        r->add<Button>("Add", [ap, p = k.path] { openDeviceFile(*ap, p); })->tip = "Put it into this song";
        auto* del = r->add<Button>("Delete…");
        del->tip = "Delete its file on this computer";
        del->onClick = [ap, del, k] {
          ui::openAsk(ap->ui(), del->winRect(), "Delete “" + k.name + "”?", "Its file goes for good. Songs that use it keep it.", {"Cancel", "Delete"}, [ap, k](int i) {
            std::error_code ec;
            if (i != 1) return;
            if (!fs::remove(fs::u8path(k.path), ec)) ap->ui().notify("Not deleted: " + (ec ? ec.message() : std::string("the file is gone")), 3);
            if (gRefresh && findSheet("workshop")) gRefresh();
          });
        };
      }
      scroll->height(std::clamp((float)all.size() * 30.f, 30.f, 180.f));
      list->relayout();
    };
    fillStarts();
    gRefresh();
    sh->note->setText("A device is saved inside the song. Keep it here to use it in other songs.");
  });
}

}  // namespace fn::rest
