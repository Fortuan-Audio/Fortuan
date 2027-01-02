// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Headphone correction window (core/head_fix.h; docs/native-ui/headphones.md): which headphones, their curve,
// and the matching by ear.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "arrange/draw_util.h"
#include "core/app_core.h"
#include "core/head_fix.h"
#include "core/ui/face_button.h"
#include "core/ui/widgets.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "rest/rest_util.h"

namespace fn {
using ui::fillP;
using ui::textAt;
using ui::textW;
using ui::withAlpha;
namespace {
constexpr float kW = 680;
constexpr int kFound = 6;
std::string hertz(double hz) { char t[24]; if (hz < 1000) std::snprintf(t, sizeof t, "%.0f Hz", hz); else std::snprintf(t, sizeof t, "%g kHz", hz / 1000); return t; }

// what is done to the sound: the published curve thin, all of it together lit
class HeadCurve : public ui::View {
 public:
  explicit HeadCurve(HeadFix& h) : fH(h) { height(180); }
  std::string describe() const override { return "headphone curve"; }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const ui::Theme& t = x.th;
    const SkRect b = bounds();
    const float r = ui::ctlCorner(3);
    c->drawRRect(SkRRect::MakeRectXY(b, r, r), fillP(t.display));
    const SkRect g = SkRect::MakeLTRB(b.left() + 30, b.top() + 8, b.right() - 8, b.bottom() - 18);
    const auto X = [&](double hz) { return g.left() + g.width() * (float)(std::log10(hz / 20) / 3); };
    const auto Y = [&](double db) { return g.centerY() - g.height() / 2 * (float)(std::clamp(db, -15.0, 15.0) / 15); };
    for (int hz : {20, 100, 1000, 10000, 20000}) {
      c->drawRect(SkRect::MakeXYWH(std::round(X(hz)), g.top(), 1, g.height()), fillP(withAlpha(t.ink, 0.06f)));
      const std::string w = hz < 1000 ? std::to_string(hz) : std::to_string(hz / 1000) + "k";
      textAt(c, x, w, std::min(X(hz) - textW(x, w, 10) / 2, b.right() - textW(x, w, 10) - 2), b.bottom() - 5, 10, t.mut);
    }
    for (int db : {12, 6, 0, -6, -12}) {
      c->drawRect(SkRect::MakeXYWH(g.left(), std::round(Y(db)), g.width(), 1), fillP(withAlpha(t.ink, db ? 0.06f : 0.16f)));
      const std::string w = (db > 0 ? "+" : "") + std::to_string(db);
      textAt(c, x, w, g.left() - 5 - textW(x, w, 10), Y(db) + 3.5f, 10, t.mut);
    }
    const auto line = [&](const std::vector<al::room::Bell>& v, SkColor col, float width) {
      SkPathBuilder w;
      for (int i = 0; i <= 200; ++i) {
        const double hz = 20 * std::pow(1000.0, i / 200.0);
        const SkPoint m{X(hz), Y(al::head::curveDb(v, hz))};
        if (i) w.lineTo(m); else w.moveTo(m);
      }
      SkPaint p;
      p.setColor(col); p.setStroke(true); p.setStrokeWidth(width); p.setAntiAlias(true);
      c->drawPath(w.detach(), p);
    };
    if (!fH.set()) return;
    line(fH.modelCurve(), t.mut, 1);
    line(fH.fullCurve(), t.accent, 2.2f);
    textAt(c, x, "Correction", g.left() + 8, g.top() + 14, 11, t.accent);
    textAt(c, x, "Published curve", g.left() + 80, g.top() + 14, 11, t.mut);
  }

