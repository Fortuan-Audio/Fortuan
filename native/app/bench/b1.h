// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NBM): the one-press performance test, the native twin of the web app's Benchmark B1.
// The same three songs (bench/b1/bench-B1-{light,normal,heavy}.421, made by the web app's bmkMake + its .421 writer, so
// the content is the web's B1 to the note) and the same step list, in the same order and length. Steps the native app has
// no screen for yet are listed as "not in the native app yet" and skipped (no waiting); a later stage plugs its step in
// with B1Runner::port("mixer", {...}) and the report picks it up.
//
// Per step: frames drawn, fps (frames / wall seconds), frame interval p50/p95/p99, long frames (> 33 ms), UI thread ms
// p50/p95/p99, GPU ms avg/p95, redrawn share, process CPU (cores), 421Thalamus render load avg/worst, overloads, memory.
// The report goes to ~/Downloads/Fortuan performance reports (text + JSON) with a header naming the machine, display Hz,
// build and backend, and a side-by-side table against the web 1.761 numbers (the newest web report of the same size in
// that folder when there is one, else the Mac mini 1.761 Full numbers built in).
//
// Tracing: every step is an os_signpost interval and every frame an event (Instruments > Points of Interest; free when
// Instruments is not recording). "Run the benchmark with an Instruments trace" also starts xcrun xctrace (Mac, needs
// Xcode) for the whole run and saves the .trace beside the report. Nothing here owns a timer: one hidden view ticks on
// the window's frame clock while a run goes.
//
// It makes no sound (27 Dec 2026: it had played at full loudness on Fortuan OS): the song is worked out as always and the
// output is silent (SoundPage::hush), no MIDI clock goes out, and Escape or the notice's Stop ends it at any time.
//
// Size "heat" (Fortuan OS, "Heat Test"): the normal song, still, playing and scrolling, each with another setting of the
// processor and the graphics chip (bench/heat.h). Watts, degrees, fans and speeds beside the frames say which one is coolest
// without costing anything.
//
// Size "drop" (every system): the normal song at 64, 128 and 256 samples, still and scrolling, on the sound card that is chosen;
// counted are the blocks that were not ready in time. "drop2h" plays two hours each at 64 and 128. The same test and the same
// report on macOS and on Fortuan OS, so the two can be laid side by side. The buffer in Settings is never written: it is the
// test's own (AppCore asks buffer()), so it is as before however the test ends.
#pragma once
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "bench/heat.h"
#include "core/ui/view.h"
#include "platform/platform.h"

namespace fn {
class AppCore;
}

namespace fn::bench {

// a step a screen provides: start when the step begins, each on every frame (t = seconds into the step), end after it
struct StepPort {
  std::function<void()> start;
  std::function<void(double t)> each;
  std::function<void()> end;
};

struct StepDef {
  const char* key;
  const char* name;
  double seconds;
  const char* does = nullptr;  // what happens in it: another step's key (nullptr = its own)
  const char* pace = nullptr;  // "heat": the setting it holds
  int buffer = 0;              // "drop": samples the sound card is asked for
  std::string act() const { return does ? does : key; }
};
// the web's BMK.STEPS (B1), then the native-only steps
const std::vector<StepDef>& steps();
const std::vector<StepDef>& heatSteps();
const std::vector<StepDef>& dropSteps(bool hours = false);
// "drop": what was counted at one buffer size. late = blocks that were not ready in time, -1 = no sound card was counted
struct DropRow { int asked = 0, got = 0; double rate = 0, secs = 0, load = 0; long long late = -1; };
std::string dropVerdict(const std::vector<DropRow>& rows);  // "Safe at 128 samples (2.7 ms)"

struct FrameRec {
  double t, cpuMs, gpuMs, intervalMs;
  float dirty;
  // where the UI thread's time went: animations and timers, layout, painting; waitMs = the wait for the display (-1 = not measured)
  float tickMs = 0, layoutMs = 0, paintMs = 0, waitMs = -1;
  int areas = 0;                      // areas redrawn
  SkRect big = SkRect::MakeEmpty();   // the biggest of them (window points)
  bool sentSong = false, laidOut = false;  // the song went to the engine again / the whole window was laid out, since the frame before
  // The UI thread's own work between the frame before and this one (ms of its CPU time: timers, input, song work; -1 = not
  // measured). A long frame with little UI time and little of this was held up outside Fortuan: the display or the system.
  float busyMs = -1;
};

struct StepResult {
  std::string key, name, skipped;  // skipped = why it did not run ("" = it ran)
  double wall = 0;
  int frames = 0, long33 = 0, copyOnly = 0;  // copyOnly: nothing was redrawn in that frame, only moving lines
  int same = 0;                      // display frames where nothing changed, so nothing was presented (task SPB)
  double fps = 0, ivP50 = 0, ivP95 = 0, ivP99 = 0, ivMax = 0;
  double uiP50 = 0, uiP95 = 0, uiP99 = 0, uiAvg = 0;
  double gpuAvg = -1, gpuP95 = -1, dirty = 0;
  double cpuCores = -1;              // the whole process (UI + engine + everything)
  double engLoad = -1, engWorst = -1;  // 421Thalamus render time / buffer time, average and the worst buffer (%)
  long long overloads = -1, late = -1;  // late: look-ahead blocks that were not ready in time (-1 = look-ahead off)
  double memStart = -1, memEnd = -1;  // MB
  // the UI thread's time per frame by part (ms, average): ticks, layout, paint, and the rest (handing the picture to the GPU
  // and the display), of which waiting for the display (-1 = not measured)
  double uiTick = 0, uiLayout = 0, uiPaint = 0, uiPresent = 0, uiWait = -1;
  int layouts = 0, songsSent = 0;     // whole-window layouts; times the whole song went to the engine
  std::vector<FrameRec> worst;        // the frames that took longest (frame interval), longest first; t = seconds into the step
  // what was redrawn most: frames grouped by their biggest area (to 8 points), the group that took the most UI time in all first
  // askedBy: the parts of the window that asked for a redraw in those frames, the most frequent first (name, frames)
  struct Area { SkRect r = SkRect::MakeEmpty(); int frames = 0; double paintMs = 0, uiMs = 0; std::vector<std::pair<std::string, int>> askedBy; };
  std::vector<Area> areas;
  HeatStep heat;                      // size "heat"
  DropRow drop;                       // size "drop"
};

struct SizeResult {
  std::string size, file, error;
  double loadSec = -1;
  int tracks = 0;
  std::vector<StepResult> steps;
};

class B1Runner : public ui::View {
 public:
  explicit B1Runner(AppCore& app);
  // sizes: "light" | "normal" | "heavy" | "all"; trace: also record an Instruments trace (Mac + Xcode)
  void start(const std::string& sizes, bool trace, bool quitAfter = false);
  void stopRun();          // ends at once: the song stops, the sound is as it was, what was measured is written
  bool running() const { return fRunning; }
  void port(const std::string& key, StepPort p) { fPorts[key] = std::move(p); }
  void frame(const FrameTiming& t, double dirtyShare);  // AppCore::frameDone, every presented frame
  void frameBegins();  // AppCore::prepare, before a frame's first work
  // where the B1 songs are (bundle Resources/bench, bench/ next to the program, $FN_BENCH_DIR, the source tree)
  static std::string songDir();
  static std::string reportDir();  // ~/Downloads/Fortuan performance reports (made when missing)
  const std::vector<SizeResult>& results() const { return fDone; }
  std::string lastReport() const { return fLastReport; }
  std::string lastReportPath() const { return fLastPath; }
  int buffer() const { return fBuffer; }  // the samples a running test wants from the sound card, 0 = as in Settings
  std::function<void()> bufferChanged;    // the sound card opens again with them (AppCore)
  std::function<void(bool)> silent;  // the output makes no sound while a run goes (AppCore)
  // tests: run faster (seconds per step) and write reports to this folder
  double stepScale = 1;
  std::string outDirOverride;

