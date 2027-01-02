// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "visuals/wall.h"

#include <cmath>

#include "../../model/json.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkPaint.h"
#include "yoga/Yoga.h"
#include "song/knobs.h"
#include "song/song.h"
#include "video/frames.h"

namespace fn::visuals {

namespace {
// The small picture in the lower right corner of the arrangement, so the player needs no look over the shoulder. It draws
// the same Show at most 30 times a second, and only while something moves (docs/perf/cpu-rules.md).
class Preview : public ui::View {
 public:
  static constexpr float kW = 192, kH = 108;
  Preview(Wall& wall, ui::ArrangeScreen& a) : fWall(wall), fArr(a) {
    YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
    YGNodeStyleSetPosition(node(), YGEdgeRight, 12);
    YGNodeStyleSetPosition(node(), YGEdgeBottom, 150);  // above the transport bar and the Map
    width(kW);
    height(kH);
    outset = 0;
    tip = "Second screen preview";
    setHidden(true);
  }
  void paint(SkCanvas* c, const ui::Ctx&) override {
    fWall.drawPreview(c, kW, kH);
    SkPaint p;
    p.setStyle(SkPaint::kStroke_Style);
    p.setColor(0x60808080);  // colour: a neutral edge in every theme
    c->drawRect(SkRect::MakeWH(kW, kH), p);
  }
  bool tick(double now) override {
    if (hidden()) return false;
    if (now - fAt >= 1 / 31.0) fAt = now, invalidate();
    return fWall.moving(now);
  }
  std::string describe() const override { return "Visuals preview"; }