 private:
  HeadFix& fH;
};

class HeadSheet : public rest::Sheet {
 public:
  explicit HeadSheet(AppCore& a) : Sheet("Headphone correction", kW), fA(a), fH(a.head()) {
    body->gap(10);
    const auto row = [](ui::View* in) { ui::View* v = in->add<ui::View>(); v->row().alignItems(1).gap(8); return v; };
    ui::View* top = row(body);
    fPick = top->add<ui::FaceButton>(ui::FaceButton::Drop, "", "-", [this] { pairs(); });
    fPick->tip = "Headphones kept here";
    fOn = top->add<ui::Toggle>(false, [this](bool on) { fH.setOn(on); sync(); });
    top->add<ui::Label>("Correction", 2, ui::Label::Lab);
    fSay = top->add<ui::Label>("", 2, ui::Label::Lab);
    fSay->oneLine().grow().shrink(1);
    fHere = top->add<ui::FaceButton>(ui::FaceButton::Key, "", "Use on this output", [this] { fH.useHere(); });
    fRemove = top->add<ui::FaceButton>(ui::FaceButton::Key, "", "Remove", [this] { fH.remove(); });

    fFind = body->add<ui::View>();
    fFind->gap(4);
    fText = fFind->add<ui::TextField>("", "Type a model, for example DT 990", kW - 40);
    fText->onChange = [this](const std::string&) { found(); };
    fText->onEnter = [this](const std::string&) { take(0); };
    for (int i = 0; i < kFound; ++i) {
      ui::Button* b = fFind->add<ui::Button>("-", [this, i] { take(i); });
      b->quiet = true;
      b->setHidden(true);
      fHits.push_back(b);
    }
    fNoCurve = fFind->add<ui::FaceButton>(ui::FaceButton::Key, "", "Mine is not listed", [this] {
      HeadModel m;
      m.maker = "My";
      m.model = fText->value().empty() ? "headphones" : fText->value();
      fAdding = false;
      fH.add(m);
      sync();
    });

    fPage = body->add<ui::View>();
    fPage->gap(10);
    fCurve = fPage->add<HeadCurve>(fH);
    ui::View* a1 = fLine = row(fPage);
    fAmount = a1->add<ui::Slider>(160.f);
    fAmount->setLook(ui::Slider::Named, "Amount");
    fAmount->defaultValue = 1;
    fAmount->onChange = [this](float v) { fH.setAmount(v, false); };
    fAmount->onDone = [this] { fH.setAmount(fAmount->value()); };
    fBy = a1->add<ui::Label>("", 2, ui::Label::Mut);
    fBy->oneLine().grow().shrink(1);

    ui::View* a2 = fFeedRow = row(fPage);
    fCross = a2->add<ui::Toggle>(false, [this](bool on) { fH.setCross(on); sync(); });
    fCross->tip = "A little of each side in the other ear, as with speakers";
    a2->add<ui::Label>("Crossfeed", 2, ui::Label::Lab);
    fFeed = a2->add<ui::Slider>(160.f);
    fFeed->setLook(ui::Slider::Named, "Amount");
    fFeed->defaultValue = 0.8f;
    fFeed->onChange = [this](float v) { fH.setFeed(v, false); };
    fFeed->onDone = [this] { fH.setFeed(fFeed->value()); };
    fFeedSay = a2->add<ui::Label>("", 2, ui::Label::Mut);
    fFeedSay->oneLine().grow().shrink(1);
    fWith = a2->add<ui::FaceButton>(ui::FaceButton::Key, "", "Hear without", [this] { fH.setWithout(!fH.without()); sync(); });
    fWith->tip = "Same loudness without correction and crossfeed, to compare";

    fIdle = fPage->add<ui::View>();
    fIdle->gap(8);
    fIdle->add<ui::Label>("Match by ear: make each noise as loud as the one before it (1 kHz). Then take headphones off and match again on speakers. That takes your own hearing out of it.", 2, ui::Label::Lab)->lines(2);
    ui::View* go = row(fIdle);
    fMatch = go->add<ui::FaceButton>(ui::FaceButton::Main, "play", "Match on headphones", [this] { begin(false); });
    fSpeak = go->add<ui::FaceButton>(ui::FaceButton::Key, "play", "Match on speakers", [this] { begin(true); });
    fRounds = go->add<ui::Label>("", 2, ui::Label::Lab);
    fRounds->oneLine().grow().shrink(1);
    fClear = go->add<ui::FaceButton>(ui::FaceButton::Key, "", "Clear matches", [this] { fH.clearMatches(); });
    ui::View* mic = row(fIdle);
    mic->add<ui::FaceButton>(ui::FaceButton::Key, "", "Measure with lavalier mic", [this] { fMics = !fMics; sync(); });
    fMicSay = mic->add<ui::Label>("", 2, ui::Label::Lab);
    fMicSay->oneLine().grow().shrink(1);
    fMic = fIdle->add<ui::View>();
    fMic->gap(8);
    fMic->add<ui::Label>("Rest mic at entrance of ear canal. Measure with headphones on, then take them off and measure speakers without moving mic. Same for other ear. Not for in-ears.", 2, ui::Label::Lab)->lines(2);
    for (int e = 0; e < 2; ++e) {
      ui::View* steps = row(fMic);
      steps->add<ui::Label>(e ? "Right ear" : "Left ear", 2, ui::Label::Lab)->width(70);
      for (int k = 0; k < 2; ++k)
        fSteps[e * 2 + k] = steps->add<ui::FaceButton>(ui::FaceButton::Key, "play", k ? "Speakers" : "Headphones", [this, e, k] {
          fTrouble = fH.measure(e, k);
          sync();
        });
    }
    ui::View* end = row(fMic);
    fMicClear = end->add<ui::FaceButton>(ui::FaceButton::Key, "", "Clear measurements", [this] { fH.clearMeasures(); });
    fMicStop = end->add<ui::FaceButton>(ui::FaceButton::Key, "stop", "Stop", [this] { fH.stopMeasure(); });

    fRun = fPage->add<ui::View>();
    fRun->gap(8);
    fWhich = fRun->add<ui::Label>("", 3, ui::Label::Ink, 500);
    fHow = fRun->add<ui::Label>("", 2, ui::Label::Lab);
    ui::View* keys = row(fRun);
    const auto nudge = [this, keys](const char* name, double db) { keys->add<ui::FaceButton>(ui::FaceButton::Key, "", name, [this, db] { fH.nudge(db); }); };
    nudge("Much quieter", -4);
    nudge("Quieter", -1);
    keys->add<ui::FaceButton>(ui::FaceButton::Main, "", "Same loudness", [this] { fH.same(); });
    nudge("Louder", 1);
    nudge("Much louder", 4);
    ui::View* low = row(fRun);
    low->add<ui::FaceButton>(ui::FaceButton::Key, "", "Turn both down", [this] { fH.louder(-3); });
    low->add<ui::FaceButton>(ui::FaceButton::Key, "", "Turn both up", [this] { fH.louder(3); });
    low->add<ui::View>()->grow();
    low->add<ui::FaceButton>(ui::FaceButton::Key, "stop", "Stop", [this] { fH.cancel(); });
    note->setHidden(true);
    fH.onChanged = [this] { sync(); };
    sync();
  }
  ~HeadSheet() override {
    if (HeadFix* h = fA.headIf()) { h->onChanged = nullptr; h->cancel(); h->stopMeasure(); h->setWithout(false); }
  }
  bool key(const KeyEvent& e) override {
    if (fH.matching() && e.down) {
      if (e.key == Key::Up || e.key == Key::Right) { fH.nudge(1); return true; }
      if (e.key == Key::Down || e.key == Key::Left) { fH.nudge(-1); return true; }
      if (e.key == Key::Enter && !e.repeat) { fH.same(); return true; }
    }
    return Sheet::key(e);
  }
  void sync() {
    const HeadSet* s = fH.set();
    const bool run = fH.matching(), find = !run && (fAdding || !s);
    fPick->setText(s ? s->model.name() : "No headphones yet");
    fOn->setOn(fH.on(), false);
    fOn->setEnabled(s != nullptr);  // no headphones yet: nothing to correct, so the tick is grey
    const std::string why = !fTrouble.empty() ? fTrouble : !fH.measureTrouble().empty() ? fH.measureTrouble() : fH.why();
    if (fSay->text() != why) fSay->setText(why);
    fHere->setHidden(!s || fH.why().rfind("Only for", 0) != 0 || run);
    fRemove->setHidden(!s || find || run);
    fFind->setHidden(!find);
    fPage->setHidden(find);
    fCurve->setHidden(run);  // nothing to watch: matching is done by ear alone
    fLine->setHidden(run);
    fFeedRow->setHidden(run);
    fCross->setOn(fH.cross(), false);
    fWith->setText(fH.without() ? "Hear with" : "Hear without");
    fWith->setEnabled(fH.canCompare());
    fFeedSay->setText(fH.without() ? "Now without, as loud as with" : "");
    fIdle->setHidden(run);
    fRun->setHidden(!run);
    fMic->setHidden(!fMics);
    if (s) {
      const al::head::Lav& l = s->lav;
      int done = 0;
      for (int i = 0; i < 4; ++i) {
        const bool has = i % 2 ? l.hasSpeakers[i / 2] : l.hasPhones[i / 2];
        done += has;
        fSteps[i]->setText(std::string(i % 2 ? "Speakers" : "Headphones") + (has ? ", done" : ""));
        fSteps[i]->setEnabled(!fH.measuring());
      }
      fMicSay->setText(fH.measuring() ? "Measuring" : l.ready() ? "Measured. It counts in place of matching by ear" : done ? "Measure both headphones and speakers at one ear" : "");
      fMicClear->setEnabled(done > 0);
      fMicStop->setHidden(!fH.measuring());
    }
    if (s) {
      if (!fFeed->dragging()) fFeed->setValue((float)s->feed);
      fFeed->setEnabled(fH.cross());
      if (!fAmount->dragging()) fAmount->setValue((float)s->amount);
      fBy->setText(s->model.by.empty() ? "No published curve. Ears only" : "Curve: " + s->model.by + ". OPRA, CC BY-SA 4.0");
      fSpeak->setEnabled(s->ears.rounds > 0);
      fClear->setEnabled(s->ears.rounds > 0);
      const auto times = [](int n) { return std::to_string(n) + (n == 1 ? " round" : " rounds"); };
      fRounds->setText(!s->ears.rounds ? "Not matched yet" : times(s->ears.rounds) + ", speakers " + times(s->speakers.rounds));
    }
    if (run) {
      fWhich->setText(std::to_string(fH.step() + 1) + " of " + std::to_string(HeadFix::steps()) + ": " + hertz(al::head::kHz[fH.band()]) + (fH.onSpeakers() ? " on speakers" : " on headphones"));
      char t[96];
      std::snprintf(t, sizeof t, "Make the second noise as loud as the first. Now %+.0f dB. Arrow keys and Enter work too", fH.gain());
      fHow->setText(t);
    }
    fCurve->invalidate();
    body->relayout();
  }