  bool tick(double now) override;
  void wake(double now) override;
  bool hitSelf(SkPoint) const override { return false; }

 private:
  enum Stage { Idle, Loading, Settle, Step, Between };
  bool advance(double now);
  bool perFrame() const;
  void nextSize();
  void beginStep(double now);
  void endStep(double now);
  void finishSize();
  void ended();                      // however it ended: sound and speed as before
  const std::vector<StepDef>& list() const { return fCur.size == "heat" ? heatSteps() : fCur.size == "drop" ? dropSteps() : fCur.size == "drop2h" ? dropSteps(true) : steps(); }
  void wantBuffer(int samples);
  void count();                      // from here on the sound's late blocks count
  std::vector<DropRow> dropRows(const SizeResult& r) const;  // one a buffer size
  std::string dropPage(const SizeResult& r) const;
  std::string heatReport(const SizeResult& r) const;
  std::string heatPage(const SizeResult& r) const;    // short enough for one picture of the screen
  std::string report(const SizeResult& r) const;
  std::string reportJson(const SizeResult& r) const;
  AppCore& fApp;
  std::unordered_map<std::string, StepPort> fPorts;
  std::vector<std::string> fSizes;
  std::vector<SizeResult> fDone;
  SizeResult fCur;
  std::vector<FrameRec> fFrames;
  size_t fFrameFrom = 0;
  Stage fStage = Idle;
  int fStep = -1, fSlot = -1;
  double fWait = -1, fT0 = 0, fLoadT0 = 0, fCpu0 = 0, fNow = 0;
  double fEngSum0 = 0, fEngCb0 = 0;
  long long fOv0 = 0, fLate0 = 0, fGaps0 = -1;  // fGaps0: "drop", -1 = its step has not settled yet
  int fBuffer = 0;
  double fCountT0 = 0;
  uint64_t fSame0 = 0;
  bool fRunning = false, fTrace = false, fQuit = false;
  uint64_t fLoads0 = 0, fBlit = 0, fSeenLoads = 0, fSeenLayouts = 0;
  double fScrollAt = -1;
  double fSoundAt = -1;              // when the sound comes back after a run
  Heat fHeat0;                       // the reading once a step's setting has settled
  double fCpuEnd = -1, fBusy = -1;  // the UI thread's CPU time at the last frame's end; its work since then, at this frame's start
  // who asked for a redraw: the views of this frame, and per area group (its rectangle rounded to 8 points) how often each
  std::vector<const ui::View*> fAsked;
  std::unordered_map<const ui::View*, int> fNameOf;
  std::vector<std::string> fNames;
  struct RectKey { int l, t, r, b; bool operator==(const RectKey& o) const { return l == o.l && t == o.t && r == o.r && b == o.b; } };
  std::vector<std::pair<RectKey, std::vector<int>>> fAskBy;  // per group: frames each name asked in, by name number
  std::string fStamp, fTracePath, fLastReport, fLastPath;
};

// ---- probes (bench/b1.cpp, per platform)
double processCpuSeconds();  // user + system time of the whole process
double threadCpuMs();        // CPU time of the calling thread so far (-1 = this system does not say)
double processMemoryMB();    // physical footprint (Mac), private bytes (Windows), resident (Linux)
std::string machineLine();   // "Mac16,10, Apple M4, 10 cores, 16 GB"
// signposts (os_signpost on Apple, nothing elsewhere)
void signpostStep(bool begin, const std::string& name);
void signpostFrame(const FrameTiming& t);

}  // namespace fn::bench
