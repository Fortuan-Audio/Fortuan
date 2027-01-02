// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the window "Keep dials" (Ilja's pick VR3 DN4 ST5 MV3, 28 Dec 2026): which dials of the instrument go on turning
// after the freeze, in how many steps each (a row of dots; drag it), other versions of the sound, and how large the copy gets.
#include <algorithm>
#include <cmath>
#include <set>

#include "arrange/arrange.h"
#include "copies/copies.h"
#include "copies/dots.h"
#include "core/app_core.h"
#include "core/ui/face_button.h"
#include "devices/plug_face.h"
#include "devices/song_link.h"
#include "frame/frame.h"
#include "rest/rest_util.h"
#include "song/song.h"

namespace fn::copies {
using fm::Value;
using rest::Sheet;
using ui::Ctx;
using ui::Label;
using ui::View;

namespace {
constexpr const char* kId = "keep-dials";

// what the copy is for, and the closeness that suits it (★). Fortuan picks one by the track; any can be chosen
struct For { const char *name, *does; int detail; };  // detail -1: only the notes of this song
constexpr For kFor[] = {{"This song", "Records only notes this song plays. Smallest and quickest.", -1},
                        {"Instrument", "Play it on any key. Suits most sounds.", kStandard},
                        {"Live", "For stage: more strengths of touch, so it follows your hands closer.", 2},
                        {"Sending", "For someone without this plug-in: whole keyboard, smallest to send.", 0}};
constexpr int kForCount = 4;

class KeepSheet : public Sheet {
 public:
  KeepSheet(AppCore& app, int ti) : Sheet("Freeze and keep dials", 500), fA(app) {
    song::Song& S = *rest::songOf(app);
    fAll = dialsOf(S, ti);
    fP = planFor(S, ti, app.frame().prefs.text("copies.size") == "full", !hasNotes(S, ti));
    if (!fP.plug.empty() && dev::plugSettings) {
      if (const dev::PlugFace* f = dev::plugFace(fP.plug)) fFirstAt = f->v;
      dev::plugSettings(fP.plug, [this, alive = fAlive](std::string st) { if (*alive) fFirst = std::move(st); });
    }
    body->gap(8);
    body->add<Label>(fP.name + " is recorded, then needs almost no computer power. Clips and effects stay as they are.", 2, Label::Mut);
    View* k = body->add<View>();
    k->row().alignItems(1).gap(6);
    k->add<Label>("Kind", 2, Label::Ink, 600)->oneLine();
    fStill = k->add<ui::FaceButton>(ui::FaceButton::Choice, "", "Snapshot", [this] { kind(true); });
    fStill->tip = "Simple: samples only, plays back as recorded. Smallest";
    fMoves = k->add<ui::FaceButton>(ui::FaceButton::Choice, "", "Dynamic Multisample", [this] { kind(false); });
    fMoves->tip = "Advanced: recorded in steps, up to eight dials still turn";
    fRows = body->add<View>();
    fRows->gap(4);
    fVers = body->add<View>();
    fVers->row().alignItems(1).gap(6);
    View* n = body->add<View>();
    n->row().alignItems(1).gap(6);
    n->add<Label>("For", 2, Label::Ink, 600)->oneLine();
    for (int i = 0; i < kForCount; ++i) {
      fFor[i] = n->add<ui::FaceButton>(ui::FaceButton::Choice, "", kFor[i].name, [this, i] { purpose(i); });
      fFor[i]->tip = kFor[i].does;
    }
    fClose = body->add<View>();
    fClose->row().alignItems(1).gap(6);
    fDoes = body->add<Label>("", 2, Label::Mut);
    View* q = body->add<View>();
    q->row().alignItems(1).gap(6);
    fSmall = q->add<ui::FaceButton>(ui::FaceButton::Choice, "", "Small", [this] { fP.full = false; show(); });
    fSmall->tip = "Keeps the sound of each dial's ends and works out what is between";
    fFull = q->add<ui::FaceButton>(ui::FaceButton::Choice, "", "Full", [this] { fP.full = true; show(); });
    fFull->tip = "Keeps the sound of every step. A little closer when several dials are turned";
    q->add<View>()->grow();
    fSize = q->add<Label>("", 2, Label::Ink, 600);
    fSize->oneLine();
    fEveryRow = body->add<View>();
    fEveryRow->row().alignItems(1).gap(6);
    fEvery = fEveryRow->add<ui::FaceButton>(ui::FaceButton::Choice, "", "Every plug-in track", [this] { fEach = !fEach; show(); });
    fEvery->tip = "Records each plug-in track, one after other, with same kind and closeness";
    View* act = body->add<View>();
    act->row().alignItems(1).gap(8);
    fSay = act->add<Label>("", 1, Label::Mut);
    fSay->oneLine().grow().shrink(1);
    fGo = act->add<ui::FaceButton>(ui::FaceButton::Main, "", "Record copy", [this] { go(); });
    if (!fP.plug.empty()) {
      View* u = body->add<View>();
      u->row().alignItems(1).gap(6);
      fNow = u->add<ui::FaceButton>(ui::FaceButton::Choice, "", "Freeze track", [this] { fP.spare = false; show(); });
      fNow->tip = "Track plays copy from now on";
      fRest = u->add<ui::FaceButton>(ui::FaceButton::Choice, "", "Only where " + fP.name + " is missing", [this] { fP.spare = true; show(); });
      fRest->tip = "The copy goes along with the song and plays on a computer without this plug-in";
    body->add<Label>("Before sharing song, check plug-in licence allows recordings.", 2, Label::Mut);
    }
    fPurpose = fP.whole ? 1 : 0;  // notes there: this song; an empty track: an instrument
    show();
  }
  ~KeepSheet() override { *fAlive = false; }
  std::string describe() const override { return "Keep dials window"; }

