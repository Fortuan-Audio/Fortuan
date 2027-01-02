// Fortuan Native: the front of an own device (a Grid instrument, effect or note effect): its name, its colour and the dials its maker
// put there. Turning one turns the module's knob. It stands above the patch in the Grid's window, and in the device in
// place of the patch once it has a dial. A device can be saved as a file and opened by another producer: the file is data
// only (the patch and the front), never a program.
#pragma once
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/ui/widgets.h"
#include "devices/grid_view.h"

namespace fn::dev {

// the device file (.421d): the text to write, and the patch read back. Empty text / a null value: not a device of this kind.
// The sounds its Sample modules play travel in it (GridHost's soundOut and soundIn). The file has at most kDeviceBytes
constexpr size_t kDeviceBytes = 48u << 20;
using SoundText = std::function<std::string(const std::string&)>;
// demo: ten seconds of it, base64 (grid_share.h)
std::string deviceText(const fm::Value& g, grid::Make make, const SoundText& soundOut = {}, const std::string& demo = {});
fm::Value deviceFrom(const std::string& text, grid::Make make, std::string* why, const SoundText& soundIn = {});

std::optional<grid::Make> deviceKind(const std::string& text);  // what a device file makes; none: it is not a device file

// the check before sharing: what another producer would trip over, in short lines (none: fine), and the patch with what can
// be mended on its own mended (the way to Output, a name, the first dials). Nothing is ever taken away
std::vector<std::string> deviceProblems(const fm::Value& g, grid::Make make);
fm::Value deviceFix(const fm::Value& g, grid::Make make);

class FrontScreen;

class FrontView : public ui::View {
 public:
  FrontView(GridHost host, bool inWindow);
  void refresh();                          // the song changed
  bool empty() const { return fCount == 0; }
  void heard(const std::vector<NoteIn>& in, float level, bool stopped);  // its moving screen
  FrontScreen* screen() const { return fScreen; }
  void paint(SkCanvas* c, const ui::Ctx& x) override;
  std::string describe() const override { return "device front"; }
  std::function<void()> onEdited;          // it changed the patch: a dial turned, a name
  std::function<void()> onFrontChanged;    // a dial came or went: the device shows its front or its patch

 private:
  std::shared_ptr<int> fAlive = std::make_shared<int>(0);  // the menus and name boxes may outlive the view
  void build();
  void write(grid::Patch p, const std::string& key);
  void fileMenu(SkPoint at);
  void save();                             // checked first
  void check();
  void dialMenu(const std::string& m, const std::string& k, SkPoint at);
  GridHost fHost;
  bool fWindow;
  std::string fShape;                      // what build() made, so a turned dial never builds anew
  size_t fCount = 0;
  std::vector<ui::Dial*> fDials;
  SkColor fColor = 0;
  FrontScreen* fScreen = nullptr;
  fm::Value fLook;                         // the front as it was last read: its picture
};

}  // namespace fn::dev
