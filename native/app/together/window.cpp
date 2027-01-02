// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Together window (File > Work together…, or the two people in a song's tab) and its place in the app. Two
// pages: start or join, and the song's tracks with who has them. Drawn on change only.
#include <algorithm>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "frame/frame.h"
#include "rest/rest.h"
#include "rest/rest_util.h"
#include "together/together.h"
#include "tidy/window.h"

namespace fn {
namespace together {
using namespace fn::ui;
namespace {
constexpr float kWide = 500;
class Row : public View {  // right click: its menu
 public:
  std::function<void(SkPoint at)> onMenu;
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind != PointerEvent::Down || e.button != 1 || !onMenu) return false;
    const SkRect r = winRect();
    onMenu({r.left() + p.x(), r.top() + p.y()});
    return true;
  }
};
}

class TogetherWindow : public rest::Sheet {
 public:
  explicit TogetherWindow(Together& t, AppCore& a) : Sheet("Together", kWide), fT(t), fA(a) { note->colorFn = [this](const Theme& t) { return fT.trouble() ? t.warn : t.mut; }; }

  void show(bool again = false) {
    note->setText(fT.line());
    std::string state = fT.on() ? "song" : fT.copy() ? "copy" : "start";
    if (fT.busy()) state += " busy";
    if (const State* s = fT.state()) {
      for (const std::string& n : fT.people()) state += "|" + n;
      for (const std::string& id : rows()) state += "|" + id + fT.partName(id) + s->holder(id).by + std::to_string(s->asking(id).size()) + (s->holds(id) ? "m" : "") + fT.otherwise(id) + sound(id) + fT.lacking(id);
      for (const Offer& o : fT.offers()) state += "|" + o.part + fT.partName(o.part) + fT.who(o) + fT.words(o) + o.name + (o.what.sound.empty() && o.wav.empty() ? "" : "s") + (fT.listens(o) ? "l" : "");
      state += fT.free() ? "|free" : "";
      state += fT.sharedOnly() ? "|shared" : "";
      state += fT.others() ? "|others" : "";
      for (auto& x : fT.sets()) state += "|" + x.file + ":" + x.who;
      state += fT.leftOut().empty() ? "" : "|left";
      state += "|" + std::to_string(fT.unsent().size()) + (fT.plan().any() ? "new" : "") + (fT.needsNewer() ? "old" : "");
    }
    if (state == fState && !again) return;
    fState = state;
    fLater = true;  // never inside a click of a button that goes: the new page comes with the next frame
    wakeAt(window() ? window()->now() : 0);
  }
  void wake(double) override {
    if (!fLater) return;
    fLater = false;
    const View* f = window()->focused();
    bool mine = false;
    for (const View* v = f; v; v = v->parent()) mine |= v == body;
    if (mine) window()->focus(this);
    body->clearChildren();
    if (fT.on()) song();
    else start();
    relayout();
  }
  bool canFocus() const override { return true; }
  std::string describe() const override { return "Together"; }

