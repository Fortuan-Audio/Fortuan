// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a song file -> a loop for the pads (ctl/song_maker.h), with made-up songs whose speed, first beat and parts are known.
//   fortuan_native_song_maker_test                         the checks
//   fortuan_native_song_maker_test <song> <folder> [start] a real one, split by the app's own model (private audio stays here)
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>

#include "ai/ai.h"
#include "ai/stems.h"
#include "ai/unmix.h"
#include "ctl/own_song.h"
#include "ctl/song_maker.h"
#include "ctl/song_pads.h"
#include "samples/library.h"

using namespace fn;
namespace fs = std::filesystem;
static int gFails = 0, gChecks = 0;
static void check(bool c, const std::string& w) { ++gChecks; gFails += !c; std::printf("%s %s\n", c ? "ok  " : "FAIL", w.c_str()); }

struct Made { ai::Audio mix; std::vector<ai::Audio> stems; };
static Made made(double bpm, double first, double secs, bool kicks) {
  Made m;
  const double R = 44100, beat = R * 60 / bpm;
  const auto N = (size_t)(secs * R);
  auto none = [&] { ai::Audio a; a.sr = R; a.ch.assign(2, std::vector<float>(N, 0)); return a; };
  m.mix = none();
  for (int i = 0; i < 4; ++i) m.stems.push_back(none());
  std::mt19937 g(5);
  std::uniform_real_distribution<float> u(-1, 1);
  auto put = [&](int s, double at, double len, auto f) {
    for (long long i = 0; i < (long long)len; ++i) { const long long k = std::llround(at) + i; if (k >= 0 && k < (long long)N) { const float v = f((double)i); for (auto& c : m.stems[(size_t)s].ch) c[(size_t)k] += v; } }
  };
  for (int b = 0; first + b * beat < (double)N; ++b) {
    const double at = first + b * beat;
    if (kicks) put(0, at, .3 * beat, [&](double i) { return (float)(.5 * std::exp(-i / 3500) * std::sin(2 * 3.14159265 * (50 * i / R + 8 * (1 - std::exp(-i / 700)) * 700 / R * 6))); });
    put(0, at + beat / 2, .2 * beat, [&](double i) { return (float)(.12 * std::exp(-i / 900)) * u(g); });
    for (int q = 0; q < 4; ++q) put(1, at + q * beat / 4, .24 * beat, [&](double i) { return (float)(.2 * std::min(1., i / 200) * std::min(1., (.24 * beat - i) / 300) * std::sin(2 * 3.14159265 * 55 * std::pow(2, (b / 4 % 4) / 12.) * i / R)); });
    put(2, at, .98 * beat, [&](double i) { return (float)(.06 * std::min({1., i / 400, (.98 * beat - i) / 400}) * (std::sin(i * .0313 * (1 + b % 3 * .125)) + std::sin(i * .0470))); });
  }
  for (size_t c = 0; c < 2; ++c) for (size_t i = 0; i < N; ++i) { float s = 0; for (auto& x : m.stems) s += x.ch[c][i]; m.mix.ch[c][i] = s; }
  return m;
}

static bool aReal(int argc, char** argv) {
  smp::Pcm p;
  std::string err;
  if (!smp::decodeFile(argv[1], p, 1200, &err)) { std::printf("can't read it: %s\n", err.c_str()); return false; }
  ai::Audio a;
  a.sr = p.sr; a.ch = {p.L, p.R};
  a = ai::resample(a, 44100);
  auto http = ai::makePlatformHttp();
  ai::ModelStore store((fs::temp_directory_path() / "fn-models").string(), http.get());
#if defined(__APPLE__)
  ai::StemSplitter sp(store, "mac-arm64");
#elif defined(_WIN32)
  ai::StemSplitter sp(store, "win-x64");
#else
  ai::StemSplitter sp(store, "linux-x64");
#endif
  std::atomic<bool> stop{false};
  auto t0 = std::chrono::steady_clock::now();
  auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
  double splitAt = 0;
  ctl::SongGrid g;
  ctl::SongCut cut{fs::path(argv[2]).filename().string(), argc > 3 ? std::atof(argv[3]) : -1};
  const bool ok = ctl::makePadSong(a, cut, argv[2], [&](const ai::Audio& in, std::vector<ai::Audio>& out, std::string& e) {
    ai::SplitWant w; w.key = "n4";
    ai::SplitResult r;
    const double s = secs();
    if (!sp.split(w, in, r, [](const ai::SplitProgress&) {}, stop, e)) return false;
    splitAt = secs() - s;
    out = std::move(r.stems);
    return true;
  }, nullptr, stop, g, err);
  std::printf("%s %s: %.3f bpm, bar 1 at %.3f s, %d bars, kick %.1f; %.0f s, of these the split %.0f s\n", ok ? "ok" : "FAIL", err.c_str(), g.bpm, g.first / 44100, g.bars, g.steady, secs(), splitAt);
  return ok && ctl::readPadSong(argv[2], err);
}

