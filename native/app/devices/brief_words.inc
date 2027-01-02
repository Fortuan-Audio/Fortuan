// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// A button is pressed, not read (Roast Room r16-sentences, 2 Jan 2027): where an answer is a whole sentence, the button carries a
// short name and one or two words; the menu and the hint keep the sentence. One row per choice: {type ("*" = any), key, short
// name ("" = as it is), {value, words} ...}.
struct Brief { const char* type; const char* k; const char* name; std::vector<std::pair<const char*, const char*>> words; };
static const std::vector<Brief>& briefWords() {
  static const std::vector<Brief> all = {
      {"delay", "part", "Echoes", {{"all", "All"}, {"band", "One band"}}},
      {"*", "src", "", {{"fit", "Key, chords"}, {"bass", "For bass"}}},
      {"afilt", "type", "", {{"ladder", "Ladder 24 HQ"}, {"diode", "Diode 24 HQ"}, {"ms20", "MS-20 12 HQ"}, {"dial", "One dial"}, {"formant", "Formant"}}},
      {"filter2", "model", "", {{"ladder", "Ladder 24"}, {"diode", "Diode 24"}, {"ms20", "MS-20 12"}, {"formant", "Formant"}, {"dial", "One dial"}, {"crunch", "Crunch"}, {"switched", "Switched"}, {"ring", "Ring"}}},
      {"tide", "st", "Stereo", {{"shift", "Shifted"}, {"mirror", "Mirrored"}, {"weave", "Woven"}}},
      {"ntide", "when", "Plays", {{"rise", "Wave lifts"}, {"up", "While up"}}},
      {"nlatch", "mode", "", {{"hold", "Hold"}, {"toggle", "Toggle"}}},
      {"nharm", "snap", "", {{"near", "Nearest"}, {"up", "Next up"}, {"down", "Next down"}}},
      {"nharm", "add", "", {{"1", "1 above"}, {"2", "2 above"}, {"3", "3 above"}}},
      {"nbend", "mode", "", {{"fixed", "Distance"}, {"glide", "Last note"}}},
      {"colny", "ret", "Redraw", {{"1", "1 round"}, {"2", "2 rounds"}, {"4", "4 rounds"}, {"8", "8 rounds"}, {"16", "16 rounds"}}},
      {"colny", "by", "Rows", {{"0", "Fitting"}, {"1", "Scale"}}},
      {"nmet", "again", "Restart", {{"1", "1 bar"}, {"2", "2 bars"}, {"4", "4 bars"}, {"8", "8 bars"}, {"16", "16 bars"}}},
      {"nmet", "spread", "Trains", {{"0", "Same"}, {"1", "Alternate"}, {"2", "Octaves"}}},
      {"nffl", "place", "Rhythm", {{"beat", "Spread"}, {"back", "Backbeat"}, {"one", "Together"}}},
      {"fshift", "dir", "Direction", {{"up", "Up"}}},
      {"bdelay", "shape", "", {{"faster", "Faster"}, {"slower", "Slower"}, {"steady", "Even"}}},
      {"duck", "fo", "", {{"all", "All"}, {"low", "Lows"}, {"band", "Band"}, {"high", "Highs"}, {"spec", "Spectral"}}},
      {"etape", "hfb", "Feeds back", {{"loop", "Loop"}, {"heads", "Heads"}}},
      {"prism", "dir", "", {{"Down", "Down"}, {"Up", "Up"}}},
      {"cortex", "src", "", {{"MIDI", "MIDI"}, {"Audio", "Audio"}}},
      {"pcard", "row", "Holes", {{"long", "Joined"}, {"each", "Single"}}},
      {"pcard", "mode", "", {{"exact", "In time"}, {"live", "Live"}}},
      {"matr", "order", "", {{"back", "Alternate"}, {"chance", "Random"}}},
      {"psyb", "ppk", "", {{"soft", "Soft first"}, {"gal", "Galloping"}, {"off", "Offbeat"}, {"trip", "Triplet"}, {"oct", "Octave jumps"}, {"bar", "Last free"}}},
      {"vxsyn", "g16", "", {{"roll", "Rolling"}}},
      {"carou", "tun", "Keys", {{"pentmin", "Minor 5"}, {"pentmaj", "Major 5"}}},
      {"carou", "fill", "Ring", {{"all", "Full"}, {"keys", "Per key"}}},
      {"carou", "dir", "Direction", {{"both", "Opposed"}}},
      {"meldo", "way", "Melt", {{"fade", "Fade"}, {"split", "Split"}, {"start", "A to B"}, {"open", "A opens"}}},
      {"etrum", "way", "Melt", {{"fade", "Fade"}, {"split", "Split"}, {"start", "A to B"}, {"open", "A opens"}}},
      {"meldo", "zone", "", {{"off", "Both"}, {"on", "Split"}}},
      {"meldo", "stk", "Copies", {{"near", "Beside"}, {"key", "In key"}}},
      {"meldo", "gst", "Glide", {{"free", "Smooth"}, {"key", "In key"}}},
      {"meldo", "pst", "Pitch", {{"free", "Smooth"}, {"key", "In key"}}},
      {"meldo", "copy", "LFO 2", {{"off", "Own"}, {"later", "Later"}, {"flip", "Flipped"}, {"twice", "Double"}}},
      {"meldo", "l1k", "LFO 1", {{"note", "Per note"}, {"song", "With song"}}},
      {"meldo", "l2k", "LFO 2", {{"note", "Per note"}, {"song", "With song"}}},
  };
  return all;
}
