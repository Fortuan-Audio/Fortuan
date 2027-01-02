// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 6): the arrangement's link to the sound engine.
// The window apps link 421Thalamus in-process (libthalamus, thal_engine.cpp, CMake option FN_ENGINE); the headless tests
// and the browser build use SimEngine, a clock with the same contract and no sound. The UI never waits on the engine:
// a song loads on a worker thread, the playhead and meters are read from atomics on display frames.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "song/live_event.h"
#include "song/measure.h"
#include "song/tempo.h"

namespace al::mm {
struct Result;
}
namespace fn::perform { class Deck; }  // perform/deck.h

namespace fn::song {

struct Meter {
  float l = 0, r = 0;  // peak 0..1+ (linear) over the meter periods since the last call
  // every meter line since the last call, oldest first: the scrolling pictures take one column from each, so none is lost
  // when the UI polls slower than the engine measures (empty = the one line in l, r and scope)
  struct Col { float l = 0, r = 0; std::vector<int8_t> scope; };
  std::vector<Col> cols;
  float corr = 0;      // left/right correlation -1..1 (stage 8: the Mixer's stereo screens)
  float rms = 0;       // average level (linear) of the louder side since the last call; below 0 = not measured, only falling
  std::vector<int8_t> scope;
  float lufsI = -70, lra = 0, tpMax = 0;   // the master, since the last loudnessReset(): integrated (gated) LUFS, range LU, highest true peak (linear)
  // task MWV, the master only (and only while scopes are on): every sample since the last call, interleaved L R, 16 bit,
  // and the same (mono) of the tracks asked for with watch(): the Map's wave, spectrum and stereo picture
  std::vector<int16_t> pcm;
  double rate = 48000;
  std::vector<std::pair<std::string, std::vector<int16_t>>> watched;
  // true peak (linear, the louder side; tpL, tpR each side), loudness momentary / short-term (LUFS): always of the master, of a
  // track only while loudness() asks
  float tp = 0, tpL = 0, tpR = 0, lufsM = -70, lufsS = -70;  // the node's last frames, interleaved L R (-127..127, scaled to its own peak); empty = none
};

// one report of a Pro EQ's live spectrum (about 30 a second, native/engine/core/eqs_spec.h): 200 log-spaced points from 10 Hz to
// 22 kHz in dB, after the EQ and (Pre+Post) before it; moves = how far its reacting bands move it now, dB by band
struct EqSpectrum {
  std::string id;
  std::vector<float> post, pre, moves;
};
// one report of the analyser's live picture of a track or "@master" (about 30 a second; native/engine/core/spec_taps.h)
struct LiveSpectrum {
  static constexpr int P = 320;    // log-spaced points, 20 Hz to 20 kHz
  std::string id;
  std::vector<float> db;           // P levels in dB
  std::vector<int8_t> frames;      // the last frames, interleaved L R (127 = scale)
  float scale = 0, corr = 0;
  float col[6] = {0, 0, 0, 0, 0, 0};  // lowest, highest sample of the time since the last report, in three parts
};

struct PlayedNote { // original >= 0 is a Key Magnet report
  int pitch = 0; float vel = 0, seconds = 0; int original = -1; uint16_t guide = 0;
  uint32_t player = 0; bool corrected = false; uint16_t bypassGesture = 0;
};
// Live with parts (song/live_play.h decides, native/engine/thalamus/parts/live.inc plays): what goes round, what takes over and
// which tracks go on round their own part. Beats of the song. Numbers of parts only rise: a new one for every start of the
// transport and for every waiting part; once the engine says that `next` has taken over, its number is the playing part's.
struct LiveSet {
  bool on = false;
  double to = -1;                     // off: the song goes on from there (-1 = from where it is)
  uint32_t id = 0;
  double a = 0, b = 0;
  struct Next {
    uint32_t id = 0;                  // 0 = nothing waits
    double a = 0, b = 0;
    std::vector<double> at;           // beats in the playing part where it may take over, rising; the part's end always is one
    bool now = false, stop = false;   // at once; no part, everything rests
    int pass = 0;                     // not before the end of this round (then `at` is empty)
    double glide = 0;
    bool mid = false;                 // a lies inside the part: it comes in there, notes held there start; later rounds are whole
    bool operator==(const Next&) const = default;
  } next;
  struct Hold { std::string track; double a = 0, b = 0; bool operator==(const Hold&) const = default; };
  std::vector<Hold> hold;
  bool operator==(const LiveSet&) const = default;
};
struct LiveNow {                      // what is heard now
  bool on = false, rest = false;      // rest: a part's rule said stop
  uint32_t id = 0, made = 0;          // made: the part the engine works on already, a moment ahead of the ear
  int pass = 0;                       // which round of the part (1 = the first)
  double beat = 0, tick = 0;          // tick: beats since Live runs, on the engine's straight line; it never jumps
};
// The set list (core/set_list.h): the next song, made ready beside the one that plays, so that it takes over where a part would, on
// the bar and without a gap. `start` is the part it begins with; its number has to be higher than every number the playing song
// gives its parts (LivePlay::songNumber). The change is a waiting part of the playing song with that number and `stop`.
struct NextScene {
  fm::Value scene;                    // Song::sceneLive
  std::string dir, autoList;          // Song::autoListJson
  TempoMap tempo;
  LiveSet start;
};
struct NextSong {
  // Ready: the change will have no gap. Failed: it has to be loaded the usual way, at the change. Taken: it is the engine's song
  // now and has been heard since the change; the app shows it and says so (nextShown)
  enum State { None, Loading, Ready, Failed, Taken } state = None;
  uint32_t id = 0;
  bool shares = false;                // Failed: both songs use the same plug-in (one is a copy of the other)
  bool again = false;                 // Failed: only the sound card's rate is another one now; ask again
  std::string why;
};
// The Stage's test sound (docs/stage-space.md, "Test sounds"): one of the room's own sounds stands in the room, or goes round
// the listener, so a room is heard without the song. Song::roomTest fills one in from the song's room.
struct RoomTest {
  bool on = false;
  bool again = false;           // start the loop from its beginning (another sound always does)
  int sound = 0;                // its place in al::stage::testSounds (dsp/al_stage_test.h): clap, beat, pluck, keys, noise, click
  double x = 0, y = 2, z = 0;   // metres from the listener's ears: right, front, up
  bool round = false;           // it goes round the listener, as far away and as high as it stands
  double turnSec = 8;           // one turn (below 0: the other way)
  double db = -6;
  int room = 1, wall = 0;       // places in al_stage_room.h's lists
  double tail = 100, amt = 0;   // the room's tail length in % and its amount in dB
  bool headphones = false;
};
// Effects that turn the sound down (compressors, limiters, gates, duckers, de-essers, the Sidechain's pump, the Volume
// Shaper, the LFO Shaper, Step FX with its Gate steps, the Resonance Suppressor).
bool reducesGain(const std::string& fxType);
// How far such an effect turns the sound down now, in dB (0 = not at all), from its display report v (the engine's "dr").
float reductionDb(const std::string& fxType, const float* v, int n);
// The Mixer's live sign of an effect (docs/native-ui/mixer.md, "Live effect signs"): what it does to the sound right now, as
// one amount. Down: it turns the sound down (orange). Shape: it shapes the sound or adds its own, a Pro EQ's reacting bands,
// a delay's echoes, a reverb's tail (blue). Drive: it pushes the sound into a curve (yellow). Clip: it cuts the peaks (red).
enum class Sign { None, Down, Shape, Drive, Clip };
Sign signOf(const std::string& fxType);
// How much, 0..1, from its display report: for Down the dB it takes away (24 dB fill the bar), for Clip the dB it cuts (12),
// for Drive how hard the sound is pushed into the curve, for Shape how far a reacting band moves (12 dB) or how loud the
// added echoes are (-54 to -6 dB). Small amounts are drawn larger than they are (a root), so 1 dB can be seen.
float signAmount(const std::string& fxType, const float* v, int n);
// A song's effect {id, type, on, p}: is it a Pro EQ with a band that reacts to the sound (only such an EQ has a sign)?
bool eqReacts(const fm::Value& fx);
// The type such an effect's sign is worked out by, as its settings stand (the functions above take it): "" = it has no sign, a
// Pro EQ that stands still; "shaper.move" and "ftsf.move" = an LFO Shaper on the filter or the pan and a Step FX without a
// Gate step, which shape the sound and don't turn it down; else its own type.
std::string signType(const fm::Value& fx);

class Engine {
 public:
  virtual ~Engine() = default;
  virtual std::string name() const = 0;       // "421Thalamus" / "no sound (test clock)"
  virtual bool hasSound() const = 0;
  // Loads a scene (JSON text, fm::scene) on a worker; done(ok, error or summary) is called later from poll().
  virtual void load(const std::string& sceneJson, const std::string& workDir, std::function<void(bool, std::string)> done) = 0;
  // task W2-C: the scene as the song holds it (Song::sceneLive), without text or a file. The engine takes over what differs from
  // the scene before and keeps the rest playing; fresh = another song (nothing of the one before goes on).
  virtual void loadScene(const fm::Value& scene, const std::string& workDir, bool fresh, std::function<void(bool, std::string)> done);
  virtual bool loading() const = 0;
  // task RST-A: the song's tempo changes. Set just before load(); from then on every beat given to this class is a song beat
  // and every beat it gives back too: the engine link puts them on 421Thalamus' straight line (song/tempo.h).
  void setTempo(const TempoMap& m) { fMap = m; }
  const TempoMap& tempoMap() const { return fMap; }
  virtual void play(double beat) = 0;
  // task NGP6: play after a head start of inMs (the count-in clicks a 'cin' line armed play in it); the test clock counts it
  virtual void playIn(double beat, double inMs) { lastCountInMs = inMs; play(beat); }
  double lastCountInMs = 0;
  virtual void stop() = 0;
  virtual void hush() { ++hushes; }           // every sound ends now: held notes, pedals and tails
  int hushes = 0;
  int partsSent = 0;                          // sets of parts given to the test clock
  virtual void setLoop(bool on, double a, double b) = 0;
  // Live with parts. While it is on the loop above rests. A set takes effect with nothing loaded again and no gap
  virtual void setParts(const LiveSet& s) { (void)s; }
  virtual LiveNow liveNow() { return {}; }
  // the set list. Between the change and nextShown() everything the app still says about the song before is left out
  virtual void prepareNext(const NextScene& n) { (void)n; }
  virtual void dropNext() {}
  virtual NextSong nextSong() { return {}; }
  virtual void nextShown() {}
  virtual bool heldBeat(const std::string& track, const LiveNow& now, double& beat) { (void)track; (void)now; (void)beat; return false; }  // where a held track is; false = it is not held
  virtual bool heldRound(const std::string& track, const LiveNow& now, uint32_t& no, int& round) { (void)track; (void)now; (void)no; (void)round; return false; }  // the part's number it is held in and which round of it
  // Settings > Audio: the sound card ("" = the system's default), its rate and buffer (0 = as they are). Before the first
  // song loads it is only kept; later the output opens again. done(ok, what went wrong) from poll(). A card that is not
  // there: the default plays instead and ok is false.
  bool outputPlays = true;  // after setOutput() answered: the chosen output or the default one is open
  virtual void setOutput(const std::string& uid, double rate, int buffer, std::function<void(bool, std::string)> done) {
    outputUid = uid; outputRate = rate; outputBuffer = buffer;
    if (done) done(true, "");
  }
  std::string outputUid;
  double outputRate = 0;
  int outputBuffer = 0;
  // the sound card at 2, 4 or 8 times the engine's rate (0 = as the engine, -1 = the highest it takes) and with which filter
  // (dsp/al_hqsrc.h); set before setOutput(), which opens the output with them. The buffer stays the engine's.
  int outputUpsample = 0;
  std::string outputUpsampleFilter;
  // the sound card for Fortuan alone (thal::openOutput, `direct`): 0 shared, 1 in its own whole numbers, 2 the system makes them. As above
  int outputDirect = 0;
  // a source of the app's own on the output instead of the song (thal::pullPlay); an empty one ends it
  virtual void playPull(std::function<void(float* left, float* right, int frames)> f) { (void)f; }
  std::function<void()> beforePlay;   // called just before the song is told to play (whoever holds the output gives it back)
  virtual bool playing() const = 0;
  virtual double beat(double now) = 0;        // the beat the engine is at (now = the UI frame clock, seconds); it is heard late() later
  // How long after that the ear hears it: the sound card, Bluetooth, what the song's effects hold back. The picture waits that long
  // (ArrangeScreen::beatNow); the levels come that late by themselves. 0 where beat() is the heard one already (Live with parts).
  virtual double late() { return 0; }
  virtual double bpm() const = 0;
  // The beat heard `age` seconds ago (the output's latency taken off): where a note played then belongs. NaN = not playing.
  // pass = how often the loop had come round by then (0 = the first time through) since playback started.
  /* age < 0: what sounds soon */ virtual double heardBeat(double age, int* pass = nullptr) { (void)age; if (pass) *pass = 0; return NAN; }
  virtual uint32_t pass() { return 0; }       // which pass of the song plays (thal::pass), for dots with a random range
  virtual void refreshLatency() {}            // a recording starts: the output's latency is read again
  // Per track id, the meters since the last call; false when nothing new arrived. The master comes as id "@master".
  virtual bool meters(std::vector<std::pair<std::string, Meter>>& out) = 0;
  // Gain reduction and live signs. watch: effect id -> type of the effects whose reduction or sign is shown (only these
  // reports are read). reductions: per effect id the most it turned down since the last call, in dB; ids without news
  // are left out. signs: per effect id the most it did since the last call (signAmount), and for a Pro EQ how far each
  // of its bands moves now, in dB by band.
  virtual void watchReductions(std::unordered_map<std::string, std::string> watch) { fWatch = std::move(watch); }
  virtual void reductions(std::unordered_map<std::string, float>& out) { out.clear(); }
  // db, ms: of a clipper or limiter only: the most it took off, and the Clipper's longest unbroken cut (db -1: neither)
  struct Live { float amount = 0; std::vector<float> moves; float db = -1, ms = 0; };
  virtual void signs(std::unordered_map<std::string, Live>& out) { out.clear(); }
  virtual void poll() = 0;                    // UI thread, every frame: runs finished load callbacks

