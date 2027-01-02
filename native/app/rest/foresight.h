// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Foresight. While nothing plays the song is rendered quietly, on one thread, in pieces of 8 bars, so that it is
// known without pressing Play where the Master clips, how loud the whole song is and which bar is too heavy for this computer.
// An edit makes only the pieces new that it can be heard in. It uses the measuring pass of the Mix check (Engine::measure), the
// Master alone. Shown where such things are shown already: the Map's red marks, the loudness window, Check my mix.
// Steps aside for Play, keys, recording, exports and every other render, waits with Energy saver, and leaves songs with plug-ins
// alone (a plug-in is shared with the song that plays: rendering it after every edit would disturb it).
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/ui/view.h"
#include "value.h"

namespace fn {
class AppCore;
}
namespace fn::song {
class Song;
}

namespace fn::rest {

namespace foresight {
constexpr size_t kRun = 8;  // pieces in one pass: an interrupted one keeps those it finished
constexpr double kPiece = 32, kLead = 8;  // beats; the lead is rendered and thrown away, so that what rings into a piece is there
struct Span { double a = 0, b = 0; };
std::vector<Span> spans(double end);
// what each piece's sound depends on: all of the song but its clips, and of the clips what sounds in the piece or its lead
std::vector<size_t> keys(const fm::Value& scene, const std::string& rest, const std::vector<Span>& of, double bpm);
struct Piece {                           // measured
  std::vector<float> pow;                // per al::mm::kPowSec
  std::vector<std::pair<double, float>> peaks;  // beat and level of every stretch of al::mm::kPeakSec that is over 0 dBFS
  std::vector<std::pair<double, float>> cost;   // beat and processor time of every second (1 = one core)
};
// what a second of the song costs against what the processor meter said while it played. Silent until the readings agree
class Scale {
 public:
  void heard(float cost, double percent);
  double factor() const;  // percent per cost, 0 = not known yet
  void clear() { fR.clear(); }

 private:
  std::vector<double> fR;
};
}  // namespace foresight

class Foresight : public ui::View {  // a hidden view of the window's root, as Sealer: it asks for a time, and draws no frame while it waits
 public:
  static inline double quietSec = 4;  // the song is written out for it on the window's thread: not while somebody works
  static constexpr double kHeavy = 90;  // percent: here it warns
  explicit Foresight(AppCore& app);
  ~Foresight() override { *fAlive = false; }
  void look();                          // edited, stopped, opened, switched on
  void reading(double percent);         // the processor meter while the song plays
  void timeUp();                        // AppCore::timeUp

  struct Place { double beat = 0, v = 0; };
  bool whole() const { return fWhole; }   // every piece is measured
  double lufs() const { return fLufs; }   // of the whole song, once whole()
  const std::vector<Place>& clips() const { return fClips; }  // one per bar, v = dB over 0
  const std::vector<Place>& heavy() const { return fHeavy; }  // one per piece, v = percent
  int passes() const { return fPasses; }  // pieces rendered
  double loadMs() const { return fLoadMs; }  // the longest the engine took to load the song for it

 private:
  bool on() const;
  void waitFor(double seconds);
  void plan();
  void next();
  void show();
  AppCore& fApp;
  std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
  std::map<size_t, std::shared_ptr<const foresight::Piece>> fKept;  // by key: what Undo brings back is known
  std::vector<foresight::Span> fSpans;
  std::vector<size_t> fKeys;
  std::string fScene, fAuto;
  foresight::Scale fScale;
  const void* fSong = nullptr;
  uint64_t fSeq = 0;
  double fEnd = -1;
  bool fPlanned = false, fPlanning = false, fRunning = false, fWhole = false;
  int fPasses = 0;
  double fLoadMs = 0;
  double fQuietAt = 0, fDue = -1, fLufs = -120;  // steady clock
  std::vector<Place> fClips, fHeavy;
};

}  // namespace fn::rest
