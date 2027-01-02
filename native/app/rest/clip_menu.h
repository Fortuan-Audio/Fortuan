// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the clip's right-click menu as the old web app had it (clip_menu.cpp) and the windows it opens
// (clip_windows.cpp): Convert to MIDI, Slice.
#pragma once
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/ui/widgets.h"
#include "files/audio.h"
#include "song/song.h"

namespace fn {
class AppCore;
}
namespace fn::rest {

// ---- commands of the menu (one undo step each; false = nothing changed)
void warpReset(AppCore& app, const std::string& id);
bool warpAuto(AppCore& app, const std::string& id);                     // Beats for drums, Complex for everything else
void warpFit(AppCore& app, const std::vector<std::string>& ids);         // the same mode for clips that just got their warp, without a word
int warpToHits(AppCore& app, const std::string& id);                    // a warp marker on every hit; how many were new
int quantizeAudio(AppCore& app, const std::string& id, double grid, double strength);  // one hit per grid line moves onto it
bool warpToBeats(AppCore& app, const std::string& id, bool markers);    // markers on every beat, or only the tempo
bool reverseClips(AppCore& app, const std::vector<std::string>& ids);
bool cropAudio(AppCore& app, const std::string& id);                    // new audio with only the used part
bool normalizeClips(AppCore& app, const std::vector<std::string>& ids, double db);
bool crossfade(AppCore& app, const std::string& id, bool linear);       // with the next clip, or between the selected ones
bool chordsToLane(AppCore& app, const std::string& id);
std::vector<std::string> sameClips(const song::Song& s, const std::string& id);  // the clip's copies that are not linked to it

// ---- bounces: a part of the song alone as audio, then a clip of it
struct Placed { std::string name, src, dst, trackName; double at = 0, len = 0; bool keepLevel = false; std::vector<std::string> mute, remove; };
void renderPart(AppCore& app, const song::Song::BouncePart& part, double from, double to, double tail,
                std::function<void(files::Pcm)> done, std::function<void()> failed = {});  // tail in seconds
// one undo step: the audio as a clip on track `dst`, or on a new track right below `src` ("" = the end); clips muted / removed
bool placeAudio(AppCore& app, const files::Pcm& a, const Placed& p, const char* label);
// (bounce.cpp) what is picked on several tracks is rendered one track after the other and lands as one undo step
// Bounce: the audio stands in front of what each clip was made from, in its place on its track; one undo step
struct BounceHow { int sound = 0; bool tail = true; };  // 0 the instrument or the clip alone, 1 with the track's effects, 2 with fader and pan too
BounceHow bounceHow(AppCore& app);                       // as it was used last (kept in the settings)
void setBounceHow(AppCore& app, const BounceHow& h);
const char* bounceSound(int sound, bool notes);          // its name; notes: the clip is one of notes
bool bounceClips(AppCore& app, const std::vector<std::string>& ids);
constexpr int kTurnOver = -1, kTurnFront = 1 << 20;      // the other side; the newest audio
bool turnClipsTo(AppCore& app, const std::vector<std::string>& ids, int level);  // 0 = what came first (song.h Sides)
void openBounceBox(AppCore& app, std::optional<SkPoint> at = {});  // Sound and Tail, then Bounce, for what is selected (bounce_box.cpp)
bool consolidateClips(AppCore& app, const std::vector<std::string>& ids);  // one clip per track without the devices, in their place
bool pasteAsAudio(AppCore& app);  // the copied clips at the playhead, with their tracks' instruments and effects
bool bounceSelected(AppCore& app);  // the one Bounce command: the picked clips, else those of the selected track, or its group

// ---- windows
void openAudioToMidi(AppCore& app, const std::string& clipId);
// asks what to do with each file (add, stems, notes, tempo), then places them one after the other; track -1 = a new one
void addAudioFiles(AppCore& app, std::vector<std::string> paths, int track, double beat);
void openSlicer(AppCore& app, const std::string& clipId);
// the notes of the audio on a track, as Voice Effects takes them for Sing it once ("beat,length,note;..."); says what it found
// or, with `from`, the melody of another track's notes (melodyPart)
std::string learnPart(AppCore& app, const std::string& trackId, const std::string& from = {});
// where a part can be learned from: the take on this track (id ""), then the tracks that hold a melody, each with its name
std::vector<std::pair<std::string, std::string>> partSources(const song::Song& S, const std::string& trackId);
std::string melodyPart(const song::Song& S, const std::string& trackId, int* count = nullptr);  // one note at a time: the highest that sounds
bool sampleToSampler(AppCore& app, const std::string& name, const std::string& buf);  // a sound of the song on every key of a new Sampler track

void openWarp(AppCore& app, const std::string& id);  // warp on when it was off, and the warp view inside the clip
void installClipMenu(AppCore& app);
// the pictures of a menu's icon row, for other menus with the same entries
enum class MenuIcon { Duplicate, Mute, Delete };
std::function<void(SkCanvas*, SkPoint, SkColor)> menuIcon(MenuIcon k);

}  // namespace fn::rest
