// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (Ilja, 2 Jan 2027: the microphone in the tutorial's chat): "Speak" beside the assistant's field. Press,
// ask, and the words are in the field: nothing is sent and nothing in the song changes until Send. It stops by itself after
// a pause, reads the sound on this computer (speech.h) and ticks on frames only while it listens.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/ui/widgets.h"
#include "files/voice_in.h"  // RoomNoise

namespace fn::ai {

struct AiServices;

class SpeakButton : public ui::Button {
 public:
  SpeakButton(AiServices& ai, std::function<void(const std::string&)> words);
  ~SpeakButton() override;
  bool tick(double now) override;
  void stilled() override;  // its window was hidden: the microphone is closed
  bool listening() const { return fState == Listening; }

 private:
  enum State { Idle, Getting, Opening, Listening, Reading };
  void press();
  void get();
  void open();
  void finish();   // stop listening and read what was said
  void closeMic();
  void show(State s, const std::string& label = "");
  AiServices& fAi;
  std::function<void(const std::string&)> fWords;
  std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
  State fState = Idle;
  std::vector<float> fHeard;
  double fRate = 0, fFrom = -1, fLevelAt = 0, fVoiceAt = -1;
  size_t fLevelled = 0;
  files::RoomNoise fRoom;
};

}  // namespace fn::ai
