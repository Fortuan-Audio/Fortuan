// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (Ilja, 22 Dec 2026): the transport bar's own buttons: the Mixer button in six looks, and Capture, whose
// face is the notes it holds. Flat, no light: they repaint only when a level moves by a point or a note comes in.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "arrange/frame_bars.h"
#include "arrange/live_icons.h"
#include "core/ui/anim.h"
#include "core/ui/live_sign.h"

namespace fn::ui {

// the name and the volume of the track under the pointer, over the Mixer button
class MixerTag : public View {
 public:
  MixerTag();
  void show(const SkRect& button, const std::string& text, SkColor colour);  // window points; colour 0 = the Master, no square
  const std::string& text() const { return fText; }
  bool hitSelf(SkPoint) const override { return false; }
  std::string describe() const override { return "Mixer button tag"; }
  void paint(SkCanvas* c, const Ctx& x) override;

 private:
  std::string fText;
  SkColor fCol = 0;
};

// Settings > Look > Mixer button. The wheel on it turns the master up and down.
// Skyline (Ilja's pick, 27 Dec 2026: BT5 CO3 HT2 SZ1 HV2 WD1 PR1; mixer_skyline.cpp): one shape as high as each track is loud,
// the first track on the left, and the master's left and right level beside it. Red where it clips; the red fades out in two
// seconds. While the Mixer is closed the track under the pointer lights up with its name and volume: drag or scroll there
// moves its fader, a click opens the Mixer.
class MixerButton : public WebButton {
 public:
  enum class Look { Skyline, Sliders, Faders, Bars, Line, Volume };
  static constexpr int kGroups = 4;  // the song's tracks in four groups, in their order: one fader or bar each
  MixerButton(ArrangeScreen* s, std::function<void()> click);
  Look look = Look::Skyline;
  enum class Colours { Red, Yellow, Green, Heat };  // Settings > Mixer: red when hot, yellow under it, green under that, one scale
  static Colours coloursOf(const std::string& id);
  void setColours(Colours k);
  Colours colours() const { return fColours; }
  static Look lookOf(const std::string& id);
  void setLook(Look l);  // the levels start again: each look has its own scale
  bool small = false;     // a narrow window: the picture alone
  float room() const { return room(small); }  // the width it wants
  float room(bool narrow) const;
  void levels(const std::vector<song::Meter>& tracks, float l, float r);  // 30 a second while something sounds
  // Skyline: small faders for the tracks and one for the master, so that the button shows the mix also in silence
  struct Mark { float pos; SkColor col; };  // 0..1 on the fader's scale, the track's own colour
  static constexpr int kMarks = 64;  // and never more of them; a narrow button shows every few
  void marks(std::vector<Mark> m, float master);
  const std::vector<Mark>& marked() const { return fMarks; }
  int level(int side) const { return fLr[side]; }  // Line: 0..88, Sliders: 0..32
  bool scroll(const ScrollEvent& e, SkPoint) override;
  void wake(double) override;
  // pressed, it is down at once (Ilja, 26 Dec 2026); the older looks light up shortly when the Mixer closes
  static constexpr float kPress = 0.8f;
  void hoverChanged() override;
  bool pointer(const PointerEvent& e, SkPoint p) override;
  Cursor cursorAt(SkPoint, uint32_t) const override { return fGo ? Cursor::SizeV : cursor; }
  std::string hintAt(SkPoint p) const override;
  // ---- Skyline
  static constexpr int kNone = -2, kMaster = -1, kSteps = 40;
  static constexpr float kWay = 44;       // a drag this long is the fader's whole way
  static constexpr float kHot = 0.9943f;  // -0.05 dB: what the app counts as clipped (ArrangeScreen::masterMeter)
  static constexpr double kFade = 2;      // seconds the red stays after it, fading
  void leave();                           // the pointer means no track any more, and a fader in the hand is let go
  int over() const { return fHeld != kNone ? fHeld : fOver; }  // the track that is lit
  const MixerTag* tag() const { return fTag; }
  int columns() const { return (int)fSky.size(); }
  int columnStep(int i) const { return fSky[(size_t)i].h; }     // 0..kSteps
  float columnRed(int i) const { return fSky[(size_t)i].red / 20.f; }
  SkPoint spot(int track) const;          // the middle of its place, local points
  bool tick(double now) override;
  void stilled() override;
  void paint(SkCanvas* c, const Ctx& x) override;
  // Sliders (Ilja's pick M7, 25 Dec 2026): they stand where the Mixer's faders stand, and stay there (Ilja, 26 Dec 2026).
  // They move once when the Mixer opens.
  void windowMoved(bool open);
  void faders(const float (&pos)[3]);  // 0..1 on the fader's scale, one for each third of the tracks
  SlidersMove move() const { return fMove; }
  SlidersPose pose() const;

