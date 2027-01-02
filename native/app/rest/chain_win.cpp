// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Master chain: the Master without its effects, then one effect at a time, each step as loud as the whole chain, so the
// sound is judged and not the level. Under it every clipper and limiter of the song: what it takes off now and at most, how
// long the Clipper's longest cuts last, and a blind test against off. Only what you hear: the song is not changed.
// No timers of its own: the levels come from the shared measuring pass (mixstore.h), the live values from the meters' clock.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "arrange/arrange.h"
#include "devices/catalog.h"
#include "rest/mixstore.h"
#include "rest/rest_util.h"

namespace fn::rest {
namespace {

bool takesOff(const std::string& type) { return type == "clip" || type == "limit" || type == "mlim" || type == "slim"; }
std::string nameOfFx(const std::string& type) {
  const auto* d = dev::Catalog::get().fx(type);
  return d ? d->name : type;
}

// the level into the Master's effects (fx "") or out of one of them, dB; false = not measured
bool levelAt(const MixStore::Snap& m, const std::string& fx, double& db) {
  const al::mm::Track* t = m ? m->r.find("@master") : nullptr;
  if (!t) return false;
  for (size_t k = 0; k < t->slots.size(); ++k)
    if (fx.empty() ? k == 0 : t->slots[k].id == fx) {
      if (t->slots[k].power < 1e-12) return false;
      db = 10 * std::log10(t->slots[k].power);
      return true;
    }
  return false;
}

class ChainWin : public Sheet {
 public:
  explicit ChainWin(AppCore& app) : Sheet("Master chain", 470), fApp(app), fSong(songOf(app)) {
    note->setText("Only what you hear: song and exports stay as they are.");
    MixStore& st = store();
    fHad = st.latest();
    st.listen(this, [this] { changed(); }, true);
    if (!st.fresh()) st.want();
    fApp.arrangement()->onTaken = [this](double now) { taken(now); };
    build();
  }
  ~ChainWin() override {
    if (!fApp.ui().root()) return;
    store().forget(this);
    fApp.arrangement()->onTaken = nullptr;
    if (songOf(fApp) != fSong || fSong->chainEar.held.lock() != fToken) return;
    fSong->chainEar = {};
    fApp.arrangement()->sendAgain();
  }
  void wake(double) override { build(); }  // made anew after the click, not inside it

 private:
  struct Dev { std::string track, fx, type, name; };  // track "" = the Master
  struct Seen { float now = 0, most = 0, ms = 0, mostMs = 0; double at = -1; };

  MixStore& store() const { return MixStore::of(fApp, MixStore::Bars); }

  std::vector<const song::Fx*> chain() const {  // the Master's effects that are on and make sound
    std::vector<const song::Fx*> v;
    for (const auto& f : fSong->masterFx)
      if (const auto* d = dev::Catalog::get().fx(f.type); f.on && f.type != "sdly" && !(d && d->midi)) v.push_back(&f);
    return v;
  }
  std::vector<Dev> clippers() const {
    std::vector<Dev> v;
    for (const auto& t : fSong->tracks)
      for (const auto& f : t.fx)
        if (f.on && takesOff(f.type)) v.push_back({t.id, f.id, f.type, t.name + " \u00b7 " + nameOfFx(f.type)});
    for (const auto& f : fSong->masterFx)
      if (f.on && takesOff(f.type)) v.push_back({"", f.id, f.type, "Master \u00b7 " + nameOfFx(f.type)});
    return v;
  }

