// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Mixer's cables, as in the web app. A lane under the channels shows every send, output to a group
// and sidechain as a cable; a dot under each channel starts a new one, a click on a cable changes or removes it.
// The cables only show and edit what is in the song (t.sends, t.out / t.grp, the sources of sidechain effects and
// followers). The lane paints only when the song, the strips or the hover change: no timer, no loop.
#pragma once
#include <compare>
#include <future>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/ui/widgets.h"
#include "song/cable_gate.h"

namespace fn::ui {
class MixerPanel;
class ArrangeScreen;

struct Cable {
  enum Kind { Send, Out, Side, Magnet, Play };
  Kind kind = Send;
  int from = -1, to = -1;  // tracks
  double level = 0;        // of a send
  int fx = -1, mod = -1;   // Side: the effect slot or the modulator of `to` that listens
  bool off = false;        // that effect or modulator is switched off
};

class CableLane : public View {
 public:
  explicit CableLane(MixerPanel* p);
  static constexpr float kMin = 64, kMax = 168;
  float need() const;                     // as tall as the cables need
  float wantedHeight(float bodyH) const;  // ... but by itself never so tall that the channels get squeezed
  std::vector<Cable> cables() const;      // every cable of the song
  bool shows(const Cable& c) const;       // the legend's switches
  std::vector<MenuItem> connectItems(int from, int to);  // what a cable between two channels can mean (to -1 = Master)
  void remove(const Cable& c);
  View* openCable(const Cable& c, SkPoint win);          // its amount and a way to remove it
  void laidOut() override { fitLegend(); }
  void fitLegend();                       // its texts get shorter in a narrow Mixer
  void refresh();                         // the legend and the picture again

  void paint(SkCanvas* c, const Ctx& x) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;
  bool scroll(const ScrollEvent& e, SkPoint p) override;
  void hoverChanged() override;
  Cursor cursorAt(SkPoint p, uint32_t mods) const override;
  std::string hintAt(SkPoint p) const override;
  enum class Takes { Nothing, Handle, Dot, Cable };
  Takes takes(SkPoint p) const;                 // what a press there takes: hover, pointer shape and hint ask it too

  // tests
  SkPoint dot(int track) const;                 // local; track -1 = the Master
  SkPoint onCable(size_t i) const;              // a point on the i-th drawn cable, local
  size_t drawn() const { return fDrawn.size(); }
  const Cable& drawnCable(size_t i) const { return fDrawn[i].c; }
  int levels() const { return fLevels; }

 private:
  struct Drawn { Cable c; SkPath path; std::vector<SkPoint> pts; };
  int stripOf(int track) const;                 // the channel that stands for it: a folded group's members use the group's
  float xOf(int track) const;
  int cableAt(SkPoint p) const;
  int dotAt(SkPoint p) const;                   // track, -1 = none
  int targetAt(SkPoint win) const;              // track, -1 = Master, -2 = nothing
  void hover(int i);
  void drawTidy(SkCanvas* c, const Ctx& x, const std::vector<Cable>& L);
  void drawCurved(SkCanvas* c, const Ctx& x, const std::vector<Cable>& L);
  struct Group { Cable::Kind kind; int to; float x, lo, hi; std::vector<size_t> it; int level = 0; };
  template <class X> std::vector<Group> plan(const std::vector<Cable>& L, X xf, int& levels) const;
  MixerPanel* fP;
  std::vector<Drawn> fDrawn;
  int fLevels = 0, fHover = -1;
  int fDragFrom = -1;
  bool fMoved = false, fSizing = false;
  SkPoint fDown{0, 0};
  float fBody0 = 0, fLane0 = 0, fPanelH0 = 0;  // as the handle was taken: the channels, the lane, the Mixer
  View* fLegend = nullptr;
};

// The arrangement's note and harmony cables. Endpoints use song track ids or a keyboard's box id.
// An empty Magnet source means Song. A Push pin can supply the automatic leader.
// Settings live on the destination: kmag.{source,leader,on} and playCables[].{source,name,on,push}.
// Devices stand on a cable too: playCables[].{keys,touch} and kmag.keys, each [lowest, highest] (song/cable_gate.h).
// Controllers can resolve Play cables once on a routing change. No entry means automatic routing.
struct TrackCable {
  Cable::Kind kind = Cable::Magnet;
  std::string source, target;
  auto operator<=>(const TrackCable&) const = default;
};

struct CableKeyboard {
  std::string id, name;
  std::vector<std::string> automatic;
  bool push = false;
  bool operator==(const CableKeyboard&) const = default;
};

class TrackCableRail : public View {
 public:
  explicit TrackCableRail(ArrangeScreen* screen);
  static constexpr float kWidth = 196;
  std::function<std::vector<CableKeyboard>()> keyboards;
  void refresh();
  void moved();
  void newSong();
  using Paths = std::map<TrackCable, std::vector<SkPoint>>;
  struct Bends { Paths assigned, automaticPlay; };
  Bends takeBends();
  void restoreBends(Bends bends);
  bool cancel();
  bool connect(const TrackCable& cable);
  bool setOn(const TrackCable& cable, bool on);
  bool remove(const TrackCable& cable);
  SkPoint plug(Cable::Kind kind, const std::string& id) const;
  void tidy();