int main(int argc, char** argv) {
  if (int code = 0; ai::splitChild(argc, argv, code)) return code;
  if (argc > 2) return aReal(argc, argv) ? 0 : 1;
  const std::string dir = (fs::temp_directory_path() / "fn-song-maker").string();
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir, ec);
  std::atomic<bool> stop{false};
  int k = 0;
  for (auto [bpm, first, secs, start, kicks] : {std::tuple{127., 9000., 40., -1., true}, {93.37, 20011., 45., 14., true}, {174., 500., 30., 9., true}, {120., 3000., 40., 10., false}, {128., 3000., 14., -1., true}}) {
    const Made m = made(bpm, first, secs, kicks);
    const std::string to = dir + "/song" + std::to_string(++k), who = std::to_string(bpm).substr(0, 6) + " bpm" + (kicks ? "" : ", no kick") + (secs < 20 ? ", short" : "");
    ctl::SongGrid g;
    std::string err;
    long long from = 0;
    const bool ok = ctl::makePadSong(m.mix, {"Song \"1\"", start}, to, [&](const ai::Audio& in, std::vector<ai::Audio>& out, std::string&) {
      for (from = 0; !std::equal(in.ch[0].begin() + 5000, in.ch[0].begin() + 9000, m.mix.ch[0].begin() + from + 5000, [](float a, float b) { return std::fabs(a - b) < 1e-4f; }); ++from) {}  // which piece it is
      for (auto& s : m.stems) { ai::Audio a; a.sr = 44100; for (auto& c : s.ch) a.ch.emplace_back(c.begin() + from, c.begin() + from + (long)in.frames()); out.push_back(std::move(a)); }
      return true;
    }, nullptr, stop, g, err);
    check(ok, who + ": a loop " + err);
    if (!ok) continue;
    const double beat = 44100 * 60 / bpm, off = std::remainder(g.first - first, beat);
    check(std::fabs(g.bpm - bpm) < .02, "  its speed: " + std::to_string(g.bpm));
    if (kicks) check(std::fabs(off) < 60, "  bar 1 begins on a beat (" + std::to_string(off) + " samples beside it)");
    check(start < 0 || std::fabs(g.first / 44100 - start) < beat / 44100, "  where it was asked for");
    const auto l = ctl::readPadSong(to, err);
    check(l && l->stems, "  the pads can read it " + err);
    if (!l) continue;
    long long wrong = 0;
    const auto& a = *l->stems;
    for (long long i = 0; i < a.frames; ++i) {
      float s = 0;
      for (auto& x : a.stem) s += x.l[(size_t)(a.pre + i)];
      wrong += std::lround(s * 32768) != std::lround(m.mix.ch[0][(size_t)(std::llround(g.first) + i)] * 32768);
    }
    // (the first sample is the piece's own rounding: it may lie one beside)
    if (wrong) { wrong = a.frames; for (int d = -1; d <= 1; ++d) { long long w = 0; for (long long i = 0; i < a.frames; ++i) { float s = 0; for (auto& x : a.stem) s += x.l[(size_t)(a.pre + i)]; w += std::lround(s * 32768) != std::lround(m.mix.ch[0][(size_t)(std::llround(g.first) + d + i)] * 32768); } wrong = std::min(wrong, w); } }
    check(wrong == 0, "  its parts are the song, sample for sample (" + std::to_string(wrong) + " wrong of " + std::to_string(a.frames) + ")");
    check(l->varied.size() > l->song.slices.size(), "  " + std::to_string(l->song.slices.size()) + " parts, " + std::to_string(l->varied.size()) + " variations");
    float top = 0;
    bool finite = true;
    for (auto& [id, v] : a.varied) for (float x : v.l) finite &= std::isfinite(x), top = std::max(top, std::fabs(x));
    check(finite && top < 1.6f, "  no variation is far louder than the song (" + std::to_string(top) + ")");
    int notes = 0, right = 0;
    for (auto& s : l->song.slices) if (s.kind == 4 && s.note >= 0) ++notes, right += s.note >= 33 && s.note <= 36;
    check(notes == g.bars * 16 && right > notes * 9 / 10, "  the bass notes are heard (" + std::to_string(right) + " of " + std::to_string(notes) + ")");
  }
  {
    ctl::SongGrid g;
    std::string err;
    const Made m = made(120, 0, 6, true);
    const bool ok = ctl::makePadSong(m.mix, {"x"}, dir + "/no", [](auto&, auto&, auto&) { return false; }, nullptr, stop, g, err);
    check(!ok && !err.empty() && !fs::exists(dir + "/no"), "six seconds are refused: " + err);
  }
  {  // your own song: its tracks and notes as they are, 2 bars ahead of an 8-beat loop at 120, in C major
    const double R = 44100, beat = R / 2;
    const size_t N = (size_t)(24 * beat);
    auto none = [&] { ai::Audio a; a.sr = R; a.ch.assign(2, std::vector<float>(N, 0)); return a; };
    auto put = [&](ai::Audio& a, double at, double len, double hz, double v) {
      for (size_t i = 0; i < (size_t)(len * beat); ++i) { const double t = (double)i / R; for (auto& c : a.ch) c[(size_t)((at + 8) * beat) + i] += (float)(v * std::exp(-t * 4) * std::min(1., (double)i / 60) * std::sin(2 * 3.14159265358979 * hz * t)); }
    };
    auto hz = [](int p) { return 440 * std::pow(2., (p - 69) / 12.); };
    std::vector<ctl::PadPart> P;
    P.push_back({"kick", "kick", none(), {}});
    P.push_back({"bass", "bass", none(), {}});
    P.push_back({"chords", "chord", none(), {}});
    P.push_back({"vocals", "vocal", none(), {}});
    P.push_back({"lead", "lead", none(), {{1, 1, 72}}});  // a note that makes no sound
    for (int b = 0; b < 8; ++b) { put(P[0].sound, b, .5, 55, .5); P[0].notes.push_back({(double)b, .25, 36}); }
    for (int i = 0; i < 8; ++i) { const int q = i % 4 == 3 ? 43 : 36; put(P[1].sound, i + .5, .45, hz(q), .3); P[1].notes.push_back({i + .5, .45, q}); }
    for (int i = 0; i < 4; ++i)  // C, F, C, G, strummed
      for (int k = 0; k < 3; ++k) { const int root = i == 1 ? 53 : i == 3 ? 55 : 48, q = root + (k == 1 ? 4 : k == 2 ? 7 : 0); put(P[2].sound, i * 2 + k * .02, 1.8, hz(q), .08); P[2].notes.push_back({i * 2 + k * .02, 1.8, q}); }
    for (int i = 0; i < 2; ++i) put(P[3].sound, i * 4, 3, hz(64), .1);
    ai::Audio mix = none();
    for (size_t c = 0; c < 2; ++c) for (size_t i = 0; i < N; ++i) { float v = 0; for (auto& p : P) v += p.sound.ch[c][i]; mix.ch[c][i] = v * .9f; }  // the Master turns it down
    std::string err;
    const ctl::PadGround g{"My Song Verse", 120, 8 * beat, 8, 0b101010110101};
    const bool ok = ctl::makePadParts(mix, P, g, dir + "/own", nullptr, stop, err);
    check(ok, "the open song: a loop " + err);
    const auto l = ok ? ctl::readPadSong(dir + "/own", err) : nullptr;
    check(l && l->stems && l->stems->stem.size() == 5, "  the tracks that sound, and the rest " + err);
    if (l && l->stems) {
      const auto& a = *l->stems;
      double off = 0;
      for (long long i = 0; i < a.frames; ++i) { double v = 0; for (auto& x : a.stem) v += x.l[(size_t)(a.pre + i)]; off = std::max(off, std::fabs(v - mix.ch[0][(size_t)(8 * beat) + (size_t)i])); }
      check(off < 1e-6, "  together they are the mix, finer than 16 bits (" + std::to_string(off * 1e6) + " millionths beside it)");
      int kicks = 0, bass = 0, chords = 0, beside = 0;
      std::vector<int> names;
      for (auto& s : l->song.slices) {
        if (s.kind == 0) ++kicks, beside += std::fabs(s.at - std::round(s.at)) > 1e-3;
        if (s.kind == 4) ++bass, beside += std::fabs(s.at - std::floor(s.at) - .5) > 1e-3 || (s.note != 36 && s.note != 43);
        if (s.kind == 5) ++chords, names.push_back(s.note);
        if (s.kind == 6) ++beside;
      }
      check(kicks == 8 && bass == 8 && chords == 4 && !beside, "  parts are the notes: " + std::to_string(kicks) + " kicks, " + std::to_string(bass) + " bass, " + std::to_string(chords) + " chords, " + std::to_string(beside) + " beside");
      check(names.size() == 4 && names[0] >= 128 && names[0] == names[2] && names[0] != names[1] && names[1] != names[3], "  the same chord is the same part, another chord another");
      check(!l->varied.empty(), "  " + std::to_string(l->varied.size()) + " variations");
    }
    check(!ctl::makePadParts(mix, P, {"x", 120, 2 * beat, 8, 0xfff}, dir + "/own2", nullptr, stop, err) && !fs::exists(dir + "/own2"), "  no bar ahead of it: refused");
    check(!ctl::makePadParts(none(), P, g, dir + "/own2", nullptr, stop, err) && !fs::exists(dir + "/own2"), "  silence: refused, " + err);
  }
  {  // a whole song: each part is read from the long files where the one before ends
    const double bpm = 127, beat = 44100 * 60 / bpm;
    ai::Audio all;
    all.sr = 44100; all.ch.assign(2, std::vector<float>((size_t)(30 * beat)));
    for (size_t i = 0; i < all.ch[0].size(); ++i) all.ch[0][i] = (float)(.3 * std::sin((double)i * .031)), all.ch[1][i] = (float)(.2 * std::sin((double)i * .017));
    ctl::OwnSound o;
    std::string err;
    o.mix = dir + "/mix.wav"; o.files = {dir + "/a.wav"};
    ai::writeWav(o.mix, all, err); ai::writeWav(o.files[0], all, err);
    o.before = 2 * beat / 44100;
    o.plan.bars = {{"One", 8, 8, bpm, 0}, {"Two", 16, 12, bpm, 8 * beat / 44100}};
    o.plan.parts.push_back({"lead", "lead", {{-1, 2, 60}, {7, 3, 62}, {9, 1, 64}}, false, "", ""});
    long long pos = 0;
    std::vector<float> got;
    bool ok = true;
    size_t notes[2] = {};
    for (size_t k = 0; k < 2; ++k) {
      ai::Audio mix;
      std::vector<ctl::PadPart> parts;
      ctl::PadGround g;
      ok &= ctl::readOwn(o, k, pos, mix, parts, g, err) && parts.size() == 1 && parts[0].sound.frames() == mix.frames();
      if (!ok) break;
      notes[k] = parts[0].notes.size();
      got.insert(got.end(), mix.ch[0].begin() + (long)g.first, mix.ch[0].begin() + (long)g.first + std::llround(g.beats * beat));
    }
    size_t wrong = 0;
    const auto from = (size_t)std::llround(2 * beat);
    for (size_t i = 0; i < got.size(); ++i) wrong += got[i] != all.ch[0][from + i];
    check(ok && !wrong && got.size() == (size_t)(std::llround(8 * beat) + std::llround(12 * beat)), "the parts of a whole song are the song without a seam (" + std::to_string(wrong) + " wrong) " + err);
    check(notes[0] == 2 && notes[1] == 2, "  each with its notes, one that rings over in both");
  }
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
