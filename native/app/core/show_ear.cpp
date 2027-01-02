// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the microphone that listens along, and its window (core/show_ear.h; docs/native-ui/listening-mic.md).
#include "core/show_ear.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#include "arrange/arrange.h"
#include "arrange/draw_util.h"
#include "core/app_core.h"
#include "core/sound_page.h"
#include "core/ui/face_button.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "frame/settings.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkRRect.h"
#include "rest/rest_util.h"
#include "song/engine.h"

namespace fn {
using frame::Json;
using ui::fillP;
using ui::textAt;
using ui::textW;
using ui::withAlpha;
namespace {
constexpr float kW = 560;
std::string file(AppCore& a) { return a.host().settingsDir() + "/showcheck.json"; }
std::string db(double v) { char t[24]; std::snprintf(t, sizeof t, "%.0f dB", std::fabs(v)); return t; }
std::string clockNow(const char* f) {
  const std::time_t t = std::time(nullptr);
  std::tm q{};
#ifdef _WIN32
  localtime_s(&q, &t);
#else
  localtime_r(&t, &q);
#endif
  char s[40];
  std::strftime(s, sizeof s, f, &q);
  return s;
}
bool yes(const Json& j, const char* k) { const Json* q = j.find(k); return q && q->boolean(); }
}  // namespace

ShowEar::ShowEar(AppCore& app) : fA(app) {
  std::string text;
  if (frame::readFile(file(fA), &text)) {
    const Json j = Json::parse(text);
    if (const Json* c = j.find("check"); c && c->a.size() == (size_t)kBands) fCheck = c->dump(), fWhen = j.get("when");
  }
  frame::CommandDef d;
  d.id = "live.listenAlong";
  d.title = "Listening microphone";
  d.group = "Live";
  d.keywords = "show soundcheck watch warn room crowd speakers change level treble bass live engineer mic";
  d.run = [this] { openShowEar(fA); };
  app.frame().cmds.add(std::move(d));
}
ShowEar::~ShowEar() = default;

ShowEar::Said ShowEar::words(const std::string& id, double v) {
  const bool up = v > 0;
  const std::string n = db(v);
  if (id == "level") return {"", up ? "Everything is " + n + " louder than at soundcheck" : "Everything is " + n + " quieter than at soundcheck", up ? "Turn output down, or look who turned it up" : "Look at amplifier and output level. A hot speaker gets quieter, too"};
  if (id == "bass") return {"", up ? "Bass is " + n + " stronger than at soundcheck" : "Bass is " + n + " weaker than at soundcheck", up ? "Cut a little below 150 Hz, or move a subwoofer away from walls" : "Check that every subwoofer and woofer plays"};
  if (id == "lowmid") return {"", up ? "Lower middle is " + n + " stronger: it can sound muddy" : "Lower middle is " + n + " weaker: it can sound thin", up ? "Cut a little between 200 and 500 Hz" : "Check that every speaker plays"};
  if (id == "mid") return {"", up ? "Middle is " + n + " stronger: it can sound harsh" : "Middle is " + n + " weaker: voices can sink in", up ? "Cut a little between 600 Hz and 2.5 kHz" : "Turn the low end down a little before you lift voices"};
  return {"", up ? "Treble is " + n + " stronger than at soundcheck" : "Treble is " + n + " weaker than at soundcheck", up ? "Cut a little above 3 kHz" : "People and warm air swallow treble. If only one side is dull, check its tweeter"};
}

void ShowEar::start() {
  const auto& p = fA.frame().prefs;
  const std::string in = p.text("audio.input");
  std::string l = "{\"cmd\":\"showwatch\",\"on\":true,\"ch\":" + std::to_string(std::max(0, std::atoi(p.text("audio.inputChannels").c_str()) - 1));
  if (!in.empty()) l += ",\"uid\":" + Json(in).dump();
  if (!fCheck.empty()) l += ",\"check\":" + Json(fCheck).dump();
  fA.arrangement()->engine().send(l + "}", [this](const std::string& a) {
    bool ok = false;
    const Json j = Json::parse(a, &ok);
    if (!fOn || (ok && yes(j, "ok"))) return;
    fOn = false;
    fError = ok ? j.get("error", "the engine did not answer") : std::string("the engine did not answer");
    if (onChanged) onChanged();
  });
}
void ShowEar::setOn(bool on) {
  if (on == fOn) return;
  fError.clear();
  fState.clear();
  fBands.clear();
  fNow.clear();
  fWaits = fMoved = fCompares = false;
  fPeak = -120;
  if (on && fA.arrangement()->engine().microphone(true) < 0) fError = "this computer does not let Fortuan use the microphone";
  else {
    fOn = on;
    if (on) start(); else fA.arrangement()->engine().send("{\"cmd\":\"showwatch\",\"on\":false}", nullptr);
  }
  if (onChanged) onChanged();
}
void ShowEar::soundcheck() {
  if (!fOn) return;
  fWaits = true;
  fA.arrangement()->engine().send("{\"cmd\":\"showwatch\",\"action\":\"check\"}", nullptr);
  if (onChanged) onChanged();
}
void ShowEar::samePlace() {
  fMoved = false;
  fA.arrangement()->engine().send("{\"cmd\":\"showwatch\",\"action\":\"same\"}", nullptr);
  if (onChanged) onChanged();
}

std::string ShowEar::state() const {
  if (!fError.empty()) return "Does not listen: " + fError;
  if (!fOn) return "Off";
  if (fState == "resting") return "Waits until measuring is done";
  if (fState == "silent" || fState.empty()) return fWaits ? "Play music at show level for soundcheck" : "Waits for music";
  if (fState == "finding") return "Finding the music in what it hears";
  if (fState == "unsure") return "Hears mostly something else. It says nothing until it is sure";
  if (fMoved) return "Sound arrives at another time: microphone or speaker was moved";
  if (fWaits) return "Listening for soundcheck";
  if (fCheck.empty()) return "Hears the speakers. Take a soundcheck to compare with";
  return fNow.empty() ? "As at soundcheck" : "Differs from soundcheck";
}

void ShowEar::event(const Json& j) {
  if (!fOn) return;
  fState = j.get("state");
  if (fState == "gone") { fOn = false; fError = j.get("error"); fBands.clear(); fNow.clear(); fA.ui().notify("Listening microphone stopped: " + fError, 1); if (onChanged) onChanged(); return; }
  fPeak = j.getNum("peak", -120);
  fShare = j.getNum("share");
  fMoved = yes(j, "moved");
  fWaits = yes(j, "waits");
  fCompares = yes(j, "compares");
  fLevel = j.getNum("level");
  fBands.clear();
  if (const Json* b = j.find("bands"); b && fCompares) for (const Json& q : b->a) fBands.push_back({q.num(), q.type == Json::Num});
  fNow.clear();
  if (const Json* w = j.find("warnings")) for (const Json& q : w->a) fNow.push_back(words(q.get("id"), q.getNum("db")));
  if (const Json* w = j.find("fresh")) for (const Json& q : w->a) {
    Said s = words(q.get("id"), q.getNum("db"));
    s.when = clockNow("%H:%M");
    fA.ui().notify(s.what + ". " + s.tip, 0);
    fSaid.insert(fSaid.begin(), std::move(s));
    if (fSaid.size() > 100) fSaid.pop_back();
  }
  if (const Json* c = j.find("check"); c && c->a.size() == (size_t)kBands) {
    fCheck = c->dump();
    fWhen = clockNow("%d.%m. %H:%M");
    Json k = Json::object();
    k.set("when", fWhen).set("check", *c);
    frame::writeFileAtomic(file(fA), k.dump());
    fSaid.insert(fSaid.begin(), {clockNow("%H:%M"), "Soundcheck taken", ""});
  }
  else if (const Json* m = j.find("more"); m && m->a.size() == (size_t)kBands) {  // a later song had pitches the soundcheck's did not
    fCheck = m->dump();
    Json k = Json::object();
    k.set("when", fWhen).set("check", *m);
    frame::writeFileAtomic(file(fA), k.dump());
  }
  if (onChanged) onChanged();
}

// ---------------------------------------------------------------------------------------------------------------- the window
namespace {
// each third of an octave against the soundcheck: a bar up or down from the line; what it is not sure of stays empty
class BandsView : public ui::View {
 public:
  explicit BandsView(ShowEar& e) : fE(e) { height(150); }
  std::string describe() const override { return "difference from soundcheck"; }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const ui::Theme& t = x.th;
    const SkRect b = bounds();
    const float r = ui::ctlCorner(3);
    c->drawRRect(SkRRect::MakeRectXY(b, r, r), fillP(t.display));
    const SkRect g = SkRect::MakeLTRB(b.left() + 34, b.top() + 8, b.right() - 8, b.bottom() - 20);
    const auto Y = [&](double v) { return g.centerY() - (float)std::clamp(v, -12.0, 12.0) * g.height() / 24; };
    c->drawRect(SkRect::MakeLTRB(g.left(), Y(4), g.right(), Y(-4)), fillP(withAlpha(t.ink, 0.04f)));  // within this nothing is said
    for (int v : {12, 6, 0, -6, -12}) {
      c->drawRect(SkRect::MakeXYWH(g.left(), std::round(Y(v)), g.width(), 1), fillP(withAlpha(t.ink, v ? 0.07f : 0.25f)));
      const std::string w = (v > 0 ? "+" : "") + std::to_string(v);
      textAt(c, x, w, g.left() - 5 - textW(x, w, 10), Y(v) + 3.5f, 10, t.mut);
    }
    const float w = g.width() / ShowEar::kBands;
    for (int i = 0; i < ShowEar::kBands; ++i) {
      const float px = g.left() + w * (float)i;
      if (i % 3 == 0) {
        const int hz = 62 << (i / 3);
        const std::string n = hz < 1000 ? std::to_string(i ? 125 * (1 << (i / 3 - 1)) : 63) : std::to_string(hz / 992) + "k";
        textAt(c, x, n, px + w / 2 - textW(x, n, 10) / 2, b.bottom() - 6, 10, t.mut);
      }
      if (i >= (int)fE.bands().size() || !fE.bands()[(size_t)i].sure) continue;
      const double v = fE.bands()[(size_t)i].db;
      c->drawRect(SkRect::MakeLTRB(px + 2, std::min(Y(v), Y(0)), px + w - 2, std::max(Y(v), Y(0)) + 1), fillP(std::fabs(v) > 4 ? t.warn : t.ok));
    }
    if (fE.bands().empty()) {
      const std::string w2 = !fE.on() ? "Switch on and play music" : fE.hasCheck() ? "Compares once it is sure what it hears" : "Play music at show level, then take a soundcheck";
      textAt(c, x, w2, g.centerX() - textW(x, w2, 12) / 2, g.top() + 22, 12, t.lab);
    }
  }