  // An empty list means all pins are off; null means none is saved.
  static std::optional<std::vector<std::string>> playTargets(const ArrangeScreen& screen, const std::string& source);
  static song::CableGate gate(const ArrangeScreen& screen, const std::string& source, const std::string& track);  // on a Play cable
  song::CableGate gateOf(const TrackCable& cable) const;                       // ... on any cable
  bool setGate(const TrackCable& cable, const song::CableGate& gate);          // one step; an open range takes the device off
  static std::string gateText(const song::CableGate& gate);                    // "C3 to B4, touch 1 to 80", "" = no device
  View* openGate(const TrackCable& cable, bool touch, SkPoint win);            // the device's window
  static std::vector<SkPoint> cleanStroke(SkPoint from, SkPoint to, const std::vector<SkPoint>& stroke);

  void paint(SkCanvas* c, const Ctx& x) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;
  bool scroll(const ScrollEvent& e, SkPoint p) override;
  Cursor cursorAt(SkPoint p, uint32_t) const override;
  std::string hintAt(SkPoint p) const override;
  void wake(double now) override;
  void laidOut() override { moved(); }
  void stilled() override;

 private:
  friend struct TrackCableRailTest;

  struct Link {
    TrackCable cable;
    bool off = false, automatic = false, missing = false, device = false;
    int playIndex = 0, playCount = 1;
    bool operator==(const Link&) const = default;
  };
  struct Drawn { Link link; std::vector<SkPoint> path; };
  struct CablePress { Drawn cable; SkPoint at; size_t segment = 0; bool moved = false; };
  struct Source {
    Cable::Kind kind;
    std::string id, name;
    SkPoint at;
  };
  using Trunk = std::pair<Cable::Kind, std::string>;
  using Lanes = std::map<Trunk, int>;
  enum class Look { Square, Curved, Tags, List };
  std::vector<Link> links() const;
  std::vector<Source> plugs() const;
  std::string sourceName(const TrackCable& cable) const;
  float trackY(const std::string& id, Cable::Kind kind, bool output = false, int playIndex = 0, int playCount = 1) const;
  float targetY(const Link& link) const;
  Paths& bendsFor(const Link& link);
  int sourceAt(SkPoint p) const;
  int cableAt(SkPoint p) const;
  // the track a cable let go here would connect, -2 = none; row: that track's row, in window coordinates
  int dropTrack(SkPoint win, SkRect& row) const;
  void legend(SkCanvas* c, const Ctx& x, float top) const;
  void paintList(SkCanvas* c, const Ctx& x);  // the same links in words, one row each
  float listTall() const;
  void addMenu(SkPoint win);                   // the list's way to make a link: a source, then a track
  void inspect(const Link& link, SkPoint win);
  void options(SkPoint win);
  bool change(const TrackCable& cable, std::optional<bool> on, bool create = false, const char* source = nullptr);
  bool followsInLoop(const TrackCable& cable) const;

  ArrangeScreen* fScreen;
  std::vector<CableKeyboard> fKeyboards;
  std::vector<Link> fLinks;
  std::vector<Source> fSources;
  std::vector<Drawn> fDrawn;
  std::optional<TrackCable> fSelected;
  std::optional<CablePress> fCablePress;
  std::optional<Source> fPencil;
  std::vector<SkPoint> fStroke;
  SkPoint fDropAt{0, 0};  // the pointer while a new cable is drawn, in window coordinates
  Bends fManual;
  Lanes fLanes;
  std::future<Lanes> fTidy;
  Button* fTidyButton = nullptr;
  size_t fRevision = 0, fTidyRevision = 0;
  size_t fSongSerial = 0;
  int fFirstKeyboard = 0, fHide = 0;
  Look fLook = Look::Square;
  float fListTop = 0;      // how far the list is scrolled
  SkRect fAddRow = SkRect::MakeEmpty();
  bool fBright = false;
};

}  // namespace fn::ui
