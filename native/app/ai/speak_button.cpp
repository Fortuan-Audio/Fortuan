// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: see speak_button.h.
#include "ai/speak_button.h"

#include <cmath>

#include "ai/ai.h"
#include "core/ui/view.h"

namespace fn::ai {
namespace {
constexpr double kPause = 1.5, kNobody = 8, kLongest = 28;  // seconds: silence after a voice, no voice at all, the most
const char* const kTip = "Ask by voice. Read on this computer, nothing is sent until Send";
}

SpeakButton::SpeakButton(AiServices& ai, std::function<void(const std::string&)> words)
    : ui::Button("Speak"), fAi(ai), fWords(std::move(words)) {
  onClick = [this] { press(); };
  tip = kTip;
}

SpeakButton::~SpeakButton() {
  *fAlive = false;
  closeMic();
}

void SpeakButton::show(State s, const std::string& label) {
  fState = s;
  setText(!label.empty() ? label : s == Listening ? "Done" : s == Reading ? "Reading\xE2\x80\xA6" : s == Getting ? "Downloading\xE2\x80\xA6" : "Speak");
  setOn(s == Listening);
  tip = s == Listening ? "Listening. Press when you are done; a pause ends it too" : kTip;
  relayout();
}

void SpeakButton::press() {
  if (fState == Listening) finish();
  else if (fState == Idle) {
    if (fAi.speech.installed()) open();
    else get();
  }
}

// the first time: the model comes once, then Speak listens
void SpeakButton::get() {
  show(Getting);
  const double mb = fAi.speech.downloadMb();
  window()->notify("Downloading speech model, " + std::to_string((int)std::ceil(mb)) + " MB, only this once\xE2\x80\xA6", 0);
  AiServices* A = &fAi;
  fAi.work([A, this, alive = fAlive](Jobs::Cancel c) -> std::function<void()> {
    std::string err;
    const bool ok = A->speech.prepare([A, this, alive](double f, double) {
      A->jobs.post([this, alive, f] { if (*alive && fState == Getting) show(Getting, "Downloading " + std::to_string((int)(f * 100)) + " %"); });
    }, c, err);
    return [A, this, alive, ok, err] {
      A->win.notify(ok ? std::string("Speech is ready. Press Speak and ask.") : "Speech model did not download: " + err, ok ? 2 : 3);
      if (*alive) show(Idle);
    };
  });
}

void SpeakButton::open() {
  if (!fAi.bridge.mic || !fAi.bridge.micTake) return;
  show(Opening, "Speak");
  fAi.bridge.mic(true, [this, A = &fAi, alive = fAlive](bool ok, const std::string& why) {
    if (!*alive || fState != Opening) { if (ok) A->bridge.mic(false, nullptr); return; }  // closed in the meantime
    if (!ok) {
      window()->notify(why, 3);
      show(Idle);
      return;
    }
    fHeard.clear();
    fAi.bridge.micTake(fHeard);  // what an earlier time left over
    fHeard.clear();
    fAi.micOn = true;
    fRoom = {};
    fFrom = fVoiceAt = -1;
    fLevelled = 0;
    show(Listening);
    animate();
  });
}

bool SpeakButton::tick(double now) {
  const bool more = ui::Button::tick(now);
  if (fState != Listening) return more;
  if (fFrom < 0) fFrom = fLevelAt = now;
  const double rate = fAi.bridge.micTake(fHeard);
  if (rate > 0) fRate = rate;
  // the level, 20 times a second: is somebody speaking
  if (const size_t n = fHeard.size() - fLevelled; fRate > 0 && n >= (size_t)(fRate / 20)) {
    const double db = rmsDb(fHeard.data() + fLevelled, n);
    if (fRoom.voice(db, now - fLevelAt)) fVoiceAt = now;
    fLevelAt = now;
    fLevelled = fHeard.size();
  }
  const bool paused = fVoiceAt >= 0 && now - fVoiceAt > kPause, nobody = fVoiceAt < 0 && now - fFrom > kNobody;
  if (paused || nobody || now - fFrom > kLongest || (fRate > 0 && fHeard.size() > (size_t)(fRate * kLongest))) finish();
  return fState == Listening || more;
}

void SpeakButton::closeMic() {
  if (fState != Listening) return;
  fState = Idle;
  fAi.micOn = false;
  if (fAi.bridge.mic) fAi.bridge.mic(false, nullptr);
}

void SpeakButton::stilled() {
  ui::Button::stilled();
  if (fState == Listening || fState == Opening) {
    closeMic();
    show(Idle);
  }
}

void SpeakButton::finish() {
  if (fState != Listening) return;
  fAi.bridge.micTake(fHeard);
  closeMic();
  show(Reading);
  Audio a;
  a.sr = fRate > 0 ? fRate : 48000;
  a.ch = {std::move(fHeard)};
  fHeard.clear();
  AiServices* A = &fAi;
  fAi.work([A, this, a = std::move(a), alive = fAlive](Jobs::Cancel c) -> std::function<void()> {
    std::string said, err;
    const bool ok = A->speech.hear(a, said, nullptr, c, err);
    return [A, this, alive, ok, said, err] {
      if (!*alive) return;
      show(Idle);
      if (!ok) A->win.notify("Speech was not read: " + err, 3);
      else if (said.empty()) A->win.notify("Nothing heard. Check microphone in Settings > Audio, then speak again.", 2);
      else fWords(said);
    };
  });
}

}  // namespace fn::ai
