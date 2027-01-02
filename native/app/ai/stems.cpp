// Fortuan Native (task NUI stage 15): stem splitter (stems.h).
#include "ai/stems.h"

#include "ai/limits.h"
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
    v.push_back({"um", "Unmix · 7 parts", "Several models in order", "Also takes out sax and brass. Parts add up to your song.", "Split a song",
                 {"Vocals", "Drums", "Bass", "Guitar", "Piano", "Sax & Brass", "Other"},
                 {0xffff6bb5, 0xfff5c84c, 0xff4c8dff, 0xffff9a3c, 0xffb583ff, 0xff4cd6e0, 0xff3ecf8e}, 3});  // colour: a part has the same colour in every theme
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
  static const StemModel wind = [] {
    StemModel w{"wind", "Sax & Brass", "BS-RoFormer, 53 instruments (ZFTurbo)", "", "", {"Sax & Brass", "Rest"}, {0xff4cd6e0, 0xff3ecf8e}, 2};  // colour: as in Unmix
    w.file = mf("wind", "https://huggingface.co/noblebarkrr/BS-Roformer-MVSep-Mega-53-stems/resolve/0677941f9cdfd891a6bc3336229244e197035327/v1/bs_mega_53stem_wind_mvsep.ckpt",
                "wind.ckpt", 74, "published in ZFTurbo's MIT repository, no separate licence stated for the weights");
    w.file.sha256 = "c2ae2f8b7aa777dba3596fa8a8c0aec42b1bf3c493ebdc9aaf2daeffcab9d025";
    w.L = 861 * 512; w.hop = 512; w.ns = 1; w.comp = true; w.wind = true;
    return w;
  }();
  return key == "wind" ? &wind : nullptr;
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

// ---- RoFormer family: spectrogram chunks every 3/4 segment, triangular weights (unblend's apply_model, shifts=0)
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
      Tensor inp;
      inp.shape = {1, T, 4 * F};
      inp.data.assign(4 * n, 0.f);
      for (int c = 0; c < 2; ++c)
        for (int f = 0; f < F; ++f)
          for (int t = 0; t < T; ++t) {
            const size_t s = c * n + (size_t)f * T + t, o = (size_t)t * 4 * F + ((size_t)2 * f + c) * 2;
            inp.data[o] = xr.data[s];
            inp.data[o + 1] = xi.data[s];
          }
      std::vector<Tensor> r;
      if (!run({{"", &inp}}, r, err)) return false;
      if (r.empty() || r[0].count() < 4 * n) { err = "the model gave an unexpected shape"; return false; }
      const float* mk = r[0].data.data();
      OR.resize(2 * n);
      OI.resize(2 * n);
      for (int c = 0; c < 2; ++c)
        for (int f = 0; f < F; ++f)
          for (int t = 0; t < T; ++t) {
            const size_t s = c * n + (size_t)f * T + t;
            const size_t q = m.wind ? ((size_t)t * 2 * F + (size_t)2 * f + c) * 2 : (((size_t)2 * f + c) * T + t) * 2;
            const float A = xr.data[s], B = xi.data[s], P = mk[q], V = mk[q + 1];
            OR[s] = A * P - B * V;
            OI[s] = A * V + B * P;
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
  for (auto* m : models) if (!haveModel(fStore, *m)) need += m->file.mb;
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
        if (!fStore.fetch(q->file, [&](double f, double mb) { say("download", f, mb); }, cancel, err)) return false;
        if (cancel) { err = "stopped"; return false; }
      }
      std::string path = fStore.pathOf(q->file);
      if (q->wind) {
        path = path.substr(0, path.find_last_of("/\\"));
        if (!haveModel(fStore, *q) && !unpackWind(fStore.pathOf(q->file), path, err)) return false;
      }
      files.models.push_back({q->key, path});
    }
    say("load", 0);
    const std::string program = ownProgram();
    if (program.empty()) { err = "this build cannot run models"; return false; }
    static std::atomic<int> count{0};
    const std::string folder = fStore.root() + "/split-work-" + std::to_string(++count) + "-" +
                               std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    if (!runSplitApart(program, folder, w, files, a, out.stems, [&](int k, int n, double f) { say("run", f, 0, k, n); }, cancel, err)) return false;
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
  say("done", 1);
  if (cancel) err = "stopped";
  return !cancel;
}

}  // namespace fn::ai
