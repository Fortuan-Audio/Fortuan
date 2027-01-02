// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Help > Last Faults: what was pressed in the half minute before each fault (crash/use_log.h keeps the texts,
// docs/native-ui/use-log.md). Shown here and nowhere else: nothing of it is sent.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "feedback/feedback.h"
#include "frame/frame.h"

namespace fn::feedback {
namespace {
using namespace fn::ui;

class FaultsWindow : public Box {
 public:
  FaultsWindow(Window& ui, const std::vector<std::string>& all) : Box(Box::Panel2, kWindowCorner, true) {
    winId = "help.faults";
    outset = 12;
    width(620).padding(18).gap(12);
    add<Label>("Last faults", 4, Label::Ink, 600);
    add<Label>(all.empty() ? "Nothing went wrong so far. After a crash, a freeze or a gap in the sound, the half minute before it shows here."
                           : "What you did in the half minute before each. Stays on this computer.", 2, Label::Lab);
    std::string text;
    for (const std::string& s : all) text += (text.empty() ? "" : "\n") + s;
    if (!all.empty()) {
      auto* list = add<ScrollView>();
      list->height(360);
      list->content()->padding(8).gap(14);
      for (const std::string& s : all) list->content()->add<Label>(s, 1, Label::Lab)->table();
    }
    View* foot = add<View>();
    foot->row().gap(7);
    foot->add<View>()->grow();
    if (!all.empty()) foot->add<Button>("Copy", [&ui, text] { ui.host().setClipboardText(text); ui.notify("Copied", 1); });
    foot->add<Button>("Close", [this] { window()->closeLayer(this); })->setOn(true);
  }
  bool canFocus() const override { return true; }
  bool key(const KeyEvent& e) override {
    if (e.key == Key::Escape || e.key == Key::Enter) { window()->closeLayer(this); return true; }
    return false;
  }
  std::string describe() const override { return "last faults window"; }
};
}  // namespace

std::vector<std::string> faults(AppCore& app) {
  const std::string dir = faultFolder(app);
  std::vector<std::filesystem::path> files;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(std::filesystem::path(std::u8string(dir.begin(), dir.end())), ec), e; !ec && it != e; it.increment(ec))
    if (it->path().extension() == ".txt") files.push_back(it->path());
  std::sort(files.rbegin(), files.rend());  // their names begin with the time: newest first
  std::vector<std::string> all;
  for (const auto& p : files) {
    std::ifstream f(p, std::ios::binary);
    all.emplace_back((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  }
  return all;
}

void openFaults(AppCore& app) {
  View* v = app.ui().openLayer(std::make_unique<FaultsWindow>(app.ui(), faults(app)), {0, 0}, true);
  app.ui().focus(v);
}

}  // namespace fn::feedback
