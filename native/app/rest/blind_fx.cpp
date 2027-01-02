// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Blind test of one effect: versions 1 and 2 are the effect on, and the effect off with the level it adds given to the track
// (fair.cpp measures it), in a random order. You pick the better one, then it says which was which. Only what you hear: the song
// keeps saying the effect is on, so no panel gives it away, and nothing is saved.
#include <algorithm>
#include <cmath>
#include <random>

#include "arrange/arrange.h"
#include "devices/catalog.h"
#include "rest/rest_util.h"

namespace fn::rest {
namespace {

class BlindSheet : public Sheet {
 public:
  BlindSheet(AppCore& app, std::string track, std::string fx, std::string name, double db)
      : Sheet("Blind test: " + name, 360), fApp(app), fSong(songOf(app)), fTrack(std::move(track)), fFx(std::move(fx)), fName(std::move(name)), fDb(db) {
    const auto before = fSong->fair.find(fTrack);
    if (before != fSong->fair.end()) { fHad = true; fBefore = before->second; }
    View* hear = body->add<View>();
    hear->row().gap(8);
    for (int k = 0; k < 2; ++k) fPlay[k] = hear->add<ui::Button>(k ? "Play 2" : "Play 1", [this, k] { play(k); });
    View* pick = body->add<View>();
    pick->row().gap(8);
    for (int k = 0; k < 2; ++k) fPick[k] = pick->add<ui::Button>(k ? "2 is better" : "1 is better", [this, k] { choose(k); });
    fResult = body->add<ui::Label>("Play both, then pick", 1, ui::Label::Mut);
    fResult->lines(3);
    note->setText("Same loudness. Press Play in song.");
    shuffle();
  }
  ~BlindSheet() override {
    if (!fApp.ui().root() || songOf(fApp) != fSong) return;
    fSong->fair.erase(fTrack);
    if (fHad) fSong->fair[fTrack] = fBefore;
    fApp.arrangement()->sendAgain();
  }

 private:
  void shuffle() {
    std::random_device rd;
    fOn = (int)(rd() & 1u);
    fHeard[0] = fHeard[1] = false;
    play(0);
  }
  void play(int k) {
    if (songOf(fApp) != fSong) return;
    if (k == fOn) fSong->fair.erase(fTrack);
    else fSong->fair[fTrack] = {fFx, std::pow(10, fDb / 20), true};
    for (int i = 0; i < 2; ++i) fPlay[i]->setOn(i == k);
    fHeard[k] = true;  // "Play both, then pick": the pick buttons are grey until both have been on
    for (ui::Button* b : fPick) if (b) b->setEnabled(fHeard[0] && fHeard[1]);
    fApp.arrangement()->sendAgain();
  }
  void choose(int k) {
    ++fRounds;
    if (k == fOn) ++fWith;
    fResult->setText(std::string(k == fOn ? "You picked: " : "You picked: without ") + fName + " (" + (k ? "2" : "1") + "). With it " +
                     std::to_string(fWith) + ", without " + std::to_string(fRounds - fWith) + ". Order is new.");
    shuffle();
  }

  AppCore& fApp;
  song::Song* fSong;
  std::string fTrack, fFx, fName;
  double fDb;
  int fOn = 0, fRounds = 0, fWith = 0;
  bool fHad = false;
  song::Song::Fair fBefore;
  ui::Button* fPlay[2] = {};
  ui::Button* fPick[2] = {};
  bool fHeard[2] = {};
  ui::Label* fResult = nullptr;
};

}  // namespace

void openBlind(AppCore& app, int track, const std::string& fx, const std::string& name, double db) {
  openSheet(app, "blindfx", std::make_unique<BlindSheet>(app, track < 0 ? std::string() : songOf(app)->tracks[track].id, fx, name, db));
}

void blindCompare(AppCore& app, int track, const std::string& fx) {
  song::Song* S = songOf(app);
  if (!S || track < 0 || track >= (int)S->tracks.size()) return;
  const std::string id = S->tracks[track].id;
  std::string type;
  bool on = false;
  for (const auto& f : S->tracks[track].fx) if (f.id == fx) { type = f.type; on = f.on; }
  if (type.empty()) return;
  if (!on) { app.ui().notify("Switch effect on first", 2); return; }
  if (Sheet* old = findSheet("blindfx")) old->close();  // its side would be measured otherwise
  const auto* d = dev::Catalog::get().fx(type);
  const std::string name = d ? d->name : type;
  AppCore* ap = &app;
  app.ui().notify("Measuring " + name + "\xE2\x80\xA6", 0);
  const bool started = addedLevel(app, track, fx, [ap, S, id, fx, name](bool ok, bool sounds, double db) {
    if (songOf(*ap) != S) return;
    const int t = S->trackIndex(id);
    if (t < 0) return;
    if (!ok || !sounds) { ap->ui().notify("Nothing to measure. Play song and try again.", 2); return; }
    openBlind(*ap, t, fx, name, std::clamp(db, -18.0, 18.0));
  });
  if (!started) app.ui().notify("Another effect is being measured", 2);
}

}  // namespace fn::rest