  // dB the Master is turned by when the first `k` effects are heard; false = not measured
  bool matchOf(const std::vector<const song::Fx*>& c, size_t k, double& db) const {
    double all = 0, here = 0;
    if (k >= c.size()) { db = 0; return true; }
    if (!levelAt(fHad, c.back()->id, all) || !levelAt(fHad, k ? c[k - 1]->id : std::string(), here)) return false;
    db = std::clamp(all - here, -18.0, 18.0);
    return true;
  }
  void hear(size_t k) {
    if (songOf(fApp) != fSong) return;
    const auto c = chain();
    double db = 0;
    if (!matchOf(c, k, db)) { fApp.ui().notify("Not measured yet. Stop song for a moment.", 2); return; }
    song::Song::ChainEar e;
    for (size_t i = k; i < c.size(); ++i) e.off.insert(c[i]->id);
    e.gain = std::pow(10, db / 20);
    e.held = fToken;
    fSong->chainEar = e;
    fStep = k < c.size() ? (int)k : -1;
    fApp.arrangement()->sendAgain();
    wakeAt(now());
  }
  void changed() {
    const auto s = store().latest();
    if (s != fHad) {
      fHad = s;
      if (fStep >= 0 && songOf(fApp) == fSong && fSong->chainEar.held.lock() == fToken) hear((size_t)fStep);  // matched by the new levels
      wakeAt(now());
      return;
    }
    if (fStatus) fStatus->setText(status());
  }
  std::string status() const {
    const std::string s = store().status();
    if (!s.empty()) return s;
    return fHad ? "Levels measured. Press Play and step through." : "Measuring\xE2\x80\xA6";
  }

  void build() {
    body->clearChildren();
    fStatus = nullptr;
    fMeters.clear();
    if (songOf(fApp) != fSong) { body->add<ui::Label>("Another song is open. Close this window.", 2, ui::Label::Mut); return; }
    const auto c = chain();
    body->add<ui::Label>("Hear Master, one effect at a time", 1, ui::Label::Lab);
    if (c.empty()) body->add<ui::Label>("No effect is on in Master.", 2, ui::Label::Mut);
    else {
      if (fStep >= (int)c.size() || fSong->chainEar.held.lock() != fToken) fStep = -1;
      auto* sv = body->add<ui::ScrollView>();
      sv->height(std::min(168.f, 28.f * (float)(c.size() + 1)));
      for (size_t k = 0; k <= c.size(); ++k) {
        View* row = sv->content()->add<View>();
        row->row().alignItems(1).gap(8);
        row->height(28);
        const std::string text = k == 0 ? "Without Master Effects" : "+ " + nameOfFx(c[k - 1]->type) + (k == c.size() ? " (all)" : "");
        auto* b = row->add<ui::Button>(text, [this, k] { hear(k); });
        b->width(230);
        b->setOn(fStep < 0 ? k == c.size() : k == (size_t)fStep);
        double db = 0;
        char t[48] = "";
        if (k == c.size()) std::snprintf(t, sizeof t, "as it is");
        else if (matchOf(c, k, db)) std::snprintf(t, sizeof t, "turned %s %.1f dB to match", db < 0 ? "down" : "up", std::fabs(db));
        row->add<ui::Label>(t, 1, ui::Label::Mut);
      }
      fStatus = body->add<ui::Label>(status(), 1, ui::Label::Mut);
      fStatus->lines(2);
    }

    View* head = body->add<View>();
    head->row().alignItems(1).gap(8);
    head->add<ui::Label>("What clippers and limiters take off", 1, ui::Label::Lab)->grow();
    head->add<ui::Button>("Reset", [this] {
      fSeen.clear();
      for (auto& [id, p] : fMeters) p->invalidate();
    })->tip = "Start the highest values again";
    const auto devs = clippers();
    if (devs.empty()) { body->add<ui::Label>("No clipper or limiter is on in this song.", 2, ui::Label::Mut); return; }
    auto* sv = body->add<ui::ScrollView>();
    sv->height(std::min(176.f, 44.f * (float)devs.size()));
    for (const Dev& d : devs) {
      View* row = sv->content()->add<View>();
      row->row().alignItems(1).gap(8);
      row->height(44);
      auto* p = row->add<Paint>([this, d](SkCanvas* cv, const SkRect& r, const Ctx& x) { meter(cv, x, r, d); }, 40.f);
      p->grow();
      fMeters.push_back({d.fx, p});
      row->add<ui::Button>("Blind test", [this, d] { blind(d); })->tip = "On against off, same loudness, without knowing which is which";
    }
  }