 private:
  void kind(bool still) {
    if (still == fOnly) return;
    fOnly = still;
    if (still) { fAsideD = std::move(fP.dials); fAsideV = std::move(fP.versions); fP.dials.clear(); fP.versions.clear(); }
    else { fP.dials = std::move(fAsideD); fP.versions = std::move(fAsideV); }
    show();
  }
  void show() {
    fStill->setOn(fOnly);
    fMoves->setOn(!fOnly);
    fStill->setEnabled(!fWork);
    fMoves->setEnabled(!fWork);
    fRows->setHidden(fOnly);
    fVers->setHidden(fOnly);
    fSmall->setHidden(fOnly);
    fFull->setHidden(fOnly);
    fRows->clearChildren();
    for (size_t i = 0; i < fP.dials.size(); ++i) {
      const Dial& d = fP.dials[i];
      View* r = fRows->add<View>();
      r->row().alignItems(1).gap(8);
      auto* b = r->add<ui::FaceButton>(ui::FaceButton::Drop, "", d.d.label, [this, i] { pick(i); });
      b->width(170);
      b->tip = "Another dial";
      b->setEnabled(!fWork);
      auto* dots = r->add<Dots>(d, [this, i](int n) { fP.dials[i].steps = n; size(); });
      dots->setEnabled(!fWork);
      r->add<View>()->grow();
      auto* x = r->add<ui::Button>("Remove", [this, i] { fP.dials.erase(fP.dials.begin() + (long)i); show(); });
      x->setEnabled(!fWork && fP.dials.size() + fP.versions.size() > 1);
    }
    if (fP.dials.size() < kDials && fAll.size() > fP.dials.size()) {
      auto* b = fRows->add<ui::Button>("Add dial…", [this] { pick(fP.dials.size()); });
      b->tip = "Up to eight";
      b->setEnabled(!fWork);
      fMore = b;
    } else fMore = nullptr;
    fVers->clearChildren();
    fVers->add<Label>("Versions", 2, Label::Ink, 600)->oneLine();
    for (size_t i = 0; i < fP.versions.size(); ++i) {
      auto* b = fVers->add<ui::Button>(fP.versions[i].name + "  ×", [this, i] { fP.versions.erase(fP.versions.begin() + (long)i); show(); });
      b->tip = "Take it out";
      b->setEnabled(!fWork);
    }
    if ((int)fP.versions.size() < kVersions) {
      auto* b = fVers->add<ui::Button>("Add sound as it is now", [this] { version(); });
      b->tip = "Set the instrument differently first. Each version gets a dial that blends it in";
      b->setEnabled(!fWork);
    }
    song::Song* S = rest::songOf(fA);
    for (int i = 0; i < kForCount; ++i) {
      fFor[i]->setOn(fPurpose == i);
      fFor[i]->setEnabled(!fWork && (i > 0 || (S && hasNotes(*S, S->trackIndex(fP.track)))));
    }
    const Detail& t = kDetails[fP.detail];
    fDoes->setText(std::string(kFor[fPurpose].does) + (!fP.whole ? "" : std::string(" ") + t.name + ": " + (t.every == 1 ? "every key" : "every " + std::to_string(t.every) + " keys") + ", " + std::to_string(t.touches) + " strengths of touch."));
    fClose->clearChildren();
    for (int i = 0; fP.whole && i < kDetailCount; ++i) {  // how closely, each with what it costs
      Plan q = fP;
      q.detail = i;
      q.notes = S ? notesOf(*S, S->trackIndex(fP.track), true, i) : fP.notes;
      auto* b = fClose->add<ui::FaceButton>(ui::FaceButton::Choice, "", std::string(i == kFor[fPurpose].detail ? "★ " : "") + kDetails[i].name + " · " + sizeText(sizeOf(q).bytes), [this, i] { fP.detail = i; keys(true); });
      b->tip = (i == kFor[fPurpose].detail ? "Recommended. " : "") + std::string(i == 3 ? "Every key" : "Every " + std::to_string(kDetails[i].every) + " keys") + ", " + std::to_string(kDetails[i].touches) + " strengths of touch";
      b->setOn(fP.detail == i);
      b->setEnabled(!fWork);
    }
    fSmall->setOn(!fP.full);
    fFull->setOn(fP.full);
    fSmall->setEnabled(!fWork);
    fFull->setEnabled(!fWork);
    for (ui::FaceButton* b : {fNow, fRest}) if (b) { b->setOn((b == fRest) == fP.spare); b->setEnabled(!fWork); }
    fEveryRow->setHidden(others().empty());
    fEvery->setOn(fEach);
    fEvery->setEnabled(!fWork);
    fGo->setText(fWork ? "Stop" : "Record copy");
    size();
    relayout();
  }
  void purpose(int i) {
    fPurpose = i;
    if (kFor[i].detail >= 0) fP.detail = kFor[i].detail;
    keys(kFor[i].detail >= 0);
  }
  void keys(bool whole) {
    song::Song* S = rest::songOf(fA);
    if (!S) return;
    fP.whole = whole;
    fP.notes = notesOf(*S, S->trackIndex(fP.track), whole, fP.detail);
    show();
  }
  // the other plug-in tracks, and what each would record: the same kind, purpose and closeness as here
  std::vector<int> others() const {
    song::Song* S = rest::songOf(fA);
    std::vector<int> v;
    if (S) for (int i : plugTracks(*S)) if (S->tracks[(size_t)i].id != fP.track) v.push_back(i);
    return v;
  }
  std::vector<Plan> plans() const {
    std::vector<Plan> v{fP};
    song::Song* S = rest::songOf(fA);
    if (!S || !fEach) return v;
    for (int i : others()) {
      Plan p = planFor(*S, i, fP.full, fP.whole || !hasNotes(*S, i));
      p.detail = fP.detail;
      if (p.whole) p.notes = notesOf(*S, i, true, p.detail);
      if (fOnly) p.dials.clear();
      p.spare = fP.spare;
      v.push_back(std::move(p));
    }
    return v;
  }
  void size() {
    const Size s = sizeOf(fP);
    double bytes = s.bytes;
    const std::vector<Plan> all = plans();
    for (size_t i = 1; i < all.size(); ++i) bytes += sizeOf(all[i]).bytes;
    fSize->setText("About " + sizeText(bytes) + (all.size() > 1 ? " for " + std::to_string(all.size()) + " tracks" : ""));
    if (!fWork) fSay->setText(std::to_string(s.runs) + " recordings of " + std::to_string(fP.notes.size()) + (fP.notes.size() == 1 ? " note" : " notes"));
  }
  void pick(size_t i) {
    std::vector<ui::MenuItem> m;
    for (const Dial& d : fAll) {
      const bool used = std::any_of(fP.dials.begin(), fP.dials.end(), [&](const Dial& o) { return o.d.k == d.d.k; });
      if (used && !(i < fP.dials.size() && fP.dials[i].d.k == d.d.k)) continue;
      ui::MenuItem it;
      it.label = d.d.label;
      it.check = i < fP.dials.size();
      it.checked = it.check && fP.dials[i].d.k == d.d.k;
      it.run = [this, alive = fAlive, i, d] {
        if (!*alive) return;
        if (i < fP.dials.size()) fP.dials[i] = d; else fP.dials.push_back(d);
       
        show();
      };
      m.push_back(std::move(it));
      if (m.size() >= 200) break;
    }
    const SkRect r = (i < fP.dials.size() ? fRows->children()[i].get() : (View*)fMore)->winRect();
    if (window()) ui::openMenu(*window(), std::move(m), {r.left(), r.bottom() + 2});
  }
  void add(Value inst) {
    Version v;
    v.name = "Version " + std::to_string(fP.versions.size() + 2);
    v.inst = std::move(inst);
    fP.versions.push_back(std::move(v));
    show();
  }
  void version() {
    song::Song* S = rest::songOf(fA);
    const int ti = S ? S->trackIndex(fP.track) : -1;
    if (ti < 0) return;
    const Value I = S->trackValue(ti).get("inst");
    if (fP.plug.empty()) {
      if (I.sameNode(fP.inst) || (!fP.versions.empty() && I.sameNode(fP.versions.back().inst))) { note->setText("Change instrument first, then add it"); return; }
      note->setText("");
      add(I);
      return;
    }
    if (!dev::plugSettings) return;
    std::map<std::string, double> at;
    if (const dev::PlugFace* f = dev::plugFace(fP.plug)) at = f->v;
    if (fAsked) return;
    fAsked = true;
    dev::plugSettings(fP.plug, [this, alive = fAlive, I, at](std::string st) {  // a plug-in of its own for the recording, with these settings
      if (!*alive) return;
      fAsked = false;
      const bool on = fGoes;
      fGoes = false;
      if (st.empty()) { note->setText("Plug-in does not tell its settings"); return; }
      const std::string key = "cpv" + std::to_string(++fNo);
      fPlugAt[key] = at;
      Value p = fm::objWith(fm::objWith(dev::songPlug(I), fm::key("key"), Value::str(fP.plug + key)), fm::key("state"), Value::str(st));
      add(fm::objWith(fm::objWith(I, fm::key("vst3"), p), fm::key("cpat"), Value::str(key)));
      if (on) go();
    });
  }
  void go() {
    if (fWork) { stop(fA, fWork); return; }
    if (fAsked) { fGoes = true; return; }  // as soon as the version is in
    song::Song* S = rest::songOf(fA);
    const int ti = S ? S->trackIndex(fP.track) : -1;
    if (ti < 0) { close(); return; }
    const Value I = S->trackValue(ti).get("inst");
    const bool there = std::any_of(fP.versions.begin(), fP.versions.end(), [&](const Version& v) { return I.sameNode(v.inst); });
    if (fP.plug.empty() && !I.sameNode(fP.inst) && !there) {  // set differently since: the copy starts from how it stands now. Where that is a version already, from the sound the window opened with
      const Plan now = planFor(*S, ti, fP.full);
      for (Dial& d : fP.dials) if (const Value n = I.get(d.d.k); n.isNum()) d.d.def = std::clamp(n.num(), d.d.lo, d.d.hi);
      fP.inst = now.inst;
    }
    if (const dev::PlugFace* f = fP.plug.empty() ? nullptr : dev::plugFace(fP.plug)) {
      const bool same = !fFirst.empty() && std::any_of(fP.versions.begin(), fP.versions.end(), [&](const Version& v) { const auto at = fPlugAt.find(std::string(v.inst.get("cpat").str())); return at != fPlugAt.end() && at->second == f->v; });
      fP.first = same ? fFirst : "";
      fP.at = same ? fFirstAt : f->v;
      const std::map<std::string, double>& now = same ? fFirstAt : f->v;
      for (Dial& d : fP.dials) if (const auto it = now.find(d.d.k); it != now.end()) d.d.def = std::clamp(it->second * 100, 0.0, 100.0);
    }
    AppCore* ap = &fA;
    note->setText("");
    const std::vector<Plan> all = plans();
    const std::string name = fP.name;
    const bool still = fOnly;
    const int n = (int)all.size();
    auto w = makeAll(fA, all, [this, alive = fAlive, n](int i, double done, double left) {
      if (!*alive) return;
      const int m = (int)std::ceil(left / 60);
      fSay->setText((n > 1 ? "Track " + std::to_string(i + 1) + " of " + std::to_string(n) + " · " : std::string()) + std::to_string((int)std::lround(done * 100)) + "% · " + (left < 50 ? "less than a minute" : "about " + std::to_string(m) + (m == 1 ? " minute" : " minutes")) + " left");
    }, [this, ap, alive = fAlive, name, still, n, spare = fP.spare](int made, std::string why) {
      if (made > 0 && spare) ap->ui().notify(n > 1 ? std::to_string(made) + (made == 1 ? " copy goes" : " copies go") + " along with the song. Each plays where its plug-in is missing" : "Copy of " + name + " goes along with the song. It plays where " + name + " is missing", 1);
      else if (made > 0) ap->ui().notify((n > 1 ? std::to_string(made) + (made == 1 ? " track is frozen" : " tracks are frozen") : name + (still ? " is frozen as a snapshot" : " is frozen, its dials still turn")) + ". Unfreeze brings the real one back", 1);
      const bool failed = !why.empty() && why != "stopped";
      if (!*alive) { if (failed) ap->ui().notify("Copy did not work: " + why, 3); return; }
      if (why.empty()) { close(); return; }
      fWork = nullptr;
      if (made > 0) { if (failed) ap->ui().notify("Copy did not work: " + why, 3); close(); return; }  // this track may be frozen now
      show();
      note->setText(failed ? "Did not work: " + why + ". Nothing was changed" : "Stopped. Nothing was changed");
    });
    if (!*fAlive || !busy()) return;
    fWork = w;
    show();
    fSay->setText("Recording…");
  }