 private:
  void face(SkCanvas* c, const Ctx& x);
  void light(SkCanvas* c, const Ctx& x);  // the Mixer has just gone back in
  void begin(SlidersMove m);
  bool stepSliders(double now);  // true = goes on
  SkRect slidersBox() const;
  Look shown() const { return look == Look::Skyline && worn.picture ? Look::Sliders : look; }  // a chosen picture stands beside the level
  std::vector<Mark> fMarks;
  float fMasterMark = -1;
  struct Bar { int h = 0, red = 0; double hot = -1e9; };  // its height, how red it still is (0..20), when it was hot last
  SkRect cell() const;                 // the whole button
  bool points() const;                 // the pointer means a track now
  int trackAt(SkPoint p) const;
  std::string pid(int track) const;
  float faderAt(int track) const;      // 0..1 on the fader's scale, as it is heard
  void turn(int track, float pos);
  void letGo();
  void aim(int track);
  void sky(const std::vector<song::Meter>& t, float l, float r);
  bool redden(double now);             // true = some red is still there
  void skyline(SkCanvas* c, const Ctx& x);
  std::vector<Bar> fSky;
  Bar fLrBar[2];
  Colours fColours = Colours::Red;
  Glide fGlow;
  double fNow = 0;
  MixerTag* fTag = nullptr;
  std::string fTip, fHeldPid;          // fTip: the button's own, put away while the tag stands where it would come up
  int fOver = kNone, fHeld = kNone;
  bool fGo = false, fTipAway = false;
  float fY0 = 0, fPos0 = 0, fCap = -1;
  SlidersMove fMove = SlidersMove::None;
  double fMoveAt = -1;  // fMoveAt < 0 = from its first frame
  float fT = 0, fRest[3] = {10.3f, 10.3f, 10.3f};
  ArrangeScreen* fS;
  int fPx[kGroups] = {0, 0, 0, 0}, fLr[2] = {0, 0};  // heights in points of 16, the master in half points of kLine
};

struct BarNote { double a, b; int p; SkColor c = 0xffd5d6da; };  // colour: only until it is given its track's. a, b: seconds on the button's clock; p: MIDI note

class CaptureButton : public WebButton {
 public:
  explicit CaptureButton(std::function<void()> click);
  // the phrase waiting to be captured; held = a key is still down, so it grows
  std::function<std::vector<BarNote>(bool* held)> read;
  // what Capture keeps the sound of, and the input's highest level since the last look (asked for only while it keeps the input)
  enum Keeps { NoSound, Mix, Input };
  std::function<Keeps()> keeps;
  std::function<float()> inputPeak;
  std::function<double()> clock;      // the time the notes are in (midiwin's), else the window's
  std::function<SkColor()> trackNow;  // the colour the sound is drawn in: the selected track's
  void refresh();
  void mixLevel(float peak) { if (peak >= kHeard && keeps && keeps() == Mix) heard(peak); }  // the master's level, as the meters bring it
  void listen();                                                                        // another choice of what is kept
  int count() const { return (int)fNotes.size(); }
  void paint(SkCanvas* c, const Ctx& x) override;
  void wake(double) override { refresh(); fListens = false; listen(); }
  void stilled() override { fListens = fTurns = false; fRun.rest(); }
  bool tick(double now) override;  // the tape runs only while something on it is seen (Ilja, 25 and 28 Dec 2026)
  double turned() const { return fRun.turned(); }
  bool turns() const { return fTurns; }
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);

 private:
  static constexpr float kHeard = 0.002f;  // -54 dBFS: quieter is no stretch of sound either (midiwin::SoundBuffer::parts)
  static constexpr double kLast = 0.4;     // a short note still shows, and the reel does not stutter between two looks
  static constexpr float kReelX = 12, kReel = 11.5f, kEnd = 99.5f, kSpeed = 24;  // the reel's middle and size; the tape's right end, points a second
  struct Level { double t; float v; SkColor c; };  // a moment of sound
  double time() const;
  void heard(float peak);
  void came();
  void paintSound(SkCanvas* c, const SkRect& tape, float strength) const;
  void paintReel(SkCanvas* c, const Ctx& x, SkPoint m, bool full) const;
  std::vector<Level> fSound;
  double fNewest = -1e9, fAt = 0, fFrame = -1;  // the newest thing on the tape; the moment the tape is drawn at; the last picture's time
  std::vector<BarNote> fNotes;
  SignRun fRun;
  bool fTurns = false, fListens = false;
};

}  // namespace fn::ui
