// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 15): analysis and AI, tied together for the app. AppCore makes one AiServices; it owns
// the job threads, the network and key store, the model store (stems, ONNX Runtime, Cortex), the sample library, the
// skills registry and the assistant, registers their commands in the ONE command registry and opens their screens:
//   Assistant (axolotl chat), Generate window, Split into stems, Sample listening, Cortex models, Check my mix.
// The song is reached only through SongBridge (filled by AppCore), so this module never wraps another one: where a song
// change is not built yet (stage 7/8/10 own them) the bridge function is empty and the feature says what it did instead.
#pragma once
#include "song/arrange_range.h"
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "ai/assistant.h"
#include "ai/connect.h"
#include "value.h"
#include "ai/generate.h"
#include "ai/listen.h"
#include "ai/models.h"
#include "ai/own_model.h"
#include "ai/plan_chat.h"
#include "ai/net.h"
#include "ai/stems.h"
#include "ai/train.h"
#include "ai/speech.h"
#include "ai/voice.h"
#include "core/ui/view.h"
#include "song/song.h"

namespace fn::frame { class AppFrame; class Registry; }

namespace fn::ai {

// a split stem (or the audio it came from), held in memory while the user listens to it
struct StemPart {
  std::string name;
  uint32_t color = 0;  // ARGB
  std::shared_ptr<const std::vector<float>> L, R;
  double rate = 44100;
};

struct SongBridge {
  std::function<song::Song*()> song;                                   // the open song (null = none)
  std::function<void(int track, const char* key)> toggle;              // "mute" | "solo"
  std::function<bool(int track, const char* key, double v)> setNum;    // "vol" (0..1.25) | "pan" (-1..1); false = not built yet
  std::function<void(double bpm)> setBpm;
  std::function<bool(int track, const std::string& type)> addDevice;   // false = not built yet
  std::function<bool()> undo;
  std::function<bool()> playing;
  std::function<long long()> dropouts;                                 // buffers the engine was late for so far
  std::function<int()> selectedTrack;                                  // -1 = none
  // what shows as selected: a track, tracks.size() = the Master, -1 = nothing; and selecting it from the assistant's tabs
  std::function<int()> shownTrack;
  std::function<void(int)> showTrack;
  // MIDI notes into the song (a new clip on the selected / a new track); returns what happened in words
  std::function<std::string(const std::vector<GNote>&, const std::string& name)> writeNotes;
  // task W1-A: drums, bass and chords as new looped tracks, one undo step; returns what happened in words
  std::function<std::string(const std::string& genre, const MusicKey& key, int bars, uint32_t seed)> startLoop;
  // new audio tracks from files (stems); returns what happened in words
  std::function<std::string(const std::vector<std::string>& wavs, const std::string& name)> addAudio;
  // the chosen stems as tracks, one undo step, in place of the clip they were split from ("" = a file: from the song's
  // start). said = what happened in words; false = nothing was added (said "" = no song is open)
  std::function<bool(const std::string& clip, const std::vector<StemPart>&, const std::string& name, std::string& said)> addStems;
  // the chosen parts as layers of that clip, seen and edited in the Spectrum view (spectral/layers.h); what is in none of them
  // goes into Other, so the layers are the whole clip. original = the clip's recording as it was split
  std::function<bool(const std::string& clip, const StemPart& original, const std::vector<StemPart>&, std::string& said)> addLayers;
  // `part` taken out of `from` (a layer's key; "" = the clip has no layers yet) as a layer of its own. whole = `from` as it was heard
  std::function<bool(const std::string& clip, const std::string& from, const StemPart& whole, const StemPart& part, std::string& said)> addLayer;
  // listening outside the song: a stem from `at` seconds, the one before stops; returns its number. hearing(number) =
  // nothing else was started or stopped since
  std::function<int(const StemPart&, double at)> hear;
  std::function<bool(int)> hearing;
  std::function<void()> hush;
  // the production skills (studio.h)
  std::function<void()> edited;                                        // the song was changed: screen and engine follow
  std::function<std::vector<int>()> selectedTracks;                    // the tracks of the selection, in song order
  std::function<void(int track)> selectTrack;
  std::function<std::vector<std::string>()> selectedClips;             // clip ids
  std::function<bool(song::RangeSel&)> markedRange;                    // the time range marked in the arrangement
  // a render of `song` (a changed copy of the open one) to a WAV file, off the speakers: these tracks (none = all), beats
  std::function<void(const fm::Value& song, const std::vector<std::string>& tracks, double from, double to, double tail,
                     std::function<void(const std::string& wav)> done)> listen;  // "" = it did not work
  std::function<std::pair<double, double>()> compareRange;             // the beats versions are measured over: the loop, else 8 bars from the playhead
  std::function<void(float gain)> mixTrim;                              // the mix's listening level (1 = as it is)
  std::function<std::string()> openClip;                               // the clip in the piano roll ("" = closed)
  // the Generate window (generate_window.cpp)
  std::function<std::pair<int, int>()> noteKey;                        // the note editor's key: root, index in pr::scales() (0 = none)
  std::function<std::vector<int>()> selectedNotes;                     // of the clip in the piano roll, indexes in Song::clipNotes()
  std::function<SkRect()> notesRect;                                   // the note editor on the screen, window points (empty = closed)
  std::function<void(double beat)> play;                               // from this song beat
  std::function<void()> stop;
  // the microphone, for a spoken question: mic opens or closes it (done(false, why) = it did not open), micTake appends what
  // it heard since the last call, mono, and returns its rate
  std::function<void(bool on, std::function<void(bool ok, const std::string& why)> done)> mic;
  std::function<double(std::vector<float>&)> micTake;
  std::function<std::vector<song::Song::LaneChord>()> chordSet;        // the Chord Match set in use
  std::function<void()> chordsChanged;                                 // the song's chord lane was written
  std::function<void(const std::string& clip, std::function<void(Audio)> done)> hearClip;  // one clip alone, without effects; empty = it did not work
};

// The notes as a Standard MIDI File (type 0, 480 ticks per beat).
bool writeMidiFile(const std::string& path, const std::vector<GNote>& notes, double bpm, std::string& err);
// writes notes as a new MIDI clip on `track` (or the first instrument track when that one can't hold notes), after the
// track's last clip, as one undo step; returns the track index used, -1 when the song has no instrument track
int writeNotesClip(song::Song& s, int track, const std::vector<GNote>& notes, const std::string& name, double& atBeat);
// Sing to notes: pitch track (the engine's a2m) -> notes in beats at `bpm`.
std::vector<GNote> singToNotes(const Audio& a, double bpm);

void addBuiltInSkills(Skills& sk, SongBridge& b, frame::Registry& cmds, struct AiServices& ai);

class JobPump;
class Studio;
struct GenMemory;  // what the Generate window keeps while the app runs (generate_window.cpp)

struct AiServices {
  AiServices(ui::Window& w, frame::AppFrame& f, SongBridge bridge, std::unique_ptr<Http> http = makePlatformHttp(),
             std::unique_ptr<KeyStore> keys = makePlatformKeyStore());
  ~AiServices();

