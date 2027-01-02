// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what is left of the devices panel while it is closed (Ilja, 2 Jan 2027): one thin card, as wide as what is in
// it, with the track and its devices in the order the sound goes through them. Each has its picture, its name, its preset or
// main dial, its level, and a sign where the computer struggles with it. A click opens the panel at that device.
#pragma once

#include "core/ui/widgets.h"
#include "devices/catalog.h"
#include "mixer/device_load.h"

namespace fn::dev {

class FoldStrip : public ui::View {
 public:
  enum Look { ArrowOnly, Icons, Names, Details, Pictures };        // ArrowOnly: no strip, as before 1.880
  enum Open { Arrow, Panel, Expand, Grip };                        // the button that opens the panel
  static constexpr int kLooks = 5, kOpens = 4;
  static const char* lookName(int i);
  static const char* openName(int i);

  struct Item {
    DeviceState st;
    const DeviceDef* def = nullptr;
    std::string sub;       // its preset, or its main dial and where it stands
    bool on = true;        // it sounds: switched on, and the track's effects are not off
  };
  struct Track { std::string id, name; SkColor color = 0; bool plays = false; };  // plays: it takes an instrument

  explicit FoldStrip(std::function<void()> open);
  void set(Track t, std::vector<Item> items);
  void setLook(int look, int open);
  int look() const { return fLook; }
  int open() const { return fOpen; }
  void setLevel(const std::string& id, float peak);
  void setLoads(const std::function<ui::DeviceLoad(const std::string& id)>& of);
  size_t loadsKey() const;
  ui::Button* openButton() const;

  std::function<void(const std::string& id)> onDevice, onPower;    // id "" = the track itself
  std::function<void(const std::string& id, SkPoint win)> onMenu;  // a right-click; id "" = beside the devices
  std::function<void(SkPoint win)> onAdd;
  std::function<void(SkCanvas*, const SkRect&, SkColor)> trackPicture;

  void paint(SkCanvas* c, const ui::Ctx& x) override;
  std::string describe() const override { return "devices strip"; }
  void speak(ui::Spoken& s) const override { s.role = ui::Role::Group; s.name = "Devices of " + fTrack.name; }

  // tests: where a device stands (its own points; "" = the track, "+" = Add), and what the strip needs
  SkRect spot(const std::string& id) const;
  ui::View* tiles() const;
  const std::vector<Item>& items() const { return fItems; }

 private:
  class Tiles;
  class Opener;
  friend class Tiles;
  Track fTrack;
  std::vector<Item> fItems;
  int fLook = Details, fOpen = Arrow;
  std::function<void()> fDo;
  Opener* fButton = nullptr;
  Tiles* fTiles = nullptr;
};

}  // namespace fn::dev