 private:
  ShowEar& fE;
};
class MicLevel : public ui::View {
 public:
  explicit MicLevel(ShowEar& e) : fE(e) { width(70).height(6); tip = "Microphone level"; }
  std::string describe() const override { return "microphone level"; }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const float v = std::clamp(((float)fE.peak() + 60) / 60, 0.f, 1.f);
    c->drawRect(bounds(), fillP(x.th.well));
    c->drawRect(SkRect::MakeXYWH(bounds().left(), bounds().top(), bounds().width() * v, bounds().height()), fillP(fE.peak() > -1 ? x.th.over : x.th.ok));
  }

 private:
  ShowEar& fE;
};

class EarSheet : public rest::Sheet {
 public:
  explicit EarSheet(AppCore& a) : Sheet("Listening microphone", kW), fA(a), fE(a.ear()) {
    body->gap(10);
    note->setHidden(true);
    const auto row = [](ui::View* in) { ui::View* v = in->add<ui::View>(); v->row().alignItems(1).gap(10); return v; };
    ui::View* top = row(body);
    fOn = top->add<ui::FaceButton>(ui::FaceButton::Switch, "", "Listen along", [this] { fE.setOn(!fE.on()); });
    fOn->tip = "Only watches and warns. It never changes your sound";
    fMic = top->add<MicLevel>(fE);
    fState = top->add<ui::Label>("", 2, ui::Label::Lab);
    fState->lines(2).grow().shrink(1);
    fBars = body->add<BandsView>(fE);
    ui::View* mid = row(body);
    fCheck = mid->add<ui::FaceButton>(ui::FaceButton::Main, "", "Take soundcheck", [this] { fE.soundcheck(); });
    fCheck->tip = "How it sounds now is how it should stay. Takes about 10 seconds of music";
    fSame = mid->add<ui::FaceButton>(ui::FaceButton::Key, "", "It did not move", [this] { fE.samePlace(); });
    fSame->tip = "Goes on comparing with the same soundcheck";
    fWhen = mid->add<ui::Label>("", 1, ui::Label::Mut);
    fWhen->oneLine().grow().shrink(1);
    fList = body->add<ui::View>();
    fList->gap(6);
    for (auto& l : fLines) { l = fList->add<ui::Label>("", 1, ui::Label::Lab); l->lines(2); }
    fE.onChanged = [this] { sync(); };
    sync();
  }
  ~EarSheet() override { if (ShowEar* e = fA.earIf()) e->onChanged = nullptr; }  // it goes on listening
  void sync() {
    const auto set = [](ui::Label* l, const std::string& s) { if (l->text() != s) l->setText(s); };
    fOn->setOn(fE.on());
    set(fState, fE.state());
    fCheck->setEnabled(fE.on() && !fE.waits());
    fSame->setHidden(!fE.moved());
    set(fWhen, fE.hasCheck() ? "Soundcheck of " + fE.checkedAt() : "No soundcheck yet");
    for (size_t i = 0; i < 6; ++i) {
      const bool is = i < fE.said().size();
      fLines[i]->setHidden(!is);
      if (is) { const auto& s = fE.said()[i]; set(fLines[i], s.when + "  " + s.what + (s.tip.empty() ? "" : ". " + s.tip)); }
    }
    fBars->invalidate();
    fMic->invalidate();
    body->relayout();
  }

 private:
  AppCore& fA;
  ShowEar& fE;
  ui::FaceButton *fOn = nullptr, *fCheck = nullptr, *fSame = nullptr;
  ui::Label *fState = nullptr, *fWhen = nullptr, *fLines[6] = {};
  ui::View *fList = nullptr;
  MicLevel* fMic = nullptr;
  BandsView* fBars = nullptr;
};
}  // namespace

void openShowEar(AppCore& app) {
  if (rest::Sheet* s = rest::findSheet("listening microphone")) { s->close(); return; }
  rest::Sheet* s = rest::openSheet(app, "listening microphone", std::make_unique<EarSheet>(app));
  app.ui().placeLayer(s, {std::max(8.f, (app.ui().size().width() - kW) / 2), 96});
}
}  // namespace fn
