// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the window of the player (Shapeshift for now): a Push in 3D that shows what the real one shows, and the shapes
// you play. Ilja's picks of 30 Dec 2026 (docs/native-ui/controllers.md, "Play a song"): straight from above, a drag turns it gently
// and never mirrored, four dimmed tilts; a found shape draws its line round itself, then its gaps fill up and it rises. The older
// Push window stays as it is. Nothing here has a clock of its own: it draws when the Push's lights change, and ticks only while
// something moves.
#pragma once
#include <array>
#include <map>
#include <string>
#include <vector>

#include "core/ui/widgets.h"
#include "include/core/SkM44.h"

namespace fn::ctl {

class Controllers;
class Hub;
class SongPads;
struct PushControl;

struct ShapeshiftCamera { float tilt = 0, turn = 0; };  // degrees: 0, 0 is straight from above

class ShapeshiftScene : public ui::View {
 public:
  explicit ShapeshiftScene(Controllers& c, float scale);
  ~ShapeshiftScene() override;
  std::string describe() const override { return "3D Push"; }
  void paint(SkCanvas* c, const ui::Ctx& x) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;
  bool scroll(const ScrollEvent& e, SkPoint p) override;
  bool tick(double now) override;
  bool dragsLayer(SkPoint) const override { return false; }  // a drag here turns the Push

  ShapeshiftCamera camera() const { return fCam; }
  void look(int preset);                                  // one of the four tilts, gliding there
  SkPoint where(float x, float y, float z = 0) const;     // a place on the Push (mm), in this view's points
  SkRect presetRect(int i) const;

 private:
  SkM44 matrix(ShapeshiftCamera cam) const;
  const PushControl* hit(SkPoint p) const;
  void drawPush(SkCanvas* c, const ui::Ctx& x, ShapeshiftCamera cam, bool thumb);
  Hub& hub() const;
  Controllers& fC;
  float fK;
  ShapeshiftCamera fCam, fGoal;
  bool fGlide = false, fTurning = false;
  const PushControl* fDown = nullptr;
  SkPoint fAt{0, 0};
  float fWheel = 0;
  struct Seen { double since = 0; };
  std::map<int, Seen> fSeen;  // by shape: when it was first drawn
  std::array<float, 64> fRise{};  // how far each pad stands up, as last drawn: a raised pad is pressed where it is seen
  double fNow = 0, fLast = 0;
  bool fMoving = false;
};

// the song the pads play: a file is chosen or dropped here, its loudest bars become the loop, a click on its picture takes others
class ShapeshiftSong : public ui::View {
 public:
  explicit ShapeshiftSong(Controllers& c);
  std::string describe() const override { return "Song for pads"; }
  void paint(SkCanvas* c, const ui::Ctx& x) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;
  bool tick(double now) override;
  void sync();
  float songLeft() const;
  SkRect partRect(int k) const;  // a whole song: one of its parts
  float songRight() const;  // where its picture ends
  ui::Button* half() const { return fHalf; }
  ui::Button* twice() const { return fTwice; }
  ui::Button* bars() const { return fBars; }

 private:
  SongPads& pads() const;
  Controllers& fC;
  ui::Button* fChoose = nullptr;
  ui::Button *fOwn = nullptr, *fWhole = nullptr, *fStay = nullptr;
  ui::View* fPic = nullptr;
  ui::Button *fHalf = nullptr, *fTwice = nullptr, *fBars = nullptr;
  ui::Label* fBpm = nullptr;
  float fHot = -1;
  int fHotPart = -1;
  int fWas = -1;
};

// what adapts to the player in Perform: the switches of the Push once more, and the answer to a shape on offer
class ShapeshiftAdapt : public ui::View {
 public:
  explicit ShapeshiftAdapt(Controllers& c);
  ~ShapeshiftAdapt() override;
  std::string describe() const override { return "Adapt in Perform"; }
  void sync();
  ui::Toggle* toggle(int i) const { return fToggle[i]; }  // Adapt, Timing, Variants, Shapes
  ui::Toggle* leads() const { return fLead; }
  ui::Toggle* speedAtBar() const { return fBar; }
  ui::Button* timing() const { return fTiming; }
  ui::Button* map() const { return fMap; }
  ui::Button* undo() const { return fUndo; }
  ui::Button* clear() const { return fClear; }

 private:
  Controllers& fC;
  ui::Toggle* fToggle[4] = {};
  ui::Toggle *fLead = nullptr, *fBar = nullptr;
  ui::Label* fOffer = nullptr;
  ui::Button *fMap = nullptr, *fNo = nullptr, *fUndo = nullptr, *fClear = nullptr, *fTiming = nullptr;
};

class ShapeshiftView : public ui::Box {
 public:
  explicit ShapeshiftView(Controllers& c);
  ~ShapeshiftView() override;
  std::string describe() const override { return "Shapeshift window"; }
  ShapeshiftScene* scene() const { return fScene; }
  ShapeshiftSong* song() const { return fSong; }
  ShapeshiftAdapt* adapt() const { return fAdapt; }

 private:
  Controllers& fC;
  ShapeshiftScene* fScene = nullptr;
  ShapeshiftSong* fSong = nullptr;
  ShapeshiftAdapt* fAdapt = nullptr;
  bool fPractised = false, fShowed = false;  // what this window switched on goes off with it
};

ShapeshiftView* openShapeshift(Controllers& c);
bool songDropped(Controllers& c, const std::string& path, SkPoint at);  // a sound file on the open window: true = taken

}  // namespace fn::ctl
