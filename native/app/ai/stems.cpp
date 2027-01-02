// Fortuan Native (task NUI stage 15): stem splitter (stems.h).
#include "ai/stems.h"

#include "ai/limits.h"
#include "ai/find.h"
#include "ai/unmix.h"

#include "../../dsp/al_fft.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>

namespace fn::ai {

namespace {
const std::string UB = "https://huggingface.co/Ryan5453/unblend/resolve/6a39938a4d3bf16e243ce826f2b9e76a8a18a4f7/";
const std::string KA = "https://huggingface.co/Project42/mel-band-roformer-karaoke-webgpu/resolve/e369d3adb9ee3118159ea7a2842f1d2d9cdc817d/";

ModelFile mf(const std::string& id, const std::string& url, const std::string& file, double mb, const std::string& lic) {
  ModelFile f;
  f.id = "stems/" + id;
  f.url = url;
  f.file = file;
  f.mb = mb;
  f.licence = lic;
  return f;
}
}  // namespace

const std::vector<StemModel>& stemModels() {
  static const std::vector<StemModel> M = [] {
    std::vector<StemModel> v;
    v.push_back({"um", "Unmix · up to 12 parts", "Several models in order", "Also sax, brass, strings, synth, kick and snare. Parts add up to your song.", "Split a song",
                 {"Vocals", "Drums", "Bass", "Guitar", "Piano", "Sax & Brass", "Other", "Kick", "Snare", "Toms", "Strings", "Synth"},
                 {0xffff6bb5, 0xfff5c84c, 0xff4c8dff, 0xffff9a3c, 0xffb583ff, 0xff4cd6e0, 0xff3ecf8e, 0xffff7d5c, 0xffffe08a, 0xffd9a441, 0xffe58fd0, 0xff8ea2ff}, 3});  // colour: a part has the same colour in every theme
    StemModel n4{"n4", "Balanced · 4 stems", "Demucs v4 by Meta", "A solid all-rounder: drums, bass, vocals and the rest.",
                 "Split a song", {"Drums", "Bass", "Other", "Vocals"}, {0xfff5c84c, 0xff4c8dff, 0xff3ecf8e, 0xffff6bb5}, 1};
    n4.file = mf("n4", "https://huggingface.co/StemSplitio/htdemucs-onnx/resolve/main/htdemucs_fp16weights.onnx",
                 "htdemucs_fp16weights.onnx", 166, "no licence for weights; author: research only");
    v.push_back(n4);
    StemModel n6{"n6", "Balanced · 6 stems", "Demucs v4 6s by Meta", "Adds guitar and piano. Guitar is usable; piano often has artifacts.",
                 "Split a song", {"Drums", "Bass", "Other", "Vocals", "Guitar", "Piano"},
                 {0xfff5c84c, 0xff4c8dff, 0xff3ecf8e, 0xffff6bb5, 0xffff9a3c, 0xffb583ff}, 1};
    n6.file = mf("n6", "https://huggingface.co/StemSplitio/htdemucs-6s-onnx/resolve/main/htdemucs_6s_fp16weights.onnx",
                 "htdemucs_6s_fp16weights.onnx", 136, "no licence for weights; author: research only");
    v.push_back(n6);
    StemModel vox{"vox", "Clean vocals", "Mel-Band RoFormer (Kim)", "The cleanest acapella and instrumental: for remixes, samples and backing tracks.",
                  "Split a song", {"Vocals", "Instrumental"}, {0xffff6bb5, 0xff3ecf8e}, 2};
    vox.file = mf("vox", UB + "melband_roformer_kim_fp32.onnx", "melband_roformer_kim_fp32.onnx", 902, "MIT");
    vox.L = 352800; vox.hop = 441; vox.ns = 1; vox.comp = true;
    v.push_back(vox);
    StemModel sw6{"sw6", "Best quality · 6 stems", "BS-RoFormer SW", "The cleanest drums and bass, plus guitar and piano. Bigger and slower.",
                  "Split a song", {"Bass", "Drums", "Other", "Vocals", "Guitar", "Piano"},
                  {0xff4c8dff, 0xfff5c84c, 0xff3ecf8e, 0xffff6bb5, 0xffff9a3c, 0xffb583ff}, 2};
    sw6.file = mf("sw6", UB + "bs_roformer_sw_fp32.onnx", "bs_roformer_sw_fp32.onnx", 668, "no licence stated for the weights");
    sw6.L = 588800; sw6.hop = 512; sw6.ns = 6;
    v.push_back(sw6);
    StemModel q{"quick", "Quick (sketch)", "Built in", "Instant and rough: for finding a loop or an idea. Other instruments leak in.",
                "Split a song", {"Drums", "Bass", "Vocals", "Other"}, {0xfff5c84c, 0xff4c8dff, 0xffff6bb5, 0xff3ecf8e}, 0};
    v.push_back(q);
    StemModel kar{"kar", "Karaoke: lead and backing vocals", "Mel-Band RoFormer karaoke (aufr33, viperx)",
                  "Splits a vocal into the lead and the backing vocals. Best on a vocal stem.", "Tools",
                  {"Lead vocal", "Backing vocals"}, {0xffff6bb5, 0xffc58cff}, 2};
    kar.file = mf("kar", KA + "model.onnx", "model.onnx", 876, "as published by aufr33 and viperx");
    kar.L = 352800; kar.hop = 441; kar.ns = 1; kar.comp = true; kar.kara = true;
    v.push_back(kar);
    return v;
  }();
  return M;
}

const StemModel* stemModel(const std::string& key) {
  for (auto& m : stemModels()) if (m.key == key) return &m;
  // instruments of the 53: one file each, the same graphs for all of them. "wind" is Sax & Brass and, in Unmix, all of them at once;
  // "one:<key>" is any of them alone, "find" all of them over a marked area (find.h)
  static const std::vector<StemModel> inst = [] {
    std::vector<StemModel> v;
    const std::string repo = "https://huggingface.co/noblebarkrr/", lic = "published in ZFTurbo's MIT repository, no separate licence stated for the weights";
    StemModel all{"", "", "BS-RoFormer, 53 instruments (ZFTurbo)", "", "", {}, {}, 2};
    all.L = 861 * 512; all.hop = 512; all.wind = true;
    for (const Instrument& i : instruments()) {
      StemModel w = all;
      const std::string key = i.key;
      w.key = "one:" + key;
      w.label = i.name;
      w.stems = {i.name};
      w.colors = {instrumentColor(key)};
      w.file = mf(key, repo + "BS-Roformer-MVSep-Mega-53-stems/resolve/0677941f9cdfd891a6bc3336229244e197035327/v1/bs_mega_53stem_" + key + "_mvsep.ckpt", key + ".ckpt", 74, lic);
      w.file.sha256 = i.sha256;
      v.push_back(w);
      static const char* const unmix[] = {"wind", "kick", "snare", "toms", "strings", "synth"};
      if (std::find(std::begin(unmix), std::end(unmix), key) == std::end(unmix)) continue;
      w.key = key;
      w.label = "Sax & Brass and more";
      w.stems = {"Sax & Brass", "Kick", "Snare", "Toms", "Strings", "Synth"};
      w.colors.clear();
      w.ns = 6;
      v.push_back(std::move(w));
    }
    all.key = "find";
    all.label = "Find Instrument";
    all.wind = false;
    all.finds = true;
    all.ns = kGuesses;
    all.stems.assign((size_t)kGuesses, "");
    all.file = mf("all53", repo + "mvsepless_resources/resolve/2e8af462e8023d2a458bc15f8daefa20111aeecd/bs_roformer/bs_mega_53stem_full_mvsep.ckpt", "all53.ckpt", 1306, lic);
    all.file.sha256 = "c62820893bbf86d4e734f966bd142d9157cfc8bb8e79e9d8f9ea553f3ff3519f";
    v.push_back(std::move(all));
    return v;
  }();
  for (auto& m : inst) if (m.key == key) return &m;
  static const StemModel fis = [] {
    StemModel f{"fis", "Vocals, drums and bass", "Stem Fission v1-Small (Meta)", "", "", {"Drums", "Bass", "Rest", "Vocals"},
                {0xfff5c84c, 0xff4c8dff, 0xff3ecf8e, 0xffff6bb5}, 2};  // colour: as in Unmix
    const std::string base = "https://huggingface.co/facebook/stem-fission/resolve/42d524af9997186360cc6a5dcc227c6100ac178a/";
    f.file = mf("fis", base + "stem-fission-v1-Small-encoder-da2aaa09.pt", "stem-fission-v1-Small-encoder-da2aaa09.pt", 1538, "MIT");
    f.file.sha256 = "da2aaa09c546e89a4cb7329797e0dc8c7430befb42652e62fe184f6b71b3ceee";
    f.file2 = mf("fis", base + "stem-fission-v1-Small-separator-967e9642.pt", "stem-fission-v1-Small-separator-967e9642.pt", 154, "MIT");
    f.file2.sha256 = "967e9642af28005e741453542be00846cccb0dbd58bff67c0164514f60ebcef3";
    f.L = 352800; f.hop = 441; f.ns = 4; f.fission = true;
    return f;
  }();
  return key == "fis" ? &fis : nullptr;
}

// ---- STFT
Stft::Stft(int nfft, int h, int len) : N(nfft), F(nfft / 2 + 1), T(1 + len / h), hop(h), L(len), P(nfft / 2) {
  w.resize(N);
  for (int i = 0; i < N; ++i) w[i] = 0.5 - 0.5 * std::cos(2 * kPi * i / N);
  env.assign((size_t)L + 2 * P + N, 0.0);
  for (int t = 0; t < T; ++t) for (int i = 0; i < N; ++i) env[(size_t)t * hop + i] += w[i] * w[i];
}

void Stft::forward(const float* x, float* re, float* im) const {
  const int PL = L + 2 * P;
  std::vector<double> pad((size_t)PL + N, 0.0);
  for (int i = 0; i < PL; ++i) {
    long j = i - P;
    if (L > 1) {
      const long p = 2L * (L - 1);
      j = ((j % p) + p) % p;
      if (j >= L) j = p - j;
    } else j = 0;
    pad[i] = x[j];
  }
  al::dsp::RealFft<double> fft(N);
  std::vector<double> x1(N);
  std::vector<std::complex<double>> b(F);
  for (int t = 0; t < T; ++t) {
    const size_t o = (size_t)t * hop;
    for (int i = 0; i < N; ++i) x1[i] = pad[o + i] * w[i];
    fft.forward(x1.data(), b.data());
    for (int f = 0; f < F; ++f) {
      re[(size_t)f * T + t] = (float)b[f].real();
      im[(size_t)f * T + t] = (float)b[f].imag();
    }
  }
}

void Stft::inverse(const float* re, const float* im, float* y) const {
  std::vector<double> acc((size_t)L + 2 * P + N, 0.0);
  al::dsp::RealFft<double> fft(N);
  std::vector<double> x1(N);
  std::vector<std::complex<double>> b(F);
  for (int t = 0; t < T; ++t) {
    for (int f = 0; f < F; ++f) b[f] = {re[(size_t)f * T + t], im[(size_t)f * T + t]};
    fft.inverse(b.data(), x1.data());
    const size_t o = (size_t)t * hop;
    for (int i = 0; i < N; ++i) acc[o + i] += x1[i] * w[i];
  }
  for (int i = 0; i < L; ++i) {
    const double e = env[(size_t)i + P];
    y[i] = (float)(e > 1e-11 ? acc[(size_t)i + P] / e : 0);
  }
}

// ---- HTDemucs: waveform chunks with linear cross-fades
bool StemSplitter::demucs(const StemModel& m, const ModelRun& run, const Audio& a, const std::vector<bool>& keep,
                          std::vector<Audio>& out, const std::function<void(double)>& p, const std::atomic<bool>& cancel,
                          std::string& err, int N) {
  const size_t total = a.frames(), OV = (size_t)N / 4, ST = (size_t)N - OV, nc = std::max<size_t>(1, (total + ST - 1) / ST);
  const int ns = (int)m.stems.size();
  out.assign(ns, Audio{});
  for (int k = 0; k < ns; ++k)
    if (keep.empty() || keep[k]) { out[k].sr = 44100; out[k].ch.assign(2, std::vector<float>(total, 0.f)); }
  std::vector<float> wt(total, 0.f), win((size_t)N, 1.f);
  for (size_t i = 0; i < OV; ++i) { win[i] = (float)i / OV; win[N - 1 - i] = (float)i / OV; }
  Tensor x;
  x.shape = {1, 2, N};
  x.data.resize((size_t)2 * N);
  for (size_t i = 0; i < nc; ++i) {
    if (cancel) { err = "stopped"; return false; }
    const size_t s0 = i * ST, e0 = std::min(s0 + N, total);
    if (e0 <= s0) break;
    const size_t cl = e0 - s0;
    std::fill(x.data.begin(), x.data.end(), 0.f);
    std::copy(a.L() + s0, a.L() + e0, x.data.begin());
    std::copy(a.R() + s0, a.R() + e0, x.data.begin() + N);
    std::vector<Tensor> res;
    if (!run({{"mix", &x}}, res, err)) return false;
    if (res.empty() || res[0].count() < (size_t)ns * 2 * N) { err = "the model gave an unexpected shape"; return false; }
    const float* st = res[0].data.data();
    for (int k = 0; k < ns; ++k) {
      if (out[k].ch.empty()) continue;
      for (int c = 0; c < 2; ++c) {
        const float* src = st + ((size_t)k * 2 + c) * N;
        float* D = out[k].ch[c].data() + s0;
        for (size_t s = 0; s < cl; ++s) D[s] += src[s] * win[s];
      }
    }
    for (size_t s = 0; s < cl; ++s) wt[s0 + s] += win[s];
    if (p) p((double)(i + 1) / nc);
  }
  for (auto& o : out)
    for (auto& c : o.ch)
      for (size_t s = 0; s < total; ++s) c[s] /= std::max(wt[s], 1e-8f);
  return true;
}

// ---- Stem Fission (Meta, MIT): chunks of 8 s, every second of the song heard twice, the song mirrored beyond both its ends
std::vector<float> fissionMel(const float* x, size_t n) {
  // 44100 -> 24000 (147 : 80): a windowed sinc, 6 zero crossings, cut at 99 %
  static const int O = 147, N = 80, W = 12, K = 2 * W + O;
  static const std::vector<double> ker = [] {
    std::vector<double> k((size_t)N * K);
    const double base = N * .99;
    for (int j = 0; j < N; ++j)
      for (int i = 0; i < K; ++i) {
        const double t = std::clamp((-(double)j / N + (double)(i - W) / O) * base, -6., 6.), c = std::cos(t * kPi / 12);
        k[(size_t)j * K + i] = (t == 0 ? 1 : std::sin(kPi * t) / (kPi * t)) * c * c * base / O;
      }
    return k;
  }();
  const size_t m = (n * N + O - 1) / O;
  std::vector<double> y(m);
  for (size_t i = 0; i < m; ++i) {
    const long a = (long)(i / N) * O - W;
    const double* k = &ker[(i % N) * K];
    for (int q = 0; q < K; ++q) if (const long p = a + q; p >= 0 && p < (long)n) y[i] += x[p] * k[q];
  }
  // magnitudes -> 128 bands of Slaney's mel scale, each of the same area -> logarithm
  const int F = 1024, H = 240, B = 128, pad = (F - H) / 2;
  static const std::vector<double> bank = [] {
    auto hz = [](double q) { return q < 15 ? q * 200 / 3 : 1000 * std::exp(std::log(6.4) / 27 * (q - 15)); };
    const double top = 15 + std::log(12.) * 27 / std::log(6.4);
    std::vector<double> b((size_t)(F / 2 + 1) * B);
    for (int j = 0; j < B; ++j) {
      const double lo = hz(top * j / (B + 1)), mid = hz(top * (j + 1) / (B + 1)), hi = hz(top * (j + 2) / (B + 1));
      for (int f = 0; f <= F / 2; ++f) {
        const double h = 12000. * f / (F / 2);
        b[(size_t)f * B + j] = std::max(0., std::min((h - lo) / (mid - lo), (hi - h) / (hi - mid))) * 2 / (hi - lo);
      }
    }
    return b;
  }();
  const int T = (int)(m / H);
  std::vector<float> out((size_t)T * B);
  al::dsp::RealFft<double> fft(F);
  std::vector<double> s(F), win(F);
  for (int i = 0; i < F; ++i) win[i] = .5 - .5 * std::cos(2 * kPi * i / F);
  std::vector<std::complex<double>> S(F / 2 + 1);
  for (int t = 0; t < T; ++t) {
    for (int i = 0; i < F; ++i) {
      long p = (long)t * H + i - pad;
      if (p < 0) p = -p;
      if (p >= (long)m) p = 2 * (long)m - 2 - p;
      s[i] = y[(size_t)std::clamp<long>(p, 0, (long)m - 1)] * win[i];
    }
    fft.forward(s.data(), S.data());
    double sum[B] = {};
    for (int f = 0; f <= F / 2; ++f) {
      const double a = std::sqrt(std::norm(S[f]) + 1e-9);
      for (int j = 0; j < B; ++j) sum[j] += a * bank[(size_t)f * B + j];
    }
    for (int j = 0; j < B; ++j) out[(size_t)t * B + j] = (float)((std::log(std::max(sum[j], 1e-5)) + 4.089994845986366) / 2.0242277159094813);
  }
  return out;
}

bool StemSplitter::fission(const StemModel& m, const ModelRun& run, const Audio& a, const std::vector<bool>& keep, std::vector<Audio>& out,
                           const std::function<void(double)>& p, const std::atomic<bool>& cancel, std::string& err, double step) {
  const Stft S(m.nfft, m.hop, m.L);
  const long total = (long)a.frames(), L = m.L, hop = std::max<long>(1, std::lround(L * std::clamp(step, .1, .9))), before = L - hop, fade = L / 10;
  const int F = S.F, T = S.T;
  const size_t n = (size_t)F * T;
  out.assign((size_t)m.ns, Audio{});
  for (int k = 0; k < m.ns; ++k)
    if (keep.empty() || (k < (int)keep.size() && keep[k])) { out[k].sr = 44100; out[k].ch.assign(2, std::vector<float>((size_t)total, 0.f)); }
  if (!total) return true;
  auto mirrored = [&](long q) {  // a place beyond an end is the same distance inside it
    if (total == 1) return 0L;
    const long per = 2 * (total - 1);
    q = ((q % per) + per) % per;
    return q >= total ? per - q : q;
  };
  std::vector<float> seg[2] = {std::vector<float>(L), std::vector<float>(L)}, mid(L), re(2 * n), im(2 * n), R(n), I(n), y(L), ws((size_t)total, 0.f);
  Tensor spec, mel;
  spec.shape = {1, 4, T, F};
  spec.data.resize(4 * n);
  const long count = (total + before + hop - 1) / hop;
  // the model wants left real, left imaginary, right real, right imaginary; its masks come with all real parts first
  for (long ci = 0; ci < count; ++ci) {
    if (cancel) { err = "stopped"; return false; }
    const long s0 = ci * hop - before;
    for (int c = 0; c < 2; ++c) {
      const float* X = c ? a.R() : a.L();
      for (long i = 0; i < L; ++i) seg[c][i] = X[mirrored(s0 + i)];
    }
    for (long i = 0; i < L; ++i) mid[i] = (seg[0][i] + seg[1][i]) / 2;
    mel.data = fissionMel(mid.data(), (size_t)L);
    mel.shape = {1, (int64_t)mel.data.size() / 128, 128};
    for (int c = 0; c < 2; ++c) {
      S.forward(seg[c].data(), re.data() + c * n, im.data() + c * n);
      for (int f = 0; f < F; ++f)
        for (int t = 0; t < T; ++t) {
          spec.data[2 * c * n + (size_t)t * F + f] = re[c * n + (size_t)f * T + t];
          spec.data[(2 * c + 1) * n + (size_t)t * F + f] = im[c * n + (size_t)f * T + t];
        }
    }
    std::vector<Tensor> r;
    if (!run({{"spec", &spec}, {"mel", &mel}}, r, err)) return false;
    if (r.empty() || r[0].count() < (size_t)m.ns * 4 * n) { err = "the model gave an unexpected shape"; return false; }
    const float* mk = r[0].data.data();  // [real, imaginary][stem][channel][time][frequency]
    const long from = std::max(0L, -s0), to = std::min(L, total - s0);
    auto weight = [&](long i) { return std::min({1.f, (float)(i + 1) / fade, (float)(L - i) / fade}); };
    for (int k = 0; k < m.ns; ++k) {
      if (out[k].ch.empty()) continue;
      for (int c = 0; c < 2; ++c) {
        const float *A = mk + ((size_t)k * 2 + c) * n, *B = A + (size_t)m.ns * 2 * n;
        for (int f = 0; f < F; ++f)
          for (int t = 0; t < T; ++t) {
            const size_t q = (size_t)f * T + t, o = (size_t)t * F + f;
            const float xr = re[c * n + q], xi = im[c * n + q];
            R[q] = xr * A[o] - xi * B[o];
            I[q] = xr * B[o] + xi * A[o];
          }
        S.inverse(R.data(), I.data(), y.data());
        for (long i = from; i < to; ++i) out[k].ch[c][s0 + i] += y[i] * weight(i);
      }
    }
    for (long i = from; i < to; ++i) ws[s0 + i] += weight(i);
    if (p) p((double)(ci + 1) / count);
  }
  for (auto& o : out) for (auto& c : o.ch) for (long s = 0; s < total; ++s) c[s] /= std::max(ws[s], 1e-8f);
  return true;
}

// ---- RoFormer family: spectrogram chunks every 3/4 segment, triangular weights (unblend's apply_model, shifts=0)
Tensor packSpectrum(const std::vector<float>& re, const std::vector<float>& im, int F, int T) {
  const size_t n = (size_t)F * T;
  Tensor inp;
  inp.shape = {1, T, 4 * F};
  inp.data.assign(4 * n, 0.f);
  for (int c = 0; c < 2; ++c)
    for (int f = 0; f < F; ++f)
      for (int t = 0; t < T; ++t) {
        const size_t s = c * n + (size_t)f * T + t, o = (size_t)t * 4 * F + ((size_t)2 * f + c) * 2;
        inp.data[o] = re[s];
        inp.data[o + 1] = im[s];
      }
  return inp;
}

void maskSpectrum(const float* mask, const std::vector<float>& re, const std::vector<float>& im, int F, int T, float* outRe, float* outIm) {
  for (int c = 0; c < 2; ++c)
    for (int f = 0; f < F; ++f)
      for (int t = 0; t < T; ++t) {
        const size_t s = c * (size_t)F * T + (size_t)f * T + t, q = ((size_t)t * 2 * F + (size_t)2 * f + c) * 2;
        outRe[s] = re[s] * mask[q] - im[s] * mask[q + 1];
        outIm[s] = re[s] * mask[q + 1] + im[s] * mask[q];
      }
}

bool StemSplitter::roformer(const StemModel& m, const ModelRun& run, const Audio& a, const std::vector<bool>& keep,
                            std::vector<Audio>& out, const std::function<void(double)>& p, const std::atomic<bool>& cancel,
                            std::string& err, double step) {
  Stft S(m.nfft, m.hop, m.L);
  const size_t total = a.frames(), Lc = (size_t)m.L, ST = (size_t)std::floor(Lc * std::clamp(step, .1, 1.));
  const int nso = m.comp ? 2 : m.ns, F = S.F, T = S.T;
  const size_t n = (size_t)F * T;
  std::vector<float> wt(Lc);
  const size_t half = Lc >> 1, pk = std::max(half, Lc - half);
  for (size_t i = 0; i < Lc; ++i) wt[i] = (float)((i < half ? i + 1 : Lc - i) / (double)pk);
  out.assign(nso, Audio{});
  for (int k = 0; k < nso; ++k)
    if (keep.empty() || (k < (int)keep.size() && keep[k])) { out[k].sr = 44100; out[k].ch.assign(2, std::vector<float>(total, 0.f)); }
  std::vector<float> ws(total, 0.f), y(Lc);
  std::vector<std::vector<float>> seg(2, std::vector<float>(Lc));
  Tensor xr, xi;
  xr.shape = xi.shape = {1, 2, F, T};
  xr.data.resize(2 * n);
  xi.data.resize(2 * n);
  std::vector<size_t> starts;
  for (size_t s = 0; s < total; s += ST) starts.push_back(s);
  if (starts.empty()) starts.push_back(0);
  for (size_t ci = 0; ci < starts.size(); ++ci) {
    if (cancel) { err = "stopped"; return false; }
    const size_t s0 = starts[ci], cl = std::min(Lc, total - s0), d = Lc - cl;
    const long a0 = (long)s0 - (long)(d >> 1);
    for (int c = 0; c < 2; ++c) {
      const float* X = c ? a.R() : a.L();
      for (size_t i = 0; i < Lc; ++i) {
        const long q = a0 + (long)i;
        seg[c][i] = q >= 0 && q < (long)total ? X[q] : 0.f;
      }
      S.forward(seg[c].data(), xr.data.data() + c * n, xi.data.data() + c * n);
    }
    std::vector<float> OR, OI;
    if (m.kara || m.wind) {
      const Tensor inp = packSpectrum(xr.data, xi.data, F, T);
      std::vector<Tensor> r;
      if (!run({{"", &inp}}, r, err)) return false;
      OR.resize(2 * n * m.ns);
      OI.resize(2 * n * m.ns);
      size_t at = 0;  // a mask for each stem that is kept, in their order
      for (int k = 0; k < m.ns; ++k) {
       if (m.wind && out[k].ch.empty()) continue;
       if (at >= r.size() || r[at].count() < 4 * n) { err = "the model gave an unexpected shape"; return false; }
       const float* mk = r[at++].data.data();
       float *RK = OR.data() + 2 * n * k, *IK = OI.data() + 2 * n * k;
       if (m.wind) { maskSpectrum(mk, xr.data, xi.data, F, T, RK, IK); continue; }
       for (int c = 0; c < 2; ++c)
        for (int f = 0; f < F; ++f)
          for (int t = 0; t < T; ++t) {
            const size_t s = c * n + (size_t)f * T + t;
            const size_t q = (((size_t)2 * f + c) * T + t) * 2;
            const float A = xr.data[s], B = xi.data[s], P = mk[q], V = mk[q + 1];
            RK[s] = A * P - B * V;
            IK[s] = A * V + B * P;
          }
      }
    } else {
      std::vector<Tensor> r;
      if (!run({{"spec_real", &xr}, {"spec_imag", &xi}}, r, err)) return false;
      if (r.size() < 2 || r[0].count() < (size_t)m.ns * 2 * n) { err = "the model gave an unexpected shape"; return false; }
      OR = std::move(r[0].data);
      OI = std::move(r[1].data);
    }
    for (int k = 0; k < nso; ++k) {
      if (out[k].ch.empty()) continue;
      for (int c = 0; c < 2; ++c) {
        if (m.comp && k == 1) {
          S.inverse(OR.data() + c * n, OI.data() + c * n, y.data());
          for (size_t i = 0; i < Lc; ++i) y[i] = seg[c][i] - y[i];
        } else {
          S.inverse(OR.data() + ((size_t)k * 2 + c) * n, OI.data() + ((size_t)k * 2 + c) * n, y.data());
        }
        float* D = out[k].ch[c].data();
        const size_t o = d >> 1;
        for (size_t i = 0; i < cl; ++i) D[s0 + i] += y[o + i] * wt[i];
      }
    }
    for (size_t i = 0; i < cl; ++i) ws[s0 + i] += wt[i];
    if (p) p((double)(ci + 1) / starts.size());
  }
  for (auto& o : out)
    for (auto& c : o.ch)
      for (size_t s = 0; s < total; ++s) c[s] /= std::max(ws[s], 1e-8f);
  return true;
}

// ---- Quick: harmonic/percussive split (median filters) + bands. Drums = percussive; Bass = harmonic below 160 Hz;
// Vocals = harmonic 180 Hz..6 kHz where left and right agree (the centre); Other = the rest.
void StemSplitter::quick(const Audio& a, const std::vector<bool>& keep, std::vector<Audio>& out, const std::atomic<bool>& cancel) {
  const int N = 2048, H = 512;
  const size_t total = a.frames();
  out.assign(4, Audio{});
  for (int k = 0; k < 4; ++k)
    if (keep.empty() || keep[k]) { out[k].sr = 44100; out[k].ch.assign(2, std::vector<float>(total, 0.f)); }
  if (!total) return;
  const int L = (int)std::max<size_t>(total, (size_t)N);
  Stft S(N, H, L);
  const int F = S.F, T = S.T;
  const size_t n = (size_t)F * T;
  std::vector<float> x(L), re[2], im[2];
  for (int c = 0; c < 2; ++c) {
    std::fill(x.begin(), x.end(), 0.f);
    std::copy(c ? a.R() : a.L(), (c ? a.R() : a.L()) + total, x.begin());
    re[c].resize(n);
    im[c].resize(n);
    S.forward(x.data(), re[c].data(), im[c].data());
  }
  std::vector<float> mag(n), hm(n), pm(n);
  for (size_t i = 0; i < n; ++i)
    mag[i] = std::hypot(re[0][i], im[0][i]) + std::hypot(re[1][i], im[1][i]);
  const int K = 8;
  std::vector<float> win;
  for (int f = 0; f < F && !cancel; ++f)
    for (int t = 0; t < T; ++t) {
      win.clear();
      for (int k = std::max(0, t - K); k <= std::min(T - 1, t + K); ++k) win.push_back(mag[(size_t)f * T + k]);
      std::nth_element(win.begin(), win.begin() + win.size() / 2, win.end());
      hm[(size_t)f * T + t] = win[win.size() / 2];
      win.clear();
      for (int k = std::max(0, f - K); k <= std::min(F - 1, f + K); ++k) win.push_back(mag[(size_t)k * T + t]);
      std::nth_element(win.begin(), win.begin() + win.size() / 2, win.end());
      pm[(size_t)f * T + t] = win[win.size() / 2];
    }
  const double hz = 44100.0 / N;
  std::vector<float> outR(n), outI(n), y(L);
  for (int k = 0; k < 4 && !cancel; ++k) {
    if (out[k].ch.empty()) continue;
    for (int c = 0; c < 2; ++c) {
      for (int f = 0; f < F; ++f) {
        const double fq = f * hz;
        for (int t = 0; t < T; ++t) {
          const size_t i = (size_t)f * T + t;
          const double h2 = (double)hm[i] * hm[i], p2 = (double)pm[i] * pm[i], mh = h2 / std::max(1e-12, h2 + p2), mp = 1 - mh;
          const double dl = std::hypot(re[0][i] - re[1][i], im[0][i] - im[1][i]), centre = 1 - std::min(1.0, dl / std::max(1e-9, (double)mag[i]));
          const double bass = fq < 160 ? mh : 0, vocal = (fq >= 180 && fq < 6000) ? mh * centre * centre : 0;
          double g = k == 0 ? mp : k == 1 ? bass : k == 2 ? vocal : std::max(0.0, 1 - mp - bass - vocal);
          outR[i] = (float)(re[c][i] * g);
          outI[i] = (float)(im[c][i] * g);
        }
      }
      S.inverse(outR.data(), outI.data(), y.data());
      std::copy(y.begin(), y.begin() + total, out[k].ch[c].begin());
    }
  }
}

// ---- the whole thing
bool StemSplitter::ready(const SplitWant& w, double* mb) const {
  double need = 0;
  const auto models = modelsFor(w);
  for (auto* m : models) if (!haveModel(fStore, *m)) need += m->file.mb + m->file2.mb;
  const ModelFile rt = ModelStore::onnxRuntime(fPlat);
  if (!models.empty() && !fStore.installed(rt)) need += rt.mb;
  if (mb) *mb = need;
  return need == 0;
}

bool StemSplitter::split(const SplitWant& w, const Audio& in, SplitResult& out, const std::function<void(const SplitProgress&)>& prog,
                         const std::atomic<bool>& cancel, std::string& err) {
  const StemModel* m = stemModel(w.key);
  if (!m) { err = "unknown model " + w.key; return false; }
  const auto t0 = std::chrono::steady_clock::now();
  auto say = [&](const char* ph, double f, double mb = 0, int step = 0, int steps = 1) { if (prog) prog({ph, f, mb, step, steps}); };
  const Audio a = resample(stereo(in), 44100);
  out.names = m->stems;
  const auto models = modelsFor(w);
  if (m->family == 0) {
    quick(a, w.keep, out.stems, cancel);
  } else if (models.empty()) {
    out.stems.assign(m->stems.size(), Audio{});  // only Other was asked for: the song itself
  } else {
    SplitFiles files;
    const ModelFile rt = ModelStore::onnxRuntime(fPlat);
    if (!fStore.installed(rt)) say("runtime", 0);
    if (!fStore.fetch(rt, [&](double f, double mb) { say("runtime", f, mb); }, cancel, err)) return false;
    files.runtime = fStore.pathOf(rt);
    for (auto* q : models) {
      if (!haveModel(fStore, *q)) {
        say("download", 0);
        for (auto* one : {&q->file, &q->file2})
          if (!one->url.empty() && !fStore.fetch(*one, [&](double f, double mb) { say("download", f, mb); }, cancel, err)) return false;
        if (cancel) { err = "stopped"; return false; }
      }
      const std::string path = fStore.pathOf(q->file), folder = path.substr(0, path.find_last_of("/\\"));
      if (q->wind && !haveModel(fStore, *q) && !unpackWind(path, q->key, folder, err)) return false;
      if (q->finds && !haveModel(fStore, *q) && !unpackAll(path, fStore.root() + "/stems", cancel, err)) return false;
      if (q->fission && !layFission(folder, err)) return false;
    }
    files.models = modelPaths(fStore, models);
    say("load", 0);
    const std::string program = ownProgram();
    if (program.empty()) { err = "this build cannot run models"; return false; }
    static std::atomic<int> count{0};
    const std::string folder = fStore.root() + "/split-work-" + std::to_string(++count) + "-" +
                               std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    if (!runSplitApart(program, folder, w, files, a, out.stems, [&](int k, int n, double f) { say("run", f, 0, k, n); }, cancel, err, &out.found)) return false;
    if (m->finds) {
      out.stems.resize(out.found.size());
      out.names.clear();
      for (auto& f : out.found) out.names.push_back(f.name);
    }
    if (m->finds || m->key.rfind("one:", 0) == 0) for (auto& s : out.stems) if (!s.ch.empty() && s.sr != in.sr) s = resample(s, in.sr);
  }
  if (m->key == "um" && (w.keep.empty() || w.keep[kOther])) {
    // Other at the song's own rate: what is left once every wanted part is taken away, so together they are the song again
    Audio rest = stereo(in);
    for (auto& s : out.stems) {
      if (s.ch.empty()) continue;
      s = resample(s, in.sr);
      for (size_t c = 0; c < 2; ++c) {
        s.ch[c].resize(rest.ch[c].size(), 0.f);
        for (size_t i = 0; i < rest.ch[c].size(); ++i) rest.ch[c][i] -= s.ch[c][i];
      }
    }
    out.stems[kOther] = std::move(rest);
  }
  out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  if (m->key == "um" && !w.keep.empty())
    for (int p : {kKick, kSnare, kToms}) if (p < (int)w.keep.size() && w.keep[(size_t)p]) out.names[kDrums] = "Rest of drums";
  say("done", 1);
  if (cancel) err = "stopped";
  return !cancel;
}

}  // namespace fn::ai
