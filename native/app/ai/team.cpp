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
       "Axolotl, the main helper: answer anything about the song and the app.", "", "", 0},
      {"Mix", "Vesper", "Bat", "Picks one insect out of a wall of echoes. A sign of luck in China.", ui::Animal::Bat, "Masking, balance, dynamics and space. I measure before I change anything.",
       "Vesper, the mixing helper: masking, balance, EQ, compression and space. Measure before you change anything.",
       "mix eq level mask balance gain reverb delay pan stereo mono headroom sidechain clash sibilan mud", "Mix Dynamics", 0},
      {"Master", "Strix", "Owl", "The bird of Athena, Greek goddess of strategy and craft.", ui::Animal::Owl, "Loudness, true peak and tone of the whole song, in small moves.",
       "Strix, the mastering helper: LUFS, true peak and tonal balance of the whole song, in small moves.",
       "master lufs loudness loud peak limit export streaming", "Mix/Master Mix/Export Mix/Check", 0},
      {"Arrange", "Otto", "Octopus", "About two thirds of its neurons are in its arms, which can coordinate much of their own movement.", ui::Animal::Octopus, "Sections, transitions and automation.",
       "Otto, the arranging helper: sections, transitions, clips and automation.",
       "arrange section intro outro drop build breakdown transition structure automat", "Arrange", 1},
      {"Write", "Ibis", "", "Thoth, the ibis god of Egypt, was the god of writing.", ui::Animal::Ibis, "Chords, melodies, bass lines and grooves in your song's key.",
       "Ibis, the writing helper: chords, melodies, bass lines and grooves in the song's key.",
       "write chord melody bassline bass scale notes progression pattern arp", "Write", 1},
      {"Sound", "Simba", "Cat", "Bastet, the cat goddess, holds a sistrum: a shaken instrument.", ui::Animal::Cat, "Instruments, presets and modulation.",
       "Simba the cat, the sound design helper: instruments, presets, synthesis and modulation.",
       "synth preset instrument patch oscillator modulat lfo timbre", "Sound", 2},
      {"Live", "Anubis", "Jackal", "Anubis checks the scales when a heart is weighed.", ui::Animal::Jackal, "Stage check: sound card, late buffers, controllers, samples and power.",
       "Anubis the jackal, the stage helper: run stage_check before a set and say what could stop it.",
       "stage gig live. latency buffer soundcheck ready.", "Live", 4},
      {"Low end", "Cetus", "Whale", "Some blue whale calls reach the deep sub-bass, 15 to 40 Hz.", ui::Animal::Whale, "Kick and bass phase, sub levels and mono lows.",
       "Cetus the whale, the low-end helper: kick and bass phase, sub levels and mono compatibility. Measure before you change anything.",
       "sub. subs. subbass lowend low. kick rumble 808 phase", "Mix/Low", 0},
      {"Dynamics", "Clamp", "Crocodile", "The saltwater crocodile has the strongest bite measured in a living animal.", ui::Animal::Croc, "Compressors, gates and transients.",
       "Clamp the crocodile, the dynamics helper: compressors, gates, transients and glue.",
       "compress gate. gating transient glue dynamic punch", "Dynamics", 0},
      {"Reference", "Chroma", "Chameleon", "Retunes tiny crystals in its skin to change colour.", ui::Animal::Chameleon, "Matches tone and level to a reference track.",
       "Chroma the chameleon, the reference helper: compare the mix with a reference track at equal loudness.",
       "reference match tone.", "Mix/Lists Mix/Master", 0},
      {"Levels", "Cobra", "", "The rearing cobra on the crown guarded the pharaoh.", ui::Animal::Cobra, "Finds clipping, feedback and runaway levels.",
       "Cobra, the level watch helper: clipping, overloads, feedback and runaway levels.",
       "clipping feedback overload runaway meter", "Mix/Check Mix/Export", 0},
      {"Analysis", "Fennec", "", "The largest ears for its size of any wild dog.", ui::Animal::Fennec, "Hears key, chords and notes in audio.",
       "Fennec, the audio analysis helper: key, chords, notes, tuning and spectrum.",
       "key. detect analy transcri spectrum tuning", "Mix/Listen", 0},
      {"Repair", "Ursa", "Bear", "In Lakota healing traditions, the bear is linked with medicine.", ui::Animal::Bear, "Clicks, hum, crackle and broken sessions.",
       "Ursa the bear, the repair helper: clicks, hum, crackle, noise and broken sessions.",
       "repair click crackle hum. noise broken glitch denoise", "", 0},
      {"Beats", "Picus", "Woodpecker", "Keeps its territory by drumming. Sacred to Mars in Rome.", ui::Animal::Woodpecker, "Drum patterns, fills and hits.",
       "Picus the woodpecker, the beats helper: drum patterns, fills and hits.",
       "beat drum fill hat. hats. snare clap percussion", "Write/Drums", 1},
      {"Groove", "Frog", "", "Some tree frogs take turns calling, so they do not overlap.", ui::Animal::Frog, "Swing, timing feel and call and answer.",
       "Frog, the groove helper: swing, microtiming and call-and-response patterns.",
       "groove swing shuffle humani microtim", "Write/Drums", 1},
      {"Loops", "Cycle", "Scarab", "Khepri rolls the sun up each morning: a cycle that starts again.", ui::Animal::Scarab, "Turns short ideas into loops.",
       "Cycle the scarab, the loop helper: build short ideas and turn them into loops.",
       "loop", "Arrange/Marked", 1},
      {"New song", "Hippo", "", "Taweret, the hippo goddess, guarded births.", ui::Animal::Hippo, "Template, tempo, key and a first idea.",
       "Hippo, the new song helper: template, tempo, key and a first idea.",
       "new. template starter", "Arrange/Whole Write/Chords", 1},
      {"Samples", "Lyra", "Lyrebird", "One male can copy the sound of a whole flock of other birds.", ui::Animal::Lyrebird, "Finds, chops and fits samples to tempo and key.",
       "Lyra the lyrebird, the sample helper: find, chop and fit samples to tempo and key.",
       "sample chop splice", "", 2},
      {"Vocals", "Arion", "Dolphin", "In Herodotus, a dolphin carries the singer Arion to safety.", ui::Animal::Dolphin, "Comping, tuning, de-essing and doubles.",
       "Arion the dolphin, the vocal helper: comping, tuning, de-essing and doubles.",
       "vocal voice sing comp. comping pitch deess autotune double harmon", "Mix/Vocals", 2},
      {"Morph", "Morpho", "Butterfly", "Greek and Roman artists gave Psyche butterfly wings.", ui::Animal::Butterfly, "Turns one sound into another over time.",
       "Morpho the butterfly, the morph helper: turn one sound into another over time.",
       "morph blend. transform", "", 2},
      {"Record", "Chelys", "Tortoise", "Hermes made the first lyre from a tortoise shell.", ui::Animal::Tortoise, "Input level, takes and count-in.",
       "Chelys the tortoise, the recording helper: input level, takes, monitoring and count-in.",
       "record takes. count. mic. microphone input monitor.", "", 2},
      {"Edit", "Horus", "Falcon", "Falcons can pick out fine detail at great distances.", ui::Animal::Falcon, "Cuts, fades and clip gain.",
       "Horus the falcon, the editing helper: cuts, fades, slices and clip gain.",
       "cut. trim fade crossfade split edit slice", "Arrange/Transitions", 3},
      {"Timing", "Gallus", "Rooster", "Crows before dawn by an inner clock.", ui::Animal::Rooster, "Tempo map, grid, warp and quantize.",
       "Gallus the rooster, the timing helper: tempo map, grid, warp and quantize.",
       "tempo bpm grid warp quantiz timing", "", 3},
      {"Routing", "Weaver", "Spider", "Arachne, the weaver of Greek myth, lives on as the spider.", ui::Animal::Spider, "Buses, sends, sidechains and cables.",
       "Weaver the spider, the routing helper: buses, sends, sidechains, groups and cables.",
       "rout bus. buses send cable patchbay group.", "Dynamics/Sidechain Mix/Spaces", 3},
      {"Memory", "Raven", "", "Odin's two ravens fly over the world each day and bring him news.", ui::Animal::Raven, "Finds earlier versions, notes and decisions.",
       "Raven, the memory helper: earlier versions, history, notes and decisions.",
       "history earlier restore remember previous yesterday", "", 3},
      {"Batch", "Hive", "Bee", "Honeybees show direction and distance with a waggle dance.", ui::Animal::Bee, "Exports stems, renames, colours and tidies many tracks.",
       "Hive the bee, the batch helper: the same job on many tracks, such as stems, names and colours.",
       "stems rename colour color tidy batch", "Mix/Export", 3},
      {"Shortcuts", "Lepus", "Hare", "Hares outwit stronger animals in West African and Indian tales.", ui::Animal::Hare, "Shortcuts and one-step commands.",
       "Lepus the hare, the quick actions helper: shortcuts and one-step commands. Be very short.",
       "shortcut keyboard hotkey quick", "", 3},
      {"Controls", "Pegasus", "Horse", "The winged horse of Greek myth.", ui::Animal::Horse, "Push, faders, pads and MIDI mapping.",
       "Pegasus the horse, the controller helper: Push, faders, pads, knobs and MIDI mapping.",
       "push. controller midi pad. pads. fader knob mapping", "", 4},
      {"Visuals", "Peacock", "", "Hera set the hundred eyes of Argus in its tail.", ui::Animal::Peacock, "Pictures and video for the second screen.",
       "Peacock, the visuals helper: pictures and video for the second screen.",
       "visual video picture projector", "", 4},
      {"Teach", "Mentor", "Elephant", "Elephant matriarchs help their herds spot danger.", ui::Animal::Elephant, "Lessons and how-to, step by step.",
       "Mentor the elephant, the teacher: explain step by step, and change the song only when asked.",
       "teach learn explain lesson how.", "", 4},
  };
  return kTeam;
}

bool helperLists(const Helper& h, const std::string& tab, const std::string& section) {
  if (!*h.lists) return true;
  std::istringstream all(h.lists);
  for (std::string w; all >> w;)
    if (w == tab || (w.find('/') != std::string::npos && (tab + "/" + section).rfind(w, 0) == 0)) return true;
  return false;
}

int helperFor(const std::string& question, int now) {
  std::string q = " ";
  for (const char c : question) q += std::isalnum((unsigned char)c) ? (char)std::tolower((unsigned char)c) : ' ';
  q += ' ';
  int best = now, most = 0;
  for (size_t i = 0; i < team().size(); ++i) {
    if (team()[i].soon) continue;
    std::istringstream words(team()[i].words);
    int n = 0;
    for (std::string w; words >> w;) {
      if (w.back() == '.') w.back() = ' ';  // that word only (q ends with a space)
      n += q.find(" " + w) != std::string::npos;
    }
    if (n > most) { most = n; best = (int)i; }
  }
  return best;
}

}  // namespace fn::ai
