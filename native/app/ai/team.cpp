// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "ai/team.h"

#include <cctype>
#include <sstream>

namespace fn::ai {

const std::vector<Helper>& team() {
  static const std::vector<Helper> kTeam = {
      {"Ask", "Axolotl", "", "Regrows a lost limb, and the Aztecs tied it to the god Xolotl.", ui::Animal::Axolotl, "I measure and change your song: gain structure, masking, dynamics, loudness, arrangement and writing. Every edit is one undo step. Mix analysis only runs when you ask.",
       "Axolotl, the main helper: answer anything about the song and the app.", "", ""},
      {"Mix", "Vesper", "Bat", "Picks one insect out of a wall of echoes. A sign of luck in China.", ui::Animal::Bat, "Masking, balance, dynamics and space. I measure before I change anything.",
       "Vesper, the mixing helper: masking, balance, EQ, compression and space. Measure before you change anything.",
       "mix eq compress level mask balance gain reverb delay pan stereo mono headroom sidechain clash sibilan mud", "Mix Dynamics"},
      {"Master", "Strix", "Owl", "The bird of Athena, Greek goddess of strategy and craft.", ui::Animal::Owl, "Loudness, true peak and tone of the whole song, in small moves.",
       "Strix, the mastering helper: LUFS, true peak and tonal balance of the whole song, in small moves.",
       "master lufs loudness loud peak limit export streaming", "Mix/Master Mix/Export Mix/Check"},
      {"Arrange", "Otto", "Octopus", "About two thirds of its neurons are in its arms, which can coordinate much of their own movement.", ui::Animal::Octopus, "Sections, transitions and automation.",
       "Otto, the arranging helper: sections, transitions, clips and automation.",
       "arrange section intro outro drop build breakdown transition structure automat", "Arrange"},
      {"Write", "Ibis", "", "Thoth, the ibis god of Egypt, was the god of writing.", ui::Animal::Ibis, "Chords, melodies, bass lines and grooves in your song's key.",
       "Ibis, the writing helper: chords, melodies, bass lines and grooves in the song's key.",
       "write chord melody bassline bass beat drum groove scale notes progression pattern arp", "Write"},
      {"Sound", "Simba", "Cat", "Bastet, the cat goddess, holds a sistrum: a shaken instrument.", ui::Animal::Cat, "Instruments, presets and modulation.",
       "Simba the cat, the sound design helper: instruments, presets, synthesis and modulation.",
       "synth preset instrument patch oscillator modulat lfo sample timbre", "Sound"},
      {"Live", "Anubis", "Jackal", "Anubis checks the scales when a heart is weighed.", ui::Animal::Jackal, "Stage check: buffer, latency, controllers.", "", "", "", true},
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
