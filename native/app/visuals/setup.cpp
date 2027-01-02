// Fortuan Native: the Visuals Setup window. Presets on top; which video each sound and each song part has; the rest behind
// "More". A video is dragged from the list onto a sound or a part (or from the computer onto either), or picked from a menu.
#include <algorithm>
#include <filesystem>

#include "core/app_core.h"
#include "rest/rest_util.h"
#include "video/frames.h"
#include "visuals/wall.h"
#include "yoga/Yoga.h"

namespace fn::visuals {
namespace {

using ui::Button;
using ui::Label;
using ui::View;

constexpr const char* kId = "visuals";
const char* const kSoundNames[] = {"Kick", "Snare", "Clap", "Hats", "Cymbal", "Toms", "Percussion", "Instruments"};
const char* const kColourNames[] = {"As filmed", "Amber", "Rose", "Blue", "Violet", "Green"};
const char* const kEffectNames[] = {"Pulse", "Flash", "Low Glow", "Sparks", "Lights", "None"};
const char* const kLightNames[] = {"Own", "Track colour", "From video"};
struct Look { const char* name; Style style; double intensity; bool lights; const char* tip; };
const Look kLooks[] = {{"Clean", Style::Cut, .8, false, "Each sound cuts to its video"},
                       {"Glow", Style::Blend, 1, true, "Videos blend, played sounds light them up"},
                       {"Calm", Style::Inset, .45, false, "Sound videos play small in a corner"}};

std::string shown(const std::string& path) { return std::filesystem::path(path).stem().string(); }

// puts a video where it was let go: "visuals-sound:kick", "visuals-part:Chorus"
bool assign(Wall& w, View* at, const std::string& clip) {
  for (; at; at = at->parent()) {
    const std::string d = at->describe();
    if (d.rfind("visuals-sound:", 0) == 0) w.videos().hits[d.substr(14)] = clip;
    else if (d.rfind("visuals-part:", 0) == 0) w.videos().parts[d.substr(13)] = clip;
    else continue;
    return true;
  }
  return false;
}

class Target : public View {
 public:
  explicit Target(std::string what) : fWhat(std::move(what)) { row().alignItems(1).gap(8); }
  std::string describe() const override { return fWhat; }

 private:
  std::string fWhat;
};

class Setup : public View {
 public:
  Setup(AppCore& app, Wall& wall) : fApp(app), fWall(wall) { gap(8); }
  void again() { fStale = true; animate(); }  // not from inside the button that was pressed
  bool tick(double) override {
    if (std::exchange(fStale, false)) fill();
    return false;
  }
  void fill();

 private:
  class ClipRow : public View {
   public:
    ClipRow(Setup& s, std::string clip) : fSetup(s), fClip(std::move(clip)) {
      row().alignItems(1).gap(8);
      cursor = Cursor::Grab;
    }
    bool pointer(const PointerEvent& e, SkPoint p) override {
      if (e.kind == PointerEvent::Down) return e.button == 0;
      if (e.kind != PointerEvent::Up || !window()) return true;
      const SkPoint at{winRect().left() + p.x() * winScale(), winRect().top() + p.y() * winScale()};
      if (assign(fSetup.fWall, window()->viewAt(at), fClip)) fSetup.changed();
      return true;
    }
    std::string describe() const override { return "visuals-clip:" + fClip; }

   private:
    Setup& fSetup;
    std::string fClip;
  };

  void changed() {
    fWall.videosChanged();
    again();
  }
  View* line(View* in) {
    View* v = in->add<View>();
    v->row().alignItems(1).gap(8);
    return v;
  }
  // a button that opens the list of videos; `pick` gets "" for automatic and "-" for none
  void pick(View* in, const char* const* names, int n, int now, std::function<void(int)> set) {
    Button* b = in->add<Button>(names[now]);
    b->drop();
    b->onClick = [this, b, names, n, set] {
      std::vector<ui::MenuItem> items;
      for (int i = 0; i < n; ++i) {
        ui::MenuItem m;
        m.label = names[i];
        m.run = [this, i, set] { set(i); changed(); };
        items.push_back(std::move(m));
      }
      ui::openMenu(*window(), std::move(items), {b->winRect().left(), b->winRect().bottom()});
    };
  }
  void chooser(View* in, const std::string& now, bool none, std::function<void(const std::string&)> pick) {
    Button* b = in->add<Button>(now);
    b->drop();
    b->grow().shrink(1);
    b->onClick = [this, b, none, pick] {
      std::vector<ui::MenuItem> items;
      auto item = [&](const std::string& label, const std::string& value) {
        ui::MenuItem m;
        m.label = label;
        m.run = [this, pick, value] { pick(value); changed(); };
        items.push_back(std::move(m));
      };
      item("Automatic", "");
      if (none) item("None", "-");
      for (const std::string& c : fWall.videos().clips) item(shown(c), c);
      ui::openMenu(*window(), std::move(items), {b->winRect().left(), b->winRect().bottom()});
    };
  }

