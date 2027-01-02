// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: one song, several people (docs/native-ui/together.md): the rules, damaged folders, a thousand random steps with
// a sync program between three people, and the whole app on two computers.
//   fortuan_native_together_test --out DIR [--rounds N] [--seeds N] [--only rules|offers|others]      (exit 0 = every check passed)
#include <cmath>

#include "arrange/arrange.h"
#include "cmds/track_menu.h"
#include "core/app_core.h"
#include "devices/catalog.h"
#include "als_fixture.h"
#include "imports/als_read.h"
#include "imports/build.h"
#include "json.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "files/files.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"
#include "rest/rest_util.h"
#include "song/engine.h"
#include "together/together.h"
#include "together_rules.h"

using namespace fn;
using rules::check;
using rules::slurp;
using rules::u8;
namespace fs = std::filesystem;
using together::Sign;
using together::Together;

namespace {
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }

struct TestHost : Host {
  std::string dir, folder;
  int frames = 0;
  bool quitted = false;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override { ++frames; }
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return ""; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void openFolderDialog(std::function<void(std::string)> done) override { done(folder); }
  bool openUrl(const std::string&) override { return true; }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override { quitted = true; }
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

template <class F>
ui::View* findIn(ui::View* v, F&& f) {
  if (v->hidden()) return nullptr;
  if (f(v)) return v;
  for (auto& k : v->children()) if (ui::View* r = findIn(k.get(), f)) return r;
  return nullptr;
}

std::vector<float> tone(double hz, size_t n) { std::vector<float> v(n); for (size_t i = 0; i < n; ++i) v[i] = 0.4f * (float)std::sin(2 * 3.14159265 * hz * (double)i / 48000); return v; }

constexpr int W = 1280, H = 800;

// one computer with the app. Only one runs at a time, as the app expects
struct Desk {
  std::string out, name, songs, drop, pics;
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W * 2, H * 2, SkColorSpace::MakeSRGB()));
  double now = 0;
  int renders = 0;
  bool fake = true;  // finished sounds without the engine
  bool real = false;  // but sounds that can be played
  std::vector<std::string> made;  // the tracks of the last ones
  std::set<std::string> lacks;    // plug-ins that are not on this computer, by name

  Desk(const std::string& o, const std::string& n) : out(o), name(n), songs(o + "/" + n + "/Songs"), drop(o + "/" + n + "/Drop"), pics(o) {
    host.dir = o + "/" + n + "/state";
    host.folder = drop;
    for (auto& d : {songs, drop, host.dir}) fs::create_directories(u8(d));
  }
  void start() {
    app = std::make_unique<AppCore>(host, 0, false);
    settle(0.2);
    app->frame().prefs.set("project.folder", frame::Json(songs));
    if (T()->myName() != name) T()->setName(name);
    if (fake) T()->render = [this](const std::vector<std::string>& ids, std::function<void(bool, Together::Sounds)> got) {
      Together::Sounds s;
      made = ids;
      if (real) {
        song::Song x;
        std::string err;
        x.writeAudio(out + "/" + name + "/scratch", err);
        for (auto& id : ids) { const auto v = tone(200 + 50 * renders++, 96000); s.push_back({id, x.soundBytes(x.addAudio(v, v, 48000, err))}); }
        return got(true, std::move(s));
      }
      for (auto& id : ids) { s.push_back({id, "finished " + id + " by " + name}); ++renders; }
      got(true, std::move(s));
    };
  }
  void has() { song::Song::plugPlace = [this](const std::string& path, const std::string&, const std::string& n) { return song::PlugPlace{path, "", !lacks.count(n)}; }; }
  void stop() { app.reset(); }
  Together* T() { return app->togetherIf(); }
  ui::ArrangeScreen* A() { return app->arrangement(); }
  song::Song* S() { return A()->song(); }
  void settle(double s) {
    for (double t = 0; t < s; t += 1 / 30.0) {
      now += 1 / 30.0;
      if (app->needsFrame(now)) { app->draw(surf->getCanvas(), W * 2, H * 2, 2, now); app->frameDone({2.0, -1, 1000 / 60.0}); }
    }
  }
  void done() { T()->finish(); settle(0.2); T()->finish(); settle(0.1); }
  void look() { T()->look(true); done(); }
  void open(const std::string& p) { check(app->openSong(p), name + " opens the song"); done(); }
  void shot(const std::string& n) {
    settle(0.6);
    app->draw(surf->getCanvas(), W * 2, H * 2, 2, now, true);
    SkFILEWStream f((pics + "/" + n + ".png").c_str());
    SkPixmap pm;
    if (surf->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {});
  }
  void ptr(PointerEvent::Kind k, SkPoint p) { PointerEvent e; e.kind = k; e.x = p.x(); e.y = p.y(); e.button = 0; e.clicks = 1; app->pointer(e); settle(0.04); }
  void clickAt(SkPoint p) { ptr(PointerEvent::Move, p); ptr(PointerEvent::Down, p); ptr(PointerEvent::Up, p); settle(0.1); }
  ui::View* named(const std::string& n) {
    ui::View* w = rest::findSheet("together");
    for (ui::View* l : app->ui().layers()) if (l != w) if (ui::View* v = findIn(l, [&](ui::View* x) { return x->describe() == n; })) return v;
    return w ? findIn(w, [&](ui::View* v) { return v->describe() == n; }) : nullptr;
  }
  void press(ui::View* v) { if (v) { const SkRect r = v->winRect(); clickAt({r.centerX(), r.centerY()}); } settle(0.2); }
  void press(const std::string& n) { ui::View* v = named(n); check(v != nullptr, name + " finds: " + n); press(v); }
  ui::View* inRow(const std::string& track, const std::string& button) {  // a row of the window
    ui::View* v = named(track);
    while (v && !findIn(v, [&](ui::View* x) { return x->describe() == button; })) { v = v->parent(); if (v && v->describe() == "Together") return nullptr; }
    return v ? findIn(v, [&](ui::View* x) { return x->describe() == button; }) : nullptr;
  }
  int track(const std::string& n) { for (size_t i = 0; i < S()->tracks.size(); ++i) if (S()->tracks[i].name == n) return (int)i; return -1; }
  std::string id(const std::string& n) { const int i = track(n); return i < 0 ? "" : S()->tracks[(size_t)i].id; }
  double vol(const std::string& n) { const int i = track(n); return i < 0 ? -1 : S()->trackValue(i).get("vol").num(); }
  void setVol(const std::string& n, double v) { S()->setTrackValue(track(n), "vol", v, false); A()->edited(true); settle(0.1); }
  bool holds(const std::string& n) { return T()->state()->holds(n == "song" ? n : id(n)); }
  int versions(const std::string& kind) { int n = 0; for (auto& v : app->frame().timeMachine.list()) n += v.kind == kind; return n; }
  void send() { T()->send(); done(); }
};
void sync(Desk& from, Desk& to) { rules::sync(from.drop, to.drop); }
size_t filesIn(const std::string& d) { size_t n = 0; for (auto& e : fs::recursive_directory_iterator(u8(d))) n += e.is_regular_file(); return n; }