  ui::Window& win;
  frame::AppFrame& frame;
  SongBridge bridge;
  std::unique_ptr<Http> http;
  std::unique_ptr<KeyStore> keys;
  Jobs jobs;
  ModelStore store;
  StemSplitter splitter;
  VoiceAi voice;  // stage 15b: AI voices
  Speech speech;  // a spoken question, read on this computer
  bool micOn = false;  // the assistant listens: nothing else reads the microphone meanwhile
  CortexStore cortex;
  CortexTrainer trainer;  // Cortex's Train page
  SampleLibrary samples;
  Skills skills;
  std::unique_ptr<Studio> studio;  // the production skills' shared part
  Assistant assistant;
  // Fortuan's own model (ai/own_model.h, ai/own_chat.cpp)
  std::unique_ptr<Brain> brain;
  void ownAnswer(const std::string& text);
  void ownCancel();                 // Stop: what it still answers is thrown away
  void ownWrong();                  // the last answer was wrong: kept as a lesson, and undone
  // Connect Claude (ai/connect.h): off until the user adds Fortuan to Claude; then it stays on
  std::unique_ptr<Link> claude;
  ui::View* openConnect();
  std::string connectClaude();      // the line to Claude, on; returns <settings>/claude
  std::string addToClaude();        // writes the extension and opens it; returns what to do next
  void addToClaudeCode(std::function<void(std::string)> said);
  void disconnectClaude();
  ui::View* connectView = nullptr;
  std::unique_ptr<PlanChat> plan;       // chat here on the user's own plan
  void chatOnPlan(std::function<void(std::string)> said);  // signs in if needed, then the assistant answers with it
  std::string platform, dir;  // settings folder of the app

  // background work with the result on the UI thread (the pump drains it on frames, no timer)
  void work(std::function<std::function<void()>(Jobs::Cancel)> w);
  void kick();

  ui::View* openAssistant(const std::string& text = "");  // text: put in its field, not sent
  ui::View* openGenerate();
  // Find Instrument (find.h): which instrument sounds in the marked area of a clip's recording or of one of its layers
  struct FindStart { std::string clip, layer, layerName; StemPart sound; Mark mark; };
  ui::View* openFind(const FindStart& q);
  ui::View* openSplit(const std::string& wavPath = "", const std::string& clip = "");  // clip: the one that plays that file
  ui::View* openVoices(const std::string& wavPath = "");
  ui::View* openSamples();
  ui::View* openCortex();
  // task W1-E: the Mix check answers (rest/mixcheck.cpp sets it); kind: "" = everything, or headroom hot clash mono highpass
  std::function<std::string(const std::string& kind)> mixAnswer;
  // a song plays a real-instrument model that is not on this computer yet: downloaded once, then modelsChanged
  void needCortex(const std::string& id);
  std::function<void()> modelsChanged;
  void singToNotesFrom(const std::string& wavPath);
  void saveSamples();

  // what the screens show (tests read these)
  std::string lastSplitInfo, lastMixReport, lastVoiceInfo;
  std::vector<GNote> generated;
  ui::View* assistantView = nullptr;
  ui::View* generateView = nullptr;
  std::shared_ptr<GenMemory> genMemory;
  std::vector<std::string> tabs;  // track ids of the assistant's tabs (the Master: "__master"), oldest first
  void songMoved();  // the selection or the song changed: the assistant's tabs and cards follow

 private:
  std::set<std::string> fNeeded;  // asked for since the app started
  void registerCommands();
  JobPump* fPump = nullptr;
  struct OwnTalk;
  std::shared_ptr<OwnTalk> fOwn;
  void ownTest(size_t at);
};

}  // namespace fn::ai
