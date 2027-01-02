// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// One choice on top of Settings > Audio (Ilja's pick of 2 Jan 2027): Best sound, Playing live or Own settings. The first two set
// the rows below for the sound card in use and say what came of it; a row they set, changed by hand, makes it Own settings.
// Bit-perfect is never touched: it plays louder.
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "core/sound_page.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "frame/settings.h"

namespace fn {
namespace {

constexpr const char* kUse = "audio.use";
constexpr const char* kOwn = "state.audio.useOwn";  // the rows as they were before, one "id value" a line
struct Row { const char *id, *best, *live; };         // nullptr = left as it is
constexpr Row kRows[] = {
    {"audio.sampleRate", "auto", "auto"},
    {"audio.buffer", "1024", "auto"},
    {"audio.upsample", "max", "off"},
    {"audio.upsampleFilter", "reference", nullptr},
    {"audio.lowMonitor", nullptr, "1"},
    {"audio.skipSlow", "off", "6"},
};
bool isFlag(const char* id) { return std::string(id) == "audio.lowMonitor"; }
std::string valueOf(frame::Prefs& p, const char* id) { return isFlag(id) ? (p.flag(id) ? "1" : "0") : p.text(id); }
void put(frame::Prefs& p, const char* id, const std::string& v) {
  if (valueOf(p, id) != v) p.set(id, isFlag(id) ? frame::Json(v == "1") : frame::Json(v));
}
std::string short_(double v) { char b[24]; std::snprintf(b, sizeof b, "%g", std::round(v * 10) / 10); return b; }

}  // namespace

void SoundPage::useChanged(const std::string& id) {
  auto& p = fFrame.prefs;
  if (fApplying) return;
  const std::string use = p.text(kUse);
  const auto wanted = [&](const Row& r) { return use == "best" ? r.best : use == "live" ? r.live : nullptr; };
  if (id != kUse) {
    for (const Row& r : kRows)
      if (id == r.id && wanted(r) && valueOf(p, r.id) != wanted(r)) {  // set by hand: what stands there now is the user's own
        fApplying = true;
        p.set(kUse, frame::Json("own"));
        fApplying = false;
        fUsed = "own";
      }
    return;
  }
  if (use == fUsed) return;
  if (fUsed == "own") {
    std::string t;
    for (const Row& r : kRows) t += std::string(r.id) + " " + valueOf(p, r.id) + "\n";
    p.set(kOwn, frame::Json(t));
  }
  fUsed = use;
  fApplying = true;
  if (use == "own") {
    std::istringstream in(p.text(kOwn));
    for (std::string l; std::getline(in, l);)
      for (const Row& r : kRows) if (const size_t n = std::string(r.id).size(); l.size() > n + 1 && l.compare(0, n + 1, std::string(r.id) + " ") == 0) put(p, r.id, l.substr(n + 1));
  } else {
    for (const Row& r : kRows) if (wanted(r)) put(p, r.id, wanted(r));
  }
  fApplying = false;
  fOpen(false);  // once for all of them
  askNow();
}

std::string SoundPage::useLine() const {
  const std::string use = fFrame.prefs.text(kUse);
  if (use == "own") return "Your own choices below. The other two set them for your sound card, and this brings yours back";
  if (!fNow.open || fNow.rate <= 0) return "No sound card is open";
  const std::string ms = short_(fNow.latency / fNow.rate * 1000) + " ms to your ears";
  if (use == "live") return "No upsampling, short buffer while you play, effects slower than 6 ms skipped for you. " + ms;
  const std::string rate = fNow.ups > 1 ? short_(fNow.cardRate / 1000) + " kHz to your sound card, " + std::to_string(fNow.ups) + " times the song's rate"
                                        : short_(fNow.rate / 1000) + " kHz, " + (fNow.upsNote.empty() ? "not upsampled" : fNow.upsNote);
  return rate + ". Steady buffer, " + ms;
}

namespace {
class UseBox : public ui::Box {
 public:
  explicit UseBox(SoundPage& s, frame::Prefs& p) : ui::Box(ui::Box::Panel, 8, true), fS(s), fP(p) {
    padding(10, 14).gap(7).shrink(0);
    ui::View* row = add<ui::View>();
    row->row().wrap().alignItems(1).gap(6);
    const frame::SettingRow* r = frame::findSetting(kUse);
    for (const auto& o : r ? r->options : decltype(r->options){}) {
      const size_t bar = o.find('|');
      fIds.push_back(o.substr(0, bar));
      fKeys.push_back(row->add<ui::Button>(o.substr(bar + 1), [this, id = fIds.back()] { fP.set(kUse, frame::Json(id)); show(); }));
    }
    fSay = add<ui::Label>("", 2, ui::Label::Lab);
    fSay->lines(2);
    show();
  }
  std::string describe() const override { return "sound is for"; }
  void wake(double) override {
    for (const ui::View* v = this; v; v = v->parent()) if (v->hidden()) return;  // another page is open: laidOut() begins again
    show();
    wakeAt(now() + 0.5);  // with the page's own read-outs
  }
  void laidOut() override { wakeAt(now() + 0.5); }

 private:
  void show() {
    const std::string use = fP.text(kUse), line = fS.useLine();
    for (size_t i = 0; i < fKeys.size(); ++i) fKeys[i]->setOn(fIds[i] == use);
    if (fSay->text() != line) fSay->setText(line);
  }
  SoundPage& fS;
  frame::Prefs& fP;
  std::vector<std::string> fIds;
  std::vector<ui::Button*> fKeys;
  ui::Label* fSay;
};
}  // namespace

void addUseBox(ui::View* page, SoundPage& sound) { page->add<UseBox>(sound, sound.prefs()); }

}  // namespace fn