void theApp(const std::string& out) {
  std::printf("---- the app on two computers\n");
  Desk ana(out, "Ana"), ben(out, "Ben");
  // ---------------- Ana starts
  ana.start();
  ana.app->newSong("");
  ana.settle(0.3);
  {
    song::Song* s = ana.S();
    std::string err;
    const auto a = tone(220, 48000), b = tone(330, 48000);
    const std::string x = s->addAudio(a, a, 48000, err), y = s->addAudio(b, b, 48000, err);
    s->addAudioTrack((int)s->tracks.size() - 1, "Bass", x, 0, "Bass take", "Add track");
    s->addAudioTrack((int)s->tracks.size() - 1, "Guitar", y, 4, "Guitar take", "Add track");
    s->setSongKey("bpm", fm::Value::num(96), "Tempo");
    ana.A()->edited(true);
    check(s->save(ana.songs + "/Tide.421", err), "Ana saves a song " + err);
    s->name = "Tide";
  }
  check(!ana.T()->on() && ana.A()->tabMatesBox(0).isEmpty() && !fs::exists(u8(ana.host.dir + "/together.json")), "a song of one person: no sign, nothing kept");
  ana.app->frame().cmds.run("together.open");
  ana.settle(0.4);
  check(ana.named("Choose folder…") && ana.named("Join…"), "the window offers a folder");
  ana.shot("1-start");
  ana.press("Choose folder…");
  check(ana.named("Share As It Is") && ana.named("Clean Up"), "asked first: clean up, or share as it is");
  ana.press("Share As It Is");
  ana.done();
  const std::string box = ana.drop + "/Tide Together";
  std::error_code ec;  // one folder, however it is spelled (Windows joins with a backslash)
  check(ana.T()->on() && fs::equivalent(u8(ana.T()->folder()), u8(box), ec) && fs::exists(u8(box + "/Fortuan/together.json")) && fs::exists(u8(box + "/Read Me.txt")), "the folder is made");
  check(ana.T()->sign() == Sign::InPlace && !ana.A()->tabMatesBox(ana.app->tab()).isEmpty(), "everything is sent, the tab shows two people");
  check(ana.holds("Bass") && ana.holds("Guitar") && ana.holds("song"), "Ana has every track");
  check(ana.renders >= 2, "with a finished sound of the audio tracks");
  ana.shot("2-ana-alone");
  const std::string anaSong = ana.S()->path;
  {
    const size_t n = filesIn(ana.drop);
    ana.send();
    check(filesIn(ana.drop) == n && ana.renders < 6, "Send again: nothing new, nothing rendered");
  }
  ana.stop();
  sync(ana, ben);

  // ---------------- Ben joins
  ben.start();
  ben.settle(0.2);
  ben.app->frame().cmds.run("together.open");
  ben.settle(0.4);
  ben.press("Join…");
  ben.done();
  check(ben.T()->on() && ben.S() && ben.S()->name == "Tide" && ben.track("Bass") >= 0 && std::fabs(ben.S()->bpm - 96) < 1e-9, "Ben joins: the song is there");
  if (!ben.T()->on()) return;
  check(ben.S()->audio.size() == 2 && !ben.S()->soundBytes(ben.S()->audio.begin()->first).empty(), "with its recordings");
  check(!ben.holds("Bass") && !ben.holds("song") && ben.A()->holderOf(ben.id("Bass")) == "Ana", "Ana has everything, the track header says so");
  check(ben.T()->sign() == Sign::InPlace, "and there is nothing to send");
  const std::string benSong = ben.S()->path;
  if (!rest::findSheet("together")) { ben.app->frame().cmds.run("together.open"); ben.settle(0.3); }
  ben.shot("3-ben-joined");

  // ---- the guard
  const double was = ben.vol("Bass");
  const fm::Value before = ben.S()->value();
  ben.setVol("Bass", 0.33);
  check(ben.vol("Bass") == was && ben.S()->value().sameNode(before), "an edit on Ana's track doesn't go in");
  check(ben.T()->refusal(ben.id("Bass")) == "Ana has Bass. Ask for it", "and Ben hears whose it is: " + ben.T()->refusal(ben.id("Bass")));
  for (int i = 0; i < 20; ++i) ben.S()->setTrackValue(ben.track("Bass"), "vol", 0.2 + i * 0.01, true);  // a drag
  ben.settle(0.2);
  check(ben.vol("Bass") == was && ben.S()->tracks[(size_t)ben.track("Bass")].vol == ben.S()->trackValue(ben.track("Bass")).get("vol").num(), "a drag neither");
  ben.S()->setSongKey("bpm", fm::Value::num(140), "Tempo");
  ben.A()->edited(true);
  check(std::fabs(ben.S()->bpm - 96) < 1e-9, "nor the tempo");
  ben.S()->deleteTrack(ben.track("Bass"));
  ben.A()->edited(true);
  check(ben.track("Bass") >= 0, "nor deleting it");
  ben.S()->setTrackFlag(ben.track("Bass"), "solo", true);
  ben.A()->edited(true);
  check(ben.S()->tracks[(size_t)ben.track("Bass")].solo, "solo is everybody's own");
  ben.S()->setTrackFlag(ben.track("Bass"), "solo", false);
  check(!ben.app->fileServices().mayRecord(ben.id("Bass")), "no recording can start on it");

  {
    bool asks = false;
    for (auto& i : ben.A()->trackMenuFill(ben.track("Bass"), 0, true, {300, 300}).top) asks |= i.label == "Ask Ana for it";
    check(asks, "the track's menu offers to ask");
  }

  // ---- a track of his own, and asking
  {
    std::string err;
    const auto v = tone(440, 48000);
    ben.S()->addAudioTrack((int)ben.S()->tracks.size() - 1, "Voice", ben.S()->addAudio(v, v, 48000, err), 0, "Voice take", "Add track");
    ben.A()->edited(true);
  }
  ben.look();
  check(ben.T()->sign() == Sign::NotSent && ben.T()->unsent().size() == 1, "Ben's new track is not sent: " + ben.T()->signText());
  ben.settle(0.2);
  ben.press(ben.inRow("Bass", "Ask"));
  ben.done();
  check(ben.inRow("Bass", "Asked") != nullptr, "Ben asks for Bass");
  ben.shot("4-ben-asked");
  ben.press("Send");
  ben.done();
  check(ben.T()->sign() == Sign::InPlace && ben.holds("Voice"), "and sends his track");
  const std::string voice = ben.S()->audio.size() == 3 ? "ok" : "";
  ben.stop();
  sync(ben, ana);

  // ---------------- Ana takes it in
  ana.start();
  ana.open(anaSong);
  check(ana.track("Voice") >= 0 && ana.S()->audio.size() == 3 && !voice.empty(), "Ana gets the new track with its sound");
  check(ana.A()->holderOf(ana.id("Voice")) == "Ben" && ana.versions("before") == 1, "it is Ben's, and Time Machine has the song as it was");
  check(ana.T()->state()->asking(ana.id("Bass")).size() == 1, "and hears that Ben asks");
  ana.app->frame().cmds.run("together.open");
  ana.settle(0.4);
  ana.shot("5-ana-asked");
  ana.setVol("Bass", 0.5);
  ana.press(ana.inRow("Bass", "Give"));
  check(ana.named("Send and give") != nullptr, "Give with changes that are not sent asks");
  ana.shot("6-give-asks");
  ana.press("Send and give");
  ana.done();
  check(!ana.holds("Bass") && ana.A()->holderOf(ana.id("Bass")) == "Ben" && ana.T()->sign() == Sign::InPlace, "Ben has Bass now");
  ana.setVol("Bass", 0.9);
  check(ana.vol("Bass") == 0.5, "so Ana can't change it any more");
  const int undos = ana.renders;
  // undo of an edit that is not hers any more
  ana.S()->undo();
  ana.A()->edited(true);
  check(ana.vol("Bass") == 0.5, "not by Undo either");
  check(undos == ana.renders, "(nothing rendered for that)");
  ana.stop();
  sync(ana, ben);

  ben.start();
  ben.open(benSong);
  check(ben.holds("Bass") && ben.vol("Bass") == 0.5 && ben.A()->holderOf(ben.id("Bass")).empty(), "Ben has Bass, with Ana's last change");
  ben.setVol("Bass", 0.7);
  check(ben.vol("Bass") == 0.7, "and can change it");
  // closing asks
  ben.host.quitted = false;
  ben.app->closeAsked();
  ben.settle(0.3);
  check(ben.named("Don't send") != nullptr && !ben.host.quitted, "Quit asks: Send changes first?");
  ben.shot("7-quit-asks");
  ben.press("Send");
  ben.done();
  ben.settle(0.5);
  check(ben.host.quitted, "and closes after it");
  ben.stop();
  sync(ben, ana);

  // ---------------- while Ana plays
  ana.start();
  ana.fake = true;
  {
    // the change arrives while the song plays
    std::string was = out + "/later";
    fs::rename(u8(box + "/Fortuan/people"), u8(was));
    ana.open(anaSong);
    ana.A()->play(0);
    ana.settle(0.2);
    std::error_code ec;
    fs::remove_all(u8(box + "/Fortuan/people"), ec);
    fs::rename(u8(was), u8(box + "/Fortuan/people"));
    if (ana.A()->playing()) {
      ana.look();
      check(ana.vol("Bass") == 0.5 && ana.T()->sign() == Sign::New, "while it plays, news wait: " + ana.T()->signText());
      ana.shot("8-news");
      const SkRect r = ana.A()->tabMatesBox(ana.app->tab());
      ana.clickAt({r.centerX(), r.centerY()});
      ana.done();
      check(ana.vol("Bass") == 0.7 && ana.A()->playing(), "a click on the sign takes them, and the song plays on");
      ana.A()->stop();
    } else {
      ana.look();
    }
    check(ana.vol("Bass") == 0.7, "Ana has Ben's change");
  }
  // idle: no frame, no job
  {
    if (ui::View* w = rest::findSheet("together")) static_cast<rest::Sheet*>(w)->close();
    ana.settle(12);  // the notices are gone
    ana.host.frames = 0;
    int drawn = 0;
    for (int i = 0; i < 300; ++i) { ana.now += 1 / 60.0; if (ana.app->needsFrame(ana.now)) { ++drawn; ana.app->draw(ana.surf->getCanvas(), W * 2, H * 2, 2, ana.now); } }
    check(drawn == 0 && !ana.T()->runs(), "five idle seconds: no frame and no look (" + std::to_string(drawn) + ")");
  }
  // Save as: the new file goes on; the old one is a copy
  {
    const std::string next = str(u8(ana.songs) / u8("Tide 2.421"));
    std::string err;
    check(ana.S()->save(next, err), "Save as " + err);
    ana.done();
    check(ana.T()->on(), "the new file goes on");
    ana.open(anaSong);
    check(!ana.T()->on() && ana.T()->copy(), "the old one is a copy and goes alone");
    ana.app->frame().cmds.run("together.open");
    ana.settle(0.3);
    ana.shot("9-copy");
    ana.press("Use this file");
    ana.done();
    check(ana.T()->on() && ana.track("Voice") >= 0 && ana.vol("Bass") == 0.7, "until it takes the place, with what is new laid in");
  }
  // both change the same track: Ben seized it while Ana was away
  ana.setVol("Guitar", 0.61);
  ana.look();
  ana.A()->save();
  ana.done();
  ana.stop();
  sync(ana, ben);
  ben.start();
  ben.open(benSong);
  const std::string g = ben.id("Guitar");
  ben.T()->ask(g);
  ben.done();
  ben.T()->seize(g);
  ben.done();
  check(ben.holds("Guitar"), "Ben takes Guitar anyway");
  ben.setVol("Guitar", 0.22);
  ben.send();
  ben.stop();
  sync(ben, ana);
  ana.start();
  const int kept = ana.versions("before");
  ana.open(anaSong);
  check(ana.vol("Guitar") == 0.22 && ana.versions("before") == kept + 1, "both changed Guitar: its holder's counts, Ana's is in Time Machine");
  check(ana.T()->state()->offers.count(ana.id("Guitar")) == 1, "and stays in the folder as an offer");
  {
    bool there = false;
    for (auto& v : ana.app->frame().timeMachine.list()) if (std::string d; v.kind == "before" && ana.app->frame().timeMachine.read(v.id, &d)) there |= d.find("0.61") != std::string::npos;
    check(there, "with her change in it");
  }
  // a crash: the file is older than the notes
  {
    const std::string older = slurp(u8(anaSong));
    ana.stop();
    sync(ana, ben);
    ben.start();
    ben.open(benSong);
    ben.setVol("Voice", 0.44);
    ben.send();
    ben.stop();
    sync(ben, ana);
    ana.start();
    ana.open(anaSong);
    check(ana.vol("Voice") == 0.44, "a change of Voice comes");
    ana.stop();
    rules::spit(u8(anaSong), older);
    ana.start();
    ana.open(anaSong);
    check(ana.vol("Voice") == 0.44 && ana.T()->sign() == Sign::InPlace, "an older file of the song gets it again");
  }
  // the folder is away
  {
    ana.setVol("Voice", 0.1);
    fs::rename(u8(ana.drop), u8(ana.drop + " off"));
    ana.look();
    check(ana.T()->trouble() && !ana.T()->line().empty() && ana.T()->on(), "the folder is gone: " + ana.T()->line());
    ana.S()->setSongKey("bpm", fm::Value::num(97), "Tempo");
    ana.A()->edited(true);
    check(std::fabs(ana.S()->bpm - 97) < 1e-9, "work goes on");
    ana.send();
    check(!ana.T()->busy() && ana.T()->sign() == Sign::NotSent, "Send says so, nothing is lost");
    fs::rename(u8(ana.drop + " off"), u8(ana.drop));
    ana.send();
    check(!ana.T()->trouble() && ana.T()->sign() == Sign::InPlace, "it is back: sent");
  }
  // the notes are gone (another settings folder): the song is joined again and is no second one
  ana.stop();
  fs::remove(u8(ana.host.dir + "/together.json"));
  ana.start();
  ana.open(anaSong);
  check(!ana.T()->on() && ana.T()->copy(), "without its notes the song is a copy");
  ana.host.folder = box;
  ana.app->frame().cmds.run("together.open");
  ana.settle(0.3);
  ana.press("Join…");
  ana.done();
  ana.shot("9b-same-name");
  ana.press("Yes");
  ana.done();
  check(ana.T()->on() && ana.S()->path == anaSong && std::fabs(ana.S()->bpm - 97) < 1e-9 && ana.holds("song"), "Join finds it again: still Ana, still hers");
  ana.T()->leave();
  ana.done();
  check(!ana.T()->on() && ana.track("Bass") >= 0 && !ana.S()->value().get("tog").isObj(), "Leave: her copy stays, without the folder");
  ana.stop();
  sync(ana, ben);
  ben.start();
  ben.open(benSong);
  check(std::fabs(ben.S()->bpm - 97) < 1e-9, "Ben has the tempo");
  ben.T()->take("song");
  ben.done();
  check(ben.holds("song"), "and what Ana had is free");
  // a click on the track header's name still selects; a small row says it in the name
  ben.shot("10-ben-end");
  ben.stop();
}

