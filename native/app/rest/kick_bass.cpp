// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Kick and Bass window (Roast Room): both waves under 150 Hz on one hit, what the low end loses by
// the way they stand in time, and one button that flips or nudges the bass until they fit. The measuring is the
// assistant's (ai/measure.h kickBass); nothing is listened to until the window asks, and only while the song is stopped.
#include <algorithm>
#include <cmath>
#include <memory>

#include "ai/ai.h"
#include "ai/ear.h"
#include "ai/kick_bass.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "include/core/SkPath.h"
#include "rest/rest.h"
#include "rest/rest_util.h"
#include "song/song.h"

namespace fn::rest {

namespace {
using fm::Value;
constexpr int kPts = 420;  // the picture: one hit, 120 ms

struct Look {
  std::string kick, bass;               // track ids, "" = found by their names
  std::vector<float> k, b;              // the two waves on one hit, -1..1
  std::string said = "Listening…";
  bool busy = false;
};

std::string nameOf(AppCore& app, const std::string& id) {
  if (song::Song* s = app.arrangement()->song()) { const int i = s->trackIndex(id); if (i >= 0) return s->tracks[(size_t)i].name; }
  return "Choose…";
}

// both waves from just before the first strong hit of the kick
void picture(const ai::Audio& kick, const ai::Audio& bass, std::vector<float>& k, std::vector<float>& b) {
  const std::vector<float> lk = ai::lowpass(ai::mono(kick), kick.sr, 150), lb = ai::lowpass(ai::mono(bass), bass.sr, 150);
  float top = 0;
  for (float v : lk) top = std::max(top, std::fabs(v));
  size_t hit = 0;
  while (hit < lk.size() && std::fabs(lk[hit]) < top * 0.25f) ++hit;
  const size_t from = hit > (size_t)(kick.sr * 0.01) ? hit - (size_t)(kick.sr * 0.01) : 0, span = (size_t)(kick.sr * 0.12);
  float scale = 1e-6f;
  k.assign(kPts, 0);
  b.assign(kPts, 0);
  for (int i = 0; i < kPts; ++i) {
    const size_t at = from + span * (size_t)i / kPts;
    if (at < lk.size()) k[(size_t)i] = lk[at];
    if (at < lb.size()) b[(size_t)i] = lb[at];
    scale = std::max({scale, std::fabs(k[(size_t)i]), std::fabs(b[(size_t)i])});
  }
  for (float& v : k) v /= scale;
  for (float& v : b) v /= scale;
}

void listen(AppCore& app, const std::shared_ptr<Look>& look, bool lineUp);

void fill(AppCore& app, Sheet* sh, const std::shared_ptr<Look>& look) {
  AppCore* ap = &app;
  sh->body->clearChildren();
  View* who = sh->body->add<View>();
  who->row().alignItems(1).gap(8);
  auto pick = [&](const char* what, std::string Look::* which) {
    who->add<ui::Label>(what, 1, ui::Label::Mut);
    auto* btn = who->add<ui::Button>(nameOf(app, (*look).*which), nullptr);
    btn->width(150);
    btn->onClick = [ap, look, which, btn] {
      song::Song* s = ap->arrangement()->song();
      if (!s || look->busy) return;
      std::vector<ui::MenuItem> m;
      for (const song::Track& t : s->tracks)
        if (!t.bus) m.push_back({t.name, [ap, look, which, id = t.id] { (*look).*which = id; listen(*ap, look, false); }});
      const SkRect r = btn->winRect();
      ui::openMenu(ap->ui(), std::move(m), {r.left(), r.bottom() + 2});
    };
  };
  pick("Kick", &Look::kick);
  pick("Bass", &Look::bass);
  auto* pic = sh->body->add<Paint>([look](SkCanvas* c, const SkRect& r, const Ctx& x) {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(ui::pageC(0xff0b0c11));  // colour: the two waves and their dark screen, the same in every theme
    c->drawRect(r, p);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(1);
    p.setColor(0x40ffffff);  // colour: the two waves and their dark screen, the same in every theme
    c->drawLine(r.left(), r.centerY(), r.right(), r.centerY(), p);
    auto wave = [&](const std::vector<float>& v, SkColor col) {
      if (v.empty()) return;
      SkPath path;
      for (size_t i = 0; i < v.size(); ++i) {
        const SkPoint at{r.left() + r.width() * (float)i / (float)(v.size() - 1), r.centerY() - v[i] * (r.height() / 2 - 14)};
        i ? path.lineTo(at) : path.moveTo(at);
      }
      p.setStrokeWidth(1.8f);
      p.setColor(col);
      c->drawPath(path, p);
    };
    wave(look->k, 0xffffc766);  // colour: the two waves and their dark screen, the same in every theme
    wave(look->b, 0xff4cc9f0);  // colour: the two waves and their dark screen, the same in every theme
    drawText(c, x, "Kick", r.left() + 8, r.top() + 13, 10, 0xffffc766);  // colour: the two waves and their dark screen, the same in every theme
    drawText(c, x, "Bass", r.left() + 40, r.top() + 13, 10, 0xff4cc9f0);  // colour: the two waves and their dark screen, the same in every theme
    drawText(c, x, "one hit, under 150 Hz", r.right() - 8, r.top() + 13, 9.5f, 0xff8d92a3, true);  // colour: the two waves and their dark screen, the same in every theme
  }, 150);
  (void)pic;
  auto* said = sh->body->add<ui::Label>(look->said, 2, ui::Label::Ink);
  said->lines(3);
  said->height(54);  // its place is the same whatever it says
  View* row = sh->body->add<View>();
  row->row().alignItems(1).gap(8);
  row->add<ui::Button>("Listen Again", [ap, look] { listen(*ap, look, false); });
  row->add<View>()->grow();
  row->add<ui::Button>("Line Up Bass", [ap, look] { listen(*ap, look, true); })->setOn(true);
}

void show(AppCore& app, const std::shared_ptr<Look>& look) {
  if (Sheet* s = findSheet("mix.kickBass")) fill(app, s, look);
}

void listen(AppCore& app, const std::shared_ptr<Look>& look, bool lineUp) {
  ai::AiServices* a = app.ai();
  song::Song* song = app.arrangement()->song();
  if (look->busy) return;
  if (!a || !a->studio || !song) { look->said = "Open a song first."; show(app, look); return; }
  ai::Studio* S = a->studio.get();
  const ai::Edit now(song->value());
  ai::kickBassTracks(*S, now, look->kick, look->bass);
  if (look->kick.empty() || look->bass.empty() || look->kick == look->bass) {
    look->k.clear();
    look->b.clear();
    look->said = "Choose the kick's track and the bass's track above.";
    show(app, look);
    return;
  }
  const std::string kick = look->kick, bass = look->bass, first = lineUp ? "Lining up…" : "Listening…";
  AppCore* ap = &app;
  look->busy = true;
  const std::string got = S->listen(first, [S, look, kick, bass, lineUp](ai::Ear& ear) -> ai::Studio::Then {
    const ai::Ear::Span w = ear.busiest(8, {kick, bass});
    auto k = std::make_shared<ai::Audio>(ear.render(ear.song, {kick}, w.from, w.to, false));
    auto b = std::make_shared<ai::Audio>(ear.render(ear.song, {bass}, w.from, w.to, false));
    if (ear.off()) return nullptr;
    const ai::Phase P = ai::kickBass(*k, *b, 8);
    auto kp = std::make_shared<std::vector<float>>(), bp = std::make_shared<std::vector<float>>();
    picture(*k, *b, *kp, *bp);
    auto say = [look, kp, bp](std::string t) -> ai::Studio::Then {
      return [look, kp, bp, t] { look->k = *kp; look->b = *bp; return t; };
    };
    if (!P.ok) return say("The two do not sound together in " + w.where + ", so there is nothing to line up.");
    const double lost = P.best.db - P.asIs.db;
    const std::string loses = "On the hits " + ai::fmtNum(std::max(0.0, lost)) + " dB of low end is lost (" + w.where + ").";
    if (lost < 1) return say("They fit: less than 1 dB of low end to win, so nothing needs to change.");
    if (!lineUp) return say(loses + " Best: the bass " + ai::kickBassWay(P.best) + ".");
    const Value done = ai::kickBassLinedUp(ear.song, bass, P.best);
    auto k2 = std::make_shared<ai::Audio>(ear.render(done, {kick}, w.from, w.to, false));
    auto b2 = std::make_shared<ai::Audio>(ear.render(done, {bass}, w.from, w.to, false));
    if (ear.off()) return nullptr;
    const double after = ai::kickBass(*k2, *b2, 1).asIs.db;
    if (after < P.asIs.db + .5) return say(loses + " I tried the bass " + ai::kickBassWay(P.best) + " and heard no gain, so nothing changed.");
    picture(*k2, *b2, *kp, *bp);
    const Value was = ear.song;
    const std::string t = "Lined up: the bass is " + ai::kickBassWay(P.best) + ", " + ai::fmtNum(after - P.asIs.db) + " dB more low end on the hits. Undo takes it back.";
    return [S, look, kp, bp, was, done, t] {
      S->apply(was, done, "Line up kick and bass");
      look->k = *kp;
      look->b = *bp;
      return t;
    };
  }, [ap, look](const std::string& t) {
    look->busy = false;
    look->said = t;
    show(*ap, look);
  });
  if (got != first) { look->busy = false; look->said = got; }
  else look->said = first;
  show(app, look);
}

}  // namespace

void installKickBass(AppCore& app, Reg& C) {
  AppCore* ap = &app;
  C("mix.kickBass", "Kick and Bass…", "Mix", "kick bass phase polarity low end cancel align line up", [ap] {
    if (!ap->arrangement()->song()) { ap->ui().notify("Open a song first", 2); return; }
    auto look = std::make_shared<Look>();
    Sheet* s = openSheet(*ap, "mix.kickBass", std::make_unique<Sheet>("Kick and bass", 460));
    fill(*ap, s, look);
    listen(*ap, look, false);
  });
}

}  // namespace fn::rest
