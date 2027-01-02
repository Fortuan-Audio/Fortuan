// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a song played from the Push (ctl/song_pads.h, ctl/push1_song.cpp): from the MIDI message to the samples, with a
// made-up loop. FN_PAD_SONG=<folder> runs the same with a real one (private audio, never in the repository).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <utility>

#include "clipfx/audio.h"
#include "ctl/hub.h"
#include "ctl/push1.h"
#include "ctl/push_wave.h"
#include "ctl/song_pads.h"

namespace fs = std::filesystem;
using namespace fn;
using namespace fn::ctl;

static std::string madeSong(const fs::path& dir) {
  fs::create_directories(dir);
  fs::remove(dir / "map.json");
  const int beat = 22050, frames = beat * 8;
  clipfx::Buf kick, bass, var;
  kick.sr = bass.sr = var.sr = 44100;
  kick.ch.assign(2, std::vector<float>((size_t)frames)); bass = kick;
  var.ch.assign(2, std::vector<float>((size_t)beat));
  std::string slices;
  for (int b = 0; b < 8; ++b) {
    for (int i = 0; i < beat; ++i) {
      const double t = i / 44100.;
      const float k = (float)(.6 * std::sin(330 * t) * std::exp(-t * 14)), s = i < beat / 2 ? 0 : (float)(.3 * std::sin((400 + 30 * b) * (t - .25)) * std::exp(-(t - .25) * 4));
      for (int c = 0; c < 2; ++c) { kick.ch[(size_t)c][(size_t)(b * beat + i)] = k; bass.ch[(size_t)c][(size_t)(b * beat + i)] = s; if (!b) var.ch[(size_t)c][(size_t)i] = -k; }
    }
    const std::string at = std::to_string(b), half = at + ".5", next = std::to_string(b + 1);
    slices += std::string(b ? "," : "") + "{\"id\":" + std::to_string(3 * b) + ",\"stem\":\"kick\",\"from\":" + at + ",\"to\":" + next + ",\"note\":null,\"kind\":\"kick\",\"gain\":0.6,\"hold\":null}" +
              ",{\"id\":" + std::to_string(3 * b + 1) + ",\"stem\":\"bass\",\"from\":" + at + ",\"to\":" + half + ",\"note\":null,\"kind\":\"bass\",\"gain\":0.0,\"hold\":null}" +
              ",{\"id\":" + std::to_string(3 * b + 2) + ",\"stem\":\"bass\",\"from\":" + half + ",\"to\":" + next + ",\"note\":33,\"kind\":\"bass\",\"gain\":0.3,\"hold\":[100,900,0.9]}";
  }
  clipfx::writeWav((dir / "kick.wav").string(), kick);
  clipfx::writeWav((dir / "bass.wav").string(), bass);
  clipfx::writeWav((dir / "v.wav").string(), var);
  std::ofstream(dir / "song.json") << "{\"bpm\":120,\"loop\":{\"samples\":" << frames << ",\"preSamples\":0,\"leadSamples\":0,\"sr\":44100},\"sections\":[{\"id\":\"A\",\"from\":0,\"to\":8}],"
                                   << "\"stems\":[{\"id\":\"kick\",\"file\":\"kick.wav\"},{\"id\":\"bass\",\"file\":\"bass.wav\"}],\"slices\":[" << slices << "]}";
  std::ofstream(dir / "variations.json") << "[{\"id\":1000,\"of\":0,\"file\":\"v.wav\",\"kind\":\"kick\",\"amount\":0.5,\"hold\":null},{\"id\":1001,\"of\":0,\"file\":\"gone.wav\",\"kind\":\"kick\",\"amount\":0.7,\"hold\":null}]";
  return dir.string();
}