// the scene's node of a track
fm::Value nodeOf(const fm::Value& scene, const std::string& id) {
  const fm::Value N = scene.get("nodes");
  for (size_t i = 0; i < N.size(); ++i) if (N.at(i).get("id").str() == id) return N.at(i);
  return {};
}
bool finishedNode(const fm::Value& scene, const std::string& id) {
  const fm::Value n = nodeOf(scene, id), a = n.get("aclips");
  return a.size() == 1 && std::string(a.at(0).get("file").str()).find("/fin_") != std::string::npos && !n.get("inst").isObj();
}
fm::Value json(const std::string& t) { fm::Value v; std::string err; fm::json::read(t, v, err); return v; }

void theOffers(const std::string& out) {
  std::printf("---- offers, finished sounds and what everybody has\n");
  Desk ana(out + "/offers", "Ana"), ben(out + "/offers", "Ben");
  ana.real = ben.real = true;
  ana.pics = ben.pics = out;
  ben.lacks = {"Serum"};
  const std::string box = ana.drop + "/Tide Together";
  auto live = [](Desk& d) { return d.S()->sceneLive(48000, d.S()->audioDir()); };
  auto window = [](Desk& d) { if (!rest::findSheet("together")) d.app->frame().cmds.run("together.open"); d.done(); d.settle(0.3); };
  auto pathOf = [](Desk& d) { return d.S()->path; };
  // ---------------- a song with a plug-in Ben has not
  ana.start();
  ana.app->newSong("");
  ana.has();
  ana.settle(0.3);
  std::string err;
  for (const char* n : {"Bass", "Guitar", "Keys"}) {
    const auto v = tone(220, 96000);
    ana.S()->addAudioTrack((int)ana.S()->tracks.size() - 1, n, ana.S()->addAudio(v, v, 48000, err), 0, std::string(n) + " take", "Add track");
  }
  ana.S()->editTracks({ana.track("Keys")}, "Add plug-in", [](fm::Value& t) {
    t = fm::objWith(t, fm::key("fx"), json(R"([{"id":"fx1","type":"eq","on":true,"p":{}},{"id":"fx2","type":"vst3","on":true,"p":{"path":"/none/Serum.vst3","uid":"5E12","name":"Serum","key":"k1"}}])"));
  });
  ana.A()->edited(true);
  check(ana.S()->save(ana.songs + "/Tide.421", err), "a song with a plug-in " + err);
  ana.S()->name = "Tide";
  ana.T()->start(ana.drop);
  ana.done();
  check(ana.T()->on() && ana.made.size() == 3, "it is shared, with three finished sounds");
  check(ana.S()->finished.empty() && !ana.T()->missingHere(ana.id("Keys")), "Ana has the plug-in: nothing stands in");
  {  // copies of a plug-in go along only after a yes (copies/leave.cpp)
    fm::Value before = ana.S()->trackValue(ana.track("Guitar"));
    ana.S()->editTracks({ana.track("Guitar")}, "Copy", [](fm::Value& t) {
      t = fm::objWith(t, fm::key("inst"), json(R"({"preset":"vst3","vst3":{"path":"/none/Twin.vst3","uid":"7F","name":"Twin","key":"k7"},"spare":{"preset":"pcopy~Twin","cp":{}}})"));
    });
    ana.A()->edited(true);
    ana.made.clear();
    ana.T()->send();
    ana.done();
    check(ana.made.empty() && ana.named("Send copies"), "a copy of a plug-in is not sent without a question");
    ana.press("Without copies");
    ana.done();
    check(!ana.S()->hasSpare(ana.track("Guitar")) && ana.T()->unsent().empty(), "Without copies: it is taken out, the rest is sent");
    ana.S()->editTracks({ana.track("Guitar")}, "Back", [&](fm::Value& t) { t = before; });
    ana.A()->edited(true);
    ana.send();
    check(ana.T()->unsent().empty(), "and no question where there is none");
  }
  const std::string anaSong = pathOf(ana);
  ana.stop();
  sync(ana, ben);

  // ---------------- the stand-in
  ben.start();
  ben.has();
  ben.host.folder = ben.drop;
  ben.T()->join(ben.drop);
  ben.done();
  ben.done();
  if (!ben.T()->on()) return check(false, "Ben joins");
  const std::string keys = ben.id("Keys"), benSong = pathOf(ben);
  check(ben.S()->devicesMissing(ben.track("Keys")) && finishedNode(live(ben), keys), "Ben lacks Serum: Keys plays its finished sound");
  {
    const fm::Value n = nodeOf(live(ben), keys), F = n.get("fx");
    check(F.size() == 2 && F.at(0).get("type").str() == "standin" && F.at(1).get("type").str() == "standin", "its effects keep their places and do nothing");
    check(std::fabs(n.get("aclips").at(0).get("dur").num() - 2) < 0.01 && n.get("aclips").at(0).get("at").num() == 0, "the whole sound, from the start");
    check(!finishedNode(live(ben), ben.id("Bass")) && finishedNode(json(ben.S()->sceneJson(48000, ben.S()->audioDir())), keys), "the others play as they are; an export has it too");
    song::Song::BouncePart raw;
    raw.tracks = {keys};
    raw.level = false;
    check(!finishedNode(json(ben.S()->sceneJsonPart(48000, ben.S()->audioDir(), raw)), keys), "but nothing that is made of the track itself");
    const std::string text = fm::json::toText(ben.S()->value());
    check(text.find("standin") == std::string::npos && text.find("fin_") == std::string::npos && text.find("Serum") != std::string::npos, "the song knows nothing of it");
    ben.A()->save();
    ben.done();
    song::Song again;
    const bool ok = again.open(benSong, err);
    const std::string kept = ok ? fm::json::toText(again.value()) : "";
    check(ok && kept.find("Serum") != std::string::npos && kept.find("standin") == std::string::npos && kept.find("fin_") == std::string::npos && again.finished.empty(), "nor does its file");
    check(ben.T()->unsent().empty() && ben.T()->sign() == Sign::InPlace, "and there is nothing to send");
  }
  window(ben);
  check(ben.inRow("Keys", "Finished sound") != nullptr, "the window says so");
  ben.shot("p2-1-stand-in");
  {
    const size_t steps = ben.S()->history().undoSteps().size();
    check(!cmds::freezeTracks(*ben.app, {ben.track("Keys")}, song::Song::Render::Post) && !cmds::bounceTrack(*ben.app, ben.track("Keys")) && ben.S()->history().undoSteps().size() == steps, "it can't be frozen or bounced into the song");
  }
  // without the folder, after a restart
  ben.stop();
  fs::rename(u8(ben.drop), u8(ben.drop + " off"));
  ben.start();
  ben.has();
  ben.open(benSong);
  ben.done();
  check(ben.T()->trouble() && finishedNode(live(ben), keys), "it plays without the folder too");
  fs::rename(u8(ben.drop + " off"), u8(ben.drop));
  ben.look();

  // ---------------- send and accept
  window(ben);
  ben.press("Send and accept");
  ben.done();
  check(ben.T()->free() && ben.A()->holderOf(ben.id("Bass")).empty(), "Ben turns to Send and accept: nobody holds a track");
  ben.setVol("Bass", 0.3);
  ben.setVol("Keys", 0.42);
  check(ben.vol("Bass") == 0.3, "he can change Bass");
  ben.S()->renameTrack(ben.track("Guitar"), "Guitar 2");
  {
    const auto v = tone(440, 48000);
    ben.S()->addAudioTrack((int)ben.S()->tracks.size() - 1, "Voice", ben.S()->addAudio(v, v, 48000, err), 0, "Voice take", "Add track");
    ben.S()->editTracks({ben.track("Bass")}, "Clip", [](fm::Value& t) {
      fm::Value C = t.get("clips");
      t = fm::objWith(t, fm::key("clips"), fm::makeArr({fm::objWith(C.at(0), fm::key("start"), fm::Value::num(4))}));
    });
    ben.A()->edited(true);
  }
  ben.made.clear();
  ben.send();
  check(ben.made.size() == 2 && !std::count(ben.made.begin(), ben.made.end(), keys) && !std::count(ben.made.begin(), ben.made.end(), ben.id("Guitar 2")), "a sound for what sounds otherwise, none for a fader, a name or a missing plug-in");
  check(ben.T()->sign() == Sign::InPlace && finishedNode(live(ben), keys), "sent; Keys still plays its sound");
  window(ben);
  ben.shot("p2-2-send-and-accept");
  ben.stop();
  sync(ben, ana);

  // ---------------- Ana hears of it
  ana.start();
  ana.has();
  ana.open(anaSong);
  ana.done();
  const fm::Value before = ana.S()->value();
  auto offer = [](Desk& d, const std::string& name) { for (auto& o : d.T()->offers()) if (d.T()->partName(o.part) == name) return o; return together::Offer{}; };
  check(ana.T()->free() && ana.T()->offers().size() >= 4 && ana.vol("Bass") != 0.3 && ana.track("Voice") < 0, "Ana gets offers, and her song is as it was (" + std::to_string(ana.T()->offers().size()) + ")");
  check(ana.T()->sign() == Sign::New && ana.T()->signText().find("offers from Ben") != std::string::npos, "the tab says: " + ana.T()->signText());
  check(ana.T()->words(offer(ana, "Bass")) == "clips, mix" && ana.T()->words(offer(ana, "Voice")) == "new" && ana.T()->words(offer(ana, "Guitar")) == "name" && ana.T()->words(offer(ana, "Keys")) == "mix",
        "what is otherwise: " + ana.T()->words(offer(ana, "Bass")) + " | " + ana.T()->words(offer(ana, "Voice")) + " | " + ana.T()->words(offer(ana, "Guitar")) + " | " + ana.T()->words(offer(ana, "Keys")));
  window(ana);
  ana.shot("p2-3-offers");
  // Listen
  {
    const size_t steps = ana.S()->history().undoSteps().size();
    ana.press(ana.inRow("Bass", "Listen"));
    ana.done();
    check(ana.S()->listenTo && finishedNode(live(ana), ana.id("Bass")), "Listen: Ben's Bass is heard");
    check(!finishedNode(json(ana.S()->sceneJson(48000, ana.S()->audioDir())), ana.id("Bass")), "an export has Ana's");
    ana.shot("p2-4-listening");
    check(ana.S()->value().sameNode(before) && ana.S()->history().undoSteps().size() == steps, "no change of the song, no undo step");
    ana.A()->stop();
    ana.settle(0.2);
    check(!ana.S()->listenTo && !finishedNode(live(ana), ana.id("Bass")), "until Stop");
    ana.T()->listen(offer(ana, "Voice"));
    ana.done();
    const fm::Value sc = live(ana);
    const std::string voice = offer(ana, "Voice").part;
    check(finishedNode(sc, voice) && fm::json::toText(sc.get("inputs").get("@master")).find(voice) != std::string::npos && ana.track("Voice") < 0, "a track that is not here can be heard too");
    ana.T()->listen(offer(ana, "Voice"));
    check(!ana.S()->listenTo, "pressed again: over");
    ana.A()->stop();
    ana.settle(0.1);
  }
  // Take it, Leave it
  const int kept = ana.versions("before");
  ana.press(ana.inRow("Bass", "Take it"));
  ana.done();
  check(ana.vol("Bass") == 0.3 && ana.versions("before") == kept + 1 && ana.track("Voice") < 0 && !offer(ana, "Bass").what.rev.size(), "Take it: Bass is Ben's, nothing else is");
  ana.S()->undo();
  ana.A()->edited(true);
  check(ana.vol("Bass") == 0.3, "Undo doesn't take it apart");
  ana.press(ana.inRow("Voice", "Take it"));
  ana.done();
  check(ana.track("Voice") >= 0 && ana.S()->audio.size() == 4, "a new track comes with its recording");
  ana.press(ana.inRow("Guitar", "Leave it"));
  ana.done();
  check(ana.track("Guitar") >= 0 && !offer(ana, "Guitar").what.rev.size() && ana.T()->otherwise(ana.id("Guitar")) == "Differs from Ben", "Leave it: the offer goes, Guitar stays: " + ana.T()->otherwise(ana.id("Guitar")));
  ana.look();
  check(!offer(ana, "Guitar").what.rev.size(), "and it doesn't come back");
  window(ana);
  ana.shot("p2-5-after");
  // Ana deletes a track: an offer to Ben, no deletion
  ana.S()->deleteTrack(ana.track("Voice"));
  ana.A()->edited(true);
  ana.send();

  // ---------------- playing the finished sound by choice
  {
    const std::string bass = ana.id("Bass");
    check(ana.T()->canPlayFinished(bass), "Bass has a sound of this very version");
    bool there = false;
    for (auto& i : ana.A()->trackMenuFill(ana.track("Bass"), 0, true, {300, 300}).top) if (i.label == "Play finished sound") { there = true; i.run(); }
    ana.done();
    check(there && finishedNode(live(ana), bass) && ana.S()->value().get("tracks").size() && fm::json::toText(ana.S()->value()).find("fin_") == std::string::npos, "the track's menu: it plays its finished sound");
    ana.setVol("Bass", 0.55);
    check(finishedNode(live(ana), bass) && ana.T()->playsFinished(bass), "its fader goes on working");
    ana.A()->save();
    ana.done();
    ana.stop();
    ana.start();
    ana.has();
    ana.open(anaSong);
    ana.done();
    check(finishedNode(live(ana), bass), "it stays so when the song is opened again");
    ana.S()->editTracks({ana.track("Bass")}, "Clip", [](fm::Value& t) { t = fm::objWith(t, fm::key("clips"), fm::makeArr({fm::objWith(t.get("clips").at(0), fm::key("start"), fm::Value::num(8))})); });
    ana.A()->edited(true);
    check(!finishedNode(live(ana), bass), "an edit is heard at once: it plays live again");
    ana.settle(0.3);
    check(!ana.T()->playsFinished(bass) && ana.S()->finished.empty(), "and stays live");
    ana.S()->undo();
    ana.A()->edited(true);
    ana.settle(0.2);
  }
  // idle, with offers and a window that was open: no frame, no job
  {
    if (ui::View* w = rest::findSheet("together")) static_cast<rest::Sheet*>(w)->close();
    ana.settle(12);
    int drawn = 0;
    for (int i = 0; i < 300; ++i) { ana.now += 1 / 60.0; if (ana.app->needsFrame(ana.now)) { ++drawn; ana.app->draw(ana.surf->getCanvas(), W * 2, H * 2, 2, ana.now); } }
    check(drawn == 0 && !ana.T()->runs(), "five idle seconds: no frame and no look (" + std::to_string(drawn) + ")");
  }
  ana.send();
  ana.stop();
  sync(ana, ben);

  ben.start();
  ben.has();
  ben.open(benSong);
  ben.done();
  check(ben.track("Voice") >= 0 && ben.T()->words(offer(ben, "Voice")) == "deleted", "Ana's deletion is an offer, Ben's track is still there");
  check(ben.T()->otherwise(ben.id("Guitar 2")) == "Ana kept own version", "and she kept her Guitar: " + ben.T()->otherwise(ben.id("Guitar 2")));
  window(ben);
  ben.shot("p2-6-deleted-and-kept");
  ben.press(ben.inRow("Voice", "Take it"));
  ben.done();
  check(ben.track("Voice") < 0, "Take it: it goes here too");

  // ---------------- what everybody has: Cem has less
  {
    const std::string people = ben.drop + "/Tide Together/Fortuan/people";
    together::Person cem;
    bool read = false;
    for (auto& e : fs::directory_iterator(u8(people))) if (together::Person p; together::readPerson(slurp(e.path()), p) && p.name == "Ana") { cem = p; read = true; }
    cem.id = "cem0000001";
    cem.name = "Cem";
    cem.modeN = 0;
    cem.have = json(R"({"plugs":[],"devices":["comp","delay"]})");
    rules::spit(u8(people + "/cem0000001.json"), together::personText(cem));
    auto count = [](bool all) { size_t n = 0; for (bool inst : {true, false}) for (auto& g : dev::Catalog::get().groups(inst, all)) n += g.items.size(); return n; };
    const size_t all = count(true);
    ben.look();
    check(read && ben.T()->people().size() == 3 && count(false) == all, "three people; every device is offered");
    check(ben.T()->lacking(keys) == "Cem lacks Pro EQ" && ben.T()->lacking(ben.id("Bass")).empty(), "who lacks what: " + ben.T()->lacking(keys));
    window(ben);
    ui::View* only = ben.named("Shared only");
    check(only != nullptr, "the switch is there");
    if (only) ben.clickAt({only->winRect().left() - 13, only->winRect().centerY()});
    ben.settle(0.2);
    size_t left = 0;
    for (auto& g : dev::Catalog::get().groups(false)) for (auto* d : g.items) left += d->type == "comp" || d->type == "delay";
    check(ben.T()->sharedOnly() && count(false) == left && left > 0 && count(true) == all, "Shared only: just what all three have (" + std::to_string(left) + " of " + std::to_string(all) + ")");
    ben.shot("p2-7-shared-only");
    ben.app->newSong("");
    ben.settle(0.2);
    check(count(false) == all, "another song shows everything");
  }
  ben.open(benSong);
  // ---------------- back to turns
  window(ben);
  ben.press("Take turns");
  ben.shot("p2-8-turns-again");
  ben.press("Cancel");
  check(ben.T()->free(), "Cancel: it stays");
  ben.press("Take turns");
  ui::View* yes = nullptr;
  for (ui::View* l : ben.app->ui().layers()) if (l != rest::findSheet("together")) if (ui::View* v = findIn(l, [](ui::View* x) { return x->describe() == "Take turns"; })) yes = v;
  ben.press(yes);
  ben.done();
  check(!ben.T()->free() && !ben.T()->state()->holder(ben.id("Bass")).by.empty(), "Take turns: every track has a holder again");
  ben.shot("p2-9-turns");
  ben.stop();
}