  AppCore& fA;
  Plan fP;
  std::vector<Dial> fAll;
  std::shared_ptr<Batch> fWork;
  std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
  std::map<std::string, std::map<std::string, double>> fPlugAt;  // a plug-in's dials when a version was added
  std::string fFirst;  // a plug-in as the window opened, for when versions were added since
  std::map<std::string, double> fFirstAt;
  bool fAsked = false, fGoes = false;  // a plug-in is telling its settings for a version; Record was pressed meanwhile
  int fNo = 0;
  View *fRows, *fVers, *fClose, *fMore = nullptr;
  ui::FaceButton *fEvery, *fStill, *fMoves, *fFor[kForCount], *fSmall, *fFull, *fGo, *fNow = nullptr, *fRest = nullptr;
  int fPurpose = 0;
  View* fEveryRow = nullptr;
  bool fEach = false;
  bool fOnly = false;  // a snapshot of samples only: no dials, no versions
  std::vector<Dial> fAsideD;
  std::vector<Version> fAsideV;
  Label *fSize, *fSay, *fDoes;
};

// every plug-in instrument of the song: a copy each, for a computer that lacks it (Fortuan OS, another producer)
class CarrySheet : public Sheet {
 public:
  explicit CarrySheet(AppCore& app) : Sheet("Copies for missing plug-ins", 480), fA(app) {
    body->gap(8);
    body->add<Label>("A copy goes along with the song and plays where its plug-in is missing. Its main dials still turn. Back here, the plug-in plays again with the dials as they were left.", 3, Label::Mut);
    body->add<Label>("Before sharing song, check plug-in licence allows recordings.", 2, Label::Mut);
    View* h = body->add<View>();
    h->row().alignItems(1).gap(8);
    fHear = h->add<ui::FaceButton>(ui::FaceButton::Choice, "", "Hear song without plug-ins", [this] { hear(!hearing()); });
    fHear->tip = "Plays song as a computer without any plug-in plays it. Only what you hear: song and exports stay as they are";
    fSum = h->add<Label>("", 2, Label::Mut);
    fSum->grow().shrink(1);
    fRows = body->add<View>();
    fRows->gap(4);
    View* act = body->add<View>();
    act->row().alignItems(1).gap(8);
    fSay = act->add<Label>("", 1, Label::Mut);
    fSay->oneLine().grow().shrink(1);
    fGo = act->add<ui::FaceButton>(ui::FaceButton::Main, "", "Record", [this] { go(); });
    follow(fA);
    show();
  }
  ~CarrySheet() override {  // (what is being recorded goes on, the next ones do not)
    *fAlive = false;
    if (fA.ui().root()) hear(false);
  }
  std::string describe() const override { return "Copies window"; }