  // ---- task NUI13: plug-ins (VST3) through the engine's line protocol (plugins, plugparams, plugset, plugvals,
  // plugpreset, plugstate, pluglist, editor). send() never waits: done gets the answer line on the UI thread (from
  // poll()). Plug-in events ({"ev":"editor"}, {"ev":"plug"}) reach onEvent on the UI thread. Builds without a plug-in
  // host answer {"ok":false,"error":...} at once.
  virtual void send(const std::string& line, std::function<void(const std::string& answer)> done) {
    if (done) done("{\"ok\":false,\"error\":\"this build has no plug-in host\"}");
  }
  // ---- what sounds, as plain calls (thalamus.h has the numbers). The engine keeps up with them in the order they are made; the ones
  // marked * reach the sound at once, also while a song is loading. Here: kept for the checks.
  struct Clicks { std::vector<float> sound[4]; std::vector<double> at; std::vector<uint8_t> level; double gain = 0.5; };
  virtual void click(Clicks c) { lastClick = std::move(c); lastClickNew = true; }           // the metronome; no beats = off
  virtual void clickGain(double gain) { lastClick.gain = gain; lastClickNew = false; }      // *
  virtual void countIn(Clicks c) { lastCountIn = std::move(c); }                             // before playIn; at: seconds before the start
  struct Listening { std::string mode = "stereo"; bool mono = false, swap = false, dim = false, dc = false; int balance = 0; double ceil = 0, trim = 0; bool hasCeil = false; };
  virtual void listen(const Listening& l) { lastListen = l; }                                // *
  virtual void outLevel(double level, double sec, double from = -1) { (void)level; (void)sec; (void)from; }  // *
  virtual void testTone(bool on, const std::string& type, double hz, double db) { (void)on; (void)type; (void)hz; (void)db; }  // *
  // done on the UI thread, from poll(): whether that effect is there
  virtual void difference(const std::string& track, int at, const std::string& fx, bool on, std::function<void(bool)> done) { (void)track; (void)at; (void)fx; (void)on; if (done) done(false); }
  Clicks lastClick, lastCountIn;
  bool lastClickNew = false;  // the last word about the metronome was a set of clicks, not its level alone
  Listening lastListen;
  std::function<void(const std::string& line)> onEvent;
  // The UI thread waits for answers (a song is being saved and wants its plug-ins' settings): poll() until ready() says so, at
  // most `seconds`. The plug-in calls that need this thread go on meanwhile, nothing else of the window does. False = too long.
  virtual bool waitFor(const std::function<bool()>& ready, double seconds) {
    for (int i = 0; i < 50 && !ready(); ++i) poll();
    (void)seconds;
    return ready();
  }
  // the sound card: {"ev":"devices"} (one came or went), "default-output", "rate", "buffer", "roundtrip", "keydelay" (the measured delays)
  std::function<void(const std::string& line)> onDevice;
  // `ready` is called from an engine thread when something waits for poll() and nothing did before, so that the app can
  // sleep at rest and still hear about answers and events. It must only post a message to the UI thread.
  virtual void whenReady(std::function<void()> ready) {}
  // what an instrument heard in the microphone ({"ev":"vxs"} Sing Synth, {"ev":"vxk"} Mouth Kit; native/instruments/vx_kit_io.h).
  // UI thread, from poll(); age = how many seconds ago the line was written.
  std::function<void(const std::string& line, double age)> onVoice;
  virtual bool pluginWindows() const { return false; }  // plug-in windows can open here (the Mac and Windows apps)
  // a small picture of a plug-in's window, taken in a process of its own (engine/plug/plug_snap.h): waits, for a worker thread.
  // Empty = not here.
  using WindowPicture = std::function<bool(const std::string& path, const std::string& uid, const std::string& file, int seconds, const std::function<bool()>& stopped)>;
  virtual WindowPicture windowPicture() const { return {}; }
  // the names of a plug-in's own presets, read into a file in such a process too (plugPresets there, the format of its lines)
  using PresetNames = WindowPicture;
  virtual PresetNames presetNames() const { return {}; }
  virtual void setPluginsApart(bool) {}                 // plug-ins in processes of their own (engine/plug/apart.h)
  virtual void setPluginRooms(const std::vector<std::string>& alone, const std::vector<std::string>& proven) { (void)alone; (void)proven; }  // "path|uid": each in one of its own; all together in one
  // the helper computer (docs/native-ui/helper.md), as thalamus.h says
  virtual void setHelper(const std::string&, const std::string&, const std::vector<std::string>&, int again = 0) { (void)again; }
  // what the helper says about itself; same: both are the same Fortuan. Waits for the network: for a worker thread
  using AskHelper = std::function<std::string(const std::string& host, const std::string& key, bool& same, std::string& err)>;
  virtual AskHelper askHelper() const { return {}; }
  virtual std::vector<std::string> findHelpers() { return {}; }
  virtual std::string newHelperKey() { return {}; }
  virtual bool serveHelp(bool on, const std::string&, const std::map<std::string, std::string>&, std::string& err, const std::string& about = "") { (void)about; if (on) err = "no engine"; return !on; }
  virtual std::vector<unsigned long> pluginProcesses() const { return {}; }  // the pids of those processes
  // a spare computer that takes over (engine/thalamus/parts/twin.inc). lead: keep the one at host in step ("" = off). spare: be
  // it (false: the port is taken). leaveOut: plug-in files it must not load
  virtual void spareLead(const std::string&, const std::string&) {}
  virtual bool spare(bool on, const std::string&, const std::vector<std::string>&) { return !on; }
  virtual std::string spareState() const { return {}; }  // in words, "" when off
  virtual void setPluginsOff(bool) {}                   // safe mode: no plug-in loads from now on
  // the automation lanes the engine plays itself (its 'auto' command; Song::autoListJson)
  // Clip launching (the 'clips' command, switched on the frame, no reload): a track's clips replaced by nodeJson
  // ({"clips":[...]}) from `atBeat` on. false = refused (the caller reloads the scene instead). The test clock logs them.
  virtual bool launch(const std::string& track, const std::string& nodeJson, double atBeat) { (void)track; (void)nodeJson; (void)atBeat; return false; }
  // params: a 'params' list applied right after it (the knobs that left the list go to their own value). The test clock keeps both.
  virtual void setAuto(const std::string& listJson, const std::string& params = "") { lastAuto = listJson; lastAutoParams = params; ++autosSent; }
  // a knob that modulators move is in the hand: its new own value ({..address..,"b":0..1}, song/knobs.h), without a new list
  virtual void autoBase(const std::string& json) { lastBase = json; }
  std::string lastAuto, lastAutoParams, lastBase, lastParams;
  uint64_t autosSent = 0;
  // a launch was refused after all and the scene has to be loaded again (asked once a frame; reading it clears it)
  virtual bool takeReload() { return false; }
  // task NBM: the engine's status as one JSON object (render time, callbacks, overloads, device); "" when it has none.
  // Takes the engine's locks: the benchmark asks at step edges only, never per frame.
  virtual std::string statusJson() { return ""; }
  // How much of the time it has the engine needs to make the sound: % since the last call, 100 = the sound breaks up; the
  // busier of its two threads (device, playback). -1 = nothing to measure (no engine, no output). One caller, about once a
  // second (the CPU meter); atomics only.
  virtual double engineLoad() { return -1; }
  // The output guard (engine/mix/out_guard.h): 0 = all is well, 1 a blast, 2 a runaway howl, 3 stuck to one side; while not 0
  // the sound card gets silence until guardRelease() or the next play. The test clock keeps what the tests put in.
  virtual int guardState() { return guardSim; }
  virtual void guardRelease() { guardSim = 0; }
  virtual void guardOn(bool on) { guardWanted = on; }
  int guardSim = 0;
  bool guardWanted = true;
  // Energy saver, "Engine rests when stopped": on = while nothing plays, sounds or listens the engine may stop working out
  // blocks (the card stays open and gets silence); whatever needs it wakes it in the same block. Atomics only
  virtual void rest(bool on) { (void)on; }
  virtual bool resting() { return false; }    // it does so now
  // The same for every channel: how much of ONE processor core each track (and "@master": its effects) needs, in %, split
  // into its instrument, each effect (by id) and the rest. Average since the last call; false = nothing new (nothing was
  // rendered, or the engine is busy): what was read before still holds. One caller: song::TrackLoads.
  struct TrackLoad {
    double pct = 0, inst = 0, rest = 0;
    bool frozen = false;  // plays the engine's own background recording
    std::vector<std::pair<std::string, double>> fx;
    double instTop = 0;          // the longest it took for one step of `step` ms since the last call, in ms
    std::vector<double> fxTop;   // the same of each effect, in the order of fx
    double step = 0;
  };
  virtual bool trackLoads(std::map<std::string, TrackLoad>& out) { (void)out; return false; }
  virtual double upsampleMs() { return 0; }   // what upsampling to the sound card adds to the delay
  virtual double blockMs() { return 0; }      // the same as a time: how long the engine has for one of them
  virtual int blockFrames() { return 0; }     // samples the sound card takes at once (0 = it has not played yet)
  virtual long long dropouts() { return 0; }  // buffers the engine was late for since the output opened
  // stage 7b: a job line (the engine's 'ajob' command, e.g. a warp render); runs on the engine's job threads, this call
  // waits for the answer (call it from a worker thread). "" = this engine runs no jobs.
  virtual std::string runJob(const std::string& jobJson) { (void)jobJson; return ""; }
  // stage 8 (Mixer): live values while a fader, pan or send moves, without a new scene. The list is the engine's
  // 'params' command list as JSON text: [{"n":"<track id>"|"@master","k":"vol"|"pan"|"gain"|"send","v":..,"from":..}].
  virtual void params(const std::string& listJson) { lastParams = listJson; ++paramsSent; }
  // task RST-A: live spectra of tracks ("@master" = the master), for the spectrum overlay: `ids` are the ones shown now (ask
  // again at least every 5 s). spectrum(id) = the newest curve: 200 points, 10 Hz to 22 kHz in equal steps of pitch, each
  // byte b = 12 - b / 2 dB; `seq` counts the reports. Empty while the track is silent or not asked for.
  virtual void showSpectra(const std::vector<std::string>& ids) { spectraShown = ids; }
  struct Spectrum { std::vector<uint8_t> pts; uint64_t seq = 0; };
  virtual Spectrum spectrum(const std::string& id) { (void)id; return {}; }
  std::vector<std::string> spectraShown;
  // stage 8: the stereo pictures (scopes) in the meter lines, only while the Mixer shows them
  virtual void scopes(bool on) { scopesOn = on; }
  // the loudness and the true peak of every track in the meter lines, only while the Mixer's levels show them
  virtual void loudness(bool lufs, bool truePeak) { lufsOn = lufs; truePeakOn = truePeak; }
  bool lufsOn = false, truePeakOn = false;
  // the Pro EQs whose graph shows (device ids "f1,f2"; pre = the ones drawn Pre+Post). Asked again every second or two while
  // they show, "" = none; the engine measures nothing else. eqSpectra: the reports since the last call (false = none).
  virtual void eqSpectrum(const std::string& ids, const std::string& pre) { eqIds = ids; eqPre = pre; ++eqAsked; }
  virtual bool eqSpectra(std::vector<EqSpectrum>& out) { (void)out; return false; }
  std::string eqIds, eqPre;
  // the display reports of the devices whose picture shows (ids with commas, "" = none): what the engine's drRead gives, about 30
  // a second. Reports since the last call (false = none).
  struct DeviceReport { std::string id; int count = 1; std::vector<float> v; };
  virtual void wantReports(const std::string& ids) { reportIds = ids; }
  virtual bool deviceReports(std::vector<DeviceReport>& out) { (void)out; return false; }
  std::string reportIds;
  // the level at each device of the track whose devices are in sight ("" = none, "@master"): the engine measures only that one. peak:
  // of what comes out (0..1 and over), louder: how many dB the device makes the sound louder, over about a second (0 while it is
  // silent), in and out: how loud it is there (dB). "inst": what the instrument gives. The newest of each since the last call, by the devices' ids (false = none).
  struct DeviceLevel { std::string id; float peak = 0, louder = 0, in = -120, out = -120; std::vector<float> sound = {}; };  // sound: what went in and came out (devices/sound_view.h)
  virtual void showLevels(const std::string& track) { levelsOf = track; }
  virtual bool deviceLevels(std::vector<DeviceLevel>& out) { (void)out; return false; }
  std::string levelsOf;
  // the measuring devices (Loudness, Meter, Spectrum, Tuner; song/measure.h): what the pictures that show need now, empty = none
  // shows. measured: one report per device since the last call; the loudness of a Loudness or Meter comes also while nothing shows
  virtual void measureFor(const std::vector<MeasureAsk>& shown) { measuring = shown; }
  virtual bool measured(std::vector<DeviceMeasure>& out) { (void)out; return false; }
  virtual void measureReset(const std::string& id) { (void)id; }  // its integrated loudness, range and highest peak start again; "*" = all devices'
  std::vector<MeasureAsk> measuring;
  int eqAsked = 0;
  // task SPB: the tracks that must answer at once (selected, armed, played from the keyboard). While a song plays, the engine
  // renders every other track a little ahead on its own thread (two buffers), so a busy screen or a heavy track cannot
  // break the sound; these tracks stay in the device's own short buffer. Cheap to call often: sent only when it changed.
  // armed = those of them that are about to be played or sung on: the engine gets ready for them (its small buffer).
  void liveTracks(std::vector<std::string> ids, std::vector<std::string> armed = {}) {
    for (auto* l : {&ids, &armed}) {
      std::sort(l->begin(), l->end());
      l->erase(std::unique(l->begin(), l->end()), l->end());
    }
    if (ids == liveIds && armed == liveArmed) return;
    liveIds = std::move(ids);
    liveArmed = std::move(armed);
    ++liveSent;
    sendLiveTracks();
  }
  std::vector<std::string> liveIds, liveArmed;
  // the setting audio.lowMonitor: a track that is played or sung on answers as fast as it can (it does not wait for slower tracks,
  // and the sound card's buffer is small meanwhile); the song itself stays in time
  void reducedLatency(bool on) { if (on != lowMonitor) { lowMonitor = on; sendLiveTracks(); } }
  bool lowMonitor = true;
  // the setting audio.skipSlow: a track that is played or sung on leaves out its own effects that would delay it by more than
  // this many milliseconds (0 = none are left out)
  void skipSlow(double ms) { if (ms != slowMs) { slowMs = ms; sendLiveTracks(); } }
  double slowMs = 0;
  int liveSent = 0;
  // how late everything is (the engine's {"cmd":"lat"}): asked when the pointer comes over a device, at most twice a second
  struct Latencies {
    double rate = 0;
    struct Track { int inst = 0, all = 0; bool low = false; std::vector<int> fx, skip; };  // skip: effects left out while the track is played
    std::map<std::string, Track> tracks;  // by track id, "@master"
  } latencies;
  void askLatencies();
  int64_t latAsked = 0;  // steady clock, ns
  // "No delay" or "3 ms delay (144 samples)"; "" = not known yet. fx = the effect's place in its track's list, -1 = the instrument
  std::string delayOf(const std::string& track, int fx) const;
  std::string delayOfAll(const std::string& track) const;  // the whole track: its instrument and the effects that are on
  static std::string delayText(int frames, double rate);
  // the analyser: the tracks it shows ("@master,t3"; asked again every second or two, "" = none), and the reports since the
  // last call, oldest first (false = none)
  virtual void showSpectra(const std::string& ids) { spectrumIds = ids; }
  virtual bool spectra(std::vector<LiveSpectrum>& out) { (void)out; return false; }
  std::string spectrumIds;
  virtual void loudnessReset() {}  // the integrated loudness, its range and the highest true peak start again
  virtual void watch(const std::vector<std::string>& trackIds) { watching = trackIds; }  // task MWV: at most three
  std::vector<std::string> watching;
  uint64_t paramsSent = 0;
  bool scopesOn = false;
  // stage 10: a note played live on a track's instrument (the piano roll's keys, note sound, keyboard piano).
  // Counted here so the headless tests see what would sound.
  uint64_t note(const std::string& track, bool on, int pitch, float vel, bool record = false) {
    (on ? notesOn : notesOff)++;
    if (on && onSound) onSound();
    uint64_t attack = 0;
    if (record) attack = liveRecorded(track, {on ? LiveEvent::On : LiveEvent::Off, pitch, vel});
    else liveNote(track, on, pitch, vel);
    if (onNote) onNote();
    return attack;
  }
  std::function<void()> onNote;  // a note was played live: the pictures should look (frames may be standing)
  // the notes the shown track's instrument gets (the song's and live ones), for its picture; "" = none
  virtual void watchNotes(const std::string& track) { (void)track; }
  virtual void playedNotes(std::vector<PlayedNote>& out) { (void)out; }
  virtual void magnetStrength(const std::string&, uint32_t, int) {}
  // what that instrument last told of its own state (Instrument::drRead, up to 64 numbers); false: nothing new
  virtual bool playedReport(std::vector<float>& out) { (void)out; return false; }
  int notesOn = 0, notesOff = 0;
  std::function<void()> onSound;  // task MWV: a key or a preview starts: the levels and the Map wake up in a standing song
  // task NGP2: a one-shot sound outside the song (Sample browser preview, the spectral editor's Hear): R empty = mono,
  // rate = the sound's own rate (the engine resamples). Never waits. Counted here so the headless tests see what would sound.
  void preview(const std::vector<float>& L, const std::vector<float>& R, double rate, float gain = 0.8f) {
    ++previewsPlayed;
    if (onSound) onSound();
    previewFrames += (int64_t)L.size();
    previewRate = rate;
    playPreview(L, R, rate, gain);
  }
  // the same from `at` seconds, the samples shared with the caller and not copied (split stems, minutes long)
  void previewFrom(std::shared_ptr<const std::vector<float>> L, std::shared_ptr<const std::vector<float>> R, double rate, double at, float gain = 0.8f) {
    if (!L) return;
    ++previewsPlayed;
    if (onSound) onSound();
    previewFrames += (int64_t)L->size();
    previewRate = rate;
    previewAt = at;
    playPreviewFrom(std::move(L), std::move(R), rate, at, gain);
  }
  void previewStop() { ++previewStops; stopPreviews(); }
  // The Stage's test sound. It has a room of its own, so it sounds whether the song's Space is on or the song plays, past
  // every meter and never in an export. Call it again with other values to move it or change the room while it plays
  // (nothing changes in a step); on false fades it out and lets the room ring out. Never waits. Kept here so the
  // headless tests see what would sound.
  void roomTest(const RoomTest& t) {
    lastRoomTest = t;
    ++roomTests;
    if (t.on && onSound) onSound();
    sendRoomTest(t);
  }
  // where it is now (it glides to where it is put, and moves when it goes round); false: nothing of it sounds
  virtual bool roomTestWhere(double& x, double& y, double& z) {
    x = lastRoomTest.x; y = lastRoomTest.y; z = lastRoomTest.z;
    return lastRoomTest.on;
  }
  RoomTest lastRoomTest;
  int roomTests = 0;
  virtual void sendRoomTest(const RoomTest& t) { (void)t; }
  bool testSounds = false;  // tests without an engine: a preview counts as heard as long as this is true
  virtual bool previewing() { return testSounds; }  // one sounds; also lets go of the samples of finished ones
  int previewsPlayed = 0, previewStops = 0;
  int soundingPreview() { return previewing() ? previewsPlayed : -1; }  // which one sounds now, -1 = none (ui::HeardSound)
  int64_t previewFrames = 0;
  double previewRate = 0, previewAt = 0;
  virtual void playPreview(const std::vector<float>& L, const std::vector<float>& R, double rate, float gain) { (void)L; (void)R; (void)rate; (void)gain; }
  virtual void playPreviewFrom(std::shared_ptr<const std::vector<float>> L, std::shared_ptr<const std::vector<float>> R, double rate, double at, float gain) { (void)L; (void)R; (void)rate; (void)at; (void)gain; }
  virtual void stopPreviews() {}
  virtual void holdPreviews(bool on) { (void)on; }  // previews and references played from now wait until false: the output opens at another rate
  // scrubbing: a stretch of the song's sound (its first sample at `from` seconds) runs to where the hand is, both ways, and is
  // silent while the hand rests. Counted here for the headless tests
  void scrubSound(std::shared_ptr<const std::vector<float>> L, std::shared_ptr<const std::vector<float>> R, double rate, double from) { ++scrubSounds; scrubFrom = from; playScrub(std::move(L), std::move(R), rate, from); }
  void scrubTo(double sec) { scrubAt = sec; moveScrub(sec); }
  void scrubStop() { ++scrubStops; endScrub(); }
  int scrubSounds = 0, scrubStops = 0;
  double scrubFrom = 0, scrubAt = -1;
  virtual void playScrub(std::shared_ptr<const std::vector<float>> L, std::shared_ptr<const std::vector<float>> R, double rate, double from) { (void)L; (void)R; (void)rate; (void)from; }
  virtual void moveScrub(double sec) { (void)sec; }
  virtual void endScrub() {}
  // stand still: one moment goes on sounding (dsp/al_hold.h); another may take over while it sounds
  void holdSound(std::vector<float> L, std::vector<float> R, double rate) { ++holds; holding = true; if (keepHold) heldNow = L; playHold(std::move(L), std::move(R), rate); }
  void holdStop() { if (holding) endHold(); holding = false; }
  int holds = 0;
  bool holding = false, keepHold = false;   // keepHold: tests look at the sound
  std::vector<float> heldNow;
  virtual void playHold(std::vector<float> L, std::vector<float> R, double rate) { (void)L; (void)R; (void)rate; }
  virtual void endHold() {}
  virtual void padSong(std::shared_ptr<perform::Deck> d) { (void)d; }  // a song played from the pads sounds beside this one
  // the reference track (rest/references.cpp): from `at` seconds, past the meters and before the listening modes; L null = stop.
  // referenceLevel: true = the reference is heard and the mix runs on unheard
  using Samples = std::shared_ptr<const std::vector<float>>;
  virtual void referencePlay(Samples L, Samples R, double rate, double at) { (void)R; (void)rate; if (L) { ++refPlays; refAt = at; } else ++refStops; }
  virtual void referenceLevel(bool on, float gain) { refOn = on; refGain = gain; }
  // the mix's listening level: the assistant's versions compared at one loudness. Heard only, never exported
  virtual void mixTrim(float gain) { trimNow = gain; }
  float trimNow = 1;
  int refPlays = 0, refStops = 0;
  double refAt = 0;
  bool refOn = false;
  float refGain = 1;
  // task NGP8: MIDI clock and time code out (421Thalamus times them to the sample, np_sync.h); syncDrain: the messages made
  // since the last call, each with the steady-clock time (ns) its sample left for the device. Any thread.
  struct SyncMsg { int64_t ns = 0; std::vector<unsigned char> bytes; };
  virtual void syncOut(bool on, bool clock, bool mtc, double fps, bool mmc = false) { (void)on; (void)clock; (void)mtc; (void)fps; (void)mmc; }
  virtual size_t syncDrain(std::vector<SyncMsg>& out) { (void)out; return 0; }
  // audio time code, LTC (thalamus.h: LtcWant, LtcNow). Without a sound engine: tests read `ltcWant` and put what arrives into `ltcSim`
  struct LtcWant { bool send = false; int out = 1, rate = 2; double levelDb = -12, startSec = 0, sendLateMs = 0, followLateMs = 0; bool follow = false; std::string inUid; int in = 0; double freewheelMs = 500; } ltcWant;
  struct LtcNow { bool sending = false, following = false, locked = false, inputOpen = false; double sendSec = -1, heardSec = -1, errMs = 0; int heardRate = 2, outChannels = 0, inChannels = 0; float inPeak = 0; std::string why; } ltcSim;
  virtual void ltcSet(const LtcWant& w) { ltcWant = w; }
  virtual LtcNow ltcNow() { return ltcSim; }
  // the notes of the instrument Outboard for the synths on the desk: `port` the name of the MIDI output, ns 0 = at once. One thread
  struct HardwareNote { int64_t ns = 0; std::string port; unsigned char b[3] = {}; };
  virtual size_t hardwareDrain(std::vector<HardwareNote>& out) { (void)out; return 0; }
  // Ableton Link (native/engine/thalamus/thalamus.h has the whole story): the song keeps tempo and beat with others on this network.
  // Without a sound engine nothing is there; tests put what the others do into `linkSim`
  struct LinkWant { bool on = false, startStop = false; double bpm = 120, bar = 4, offsetMs = 0; } linkWant;
  struct LinkNow { bool can = false, on = false, playing = false, held = false; int peers = 0; double bpm = 0, beat = 0, waitBeats = 0, offMs = 0, behindMs = 0; } linkSim;
  int linkJoins = 0;
  virtual void linkSet(const LinkWant& w) { linkWant = w; if (linkSim.can) { if (w.on && !linkSim.on && !linkSim.peers) linkSim.bpm = w.bpm; linkSim.on = w.on; } }
  virtual LinkNow linkNow() { return linkSim; }
  virtual void linkFollowed(double bpm) { (void)bpm; }                    // before the song gets the session's tempo
  virtual void linkFresh() {}                                             // another song was opened
  virtual void linkJoinStart() { ++linkJoins; }                           // before a Play that somebody else pressed
  // Fortuan Bridge (common/daw_bridge_dev.h): another DAW that Fortuan sits in. Tests put what it does into `dawSim`
  struct DawNow { bool there = false, playing = false; double bpm = 0; } dawSim;
  virtual DawNow dawNow() { return dawSim; }
  virtual const char* dawUid() { return "fortuan-bridge"; }                // the output that is the DAW
  virtual void dawListen(void (*wake)(void*), void* user) { (void)wake; (void)user; }  // called on a thread of the bridge
  virtual void dawHear(void (*heard)(void*, const uint8_t*, int), void* user) { (void)heard; (void)user; }  // its MIDI, on the sound thread
  virtual void dawSend(const uint8_t* b, int n) { (void)b; (void)n; }      // MIDI to it
  virtual void linkTempo(double bpm) { if (linkSim.on) linkSim.bpm = bpm; }  // the song's tempo, to the others
  // sound over the network with it (native/engine/mix/np_link_audio.h): the mix and copies of tracks go out, others' channels are the input
  // "link", a stereo pair for each of `from`
  struct LinkChan { std::string peer, name; bool operator==(const LinkChan& o) const { return peer == o.peer && name == o.name; } };
  struct LinkTrack { std::string id, name; bool operator==(const LinkTrack& o) const { return id == o.id && name == o.name; } };
  struct LinkSound { bool on = false, mix = false; std::vector<LinkTrack> tracks; std::vector<LinkChan> from;
    bool operator==(const LinkSound& o) const { return on == o.on && mix == o.mix && tracks == o.tracks && from == o.from; } } linkSoundNow;
  std::vector<LinkChan> linkOffers;   // tests: what the others offer
  bool inputIsNetwork = false;        // the input in use is "link": no microphone is asked for
  virtual void linkSound(const LinkSound& w) { linkSoundNow = w; }
  virtual std::vector<LinkChan> linkChannels() { return linkOffers; }
  // task NTE: Sing to notes. hear opens or closes the microphone (uid "" = the default input); hearTake appends what it heard
  // since the last call, mono, in blocks with the song beat heard at each block's start (NAN = the song stands still), and
  // returns the rate. Here, without a sound card, tests put the sound into `heard`.
  struct HearBlock { int frames = 0; double beat = 0; };
  struct Heard { double rate = 0; std::vector<float> x; std::vector<HearBlock> blocks; } heard;
  virtual void hear(bool on, const std::string& uid, std::function<void(bool, std::string)> done) {
    (void)on; (void)uid; if (done) done(heard.rate > 0, heard.rate > 0 ? "" : "no microphone");
  }
  virtual double hearTake(std::vector<float>& x, std::vector<HearBlock>& blocks) {
    x.insert(x.end(), heard.x.begin(), heard.x.end());
    blocks.insert(blocks.end(), heard.blocks.begin(), heard.blocks.end());
    heard.x.clear(); heard.blocks.clear();
    return heard.rate;
  }
  virtual void liveNote(const std::string& track, bool on, int pitch, float vel) { (void)track; (void)on; (void)pitch; (void)vel; }                    // UI thread, every frame: runs finished load callbacks
  // ---- export (stage 16): renders a scene offline into a stereo 32-bit float WAV (out) at `rate`, from beat `from` to beat
  // `to` plus `tail` seconds. Playback stops first. done(ok, the engine's answer as JSON text) comes from poll().
  // autoList: the automation and modulators it plays (Song::autoListJson); "" = the ones that play now
  // background: a picture made while the song stands; refused while it plays, and cancelled by play, a reload or an export
  // more: other stems of the same stretch, rendered side by side with this one (each on a core of its own)
  struct BounceMore { std::string scene, out, autoList; };
  struct BounceJob { std::string scene, out, autoList; std::vector<BounceMore> more; double from = 0, to = 0, tail = 0, rate = 48000; bool background = false, soon = false; long long seed = -1; bool masterOnly = false; };  // seed: Song::exportSeed(), -1 = other random numbers every time
  // task W1-E (Mix check): what a measuring pass writes instead of a sound (`measure` in place of `out`): every track's level,
  // loudness and spectrum (dsp/al_mixmeasure.h). It is a render that steps aside: it does not start while something plays
  // (the answer has "busy") and gives up ("cancelled") as soon as somebody plays, records, exports or changes the song.
  // job.masterOnly (Foresight): the Master alone and what each second costs; it never stops another render, the answer is "busy"
  virtual void measure(const BounceJob& job, const std::string& workDir,
                       std::function<void(bool, std::string)> done) {
    (void)job; (void)workDir; done(false, "this engine cannot measure");
  }
  // the Sound seal (dsp/al_seal.h) of a stretch goes into job.out, always with job.seed; it steps aside as measure() does
  virtual void seal(const BounceJob& job, const std::string& workDir, std::function<void(bool, std::string)> done) {
    (void)job; (void)workDir; done(false, "this engine cannot seal");
  }
  // one device of the playing song (fx = the scene's fx index): on = start listening; off = done(ok, energy going in, coming
  // out) since then. Not ok when the song was loaded again in between.
  virtual void watchDevice(const std::string& track, int fx, bool on, std::function<void(bool, double, double)> done) {
    (void)track; (void)fx; (void)on; if (done) done(false, 0, 0);
  }
  virtual void bounce(const BounceJob& job, const std::string& workDir, std::function<void(bool, std::string)> done) {
    (void)job; (void)workDir; done(false, "this engine cannot export");
  }
  virtual double bounceProgress() const { return 0; }  // 0..1 of the running export
  virtual void cancelBounce() {}
  // ---- recording (stage 16): tracksJson = [{"id","name","ch":[l,r]}], takes go into dir as WAV files. done(ok, answer):
  // start answers when the input is open, stop with {"takes":[{"id","path","beat","frames","rate"}]}.
  virtual void recordStart(const std::string& tracksJson, const std::string& dir, std::function<void(bool, std::string)> done) {
    (void)tracksJson; (void)dir; done(false, "this engine cannot record");
  }
  // the system's microphone permission: 1 allowed, 0 not asked yet (ask = the system asks now), -1 refused
  virtual int microphone(bool ask) { (void)ask; return 1; }
  std::string recordInput;   // task NGP8: the input recordStart records from ("" = the default, "computer" = the computer's sound)
  // the takes as far as they are on the disk now, while the recording goes on: the same answer as recordStop's
  virtual void recordNow(std::function<void(bool, std::string)> done) { done(false, "not recording"); }
  virtual void recordStop(std::function<void(bool, std::string)> done) { done(false, "not recording"); }
  // What is played live, the app's thread: a finger's note moves alone on a track of Song::mpeTracks, on any other it plays without the bend.
  virtual void live(const std::string& trackId, const LiveEvent& e) { (void)trackId; (void)e; }
  virtual uint64_t liveRecorded(const std::string& trackId, const LiveEvent& e) { live(trackId, e); return 0; }
  virtual int recordedPitch(uint64_t attack) const { (void)attack; return -1; }
  // The same from any thread, before the app's thread hears of it (a MIDI system's own); empty = there is none.
  virtual LiveSink liveSink() { return {}; }