 private:
  void begin(bool speakers) {
    fTrouble = fH.begin(speakers);
    sync();
  }
  void found() {
    fFoundNow = fH.search(fText->value(), kFound);
    for (int i = 0; i < kFound; ++i) {
      const bool has = i < (int)fFoundNow.size();
      fHits[(size_t)i]->setHidden(!has);
      if (has) fHits[(size_t)i]->setText(fH.catalog()[(size_t)fFoundNow[(size_t)i]].name());
    }
    body->relayout();
  }
  void take(int i) {
    if (i >= (int)fFoundNow.size()) return;
    const HeadModel m = fH.catalog()[(size_t)fFoundNow[(size_t)i]];
    fAdding = false;
    fTrouble.clear();
    fH.add(m);
    sync();
  }
  void pairs() {
    std::vector<ui::MenuItem> v;
    for (int i = 0; i < (int)fH.sets().size(); ++i) {
      ui::MenuItem m{fH.sets()[(size_t)i].model.name(), [this, i] { fAdding = false; fTrouble.clear(); fH.pick(i); sync(); }};
      m.check = true;
      m.checked = i == fH.now();
      v.push_back(std::move(m));
    }
    if (!v.empty()) v.push_back({"-"});
    v.push_back({"Add Headphones…", [this] { fH.cancel(); fAdding = true; sync(); }});
    const SkRect r = fPick->winRect();
    ui::openMenu(fA.ui(), std::move(v), {r.left(), r.bottom() + 2}, this);
  }
  AppCore& fA;
  HeadFix& fH;
  bool fAdding = false, fMics = false;
  ui::View* fMic = nullptr;
  ui::Label* fMicSay = nullptr;
  ui::FaceButton *fSteps[4] = {}, *fMicClear = nullptr, *fMicStop = nullptr;
  std::string fTrouble;
  std::vector<int> fFoundNow;
  std::vector<ui::Button*> fHits;
  ui::FaceButton *fPick = nullptr, *fHere = nullptr, *fRemove = nullptr, *fMatch = nullptr, *fSpeak = nullptr, *fClear = nullptr, *fNoCurve = nullptr;
  ui::Toggle* fOn = nullptr;
  ui::Label *fSay = nullptr, *fBy = nullptr, *fRounds = nullptr, *fWhich = nullptr, *fHow = nullptr;
  ui::View *fFind = nullptr, *fPage = nullptr, *fIdle = nullptr, *fRun = nullptr, *fLine = nullptr, *fFeedRow = nullptr;
  ui::TextField* fText = nullptr;
  ui::Slider *fAmount = nullptr, *fFeed = nullptr;
  ui::Toggle* fCross = nullptr;
  ui::Label* fFeedSay = nullptr;
  ui::FaceButton* fWith = nullptr;
  HeadCurve* fCurve = nullptr;
};
}  // namespace

void openHeadWindow(AppCore& app) {
  if (rest::Sheet* s = rest::findSheet("headphone correction")) { s->close(); return; }
  rest::Sheet* s = rest::openSheet(app, "headphone correction", std::make_unique<HeadSheet>(app));
  app.ui().placeLayer(s, {std::max(8.f, (app.ui().size().width() - kW) / 2), 96});
}

}  // namespace fn
