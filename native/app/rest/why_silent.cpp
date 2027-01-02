// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "rest/why_silent.h"

#include <memory>

#include "arrange/arrange.h"
#include "frame/frame.h"
#include "rest/rest_util.h"

namespace fn {
namespace {

const char* guardSays(int why) {
  return why == 1 ? "Output muted: a very loud blast" : why == 2 ? "Output muted: a feedback howl" : "Output muted: signal stuck at one side";
}

// the output itself: the sound engine, the guard and the computer's own volume
void outputSide(AppCore& app, std::vector<Silence>& out) {
  song::Engine& e = app.arrangement()->engine();
  AppCore* ap = &app;
  if (const int why = e.guardState()) out.push_back({guardSays(why), "Turn sound back on", [ap] { ap->arrangement()->engine().guardRelease(); }});
  if (!e.hasSound()) { out.push_back({"No sound engine is running", "", nullptr}); return; }
  const std::string st = e.statusJson();
  if (st.empty()) return;
  const auto s = frame::Json::parse(st);
  auto sound = [ap] { ap->frame().cmds.run("settings.audio"); };
  if (const auto* open = s.find("open"); open && !open->boolean()) out.push_back({"Sound card is not open", "Sound settings", sound});
  if (const auto* m = s.find("mute"); m && m->boolean()) out.push_back({"Computer's sound output is muted", "", nullptr});
  if (const auto* v = s.find("volume"); v && v->type == frame::Json::Num && v->num(1) >= 0 && v->num(1) < 0.005) out.push_back({"Computer's volume is all the way down", "", nullptr});
  if (const auto* w = s.find("waitingForChosen"); w && w->boolean()) out.push_back({"Your chosen sound card is not there", "Sound settings", sound});
}

// one track: what stands between it and the Master
void trackSide(AppCore& app, song::Song& S, int t, std::vector<Silence>& out) {
  AppCore* ap = &app;
  auto done = [ap] { ap->arrangement()->edited(true); };
  auto unmute = [ap, done](const std::string& id) {
    return [ap, done, id] {
      if (song::Song* s = rest::songOf(*ap))
        if (const int i = s->trackIndex(id); i >= 0) { s->setTrackFlag(i, "mute", false); done(); }
    };
  };
  const song::Track& k = S.tracks[t];
  // the track and the groups and tracks it plays through, up to the Master
  std::vector<int> way{t};
  for (int n = 0; n < 16; ++n) {
    const song::Track& c = S.tracks[way.back()];
    const std::string& to = c.out.empty() ? c.grp : c.out;
    const int next = to.empty() || to == "master" ? -1 : S.trackIndex(to);
    if (next < 0 || next == way.back()) break;
    way.push_back(next);
  }
  for (const int i : way) {
    const song::Track& c = S.tracks[i];
    const std::string of = i == t ? c.name : c.name + " (" + k.name + " plays through it)";
    if (c.mute) out.push_back({of + " is muted", "Unmute", unmute(c.id)});
    if (c.vol < 0.001)
      out.push_back({of + ": fader is all the way down", "Set to 0 dB", [ap, done, id = c.id] {
        if (song::Song* s = rest::songOf(*ap))
          if (const int j = s->trackIndex(id); j >= 0) { s->setTrackNum(j, "vol", 0.8); done(); }
      }});
    for (const auto& v : S.vcas)
      if (v.id == c.vca && (v.mute || v.db <= -60)) out.push_back({of + ": VCA " + v.name + (v.mute ? " is muted" : " is all the way down"), "", nullptr});
  }
  bool muted = false;
  for (const int i : way) muted = muted || S.tracks[i].mute;
  if (!muted && S.anySolo() && !S.audible(t, true))
    out.push_back({"Another track is soloed", "Solo off", [ap, done] {
      if (song::Song* s = rest::songOf(*ap); s && s->clearSolos()) done();
    }});
  if (!k.sound()) return;  // a group or a return has no clips of its own
  if (k.wantsInstrument()) out.push_back({k.name + " has notes but no instrument", "", nullptr});
  if (k.clips.empty()) out.push_back({k.name + " has no clips (live playing and input still sound)", "", nullptr});
  else {
    bool all = true;
    for (const auto& c : k.clips) all = all && c.mute;
    if (all) out.push_back({"Every clip on " + k.name + " is muted", "", nullptr});
  }
}

}  // namespace

std::vector<Silence> whySilent(AppCore& app) {
  std::vector<Silence> out;
  if (!app.arrangement()) return out;
  outputSide(app, out);
  song::Song* S = rest::songOf(app);
  if (!S) { out.push_back({"No song is open", "", nullptr}); return out; }
  AppCore* ap = &app;
  if (S->masterDb <= -60)
    out.push_back({"Master volume is all the way down", "Set to 0 dB", [ap] { ap->arrangement()->setMaster(0, true); }});
  const int n = (int)S->tracks.size(), sel = app.arrangement()->selTrack;
  if (!n) out.push_back({"Song has no tracks", "", nullptr});
  else if (sel >= 0 && sel < n) trackSide(app, *S, sel, out);
  if (n) {
    bool any = false;
    for (int i = 0; i < n; ++i) any = any || (S->tracks[i].sound() && S->audible(i, S->anySolo()) && S->tracks[i].vol >= 0.001);
    if (!any) out.push_back({"No track is heard: all are muted or down", "", nullptr});
  }
  if (out.empty() && !app.arrangement()->playing())
    out.push_back({"Song is stopped", "Play", [ap] { ap->frame().cmds.run("transport.play"); }});
  return out;
}

namespace {
constexpr float kW = 420;

class SilentSheet : public rest::Sheet {
 public:
  explicit SilentSheet(AppCore& a) : Sheet("Why no sound?", kW) {
    AppCore* ap = &a;
    const std::vector<Silence> found = whySilent(a);
    body->gap(8);
    if (found.empty()) body->add<ui::Label>("Nothing here stops it: song plays and the way to your sound card is open. Check speakers and cables.", 2, ui::Label::Lab)->lines(3);
    for (const Silence& f : found) {
      ui::View* row = body->add<ui::View>();
      row->row().alignItems(1).gap(8);
      row->add<ui::Label>(f.says, 2, ui::Label::Lab)->lines(2).grow();
      if (f.fix) row->add<ui::Button>(f.fixName, [this, ap, fix = f.fix] {
        AppCore& app = *ap;
        close();
        fix();
        openWhySilent(app);  // what is left
      });
    }
    ui::View* row = body->add<ui::View>();
    row->row().alignItems(1).gap(8);
    row->add<ui::View>()->grow();
    row->add<ui::Button>("Check again", [this, ap] { AppCore& app = *ap; close(); openWhySilent(app); });
  }
};

}  // namespace

void openWhySilent(AppCore& app) {
  rest::openSheet(app, "why no sound", std::make_unique<SilentSheet>(app));
}

void watchGuard(AppCore& app) {
  static int was = 0;
  if (!app.arrangement()) return;
  const int why = app.arrangement()->engine().guardState();
  if (why == was) return;
  was = why;
  if (!why) return;
  AppCore* ap = &app;
  app.ui().notify("output guard", guardSays(why), 3, {{"Turn sound back on", [ap] { ap->arrangement()->engine().guardRelease(); }}});
}

void installWhySilent(AppCore& app) {
  frame::CommandDef d;
  d.id = "help.noSound";
  d.title = "Why no sound?";
  d.group = "Help";
  d.keywords = "silent silence mute quiet hear nothing troubleshoot audio broken";
  d.run = [&app] { openWhySilent(app); };
  app.frame().cmds.add(std::move(d));
}

}  // namespace fn