 private:
  // the song it was switched on for, and only while that song is there: a closed tab takes its song along
  song::Song* heard() const {
    song::Song* S = rest::songOf(fA);
    return S && fToken && S->bare.lock() == fToken ? S : nullptr;
  }
  bool hearing() const { return heard() != nullptr; }
  void hear(bool on) {
    song::Song* S = rest::songOf(fA);
    if (on == hearing() || !fA.arrangement()) { if (!on) fToken.reset(); return; }
    if (on) {
      follow(fA);
      fToken = std::make_shared<int>(0);
      S->bare = fToken;
      S->readStandby();  // the recordings, as sound files
    } else fToken.reset();
    fA.arrangement()->sendAgain();
    if (*fAlive) show();
  }
  // what is heard in a plug-in's place, in the words of its row
  static std::string heardAs(const song::Song::Lost& l) {
    using Away = song::Song::Away;
    const std::string close = dev::closeText(!l.fx.empty(), l.off);
    switch (l.how) {
      case Away::Copy: return close.empty() ? "Copy" : "Copy, " + close;
      case Away::OldCopy: return "Older copy";
      case Away::Recording: return "Recording, no dials";
      case Away::Silent: return "Silent";
      case Away::Left: return "Left out";
    }
    return "";
  }
  void show() {
    song::Song* S = rest::songOf(fA);
    fRows->clearChildren();
    fTodo.clear();
    const std::vector<song::Song::Lost> lost = S ? S->withoutPlugs() : std::vector<song::Song::Lost>{};
    const auto asHeard = [&](int track, const std::string& fx) {
      for (const auto& l : lost) if (l.track == track && l.fx == fx) return heardAs(l);
      return std::string();
    };
    int n[5] = {};
    for (const auto& l : lost) ++n[(int)l.how];
    std::string sum;
    const char* const words[5] = {"copy", "older copy", "recording", "silent", "left out"};
    for (int i = 0; i < 5; ++i) if (n[i]) sum += (sum.empty() ? "Without plug-ins: " : ", ") + std::to_string(n[i]) + " " + (n[i] == 1 || i > 2 ? words[i] : i == 2 ? "recordings" : i ? "older copies" : "copies");
    fSum->setText(sum);
    fHear->setOn(hearing());
    fHear->setEnabled(!lost.empty() && !busyNow());
    double bytes = 0;
    int all = 0;
    for (int i = 0; S && i < (int)S->tracks.size(); ++i) {
      const Value I = S->trackValue(i).get("inst"), p = dev::songPlug(S->isCopy(i) ? I.get("orig") : I);
      if (!p.isObj()) continue;
      ++all;
      View* r = fRows->add<View>();
      r->row().alignItems(1).gap(8);
      r->add<Label>(S->tracks[(size_t)i].name + " · " + std::string(p.get("name").str()), 2, Label::Ink)->oneLine().grow().shrink(1);
      std::string why;
      const bool has = S->hasSpare(i), old = S->spareOld(i);
      std::string is = S->isCopy(i) ? "Plays its copy" : has && !old ? "Has copy" : has ? "Copy is older than sound" : "";
      if (is.empty() || (has && old)) {
        if (!canCopy(*S, i, &why)) is = has ? is : why;
        else if (dialsOf(*S, i).empty()) { if (dev::plugWanted) dev::plugWanted(std::string(p.get("key").str())); is = "Still being read"; }
        else {
          const double b = sizeOf(planFor(*S, i, fA.frame().prefs.text("copies.size") == "full", !hasNotes(*S, i))).bytes;
          bytes += b;
          fTodo.push_back(S->tracks[(size_t)i].id);
          is = (has ? "Older than sound, " : "") + std::string("about ") + sizeText(b);
        }
      }
      if (busyNow() && !fTodo.empty() && fTodo.back() == fNow) is = "Recording…";
      said(r, is, asHeard(i, ""));
      if (has && !busyNow()) r->add<ui::Button>("Remove", [this, id = S->tracks[(size_t)i].id] { if (song::Song* s = rest::songOf(fA)) if (s->dropSpare(s->trackIndex(id))) fA.arrangement()->edited(true); show(); });
    }
    for (int i = 0; S && i < (int)S->tracks.size(); ++i)
      for (const song::Fx& x : S->tracks[(size_t)i].fx) {
        const Value p = S->fxPlug(i, x.id);
        if (!p.isObj() || S->tracks[(size_t)i].frozen) continue;
        ++all;
        const std::string id = S->tracks[(size_t)i].id + "/" + x.id;
        View* r = fRows->add<View>();
        r->row().alignItems(1).gap(8);
        r->add<Label>(S->tracks[(size_t)i].name + " · " + std::string(p.get("name").str()), 2, Label::Ink)->oneLine().grow().shrink(1);
        const bool has = S->hasFxSpare(i, x.id), old = S->fxSpareOld(i, x.id);
        std::string why, is = S->isFxCopy(i, x.id) ? "Plays its copy" : has && !old ? "Has copy" : fRough.count(id) ? "Moves, its track is recorded" : "";
        if (is.empty()) {
          if (!canCopyFx(*S, i, x.id, &why)) is = has ? "Copy is older than sound" : why;
          else if (fxDialsOf(*S, i, x.id).empty()) { if (dev::plugWanted) dev::plugWanted(std::string(p.get("key").str())); is = "Still being read"; }
          else {
            const double b = sizeOf(fxPlanFor(*S, i, x.id)).bytes;
            bytes += b;
            fTodo.push_back(id);
            is = (has ? "Older than sound, " : "") + std::string("at most ") + sizeText(b);
          }
        }
        if (busyNow() && id == fNow) is = "Learning…";
        said(r, is, asHeard(i, x.id));
        if (has && !busyNow()) r->add<ui::Button>("Remove", [this, id = S->tracks[(size_t)i].id, fx = x.id] { if (song::Song* s = rest::songOf(fA)) if (s->dropFxSpare(s->trackIndex(id), fx)) fA.arrangement()->edited(true); show(); });
      }
    for (const auto& l : lost) {
      if (l.track >= 0) continue;
      ++all;
      View* r = fRows->add<View>();
      r->row().alignItems(1).gap(8);
      r->add<Label>("Master · " + l.plug, 2, Label::Ink)->oneLine().grow().shrink(1);
      said(r, "", heardAs(l));
    }
    if (!all) fRows->add<Label>("No track has a plug-in", 2, Label::Mut);
    fGo->setText(busyNow() ? "Stop" : fTodo.size() > 1 ? "Record " + std::to_string(fTodo.size()) + " copies" : "Record copy");
    fGo->setEnabled(busyNow() || !fTodo.empty());
    if (!busyNow()) fSay->setText(fTodo.empty() ? "" : "About " + sizeText(bytes));
    relayout();
  }
  static void said(View* r, const std::string& is, const std::string& heard) {
    const bool same = is == "Has copy" || is == "Plays its copy" || is.empty();  // then what is heard says it
    if (!same || heard.empty()) r->add<Label>(is, 2, Label::Mut)->oneLine();
    if (!heard.empty()) r->add<Label>(heard, 2, Label::Ink, 600)->oneLine();
  }
  void go() {
    if (fWork) { fStop = true; stop(fA, fWork); return; }
    if (!fFx) hear(false);  // the plug-ins have to play for it
    if (fFx) { fStop = true; stop(fA, fFx); return; }
    fStop = false;
    fDid.clear();
    next();
  }
  void next() {
    song::Song* S = rest::songOf(fA);
    int ti = -1;
    for (const std::string& id : fTodo) if (std::find(fDid.begin(), fDid.end(), id) == fDid.end()) { ti = S ? S->trackIndex(id.substr(0, id.find('/'))) : -1; fNow = id; break; }
    if (ti < 0 || fStop) { fNow.clear(); show(); return; }
    fDid.push_back(fNow);
    if (const size_t cut = fNow.find('/'); cut != std::string::npos) { effect(*S, ti, fNow.substr(cut + 1)); return; }
    Plan p = planFor(*S, ti, fA.frame().prefs.text("copies.size") == "full", !hasNotes(*S, ti));
    p.spare = true;
    const std::string name = p.name;
    fWork = make(fA, std::move(p), [this, alive = fAlive](double done, double) { if (*alive) fSay->setText(std::to_string((int)std::lround(done * 100)) + "%"); },
                 [this, alive = fAlive, name, ap = &fA](std::string why) {
                   if (!why.empty() && why != "stopped") ap->ui().notify("Copy of " + name + " did not work: " + why, 3);
                   if (!*alive) return;
                   fWork = nullptr;
                   next();
                 });
    if (!busy()) fWork = nullptr;
    show();
  }