// a set as Live leaves it after somebody worked in it: the text changed and packed again
struct LiveSet {
  std::string xml;
  bool read(const std::string& p) { std::string err; return imports::abletonXml(p, xml, err); }
  void save(const std::string& p) const { fs::create_directories(u8(p).parent_path()); alsfix::writeGzip(u8(p), xml); }
  size_t track(const std::string& info) const {  // where its track begins
    const size_t at = xml.find("\"" + info + "\"");
    if (at == std::string::npos) return at;
    return std::max(xml.rfind("<MidiTrack ", at) == std::string::npos ? 0 : xml.rfind("<MidiTrack ", at), xml.rfind("<AudioTrack ", at) == std::string::npos ? 0 : xml.rfind("<AudioTrack ", at));
  }
  bool set(const std::string& info, const std::string& after, const std::string& tag, const std::string& value) {  // the first <tag Value=> behind `after` in that track
    size_t at = info.empty() ? 0 : track(info);
    if (at == std::string::npos) return false;
    if (!after.empty()) at = xml.find(after, at);
    if (at == std::string::npos || (at = xml.find("<" + tag + " Value=\"", at)) == std::string::npos) return false;
    at += tag.size() + 9;
    xml.replace(at, xml.find('"', at) - at, value);
    return true;
  }
  bool copyTrack(const std::string& info, const std::string& as) {  // duplicated in Live, and renamed; the info text comes along
    const size_t a = track(info);
    const bool midi = a != std::string::npos && xml.compare(a, 11, "<MidiTrack ") == 0;
    const std::string end = midi ? "</MidiTrack>" : "</AudioTrack>";
    const size_t b = xml.find(end, a);
    if (b == std::string::npos) return false;
    std::string t = xml.substr(a, b + end.size() - a);
    const size_t id = t.find("Id=\"") + 4;
    t.replace(id, t.find('"', id) - id, "9001");
    for (const char* k : {"<EffectiveName Value=\"", "<UserName Value=\""}) if (size_t n = t.find(k); n != std::string::npos) { n += std::strlen(k); t.replace(n, t.find('"', n) - n, as); }
    xml.insert(b + end.size(), "\n" + t);
    return true;
  }
};

