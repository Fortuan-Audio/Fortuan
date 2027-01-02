// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: sharing an own device. The window with everything that travels in the file (name, one line about it, who
// made it, the picture, ten seconds of its sound, what it was made from, the licence), with the check beside it; the
// picture of a device; and its moving screen. What a device was made from stays in it: the first maker is never lost.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/ui/widgets.h"
#include "devices/grid_front.h"

namespace fn::dev {

// ten seconds of a device, as they travel in its file
struct DeviceSound {
  std::string why;                         // empty: it is there
  std::string flac;                        // base64
  double lufs = -70, peak = -120;          // integrated loudness, true peak (dBTP)
  std::vector<float> L, R;
  double sr = 48000;
};
// what the app gives everybody who builds devices (set once by AppCore; empty in a test of the views alone)
struct DeviceMaker {
  std::function<std::string()> learned;    // the first steps that are done (grid_help.h)
  std::function<void(const std::string&)> setLearned;
  std::function<std::string()> name;       // the name on this producer's devices
  std::function<void(const std::string&)> setName;
  std::function<void(std::function<void(const std::string& jpeg)>)> loadPhoto;  // a picture file, small enough for a device, base64
  std::function<void(const fm::Value& g, grid::Make, std::function<void(std::shared_ptr<DeviceSound>)>)> sound;  // rendered on the side
  std::function<void(const std::string& name, const std::string& text)> keep;  // a device file into My Devices (rest/device_workshop.cpp)
  std::function<void(const std::string& text)> open;  // a device file of any kind, where it belongs
  std::function<void(const DeviceSound&)> listen;  // plays it, or stops it while it sounds
};
DeviceMaker& deviceMaker();

constexpr double kLoud = -8, kLevelTo = -14;       // LUFS: louder than kLoud is too loud, Fix brings it to kLevelTo
constexpr size_t kPhotoText = 400u << 10;

// ---- who made it
std::string deviceMark(const grid::Patch& p);      // changes when a module, a cable or a dial that is not on the front does
struct Origin { std::string name, maker; };
std::vector<Origin> madeFrom(const fm::Value& front);  // the first one first
bool isTheirs(const grid::Patch& p);               // opened from a file and not changed since: its maker stays the maker
void claim(grid::Patch& p, const std::string& maker);  // it is this producer's now; whose it was goes into madeFrom
// a front from a file: texts of a sane length, a photo that is one, nothing unknown that is big
fm::Value cleanFront(const fm::Value& front);

// ---- its picture and its moving screen
extern const char* const kPictures[4];             // "", "dunes", "moon", "waves"; "photo" = the maker's own
extern const char* const kScreens[4];              // "", "wave", "rings", "bars"
void drawFrontPicture(SkCanvas* c, const SkRect& r, const fm::Value& front, SkColor color);  // nothing without one
SkColor frontColor(const fm::Value& front);

class FrontScreen : public ui::View {
 public:
  FrontScreen(std::string kind, SkColor color);
  void heard(const std::vector<NoteIn>& in, float level, bool stopped);
  bool tick(double now) override;
  void paint(SkCanvas* c, const ui::Ctx& x) override;
  bool moving() const { return fMove.on; }
  std::string describe() const override { return "device screen"; }

 private:
  std::string fKind;
  SkColor fColor;
  Moving fMove;
  float fLevel = 0, fShown = 0;
};

// the window. It asks the host for the patch and writes the front back when it is saved or closed
void openShare(ui::Window& w, const GridHost& h, std::weak_ptr<int> owner, std::function<void()> onEdited);

}  // namespace fn::dev
