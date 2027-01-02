// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: makes a changeable copy of a track's instrument (docs/native-ui/changeable-copies.md): which dials, in how many
// steps, which notes, how large it gets; records it through 421Thalamus, run after run, beside everything else; and puts it in the
// track's place. window.cpp is the window for it.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/ui/widgets.h"
#include "devices/copy_def.h"
#include "value.h"

namespace fn {
class AppCore;
}
namespace fn::song {
class Song;
}

namespace fn::copies {

inline constexpr int kDials = 8, kStartDials = 4, kVersions = 4, kSteps = 5, kMostSteps = 9, kMostNotes = 12;
// the whole keyboard: a recording every few keys from kLow to kHigh, further where the track plays further, each in several
// strengths of touch. How closely (Plan::detail) decides how large the copy gets
inline constexpr int kLow = 24, kHigh = 96;
struct Detail { const char* name; int every, touches; };
inline constexpr Detail kDetails[] = {{"Light", 6, 2}, {"Standard", 4, 4}, {"Fine", 3, 6}, {"Every key", 1, 8}};
inline constexpr int kDetailCount = 4, kStandard = 1;  // Standard is the recommended one

struct Dial {
  dev::CopyDial d;         // def: where it stands now
  int steps = kSteps;
  double place(double v) const;   // 0..1
  double value(double at) const;
};
struct Version { std::string name; fm::Value inst; };  // another setting of the instrument
struct Plan {
  std::string track, name;
  SkColor color = 0;
  fm::Value inst;            // the instrument as it was when the plan was made
  std::string plug;          // a plug-in: its key
  std::string first;         // a plug-in: the settings to start from; empty = as it stands now
  std::map<std::string, double> at;  // a plug-in: where all its parameters stand then, 0..1; empty = as they are
  bool spare = false;        // a plug-in: the copy only goes along with the song, for where the plug-in is missing
  std::vector<Dial> dials;   // chosen
  std::vector<Version> versions;
  std::vector<int> notes;
  double held = 2.5, rel = 1.5;
  bool full = false;
  bool whole = false;        // to be played anywhere: the whole keyboard
  int detail = kStandard;    // of kDetails, for the whole keyboard
  std::vector<std::vector<double>> used;  // where the song's lanes take these dials together, and the touch there: recorded first (make() fills it in)
};
struct Run { std::vector<double> at; double vel = .8; int version = 0; bool keeps = true, together = false; };  // together: several dials moved, or a place of the song  // version 0 = the sound as it is
std::vector<Run> runsOf(const Plan& p);
struct Size { double bytes = 0; int runs = 0, kept = 0; double seconds = 0; };  // seconds: of sound that is recorded
Size sizeOf(const Plan& p);
std::string sizeText(double bytes);  // "14 MB", "1.2 GB"

// every dial the instrument has, the ones worth keeping first: what a lane or a modulator moves, what a recipe for this plug-in
// names (recipes.inc), its main dials, then the rest
std::vector<Dial> dialsOf(const song::Song& s, int track);
bool canCopy(const song::Song& s, int track, std::string* why = nullptr);  // it has an instrument that plays notes
bool hasNotes(const song::Song& s, int track);                              // notes to record; without them only the whole keyboard
Plan planFor(const song::Song& s, int track, bool full, bool whole = false);  // with its first dials chosen
std::vector<std::vector<double>> usedPlaces(const song::Song& s, int track, const std::vector<Dial>& dials);  // empty: no lane moves them
std::vector<int> notesOf(const song::Song& s, int track, bool whole, int detail = kStandard);

// records it. step(done 0..1, seconds left or -1); end("") = the track is frozen, else what went wrong, "stopped" after stop()
struct Work;
std::shared_ptr<Work> make(AppCore& app, Plan p, std::function<void(double, double)> step, std::function<void(std::string)> end);
void stop(AppCore& app, const std::shared_ptr<Work>& w);
bool busy();
// several in one go, one after the other; it goes on when the window is closed. step(which of them, done, seconds left);
// end(how many froze, what went wrong first: "" nothing, "stopped" after stop())
struct Batch;
std::shared_ptr<Batch> makeAll(AppCore& app, std::vector<Plan> plans, std::function<void(int, double, double)> step, std::function<void(int, std::string)> end);
void stop(AppCore& app, const std::shared_ptr<Batch>& b);
std::vector<int> plugTracks(const song::Song& s);  // the tracks with a plug-in instrument that can be frozen

void open(AppCore& app, int track);  // window.cpp: the window "Keep dials"
void openAll(AppCore& app);          // window.cpp: copies of every plug-in instrument, for a computer that lacks them
bool unfreeze(AppCore& app, int track);  // the real instrument back, a plug-in's dials too

// copies that rest beside plug-ins (song/copy_track.cpp). follow: where the plug-ins stand now, for them. stepIn: they play where
// the plug-in is missing, and make room where it is back; `fresh`: the song was just opened. What it did in words, "" = nothing
void follow(AppCore& app);
// leave.cpp: the song is about to go to somebody else. Asks once for each plug-in it holds a copy of; go: it may leave now
void leave(AppCore& app, std::function<void(bool go)> then);
std::string stepIn(AppCore& app, bool fresh);

// ---- effects (effects.cpp, window_fx.cpp): a copy that learned how the effect answers, or takes of the track through it
struct FxPlan {
  std::string track, fx, name;
  SkColor color = 0;
  fm::Value value;           // the effect as it was
  std::string plug;          // a plug-in: its key
  std::vector<Dial> dials;   // chosen
  bool takes = false;        // the track recorded through it, a take for each step: exact, but only for what the track plays now
  bool spare = false;        // a plug-in: the copy only goes along with the song, for where the plug-in is missing
  std::map<std::string, double> at;  // a plug-in: where all its parameters stand, 0..1; filled in when it is made
  bool anyway = false;       // also when the copy turns out only roughly like the effect
  double secs = 0;           // of the track, for its takes
};
constexpr double kRough = -11;  // dB: a copy whose error lies less than that under the sound is not like the effect
std::vector<Dial> fxDialsOf(const song::Song& s, int track, const std::string& fx);
bool canCopyFx(const song::Song& s, int track, const std::string& fx, std::string* why = nullptr);
bool canTakeFx(const song::Song& s, int track, const std::string& fx, std::string* why = nullptr);
FxPlan fxPlanFor(const song::Song& s, int track, const std::string& fx);
Size sizeOf(const FxPlan& p);  // a learned copy: at most
struct FxWork;
// end("") = it is in the song; "rough <dB>" = nothing was changed, because it would not be close (make it again with `anyway`)
std::shared_ptr<FxWork> make(AppCore& app, FxPlan p, std::function<void(std::string)> end);
double progress(const FxWork& w);
double offOf(const FxWork& w);  // how far under the sound the learned copy's error lies, dB; 0 = not measured
void stop(AppCore& app, const std::shared_ptr<FxWork>& w);
void openFx(AppCore& app, int track, const std::string& fx);
std::vector<ui::MenuItem> fxRows(AppCore& app, int track, const std::string& fx);  // for the effect's menu
bool realFxBack(AppCore& app, int track, const std::string& fx);
void turnBack(AppCore& app, const std::string& plug, const std::vector<std::pair<std::string, double>>& to);  // a plug-in's dials, once it is loaded again

namespace part {  // shared by both
bool claim(bool on);  // one copy at a time
void endRehearsal(AppCore& app);  // the plug-ins have to play for a recording
void plugState(AppCore& app, const std::string& plug, const std::string& state);
std::vector<Dial> dialsOfDevice(const song::Song& s, int track, const fm::Value& device, const std::string& fx);  // fx "": the instrument
}  // namespace part

}  // namespace fn::copies