void theOthers(const std::string& out0) {
  std::printf("---- somebody with Ableton Live\n");
  const std::string out = out0 + "/others";
  Desk ana(out, "Ana"), ben(out, "Ben");
  ana.pics = ben.pics = out0;
  ana.real = ben.real = true;
  ana.start();
  ana.app->newSong("");
  ana.settle(0.3);
  std::string err;
  {
    song::Song* s = ana.S();
    fm::Value v;
    fm::json::read(R"({"name":"Tide","bpm":120,"tracks":[
      {"id":"tbass","name":"Bass","kind":"inst","vol":0.8,"inst":{"type":"keys","preset":"keys"},"sends":{"tverb":0.4},"clips":[{"id":"c1","name":"Line","start":0,"len":8,"notes":[{"p":40,"s":0,"l":1,"v":0.8},{"p":43,"s":2,"l":1,"v":0.6,"ch":0.5}]}]},
      {"id":"tgtr","name":"Guitar","kind":"audio","vol":0.5,"clips":[]},
      {"id":"tverb","name":"Hall","kind":"return","vol":1,"clips":[]}],"sections":[{"id":"s1","name":"Verse","start":0,"len":8}]})", v, err);
    s->restate(v);
    const auto a = tone(220, 96000);
    s->addAudioClip(s->trackIndex("tgtr"), s->addAudio(a, a, 48000, err), 0, "Riff");
    ana.A()->edited(true);
    check(s->tracks.size() == 3 && s->save(ana.songs + "/Tide.421", err), "a song with notes, a recording and a return " + err);
    s->name = "Tide";
  }
  ana.T()->start(ana.drop);
  ana.done();
  const std::string box = ana.drop + "/Tide Together", mine = box + "/Tide from Ana.als", sounds = box + "/Sounds and Notes/Ana/";
  auto there = [&](const std::string& p) { std::error_code ec; return fs::exists(u8(p), ec); };
  check(ana.T()->on() && ana.T()->others() && there(mine) && there(box + "/Tide from Ana.dawproject"), "Send also writes a Live Set and a DAWproject");
  check(there(sounds + "01 Bass.wav") && there(sounds + "02 Guitar.wav") && there(sounds + "03 Hall.wav") && there(sounds + "01 Bass.mid") && there(sounds + "Song.mid") && there(sounds + "Tempo.txt"), "and Sounds and Notes");
  {
    files::Pcm p;
    imports::Project q;
    float peak = 0;
    if (files::readAudio(sounds + "02 Guitar.wav", p, err)) for (float v : p.L) peak = std::max(peak, std::fabs(v));
    check(std::fabs(peak - 0.4f * 0.5f) < 0.01, "a WAV has the track's level (" + std::to_string(peak) + ")");
    std::string names;
    int missing = 0;
    if (imports::readForeign(mine, q, err)) for (auto& t : q.tracks) { names += t.name + "|"; for (auto& c : t.clips) missing += !c.midi && c.file.empty(); }
    check(names == "Bass|Bass notes|Guitar|Hall|" && !missing, "the set has every track, with sounds that are there: " + names);
    imports::Project d;
    if (imports::readForeign(box + "/Tide from Ana.dawproject", d, err)) { int n = 0; for (auto& t : d.tracks) n += t.parent >= 0 && d.tracks[(size_t)t.parent].name == "Finished sound"; check(n == 3, "the DAWproject has the same finished sounds"); }
    std::error_code ec;
    fs::remove_all(u8(d.temp), ec);
  }
  check(ana.T()->offers().empty() && ana.T()->sets().empty() && ana.T()->sign() == Sign::InPlace, "its own files are no news");
  if (!rest::findSheet("together")) ana.app->frame().cmds.run("together.open");
  ana.shot("o1-other-programs");
  check(ana.named("What they get…") != nullptr && !ana.T()->leftOut().empty(), "the window says what other programs do not get");
  {
    const std::string a = slurp(u8(mine));
    const auto t = fs::last_write_time(u8(mine));
    const int n = ana.renders;
    ana.send();
    check(slurp(u8(mine)) == a && fs::last_write_time(u8(mine)) == t && ana.renders == n, "Send again: nothing is written or rendered again");
  }

  // ---- Cem works in Live and saves his own set into the folder
  LiveSet cem;
  check(cem.read(mine), "Cem opens the set");
  check(cem.set("fortuan:tbass:notes", "<KeyTracks>", "MidiKey", "45") && cem.set("fortuan:tgtr", "<Volume>", "Manual", "0.25") && cem.copyTrack("fortuan:tbass:notes", "Lead"), "a note, a level, a track of his own");
  cem.save(box + "/Live Project/Mix 3.als");
  ana.look();
  auto offer = [&](Desk& d, const std::string& name) -> const together::Offer* { for (auto& o : d.T()->offers()) if ((o.name.empty() ? d.T()->partName(o.part) : o.name) == name) return &o; return nullptr; };
  auto list = [&](Desk& d) { std::string s; for (auto& o : d.T()->offers()) s += d.T()->who(o) + " " + (o.name.empty() ? d.T()->partName(o.part) : o.name) + ": " + d.T()->words(o) + "|"; return s; };
  check(ana.T()->offers().size() == 3 && offer(ana, "Bass") && offer(ana, "Bass")->say == "notes" && offer(ana, "Guitar") && offer(ana, "Guitar")->say == "mix" && offer(ana, "Lead") && offer(ana, "Lead")->fresh, "what he did is offered: " + list(ana));
  check(ana.T()->sets().size() == 1 && ana.T()->sets()[0].name == "Live Set “Mix 3”" && ana.T()->sign() == Sign::New, "the set is somebody: " + ana.T()->signText());
  ana.settle(0.3);
  ana.shot("o2-live-set");
  check(ana.named("Open Set") != nullptr, "it can be opened as a song");
  ana.T()->nameSet(ana.T()->sets()[0].file, "Cem");
  ana.done();
  check(!ana.T()->offers().empty() && ana.T()->who(ana.T()->offers()[0]) == "Cem", "and gets a name");

  // Take it: the notes, never the instrument
  {
    const fm::Value inst = ana.S()->trackValue(ana.track("Bass")).get("inst");
    if (auto* o = offer(ana, "Bass")) ana.T()->takeOffer(*o);
    ana.done();
    const auto N = song::Song::notesFrom(ana.S()->trackValue(ana.track("Bass")).get("clips").at(0).get("notes"));
    int p45 = 0, chance = 0;
    for (auto& n : N) { p45 += n.p == 45; chance += n.raw.get("ch").num() == 0.5; }
    check(N.size() == 2 && p45 == 1 && ana.S()->trackValue(ana.track("Bass")).get("inst").sameNode(inst) && ana.vol("Bass") == 0.8, "Bass has his note, and its own instrument and level");
    check(chance == 1 && ana.versions("before") == 1, "the other note keeps its chance; Time Machine has the song as it was");
    check(!offer(ana, "Bass") && ana.T()->offers().size() == 2, "that offer is done: " + list(ana));
    ana.S()->undo();
    ana.A()->edited(true);
    const auto M = song::Song::notesFrom(ana.S()->trackValue(ana.track("Bass")).get("clips").at(0).get("notes"));
    check(std::none_of(M.begin(), M.end(), [](auto& n) { return n.p == 45; }), "Undo takes it back");
    ana.S()->redo();
    ana.A()->edited(true);
  }
  if (auto* o = offer(ana, "Guitar")) ana.T()->takeOffer(*o);
  ana.done();
  check(std::fabs(ana.vol("Guitar") - 0.25) < 1e-3 && ana.S()->tracks[(size_t)ana.track("Guitar")].clips.size() == 1 && ana.S()->audio.size() == 1, "the level alone: the recording is not taken twice");
  if (auto* o = offer(ana, "Lead")) ana.T()->takeOffer(*o);
  ana.done();
  check(ana.track("Lead") >= 0 && ana.S()->tracks[(size_t)ana.track("Lead")].clips.size() == 1 && ana.S()->tracks.back().kind == "return", "the new track comes in whole, before the returns");
  check(ana.T()->offers().empty(), "nothing is left: " + list(ana));
  ana.look();
  check(ana.T()->offers().empty() && ana.T()->unsent().size() == 3, "nor after another look; three tracks are Ana's changes now");
  ana.send();
  ana.look();
  check(ana.T()->offers().empty() && ana.T()->sign() == Sign::InPlace, "nor after Send: " + list(ana));

  // ---- he saves again: only what is new since then
  check(cem.set("fortuan:tbass:notes", "<KeyTracks>", "MidiKey", "47"), "another note");
  cem.save(box + "/Live Project/Mix 3.als");
  ana.look();
  check(ana.T()->offers().size() == 1 && offer(ana, "Bass"), "his next save offers only what he did since: " + list(ana));
  {
    const auto v = tone(300, 48000);
    song::writeSound(box + "/Live Project/Mix 3 Bass notes.wav", v, v, 48000);
    cem.xml += "\n";
    cem.save(box + "/Live Project/Mix 3.als");
    ana.look();
    const auto* o = offer(ana, "Bass");
    check(o && !o->wav.empty(), "tracks he exported beside the set can be listened to");
    if (o) ana.T()->listen(*o);
    ana.done();
    check(ana.S()->listenTo && ana.S()->listenTo->track == ana.id("Bass"), "Listen plays it in place of Bass");
    ana.T()->stopListening();
  }
  if (auto* o = offer(ana, "Bass")) ana.T()->leaveOffer(*o);
  ana.done();
  ana.look();
  check(ana.T()->offers().empty(), "Leave it: not asked again");

  // ---- he saves over the set Fortuan wrote: that one is his now
  LiveSet over;
  over.read(mine);
  over.set("", "<Tempo>", "Manual", "126");
  over.save(mine);
  const std::string his = slurp(u8(mine));
  ana.look();
  check(offer(ana, "Song") && ana.T()->offers().size() == 1, "a tempo is an offer on Song: " + list(ana));
  ana.setVol("Bass", 0.6);
  ana.send();
  check(slurp(u8(mine)) == his && there(box + "/Tide from Ana 2.als"), "Send never writes over it: the next one is called 2");
  if (auto* o = offer(ana, "Song")) ana.T()->takeOffer(*o);
  ana.done();
  check(std::fabs(ana.S()->bpm - 126) < 1e-6 && ana.track("Bass") >= 0, "Song takes the tempo and nothing else");
  ana.send();
  check(slurp(u8(mine)) == his && !there(box + "/Tide from Ana 3.als"), "and its own set is written again");

  // ---- a set made by hand, without a word about the song: tracks are found by their names, a broken one is left alone
  alsfix::writeTone(u8(box + "/tone.wav"), 1);
  LiveSet hand;
  hand.xml = alsfix::theSet("tone.wav");
  for (size_t at; (at = hand.xml.find("\"Keys\"")) != std::string::npos;) hand.xml.replace(at, 6, "\"Bass\"");
  hand.save(box + "/By Hand.als");
  std::ofstream(u8(box + "/Half.als"), std::ios::binary) << "\x1f\x8b\x08 half";
  ana.look();
  check(offer(ana, "Bass") && offer(ana, "Bass")->say.find("notes") != std::string::npos && ana.T()->sets().size() == 3, "found by name: " + list(ana));
  ana.shot("o3-by-hand");

  // ---- two people: Ben sees them too, but only for tracks he has
  ana.send();
  ana.stop();
  sync(ana, ben);
  ben.start();
  ben.T()->join(ben.drop);
  ben.done();
  check(ben.T()->on() && !offer(ben, "Bass") && ben.T()->offers().size() == 1, "Ana has Bass, so its offer is hers. A track only that set has is offered to both: " + list(ben));
  check(ben.T()->sets().size() == 3, "Ben sees whose sets lie there, and that Ana's are Fortuan's");
  ben.T()->setOthers(false);
  ben.done();
  check(ben.T()->sets().empty() && ben.T()->offers().empty(), "Other programs off: they are not looked at");
  ben.send();
  check(!there(ben.drop + "/Tide Together/Tide from Ben.als"), "and nothing is written");
  // idle: no frame, no job
  if (ui::View* w = rest::findSheet("together")) static_cast<rest::Sheet*>(w)->close();
  ben.T()->setOthers(true);
  ben.done();
  ben.settle(12);
  ben.host.frames = 0;
  int jobs = 0;
  for (int i = 0; i < 60; ++i) { ben.settle(0.5); jobs += ben.T()->runs(); }
  check(jobs == 0 && !ben.app->needsFrame(ben.now + 0.1), "idle: no job, no frame");
  ben.stop();
}

