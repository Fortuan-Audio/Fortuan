// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "core/ready_check.h"

#include <cctype>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ai/ai.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/rehearsal.h"
#include "core/set_list.h"
#include "ctl/controllers.h"
#include "ctl/hub.h"
#include "frame/frame.h"
#include "frame/settings.h"
#include "include/core/SkCanvas.h"
#include "rest/rest_util.h"

namespace fn {
namespace {

struct Check { std::string name, says; bool ok; };

std::vector<Check> checksOf(AppCore& app) {
  std::vector<Check> v;
  song::Engine& e = app.arrangement()->engine();
  const frame::Prefs& p = app.frame().prefs;
  const bool runs = e.blockFrames() > 0;
  v.push_back({"Sound card", runs ? frame::settingText("audio.output", frame::Json(p.text("audio.output"))) + ", " + std::to_string(e.blockFrames()) + " samples" : "has not played yet", runs});
  const long long late = e.dropouts();
  v.push_back({"Late buffers", late ? std::to_string(late) + " since output opened" : "none", late == 0});
  int on = 0;
  std::string first;
  if (ctl::Controllers* c = app.controllers())
    for (const auto& d : c->hub().devices())
      if (d->on && !d->isVirtual) { if (!on++) first = d->name; }
  v.push_back({"Controllers", on == 0 ? std::string("none") : on == 1 ? first : first + " and " + std::to_string(on - 1) + " more", on > 0});
  const size_t missing = app.missingSounds().size();
  v.push_back({"Samples", missing ? std::to_string(missing) + " missing" : "all here", missing == 0});
  if (const SetList& set = app.setList(); !set.songs().empty()) {  // core/rehearsal.h
    bool fine = true;
    const std::string was = rehearse::Run::last(app, set.names()[(size_t)set.set()], fine);
    if (!was.empty()) v.push_back({"Rehearsal", was, fine});
  }
  const auto power = app.energy().power();
  const bool battery = power.battery == 1;
  v.push_back({"Power", !battery ? std::string(power.battery == 0 ? "plugged in" : "–") : power.percent >= 0 ? "on battery, " + std::to_string(power.percent) + " %" : "on battery", !battery});
  return v;
}

constexpr float kW = 380, kRow = 26;

class ReadySheet : public rest::Sheet {
 public:
  explicit ReadySheet(AppCore& a) : Sheet("Ready to play", kW) {
    const std::vector<Check> checks = checksOf(a);
    body->gap(10);
    body->add<rest::Paint>([checks](SkCanvas* c, const SkRect& b, const ui::Ctx& x) {
      float y = b.top() + kRow / 2;
      for (const Check& k : checks) {
        SkPaint dot;
        dot.setAntiAlias(true);
        dot.setColor(k.ok ? 0xff5fc98d : x.th.warn);  // colour: green is fine, the theme's warning is not
        c->drawCircle(b.left() + 8, y, 5, dot);
        rest::drawText(c, x, k.name, b.left() + 24, y + 4.5f, 13, x.th.ink);
        rest::drawText(c, x, k.says, b.right() - 2, y + 4.5f, 12, k.ok ? x.th.mut : x.th.warn, true);
        y += kRow;
      }
    }, kRow * (float)checks.size());
    ui::View* row = body->add<ui::View>();
    row->row().alignItems(1).gap(8);
    row->add<ui::View>()->grow();
    row->add<ui::Button>("Cancel", [this] { close(); });
    row->add<ui::Button>("Go live", [this, &a] { AppCore& app = a; close(); app.frame().cmds.run("live.on"); })->setOn(true);
  }
};

}  // namespace

void installReadyCheck(AppCore& app) {
  frame::CommandDef d;
  d.id = "live.ready";
  d.title = "Live: ready check, then go live";
  d.group = "Live";
  d.keywords = "stage perform sound card battery samples controllers";
  d.run = [&app] {
    if (rest::Sheet* s = rest::findSheet("ready check")) { s->close(); return; }
    if (app.arrangement()->livePlay().on() || !app.frame().prefs.flag("live.readyCheck")) { app.frame().cmds.run("live.on"); return; }
    rest::openSheet(app, "ready check", std::make_unique<ReadySheet>(app));
  };
  app.frame().cmds.add(std::move(d));

  // Anubis, the stage helper (ai/team.cpp), reads the same list the sheet shows
  if (!app.ai()) return;
  auto say = [&app] {
    std::string out;
    for (const Check& k : checksOf(app)) out += (k.ok ? "Fine: " : "Look: ") + k.name + ": " + k.says + "\n";
    return out;
  };
  ai::Skill s;
  s.id = "live";
  s.title = "Stage";
  s.menu = {{"Live", "Stage", "Stage check"}};
  s.local = [say](const std::string& t) {
    std::string w;
    for (const char c : t)
      if (std::isalpha((unsigned char)c)) w += (char)std::tolower((unsigned char)c);
    return w == "stagecheck" || w == "readycheck" ? say() : std::string();
  };
  frame::Json none = frame::Json::object();
  none.set("type", "object").set("properties", frame::Json::object());
  s.tools = {{"stage_check", "What could stop a live set: sound card, late buffers, controllers, missing samples, power. Changes nothing.",
              none, [say](const frame::Json&) { return say(); }}};
  app.ai()->skills.add(std::move(s));
}

}  // namespace fn