 protected:
  TempoMap fMap;
  virtual void sendLiveTracks() {}
  std::unordered_map<std::string, std::string> fWatch;
};

std::unique_ptr<Engine> makeSimEngine();
// 421Thalamus measures a channel's levels more often than its stereo picture, so many meter lines carry no picture. An empty
// one means silence to every view, and the pictures blinked. This gives those lines the channel's last picture again, as long
// as it sounds and for at most kLines lines.
class ScopeHold {
 public:
  static constexpr int kLines = 15;
  void fill(const std::string& id, float l, float r, std::vector<int8_t>& scope) {
    Last& k = fLast[id];
    if (!scope.empty()) { k.scope = scope; k.age = 0; }
    else if (std::max(l, r) < 1e-4f || ++k.age > kLines) k.scope.clear();
    else scope = k.scope;
  }
  void clear() { fLast.clear(); }
 private:
  struct Last { std::vector<int8_t> scope; int age = 0; };
  std::unordered_map<std::string, Last> fLast;
};

// tests: the test clock makes up meters (and scopes) for every track while it plays
void setSimMeters(bool on);
void setSimNext(const std::string& how);  // the test clock's set list: "" = made ready, "shares" = refused, the songs share a plug-in
void setSimEarly(double seconds, std::function<void(const std::string& line)> lines = nullptr);  // sound from before Record in the takes that ask for it; the "early" and "difference" lines the app sends
void setSimTakeSeconds(double s);  // the length of the test clock's recorded takes (1 s)
void setSimInputDelay(double seconds);
// tests: what the test clock's measuring passes find (null = a tone per track)
void setSimMeasure(std::function<void(const std::string& scene, double seconds, al::mm::Result&)> f);
// The real engine when the program was built with it (FN_ENGINE), else the sim. argv0 = the program (plug-in scanner).
using EngineFactory = std::unique_ptr<Engine> (*)();
void setEngineFactory(EngineFactory f);
std::unique_ptr<Engine> makeEngine();
// FN_ENGINE builds (thal_engine.cpp): makeEngine() gives 421Thalamus from now on. Call before the AppCore is made.
void useThalamus(const char* argv0 = nullptr);  // argv0: this program (the VST3 scanner runs it as a child)
// First thing in main() of FN_ENGINE builds: true when this process is a VST3 scanner child; then return code.
bool pluginScannerChild(int argc, char** argv, int& code);
#ifdef AL_ALSA
void pluginWindowHost(unsigned long window, std::function<double()> scale, std::function<void()> wake);  // Linux, see thal::windowHost
void runPluginWindows();
#endif

}  // namespace fn::song