#ifdef FN_WITH_ENGINE
void theEngine(const std::string& out) {
  std::printf("---- a finished sound from 421Thalamus\n");
  song::useThalamus();
  Desk d(out + "/engine", "Ana");
  d.fake = false;
  d.start();
  d.app->newSong("");
  d.settle(0.3);
  std::string err;
  const auto a = tone(220, 96000);
  d.S()->addAudioTrack((int)d.S()->tracks.size() - 1, "Bass", d.S()->addAudio(a, a, 48000, err), 0, "Bass take", "Add track");
  d.S()->setTrackValue(d.track("Bass"), "vol", 0.1, false);  // before the fader: it doesn't count
  d.A()->edited(true);
  check(d.S()->save(d.songs + "/Tide.421", err), "saved " + err);
  d.T()->start(d.drop);
  for (int i = 0; i < 600 && !(d.T()->on() && !d.T()->busy() && d.T()->sign() == Sign::InPlace); ++i) { d.T()->finish(); d.settle(0.05); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
  const auto& R = d.T()->state()->recs;
  auto r = R.find(d.id("Bass"));
  check(r != R.end() && !r->second.part.sound.empty() && r->second.part.soundOf == r->second.part.piece, "Bass has a finished sound");
  if (r == R.end() || r->second.part.sound.empty()) return;
  std::string bytes;
  together::Share sh(d.T()->folder());
  check((bool)sh.get(r->second.part.sound, bytes) && bytes.substr(0, 4) == "fLaC", "a FLAC file in the folder");
  song::Audio au;
  au.enc = "flac";
  std::vector<float> L, Q;
  double sr = 0, peak = 0;
  check(song::decodeSound(bytes, au, L, Q, sr, err), "that can be read " + err);
  for (float x : L) peak = std::max(peak, (double)std::fabs(x));
  // the song with it in place of its devices is as loud as with them: fader, pan and Width go on working on it
  auto level = [&](double& l, double& r) {
    song::Engine::BounceJob b;
    b.rate = 48000;
    b.scene = d.S()->sceneJson(48000, d.S()->audioDir());
    b.autoList = d.S()->autoListJson({});
    b.out = d.out + "/mix.wav";
    b.from = 0;
    b.to = 4;
    b.tail = 0;
    bool over = false, ok = false;
    d.A()->engine().bounce(b, d.out + "/work", [&](bool o, std::string) { over = true; ok = o; });
    for (int i = 0; i < 600 && !over; ++i) { d.A()->engine().poll(); d.settle(0.03); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    files::Pcm p;
    if (!ok || !files::readAudio(b.out, p, err)) return false;
    l = r = 0;
    for (size_t i = 0; i < p.L.size(); ++i) { l += p.L[i] * p.L[i]; r += p.R.empty() ? 0 : p.R[i] * p.R[i]; }
    return true;
  };
  fs::create_directories(u8(d.out + "/work"));
  d.S()->editTracks({d.track("Bass")}, "Track", [](fm::Value& t) {
    t = fm::objWith(fm::objWith(fm::objWith(t, fm::key("pan"), fm::Value::num(-0.6)), fm::key("vol"), fm::Value::num(0.5)), fm::key("width"), fm::Value::num(150));
  });
  d.A()->edited(true);
  double l0 = 0, r0 = 0, l1 = 0, r1 = 0;
  const bool a0 = level(l0, r0);
  d.T()->playFinished(d.id("Bass"), true);
  d.done();
  check(d.T()->finishedOf(d.id("Bass")), "Bass plays its finished sound");
  const bool a1 = level(l1, r1);
  auto db = [](double a, double b) { return 10 * std::log10(std::max(a, 1e-12) / std::max(b, 1e-12)); };
  check(a0 && a1 && l0 > 1 && std::fabs(db(l1, l0)) < 0.1 && std::fabs(db(r1, r0)) < 0.1, "as loud as its devices, left and right (" + std::to_string(db(l1, l0)) + ", " + std::to_string(db(r1, r0)) + " dB)");
  check(L.size() > 90000 && peak > 0.2 && peak < 0.7, "as loud as before the fader (" + std::to_string(peak) + ", " + std::to_string(L.size()) + " samples)");
  // what other programs get: level and pan worked in afterwards are the engine's, a return is what is sent to it and nothing else
  d.app->newSong("");
  d.settle(0.3);
  {
    fm::Value v;
    fm::json::read(R"({"bpm":120,"tracks":[
      {"id":"a","kind":"audio","name":"Left","vol":0.5,"pan":-0.6,"sends":{"r":0.5},"clips":[]},
      {"id":"q","kind":"audio","name":"Other","vol":0.6,"pan":0.4,"clips":[]},
      {"id":"p","kind":"audio","name":"Wide","vol":0.7,"pan":-0.6,"clips":[]},
      {"id":"r","kind":"return","name":"Hall","vol":0.8,"pan":0.3,"clips":[]}]})", v, err);
    d.S()->restate(v);
    const auto x = tone(220, 96000), y = tone(330, 96000);
    const std::string b1 = d.S()->addAudio(x, y, 48000, err), b2 = d.S()->addAudio(y, y, 48000, err);
    d.S()->addAudioClip(0, b1, 0, "x");
    d.S()->addAudioClip(1, b2, 0, "y");
    d.S()->addAudioClip(2, b1, 0, "z");
    d.A()->edited(true);
  }
  using Levels = std::map<std::string, std::pair<double, double>>;
  auto rendered = [&](const files::FileServices::TrackRender& how) {
    Levels r;
    bool over = false;
    d.app->fileServices().renderTracks(how, [&](const std::vector<files::Exporter::Stem>& f) {
      over = true;
      for (auto& s : f) {
        files::Pcm p;
        std::string e;
        if (!files::readAudio(s.file, p, e)) continue;
        double l = 0, q = 0;
        for (size_t i = 0; i < p.L.size(); ++i) { l += p.L[i] * p.L[i]; q += p.R.empty() ? p.L[i] * p.L[i] : p.R[i] * p.R[i]; }
        r[s.track] = {l, q};
      }
    });
    for (int i = 0; i < 1500 && !over; ++i) { d.settle(0.03); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    return r;
  };
  files::FileServices::TrackRender after, before, back;
  after.only = {"p", "q"};
  before = after;
  before.only.push_back("a");
  before.preFader = before.level = true;
  back.preFader = back.level = true;
  back.returns = {"r"};
  Levels A = rendered(after), B = rendered(before), C = rendered(back);
  check(A.size() == 2 && B.size() == 3 && C.size() == 1, "tracks and a return are rendered");
  for (const char* t : {"p", "q"}) {
    const double l = db(A[t].first, B[t].first) + 6, r = db(A[t].second, B[t].second) + 6;  // (the scene's Master keeps 6 dB of headroom)
    check(std::fabs(l) < 0.01 && std::fabs(r) < 0.01, std::string("level and pan of ") + t + " are the engine's (" + std::to_string(l) + ", " + std::to_string(r) + " dB off)");
  }
  // Hall: Left at 0.5 * 0.8, then its own pan of 0.3 (its left is carried over a little)
  const double turned = db(C["r"].first, B["a"].first) - 20 * std::log10(0.5 * 0.8 * std::cos(0.3 * 3.14159265 / 2));
  check(std::fabs(turned) < 0.05, "a return is what is sent to it, with its level and pan (" + std::to_string(turned) + " dB off)");
}
#endif
}  // namespace

