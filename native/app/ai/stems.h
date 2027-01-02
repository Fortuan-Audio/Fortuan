// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 15): the stem splitter with the page's model drop-down (task SGM, six choices):
//   um   Unmix · 7 parts          several models in order (unmix.h)
//   n4   Balanced · 4 stems       HTDemucs v4 (Meta)              waveform in/out, 7.8 s chunks, 25 % linear cross-fades
//   n6   Balanced · 6 stems       HTDemucs v4 6s (Meta)
//   vox  Clean vocals             Mel-Band RoFormer Kim           spectrogram in/out (unblend's ONNX contract)
//   sw6  Best quality · 6 stems   BS-RoFormer SW
//   quick Quick (sketch)          built in (no model): harmonic/percussive split + bands
//   wind (inside um)              BS-RoFormer, 53 instruments (ZFTurbo): its head for wind instruments
//   fis  (inside um)              Stem Fission v1-Small (Meta): the cleanest vocals, drums and bass
//   find, one:cello (inside Find Instrument, find.h): the same model, any of its instruments
//   kar  Karaoke: lead / backing  Mel-Band RoFormer karaoke (aufr33, viperx): one complex mask over the input
// Native runs the models on the CPU through ONNX Runtime (onnx.h), always the fp32 files of the RoFormer models (the page
// needed WebGPU for them; ONNX Runtime on the CPU has no 4 GB limit). The STFT/iSTFT and chunking follow the page
// (index.html sgmSetup/sgmStft/sgmIstft/sgmSep, HTDemucs worker NEUW); not bit for bit (Ilja 21 Dec: it must work).
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "ai/audio.h"
#include "ai/models.h"
#include "ai/onnx.h"

namespace fn::ai {

struct StemModel {
  std::string key, label, model, best, group;
  std::vector<std::string> stems;
  std::vector<uint32_t> colors;  // ARGB
  int family = 0;                // 0 built in, 1 HTDemucs (waveform), 2 RoFormer (spectrogram)
  ModelFile file;                // what to download (family 1/2)
  // RoFormer: segment samples, FFT size, hop; ns = graph stems; comp = the graph gives stem 0, 'rest' = mix - stem 0;
  // kara = the karaoke file's packed input and complex-mask output
  int L = 0, nfft = 2048, hop = 512, ns = 1;
  bool comp = false, kara = false;
  bool wind = false;             // an instrument of the 53: packed input like kara, a mask of the same shape for each one that is asked for
  bool fission = false;          // two graphs: one listens to a picture of the sound, the other masks the spectrogram with it
  ModelFile file2;               // fission: the second one's weights
  bool finds = false;            // all 53 instruments say how much of a marked sound is theirs
};

const std::vector<StemModel>& stemModels();  // in the drop-down's order
const StemModel* stemModel(const std::string& key);  // also those that only work inside Unmix

struct Mark { double t0 = 0, t1 = 0, f0 = 20, f1 = 20000; };  // seconds of the sound, Hz
struct FoundPart { std::string key, name; double share = 0; };    // an instrument and how much of the marked sound it explains, 0..1

struct SplitWant {
  std::string key = "um";
  std::vector<bool> keep;   // per stem, empty = all
  int quality = 1;          // Unmix: 0 Fast, 1 Balanced, 2 High
  std::vector<int> order;   // Unmix: own order of the parts (without Other), empty = the usual one, which measured cleanest
  Mark mark;                // find: where the instrument stands out
};

struct SplitProgress {
  std::string phase;  // "runtime", "download", "load", "run", "done"
  double frac = 0, mb = 0;
  int step = 0, steps = 1;  // run: which model of how many
};

struct SplitResult {
  std::vector<Audio> stems;      // one per model stem (empty Audio where not kept)
  std::vector<std::string> names;
  double seconds = 0;            // how long the split took
  std::vector<FoundPart> found;      // find: what each of the stems is
};

// The model step for tests and the real thing: takes a chunk's inputs, returns the outputs (named like the graph's).
using ModelRun = std::function<bool(const std::vector<std::pair<std::string, const Tensor*>>&, std::vector<Tensor>&, std::string&)>;

class StemSplitter {
 public:
  StemSplitter(ModelStore& store, std::string platform) : fStore(store), fPlat(std::move(platform)) {}
  // Blocking (job thread). Downloads the runtime and the models on first use, then works in a program of its own (unmix.h).
  bool split(const SplitWant& want, const Audio& in, SplitResult& out, const std::function<void(const SplitProgress&)>& prog,
             const std::atomic<bool>& cancel, std::string& err);
  bool ready(const SplitWant& want, double* mb = nullptr) const;  // everything is on this computer; mb = what is still to come
  // The pieces, public for tests (run = a fake model):
  static bool demucs(const StemModel& m, const ModelRun& run, const Audio& in44, const std::vector<bool>& keep,
                     std::vector<Audio>& out, const std::function<void(double)>& p, const std::atomic<bool>& cancel,
                     std::string& err, int chunk = 343980);
  static bool roformer(const StemModel& m, const ModelRun& run, const Audio& in44, const std::vector<bool>& keep,
                       std::vector<Audio>& out, const std::function<void(double)>& p, const std::atomic<bool>& cancel,
                       std::string& err, double step = .75);
  static bool fission(const StemModel& m, const ModelRun& run, const Audio& in44, const std::vector<bool>& keep,
                      std::vector<Audio>& out, const std::function<void(double)>& p, const std::atomic<bool>& cancel,
                      std::string& err, double step = .5);
  static void quick(const Audio& in44, const std::vector<bool>& keep, std::vector<Audio>& out, const std::atomic<bool>& cancel);

 private:
  ModelStore& fStore;
  std::string fPlat;
};

// STFT the page's way (reflect padding, centred frames, Hann, irfft ignoring DC/Nyquist imaginary parts). Public for tests.
struct Stft {
  Stft(int nfft, int hop, int L);
  int N, F, T, hop, L, P;
  std::vector<double> w, env;
  void forward(const float* x, float* re, float* im) const;    // x: L samples -> re/im [F*T] (f-major)
  void inverse(const float* re, const float* im, float* y) const;  // -> y: L samples
};

// What Stem Fission's listening graph sees: both channels' middle at 24 kHz as 128 mel bands, 100 pictures a second.
// at44: any length of samples at 44100 Hz; out = samples * 80 / 147 / 240 rows of 128. Public for tests.
std::vector<float> fissionMel(const float* at44, size_t n);

// The 53 instruments' model reads both channels' spectrum (2 x F x T each, f-major) woven together, and gives one complex mask.
Tensor packSpectrum(const std::vector<float>& re, const std::vector<float>& im, int F, int T);
void maskSpectrum(const float* mask, const std::vector<float>& re, const std::vector<float>& im, int F, int T, float* outRe, float* outIm);

}  // namespace fn::ai