 private:
  std::vector<std::string> rows() const {  // Song, then the tracks as they stand
    std::vector<std::string> v = {kSong};
    if (const song::Song* s = fA.arrangement() ? fA.arrangement()->song() : nullptr) for (auto& t : s->tracks) v.push_back(t.id);
    return v;
  }
  // what a row says about the sound of its track; "" = its devices play
  std::string sound(const std::string& id) const {
    if (id == kSong) return "";
    const bool gone = fT.missingHere(id);
    if (gone && !fT.finishedOf(id)) return fT.hasSound(id) ? "Plug-in missing" : "Plug-in missing, no sound yet";
    if (!fT.finishedOf(id)) return "";
    return gone && !fT.soundFits(id) ? "Sound is older" : "Finished sound";
  }
  void start() {
    body->add<Label>("One song, several people", 3, Label::Ink, 600);
    body->add<Label>("In a folder you share: Dropbox, iCloud Drive, a NAS. No account.", 1, Label::Mut);
    if (fT.copy()) {
      body->add<Label>("This is a copy of a song you share. It goes on alone", 1, Label::Mut);
      Button* b = body->add<Button>("Use this file", [this] { fT.useThisFile(); });
      b->tip = "This file is the shared song from now on";
    }
    View* r = body->add<View>();
    r->row().alignItems(1).gap(8);
    r->add<Label>("Your name", 1, Label::Lab);
    auto* name = r->add<TextField>(fT.myName(), "Name", 200);
    name->onChange = [this](const std::string& t) { fT.setName(t); };
    View* b = body->add<View>();
    b->row().wrap().gap(6);
    Together* T = &fT;
    AppCore* A = &fA;
    Button* go = b->add<Button>("Choose folder…", [this, T, A] {  // first: does the song go out cleaned up?
      openDialog(*window(), "Clean up first?", "Names, colours and order for the others. Your own layout is kept", {"Share As It Is", "Clean Up"}, [T, A](int i) {
        if (i == 1) tidy::open(*A);
        else if (i == 0) A->host().openFolderDialog([T](std::string p) { T->start(p); });
      });
    });
    go->setOn(true);
    go->tip = fA.arrangement() && fA.arrangement()->song() ? "A folder all of you have. This song gets a folder of its own in it" : "Open song first";
    go->setEnabled(!fT.busy() && fA.arrangement() && fA.arrangement()->song());
    Button* join = b->add<Button>("Join…", [this, T] { fA.host().openFolderDialog([T](std::string p) { T->join(p); }); });
    join->tip = "Pick the “… Together” folder somebody shares with you";
    join->setEnabled(!fT.busy());
  }
  void song() {
    const State& s = *fT.state();
    std::string who;
    for (const std::string& n : fT.people()) who += (who.empty() ? "" : ", ") + n;
    for (auto& x : fT.sets()) who += ", " + (x.who.empty() ? x.name : x.who);
    View* top = body->add<View>();
    top->row().alignItems(1).gap(8);
    View* t = top->add<View>();
    t->grow().shrink(1).gap(1);
    t->add<Label>(who, 3, Label::Ink, 600)->oneLine();
    const size_t n = fT.unsent().size();
    const std::string f = fT.folder();
    t->add<Label>((n ? std::to_string(n) + " not sent" : std::string("All sent")) + "  ·  " + f.substr(f.find_last_of("/\\") + 1), 1, Label::Mut)->oneLine();
    if (fT.plan().any()) {
      Button* b = top->add<Button>("Take in", [this] { fT.takeIn(); });
      b->setOn(true);
      b->shrink(0);
      b->tip = "Changes of the others. Your version stays in Time Machine";
    }
    Button* send = top->add<Button>("Send", [this] {
      if (tidy::cleanShowing(fA)) return fT.send();
      Together* T = &fT;
      AppCore* A = &fA;
      openDialog(*window(), "Send clean layout?", "My layout is showing. Others would get its names and order", {"As It Is", "Clean Layout"}, [T, A](int i) {
        if (i < 0) return;
        if (i == 1) tidy::showClean(*A);
        T->send();
      });
    });
    send->setOn(n > 0);
    send->shrink(0);
    send->setEnabled(!fT.busy() && !fT.needsNewer());
    send->tip = "Saves song and sends what is new, with finished sound";

    if (fT.needsNewer()) body->add<Label>("Update Fortuan first: somebody uses newer one here", 1, Label::Accent);  // why buttons are grey

    View* way = body->add<View>();
    way->row().alignItems(1).wrap().gap(6);
    auto mode = [&](const char* name, bool free, const char* tip) {
      Button* b = way->add<Button>(name, [this, free] { turn(free); });
      b->setOn(fT.free() == free);
      b->setEnabled(!fT.busy() && !fT.needsNewer());
      b->tip = tip;
    };
    mode("Take turns", false, "One person at a time has a track");
    mode("Send and accept", true, "Everybody changes everything and takes what they like");
    way->add<View>()->grow();
    Toggle* only = way->add<Toggle>(fT.sharedOnly(), [this](bool on) { fT.setSharedOnly(on); });
    only->tip = "Browser and menus show only what everybody has";
    way->add<Label>("Shared only", 1, Label::Lab);

    View* out = body->add<View>();
    out->row().alignItems(1).gap(6);
    Toggle* others = out->add<Toggle>(fT.others(), [this](bool on) { fT.setOthers(on); });
    others->tip = "Send also writes an Ableton Live Set, a DAWproject, sounds and notes";
    out->add<Label>("Other programs", 1, Label::Lab);
    out->add<View>()->grow();
    if (fT.others() && !fT.leftOut().empty()) {
      Button* b = out->add<Button>("What they get…", [this] { rest::showLeftOut(fA, "What Other Programs Get", fT.leftOut()); });
      b->quiet = true;
      b->tip = "What stayed behind with last Send";
    }
    for (auto& x : fT.sets()) set(x);

    if (!fT.offers().empty()) {
      body->add<Label>("Offers", 2, Label::Ink, 600);
      View* to = body;
      if (fT.offers().size() > 6) {
        auto* sv = body->add<ScrollView>();
        sv->height(180);
        to = sv->content()->add<View>();
      } else {
        to = body->add<View>();
      }
      to->gap(2);
      for (const Offer& o : fT.offers()) offer(to, o);
      body->add<Label>("Tracks", 2, Label::Ink, 600);
    }
    const std::vector<std::string> all = rows();
    View* list = body;
    if (all.size() > 11) {
      auto* sv = body->add<ScrollView>();
      sv->height(340);
      list = sv->content()->add<View>();
    } else {
      list = body->add<View>();
    }
    list->gap(2);
    for (const std::string& id : all) row(list, s, id);

    View* r = body->add<View>();
    r->row().wrap().gap(6);
    r->add<Button>("Look again", [this] { fT.look(true); });
    Button* off = r->add<Button>("Leave…", [this] {
      Together* T = &fT;
      openDialog(*window(), "Leave this song?", "Your copy stays yours. Tracks you have are free for the others", {"Cancel", "Leave"}, [T](int i) { if (i == 1) T->leave(); });
    });
    off->quiet = true;
    off->setEnabled(!fT.busy());
  }
  void set(const Together::SetRow& x) {  // a set somebody saved into the folder with another program
    View* r = body->add<View>();
    r->row().alignItems(1).gap(8).height(28);
    r->tip = x.file;
    Label* l = r->add<Label>(x.name, 2, Label::Ink, 500);
    l->typed();
    l->oneLine();
    l->shrink(1);
    if (x.who.empty()) {
      r->add<Label>("Whose set is this?", 1, Label::Mut)->oneLine();
      auto* name = r->add<TextField>("", "Name", 130);
      name->onEnter = [this, f = x.file](const std::string& t) { if (!t.empty()) fT.nameSet(f, t); };
    } else r->add<Label>(x.who, 1, Label::Mut)->oneLine();
    r->add<View>()->grow();
    Button* b = r->add<Button>("Open Set", [this, f = x.file] { fT.openSet(f); });
    b->shrink(0);
    b->tip = "As a song of its own. The set is not changed";
  }
  void turn(bool free) {
    if (fT.free() == free) return;
    if (free) return fT.setMode(true);
    Together* T = &fT;
    openDialog(*window(), "Take turns again?", "Each track has one holder then. Versions that differ wait as offers", {"Cancel", "Take turns"}, [T](int i) { if (i == 1) T->setMode(false); });
  }
  void offer(View* list, const Offer& o) {
    View* r = list->add<View>();
    r->row().alignItems(1).gap(6).height(26);
    dot(r, o.part);
    View* t = r->add<View>();
    t->row().alignItems(1).grow().shrink(1).gap(8);
    t->add<Label>(o.name.empty() ? fT.partName(o.part) : o.name, 2, Label::Ink, 500)->typed().oneLine();
    const std::string w = fT.words(o);
    t->add<Label>(fT.who(o) + (w.empty() ? "" : ": " + w), 1, Label::Mut)->oneLine();
    auto button = [&](const char* name, std::function<void()> f, const char* tip) {
      Button* b = r->add<Button>(name, std::move(f));
      b->shrink(0);
      b->setEnabled(!fT.busy());
      b->tip = tip;
      return b;
    };
    if (!o.gone && o.part != kSong) {
      const bool on = fT.listens(o);
      const bool silent = o.what.sound.empty() && o.wav.empty();
      Button* b = button(on ? "Stop" : "Listen", [this, o] { fT.listen(o); }, silent ? "It came without a finished sound" : "Heard in place of yours until Stop. Changes nothing");
      b->setOn(on);
      if (silent) b->setEnabled(false);
    }
    button("Take it", [this, o] { fT.takeOffer(o); }, o.gone ? "Deletes it here too. Time Machine keeps it" : "Yours stays in Time Machine");
    button("Leave it", [this, o] { fT.leaveOffer(o); }, "Yours stays. You are not asked again");
  }
  void dot(View* r, const std::string& id) {
    SkColor col = 0;
    if (const song::Song* S = fA.arrangement()->song()) if (const int i = S->trackIndex(id); i >= 0) col = S->tracks[(size_t)i].color;
    auto* d = r->add<rest::Paint>([col](SkCanvas* c, const SkRect& b, const Ctx& x) {
      SkPaint p;
      p.setAntiAlias(true);
      p.setColor(col ? x.th.clipCol(col) : x.th.mut);
      c->drawRRect(SkRRect::MakeRectXY(b, 3, 3), p);
    }, 12.f);
    d->width(12);
    d->shrink(0);
  }
  void row(View* list, const State& s, const std::string& id) {
    const Holder h = s.holder(id);
    const bool mine = !s.locked(id);
    Row* r = list->add<Row>();
    r->row().alignItems(1).gap(8).height(26);
    r->onMenu = [this, id](SkPoint at) {
      const bool on = fT.playsFinished(id);
      if (!on && !fT.canPlayFinished(id)) return;
      ui::MenuItem m{"Play finished sound", [this, id, on] { fT.playFinished(id, !on); }};
      m.sub = "Saves CPU. An edit plays it live again";
      m.check = true;
      m.checked = on;
      openMenu(*window(), {m}, at, this);
    };
    dot(r, id);
    View* t = r->add<View>();
    t->row().alignItems(1).grow().shrink(1).gap(8);
    t->add<Label>(fT.partName(id), 2, Label::Ink, 500)->typed().oneLine();
    if (id == kSong) t->add<Label>("tempo, sections, master", 1, Label::Mut)->oneLine();
    if (const std::string x = sound(id); !x.empty()) {
      Label* l = t->add<Label>(x, 1, Label::Mut);
      l->oneLine();
      if (x[0] != 'F') l->colorFn = [](const Theme& t) { return t.warn; };  // not as the track is meant to sound
    }
    if (const std::string x = fT.lacking(id); !x.empty()) {
      t->add<Label>(x, 1, Label::Mut)->oneLine();
      r->tip = "Heard there as its finished sound";
    }
    std::vector<std::string> askers;
    bool asked = false;
    for (const std::string& p : s.asking(id)) if (s.isMe(p)) asked = true; else askers.push_back(s.nameOf(p));
    auto button = [&](const char* name, std::function<void()> f, const char* tip) {
      Button* b = r->add<Button>(name, std::move(f));
      b->shrink(0);
      b->setEnabled(!fT.needsNewer());
      b->tip = tip;
      return b;
    };
    auto holder = [&](const std::string& n, Label::Role ink) { Label* l = r->add<Label>(n, 1, ink); l->oneLine(); l->shrink(0); };
    if (fT.free()) {
      const std::string x = fT.otherwise(id);
      if (!x.empty()) holder(x, Label::Mut);
    } else if (mine && !askers.empty()) {
      holder(askers[0] + " asks", Label::Accent);
      button("Give", [this, id, to = askers[0]] { fT.give(id, person(to)); }, "This person can change it then, and you can't");
      button("Not now", [this, id] { fT.notNow(id); }, "Keep it");
    } else if (mine) {
      holder("You", Label::Mut);
      Button* b = button("Give…", nullptr, "Somebody else can change it then, and you can't");
      b->onClick = [this, b, id] {
        std::vector<ui::MenuItem> m;
        const std::vector<std::string> P = fT.people();
        for (size_t i = 1; i < P.size(); ++i) m.push_back({P[i], [this, id, to = P[i]] { fT.give(id, person(to)); }});
        ui::MenuItem any{"Anyone", [this, id] { fT.give(id, ""); }};
        any.sub = "Free for whoever takes it first";
        m.push_back(any);
        const SkRect w = b->winRect();
        openMenu(*window(), std::move(m), {w.left(), w.bottom() + 2}, this);
      };
    } else if (h.gone) {
      holder("Deleted", Label::Mut);
    } else if (h.by.empty()) {
      holder("Free", Label::Mut);
      button("Take", [this, id] { fT.take(id); }, "Only you can change it then");
    } else {
      holder(s.nameOf(h.by), Label::Mut);
      if (!asked) button("Ask", [this, id] { fT.ask(id); }, "Shown to this person at their next look");
      else {
        Button* b = button("Asked", nullptr, "No answer yet");
        b->onClick = [this, b, id] {
          ui::MenuItem any{"Take anyway", [this, id] { fT.seize(id); }};
          any.sub = "When nobody can answer";
          const SkRect w = b->winRect();
          openMenu(*window(), {any}, {w.left(), w.bottom() + 2}, this);
        };
      }
    }
  }
  std::string person(const std::string& name) const {
    for (auto& [id, p] : fT.state()->people) if (p.name == name) return id;
    return "";
  }

