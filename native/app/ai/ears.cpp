// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "ai/ears.h"

#include <algorithm>
#include <cmath>

#include "ai/studio.h"
#include "samples/sound_model.h"

namespace fn::ai {
namespace {

const char* kWhat[] = {"drum beat", "kick drum", "snare drum", "hi-hat", "percussion", "bass", "synth lead", "synth pad", "synth chords", "arpeggio", "piano", "electric piano",
                       "organ", "acoustic guitar", "electric guitar", "strings", "brass", "flute", "bell", "singing voice", "rap vocal", "spoken voice", "sound effect", "full band playing"};
const char* kStyle[] = {"house music", "techno", "trance", "drum and bass", "dubstep", "trap", "hip hop", "pop music", "rock music", "heavy metal", "ambient music", "lo-fi music", "funk", "jazz", "classical music", "film score"};
const char* kFeel[] = {"dark", "bright", "happy", "sad", "aggressive", "calm", "energetic", "dreamy", "tense", "warm"};

// the closest word, and a second one when it is nearly as close
template <size_t N>
bool closest(smp::SoundModel& m, const std::vector<float>& v, const char* const (&words)[N], std::vector<std::string>& out, std::string& err) {
  std::vector<std::pair<float, const char*>> s;
  for (auto* w : words) {
    std::vector<float> t;
    if (!m.readQuery(w, t, err) || t.size() != v.size()) return false;
    float d = 0;
    for (size_t i = 0; i < v.size(); ++i) d += v[i] * t[i];
    s.push_back({d, w});
  }
  std::stable_sort(s.begin(), s.end(), [](auto& a, auto& b) { return a.first > b.first; });
  out = {s[0].second};
  if (s[0].first - s[1].first < .02f) out.push_back(s[1].second);
  return true;
}

}  // namespace

bool judgeSound(smp::SoundModel& m, const Audio& a, const std::function<bool()>& stop, Ears& e, std::string& err) {
  std::vector<float> v;
  const Audio b = resample(a, smp::kSoundRate, false);
  // left and right in opposite phase cancel in mono: the model then gets the left side
  const std::vector<float> in = e.level.corr < -.8 ? std::vector<float>(b.L(), b.L() + b.frames()) : mono(b);
  if (!m.hearMono(in, stop, v, err)) return false;
  std::vector<std::string> what, style, feel;
  if (!closest(m, v, kWhat, what, err) || !closest(m, v, kStyle, style, err) || !closest(m, v, kFeel, feel, err)) return false;
  e.what = what;
  e.style = style;
  e.feel = feel;
  return true;
}

Ears listenTo(const Audio& a, const std::string& name) {
  Ears e;
  e.level = hear(a);
  e.info = analyse(a, name);
  e.brief = a.frames() < a.sr * .4;
  if (e.level.corr < -.8) {  // opposite phase: the tone is read from one side, the middle is empty
    Audio one = a;
    one.ch.assign(2, std::vector<float>(a.L(), a.L() + a.frames()));
    const Heard l = hear(one);
    for (int i = 0; i < kZones; ++i) e.level.band[i] = l.band[i];
  }
  return e;
}

std::string describeEars(const Ears& e, bool song, double bpm, double bpmTo) {
  const Heard& h = e.level;
  if (e.silent()) return "I hear silence there.";
  std::string t;
  if (!e.what.empty()) {
    t += "It sounds most like: " + joinText(e.what, " or ") + ".";
    if (song && !e.style.empty()) t += " Style: " + joinText(e.style, " or ") + ".";
    if (!e.feel.empty()) t += " Feel: " + joinText(e.feel, " and ") + ".";
    t += "\n";
  }
  if (!e.info.words.empty()) t += "Character: " + joinText(e.info.words) + ".\n";
  if (bpm > 0) t += "Tempo " + fmtNum(bpm) + (bpmTo > 0 && std::fabs(bpmTo - bpm) >= .5 ? " to " + fmtNum(bpmTo) : "") + " BPM. ";
  if (e.info.keyRoot >= 0) t += "Key by ear: " + keyName(e.info.keyRoot, e.info.keyMode) + ".";
  if (!t.empty() && t.back() != '\n') t += "\n";
  t += (e.brief ? "Very short, peak " : "Loudness " + fmtNum(h.lufs) + " LUFS, peak ") + fmtDb(h.peak) + " dBFS.\n";
  int most = 0, least = 0;
  for (int i = 1; i < kZones; ++i) {
    if (h.band[i] > h.band[most]) most = i;
    if (h.band[i] < h.band[least]) least = i;
  }
  t += std::string("Most weight in the ") + kZone[most].name + ", least in the " + kZone[least].name + ".\n";
  if (h.drop < -3) t += "Wide: it loses " + fmtNum(-h.drop) + " dB in mono.";
  else if (h.side < -30) t += "Almost mono.";
  else t += "Stereo, and it holds up in mono.";
  return t;
}

}  // namespace fn::ai