  AppCore& fApp;
  Wall& fWall;
  bool fStale = false, fMore = false;
};

void Setup::fill() {
  clearChildren();
  Set& s = fWall.videos();
  View* top = line(this);
  top->add<Label>("Look", 2, Label::Ink, 600);  // what Clean, Glow and Calm choose
  for (const Look& k : kLooks) {
    Button* b = top->add<Button>(k.name, [this, k] {
      Set& s = fWall.videos();
      s.style = k.style, s.intensity = k.intensity, s.lights = k.lights;
      changed();
    });
    b->tip = k.tip;
    b->setOn(s.style == k.style && s.lights == k.lights && std::abs(s.intensity - k.intensity) < .01);
  }
  top->add<View>()->grow();
  top->add<Button>(fWall.on() ? "Stop" : "Start", [this] { fWall.set(!fWall.on()); again(); })->tip = "Visuals on second screen";

  View* files = line(this);
  files->add<Label>("Videos", 2, Label::Ink, 600)->grow();
  files->add<Button>("Add Videos\xE2\x80\xA6", [this] {
    Wall* w = &fWall;
    fApp.host().openFileDialog([w](std::vector<std::string> paths) {
      w->addClips(paths);
      w->openSetup();
    });
  });

  ui::ScrollView* scroll = add<ui::ScrollView>();
  scroll->height(380);
  View* list = scroll->content();
  list->gap(5);
  if (s.clips.empty())
    list->add<Label>("Add or drop video files. Names with kick, snare, clap or hat go to that sound by themselves.", 1, Label::Mut)->lines(3);
  for (const std::string& c : s.clips) {
    ClipRow* r = list->add<ClipRow>(*this, c);
    r->tip = "Drag onto a sound or a song part";
    r->add<Label>(shown(c), 2)->oneLine().grow().shrink(1);
    const std::string role = roleOf(c);
    r->add<Label>(role.empty() ? "Main" : role == "idle" ? "Stopped" : "Sound", 1, Label::Mut);
    r->add<Button>("Remove", [this, c] { fWall.videos().remove(c); changed(); });
  }

  list->add<Label>("Sounds", 2, Label::Ink, 600);
  for (size_t i = 0; i < std::size(kSounds); ++i) {
    const std::string key = kSounds[i];
    Target* r = list->add<Target>("visuals-sound:" + key);
    r->add<Label>(kSoundNames[i], 2)->width(100);
    const std::string c = s.hitClip(key);
    chooser(r, c.empty() ? "None" : shown(c), true, [this, key](const std::string& v) {
      if (v.empty()) fWall.videos().hits.erase(key);
      else fWall.videos().hits[key] = v;
    });
    const auto fx = s.effects.find(key);
    pick(r, kEffectNames, 6, fx == s.effects.end() ? 0 : (int)fx->second, [this, key](int i) {
      if (i == 0) fWall.videos().effects.erase(key);
      else fWall.videos().effects[key] = (Effect)i;
    });
    r->add<Button>("Try", [this, key] { fWall.tryHit(key); })->tip = "Play it now";
  }

  const std::vector<std::string> parts = fWall.partNames();
  if (!parts.empty()) list->add<Label>("Song parts", 2, Label::Ink, 600);
  for (size_t i = 0; i < parts.size(); ++i) {
    const std::string name = parts[i];
    Target* r = list->add<Target>("visuals-part:" + name);
    r->add<Label>(name, 2)->oneLine().width(100);
    const std::string c = s.mainClip(name, (int)i);
    chooser(r, c.empty() ? "None" : shown(c), false, [this, name](const std::string& v) {
      if (v.empty()) fWall.videos().parts.erase(name);
      else fWall.videos().parts[name] = v;
    });
    const auto t = s.texts.find(name);
    ui::TextField* words = r->add<ui::TextField>(t == s.texts.end() ? std::string() : t->second, "Text", 110.f);
    words->onChange = [this, name](const std::string& v) {
      if (v.empty()) fWall.videos().texts.erase(name);
      else fWall.videos().texts[name] = v;
      fWall.videosChanged();
    };
  }

  list->add<Button>(fMore ? "Less" : "More", [this] { fMore = !fMore; again(); });
  if (!fMore) return;
  View* st = line(list);
  st->add<Label>("Sound video", 2)->width(100);
  const std::pair<const char*, Style> styles[] = {{"Cut", Style::Cut}, {"Blend", Style::Blend}, {"Corner", Style::Inset}};
  for (const auto& [name, style] : styles)
    st->add<Button>(name, [this, style = style] { fWall.videos().style = style; changed(); })->setOn(s.style == style);
  View* in = line(list);
  in->add<Label>("Intensity", 2)->width(100);
  ui::Slider* sl = in->add<ui::Slider>(200.f);
  sl->setValue((float)s.intensity);
  sl->onChange = [this](float v) { fWall.videos().intensity = v; fWall.poke(); };
  sl->onDone = [this] { fWall.videosChanged(); };
  View* col = line(list);
  col->add<Label>("Colour", 2)->width(100);
  Button* cb = col->add<Button>(kColourNames[s.colour]);
  cb->drop();
  cb->onClick = [this, cb] {
    std::vector<ui::MenuItem> items;
    for (int i = 0; i < 6; ++i) {
      ui::MenuItem m;
      m.label = kColourNames[i];
      m.run = [this, i] { fWall.videos().colour = i; changed(); };
      items.push_back(std::move(m));
    }
    ui::openMenu(*window(), std::move(items), {cb->winRect().left(), cb->winRect().bottom()});
  };
  View* lc = line(list);
  lc->add<Label>("Light colour", 2)->width(100);
  pick(lc, kLightNames, 3, (int)s.light, [this](int i) { fWall.videos().light = (Light)i; });
  View* li = line(list);
  li->add<Label>("Light on top", 2)->width(100);
  li->add<ui::Toggle>(s.lights, [this](bool v) { fWall.videos().lights = v; changed(); });
  View* hi = line(list);
  hi->add<Label>("Sound videos", 2)->width(100);
  hi->add<ui::Toggle>(s.hitsOn, [this](bool v) { fWall.videos().hitsOn = v; changed(); });
  View* idle = line(list);
  idle->add<Label>("When stopped", 2)->width(100);
  const std::string ic = s.idleClip();
  chooser(idle, ic.empty() ? "Video goes on" : shown(ic), false, [this](const std::string& v) { fWall.videos().idle = v; });
  View* ti = line(list);
  ti->add<Label>("Text", 2)->width(100);
  ui::TextField* f = ti->add<ui::TextField>(s.title, "None", 240.f);
  f->onChange = [this](const std::string& t) { fWall.videos().title = t; fWall.videosChanged(); };
  View* ts = line(list);
  ts->add<Label>("Text at start", 2)->width(100);
  ts->add<ui::Toggle>(s.titleAtStart, [this](bool v) { fWall.videos().titleAtStart = v; changed(); })->tip = "First 4 bars only";
  View* pn = line(list);
  pn->add<Label>("Part names", 2)->width(100);
  pn->add<ui::Toggle>(s.partNames, [this](bool v) { fWall.videos().partNames = v; changed(); });
}

Setup* gSetup = nullptr;  // the window's body, while it is open (checked with View::alive)

}  // namespace

void Wall::openSetup() {
  auto sheet = std::make_unique<rest::Sheet>("Visuals Setup", 580);
  rest::Sheet* p = rest::openSheet(fApp, kId, std::move(sheet));
  gSetup = p->body->add<Setup>(fApp, *this);
  gSetup->fill();
}

bool Wall::takesDrop(const std::vector<std::string>& paths, float x, float y) {
  rest::Sheet* sh = rest::findSheet(kId);
  if (!sh || !View::alive(sh) || !sh->winRect().contains(x, y)) return false;
  if (std::none_of(paths.begin(), paths.end(), [](const std::string& p) { return video::isVideoFile(p); })) return false;
  View* at = sh->window() ? sh->window()->viewAt({x, y}) : nullptr;
  addClips(paths);
  if (paths.size() == 1 && assign(*this, at, paths[0])) videosChanged();
  if (View::alive(gSetup)) gSetup->again();
  return true;
}

}  // namespace fn::visuals
