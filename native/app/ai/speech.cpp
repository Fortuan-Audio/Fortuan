// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: see speech.h.
#include "ai/speech.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <thread>

#include "frame/json.h"

namespace fn::ai {
namespace {
constexpr int kFft = 400, kHop = 160, kBins = kFft / 2 + 1;
// Whisper's token ids (the same in every multilingual model)
constexpr int kEnd = 50257, kStart = 50258, kFirstLang = 50259, kLastLang = 50357, kTranscribe = 50359, kNoTimes = 50363, kSpace = 220;
constexpr int kMostWords = 96;

// the slaney mel scale (as librosa, which Whisper was trained with)
double melOf(double f) { return f < 1000 ? f * 3 / 200 : 15 + std::log(f / 1000) / (std::log(6.4) / 27); }
double hzOf(double m) { return m < 15 ? m * 200 / 3 : 1000 * std::exp((m - 15) * (std::log(6.4) / 27)); }

// the byte each character of the vocabulary stands for (GPT-2's table)
const std::map<uint32_t, uint8_t>& byteOf() {
  static const std::map<uint32_t, uint8_t> m = [] {
    std::map<uint32_t, uint8_t> o;
    uint32_t next = 256;
    for (int b = 0; b < 256; ++b) {
      const bool printable = (b >= '!' && b <= '~') || (b >= 0xA1 && b <= 0xAC) || (b >= 0xAE);
      o[printable ? (uint32_t)b : next++] = (uint8_t)b;
    }
    return o;
  }();
  return m;
}
int best(const float* logits, int from, int to) { return (int)(std::max_element(logits + from, logits + to) - logits); }
}  // namespace

std::vector<float> speechMel(const std::vector<float>& x) {
  const size_t total = (size_t)kSpeechFrames * kHop, n = std::min(x.size(), total);
  // centred frames: the sound is mirrored at its start, silence follows its end
  auto at = [&](long i) -> float {
    if (i < 0) i = -i;
    return (size_t)i < n ? x[(size_t)i] : 0.f;
  };
  std::vector<double> win(kFft), co(kFft), si(kFft);
  for (int i = 0; i < kFft; ++i) {
    co[(size_t)i] = std::cos(2 * kPi * i / kFft);
    si[(size_t)i] = std::sin(2 * kPi * i / kFft);
    win[(size_t)i] = .5 - .5 * co[(size_t)i];
  }
  struct Band { int from = 0; std::vector<double> w; };
  std::vector<Band> bands(kSpeechMels);
  const double top = melOf(kSpeechSr / 2.0);
  for (int m = 0; m < kSpeechMels; ++m) {
    const double lo = hzOf(top * m / (kSpeechMels + 1)), mid = hzOf(top * (m + 1) / (kSpeechMels + 1)), hi = hzOf(top * (m + 2) / (kSpeechMels + 1));
    for (int k = 0; k < kBins; ++k) {
      const double f = (double)k * kSpeechSr / kFft, w = std::min((f - lo) / (mid - lo), (hi - f) / (hi - mid));
      if (w <= 0) continue;
      if (bands[(size_t)m].w.empty()) bands[(size_t)m].from = k;
      bands[(size_t)m].w.push_back(w * 2 / (hi - lo));
    }
  }
  std::vector<float> out((size_t)kSpeechMels * kSpeechFrames, -10.f);  // log10(1e-10): silence
  std::vector<double> frame(kFft), power(kBins);
  const size_t sounding = n ? std::min<size_t>(kSpeechFrames, (n + kFft / 2) / kHop + 1) : 0;  // the rest is silence
  for (size_t t = 0; t < sounding; ++t) {
    for (int i = 0; i < kFft; ++i) frame[(size_t)i] = at((long)(t * kHop) + i - kFft / 2) * win[(size_t)i];
    for (int k = 0; k < kBins; ++k) {
      double re = 0, im = 0;
      for (int i = 0, a = 0; i < kFft; ++i, a = (a + k) % kFft) { re += frame[(size_t)i] * co[(size_t)a]; im -= frame[(size_t)i] * si[(size_t)a]; }
      power[(size_t)k] = re * re + im * im;
    }
    for (int m = 0; m < kSpeechMels; ++m) {
      double s = 0;
      for (size_t k = 0; k < bands[(size_t)m].w.size(); ++k) s += bands[(size_t)m].w[k] * power[(size_t)bands[(size_t)m].from + k];
      out[(size_t)m * kSpeechFrames + t] = (float)std::log10(std::max(s, 1e-10));
    }
  }
  const float floor = *std::max_element(out.begin(), out.end()) - 8;
  for (float& v : out) v = (std::max(v, floor) + 4) / 4;
  return out;
}

std::vector<std::string> speechVocab(const std::string& json) {
  std::vector<std::string> out;
  const frame::Json j = frame::Json::parse(json);
  for (auto& [token, id] : j.o) {
    const int i = (int)id.num(-1);
    if (i < 0 || i >= kEnd) continue;
    if ((size_t)i >= out.size()) out.resize((size_t)i + 1);
    out[(size_t)i] = token;
  }
  return out;
}

std::string speechText(const std::vector<int>& ids, const std::vector<std::string>& vocab) {
  std::string out;
  for (int id : ids) {
    if (id < 0 || (size_t)id >= vocab.size()) continue;
    const std::string& t = vocab[(size_t)id];
    for (size_t i = 0; i < t.size();) {  // every character of a token is one byte of the text
      const unsigned char c = (unsigned char)t[i];
      uint32_t cp = c;
      const int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
      if (more) cp = c & (0x3F >> more);
      for (int k = 1; k <= more && i + (size_t)k < t.size(); ++k) cp = cp << 6 | ((unsigned char)t[i + (size_t)k] & 0x3F);
      i += (size_t)more + 1;
      if (auto b = byteOf().find(cp); b != byteOf().end()) out += (char)b->second;
    }
  }
  const size_t a = out.find_first_not_of(' '), b = out.find_last_not_of(' ');
  return a == std::string::npos ? "" : out.substr(a, b - a + 1);
}

const std::vector<ModelFile>& Speech::files() {
  static const std::vector<ModelFile> f = [] {
    const std::string base = "https://huggingface.co/onnx-community/whisper-base/resolve/27a07b4b52b3a4c5886134bb4320e93e1a4bbc7c/";
    const char* const lic = "Apache-2.0 (onnx-community/whisper-base; Whisper, OpenAI, MIT)";
    std::vector<ModelFile> v;
    v.push_back({"whisper-base-q8", "encoder.onnx", base + "onnx/encoder_model_quantized.onnx", "5862993336bf33acd23736071aae2b32261d3b1b2f37780194460d4ef974dd46", "", 22.1, lic});
    v.push_back({"whisper-base-q8", "decoder.onnx", base + "onnx/decoder_model_int8.onnx", "c859636f4463dd5a9ea752546c6c7badeb48ab3e22b340cafef08a15552fcb2e", "", 50.8, lic});
    v.push_back({"whisper-base-q8", "vocab.json", base + "vocab.json", "50d6a919f0a0601d56a04eb583c780d18553aa388254ba3158eb6a00f13e2c1a", "", 1.0, lic});
    return v;
  }();
  return f;
}

bool Speech::installed() const { return (encRun && decRun) || downloadMb() == 0; }

double Speech::downloadMb() const {
  double mb = 0;
  const ModelFile rt = ModelStore::onnxRuntime(fPlat);
  if (!fStore.installed(rt)) mb += rt.mb;
  for (auto& f : files()) if (!fStore.installed(f)) mb += f.mb;
  return mb;
}

bool Speech::ready(const Progress& p, const std::atomic<bool>& cancel, std::string& err) {
  if (encRun && decRun) return true;
  if (fEnc && fDec && !words.empty()) return true;
  const ModelFile rt = ModelStore::onnxRuntime(fPlat);
  if (!OnnxRuntime::loaded()) {
    if (!fStore.fetch(rt, p, cancel, err)) return false;
    if (!OnnxRuntime::load(fStore.pathOf(rt), err)) return false;
  }
  for (auto& f : files()) if (!fStore.fetch(f, p, cancel, err)) return false;
  // a few cores: the song goes on playing while a question is read
  const int threads = (int)std::max(1u, std::min(4u, std::thread::hardware_concurrency() / 2));
  fEnc = OnnxRuntime::loaded()->open(fStore.pathOf(files()[0]), threads, err, true);
  if (!fEnc) return false;
  fDec = OnnxRuntime::loaded()->open(fStore.pathOf(files()[1]), threads, err, true);
  if (!fDec) return false;
  std::ifstream in(std::filesystem::u8path(fStore.pathOf(files()[2])), std::ios::binary);
  words = speechVocab(std::string(std::istreambuf_iterator<char>(in), {}));
  if (words.empty()) { err = "The speech model's word list is damaged."; return false; }
  return true;
}

bool Speech::prepare(const Progress& p, const std::atomic<bool>& cancel, std::string& err) {
  std::lock_guard<std::mutex> g(fM);
  return ready(p, cancel, err);
}

bool Speech::hear(const Audio& a, std::string& text, const Progress& p, const std::atomic<bool>& cancel, std::string& err) {
  std::lock_guard<std::mutex> g(fM);
  text.clear();
  err.clear();
  if (!ready(p, cancel, err)) return false;
  Audio m;
  m.sr = a.sr;
  m.ch = {mono(a)};
  // without a voice Whisper makes sentences up: silence is not given to it
  if (m.frames() < (size_t)(a.sr / 4) || peakOf(m) < .01) return true;
  ModelRun enc = encRun, dec = decRun;
  if (!enc) enc = [this](const std::vector<std::pair<std::string, const Tensor*>>& in, std::vector<Tensor>& o, std::string& e) { return fEnc->run(in, {"last_hidden_state"}, o, e); };
  if (!dec) dec = [this](const std::vector<std::pair<std::string, const Tensor*>>& in, std::vector<Tensor>& o, std::string& e) { return fDec->run(in, {"logits"}, o, e); };

  Tensor mel;
  mel.shape = {1, kSpeechMels, kSpeechFrames};
  mel.data = speechMel(resample(m, kSpeechSr, false).ch[0]);
  std::vector<Tensor> heard, out;
  if (!enc({{"input_features", &mel}}, heard, err) || heard.empty()) return false;

  std::vector<int> ids = {kStart};
  // the logits of the newest token
  auto step = [&]() -> const float* {
    Tensor in;
    in.shape = {1, (int64_t)ids.size()};
    in.ints.assign(ids.begin(), ids.end());
    if (!dec({{"input_ids", &in}, {"encoder_hidden_states", &heard[0]}}, out, err) || out.empty() || out[0].shape.size() != 3 ||
        out[0].shape[2] <= kNoTimes) {
      if (err.empty()) err = "The speech model gave no answer.";
      return nullptr;
    }
    return out[0].data.data() + (size_t)(out[0].shape[1] - 1) * (size_t)out[0].shape[2];
  };
  const float* l = step();  // which language
  if (!l) return false;
  ids.push_back(best(l, kFirstLang, kLastLang + 1));
  ids.push_back(kTranscribe);
  ids.push_back(kNoTimes);
  std::vector<int> said;
  while ((int)said.size() < kMostWords) {
    if (cancel) { err = "cancelled"; return false; }
    if (!(l = step())) return false;
    int w = best(l, 0, kEnd + 1);
    if (said.empty() && (w == kEnd || w == kSpace)) {  // it may not begin with nothing
      int second = 0;
      for (int k = 1; k < kEnd; ++k) if (k != kSpace && l[k] > l[second]) second = k;
      w = second;
    }
    if (w == kEnd) break;
    said.push_back(w);
    ids.push_back(w);
  }
  text = speechText(said, words);
  return true;
}

}  // namespace fn::ai
