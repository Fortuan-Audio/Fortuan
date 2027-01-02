// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: speech to text on this computer, so that a question can be spoken into the assistant's field.
// Model: Whisper base (OpenAI, MIT; 8-bit ONNX build by onnx-community, Apache 2.0), downloaded once from Hugging Face at a
// pinned revision (SHA-256 checked) and run on the CPU through ONNX Runtime (onnx.h). Nothing that is said leaves the
// computer. The decoder without its cache is used: a spoken question is a few dozen words at most.
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "ai/audio.h"
#include "ai/models.h"
#include "ai/onnx.h"
#include "ai/stems.h"  // ModelRun

namespace fn::ai {

constexpr int kSpeechSr = 16000, kSpeechMels = 80, kSpeechFrames = 3000;  // 30 s, 10 ms a frame

// the picture of the sound Whisper reads: kSpeechMels x kSpeechFrames, row after row; x at 16 kHz, what is past 30 s is cut
std::vector<float> speechMel(const std::vector<float>& x);
// vocab.json ({"token": id}) and back from token ids to the text; ids past the words (end, times, languages) are left out
std::vector<std::string> speechVocab(const std::string& json);
std::string speechText(const std::vector<int>& ids, const std::vector<std::string>& vocab);

class Speech {
 public:
  Speech(ModelStore& s, std::string platform) : fStore(s), fPlat(std::move(platform)) {}
  static const std::vector<ModelFile>& files();  // encoder, decoder, vocab
  bool installed() const;                        // runtime and files on disk
  double downloadMb() const;                     // what is still missing
  // Blocking (job thread): runtime and files, each downloaded once, then opened. hear() does it by itself
  bool prepare(const Progress& p, const std::atomic<bool>& cancel, std::string& err);
  // Blocking (job thread): what was said in `a`. "" with err "" = nothing was heard.
  bool hear(const Audio& a, std::string& text, const Progress& p, const std::atomic<bool>& cancel, std::string& err);
  ModelRun encRun, decRun;        // tests: stand-in graphs
  std::vector<std::string> words; // tests: a stand-in vocabulary

 private:
  bool ready(const Progress& p, const std::atomic<bool>& cancel, std::string& err);
  ModelStore& fStore;
  std::string fPlat;
  std::mutex fM;  // one at a time
  std::unique_ptr<OnnxSession> fEnc, fDec;
};

}  // namespace fn::ai
