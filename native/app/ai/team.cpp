// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "ai/team.h"

#include <cctype>
#include <sstream>

namespace fn::ai {

const std::vector<Helper>& team() {
  static const std::vector<Helper> kTeam = {
      {"Ask", "Axolotl", ui::Animal::Axolotl, "I measure and change your song: gain structure, masking, dynamics, loudness, arrangement and writing. Every edit is one undo step. Mix analysis only runs when you ask.",
       "Axolotl, the main helper: answer anything about the song and the app.", "", ""},
      {"Mix", "Nox", ui::Animal::Bat, "Masking, balance, dynamics and space. I measure before I change anything.",
       "Nox, the mixing helper: masking, balance, EQ, compression and space. Measure before you change anything.",
       "mix eq compress level mask balance gain reverb delay pan stereo mono headroom sidechain clash sibilan mud", "Mix Dynamics"},
      {"Master", "Oru", ui::Animal::Owl, "Loudness, true peak and tone of the whole song, in small moves.",
       "Oru, the mastering helper: LUFS, true peak and tonal balance of the whole song, in small moves.",
       "master lufs loudness loud peak limit export streaming", "Mix/Master Mix/Export Mix/Check"},
      {"Arrange", "Otto", ui::Animal::Octopus, "Sections, transitions and automation.",
       "Otto, the arranging helper: sections, transitions, clips and automation.",
       "arrange section intro outro drop build breakdown transition structure automat", "Arrange"},
      {"Write", "Djehu", ui::Animal::Ibis, "Chords, melodies, bass lines and grooves in your song's key.",
       "Djehu, the writing helper: chords, melodies, bass lines and grooves in the song's key.",
       "write chord melody bassline bass beat drum groove scale notes progression pattern arp", "Write"},
      {"Sound", "Miu", ui::Animal::Cat, "Instruments, presets and modulation.",
       "Miu, the sound design helper: instruments, presets, synthesis and modulation.",
       "synth preset instrument patch oscillator modulat lfo sample timbre", "Sound"},
      {"Live", "Inpu", ui::Animal::Jackal, "Stage check: buffer, latency, controllers.", "", "", "", true},
  };
  return kTeam;
}

bool helperLists(const Helper& h, const std::string& tab, const std::string& section) {
  if (!*h.lists) return true;
  std::istringstream all(h.lists);
  for (std::string w; all >> w;)
    if (w == tab || w == tab + "/" + section) return true;
  return false;
}

int helperFor(const std::string& question, int now) {
  std::string q = " ";
  for (const char c : question) q += std::isalnum((unsigned char)c) ? (char)std::tolower((unsigned char)c) : ' ';
  int best = now, most = 0;
  for (size_t i = 0; i < team().size(); ++i) {
    if (team()[i].soon) continue;
    std::istringstream words(team()[i].words);
    int n = 0;
    for (std::string w; words >> w;) n += q.find(" " + w) != std::string::npos;
    if (n > most) { most = n; best = (int)i; }
  }
  return best;
}

}  // namespace fn::ai
