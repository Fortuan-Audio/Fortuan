// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP samples): wires the sample library and the clip log into the app with one call from AppCore.
//   commands: smp.panel (Sample browser…), smp.addFolder, smp.rescan, mix.whereClipped (Where it clipped…), mix.clearClips
//   the listening thread runs only while the transport is stopped (fed by ArrangeScreen::onMeters)
//   the clip log is fed by the same hook (track meters; "@master" once the engine reports the master)
#pragma once
#include "arrange/arrange.h"
#include "frame/frame.h"
#include "samples/cliplog.h"
#include "samples/library.h"
#include "samples/sound_search.h"
#include "samples/views.h"

namespace fn::smp {

class SamplesFeature;
constexpr const char* kSoundSearchPref = "samples.soundSearch";  // typed search by sound: off until the user asks for its download
// Adds a hidden holder view to the window's root (it lives as long as the window) and registers the commands.
SamplesFeature* installSamples(frame::AppFrame& f, ui::Window& w, ui::ArrangeScreen* arr);

// the adapters over today's arrangement + song (also used by the tests)
class ArrangeSampleHost : public SampleHost {
 public:
  ArrangeSampleHost(Host& host, ui::ArrangeScreen* arr) : fHost(host), fArr(arr) {}
  std::vector<Sample> songSounds() override;
  SongInfo song() override;
  SongInfo songAt(double beat);  // ... with the chord there
  bool preview(const Sample& s, double rate, std::string* why) override;
  bool insert(const Sample& s, std::string* why) override;
  void stopPreview() override;
  std::function<void(double rate, double sec)> onRecord;  // just before a file is heard at its own speed
  int sounding() override { return fArr ? fArr->engine().soundingPreview() : -1; }
  bool toSampler(const Sample& s, std::string* why) override;
  void setInKey(bool on) override { inKey = on; if (keepInKey) keepInKey(on); }
  std::function<void(bool)> keepInKey;
  // a clip just made of this sample goes to the song's key, as part of the same step; half steps it moved
  int tuneClip(const std::string& clip, const Info& a, double beat, size_t steps);
  void pickFolder(std::function<void(const std::string&)> done) override;

 private:
  std::string intoSong(const Sample& s, std::string* why, Pcm* sound = nullptr);  // sound: what was read
  Host& fHost;
  ui::ArrangeScreen* fArr;
};

class ArrangeClipHost : public ClipLogHost {
 public:
  ArrangeClipHost(ui::ArrangeScreen* arr, ClipLog& log) : fArr(arr), fLog(log) {}
  std::vector<ClipTrackInfo> tracks() override;
  double songBeats() override;
  std::vector<ClipWaveCell> wave() override;
  std::string clock(double beat) override;
  void locate(double beat) override;
  void go(const ClipPlace& p) override;
  SkRect shown(const ClipPlace& p) override;
  void why(const ClipPlace& p) override;

 private:
  ui::ArrangeScreen* fArr;
  ClipLog& fLog;
};

class SamplesFeature : public ui::View {
 public:
  SamplesFeature(frame::AppFrame& f, ui::Window& w, ui::ArrangeScreen* arr);
  ~SamplesFeature() override;
  Library lib;
  SoundSearch sound;  // after lib, which it feeds
  ClipLog clipLog;
  const void* fBarsOf = nullptr;  // the song and version clipLog's bars are from
  uint64_t fBarsAt = 0;
  ArrangeSampleHost sampleHost;
  ArrangeClipHost clipHost;
  // the transport as the meter hook last saw it (read by the listening thread)
  std::atomic<bool> playing{false};
  std::atomic<double> lastTick{0};
  void meters(double beat, bool playing, const std::vector<std::pair<std::string, song::Meter>>* m);
  ui::View* openBrowser(SampleBrowser** out = nullptr);
  std::function<void(const std::string& dir, bool open)> onFolder;  // a folder joined the library: the Browser shows it; open: its Samples tab comes up
  void marks();
  void foresee(std::vector<double> beats);  // where the Master will clip (rest/foresight.h): the Map shows it with what was heard
  std::vector<double> fForeseen;
  void hold(bool on);  // Energy saver: listening to new samples and a download nobody asked for just now wait
  void wake(double) override;
  ui::View* openClips();

 private:
  bool fHold = false, fLater = false;  // fLater: the sound search is on, but its model has to be downloaded again
  uint64_t fMarksAt = 1;
  ui::View* fClips = nullptr;  // the open Where it clipped window
  int fLogOf = 0;  // ArrangeScreen::songsOpened() of the song the log is about
  frame::AppFrame& fFrame;
  ui::Window& fWin;
  ui::ArrangeScreen* fArr;
};

}  // namespace fn::smp