void songPadsChecks(Model& model, const std::string& out, const std::function<void(bool, const std::string&)>& check) {
  const char* own = std::getenv("FN_PAD_SONG");
  const std::string dir = own ? own : madeSong(fs::path(out) / "made song");
  double now = 1;
  auto vm = std::make_unique<VirtualMidi>();
  VirtualMidi& m = *vm;
  Hub hub(std::move(vm), model, nullptr, [&] { return now; });
  m.plug({"in:p1", "Ableton Push Live Port", "Ableton", true, false}, {"out:p1", "Ableton Push Live Port", "Ableton", false, false});
  Push1* p = hub.push();
  check(p != nullptr, "song on the pads: a Push");
  if (!p) return;
  SongPads& s = hub.songPads();
  auto cc = [&](int n, int v) { m.inject("in:p1", {0xB0, (uint8_t)n, (uint8_t)v}); };
  auto press = [&](int n) { cc(n, 127); cc(n, 0); };
  auto pad = [&](int i) { m.inject("in:p1", {0x90, (uint8_t)(36 + i), 100}); m.inject("in:p1", {0x80, (uint8_t)(36 + i), 0}); };
  cc(p1::Shift, 127); press(p1::User); cc(p1::Shift, 0);
  check(p->songOn() && p->lcd()[2].find("No song yet") != std::string::npos, "Shift + User opens it; without a song it says so");
  s.open(dir);
  for (int i = 0; i < 2000 && s.loading(); ++i) { s.tick(); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
  hub.tick();
  hub.appChanged();
  check(s.ready(), "the loop is read (" + s.error() + ")");
  if (!s.ready()) return;
  const auto loop = s.deck().loop();
  const auto& a = *loop->stems;
  const int turn = (int)a.frames;
  std::vector<float> L, R;
  // seconds of sound in blocks of 64, what is due is played just before it would sound; the app looks 25 times a second
  auto run = [&](double turns, const std::vector<std::pair<double, int>>& at) {
    const double fpb = a.rate * 60 / loop->song.bpm;
    const int frames = (int)(turns * turn) / 64 * 64;
    L.assign((size_t)frames, 0); R = L;
    size_t k = 0;
    double next = now;
    for (int i = 0; i < frames; i += 64) {
      while (k < at.size() && at[k].first * fpb <= i + 32) pad(at[k++].second);
      s.deck().mix(&L[(size_t)i], &R[(size_t)i], 64, a.rate, 0);
      now += 64 / a.rate;
      if (now >= next) { next = now + .04; hub.tick(); }
    }
  };
  // the hand: one pad per part and kind (a note of its own does not get one)
  std::map<std::pair<int, int>, int> of;
  std::vector<std::pair<double, int>> hand;
  static const int places[] = {0, 1, 9, 2, 16, 17, 18, 24};
  for (int round = 0; round < 2; ++round)
    for (auto& x : loop->song.slices) {
      if (x.gain < .03f) continue;
      const auto key = std::make_pair(x.stem, x.kind);
      if (!of.count(key)) { const int n = (int)of.size(); of[key] = places[n & 7]; }
      hand.push_back({x.at + round * loop->song.len, of[key]});
    }
  std::sort(hand.begin(), hand.end());
  hand.erase(std::unique(hand.begin(), hand.end()), hand.end());
  auto differ = [&](int from, bool say = false) {
    int n = 0, a0 = -1, a1 = 0;
    float most = 0;
    for (int i = from; i < std::min((int)L.size(), turn - 200); ++i) {
      float l = 0, r = 0;
      for (auto& x : a.stem) { l += x.l[(size_t)(a.pre + i)]; r += (x.r.empty() ? x.l : x.r)[(size_t)(a.pre + i)]; }
      if (l == L[(size_t)i] && r == R[(size_t)i]) continue;
      ++n; most = std::max({most, std::fabs(l - L[(size_t)i]), std::fabs(r - R[(size_t)i])});
      if (say && (a0 < 0 || i > a1 + 100)) std::printf("     differs from beat %.4f\n", i / (a.rate * 60 / loop->song.bpm));
      if (a0 < 0) a0 = i;
      a1 = i;
    }
    if (say && n) std::printf("     by at most %g, to beat %.4f\n", most, a1 / (a.rate * 60 / loop->song.bpm));
    return n;
  };
  press(p1::Play);
  check(s.deck().playing(), "Play starts the loop");
  {
    const auto bar = stripPicture(StripShows::Bar, .5f), level = stripPicture(StripShows::Level, .5f), dot = stripPicture(StripShows::Dot, 1.f),
               left = stripPicture(StripShows::Middle, 0.f), even = stripPicture(StripShows::Middle, .5f);
    check(bar[0] == 3 && bar[11] == 3 && bar[12] == 0, "strip: an amount is lit from the bottom");
    check(level[0] == 1 && level[11] == 3 && level[12] == 0, "strip: a volume is a dim column with a bright top");
    check(dot[23] == 3 && dot[0] == 0 && dot[11] == 1, "strip: a place is one mark");
    check(left[0] == 3 && left[11] == 3 && left[13] == 0 && even[11] == 3 && even[10] == 0, "strip: two-sided is lit from the middle");
    hub.tick();
    check((p->strip(11) == 3 || p->strip(12) == 3) && !p->strip(0) && !p->strip(23), "the strip shows who leads the speed");
  }
  {
    hub.tick();
    const std::string bars{p1::kFullGlyph, p1::kHalfGlyph, p1::kRightGlyph};
    check(p->lcd()[1].find_first_of(bars) != std::string::npos || p->lcd()[2].find_first_of(bars) != std::string::npos, "with nothing mapped yet the screen shows the loop's sound");
    std::vector<float> x(13600, 0.f);  // silence, a soft part, a loud part, silence
    for (int i = 3400; i < 6800; i++) x[(size_t)i] = i & 1 ? .05f : -.05f;
    for (int i = 6800; i < 10200; i++) x[(size_t)i] = i & 1 ? .8f : -.8f;
    const auto w = waveLines(waveMoments({{x.data(), nullptr}}, (long long)x.size()), 4);
    check(w[3].substr(0, 17) == std::string(17, '_') && w[3].substr(51) == std::string(17, '_'), "silence is a flat line");
    check(w[3].substr(17, 17) == std::string(17, p1::kFullGlyph) && w[2].substr(17, 17) == std::string(17, ' '), "a soft sound is one line high");
    check(w[0].substr(34, 17) == std::string(17, p1::kFullGlyph), "a loud sound is the whole height");
  }
  m.sent.clear();
  run(2, hand);
  const double secs = 2. * turn / a.rate;
  int lights = 0;
  for (auto& x : m.sent) lights += x.b.size() == 16;
  check(differ(0) == 0, "while it learns the song is the original, sample for sample (" + std::to_string(differ(0)) + " differ)");
  check(lights / secs < 60, "lights sent while learning: " + std::to_string((int)std::lround(lights / secs)) + " a second");
  s.tick();
  check(s.deck().hits() == hand.size(), "every hit on the Push arrives once: " + std::to_string(s.deck().hits()) + " of " + std::to_string(hand.size()));
  press(p1::Rec);
  check(!s.deck().learning(), "Record: the pads play now");
  const size_t links = s.deck().learned().links.size();
  check(links == of.size(), "pads that got their sound: " + std::to_string(links) + " of " + std::to_string(of.size()));
  press(p1::Play);
  run(.05, {});
  cc(p1::Enc0, 127 - 60);  // Follow to 0: the player is pulled to the song
  s.follow(0);
  press(p1::Play);
  m.sent.clear();
  std::vector<std::pair<double, int>> early = hand;
  for (auto& h : early) h.first -= .02;
  run(1, early);
  lights = 0;
  for (auto& x : m.sent) lights += x.b.size() == 16;
  const int beat = (int)(a.rate * 60 / loop->song.bpm);
  check(differ(beat, true) == 0, "the same pads give the original back (" + std::to_string(differ(beat)) + " samples differ)");
  std::printf("     lights sent while playing: %d a second\n", (int)std::lround(lights / (turn / a.rate)));
  int free = -1;
  for (auto& x : s.deck().learned().shapes) for (auto* v : {&x.holes, &x.around}) for (int i : *v) if (free < 0) free = i;
  check(free >= 0 && s.pad(free, 100).says == SongPads::Says::Variation && p->padFrame(free).kind == PadFrame::Dot && !p->padColor(free), "a pad beside the shape is there for variations: a dot in the window, dark on the Push");
  int frames = 0, dots = 0;
  for (int i = 0; i < 64; ++i) frames += p->padFrame(i).kind >= PadFrame::Soon && !of.empty() && !s.deck().learned().of(i), dots += p->padFrame(i).kind == PadFrame::Dot;
  check(!frames && dots > 0, "only a pad whose moment comes has a frame");
  for (auto& x : s.deck().learned().shapes) {
    std::map<int, int> looks;
    for (int i : x.pads) ++looks[s.pad(i, 100).look];
    check(looks.size() == 1, "a shape has one colour");
  }
  // other pads: it sounds different, and nothing breaks
  auto other = early;
  for (size_t i = 0; i < other.size(); i += 3) other[i].second = std::max(0, free);
  press(p1::Play); run(.05, {}); press(p1::Play);
  run(1, other);
  float top = 0;
  for (float x : L) top = std::max(top, std::fabs(x));
  check(differ(beat) > 1000 && top <= 1.0001f && top > .1f, "another pad makes a variation (peak " + std::to_string(top) + ")");
  // the effects on the dials: the thin buttons switch them, their light does what they do, a held pad says where they work
  {
    auto& mac = s.deck().macros();
    auto fresh = [&] { press(p1::Play); run(.05, {}); press(p1::Play); };
    int seen[128][128] = {}, bt = 0, px = 0;
    auto count = [&] { for (auto& row : seen) for (int& x : row) x = 0; bt = px = 0; for (auto& x : m.sent) { if (x.b.size() == 16) ++px; else if (x.b.size() == 3 && x.b[0] == 0xB0) bt += (x.b[1] >= p1::Row1 && x.b[1] < p1::Row1 + 8) || (x.b[1] >= p1::Row2 && x.b[1] < p1::Row2 + 8), ++seen[x.b[1]][x.b[2]]; } };
    auto kinds = [&](int c) { int n = 0; for (int x : seen[c]) n += x > 0; return n; };
    hub.tick(); m.sent.clear();
    fresh(); run(1, early); count();
    check(bt < 6, "all effects off: their buttons are still (" + std::to_string(bt) + " messages)");
    check(kinds(p1::Play) == 3 && kinds(p1::Rec) <= 1, "Play dips slowly while it plays, Record stands");
    check(p->button(p1::Row1) != p1::kOff && p->button(p1::Row2) != p1::kOff && p->button(p1::Row2 + 1) != p->button(p1::Row2), "and dim, each in its own colour");
    cc(p1::Enc0 + 1, 40);
    press(p1::Row1 + 1);
    hub.tick();
    const std::string gate = p->lcd()[0];
    check(mac.on(perform::Macro::Gate) && std::fabs(mac.amount(perform::Macro::Gate) - .9f) < 1e-4f && s.deck().target() < 0, "dial 2 and its upper button: Gate, on the whole song");
    check(gate[9] == p1::kSelGlyph && p->lcd()[2].substr(9, 8) == " Echo   " &&
          p->lcd()[1].substr(9, 8) == p1::bar(mac.amount(perform::Macro::Gate), false) &&
          p->lcd()[3].substr(9, 8) == p1::bar(mac.amount(perform::Macro::Echo), false),
          "dial overview shows both effects and amounts, with an arrow only for the active effect");
    fresh(); m.sent.clear(); run(1, early); count();
    check(differ(beat) > turn / 8, "Gate is heard");
    check(kinds(p1::Row1 + 1) == 2 && bt / (turn / a.rate) < 20, "its button goes on and off with it, " + std::to_string((int)(bt / (turn / a.rate))) + " messages a second");
    check(gate.find(std::string(1, p1::kSelGlyph) + "Gate") != std::string::npos, "the screen names it: " + gate);
    press(p1::Row1 + 1);
    fresh(); run(1, early);
    check(!mac.on(perform::Macro::Gate) && differ(beat) == 0, "off again: the original, sample for sample (" + std::to_string(differ(beat)) + " differ)");
    // the screen while a dial turns: exact ones as a bar, patterns as a picture, the others under their dial
    auto turned = [&](int k) { cc(p1::Enc0 + k / 2, 1); hub.tick(); cc(p1::Enc0 + k / 2, 127); return p->lcd(); };
    auto full = [](const std::string& l) { return std::count_if(l.begin(), l.end(), [](char x) { return x == p1::kFullGlyph || x == p1::kEmptyGlyph || x == p1::kHalfGlyph; }); };
    press(p1::Row2); press(p1::Row2);
    check(full(turned(1)[1]) == 68, "Filter turns: one bar over the whole screen, " + p->lcd()[0]);
    press(p1::Row1 + 1); press(p1::Row1 + 1);
    check(turned(2)[0].find("Gate") == 1 && full(p->lcd()[3]) == 68, "Gate turns: its pattern fills the screen, " + p->lcd()[0]);
    const auto drive = turned(10);
    check(drive[0].substr(43, 8) == " Drive  " && drive[1].substr(43, 8) == p1::bar(.50, false) &&   // one step up and one back: where it was
          drive[2].substr(43, 8) == "50%     " && drive[0].find("Stutter") != std::string::npos,
          "Drive turns: name, bar and number under its own dial");
    check(p->button(p1::Row1 + 5) == p1::kGreenDim && p->button(p1::Row1 + 3) == p1::kAmberDim, "green is the dial in the hand, the others amber");
    press(p1::Row1 + 2); press(p1::Row2 + 2);
    const float pump = mac.amount(perform::Macro::Pump), room = mac.amount(perform::Macro::Reverb);
    cc(p1::Enc0 + 2, 9);
    check(mac.amount(perform::Macro::Pump) == pump && mac.amount(perform::Macro::Reverb) > room + .08f, "both of a dial on: it turns the one switched on last");
    press(p1::Row2 + 2); press(p1::Row1 + 2);
    // on one part only: the first pad held
    const int hold = early[0].second, stem = s.pad(hold, 100).stem;
    m.inject("in:p1", {0x90, (uint8_t)(36 + hold), 100});
    press(p1::Row1 + 1);
    m.inject("in:p1", {0x80, (uint8_t)(36 + hold), 0});
    check(stem >= 0 && s.deck().target() == stem && mac.on(perform::Macro::Gate), "with a pad held it goes to that pad's part");
    fresh(); m.sent.clear(); run(1, early); count();
    float most = 0;
    int still = 0, all = 0;
    for (int i = beat; i < std::min((int)L.size(), turn - 200); ++i) {  // where that part is silent, the song is untouched
      float l = 0, own = std::fabs(a.stem[(size_t)stem].l[(size_t)(a.pre + i)]);
      for (auto& x : a.stem) l += x.l[(size_t)(a.pre + i)];
      if (own == 0) ++all, still += L[(size_t)i] == l;
      most = std::max(most, std::fabs(L[(size_t)i] - l) - own);
    }
    check(differ(beat) > 1000 && most < 1e-5f, "and only that part changes (" + std::to_string(still) + " of " + std::to_string(all) + " silent places the same, " + std::to_string(most) + ")");
    std::printf("     with an effect on a part: %d pad lights, %d button lights a second\n", (int)std::lround(px / (turn / a.rate)), (int)std::lround(bt / (turn / a.rate)));
    check(px / (turn / a.rate) < 60, "few messages while its pads move");
    press(p1::Row1 + 1);
    const float f = s.follow();
    cc(p1::Shift, 127); cc(p1::Enc0, 5); cc(p1::Shift, 0);
    check(std::fabs(s.follow() - f - .1f) < 1e-4f, "Shift + the first dial: Follow");
    {  // adapting: the same switches on dial and thin button, and what the window hears of it
      int told = 0;
      s.changed = [&] { ++told; };
      cc(p1::Shift, 127); run(.02, {});
      check(p->lcd()[1].find("Adapt") != std::string::npos && p->lcd()[1].find("Timing") != std::string::npos && p->lcd()[1].find("Variants") != std::string::npos && p->lcd()[1].find("Shapes") != std::string::npos,
            "with Shift the display names what adapts: " + p->lcd()[1]);
      press(p1::Row1 + 6);
      check(!s.adapting().variants && s.adapting().on && !s.deck().adapting().variants && told == 1, "Shift + a thin button: Variants off, in the player too");
      cc(p1::Enc0 + 4, 127); run(.02, {});
      check(!s.adapting().on && told == 2, "Shift + dial 5 to the left: Adapt off");
      cc(p1::Enc0 + 4, 1); press(p1::Row1 + 6); cc(p1::Shift, 0);
      check(s.adapting() == perform::Adapting{} && told == 4, "and on again");
      s.changed = nullptr;
    }
    // a dial held still: eight effects under it, a hit puts one on its thin button
    using M = perform::Macro;
    auto touch = [&](int d, bool on) { m.inject("in:p1", {0x90, (uint8_t)d, (uint8_t)(on ? 127 : 0)}); };
    auto wait = [&](double secs) { now += secs; hub.tick(); };
    now += 3; hub.tick();
    const auto beforeTouch = p->lcd();
    touch(2, true);
    const auto touched = p->lcd();
    bool outsideSame = true;
    for (size_t line = 0; line < touched.size(); ++line)
      outsideSame &= touched[line].compare(0, 17, beforeTouch[line], 0, 17) == 0 &&
                     touched[line].compare(25, 43, beforeTouch[line], 25, 43) == 0;
    check(outsideSame && touched[0].substr(17, 8) == " Pump   " && touched[1].substr(17, 8) == p1::bar(.5, false) &&
          touched[2].substr(17, 8) == "50%     ", "touching a dial shows its name, bar and number in its own column");
    check(p->button(p1::Row1 + 2) == p1::kGreenDim && p->button(p1::Row1 + 3) == p1::kAmberDim,
          "only the touched dial's upper button turns green");
    touch(2, false);
    check(p->lcd() == beforeTouch && p->button(p1::Row1 + 2) == p1::kAmberDim,
          "releasing a dial without turning restores its display and light");
    touch(2, true); wait(.1);
    check(p->lcd()[2].find("top pad") == std::string::npos, "a touch alone does not take the pads");
    cc(p1::Enc0 + 2, 1); wait(1);
    check(p->lcd()[2].find("top pad") == std::string::npos, "and a dial that turns does not either");
    cc(p1::Enc0 + 2, 127); touch(2, false);
    mac.on(M::Stutter, false);
    touch(2, true); wait(.4);
    check(p->lcd()[2].find("top pad") != std::string::npos && p->lcd()[0].find("Dial 3") == 0, "held still: " + p->lcd()[0]);
    check(p->lcd()[1].find(std::string(1, p1::kSelGlyph) + "Pump") != std::string::npos, "an arrow at the one on the button: " + p->lcd()[1]);
    check(p->padColor(7 * 8 + 2) && p->padColor(2) && !p->padColor(7 * 8 + 3) && p->button(p1::Row1 + 2) && !p->button(p1::Row1 + 3) && !p->button(p1::Row2 + 2), "only that column and that button are lit");
    const size_t before = s.deck().hits();
    pad(7 * 8 + 2); wait(.05); s.tick();  // the top pad of the column: Stutter, which sits on dial 1
    check(s.slot(2, 0) == M::Stutter && s.slot(0, 0) == M::Pump, "the hit swaps them: Stutter here, Pump on dial 1");
    check(s.deck().hits() == before, "and is not played");
    press(p1::Row2 + 2); wait(.05);
    check(p->lcd()[0].find("Lower button") != std::string::npos && !mac.on(M::Reverb), "the lower thin button chooses the lower one, without switching it");
    pad(0 * 8 + 2); wait(.05);
    check(s.slot(2, 1) == M::Freeze && s.slot(7, 1) == M::Reverb, "the bottom pad is the eighth");
    touch(2, false); wait(.05);
    check(p->lcd()[2].find("top pad") == std::string::npos, "letting go brings the song back");
    press(p1::Row1 + 2);
    check(mac.on(M::Stutter), "the thin button switches the new one");
    press(p1::Row1 + 2);
    s.put(2, 0, M::Pump); s.put(2, 1, M::Reverb);
    check(s.slot(0, 0) == M::Stutter && s.slot(7, 1) == M::Freeze, "swapped back");
    mac.on(M::Stutter, true); s.put(3, 0, M::Stutter);
    check(mac.on(M::Slow) && !mac.on(M::Stutter) && s.slot(3, 0) == M::Stutter, "on or off stays with the button");
    mac.clear(); s.put(0, 0, M::Stutter);
  }
  now += 3; hub.tick();
  m.inject("in:p1", {0xE0, 0, 64});
  hub.tick();
  check(p->lcd()[1].find("Kick") != std::string::npos || own, "performing, the screen names each drawn shape: " + p->lcd()[1]);
  const char low = p->lcd()[3][0];
  check((low == p1::kFullGlyph || low == p1::kHalfGlyph || low == p1::kEmptyGlyph) && p->lcd()[2].find(std::string(3, p1::kFullGlyph)) == std::string::npos,
        "how sure is a column that goes up, no bar from left to right");
  {  // Home, hold, strength
    auto pads = [&] { now += .3; hub.tick(); hub.appChanged(); };
    press(p1::Play); run(.05, {}); s.follow(1); press(p1::Play);
    const int home = perform::homePad(s.deck().learned(), 8, 8);
    check(home == 63 && s.pad(home, 100).says == SongPads::Says::Home && p->padFrame(home).kind == PadFrame::Home && p->padColor(home), "the pad top right is Home, white");
    auto slow = hand;
    for (auto& h : slow) h.first *= 1.05;
    const double end = loop->song.len * .7;
    slow.erase(std::remove_if(slow.begin(), slow.end(), [&](auto& h) { return h.first > end; }), slow.end());
    slow.push_back({end, home});
    run(1.6, slow);
    check(std::fabs(s.deck().bpm() - loop->song.bpm) < 1e-6 && !s.deck().homing(), "Home: the song has its own speed again, " + std::to_string(s.deck().bpm()) + " bpm");
    const size_t n = s.deck().hits();
    cc(p1::Select, 127); pads();
    check(p->lcd()[3].find("keeps its variation") != std::string::npos, "Select: " + p->lcd()[3]);
    pad(free); pads();
    cc(p1::Select, 0); pads();
    check(s.deck().held(free) && s.pad(free, 100).says == SongPads::Says::Held && p->padFrame(free).kind == PadFrame::Held && s.deck().hits() == n, "Select + a free pad: held, and not played");
    cc(p1::Select, 127); pad(free); cc(p1::Select, 0); pads();
    check(!s.deck().held(free) && p->padFrame(free).kind == PadFrame::Dot, "the same again: let go");
    auto loud = [&](int vel) {
      press(p1::Play); run(.05, {}); s.follow(0); s.turn(2, -1); press(p1::Play);
      std::fill(L.begin(), L.end(), 0.f);
      const double fpb = a.rate * 60 / loop->song.bpm;
      const int frames = turn / 64 * 64;
      L.assign((size_t)frames, 0); R = L;
      size_t k = 0;
      for (int i = 0; i < frames; i += 64) {
        while (k < early.size() && early[k].first * fpb <= i + 32) m.inject("in:p1", {0x90, (uint8_t)(36 + early[k++].second), (uint8_t)vel});
        s.deck().mix(&L[(size_t)i], &R[(size_t)i], 64, a.rate, 0);
      }
      double sum = 0;
      for (float x : L) sum += x * x;
      return 10 * std::log10(sum + 1e-12);
    };
    const double soft = loud(12), mid = loud(80);
    press(p1::Accent);
    const double fixed = loud(12);
    press(p1::Accent);
    s.turn(2, 1);
    check(soft < mid - 6 && std::fabs(fixed - mid) < .01, "a soft hit is soft (" + std::to_string(soft - mid) + " dB); with Accent every hit is the original");
  }
  {  // the map: cleared, brought back, there again when the loop is opened
    const auto was = s.deck().learned().links;
    press(p1::Delete);
    hub.tick();
    check(s.deck().learning() && s.deck().learned().links.empty() && !fs::exists(fs::path(dir) / "map.json") && p->button(p1::Undo) != p1::kOff, "Delete clears the map");
    press(p1::Undo);
    check(!s.deck().learning() && s.deck().learned().links.size() == was.size(), "Undo brings it back");
    s.open(dir);
    for (int i = 0; i < 2000 && s.loading(); ++i) { s.tick(); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    bool same = s.deck().learned().links.size() == was.size() && !s.deck().learning();
    for (auto& k : was) { const auto* q = s.deck().learned().of(k.pad); same &= q && q->slices == k.slices && q->heads == k.heads && q->stem == k.stem && std::fabs(q->sure - k.sure) < 1e-4f; }
    check(same, "the loop opened again: the same map, ready to play");
    press(p1::Play);
    press(p1::Rec);
    check(s.deck().learning() && s.deck().learned().links.size() == was.size(), "Record again keeps the map while it learns");
    press(p1::Rec);
    check(s.deck().learned().links.size() == was.size(), "and nothing hit: nothing lost");
    press(p1::Play);
  }
  press(p1::Delete);
  check(s.deck().learning() && s.deck().learned().links.empty(), "Delete forgets");
  if (!own) press(p1::Undo);  // the window's test finds it mapped
  press(p1::User);
  check(!p->songOn() && !s.deck().playing(), "User leaves it and it stops");
  run(.05, {});
  check(!s.deck().active(), "then it costs nothing");
}
