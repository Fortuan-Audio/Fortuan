// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Find Instrument (find.h).
#include "ai/find.h"

#include <algorithm>
#include <cmath>

namespace fn::ai {

const std::vector<Instrument>& instruments() {
  static const std::vector<Instrument> v = {
    {"accordion", "Accordion", "aafcbe186aaec0489d28e388d9d1d3c12660c5640a8494bdaf3cbfee60c08c78"},
    {"acoustic-guitar", "Acoustic guitar", "fa386b2e7b1ea4f12b9b5c557444c0dc78648ef4ee299de2759d86457e182b3e"},
    {"back-vocal", "Backing vocals", "9e60a9057340574977b0f858084113d952ba4731a7bbe054bf49d1d5338ca9d9"},
    {"banjo", "Banjo", "7f9d0ad56db9289c767d41104156c2dce5b88631e05958bc78479b77e62e4f0d"},
    {"bass", "Bass", "b17600dd1c2027a72ab34180ff6191d3bdeb786db9fbb13c58337c33fc10163c"},
    {"bassoon", "Bassoon", "2d7329356a80027377e11d6d20c1c37a6b1c8a97e6fc502379142ba88773caae"},
    {"bells", "Bells", "6328f387259bb50ef12e36d3ef6cc5703520a0a89cd3bd743cf4f420f87701b8"},
    {"bowed_strings", "Strings", "598a644d78dd6a385140b2134733eef42d9525805a84d55f224c80a1ca39ff61"},
    {"brass", "Brass", "e7d7bf86a031f3253019ff9dc424485d8085946fc428ab66522c568ee17b8027"},
    {"cello", "Cello", "bb6600ebc4dfe1d896d221073d114f51902a0b385afa23503034b9e8befba62c"},
    {"clarinet", "Clarinet", "3c4ac033c03727943a491e05dc9c9aebbd92afc3d8e83b3484881e9ed3f3dde7"},
    {"congas", "Congas", "78885092a3fdf0f63f349ba34e8fa4ff1ef84959a7e94f544b437e2404af5287"},
    {"digital-piano", "Digital piano", "481c741ff36208c9b11860297ff5c9a502873662724d35a437bf64aaade890bd"},
    {"dobro", "Dobro", "a8b99b1b837f04200cbb5b99d33c0ea2ac46bb76424879385d8fc6dde8abfe0b"},
    {"double-bass", "Double bass", "731d7bcaae4ce02f5a19116c1b5c1004bfe7208d14cc6b93aaab2753c0302cfb"},
    {"drums", "Drums", "abfa64203417f0874aa3936320b1666364ef1badd917f5613a3017d0ea73c7a2"},
    {"electric-guitar", "Electric guitar", "cd506bfce9474f91a31001967f2c4935ce4e67f643da3df20d04058da927c553"},
    {"flute", "Flute", "65dfa1e2c093165812cbdf8945715e7f71566bc3a8196ecad3edce1d29bb2e45"},
    {"french-horn", "French horn", "484b9e68a962891daffb1d671f847509a7e6c7f72de42c445c774881dfe2c420"},
    {"glockenspiel", "Glockenspiel", "dc18ac41fb8e0e1cf2dcb290d67c9e2f7a295f380e91864eda9f3cc805015231"},
    {"guitar", "Guitar", "9e4524d60cc7eb01eae4048ecda6e3fbf9a9a404e12838f4ed58b8dfb733762d"},
    {"harmonica", "Harmonica", "90f9e794573c6492695efb18c5bd8967f28f7a1832aa9d237a2ebe53ffd7347c"},
    {"harp", "Harp", "5fde42f720b062391e5a62df3b0ab86244bb0a6471b4896db3677e88cbf90ef6"},
    {"harpsichord", "Harpsichord", "362f6c681a465aea21d3d4b8d8eba29e0e2ae41152bf0b8798201cfb00f32ee1"},
    {"hh", "Hi-hat", "94901a05d358f16b2de4064eec45f0947bb28bf239040a3fe79e2ae7fadd2984"},
    {"keys", "Keys", "4bc2bde8c5b26d5e22720304deace45dfeaffb2d02dc07922a8f2be17d82c844"},
    {"kick", "Kick", "ad914b83f9ef13bedf9608771f4f1a86174e27a84f7f235dc2d1dd91bab85fbc"},
    {"lead-vocal", "Lead vocal", "7622ef83040f3a1e683d4250af10bcc52ebc36f0b4188ff2101d23c6dae310ce"},
    {"mandolin", "Mandolin", "1a5589c6ee51a8f3f87f68e48aaf41792c31f63d5c0eaba497ae0ecd4bb6a675"},
    {"marimba", "Marimba", "559835d6525898228f1ebcfac770ed44185217e547159a3c0f836391637fc3e8"},
    {"oboe", "Oboe", "7de88790f82b86af910f943f5a31f30237c48997011e6123c5922449f2a22285"},
    {"organ", "Organ", "14c1c2a26fbd5061be85a31a170b6989ba296871895905ea6a1a048d200895ba"},
    {"percussion", "Percussion", "82187665185d51e6050b4d6afaf45e7acafd85d1eefffd86c47ac0aa601e089f"},
    {"piano", "Piano", "8e58ad544386136028ec1f5764bb95a235235492144112d94782ff1333905fe9"},
    {"saxophone", "Saxophone", "7027da3852828194f224f5f822582a38015b0afc452fe3e407229084c10de6a9"},
    {"sitar", "Sitar", "32683e3fcddebe1a5605fb5cffc76f8e89ec19d35f0ed49fe6f0f31476fd37d1"},
    {"snare", "Snare", "c4cde14867f1311836d4aa07649e39df4df43c4ba98780783fe96cd4fe8293bf"},
    {"strings", "Strings and pads", "2e8b76ff287f6127e1f3dd927b56946784d368d5a40e7f4f74b1373a647675c5"},
    {"synth", "Synth", "04749df7e2fab770a0d26bf9aa4850c1a6cd89547fc8bfe9c9d223602c0afb82"},
    {"tambourine", "Tambourine", "8e22d5e185ab3db1262f1fc6b98eff22d9f97fc6f6e7f381cacf4624e6b69ad2"},
    {"timpani", "Timpani", "a2f4813c366246f3af010340d9f1c7854bcb48e3187e51065dfaff34ca515b54"},
    {"toms", "Toms", "ceb45bbc16419363bb842484dadcc786a9ca290c4553c9eced0e98dc8f0f2458"},
    {"triangle", "Triangle", "8e3692157868c6c7d0d4d6f36be263ed363e01cf66e4c97a400acb8c05ca250f"},
    {"trombone", "Trombone", "f50d2e13e3e02cd74c3a5e084975d64a2a1f2090757c64495944a00823947f0d"},
    {"trumpet", "Trumpet", "47530e8c6ee14eb3f4469efc629b0a3942cfff062f3a7eb788cb15355fd7b724"},
    {"tuba", "Tuba", "0bb341f247101ba9e723a57089e0bdade930eab9fa09c349d1d36c3272bce34f"},
    {"ukulele", "Ukulele", "56eb5a2cb4c3a45be630c27b03815ead66e9a892922b84f9ac27eeb1fe0be2f0"},
    {"viola", "Viola", "41d47d879a45fe94bba0db01476cce5e93395b06c756b98463b1eda95a468354"},
    {"violin", "Violin", "43dd11a1816ba7c58d74f4de1a48ffc05b98fc499dfb24cf8e71c5ba729f2ada"},
    {"vocal", "Vocals", "917580ad6a1bab75d1b438db537ab98387839efb1809e5a50c78b7afdb96c8af"},
    {"wind", "Sax & Brass", "c2ae2f8b7aa777dba3596fa8a8c0aec42b1bf3c493ebdc9aaf2daeffcab9d025"},
    {"wind-chimes", "Wind chimes", "9bcb89de76916a44243e89ffd02051b527848afd8d2d618bd82e04de3bd861f3"},
    {"woodwind", "Woodwind", "9a1335d2cd21cd4fdd6964e7ab96c9e9776b2643644f763e2f59bb6c53d39060"},
  };
  return v;
}

uint32_t instrumentColor(const std::string& key) {
  static const uint32_t c[] = {0xff4cd6e0, 0xffe58fd0, 0xff8ea2ff, 0xffffb13d, 0xffa3e06a, 0xffff8f73, 0xffc58cff};  // colour: a part has the same colour in every theme
  size_t i = 0;
  while (i < instruments().size() && key != instruments()[i].key) ++i;
  return c[i % std::size(c)];
}

double findFrom(const Mark& m, double len) {
  const double all = kFindSamples / 44100.0;
  return std::clamp((m.t0 + m.t1 - all) / 2, 0.0, std::max(0.0, len - all));
}

bool findInstruments(const ModelRun& run, const Audio& a, const Mark& mark, std::vector<Audio>& out, std::vector<FoundPart>& found,
                     const std::function<void(double)>& p, const std::atomic<bool>& cancel, std::string& err) {
  const StemModel& m = *stemModel("find");
  const Stft S(m.nfft, m.hop, m.L);
  const size_t L = (size_t)m.L, len = std::min(L, a.frames()), before = (L - len) / 2, n = (size_t)S.F * (size_t)S.T;
  std::vector<float> x(L), xr(2 * n), xi(2 * n);
  for (size_t c = 0; c < 2; ++c) {
    std::fill(x.begin(), x.end(), 0.f);
    std::copy_n(c ? a.R() : a.L(), len, x.begin() + (long)before);
    S.forward(x.data(), xr.data() + c * n, xi.data() + c * n);
  }
  auto frame = [&](double t) { return std::clamp((int)std::lround((t * 44100 + (double)before) / m.hop), 0, S.T); };
  auto bin = [&](double f) { return std::clamp((int)std::lround(f * m.nfft / 44100), 0, S.F); };
  const int t0 = std::min(frame(mark.t0), S.T - 1), t1 = std::max(t0 + 1, frame(mark.t1)), f0 = std::min(bin(mark.f0), S.F - 1), f1 = std::max(f0 + 1, bin(mark.f1));
  double all = 0;
  for (size_t c = 0; c < 2; ++c)
    for (int f = f0; f < f1; ++f)
      for (int t = t0; t < t1; ++t) {
        const size_t s = c * n + (size_t)f * (size_t)S.T + (size_t)t;
        all += (double)xr[s] * xr[s] + (double)xi[s] * xi[s];
      }
  out.clear();
  found.clear();
  if (all < 1e-6) { err = "nothing sounds in the marked area"; return false; }

  const Tensor spec = packSpectrum(xr, xi, S.F, S.T);
  struct Best { FoundPart f; std::vector<float> re, im; };
  std::vector<Best> best;
  Tensor head;
  head.shape = {1};
  for (size_t i = 0; i < instruments().size(); ++i) {
    if (cancel) { err = "stopped"; return false; }
    head.ints = {(int64_t)i};
    std::vector<Tensor> r;
    if (!run({{"", &spec}, {"head", &head}}, r, err)) return false;
    if (r.empty() || r[0].count() < 4 * n) { err = "the model gave an unexpected shape"; return false; }
    Best b;
    b.re.resize(2 * n);
    b.im.resize(2 * n);
    maskSpectrum(r[0].data.data(), xr, xi, S.F, S.T, b.re.data(), b.im.data());
    double left = 0;
    for (size_t c = 0; c < 2; ++c)
      for (int f = f0; f < f1; ++f)
        for (int t = t0; t < t1; ++t) {
          const size_t s = c * n + (size_t)f * (size_t)S.T + (size_t)t;
          const double dr = xr[s] - b.re[s], di = xi[s] - b.im[s];
          left += dr * dr + di * di;
        }
    b.f = {instruments()[i].key, instruments()[i].name, 1 - left / all};
    if (b.f.share > .03) {
      best.insert(std::upper_bound(best.begin(), best.end(), b, [](const Best& q, const Best& w) { return q.f.share > w.f.share; }), std::move(b));
      if (best.size() > (size_t)kGuesses) best.pop_back();
    }
    if (p) p(.4 + .6 * (double)(i + 1) / (double)instruments().size());  // the first one waits for the shared part
  }
  for (Best& b : best) {
    Audio o;
    o.sr = 44100;
    for (size_t c = 0; c < 2; ++c) {
      S.inverse(b.re.data() + c * n, b.im.data() + c * n, x.data());
      o.ch.emplace_back(x.begin() + (long)before, x.begin() + (long)(before + len));
    }
    out.push_back(std::move(o));
    found.push_back(b.f);
  }
  return true;
}

}  // namespace fn::ai