  void effect(song::Song& S, int ti, const std::string& fx) {
    FxPlan p = fxPlanFor(S, ti, fx);
    p.spare = true;
    fFx = make(fA, p, [this, alive = fAlive, name = p.name, ap = &fA, id = fNow](std::string why) {
      const bool rough = why.rfind("rough", 0) == 0;
      if (rough) ap->ui().notify(name + " moves, so a copy would not be like it. Where it is missing, its track plays from its recording", 1);
      else if (!why.empty() && why != "stopped") ap->ui().notify("Copy of " + name + " did not work: " + why, 3);
      if (!*alive) return;
      if (rough) fRough.insert(id);
      fFx = nullptr;
      next();
    });
    if (!busy()) fFx = nullptr;
    show();
    if (fFx) wakeAt(now() + .3);
  }
  void wake(double t) override {
    Sheet::wake(t);
    if (!fFx) return;
    fSay->setText(std::to_string((int)std::lround(progress(*fFx) * 100)) + "%");
    wakeAt(t + .5);
  }
  bool busyNow() const { return fWork || fFx; }

  AppCore& fA;
  std::shared_ptr<Work> fWork;
  std::shared_ptr<FxWork> fFx;
  std::set<std::string> fRough;  // an effect that moves: no copy of it is like it
  std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
  std::vector<std::string> fTodo, fDid;
  std::string fNow;
  bool fStop = false;
  View* fRows;
  Label* fSay;
  ui::FaceButton *fGo, *fHear;
  Label* fSum;
  std::shared_ptr<int> fToken;  // held while the song is heard without plug-ins
};
constexpr const char* kAll = "plug-copies";
}  // namespace

void openAll(AppCore& app) {
  if (!rest::songOf(app)) { rest::needSong(app); return; }
  rest::openSheet(app, kAll, std::make_unique<CarrySheet>(app));
}

void open(AppCore& app, int ti) {
  song::Song* S = rest::songOf(app);
  if (!S) { rest::needSong(app); return; }
  std::string why;
  if (!canCopy(*S, ti, &why)) { app.ui().notify(why, 0); return; }
  if (dialsOf(*S, ti).empty()) {
    const Value p = dev::songPlug(S->trackValue(ti).get("inst"));
    if (p.isObj() && dev::plugWanted) dev::plugWanted(std::string(p.get("key").str()));
    app.ui().notify(p.isObj() ? "Plug-in is still being read. Try again in a moment" : "This instrument has no dials to keep", 0);
    return;
  }
  rest::openSheet(app, kId, std::make_unique<KeepSheet>(app, ti));
}

}  // namespace fn::copies
