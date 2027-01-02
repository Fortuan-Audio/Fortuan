// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what goes into the use log (crash/use_log.h) from the window: presses, keys, wheel, slow pictures, sound gaps,
// one line of numbers a minute. Steps and edits come from crash::step and ArrangeScreen::edited. docs/native-ui/use-log.md.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "arrange/arrange.h"
#include "bench/b1.h"
#include "core/app_core.h"
#include "crash/crash.h"
#include "crash/use_log.h"
#include "feedback/feedback.h"
#include "fn_version.h"
#include "frame/frame.h"

namespace fn::feedback {
namespace {
using namespace fn::ui;

struct Press { std::string what; float x = 0, y = 0; double at = 0; int button = -1; } gPress;
struct Second { double from = -1; int frames = 0, late = 0; double worst = 0, tick = 0, layout = 0, paint = 0, share = 0, wait = 0; } gS;
struct Minute { double from = -1; int frames = 0, late = 0; double worst = 0, sum = 0; } gM;
long long gGaps = -1;
std::string gState;

double clockNow() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string mods(uint32_t m) {
  std::string s;
  if (m & kCmd) s += "Cmd+";
  if (m & kCtrl) s += "Ctrl+";
  if (m & kAlt) s += "Alt+";
  if (m & kShift) s += "Shift+";
  return s;
}

// "Mute < track header < arrangement": the thing itself and what it stands in; its command, if it has one
std::string whatAt(Window& ui, SkPoint p) {
  std::string s;
  int n = 0;
  for (const View* v = ui.viewAt(p); v && n < 4; v = v->parent()) {
    std::string d = v->describe();
    if (d.empty()) d = v->tip.substr(0, v->tip.find_first_of(".\n"));
    if (const size_t dot = d.rfind('.'); dot != std::string::npos && dot && d.size() - dot >= 3 && d.size() - dot <= 6 && d.find(' ', dot) == std::string::npos) d = "(a file)";
    if (d.size() > 48) d.resize(48);
    if (!v->cmd.empty()) d += " [" + v->cmd + "]";
    if (d.empty() || (n && s.size() >= d.size() && s.compare(s.size() - d.size(), d.size(), d) == 0)) continue;
    s += (n++ ? " < " : "") + d;
  }
  if (s.empty())
    if (const View* v = ui.viewAt(p)) {  // the arrangement and the note editor paint their things themselves: what the help says of this one
      SkRect r;
      s = v->helpAt(v->toLocal(p), &r);
      s = s.substr(0, std::min<size_t>(s.find_first_of(".\n"), 60));
    }
  return s.empty() ? "the window" : s;
}

void state() {
  if (!crash::state) return;
  const std::string s = crash::state();
  if (s != gState) use::line("state", gState = s);
}
}  // namespace

std::string useFolder(AppCore& app) { return app.ui().host().settingsDir() + "/use-log"; }
std::string faultFolder(AppCore& app) { return app.ui().host().settingsDir() + "/last-faults"; }

void installUse(AppCore& app) {
  // a file named "on" in the folder switches it on once, for a computer that is looked after from outside
  std::error_code ec;
  const std::string on = useFolder(app) + "/on";
  if (std::filesystem::remove(std::filesystem::path(std::u8string(on.begin(), on.end())), ec)) app.frame().prefs.set("developer.useLog", frame::Json(true));
  useSwitched(app);
}

void useSwitched(AppCore& app) {
  // the whole log, or only the black box: the last half minute, kept when something goes wrong
  const bool log = app.frame().prefs.flag("developer.useLog"), box = app.frame().prefs.flag("general.blackBox");
  const std::string faults = faultFolder(app);
  use::keepIn(box ? faults : "");
  if (log ? use::isLog() : box && use::on() && !use::isLog()) return;
  use::end();
  if (!log && !box) return;
  gPress = Press{}; gS = Second{}; gM = Minute{}; gGaps = -1; gState.clear();
  Window& ui = app.ui();
  char size[64];
  std::snprintf(size, sizeof size, ", window %.0fx%.0f at %.2f", ui.size().width(), ui.size().height(), ui.zoom());
  const std::string about = std::string("Fortuan ") + FN_DAW_VERSION + " (" + FN_BUILD_NUMBER + ") " + FN_APP_PLATFORM + ", " + ui.host().systemName() + ", " + ui.host().backendName() + ", " + ui.host().cardName() + size;
  if (log) use::begin(useFolder(app), about);
  else use::beginBox(faults, about);
  state();
}

void usePointer(AppCore& app, const PointerEvent& e) {
  if (!use::on()) return;
  Window& ui = app.ui();
  if (e.kind == PointerEvent::Down) {
    gPress = {whatAt(ui, {e.x / ui.zoom(), e.y / ui.zoom()}), e.x, e.y, clockNow(), e.button};
    char b[96];
    std::snprintf(b, sizeof b, "%s%s%s %.0f,%.0f ", mods(e.mods).c_str(), e.button == 0 ? "left" : e.button == 1 ? "right" : ("button" + std::to_string(e.button)).c_str(), e.clicks > 1 ? (" x" + std::to_string(e.clicks)).c_str() : "", e.x, e.y);
    use::clean("press", b + gPress.what);
  } else if (e.kind == PointerEvent::Up && gPress.button >= 0) {
    const float dx = e.x - gPress.x, dy = e.y - gPress.y;
    const double held = clockNow() - gPress.at;
    gPress.button = -1;
    if (std::hypot(dx, dy) < 3 && held < 0.5) return;  // a click: its press says it all
    char b[96];
    std::snprintf(b, sizeof b, "%.0f,%.0f to %.0f,%.0f in %.1f s", gPress.x, gPress.y, e.x, e.y, held);
    use::line(std::hypot(dx, dy) < 3 ? "held" : "drag", b);
  }
}

void useKey(AppCore& app, const KeyEvent& e) {
  if (!use::on() || !e.down || e.repeat) return;
  Window& ui = app.ui();
  // what may be typed is never written, only that something was
  if (!(e.mods & kPrimary) && (ui.keysElsewhere() || (ui.focused() && ui.focused()->typing())) && (keyChar(e.key) || e.key == Key::Space || e.pad != Key::Unknown)) return use::merge("type", "", "keys");
  std::string k = frame::Registry::shortcutText(e.key, e.mods);
  if (k.empty()) k = mods(e.mods) + frame::keyName(e.key);
  use::line("key", k);
}

void useScroll(AppCore& app, const ScrollEvent& e) {
  if (!use::on()) return;
  static double last = 0;
  static float dx = 0, dy = 0;
  static int n = 0;
  static std::string what;
  const double now = clockNow();
  if (now - last > 0.6) { dx = dy = 0; ++n; what = crash::without(whatAt(app.ui(), {e.x / app.ui().zoom(), e.y / app.ui().zoom()}), crash::names ? crash::names() : std::vector<std::string>{}); }
  last = now;
  dx += e.dx, dy += e.dy;
  char b[80];
  std::snprintf(b, sizeof b, "%s%s %.0f,%.0f over ", mods(e.mods).c_str(), e.pinch ? "pinch" : "by", dx, dy);
  use::merge("wheel", std::to_string(n), b + what);
}

void useFrame(AppCore& app, const FrameTiming& t) {
  if (!use::on()) return;
  const double now = app.ui().now(), work = t.cpuMs - std::max(0.0, t.waitMs);
  const DrawStats& d = app.ui().stats();
  ++gS.frames; ++gM.frames;
  gM.sum += work;
  gM.worst = std::max(gM.worst, work);
  if (work > 25) {
    ++gS.late; ++gM.late;
    if (work > gS.worst) { gS.worst = work; gS.tick = d.tickMs; gS.layout = d.layoutMs; gS.paint = d.paintMs; gS.share = d.dirtyShare; gS.wait = t.waitMs; }
  }
  if (gS.from < 0 || now < gS.from) { gS.from = gM.from = now; return; }
  if (now - gS.from < 1) return;
  char b[200];
  if (gS.late) {
    std::snprintf(b, sizeof b, "%d of %d pictures, worst %.0f ms (moving %.0f, layout %.0f, painting %.0f, %.0f%% of the window)", gS.late, gS.frames, gS.worst, gS.tick, gS.layout, gS.paint, gS.share * 100);
    use::line("slow", b);
  }
  gS = Second{};
  gS.from = now;
  const ArrangeScreen* A = app.arrangement();
  const long long gaps = A ? app.arrangement()->engine().dropouts() : 0;
  if (gGaps >= 0 && gaps > gGaps) {
    use::line("gap", std::to_string(gaps - gGaps) + " in the sound");
    if (app.arrangement()->playing()) use::keep("sound gap");
  }
  gGaps = gaps;
  if (now - gM.from < 60) return;
  state();
  std::snprintf(b, sizeof b, "%d pictures in %.0f s, %.1f ms each, worst %.0f ms, %d late, memory %.0f MB", gM.frames, now - gM.from, gM.sum / std::max(1, gM.frames), gM.worst, gM.late, bench::processMemoryMB());
  use::line("stat", b);
  gM = Minute{};
  gM.from = now;
}

}  // namespace fn::feedback
