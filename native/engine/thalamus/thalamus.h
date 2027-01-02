// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// libthalamus: 421Thalamus as a library (task NUI1, C++ stage 1, 21 Dec 2026).
//
// One engine per process (the engine's state is one object inside the library). Two ways in:
//   - the line protocol (docs/native-state-protocol.md, the notes at the top of thalamus/engine.cpp): command() takes one
//     JSON line and the answer and every event come out through the sink, exactly as alengine says them on stdout. This
//     is what alengine (alengine_main.cpp) does for the Electron app.
//   - typed calls for an app that links the engine in-process (the native app, tests): play, stop, loop, a project,
//     parameters by handle, the playhead. They run the same code as the matching commands.
// Calls are safe from any one thread at a time except where noted; the typed calls and command() take the same lock.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "../../common/performed_clock.h"

namespace al { struct SceneDoc; struct JValue; }
namespace thal {

// ---- lines out ---------------------------------------------------------------------------------------------------
// Every answer and event is one line of JSON. The engine's writer thread hands them to 'line' in order and calls 'flush'
// after each batch. Default: stdout (alengine). Set before start().
void setSink(std::function<void(const std::string&)> line, std::function<void()> flush);
// task W2-C: the meters as plain data, about 60 times a second while they are on (four while nothing sounds). With a sink set
// (before start()) the {"ev":"meters"} line is not written at all. Called on the engine's meter thread; take what you need.
struct MeterFrame {
    double rate = 48000;
    bool playing = false;
    std::vector<float> t;             // per track, in the scene's order: peak L, R, RMS L, R, correlation (empty: a new song is not measured yet)
    std::vector<float> loud;          // per track, only while {"cmd":"meters","loud":"lufs,peak"} asks: true peak L, R, momentary and short-term LUFS
    bool newIds = false;              // ids is filled: with each new scene and every 2 s
    std::vector<std::string> ids;
    float m[9] = {};                  // the master: the same five, true peak L, R, momentary and short-term LUFS
    float li[3] = {};                 // since the last reset: integrated loudness, range, highest true peak
    struct Scope { int node = 0; std::vector<int8_t> lr; };   // a track's last 256 frames, interleaved, scaled to its own peak
    std::vector<Scope> scopes;
    std::vector<int16_t> pcm;         // the master's samples since the last frame, interleaved, at most 4096 frames
    struct Watched { std::string id; std::vector<int16_t> mono; };
    std::vector<Watched> watched;
    struct Eq { std::string id; std::vector<uint8_t> post, pre; };   // 200 points, 10 Hz to 22 kHz, dB = 12 - b / 2
    std::vector<Eq> eqs;
    struct Spectrum { std::string id; std::vector<int16_t> db256; float scale = 0; std::vector<int8_t> frames; float corr = 0; float col[6] = {}; };
    std::vector<Spectrum> spectra;
    struct Report { std::string id; bool instrument = false; int count = 1; std::vector<float> v; };   // what a device's or a track's instrument's picture shows
    std::vector<Report> reports;
    // the devices of the track that {"cmd":"levels"} names: the peak of what comes out, the energy going in and coming out (about a second)
    struct DeviceLevel { std::string id; float v[3] = {}; std::vector<float> sound; };   // sound: the sound picture (ChainSlot::Scope::read)
    std::vector<DeviceLevel> levels;
    // the measuring devices (engine/core/dev_tap.h): Loudness and Meter one reading per 100 ms, always; Spectrum, Tuner and Meter
    // the samples since the last frame (interleaved, at most 8192 frames), only the ones asked for with {"cmd":"tap","want":"a,b"}
    struct Reading { float M, S, I, LRA, tpL, tpR, pkL, pkR, corr, btL, btR, msL, msR; std::vector<float> dots, wave; };
    struct Tap { std::string id; std::vector<Reading> readings; std::vector<float> lr; };
    std::vector<Tap> taps;
};
void setMeters(std::function<void(MeterFrame&)> sink);
void say(const std::string& line);   // an event line through the same writer (any thread)

// ---- life ----------------------------------------------------------------------------------------------------------
// A VST3 scan runs each plug-in bundle in a child process that is this same program: call first thing in main().
// True when this process is such a child; then return 'code' from main.
bool scannerChild(int argc, char** argv, int& code);
// A picture of a plug-in's window, taken in such a child (engine/plug/plug_snap.h); waits for it, so call it on a worker.
bool plugWindowPicture(const std::string& path, const std::string& uid, const std::string& file, int seconds, const std::function<bool()>& stopped);
// The names of a plug-in's own presets, read in such a child into a file (plugPresets there); waits as well.
bool plugPresetNames(const std::string& path, const std::string& uid, const std::string& file, int seconds, const std::function<bool()>& stopped);
// Before start(): the VST3 host, the plug-in windows' key and size events (as lines), the program's own path (scanner child).
void init(const char* argv0);
// On the Mac the main thread must run the plug-in windows: body runs on a thread and its code ends the process there.
// Elsewhere body runs here. Without the VST3 SDK it is just body().
int hostMain(const std::function<int()>& body);
// task NUI13: an app that runs the system's window loop on its own main thread (Fortuan Native) calls this once, on that
// thread, after init(), instead of hostMain: plug-in windows then open in the app. Never call a typed call or command()
// on that thread while another thread may be inside one: plug-in calls wait for the main thread (run them on a worker).
void attachWindows();
#ifdef AL_ALSA
// Linux, before attachWindows(): the app's X11 window (0 = it has none), how many of its pixels a point is, and what wakes the
// main thread (called from any thread), which then calls runWindows()
void windowHost(unsigned long window, std::function<double()> scale, std::function<void()> wake);
void runWindows();
#endif
// the main thread waits for an answer of the engine: runs the plug-in calls that wait for this thread, for at most ms
void pumpWindows(int ms);
// task NUI13: safe mode (the app started after a crash): no plug-in is loaded from now on (a project's plug-ins are left out).
void pluginsOff(bool off);
// Plug-ins in processes of their own, so that one that crashes does not end the app (plug/apart.h). For plug-ins loaded from now on.
void pluginsApart(bool on);
// "path|uid": those that each have a process of their own, and the proven ones, which share one. {"ev":"plugran","list":[...]}, once a
// minute while plug-ins run, says how long each has and how heavy it is
void pluginsRooms(const std::vector<std::string>& alone, const std::vector<std::string>& proven);
// the helper computer (docs/native-ui/helper.md): which plug-ins (path|uid) run on it, finding it, and being one.
// here: uid\npath -> path of this computer's plug-ins; about: what it says about itself to who knows the code. again: another number
// = the plug-ins that came back because the helper was gone go there once more. pluginsHelperAbout waits: for a worker thread
constexpr int kHelperPort = 4213;
void pluginsHelper(const std::string& host, const std::string& key, const std::vector<std::string>& files, int again = 0);
std::string pluginsHelperAbout(const std::string& host, const std::string& key, bool& same, std::string& err);
std::vector<std::string> pluginsHelpers();   // "name\taddress"
std::string pluginsHelperKey();
bool pluginsServe(bool on, const std::string& key, const std::map<std::string, std::string>& here, std::string& err, const std::string& about = "");
std::vector<unsigned long> pluginProcesses();   // their pids: the app counts as in front while a plug-in's window is
void start();               // threads (formats, pending output, device watcher, meters, latency), then the "ready" line
bool command(const std::string& line);   // one protocol line; false after "quit" (then call shutdown)
// What is played, for a track, from any thread: straight into the live queue, past the commands (which may be busy). a: the pitch, or a
// controller's number. Finger*: one finger of an MPE controller (channel 0..15), it moves its own note: bend in semitones, the rest 0..1.
// at: when it sounds (steady clock, ns), 0 = now; a release that is for now also takes back what was still to come of that note.
enum class Live { On, Off, Cc, Bend, Press, Panic, FingerOn, FingerOff, FingerBend, FingerPress, FingerSlide, MagnetBypass };
void live(const std::string& trackId, Live kind, int a, float v, int channel = 0, int64_t at = 0, uint32_t player = 0, uint64_t take = 0);
int recordedPitch(uint64_t attack); // before note effects; -1 pending, -2 sounded with correction off
// Local preference for attacks from this input. 0 removes the preference.
void magnetStrength(const std::string& trackId, uint32_t player, int strength);
bool hasTrack(const std::string& trackId);   // the scene that plays has it
// A spare computer that takes over (parts/twin.inc, docs/native-ui/spare.md). Lead: send the song, Play, Stop, dials and played notes to
// the one at host ("" = off). Follow: play them a hair behind, silent until the leader's sound stops; leaveOut: plug-in files not to load
// (a licence for one computer at a time). port 0 = 4214. false: the port is taken. Both: the same 12-letter code as the helper computer's.
void spareLead(const std::string& host, const std::string& key, int port = 0);
bool spareFollow(bool on, const std::string& key, const std::vector<std::string>& leaveOut = {}, int port = 0);
struct SpareNow { int role = 0; bool joined = false, armed = false, took = false, badRate = false; uint64_t late = 0, slips = 0; };   // role: 0 off, 1 leads, 2 follows
SpareNow spareNow();
bool pingLine(const std::string& line);  // any thread, never waits on a command: answers a {"cmd":"ping"} line; false if not one
void shutdown();            // every engine thread ends, the device closes, every line said so far reaches the sink
int selftest();             // the checks that need no sound card; says its line; 0 = all passed
std::string devicesLine();  // {"backend":..,"defaultOutput":..,"devices":[..]}

// ---- typed calls (the native app) ------------------------------------------------------------------------------------
// Each returns the body of the matching command's answer ("\"ok\":true,..." without the braces) where there is one.
std::string loadProject(const std::string& scenePath);   // as {"cmd":"project","path":..}
// task W2-C: the song after an edit, in memory (mix/scene_load.h: SceneDoc; the nodes an edit left alone are the same pointers as in
// the call before). The engine takes over only what differs and keeps everything else playing: "way" in the answer says how
// (none, values, clips, part, whole; parts/edit.inc). fresh: another song.
// song, upto: see setValues; upto = the stamp of the newest value that is in this scene.
std::string applyScene(const al::SceneDoc& doc, bool fresh = false, uint32_t song = 0, uint64_t upto = ~0ull);
std::string openOutput(const std::string& uid, double rate = 0, int buffer = 0,   // as {"cmd":"open"}; 0 = the device's own
                       int upsample = 0, const std::string& filter = "",        // parts/upsample.inc: 0 = off
                       int direct = 0);   // parts/direct.inc: 0 shared, 1 the output for Fortuan alone in its own whole numbers, 2 alone, the system makes the numbers
// The output plays what this function writes (two channels at the output's rate, on the device's thread: no locks, no memory) in place of
// the song, unchanged but for Fortuan's own level. Another call replaces it, pullStop() gives the output back to the song.
using PullFn = std::function<void(float* left, float* right, int frames)>;
void pullPlay(PullFn f);
void pullStop();
void closeOutput();                                       // as {"cmd":"close"}
std::string play(double beat = 0, double inMs = 0);       // as {"cmd":"play"}
// During a scene load, ask the next callback to start the song already in memory. False means use play() on the command thread.
bool playAtOnce(double beat, uint32_t song, bool appLoading = false);
void stop(bool hush = false);                              // as {"cmd":"stop"}
bool stopAtOnce(bool hush = false);                        // never waits. Follow with stop() if false (device gone, or a helper computer plays along) or if a play is queued on the command thread.
// Energy saver (parts/rest.inc): the engine may sleep while the song stands; it wakes in the callback that finds something to do, so
// nothing starts later. resting(): it sleeps now. Atomics: any thread, any time.
void setRest(bool on);
bool resting();
bool loop(bool on, double aBeat = 0, double bBeat = 0);  // as {"cmd":"loop"}; false when b <= a or out of range
std::string status();                                      // as {"cmd":"status"}

// A parameter by handle (the value engine's table, 'pmap'): base 0..1, raw in the parameter's own unit when hasRaw.
// gen = the table's generation from the pmap answer. Takes the command lock as the 'pv' command; the audio thread reads lock-free.
// Returns 1 when posted, 0 for an unknown handle, -1 for a stale or missing table, -2 for a bad value.
int setParam(uint64_t gen, int handle, double base, double raw = 0, bool hasRaw = false);

// Values as they move (faders, pans, sends, knobs), by name: the list of the 'params' command. No answer line. Returns the body.
std::string setValues(const std::string& list);
// The same from any thread, straight to the sound: it never waits for a command or for a song that is being loaded (parts/slots.inc).
// Every value has a slot, by name. stamp: a number that rises with every call, also over setBase, the scenes (applyScene) and the lists
// (setAuto): whatever arrives in whatever order, the newest value of a dial stays. song: which song it is about, the number that
// applyScene or setTake gave it; one that does not play yet gets its values when it does. places: false when "i" (an effect by its place)
// may be about a scene that is not here yet; "d" (by its id) is always right. Returns how many reached the sound now.
int setValues(const std::vector<al::JValue>& list, uint64_t stamp, uint32_t song, bool places = true);
void setBase(const al::JValue& e, uint64_t stamp, uint32_t song, bool places = true);   // the 'autobase' command: the hand on a knob that modulators move
std::string setAuto(const std::string& list, uint64_t upto);   // the 'auto' command's list; upto: the newest value from the hand that is in it

// What sounds while the song plays, as plain calls (Ilja, 31 Dec 2026: no text between the app and its own engine for anything that makes
// sound). The lines "clips", "click", "cin", "difference", "twobuf" (live) and "played" run the same code; the lines are for the checks.
// A track's new clips while it plays (parts/clips_live.inc): node has "clips" and "aclips" as in a scene; atBeat: from there on, < 0 = at
// once. The body of the answer: "reload":true = it cannot be swapped, send the whole scene.
std::string launch(const std::string& track, const al::JValue& node, double atBeat);
// The metronome (mix/pw_click.h). sound: mono at the output's rate, for the levels 2 (accent), 1, 3 and 4; at: the beats, rising, and the
// level of each. None in at = no click. countIn: at is seconds before the song begins, in any order; for the next play() with inMs.
struct Clicks { std::vector<float> sound[4]; std::vector<double> at; std::vector<uint8_t> level; double gain = 0.5; };
bool click(Clicks c);
bool countIn(Clicks c);
// Hear only what an effect changes (parts/difference.inc): track or "@master", the effect by its place and its id. false: no such effect
bool difference(const std::string& track, int at, const std::string& fx, bool on);
// Tracks that may be played and those about to be (armed): rendered as late as possible (parts/twobuf.inc). lowWay: reduced latency;
// slowMs: their effects with a longer delay are skipped, 0 = none
void liveTracks(const std::vector<std::string>& ids, const std::vector<std::string>& armed, bool lowWay, double slowMs = 0);
// These wait for nothing, from any thread, also while a song is loading: the metronome's level; the listening stage (np_listen.h; mode
// stereo, mono, side, sub or small; trim in dB, 0 = none; ceil in dB when hasCeil); the output's own level, 0..1, gliding there in sec from
// `from` (< 0: from where it is); the test tone (sine, sweep, pink, white, lr). false: a value out of range, nothing changed.
bool clickGain(double gain);
struct Listening { std::string mode = "stereo"; bool mono = false, swap = false, dim = false, dc = false; int balance = 0; double ceil = 0, trim = 0; bool hasCeil = false; };
bool listen(const Listening& l);
bool outLevel(double level, double sec, double from = -1);
bool testTone(bool on, const std::string& type, double hz, double db);

// task NGP2: a one-shot sound outside the song (the Sample browser's preview, the spectral editor's Hear): mono when R is
// empty, at its own rate (the engine resamples), mixed past every meter whether the song plays or not; up to 8 at once.
// Returns the sound's id (0 = refused). Any thread; never waits on the command lock (the hand-over is lock-free).
uint64_t previewPlay(std::vector<float> L, std::vector<float> R, double rate, float gain = 0.8f);
// the same from `at` seconds, with the caller's own samples (not copied: long sounds, such as split stems)
uint64_t previewPlay(std::shared_ptr<const std::vector<float>> L, std::shared_ptr<const std::vector<float>> R, double rate, double at, float gain);
// The reference track: it plays before the listening stage in place of the mix, which keeps running (np_reference.h). Play:
// from `at` seconds, the one before stops; L null = stop. Level: which of the two is heard, and the reference's gain.
void referencePlay(std::shared_ptr<const std::vector<float>> L, std::shared_ptr<const std::vector<float>> R, double rate, double at);
void referenceLevel(bool on, float gain);
void mixTrim(float gain);   // the mix's listening level (1 = as it is)
void previewStop();          // every preview fades out
// true: a preview or reference played from now waits for false, so it begins whole when the output has opened at another rate
void previewHold(bool on);
// Scrubbing (mix/pv_scrub.h): a stretch of the song's own sound, whose first sample stands at `from` seconds, is played under a
// hand that moves over it: scrubTo says where the hand is (seconds, any thread, as often as it moves), the sound runs there
// forwards or backwards and is silent while the hand rests. Another stretch may come while it plays; L null = none.
void scrubSound(std::shared_ptr<const std::vector<float>> L, std::shared_ptr<const std::vector<float>> R, double rate, double from);
void scrubTo(double sec);
void scrubStop();
// Stand still (mix/pv_hold.h): a loop goes on sounding until holdStop(); another one may come meanwhile, they cross in 40 ms.
void holdSound(std::vector<float> L, std::vector<float> R, double rate);
void holdStop();
// Something of the app's own that sounds beside the song, past every meter: the Push live performer (perform/deck.h). mix() adds to l and
// r on the device's thread: no lock, no memory. ns: steady clock, now. It stays until the program ends; null = none.
struct LiveSource {
    virtual ~LiveSource() = default;
    virtual bool active() const = 0;
    // somebody is about to play it: the card then takes its small buffer, as for an armed track (parts/low_buffer.inc)
    virtual bool wanted() const { return active(); }
    // the beat and tempo of its first sample in the block that mix() fills next; tempo-synced effects go by it while the song stands (docs/live/one-clock.md)
    virtual al::PerformedClock beginBlock(double, int64_t) { return {}; }
    virtual void mix(float* l, float* r, int frames, double rate, int64_t ns) = 0;
    // how it is played, for "Your playing" (core/hands.h): the hits so far, how hard the newest was and where (0 low .. 1 high). Any sound thread
    struct Played { uint32_t hits = 0; float vel = 0, high = 0; };
    virtual Played played() const { return {}; }
};
void liveSource(std::shared_ptr<LiveSource> s);
bool previewPlaying();       // also lets go of the samples of finished previews
// The output guard (mix/out_guard.h): 0 = all is well, 1 a blast, 2 a runaway howl, 3 the output stuck to one side.
// While not 0 the sound card gets silence, until guardRelease() or the next play().
int guardState();
void guardSet(bool on);
void guardRelease();
// The Stage's test sound (mix/sp_test.h, docs/stage-space.md): one of the room's own sounds (dsp/al_stage_test.h: testSounds)
// stands in the room at x, y, z (metres from the listener's ears: right, front, up) or goes round the listener, with a room
// of its own, so it sounds whether the song's Space is on or the song plays, past every meter and never in an export.
// A call with on and other values moves it or changes the room while it plays (no steps); another sound, or again, starts
// its loop from the beginning; on false fades it out and lets the room ring out. room and wall are places in
// al_stage_room.h's lists, tailPct 50..200, amtDb the room's amount. Returns "" or what is wrong (no output is open).
// Any thread; never waits on the command lock.
struct RoomTest {
    bool on = false, again = false;
    int sound = 0;
    double x = 0, y = 2, z = 0;
    bool round = false; double turnSec = 8;
    double db = -6;
    int room = 1, wall = 0; double size = 1, tailPct = 100, amtDb = 0; bool headphones = false;
};
std::string roomTest(const RoomTest& t);
// where it is now (it glides to where it is put, and moves when it goes round); false: nothing of it sounds
bool roomTestWhere(double& x, double& y, double& z);
// task NTE: what the microphone heard since the last call ({"cmd":"hear"} switches it on), mono, in blocks with the song beat
// that was heard when each block's first sample came in (NAN while the song stands still). One reader; never waits.
struct HearBlock { int frames = 0; double beat = 0; };
double hearTake(std::vector<float>& mono, std::vector<HearBlock>& blocks);   // appends; returns the input's rate
// Clip FX: an effects chain ([{"type":..,"on":..,"p":{..}}, ..], as in a scene) rendered over a finished piece of audio, in
// place: same length, each device's own lateness taken out, beat 0 at the first frame. Any thread, any time (no project
// needed, no lock, the playing graph is untouched). Returns the devices it could not render, "" when all ran.
std::string renderFx(const std::string& chainJson, std::vector<float>& L, std::vector<float>& R, double rate, double bpm);
// task NGP8: MIDI clock and time code out, timed to the sample the device plays (np_sync.h). syncDrain hands over the messages
// made since the last call (UI thread or a MIDI thread): ns = steady-clock time the message's sample leaves for the device.
struct SyncEvent { int64_t ns = 0; std::vector<unsigned char> bytes; };
void syncOut(bool on, bool clock, bool mtc, double fps, bool mmc = false);
size_t syncDrain(std::vector<SyncEvent>& out);
// Audio time code, LTC (parts/ltc.inc, mix/np_ltc.h): sent on one output of the device, followed from one input. Off until asked.
struct LtcWant {
    bool send = false; int out = 1;            // the device's output, from 0: it carries time code and nothing else
    int rate = 2;                              // al::ltc::Rate: what is sent
    double levelDb = -12, startSec = 0;        // startSec: the time code at the song's start, in seconds
    double sendLateMs = 0, followLateMs = 0;
    bool follow = false; std::string inUid; int in = 0; double freewheelMs = 500;   // inUid "": the input that is open, else the computer's own
};
std::string ltcSet(const LtcWant& w);          // "" or why the input could not be opened
struct LtcNow {
    bool sending = false, following = false, locked = false, inputOpen = false;
    double sendSec = -1, heardSec = -1, errMs = 0; int heardRate = 2, outChannels = 0, inChannels = 0; float inPeak = 0; uint64_t slips = 0;
};
LtcNow ltcNow();                               // takes no lock: any thread
// the notes of the instrument Outboard: which MIDI output (its name), what, and when it leaves (0: at once). For one thread
struct HardwareNote { int64_t ns = 0; std::string port; uint8_t b[3] = {}; };
size_t hardwareDrain(std::vector<HardwareNote>& out);

// Ableton Link (thalamus/link.cpp, mix/np_link.h): the song keeps tempo and beat with the other programs and devices on this network.
// Off until linkSet(on); nothing is on the network before that. App thread only.
struct LinkWant { bool on = false, startStop = false; double bpm = 120, bar = 4, offsetMs = 0; };   // bpm: the song's; bar: its bars' length in beats; offsetMs: more = Fortuan is heard later than the system says
void linkSet(const LinkWant& w);
// peers: the others; bpm: the session's; waitBeats: Play waits for the bar; offMs: how far the song is ahead, held: under 3 ms
struct LinkNow { bool can = false, on = false, playing = false, held = false; int peers = 0; double bpm = 0, beat = 0, waitBeats = 0, offMs = 0, behindMs = 0; uint64_t slips = 0, jumps = 0; };
LinkNow linkNow();
// Link Audio (mix/np_link_audio.h): sound to and from the same programs. mix: the song's mix as "Main"; tracks: copies of up to four that feed
// the master themselves; from: what comes in on the input "link", a stereo pair each, up to four, found by name whenever it is there.
// behindMs (linkNow): how long the song waits so that what comes in is in time with it. Off until linkSound with on; needs linkSet on.
struct LinkChan { std::string peer, name; };
struct LinkTrack { std::string id, name; };
struct LinkSound { bool on = false, mix = false; std::vector<LinkTrack> tracks; std::vector<LinkChan> from; };
void linkSound(const LinkSound& w);
std::vector<LinkChan> linkChannels();   // what the others offer now
void linkFollowed(double bpm);   // before the song gets a tempo that came from the session: it is not sent back
void linkFresh();                // another song comes: its tempo does not go to the others
void linkJoinStart();            // before a Play that somebody else pressed
void linkTempo(double bpm);      // the song's tempo while no sound card runs

struct Position {
    bool playing = false;
    long long frame = 0;         // the graph's next frame to render
    long long heardFrame = -1;   // the graph frame of the next sample handed to the device (-1 when unknown)
    double rate = 0;             // the device's rate
    double framesPerBeat = 0;
    int block = 0;               // frames the device takes at once (0 before the first)
    double late = 0;             // seconds from handing a sample over to hearing it: the card, and what the song's own effects hold back
};
Position position();        // atomics only: any thread, any time
// which pass of the song plays (core/rand_range.h): a new number at Play, at a jump and with every round of the loop. The picks of
// automation dots with a random range follow from it. Any thread
uint32_t pass();
// Live with parts (parts/live.inc has the text and the rules): the whole state in one text, as {"cmd":"parts","list":".."}; the answer's
// body. partsNow: what is heard at steady-clock time ns (0: now): the part by the app's number, how many times it plays now, the beat;
// tick: beats since Live runs (it never jumps); rest: a rule said stop. made: the part that is rendered now, a little ahead of the ear.
// partHeld: the beat a held track is heard at, by partsNow's tick (false: not held). Both from any thread, no waiting for a command
struct PartsNow { bool on = false, rest = false; uint32_t id = 0, pass = 0, made = 0; double beat = 0, tick = 0; };
std::string parts(const std::string& state);
PartsNow partsNow(long long ns = 0);
bool partHeld(const std::string& track, double tick, double& beat);
bool partHeldRound(const std::string& track, double tick, uint32_t& no, uint32_t& round);   // which part (its number) and which round of it
// Live's set list: the next song without a gap (parts/setlist.inc has the whole story). setPrepare loads it beside the one that plays:
// its scene, its automation list ('auto') and its parts ('parts': the part it starts with). When the song that plays comes to rest at
// a waiting part {"id":id,"stop":1}, the next one starts at that sample by itself; setNext then says Plays, and setTake (within a
// second) puts it in the place of the old song, which rings out. From then on every call means the new song. Prepared again: the one
// before is dropped. clash: it shares a plug-in with the song that plays and can only be loaded after it. setNext: any thread.
struct SetNext { enum State { None, Loading, Ready, Failed, Plays, Taken } state = None; uint32_t id = 0; bool clash = false; std::string why; };
void setPrepare(const al::SceneDoc& doc, const std::string& autoList, const std::string& parts, uint32_t id);
void setDrop();
SetNext setNext();
std::string setTake(uint32_t id, uint32_t song = 0);
// The song beat that was heard at steady-clock time ns (the way out to the speakers taken off, as for a take): where a note
// played then belongs. Before a loop's wrap is taken into account it may lie before the loop start by the output's latency;
// NaN = not playing. latencyRefresh() reads the output's latency again (asks the driver: when a recording starts).
double heardBeat(long long ns);
void latencyRefresh();
double upsampleMs();         // what upsampling adds to the output's delay; 0 = it is off

// The notes one track's instrument gets while it plays (the song's, after its MIDI devices, and keys played live), for its picture.
// Lock-free; one reader. vel 0 = the key was let go; seconds = the note's length when it is known, else 0.
struct PlayedNote {
    int pitch = 0; float vel = 0, seconds = 0; int original = -1; uint16_t guide = 0;
    uint32_t player = 0; bool corrected = false; uint16_t bypassGesture = 0;
};
void watchNotes(const std::string& track);   // "" = none; notes not yet read are dropped
void playedNotes(std::vector<PlayedNote>& out);

// How much time making the sound takes, as running totals (compare two readings): the device's thread (renderNs for
// `frames` frames at `rate`) and the playback path's own thread when it runs (aheadNs for aheadFrames). The device's totals
// start again when an output opens. Atomics only: any thread, any time.
struct Load { uint64_t renderNs = 0, frames = 0, aheadNs = 0, aheadFrames = 0, overloads = 0; double rate = 0; };
Load load();

// The same for each track and bus of the playing song and for the master ("@master"): time in its instrument, in each of its
// devices (by the song's effect id) and in the rest (gain, pan, sends, sums), as running totals over `frames` frames. `gen`
// changes with a new graph, whose totals start at 0. frozen = it plays the engine's own background recording. false = no
// song, or the engine is busy with a command: ask again later (it never waits). Any thread; not for the audio thread.
// instTopNs, devTopNs: the longest single quantum (`quantum` frames) since the last call, which sets them back: one caller.
struct TrackCost { std::string id; bool inst = false, frozen = false; uint64_t instNs = 0, restNs = 0, frames = 0; std::vector<std::pair<std::string, uint64_t>> devs; uint64_t instTopNs = 0; std::vector<uint64_t> devTopNs; };
struct TrackCosts { uint64_t gen = 0; double rate = 0; int quantum = 0; std::vector<TrackCost> tracks; };
bool trackCosts(TrackCosts& out);

}  // namespace thal