int main(int argc, char** argv) {
  std::string out = "together-out";
  std::string only;
  int rounds = 1000, seeds = 6;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::string(argv[i]) == "--out") out = argv[i + 1];
    if (std::string(argv[i]) == "--rounds") rounds = std::atoi(argv[i + 1]);
    if (std::string(argv[i]) == "--only") only = argv[i + 1];
    if (std::string(argv[i]) == "--seeds") seeds = std::atoi(argv[i + 1]);
  }
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  out = str(fs::absolute(u8(out)));
  fs::remove_all(u8(out));
  fs::create_directories(u8(out));
  if (only != "offers" && only != "others") {
  rules::ruleTests(out);
  rules::offerTests(out);
  for (int how = 0; how < 3; ++how) for (int i = 1; i <= seeds; ++i) rules::fuzz(out, rounds, (unsigned)i, how);
  }
  if (only == "rules") { std::printf("%d failed\n", rules::gFails); return rules::gFails ? 1 : 0; }
  if (only.empty()) theApp(out);
  if (only.empty() || only == "offers") theOffers(out);
  if (only.empty() || only == "others") theOthers(out);
#ifdef FN_WITH_ENGINE
  theEngine(out);
#endif
  if (!rules::gFails) {  // the pictures stay
    std::vector<fs::path> dirs;
    for (auto& e : fs::directory_iterator(u8(out))) if (e.is_directory()) dirs.push_back(e.path());
    std::error_code ec;
    for (auto& d : dirs) fs::remove_all(d, ec);
  }
  std::printf("%d failed\n", rules::gFails);
  return rules::gFails ? 1 : 0;
}