  Together& fT;
  AppCore& fA;
  std::string fState;
  bool fLater = false;
};

void Together::open() {
  if (rest::Sheet* s = rest::findSheet("together")) { s->close(); return; }
  if (!fBusy) fSaid.clear();
  onSameName = [this](const std::string& name) {
    openDialog(fA.fUi, name + " is here already. Is that you?", "Your other computer, for example", {"Other name", "Yes"}, [this](int i) {
      if (i == 1) join(sameFolder(), true);
      else if (i == 0) { fSaid = "Type another name, then join again"; changed(); }
    });
  };
  auto w = std::make_unique<TogetherWindow>(*this, fA);
  TogetherWindow* W = w.get();
  rest::openSheet(fA, "together", std::move(w));
  W->show(true);
  if (on()) look(true);
}

void Together::changed() {
  fA.showTabs();
  if (auto* w = static_cast<TogetherWindow*>(rest::findSheet("together"))) w->show();
}

}  // namespace together

void AppCore::wireTogether() {
#ifndef __EMSCRIPTEN__  // the browser build has no folders of its own
  fTogether = std::make_unique<together::Together>(*this);
  auto C = [&](const char* id, const char* title, const char* kw, std::function<void()> run) {
    frame::CommandDef d;
    d.id = id; d.title = title; d.group = "File"; d.keywords = kw; d.run = std::move(run);
    fFrame->cmds.add(std::move(d));
  };
  auto track = [this]() -> std::string {  // the selected one, of a song that is shared
    const song::Song* s = fNoSong ? nullptr : fArr->song();
    if (!fTogether->on()) { fTogether->open(); return ""; }
    if (s && fArr->selTrack >= 0 && fArr->selTrack < (int)s->tracks.size()) return s->tracks[(size_t)fArr->selTrack].id;
    fUi.notify("Select a track first", 0);
    return "";
  };
  auto everybody = [this] {  // send and accept: no turns
    if (fTogether->free()) fUi.notify("Everybody can change this track", 0);
    return fTogether->free();
  };
  C("together.open", "Work together…", "share song people band friends collaborate folder dropbox icloud nas turns", [this] { fTogether->open(); });
  C("together.send", "Send changes", "work together share upload", [this] { fTogether->send(); });
  C("together.ask", "Ask for track", "work together turn", [this, track, everybody] {
    const std::string t = track();
    if (t.empty() || everybody()) return;
    if (fTogether->holderIsOther(t)) fTogether->ask(t);
    else fUi.notify("Nobody else has this track", 0);
  });
  C("together.give", "Give track to anyone", "work together turn free", [this, track, everybody] {
    const std::string t = track();
    if (t.empty() || everybody()) return;
    if (fTogether->state()->holds(t)) fTogether->give(t, "");
    else fUi.notify(fTogether->refusal(t).empty() ? "Send this track first" : fTogether->refusal(t), 0);
  });
  C("together.take", "Take free track", "work together turn", [this, track, everybody] {
    const std::string t = track();
    if (t.empty() || everybody()) return;
    const together::Holder h = fTogether->state()->holder(t);
    if (h.by.empty() && !h.gone && fTogether->state()->locked(t)) fTogether->take(t);
    else fUi.notify(fTogether->holderIsOther(t) ? fTogether->refusal(t) : "You have this track", 0);
  });
#endif
}
void AppCore::dropTogether() { fTogether.reset(); }
void AppCore::togetherPump() { if (fTogether) fTogether->pump(); }
void AppCore::togetherTouched() { if (fTogether) fTogether->touched(); }
void AppCore::togetherShown(bool front) { if (fTogether) fTogether->shown(front); }
void AppCore::togetherSettled() { if (fTogether) fTogether->settled(); }
void AppCore::togetherPlugs() { if (fTogether) fTogether->plugsChanged(); }
void AppCore::togetherSaved(const song::Song& s) { if (fTogether) fTogether->saved(s); }
void AppCore::togetherSong() { if (fTogether) fTogether->songShown(); }
bool AppCore::togetherHolds(std::function<void()> then) { return fTogether && fTogether->holds(std::move(then)); }

}  // namespace fn