 private:
  Wall& fWall;
  ui::ArrangeScreen& fArr;
  double fAt = 0;
};
}  // namespace

void Wall::install() {
  if (ui::ArrangeScreen* A = fApp.arrangement())
    A->onSeen = [this](const std::string& track, int pitch, float vel, double age) {
      if (!fOn) return;  // closed: nothing is kept and nothing is worked out
      ui::ArrangeScreen* A = fApp.arrangement();
      bool drum = false;
      if (song::Song* s = A->song())
        if (const int t = s->trackIndex(track); t >= 0 && t < (int)s->tracks.size())
          drum = song::playsAsKit(std::string(s->trackValue(t).get("inst").get("preset").str()), s->tracks[(size_t)t].name);
      if (fHeard.size() < 32) fHeard.push_back({pitch, vel, drum, age, A->shownColour(track)});
      poke();
    };
  frame::CommandDef d;
  d.id = "view.visuals";
  d.title = "Visuals on Second Screen";
  d.group = "View";
  d.keywords = "hdmi projector tv beamer audience stage picture video output external display";
  d.run = [this] { set(!fOn); };
  d.checked = [this] { return fOn; };
  fApp.frame().cmds.add(std::move(d));
  fApp.frame().prefs.define("visuals.preview", frame::Json(true));
  fApp.frame().prefs.define("visuals.neverAsk", frame::Json(std::string("")));  // screens, one a line
  frame::CommandDef p;
  p.id = "view.visualsPreview";
  p.title = "Visuals Preview";
  p.group = "View";
  p.keywords = "hdmi second screen small picture monitor";
  p.run = [this] { fApp.frame().prefs.set("visuals.preview", frame::Json(!fApp.frame().prefs.flag("visuals.preview"))); showPreview(); };
  p.checked = [this] { return fApp.frame().prefs.flag("visuals.preview"); };
  fApp.frame().cmds.add(std::move(p));
  fApp.frame().prefs.define("visuals.videos", frame::Json(std::string("")));  // the last video set, for songs without one
  // setup and knob actions: a Push button, a key or a controller can have any of them
  auto add = [this](const char* id, const char* title, std::function<void()> run, std::function<bool()> checked = nullptr) {
    frame::CommandDef c;
    c.id = id;
    c.title = title;
    c.group = "View";
    c.keywords = "visuals video clip second screen hdmi projector macro knob";
    c.run = std::move(run);
    c.checked = std::move(checked);
    fApp.frame().cmds.add(std::move(c));
  };
  auto change = [this](const std::function<void(Set&)>& f) { f(videos()); videosChanged(); };
  add("visuals.setup", "Visuals Setup\xE2\x80\xA6", [this] { openSetup(); });
  add("visuals.next", "Visuals: Next Video", [this] { ++reel.variation; poke(); });
  add("visuals.prev", "Visuals: Previous Video", [this] { if (reel.variation > 0) --reel.variation; poke(); });
  add("visuals.more", "Visuals: More Intensity", [change] { change([](Set& s) { s.intensity = std::min(1.0, s.intensity + .1); }); });
  add("visuals.less", "Visuals: Less Intensity", [change] { change([](Set& s) { s.intensity = std::max(0.0, s.intensity - .1); }); });
  add("visuals.colour", "Visuals: Next Colour", [change] { change([](Set& s) { s.colour = (s.colour + 1) % 6; }); });
  add("visuals.hits", "Visuals: Hit Clips", [change] { change([](Set& s) { s.hitsOn = !s.hitsOn; }); }, [this] { return videos().hitsOn; });
  if (ui::ArrangeScreen* A = fApp.arrangement()) fPreview = A->addChild(std::make_unique<Preview>(*this, *A));
  fScreen = fApp.host().wallScreenName();
}

void Wall::screensChanged() {
  const std::string now = fApp.host().wallScreenName();
  if (now == fScreen) return;
  fScreen = now;
  if (now.empty()) return fApp.ui().dropNote("visuals.screen");
  const std::string never = fApp.frame().prefs.text("visuals.neverAsk");
  if (fOn || ("\n" + never).find("\n" + now + "\n") != std::string::npos) return;
  fApp.ui().notify("visuals.screen", "Start Visuals?", 0,
                   {{"Start", [this] { set(true); }},
                    {"Not now", [] {}},
                    {"Don't ask again", [this, now, never] { fApp.frame().prefs.set("visuals.neverAsk", frame::Json(never + now + "\n")); }}},
                   20);
}

void Wall::showPreview() {
  if (!fPreview) return;
  fPreview->setHidden(!fOn || !fApp.frame().prefs.flag("visuals.preview"));
  if (!fPreview->hidden()) fPreview->animate();
}

void Wall::poke() {
  if (!fOn) return;
  fApp.host().wallWake();
  if (fPreview && !fPreview->hidden()) fPreview->animate();
}

void Wall::set(bool on) {
  if (on == fOn) return;
  if (on) {
    if (!fApp.host().wallCan()) return fApp.ui().notify("Visuals on a second screen: Mac only for now", 0);
    fOn = fApp.host().wallWindow(true);
    if (!fOn) fApp.ui().notify("No second screen: plug one in, with mirroring off", 2);
  } else {
    fApp.host().wallWindow(false);
    fOn = false;
  }
  if (!fOn) fHeard.clear();
  showPreview();
  poke();
}

Set& Wall::videos() {
  ui::ArrangeScreen* A = fApp.arrangement();
  song::Song* s = A ? A->song() : nullptr;
  const fm::Value v = s ? s->viewValue("visuals") : fm::Value();
  const std::string pref = v.isObj() ? std::string() : fApp.frame().prefs.text("visuals.videos");
  if (fSong == (const void*)s && fValue == v.node() && fPref == pref) return reel.set;
  fSong = s;
  fValue = v.node();
  fPref = pref;
  fm::Value kept = v;
  std::string err;
  if (!kept.isObj() && !pref.empty()) fm::json::read(pref, kept, err);  // a new song starts with the set used last
  reel.set = Set::from(kept);
  reel.variation = 0;
  return reel.set;
}

void Wall::videosChanged() {
  const fm::Value v = reel.set.value();
  ui::ArrangeScreen* A = fApp.arrangement();
  song::Song* s = A ? A->song() : nullptr;
  if (s && !s->empty()) s->setViewValue("visuals", v);
  fPref = fm::json::toText(v);
  fApp.frame().prefs.set("visuals.videos", frame::Json(fPref));
  fSong = s;
  fValue = s && !s->empty() ? v.node() : nullptr;
  if (fValue) fPref.clear();
  poke();
}

void Wall::addClips(const std::vector<std::string>& paths) {
  Set& s = videos();
  int added = 0;
  for (const std::string& p : paths)
    if (video::isVideoFile(p) && !s.has(p)) s.add(p), ++added;
  if (!added) return fApp.ui().notify("No new video in that", 0);
  videosChanged();
}

void Wall::tryHit(const std::string& sound) {
  static const std::pair<const char*, int> pitch[] = {{"kick", 36}, {"snare", 38}, {"clap", 39}, {"hat", 42}, {"cymbal", 49}, {"tom", 45}, {"perc", 56}, {"note", 60}};
  for (const auto& [k, p] : pitch)
    if (sound == k) {
      videos();
      if (fHeard.size() < 32) fHeard.push_back({p, .9f, sound != "note", 0});
      poke();
    }
}

std::vector<std::string> Wall::partNames() const {
  std::vector<std::string> out;
  const ui::ArrangeScreen* A = fApp.arrangement();
  if (A && A->song())
    for (const song::Section& s : A->song()->sections)
      if (!s.name.empty() && std::find(out.begin(), out.end(), s.name) == out.end()) out.push_back(s.name);
  return out;
}

bool Wall::moving(double now) const {
  const ui::ArrangeScreen* A = fApp.arrangement();
  // with video the picture never stands: no stills on the audience's screen
  return fOn && (reel.hasVideo() || !fHeard.empty() || show.moving(now, A && A->playing()));
}

bool Wall::needsFrame(double now) const { return moving(now); }

void Wall::draw(SkCanvas* c, float w, float h, double now) {
  Moment m;
  m.now = fNow = now;
  videos();
  if (ui::ArrangeScreen* A = fApp.arrangement()) {
    m.beat = A->beatNow();
    m.playing = A->playing();
    if (song::Song* s = A->song()) {
      m.bpm = s->bpm;
      m.part = s->sectionAt(m.beat);
      // Live plays a part of its own while the playhead is elsewhere
      if (!s->tracks.empty())
        if (const int p = s->heardPart(s->tracks.front().id); p >= 0) m.part = p;
      if (m.part >= 0 && m.part < (int)s->sections.size()) m.partName = s->sections[(size_t)m.part].name;
    }
  }
  const bool calm = fApp.host().dimFlashing() == 1;
  fBeatNow = m.beat, fPartNow = m.partName;
  show.layers.effects = &reel.set.effects;  // a hit is shown by its sound's effect
  for (const Heard& n : fHeard) {
    show.hit(n.pitch, n.vel, n.drum, now - n.age, n.track);
    reel.hit(soundKey(n.pitch, n.drum), now - n.age);
  }
  fHeard.clear();
  show.calm = calm;
  show.layers = reel.frames(m, (int)std::ceil(w), (int)std::ceil(h), calm);
  show.draw(c, w, h, m);
  drawTitle(c, w, h);
}

void Wall::drawPreview(SkCanvas* c, float w, float h) {
  Moment m;  // the screen's own moment: the video is decoded once, for the big picture
  m.now = fNow;
  show.draw(c, w, h, m);
  drawTitle(c, w, h);
}

std::string Wall::words() const {
  const Set& set = reel.set;
  if (!set.title.empty() && (!set.titleAtStart || fBeatNow < 16)) return set.title;  // the start: 4 bars
  if (const auto it = set.texts.find(fPartNow); it != set.texts.end() && !it->second.empty()) return it->second;
  return set.partNames ? fPartNow : std::string();
}

void Wall::drawTitle(SkCanvas* c, float w, float h) const {
  const std::string text = words();
  if (text.empty()) return;
  static sk_sp<SkTypeface> face;
  if (!face) face = fApp.host().fontMgr()->matchFamilyStyle(nullptr, SkFontStyle::Bold());
  SkFont f(face, h / 14);
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(0xc0000000);  // colour: on the audience's screen, the same in every theme
  c->drawSimpleText(text.data(), text.size(), SkTextEncoding::kUTF8, w * .05f + h / 300, h * .92f + h / 300, f, p);
  p.setColor(0xf0ffffff);  // colour: the same
  c->drawSimpleText(text.data(), text.size(), SkTextEncoding::kUTF8, w * .05f, h * .92f, f, p);
}

}  // namespace fn::visuals
