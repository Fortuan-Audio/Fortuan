// Fortuan Native: Unmix, a song into up to seven parts by several models one after the other, and the safe way to run any
// split: as a program of its own beside the app (this same program with --split-work), at the lowest priority, with a limit on
// its memory. Whatever goes wrong there, the app and the computer go on (Ilja, 29 Dec 2026).
//
// Unmix: the band's model hears the song without the horns, the horns' model hears it without the band, one after the other.
// The parts always add up to the song: Other is the song minus every part that was asked for, so an instrument that was not
// ticked stays in Other. The usual order and High's extra passes were chosen by measuring (docs/native-ui/analysis-ai.md).
//
// Sax & Brass: the "wind" part of ZFTurbo's 53-instrument BS-RoFormer. Its two small graphs come with the app (ai/graphs/,
// made by tools/native-app/make_bsr53_graphs.py from our own code), its weights are downloaded and stay as published.
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "ai/stems.h"

namespace fn::ai {

enum UnmixPart { kVocals, kDrums, kBass, kGuitar, kPiano, kHorns, kOther, kUnmixParts };

struct UnmixStep {
  std::string model;               // key of the model that does it: "wind" "fis" "sw6" "n6"; "" = what is left
  std::vector<int> parts;          // UnmixPart
  std::vector<int> minus;          // taken out of the song before this model hears it
  double step = .75;               // how far the window moves, in windows (smaller = more overlap)
};
// The order of work. keep: which parts are wanted (empty = all). A step may take parts that are not wanted: the horns come out
// cleaner once the whole band is gone.
// order: own order, from the top down. A part that was moved up is taken out alone, before the ones under it; neighbours that are
// still in the usual order come out of one pass. Empty or the usual order: the plan that was measured.
std::vector<UnmixStep> unmixPlan(const std::vector<bool>& keep, int quality, const std::vector<int>& order = {});
// The parts in the order they are taken out, for the window's list: wanted or not, Other last.
std::vector<int> unmixOrder(const std::vector<int>& order = {});

// The models a split needs (without the runtime).
std::vector<const StemModel*> modelsFor(const SplitWant& w);
bool haveModel(const ModelStore& store, const StemModel& m);
// The wind model's published file -> the two weight files its graphs read, beside them in `dir`.
bool unpackWind(const std::string& ckpt, const std::string& dir, std::string& err);

// Stem Fission's two graphs, laid beside the published files they read their weights from.
bool layFission(const std::string& dir, std::string& err);

// The work itself, in this process: `in` at 44100 Hz, two channels. Files must be there. Unmix leaves Other empty.
struct SplitFiles { std::string runtime; std::vector<std::pair<std::string, std::string>> models; };  // key -> path
using StepSay = std::function<void(int step, int steps, double part)>;
// open(key, tensors in, tensors out): how a model runs; tests give a stand-in
using ModelOpen = std::function<ModelRun(const StemModel&, std::string& err)>;
bool runSplit(const SplitWant& w, const Audio& in, const ModelOpen& open, std::vector<Audio>& out, const StepSay& say,
              const std::atomic<bool>& cancel, std::string& err);

// The same in a program of its own. folder: an empty place for its files (made and taken away again).
bool runSplitApart(const std::string& program, const std::string& folder, const SplitWant& w, const SplitFiles& f, const Audio& in,
                   std::vector<Audio>& out, const StepSay& say, const std::atomic<bool>& cancel, std::string& err);
// First thing in main(): true = this run is such a program and has done its work.
bool splitChild(int argc, const char* const* argv, int& code);

}  // namespace fn::ai
