// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 12): the controllers in the app (see controllers.h).
#include "ctl/controllers.h"
#include "ctl/song_pads.h"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>

#include "core/ui/widgets.h"
#include "ctl/ctl_panel.h"
#include "ctl/learn_view.h"
#include "ctl/push1.h"
#include "ctl/push_editor.h"
#include "ctl/push_list.h"
#include "ctl/push_view.h"
#include "ctl/shapeshift_view.h"
#include "frame/frame.h"

namespace fn::ctl {

// The hub's link to the frame clock: one view (not in the tree) that the window wakes when the hub's next due time comes.
class Controllers::Clock : public ui::View {
 public:
  Hub* hub = nullptr;
  void wake(double) override {
    if (hub) hub->tick();
  }
};

class Controllers::OscClock : public ui::View {
 public:
  OscRemote* osc = nullptr;
  void wake(double) override {
    if (osc) osc->tick();
  }
};

class Controllers::PhoneClock : public ui::View {
 public:
  Phone* phone = nullptr;
  void wake(double) override {
    if (phone) phone->tick();
  }
};

namespace {
double steadyNow() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// <settings>/controllers.log: which controllers came and went, for "I plug it in and nothing happens"
void logLine(const std::string& path, const std::string& text) {
  std::error_code ec;
  if (std::filesystem::file_size(std::filesystem::u8path(path), ec) > 64 * 1024 && !ec) std::filesystem::remove(std::filesystem::u8path(path), ec);
  const std::time_t t = std::time(nullptr);
  char when[32] = "";
  if (const std::tm* tm = std::localtime(&t)) std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S  ", tm);
  std::ofstream(std::filesystem::u8path(path), std::ios::app) << when << text << "\n";
}

}  // namespace

Controllers::Controllers(frame::AppFrame& fr, ui::Window& w, Model& model, std::unique_ptr<MidiSystem> midi, std::function<void()> wake)
    : fFr(fr), fWin(w), fClock(std::make_unique<Clock>()) {
  fHub = std::make_unique<Hub>(std::move(midi), model, &fr.prefs, steadyNow);
  fClock->hub = fHub.get();
  fHub->wakeAt = [this](double due) { fWin.wakeAt(fClock.get(), fWin.now() + std::max(0.0, due - fHub->now())); };
  if (fHub->midi()) {
    fHub->log = [path = fr.prefs.dir() + "/controllers.log"](const std::string& l) { logLine(path, l); };
    fHub->scan();  // the first look was before there was a log
  }
  fHub->say = [this](const std::string& t) { fWin.notify(t, 0); };
  fHadPush = fHub->push() != nullptr;
  fHub->onChanged = [this] {
    if (const bool here = fHub->push() != nullptr; here != fHadPush) {  // switched on while the app is open: its window comes too
      fHadPush = here;
      if (here && fFr.prefs.flag("midi.pushWindow") && !(padsShown && padsShown())) openPush();
    }
    syncLearnMarks(fWin, fHub->maps());
    for (ui::View* l : fWin.layers()) {
      if (l->describe() == "Controllers") static_cast<CtlPanel*>(l)->changed();
      if (l->describe() == "Push 1") static_cast<PushView*>(l)->hubChanged();
      if (l->describe() == "Push editor") static_cast<PushEditor*>(l)->changed();
    }
  };
  fHub->onPushList = [this] { syncPushList(); };
  fHub->openWindow = [this] { openWindow(); };
  fHub->editPush = [this](const std::string& id) { openPushEditor(id); };
  fHub->rewake();
  fOscClock = std::make_unique<OscClock>();
  fOsc = std::make_unique<OscRemote>(*fHub, fr.prefs, wake);
  fOscClock->osc = fOsc.get();
  fOsc->wakeAt = [this](double due) { fWin.wakeAt(fOscClock.get(), fWin.now() + std::max(0.0, due - fHub->now())); };
  fOsc->onAsk = [this](uint32_t ip) {
    fOscNotes.insert(ip);
    auto say = [this, ip](OscRemote::Is s) { return [this, ip, s] { fOsc->set(ip, s); }; };
    fWin.notify("osc." + osc::ipText(ip), osc::ipText(ip) + " wants to control Fortuan (OSC)", 2,
                {{"This time", say(OscRemote::Is::Allowed)}, {"Always", say(OscRemote::Is::Always)}, {"Block", say(OscRemote::Is::Blocked)}});
  };
  fPhoneClock = std::make_unique<PhoneClock>();
  fPhone = std::make_unique<Phone>(*fHub, *fOsc, fr.prefs, std::move(wake));
  fPhoneClock->phone = fPhone.get();
  fPhone->wakeAt = [this](double due) { fWin.wakeAt(fPhoneClock.get(), fWin.now() + std::max(0.0, due - fHub->now())); };
  fPhone->onAsk = [this](const std::string& id) {
    const Phone::Dev& d = fPhone->devices().at(id);
    fPhoneNotes.insert(id);
    auto say = [this, id](Phone::Is s) { return [this, id, s] { fPhone->set(id, s); }; };
    fWin.notify("phone." + id, d.name + " wants to control Fortuan. Same number on phone? " + d.code, 2,
                {{"This time", say(Phone::Is::Allowed)}, {"Always", say(Phone::Is::Always)}, {"Block", say(Phone::Is::Blocked)}});
  };
  fPhone->onChanged = [this] {
    for (auto it = fPhoneNotes.begin(); it != fPhoneNotes.end();) {
      const auto d = fPhone->devices().find(*it);
      if (d != fPhone->devices().end() && d->second.is == Phone::Is::Asks) { ++it; continue; }
      fWin.dropNote("phone." + *it);
      it = fPhoneNotes.erase(it);
    }
    if (onPhone) onPhone();
  };
  fOsc->onChanged = [this] {
    for (auto it = fOscNotes.begin(); it != fOscNotes.end();) {  // decided in the other place, or OSC is off
      const auto d = fOsc->devices().find(*it);
      if (d != fOsc->devices().end() && d->second == OscRemote::Is::Asks) { ++it; continue; }
      fWin.dropNote("osc." + osc::ipText(*it));
      it = fOscNotes.erase(it);
    }
    if (onOsc) onOsc();
  };
  fObs = fr.prefs.observe([this](const std::string& id) {
    if (id == "midi.padBrightness" || id == "midi.pushHold")
      if (Push1* p = fHub->push()) p->reloadOpts();
    if (id == "midi.push1") fHub->scan();
    if (id == "push.lead") fHub->songPads().lead(fFr.prefs.flag(id));
    if (id == "push.speedAtBar") fHub->songPads().atBar(fFr.prefs.flag(id));
    if (id == "midi.mpe" || id == "midi.twoKeys") fHub->appChanged();
  });

  auto& R = fr.cmds;
  R.add({"ctl.learn", "MIDI learn", "Edit", "midi map controller knob", Key::L, kPrimary, [this] {
           Maps& m = fHub->maps();
           m.learnMode(!m.learnOn());
         }});
  R.add({"clip.double", "Double clip", "Edit", "loop twice as long repeat push", Key::Unknown, 0, [this] {
           Model& m = fHub->model();
           const int t = m.selectedTrack();
           fWin.notify(t < 0 ? "Select a track or a clip first" : m.doubleClip(t), 0);
         }});
  R.add({"ctl.stopAll", "Stop all controllers (MIDI control off)", "Edit", "midi off", Key::Unknown, 0, [this] {
           const bool stop = !fHub->stopped();
           fHub->stopAll(stop);
           fWin.notify(stop ? "All controllers stopped: Fortuan ignores MIDI controllers and sends them nothing, also after a restart. "
                              "Start them again in Controllers."
                            : "Controllers on again.");
         }});
  R.add({"ctl.mappings", "Controllers and MIDI mappings", "Help", "midi devices push keyboard", Key::Unknown, 0, [this] { openWindow(); }});
  R.add({"view.push", "Push window", "View", "ableton push 1 pads screen", Key::Unknown, 0, [this] { openPush(); }});
  R.add({"push.learn", "Learn Push, step by step", "Help", "ableton push 1 tutorial lessons teach how", Key::Unknown, 0, [this] { openPush()->showPage(PushView::Learn); }});
  R.add({"push.liveSetup", "Live setup: your songs, parts and dials for the Push", "View", "ableton push 1 live set macros prepare build", Key::Unknown, 0, [this] { openPush()->showPage(PushView::Live); }});
  R.add({"push.song", std::string(kSongPadsName) + ": play a song on Push", "View", "ableton push 1 live perform loop learn pads", Key::Unknown, 0, [this] {
           if (Push1* p = fHub->push()) p->showSong(!p->songOn());
           else fWin.notify("No Push 1 is on");
         }});
  R.add({"push.ownSong", std::string(kSongPadsName) + ": use this whole song", "View", "ableton push 1 live perform arrangement own tracks sections", Key::Unknown, 0, [this] {
           auto* v = openShapeshift(*this);
           fHub->songPads().own(true);
           if (v && v->song()) v->song()->sync();
         }});
  R.add({"push.ownTiming", std::string(kSongPadsName) + ": keep my timing in the song", "View", "ableton push 1 live perform groove feel notes humanize", Key::Unknown, 0, [this] { fWin.notify(fHub->songPads().keepTiming()); }});
  R.add({"push.grow", "Grow: variations of this clip on Push pads", "View", "ableton push 1 variations pads live build", Key::Unknown, 0, [this] {
           const bool was = fHub->push() && fHub->push()->growOn();
           if (!was) openPush();  // the window shows the pads, with a Push or without one
           if (!fHub->push()) fHub->practise(true);
           if (Push1* p = fHub->push()) p->showGrow(!was);
         }});
  R.add({"push.window3d", std::string(kSongPadsName) + " window: the Push in 3D", "View", "ableton push 1 3d shapes live perform", Key::Unknown, 0, [this] { openShapeshift(*this); }});
  R.add({"push.lightCheck", "Push: light check", "View", "ableton push 1 pads brightness steps", Key::Unknown, 0, [this] { openPush()->learn("light"); }});
  R.add({"ctl.pushEditor", "Push editor (what the buttons do and how they light)", "View", "ableton push 1 buttons colours lights remap", Key::Unknown, 0, [this] { openPushEditor(); }});
  R.add({"ctl.chordMatchPush", "Chord Match on the Push pads (Shift + Note)", "View", "chord match push pads chords", Key::Unknown, 0, [this] {
           if (Push1* p = fHub->push()) {
             const bool on = p->mode() != Push1::Mode::Chord;
             p->setChordMatch(on);
             fWin.notify(on ? "Chord Match on Push" : "Push back to Note mode");
           } else {
             fWin.notify("No Push 1 is on");
           }
         }});
  R.install(w);
}

Controllers::~Controllers() {
  fFr.prefs.unobserve(fObs);
  for (ui::View* l : fWin.layers())
    if (l->describe() == "Push 1" || l->describe() == "Controllers" || l->describe() == "Push editor" || l->describe() == "Push list" || l->describe() == "Shapeshift window") fWin.closeLayer(l);
  fWin.freeClosedLayers();  // they still know the hub
  fPhone->onChanged = nullptr;
  fPhone.reset();  // before the OSC it speaks through
  fOsc->onChanged = nullptr;
  fOsc.reset();
  fHub->maps().say = nullptr;
  fHub->onMidi = nullptr;
  fHub->appPaint.clear();
  fHub->maps().learnMode(false);  // its outlines and press filter go
  fHub->onPushList = nullptr;
  fHub.reset();  // goodbye to every controller while the window still exists
}

ui::View* Controllers::openWindow() {
  for (ui::View* l : fWin.layers())
    if (l->describe() == "Controllers") { fWin.bringBack(l); return l; }
  return fWin.openLayer(std::make_unique<CtlPanel>(*this), {80, 80}, false, false);
}

void Controllers::syncPushList() {
  PushList* v = nullptr;
  for (ui::View* l : fWin.layers())
    if (l->describe() == "Push list") v = static_cast<PushList*>(l);
  Push1* p = fHub->push();
  const bool on = p && p->listKind() >= 0;
  if (!on) { if (v) fWin.closeLayer(v); return; }
  if (v) { v->sync(); return; }
  SkPoint at{std::max(20.f, fWin.size().width() - PushList::kW - 30), 90};
  if (PushView* w = pushWindow(fWin)) {  // beside the picture of the Push, under its pages: neither is covered
    const SkRect r = w->winRect();
    at = {std::min(r.right() - PushView::kSide - 14, fWin.size().width() - PushList::kW - 8), r.top() + 150};
  }
  v = static_cast<PushList*>(fWin.openLayer(std::make_unique<PushList>(*fHub), at, false, false));
  v->setMark(ui::View::MarkOn);
}

ui::View* Controllers::openPushEditor(const std::string& control) {
  ui::View* v = nullptr;
  for (ui::View* l : fWin.layers())
    if (l->describe() == "Push editor") v = l;
  if (v) fWin.bringBack(v);
  else v = fWin.openLayer(std::make_unique<PushEditor>(*this), {30, 40}, false, false);
  if (!control.empty()) static_cast<PushEditor*>(v)->select(control);
  return v;
}

PushView* Controllers::openPush() { return openPushWindow(*this); }

}  // namespace fn::ctl