  void meter(SkCanvas* c, const Ctx& x, const SkRect& r, const Dev& d) const {
    const auto i = fSeen.find(d.fx);
    const Seen s = i == fSeen.end() ? Seen() : i->second;
    drawText(c, x, d.name, r.left(), r.top() + 11, 11, x.th.ink);
    const SkRect bar = SkRect::MakeLTRB(r.left(), r.top() + 17, r.right(), r.top() + 23);
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(SkColorSetA(x.th.lab, 40));
    c->drawRect(bar, p);
    auto at = [&](float db) { return bar.left() + bar.width() * std::clamp(db / 12.f, 0.f, 1.f); };  // full: 12 dB
    p.setColor(0xffffb547);  // colour: the amber of the level meters, the same in every theme
    c->drawRect(SkRect::MakeLTRB(bar.left(), bar.top(), at(s.now), bar.bottom()), p);
    if (s.most > 0.05f) c->drawRect(SkRect::MakeLTRB(at(s.most) - 2, bar.top() - 2, at(s.most), bar.bottom() + 2), p);
    char t[96];
    if (s.at < 0) std::snprintf(t, sizeof t, "Press Play to see");
    else if (d.type == "clip") std::snprintf(t, sizeof t, "now %.1f dB, most %.1f dB \u00b7 cuts %.1f ms, longest %.1f ms", s.now, s.most, s.ms, s.mostMs);
    else std::snprintf(t, sizeof t, "now %.1f dB, most %.1f dB", s.now, s.most);
    drawText(c, x, t, r.left(), r.top() + 36, 10, x.th.lab);
  }

  // on the meters' clock: new reports, and a bar that had none for a while goes back to 0
  void taken(double now) {
    if (songOf(fApp) != fSong) return;
    const auto& in = fApp.arrangement()->taken;
    for (auto& [id, paint] : fMeters) {
      const auto i = in.find(id);
      if (i == in.end()) continue;
      Seen& s = fSeen[id];
      const bool live = now - i->second.at < 0.3;
      const float db = live ? i->second.db : 0, ms = live ? i->second.ms : 0;
      if (s.at >= 0 && std::fabs(db - s.now) < 0.05f && std::fabs(ms - s.ms) < 0.05f) continue;
      s.now = db;
      s.ms = ms;
      s.most = std::max(s.most, db);
      if (db >= 0.5f) s.mostMs = std::max(s.mostMs, ms);
      s.at = now;
      paint->invalidate();
    }
  }

  void blind(const Dev& d) {
    if (songOf(fApp) != fSong) return;
    if (!d.track.empty()) {
      const int t = fSong->trackIndex(d.track);
      if (t >= 0) blindCompare(fApp, t, d.fx);
      return;
    }
    const auto c = chain();
    std::string before;
    for (const auto* f : c) {
      if (f->id == d.fx) break;
      before = f->id;
    }
    double a = 0, b = 0;
    if (!levelAt(fHad, before, a) || !levelAt(fHad, d.fx, b)) { fApp.ui().notify("Not measured yet. Stop song for a moment.", 2); return; }
    if (fStep >= 0) hear(c.size());  // the whole chain again, then one effect off
    openBlindMaster(fApp, d.fx, d.name, std::clamp(b - a, -18.0, 18.0));
  }

  AppCore& fApp;
  song::Song* fSong;
  MixStore::Snap fHad;
  std::shared_ptr<int> fToken = std::make_shared<int>(0);
  int fStep = -1;  // how many of the Master's effects are heard; -1 = all
  ui::Label* fStatus = nullptr;
  std::vector<std::pair<std::string, ui::View*>> fMeters;
  std::unordered_map<std::string, Seen> fSeen;
};

}  // namespace

void openChain(AppCore& app) {
  if (!songOf(app)) { needSong(app); return; }
  if (findSheet("masterchain")) return;
  openSheet(app, "masterchain", std::make_unique<ChainWin>(app));
}

void installChain(AppCore& app, Reg& C) {
  AppCore* ap = &app;
  C("mix.chain", "Master chain: hear each effect, and what clippers and limiters take off", "Mix",
    "master chain without effects bypass all one at a time clipper limiter gain reduction mastering", [ap] { openChain(*ap); });
}

}  // namespace fn::rest
