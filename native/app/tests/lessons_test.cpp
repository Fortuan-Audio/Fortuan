// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Tutorials and the ? menu (lessons/). Parts, so that they can run side by side (--only a,b; none = all):
//   words    the texts, the commands, the ? menu, the Tutorials window, pointing
//   course   the first four by hand and with "Do it for me", the arrows, the list of steps, progress, keep or take away at the end
//   flow     inside a step it goes on by itself, at the end of one it waits for the arrow; the pictures move and rest
//   pics     every picture at five moments, on a sheet
//   help     round 1: the ways of explaining, "Still lost", "Try alone"
//   alone0 .. alone5   "Show me" then "Do it for me" on every step of every tutorial in one of six songs: shown and put back,
//            done, as one undo step
//   mouse    real presses where the ring and the green places are: they do the step
//   look     the hand as the user sees it, with pictures of every step
//   fortuan_native_lessons_test --out DIR [--only look]      (exit 0 = every check passed)
//   --engine (FN_ENGINE builds): "Do it for me" on every step in real time, with the levels 421Thalamus measures
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>
#include <thread>

#include "ai/ai.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "files/files.h"
#include "keyboard/key_piano.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "lessons/habits.h"
#include "lessons/find.h"
#include "lessons/guide.h"
#include "lessons/help_ways.h"
#include "lessons/lessons.h"
#include "lessons/path.h"
#include "lessons/report.h"
#include "lessons/pics.h"
#include "lessons/runner.h"
#include "mixer/mixer.h"
#include "pianoroll/piano_roll.h"
#include "pf421.h"
#include "platform/fontmgr.h"
#include "song/engine.h"
#include "song/song.h"

namespace fs = std::filesystem;
using namespace fn;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  void saveFileDialog(const std::string& suggested, std::function<void(std::string)> done) override { done(dir + "/" + fs::path(suggested).filename().string()); }
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

std::unique_ptr<song::Song> songOf(const std::string& j) {
  fm::Value v;
  std::string err;
  fm::json::read(j, v, err, fm::pf::fileJson());
  auto s = std::make_unique<song::Song>();
  s->openValue(v, "Lesson test");
  return s;
}
std::unique_ptr<song::Song> lessonSong() {
  std::string notes;
  for (int b = 0; b < 4; ++b) notes += std::string(notes.empty() ? "" : ",") + "{\"p\":33,\"s\":" + std::to_string(b) + ",\"l\":0.5,\"v\":1}";
  const std::string j = R"({"bpm":128,"tracks":[
    {"id":"tk","name":"Kick","kind":"inst","vol":0.8,"inst":{"preset":"drums","cutoff":8000,"d":0.3},"fx":[],
     "clips":[{"id":"ck","name":"Kick","start":0,"len":4,"notes":[{"p":36,"s":0,"l":0.25,"v":1},{"p":36,"s":1,"l":0.25,"v":1}]}]},
    {"id":"tb","name":"Bass","kind":"inst","vol":0.8,"inst":{"preset":"bass","cutoff":800,"d":0.4},"fx":[],
     "clips":[{"id":"cb","name":"Bass","start":0,"len":4,"notes":[)" + notes + R"(]}]}],
    "sections":[{"name":"Intro","start":0,"len":16},{"name":"Build","start":16,"len":16},{"name":"Drop","start":32,"len":32}]})";
  return songOf(j);
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "lessons-out", only, tut, theme;
  int W = 1440, H = 900;
  bool real = false;
  for (int i = 1; i < argc; ++i) {
    if (std::string(argv[i]) == "--out" && i + 1 < argc) out = argv[++i];
    else if (std::string(argv[i]) == "--only" && i + 1 < argc) only = std::string(",") + argv[++i] + ",";
    else if (std::string(argv[i]) == "--theme" && i + 1 < argc) theme = argv[++i];
    else if (std::string(argv[i]) == "--size" && i + 2 < argc) { W = std::atoi(argv[++i]); H = std::atoi(argv[++i]); }
    else if (std::string(argv[i]) == "--tut" && i + 1 < argc) tut = std::string(",") + argv[++i] + ",";  // mouse and look: only these
    else if (std::string(argv[i]) == "--engine") real = true;
  }
  auto part = [&](const std::string& n) { return only.empty() || only.find("," + n + ",") != std::string::npos; };
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  fs::remove_all(out);
  fs::create_directories(out + "/state");
  out = fs::absolute(out).string();
  const auto t0 = std::chrono::steady_clock::now();

#ifdef FN_ENGINE
  if (real) song::useThalamus(argv[0]);
#else
  real = false;
#endif
  TestHost host;
  host.dir = out + "/state";
  auto app = std::make_unique<AppCore>(host, 0, false);
  if (!theme.empty()) app->frame().prefs.set("look.theme", frame::Json(theme));
  auto surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
  double now = 0;
  auto frame = [&](double dt = 1 / 60.0) {
    now += dt;
    if (real) std::this_thread::sleep_until(t0 + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(now)));
    if (auto* a = app->arrangement()) a->engine().poll();  // as the window does when the engine answers (engineReady)
    if (!app->needsFrame(now)) return;
    app->draw(surf->getCanvas(), W, H, 1, now);
    app->frameDone({2.0, -1, dt * 1000});
  };
  auto settle = [&](double s = 0.3) { for (double t = 0; t < s; t += 1 / 60.0) frame(); };
  auto shot = [&](const std::string& name) {
    app->draw(surf->getCanvas(), W, H, 1, now, true);
    SkPixmap pm;
    if (!surf->peekPixels(&pm)) return;
    SkFILEWStream f((out + "/" + name + ".png").c_str());
    SkPngEncoder::Encode(&f, pm, {});
  };
  auto press = [&](SkPoint p, int clicks = 1, int button = 0, unsigned mods = 0) {
    app->pointer({PointerEvent::Move, p.x(), p.y()});
    for (int k = 1; k <= clicks; ++k) {
      PointerEvent e{PointerEvent::Down, p.x(), p.y()};
      e.button = button;
      e.clicks = k;
      e.mods = mods;
      app->pointer(e);
      frame();
      e.kind = PointerEvent::Up;
      app->pointer(e);
      frame();
    }
  };
  auto drag = [&](SkPoint a, SkPoint by, int button = 0) {
    app->pointer({PointerEvent::Move, a.x(), a.y()});
    PointerEvent e{PointerEvent::Down, a.x(), a.y()};
    e.clicks = 1;
    e.button = button;
    app->pointer(e);
    frame();
    for (int k = 1; k <= 10; ++k) { app->pointer({PointerEvent::Move, a.x() + by.x() * k / 10, a.y() + by.y() * k / 10}); frame(); }
    e.kind = PointerEvent::Up;
    e.x = a.x() + by.x();
    e.y = a.y() + by.y();
    app->pointer(e);
    frame();
  };
  auto type = [&](const std::string& t) { for (char c : t) { TextEvent e; e.utf8 = std::string(1, c); app->text(e); } };
  std::function<ui::View*(ui::View*, const std::string&)> find = [&](ui::View* v, const std::string& n) -> ui::View* {
    if (!v || v->hidden()) return nullptr;
    if (v->describe() == n && !v->asLabel()) return v;
    for (auto& k : v->children()) if (ui::View* g = find(k.get(), n)) return g;
    return nullptr;
  };
  auto layer = [&](const char* id) -> ui::View* { for (ui::View* l : app->ui().layers()) if (l->winId == id) return l; return nullptr; };
  auto centre = [](const SkRect& r) { return SkPoint{r.centerX(), r.centerY()}; };
  auto button = [&](const std::string& n) { ui::View* v = find(layer("tutorial"), n); if (!v) return false; press(centre(v->winRect())); settle(.1); return true; };
  // what the master would show: every heard track, 3 dB hot
  auto hear = [&] {
    ui::ArrangeScreen* A = app->arrangement();
    double sum = 0;
    bool solo = false;
    for (auto& T : A->song()->tracks) solo = solo || T.solo;
    for (auto& T : A->song()->tracks) if (!T.mute && (!solo || T.solo) && !T.clips.empty()) sum += T.vol;
    if (!real && A->playing()) lessons::notePeak(20 * std::log10(std::max(1e-5, sum * 1.4)));
  };
  auto text = [&] { return fm::json::toText(app->arrangement()->song()->store().root()); };
  auto clean = [&](std::unique_ptr<song::Song> s) {  // the next song, with nothing left open or on from the one before
    ui::ArrangeScreen* A = app->arrangement();
    lessons::end();
    if (app->fileServices().recording()) app->fileServices().toggleRecord();
    A->stop();
    A->pianoRoll()->close();
    if (!A->mixer()->hidden()) A->toggleMixer();
    A->setAutoRec(ui::ArrangeScreen::AutoRec::Off);
    app->frame().prefs.set("midi.countIn", frame::Json(false));
    app->frame().prefs.set("export.stems", frame::Json(false));
    app->frame().prefs.set("export.preset", frame::Json("custom"));
    if (app->noSong()) app->frame().cmds.run("project.new");
    A->openSong(std::move(s));
    app->showArrangement(true);
    settle(.3);
  };
  lessons::Runner* R = lessons::runner();
  lessons::goesOn = false;  // the parts below look at every action; "flow" is about going on

  // "Show me" then "Do it for me" on every step, whatever the song holds: it adds the track, notes, pump or loop a step needs
  const std::string piano = R"({"id":"tp","name":"Grand","kind":"inst","vol":0.8,"inst":{"preset":"pno"},"fx":[],
     "clips":[{"id":"cp","name":"Grand","start":0,"len":16,"notes":[{"p":60,"s":0,"l":1,"v":1}]}]})";
  const std::string vst = R"({"id":"tv","name":"Bass","kind":"inst","vol":1,"inst":{"preset":"pno"},"fx":[],"clips":[]})";
  const std::string audio = R"({"id":"ta","name":"Bass take","kind":"audio","vol":0.5,"fx":[],"clips":[]})";
  const std::string muted = R"({"id":"tk","name":"Kick","kind":"inst","vol":0.1,"mute":true,"inst":{"preset":"kick"},"fx":[],"clips":[]})";
  const std::string acid = R"({"id":"tb","name":"Bass","kind":"inst","vol":0.9,"inst":{"preset":"acid"},"fx":[{"id":"f1","type":"side","on":false,"p":{"depth":10,"shape":90,"sync":"1/8"}}],
     "clips":[{"id":"cb","name":"Bass","start":4,"len":2,"off":0.5,"notes":[{"p":40,"s":1,"l":0.5,"v":1}]}]})";
  struct Case { const char* name; std::string json; };
  const std::vector<Case> cases = {
      {"no tracks", R"({"bpm":120,"tracks":[]})"},
      {"only a piano", R"({"bpm":120,"tracks":[)" + piano + "]}"},
      {"a Bass without Cutoff", R"({"bpm":90,"tracks":[)" + vst + "," + piano + "]}"},
      {"a recorded bass, a muted kick", R"({"bpm":174,"tracks":[)" + audio + "," + muted + "]}"},
      {"a short acid clip, a loop on", R"({"bpm":145,"loop":true,"loopRange":{"a":4,"b":12},"tracks":[)" + muted + "," + acid + "]}"},
      {"the lesson song", ""}};
  auto alone = [&](const Case& k, bool heard) {
    ui::ArrangeScreen* A = app->arrangement();
    for (const auto& les : lessons::all()) {
      clean(k.json.empty() ? lessonSong() : songOf(k.json));
      const std::string who = std::string(k.name) + " · " + les.id;
      if (!lessons::start(les.id)) { check(false, who + " starts"); continue; }
      settle(0.1);
      for (int i = 0; i < (int)les.steps.size(); ++i) {
        const std::string what = who + " step " + std::to_string(i + 1) + " (" + les.steps[i].check + ")";
        if (lessons::stepIndex() != i) { check(false, what + " is reached"); break; }
        auto steps = [&] { return A->song()->history().undoSteps().size(); };
        const bool was = lessons::stepOk();
        const lessons::Work* w = lessons::workOf(les.steps[i].check);
        if (!was && !heard) {
          const size_t n0 = steps();
          const bool shown = lessons::showMe();
          const size_t n1 = steps();
          const std::string s1 = text();
          settle(.35);
          if (!shown || lessons::stepOk() || n1 > n0 + 1) check(false, what + " is shown and put back" + (shown ? "" : ": not shown") + (lessons::stepOk() ? ": still done" : "") + (n1 > n0 + 1 ? ": " + std::to_string(n1 - n0) + " undo steps" : ""));
          if (s1 != text()) check(false, what + ": Show me leaves the song alone afterwards");
        }
        const size_t before = steps();
        const bool did = was || lessons::doIt();
        const std::string told = lessons::liveLine();
        for (double t = 0; t < (heard ? 25 : 14) && !lessons::stepOk(); t += 1 / 60.0) { frame(); hear(); }
        if (heard) settle(.3);
        const bool on = lessons::stepOk();
        if (heard && !on && did && les.steps[i].check == std::string("rv.take") && !app->fileServices().recording()) std::printf("     %s: this computer has no input to record\n", what.c_str());
        else check(did && on, what + (was ? " was done already" : " shown, then done for you") + (on ? "" : ": " + lessons::liveLine() + " | " + told));
        const size_t after = steps();
        if (after > before + (w && w->points ? 2 : 1)) check(false, what + " is one undo step (" + std::to_string(after - before) + ")");
        lessons::next();
        settle(.05);
      }
      check(lessons::atEnd(), who + " comes to its end");
      const size_t more = R->added().size();
      if (more) { lessons::keep(false); settle(.1); check(R->added().empty(), who + ": the " + std::to_string(more) + " added are taken away"); }
      lessons::end();
      settle(.05);
    }
  };

  if (real) {
    lessons::quick = true;
    settle(0.2);
    clean(lessonSong());
    settle(2);  // 421Thalamus starts
    alone(cases[0], true);
    alone(cases[1], true);
    std::printf("%d checks, %d failed\n", gChecks, gFails);
    return gFails ? 1 : 0;
  }
  auto& C = app->frame().cmds;
  settle(.2);
  ui::ArrangeScreen* A = app->arrangement();

  if (part("words")) {
    std::set<std::string> ids, checks;
    for (auto& l : lessons::all()) {
      bool ok = ids.insert(l.id).second && C.find(l.id) && std::string(l.title).size() <= 40 && l.minutes > 0;
      for (auto& st : l.steps) {
        const lessons::Work* w = lessons::workOf(st.check);
        ok = ok && w && w->place && lessons::hasPic(st.check) && std::string(st.title).size() <= 20 && std::string(st.body).size() <= 92;
        if (!(w && w->place) || !lessons::hasPic(st.check) || std::string(st.body).size() > 92 || std::string(st.title).size() > 20) std::printf("     %s: %zu %zu\n", st.check, std::string(st.title).size(), std::string(st.body).size());
      }
      int seen = 0;
      for (auto& p : l.parts) {
        const bool good = std::string(p.title).size() <= 22 && (ui::glyphNamed(p.icon).path || ui::glyphNamed(p.icon).body) && !p.acts.empty() && p.acts.size() <= 4 && p.from == seen && p.end == seen + (int)p.acts.size();
        if (!good) std::printf("     %s: %s\n", l.id, p.title);
        ok = ok && good;
        seen = p.end;
      }
      ok = ok && seen == (int)l.steps.size() && l.parts.size() >= 2 && l.parts.size() <= 5;
      check(ok, std::string(l.title) + ": its own id, few steps, short words, a place and a picture for every action");
    }
    check(lessons::all().size() == 21 && lessons::ordered().size() == 21, "twenty-one tutorials, each under a goal");
    clean(lessonSong());
    // ---- the search reads what is meant
    auto is = [](const char* typed, const char* text, bool loose = false) { return lessons::matches(lessons::readQuery(typed), text, loose); };
    check(is("how do I record my voice", "Record a vocal") && is("drums", "Your first beat") && is("echo", "Delay and reverb") && is("verb", "Reverb"), "filler words, plurals and other words for the same thing");
    check(!is("reverv", "Reverb") && is("reverb", "Reverb") && is("revreb", "Reverb", true) && is("reverv", "Reverb", true) && !is("granular", "Your first beat", true), "one wrong letter only when asked for");
    check(!is("", "Reverb") && !is("voice", "Dynamics"), "nothing typed finds nothing; another word for it counts only where a word begins");
    auto nearest = [](const char* typed, const char* title, const char* text) { return lessons::nearness(lessons::readQuery(typed), title, text); };
    check(nearest("can i stretch my sound to fit", "Stretch a clip", "Sound and notes get slower or faster.") > nearest("can i stretch my sound to fit", "Sound check", "") && nearest("granular freeze", "Stretch a clip", "") == 0,
          "when no text has every word, the nearest one comes first; nothing near stays nothing");
    check(lessons::safeWords("  Granular freeze me@mail.com /Users/x/song 0472123456 ") == "granular freeze" && lessons::safeWords("a@b.c") == "" && lessons::safeWords(std::string(300, 'a') + " pad") == "pad",
          "what may be sent: no addresses, paths or long numbers");
    // ---- the ? menu
    press(centre(A->helpButton()->winRect()));
    settle(.4);
    ui::View* m = layer("help.menu");
    check(m && find(m, "Point at things") && find(m, "Tutorials") && find(m, "Keys") && find(m, "What is new"), "the ? button opens its menu: search, two ways, Keys, What is new");
    shot("menu");
    type("reverb");
    settle(.3);
    shot("menu-search");
    check(m && find(m, "Effects: delay, reverb, EQ") && !find(m, "Point at things"), "typing finds a tutorial by its name");
    check(!find(layer("help.menu"), "Ask for tutorial") && !find(layer("help.menu"), "Ask for it"), "a search with a tutorial asks for nothing");
    app->key({true, false, Key::Enter});
    settle(.3);
    check(!layer("help.menu") && lessons::current() == "lm.effects", "Enter starts the first one found");
    lessons::end();
    press(centre(A->helpButton()->winRect()));
    settle(.3);
    type("granular freeze");
    settle(.3);
    m = layer("help.menu");
    check(m && find(m, "Ask for it") && find(m, "Always tell makers"), "nothing found: one press asks for it, or always");
    shot("menu-ask");
    if (ui::View* v = find(m, "Always tell makers")) press(centre(v->winRect()));
    settle(.3);
    check(app->frame().prefs.flag("general.sendSearches") && find(layer("help.menu"), "Always telling makers: stop"), "Always: the setting is on, with its way back");
    if (ui::View* v = find(layer("help.menu"), "Always telling makers: stop")) press(centre(v->winRect()));
    settle(.3);
    check(!app->frame().prefs.flag("general.sendSearches"), "and off again");
    app->key({true, false, Key::Escape});
    settle(.2);
    press(centre(A->helpButton()->winRect()));
    settle(.3);
    app->key({true, false, Key::Escape});
    settle(.2);
    check(!layer("help.menu"), "Escape closes the menu");
    press(centre(A->helpButton()->winRect()));
    settle(.3);
    if (ui::View* v = find(layer("help.menu"), "Tutorials")) press(centre(v->winRect()));
    settle(.4);
    ui::View* L = layer("help.lessons");
    check(L && find(L, "Your first beat") && find(L, "Mixing a drop"), "Tutorials opens the list");
    shot("list");
    if (ui::View* v = find(L, "Your first beat")) press(centre(v->winRect()));
    settle(.3);
    check(lessons::current() == "lm.firstBeat" && !layer("help.lessons"), "a click starts one");
    lessons::end();
    // ---- pointing: the app works, a card at the pointer
    press(centre(A->helpButton()->winRect()));
    settle(.3);
    if (ui::View* v = find(layer("help.menu"), "Point at things")) press(centre(v->winRect()));
    settle(.3);
    check(A->tutorial() != nullptr, "Point at things is on");
    const SkPoint tp = centre(A->findControl("transport.tempo")->view->winRect());
    app->pointer({PointerEvent::Move, tp.x(), tp.y()});
    settle(.3);
    shot("point-tempo");
    const bool loop0 = A->song()->loopOn;
    press(centre(A->findControl("transport.loop")->view->winRect()));
    settle(.3);
    shot("point-loop");
    check(A->song()->loopOn != loop0 && A->tutorial(), "the app works while pointing: a click on Loop changes it");
    const SkRect mu = A->headers()->buttonRect(0, 0), hw = A->headers()->winRect();
    app->pointer({PointerEvent::Move, hw.left() + mu.centerX(), hw.top() + mu.centerY()});
    settle(.3);
    check(find(A->tutorial(), "Mute"), "the card says Mute on a track's button");
    shot("point-mute");
    app->key({true, false, Key::Escape});
    settle(.2);
    check(!A->tutorial(), "Escape ends it");
  }

  if (part("course")) {
    lessons::quick = true;
    clean(lessonSong());
    song::Song* S = A->song();
    auto doStep = [&](const std::string& what, std::function<void()> byHand = nullptr) {
      const int i = lessons::stepIndex();
      if (byHand) byHand(); else lessons::doIt();
      settle(0.25);
      check(lessons::stepOk() && lessons::stepIndex() == i, lessons::current() + " step " + std::to_string(i + 1) + ": " + what + " (" + lessons::liveLine() + ")");
      const lessons::LessonDef& l = *lessons::find(lessons::current());
      if (i + 1 == (int)l.steps.size()) check(button("Finish") && lessons::atEnd(), "Finish ends it");
      else if (l.partAt(i + 1) == l.partAt(i)) lessons::next();
      else check(button("Next step") && lessons::stepIndex() == i + 1, "it waits, and the arrow goes on");
    };
    // ---- a rolling bass
    check(lessons::start("lm.rollingBass"), "A rolling bass starts");
    settle(0.3);
    check(!lessons::stepOk() && lessons::liveLine().find("128") != std::string::npos, "tempo step waits (" + lessons::liveLine() + ")");
    doStep("tempo set to 145 for you");
    check(std::fabs(S->bpm - 145) < 1e-6, "the song plays at 145 bpm");
    doStep("Play");
    check(A->playing(), "the transport plays");
    doStep("the three 16ths after each kick");
    {
      int off = 0, on = 0;
      for (auto& n : S->clipNotes("cb")) { const double x = n.s * 4; const long k = std::lround(x); if (std::fabs(x - k) < .12) (k % 4 ? off : on)++; }
      check(off == 12 && on == 0, "the Bass clip rolls: 12 offbeat 16ths, none on the kick (" + std::to_string(off) + "/" + std::to_string(on) + ")");
    }
    doStep("Decay under a 16th");
    doStep("Cutoff moved by hand", [&] {
      S->editTrack(1, "Cutoff", [](fm::Value& t) { t = fm::objWith(t, fm::key("inst"), fm::objWith(t.get("inst"), fm::key("cutoff"), fm::Value::num(1800))); return true; });
      A->edited(true);
    });
    check(lessons::progress("lm.rollingBass") == 5, "it is saved as done");
    check(!find(layer("tutorial"), "Keep"), "nothing was added: no question");
    check(button("Next: Sidechain kick and bass") && lessons::current() == "lm.sidechain", "the end offers the next one");
    // ---- sidechain
    settle(0.3);
    check(lessons::stepIndex() == 0 && lessons::stepOk(), "Press Play is already done (it plays)");
    lessons::next();
    check(lessons::stepIndex() == 1, "the next action");
    doStep("a Sidechain device on the Bass");
    check(!S->tracks[1].fx.empty() && S->tracks[1].fx.back().type == "side", "the Bass has a Sidechain device");
    doStep("Depth 70 %");
    doStep("release near a 16th");
    auto flip = [&] { S->setFxOn(1, (int)S->tracks[1].fx.size() - 1, !S->tracks[1].fx.back().on); A->edited(true); settle(0.2); lessons::tick(); };
    doStep("pump off and on again", [&] { flip(); flip(); });
    // ---- filter build
    A->stop();
    settle(0.2);
    lessons::start("lm.filterBuild");
    settle(0.2);
    doStep("loop the Build");
    check(S->loopOn && S->loopA == 16 && S->loopB == 32, "the loop is the Build (bar 5 to 8)");
    doStep("Cutoff under 200 Hz");
    doStep("automation write on");
    doStep("Play");
    doStep("sweep written across the Build", [&] {
      std::vector<song::Pt> pts;
      for (int q = 0; q <= 4; ++q) { song::Pt p; p.b = 16 + q * 4; p.v = 0.1 + q * 0.2; pts.push_back(p); }
      S->setPoints(1, "p:t:tb:cutoff", "", pts, false);
      A->autoChanged();
    });
    doStep("write off, the line plays");
    // ---- mixing a drop
    lessons::start("lm.mixDrop");
    settle(0.2);
    doStep("loop the Drop and play");
    check(S->loopA == 32 && A->playing(), "the Drop loops and plays");
    doStep("solo the kick");
    check(S->tracks[0].solo && !S->tracks[1].solo, "only the kick is soloed");
    doStep("kick peak near -6 dBFS", [&] { for (int k = 0; k < 5; ++k) { lessons::notePeak(-6.2); settle(.3); } });
    doStep("unsolo");
    settle(3.2);  // the peak readings of the soloed kick age out
    doStep("bass 2 dB under the kick, master under -1", [&] {
      S->setTrackNum(1, "vol", 0.5);
      A->edited(false);
      for (int k = 0; k < 5; ++k) lessons::notePeak(-3);
    });
    doStep("the pump is on with Depth over 30 %");
    check(lessons::doneCount() == 4, "all four done (" + std::to_string(lessons::doneCount()) + ")");
    check(app->frame().prefs.text("lessons.progress").find("\"lm.mixDrop\":\"done\"") != std::string::npos, "progress is in the settings (lessons.progress)");
    // ---- the list of steps, Skip, the X
    lessons::start("lm.rollingBass");
    settle(0.2);
    check(button("Shape bass") && lessons::partIndex() == 2 && lessons::stepIndex() == 3, "a click on a step in the list goes there (" + std::to_string(lessons::stepIndex()) + ")");
    settle(1);
    check(button("Change tone") && lessons::stepIndex() == 4, "a click on one of its actions goes to that");
    settle(1);
    check(button("Picture: Shorter notes") && lessons::stepIndex() == 3, "and a click on a picture");
    settle(1);
    check(button("Step before") && lessons::partIndex() == 1, "the left arrow goes one step back");
    settle(1);
    check(button("Next step") && lessons::partIndex() == 2, "the right one on, also when nothing is done yet");
    settle(1);
    button("Close tutorial");
    settle(0.2);
    check(!lessons::running() && app->ui().topLayer() == nullptr, "X closes the box" + std::string(lessons::running() ? " (it runs)" : app->ui().topLayer() ? " (" + app->ui().topLayer()->describe() + ")" : ""));
    // ---- added tracks: the question at the end, also after the X
    clean(songOf(cases[0].json));
    lessons::start("lm.firstBeat");
    settle(.2);
    lessons::doIt();
    settle(.2);
    check(A->song()->tracks.size() == 1, "a drum track is added");
    button("Close tutorial");
    check(lessons::atEnd() && find(layer("tutorial"), "Keep") && find(layer("tutorial"), "Take away"), "it asks what to do with the added track");
    settle(.2);
    shot("end-ask");
    button("Take away");
    check(A->song()->tracks.empty(), "Take away removes it");
    A->undo();
    check(A->song()->tracks.size() == 1, "undo brings it back");
    lessons::end();
    // ---- a clip drawn by hand during the step counts, and a pump left off by a closed tutorial comes back on
    clean(songOf(R"({"bpm":145,"tracks":[{"id":"tb","name":"Bass","kind":"inst","vol":0.8,"inst":{"preset":"bass"},"fx":[],"clips":[]}]})"));
    lessons::start("lm.rollingBass", 2);
    settle(0.3);
    const std::string id = A->song()->addMidiClip(0, 0, 4);
    std::vector<song::Song::ENote> ns;
    for (int q = 0; q < 16; ++q) if (q % 4) { song::Song::ENote n; n.p = 33; n.s = q * .25; n.l = .2; n.v = 1; ns.push_back(n); }
    A->song()->setClipNotes(id, ns, false);
    A->edited(true);
    settle(0.3);
    check(lessons::stepOk(), "a Bass clip drawn by hand during the step is seen (" + lessons::liveLine() + ")");
    lessons::end();
    lessons::start("lm.sidechain", 4);
    settle(0.2);
    lessons::doIt();
    settle(0.3);
    check(!A->song()->tracks[0].fx.empty() && !A->song()->tracks[0].fx.back().on, "Compare: the pump goes off first");
    lessons::end();
    settle(0.1);
    check(A->song()->tracks[0].fx.back().on, "closing the tutorial leaves the pump on");
    A->stop();
    lessons::quick = false;
  }

  // round 1: the arrows between explanations, "Still lost" and "Try alone"
  if (part("help")) {
    lessons::quick = true;
    lessons::goesOn = false;
    clean(lessonSong());
    check(lessons::start("lm.firstSound"), "round 1 starts");
    settle(1);
    shot("help-picture");
    check(lessons::way() == 0, "a step is explained by its picture first");
    check(button("Explain another way") && lessons::way() == 1 && lessons::stepIndex() == 0, "the arrow says it another way and stays at the step");
    shot("help-steps");
    check(button("Explain another way") && lessons::way() == 2 && lessons::stepIndex() == 0 && !lessons::stepOk(), "the hand shows it and puts it back");
    shot("help-hand");
    check(button("Explain another way") && lessons::way() == 3, "a map of the window");
    shot("help-map");
    check(button("Explain another way") && lessons::way() == 0, "and round to the picture");
    check(button("Still lost?") && lessons::lostAt() == lessons::LostAsk, "Still lost asks what is wrong");
    shot("help-lost");
    check(button("Can't hear it") && lessons::lostSays() == "Song is stopped.", "it cannot be heard: " + lessons::lostSays());
    shot("help-hear");
    check(button("Play") && A->playing() && lessons::lostAt() == lessons::LostNone, "its button puts that right");
    A->stop();
    lessons::jump(0);
    settle(.5);
    button("Still lost?");
    check(button("What's that word?") && lessons::lostSays().find("Track") == 0, "a word is explained");
    shot("help-word");
    check(button("Back to step") && lessons::lostAt() == lessons::LostNone, "and back");
    button("Still lost?");
    check(button("Ask a question"), "a question can be asked");
    check(!lessons::chatAnswer("what do i do now?").empty() && lessons::chatAnswer("make it louder").empty() && lessons::chatContext().find("Your first sound") != std::string::npos, "the chat knows the step and answers without AI");
    if (app->ai()) { app->ai()->assistant.send("What do I do now?"); settle(.3); check(app->ai()->assistant.messages().back().text.find("Play song") == 0, "its answer comes at once: " + app->ai()->assistant.messages().back().text); }
    for (ui::View* l : app->ui().layers()) if (l != layer("tutorial") && !l->winId.empty()) { app->ui().closeLayer(l); break; }
    settle(.5);
    button("Still lost?");
    A->toggleMixer();
    settle(.5);
    check(button("Mine looks different") && A->mixer()->hidden(), "what was opened on top is closed: " + lessons::lostSays());
    lessons::jump(0);
    settle(.5);
    button("Still lost?");
    check(button("Can't find it") && lessons::way() == 3 && !lessons::lostSays().empty(), "it cannot be found: the map");
    settle(1);
    check(R->guide && !R->guide->marks().r.isEmpty() && !SkRect::Intersects(R->guide->boxRect(), R->guide->marks().r), "the box keeps off the thing, with its map too");
    shot("help-find");
    lessons::setWay(0);
    for (int i = 0; i < 4; ++i) { lessons::jump(i); lessons::doIt(); settle(.5); check(lessons::stepOk(), "round 1 action " + std::to_string(i + 1)); }
    lessons::next();
    settle(.8);
    if (!R->added().empty()) { lessons::keep(true); settle(.5); }
    shot("help-end");
    check(button("Try alone") && lessons::alone() && lessons::stepIndex() == 0 && !lessons::stepOk(), "Try alone begins again with nothing done");
    settle(.8);
    shot("help-alone");
    ui::View* box = layer("tutorial");
    check(box && !find(box, "Show me") && !find(box, "Still lost?") && find(box, "Help"), "help is hidden");
    check(button("Help") && !lessons::alone() && lessons::helped() == 1, "Help brings it back");
    lessons::doIt();
    settle(.5);
    lessons::next();
    settle(.8);
    check(lessons::alone(), "the next one is tried alone again");
    for (int i = 1; i < 4; ++i) {
      check(!lessons::stepOk(), "alone action " + std::to_string(i + 1) + " is not done yet");
      if (i == 1) app->keyPiano()->press(8999, 60, .8f, false), app->keyPiano()->release(8999);
      else A->toggleTrack(R->trackOf(A->song()->tracks[0].id), "mute");
      settle(.5);
      if (!lessons::stepOk()) { lessons::doIt(); settle(.5); }
      lessons::next();
      settle(.5);
    }
    check(lessons::atEnd() && lessons::helped() == 1, "at the end it knows how often help was wanted");
    if (!R->added().empty()) { lessons::keep(true); settle(.5); }
    shot("help-alone-end");
    lessons::end();
    lessons::quick = false;
  }

  // after the first day (habits.h): words, short rounds, quiet view, the warm-up; and a question by voice (ai/speak_button.h)
  if (part("habits")) {
    lessons::quick = true;
    lessons::goesOn = true;
    clean(lessonSong());
    auto& P = app->frame().prefs;
    P.set("lessons.progress", frame::Json("{}"));
    P.set("lessons.done", frame::Json("{}"));
    P.set("lessons.recall", frame::Json("{}"));
    check(lessons::wordsMet(*app).empty() && !lessons::warmUpDue(*app), "nothing met, nothing to warm up");
    P.set("lessons.pause", frame::Json(1));
    P.set("lessons.quiet", frame::Json(true));
    check(lessons::start("lm.firstSound"), "round 1 starts");
    settle(1);
    shot("habits-quiet");
    A->play(A->cursor());
    settle(2);
    check(lessons::stepOk() && lessons::stepIndex() == 0 && R->resting, "Pause after 1: it waits");
    shot("habits-pause");
    check(button("Go on") && lessons::stepIndex() == 1 && !R->resting, "Go on goes on");
    P.set("lessons.pause", frame::Json(0));
    A->stop();
    lessons::jump(2);
    settle(.5);
    A->toggleTrack(0, "mute");
    settle(.5);
    check(lessons::stepOk(), "the drum track is muted by hand");
    const auto words = lessons::wordsMet(*app);
    bool mute = false;
    for (auto& w : words) mute = mute || (w.term == "Mute (M)" && !w.means.empty() && w.lesson == "lm.firstSound");
    check(words.size() >= 4 && mute, "words met: " + std::to_string(words.size()));
    lessons::end();
    check(!lessons::warmUpDue(*app), "not the same day");
    frame::Json r = frame::Json::parse(P.text("lessons.recall"));
    r.set("day", frame::Json(0));
    P.set("lessons.recall", frame::Json(r.dump()));
    check(lessons::warmUpDue(*app), "the next day it is due");
    lessons::openWords(*app);
    settle(.5);
    shot("habits-words");
    app->ui().closeLayer(layer("help.words"));
    C.run("help.lessons");
    settle(.5);
    shot("habits-list");
    app->ui().closeLayer(layer("help.lessons"));
    clean(lessonSong());
    check(lessons::offerWarmUp(*app) && layer("help.warmUp"), "the card comes");
    settle(.5);
    shot("habits-warm-card");
    check(!lessons::warmUpDue(*app), "asked once a day");
    ui::View* tryIt = find(layer("help.warmUp"), "Try");
    if (tryIt) press(centre(tryIt->winRect()));
    settle(.8);
    check(lessons::running() && lessons::alone() && !lessons::stepOk() && !layer("help.warmUp"), "Try: that one action, without help");
    shot("habits-warm");
    A->toggleTrack(0, "mute");
    settle(3);
    check(!lessons::running(), "done: it closes by itself" + std::string(lessons::running() ? " (" + lessons::liveLine() + ")" : ""));
    P.set("lessons.quiet", frame::Json(false));

    // "Speak": the words land in the field, nothing is sent
    if (app->ai()) {
      clean(lessonSong());
      int step = 0;
      app->ai()->speech.words = {"mute", "\xC4\xA0" "drums"};
      app->ai()->speech.encRun = [](const std::vector<std::pair<std::string, const ai::Tensor*>>&, std::vector<ai::Tensor>& o, std::string&) { o.assign(1, {}); o[0].shape = {1, 1, 1}; o[0].data = {0}; return true; };
      app->ai()->speech.decRun = [&step](const std::vector<std::pair<std::string, const ai::Tensor*>>& in, std::vector<ai::Tensor>& o, std::string&) {
        const int64_t n = in[0].second->shape[1], V = 51865;
        o.assign(1, {});
        o[0].shape = {1, n, V};
        o[0].data.assign((size_t)(n * V), 0);
        // the language, then "mute", " drums", the end
        const int want = n == 1 ? 50259 : n == 4 ? 0 : n == 5 ? 1 : 50257;
        o[0].data[(size_t)((n - 1) * V + want)] = 5;
        ++step;
        return true;
      };
      app->ai()->openAssistant();
      settle(.5);
      ui::View* chat = app->ai()->assistantView;
      ui::View* speak = find(chat, "Speak");
      check(speak != nullptr, "Speak stands beside the field");
      const size_t said = app->ai()->assistant.messages().size();
      auto& H = A->engine().heard;
      H.rate = 16000;  // the stand-in engine has a microphone
      if (speak) {
        press(centre(speak->winRect()));
        settle(.2);
        check(app->ai()->micOn && find(chat, "Done"), "it listens");
        for (int i = 0; i < 16000; ++i) H.x.push_back((float)(.3 * std::sin(i * .2)));
        H.blocks.push_back({16000, 0});
        settle(.3);
        shot("habits-listening");
        if (ui::View* done = find(chat, "Done")) press(centre(done->winRect()));
        app->ai()->jobs.wait();
        settle(.3);
        check(!app->ai()->micOn && step == 4 && app->ai()->assistant.messages().size() == said, "read, and not sent (" + std::to_string(step) + ")");
        shot("habits-spoken");
        check(find(chat, "Speak") != nullptr, "ready for the next");
      }
    }

    // say it back: a sentence kept in the report becomes a card at the tutorial's start
    clean(lessonSong());
    P.set("lessons.report", frame::Json("{\"lm.firstSound/said\":\"Press the big triangle\"}"));
    P.set("lessons.cards", frame::Json("{}"));
    lessons::openReport(*app);
    settle(.4);
    ui::View* make = find(layer("help.report"), "Make card");
    check(make != nullptr, "the report offers a card");
    if (make) press(centre(make->winRect()));
    settle(.3);
    check(lessons::cardOf(*app, "lm.firstSound") == "Press the big triangle" && find(layer("help.report"), "Remove card"), "kept, and can be taken away");
    shot("habits-card-kept");
    app->ui().closeLayer(layer("help.report"));
    check(lessons::start("lm.firstSound"), "its tutorial");
    settle(1);
    std::function<bool(ui::View*)> said = [&](ui::View* v) {  // a Label: find() looks for buttons
      if (!v || v->hidden()) return false;
      if (v->asLabel() && v->describe() == "A beginner said: \u201cPress the big triangle\u201d") return true;
      for (auto& k : v->children()) if (said(k.get())) return true;
      return false;
    };
    check(said(layer("tutorial")), "the card stands at its start");
    shot("habits-card");
    lessons::end();
    P.set("lessons.cards", frame::Json("{}"));

    // the door from another program
    P.set("keys.set", frame::Json("fl"));
    C.run("help.coming");
    settle(.5);
    ui::View* door = layer("help.coming");
    check(door && find(door, "Back to Fortuan keys") && find(door, "Open FL Studio project…"), "the page is about the program the keys came from");
    shot("habits-coming");
    if (ui::View* b = find(door, "Ableton Live")) press(centre(b->winRect()));
    settle(.3);
    ui::View* use = find(layer("help.coming"), "Use Ableton Live keys");
    check(use != nullptr, "another program by its button");
    if (use) press(centre(use->winRect()));
    settle(.3);
    check(P.text("keys.set") == "live", "its keys, by one press");
    shot("habits-coming-live");
    app->ui().closeLayer(layer("help.coming"));
    P.set("keys.set", frame::Json("fortuan"));
    lessons::goesOn = false;
    lessons::quick = false;
  }

  // the first rounds (path.h): order by what they know, every action can be done and is explained, help fades
  if (part("rounds")) {
    lessons::quick = true;
    lessons::goesOn = false;
    check(lessons::rounds("").size() == 8 && lessons::rounds("")[1] == "lm.firstBeat", "eight rounds");
    check(lessons::rounds("play")[1] == "lm.bassLine" && lessons::rounds("tech")[2] == "lm.ownSound" && lessons::rounds("dj").size() == 7, "the order follows what they know");
    check(*lessons::bridgeFor("os.attack", "play tech") && !*lessons::bridgeFor("os.attack", "dj"), "a term is tied to what they know");
    for (const std::string& id : lessons::rounds("")) {
      clean(lessonSong());
      app->frame().prefs.set("lessons.done", frame::Json("{}"));
      check(lessons::start(id), id + " starts");
      const lessons::LessonDef& l = *lessons::find(id);
      for (int i = 0; i < (int)l.steps.size(); ++i) {
        lessons::jump(i);
        settle(.6);
        check(lessons::explainOf(*R) != nullptr, id + " " + l.steps[(size_t)i].check + " is explained in more ways");
        if (!lessons::stepOk()) { lessons::doIt(); settle(.8); }
        check(lessons::stepOk(), id + " " + l.steps[(size_t)i].check + " can be done (" + lessons::liveLine() + ")");
        shot("round-" + id.substr(3) + "-" + std::to_string(i + 1));
      }
      lessons::end();
    }
    // done twice by themselves: the marks wait until they are asked for or a while has passed
    clean(lessonSong());
    app->frame().prefs.set("lessons.done", frame::Json("{\"playing\":2}"));
    check(lessons::start("lm.firstSound"), "round 1 again");
    settle(1);
    check(lessons::faded(), "the third time nothing points at it");
    shot("rounds-faded");
    check(button("Help") && !lessons::faded(), "Help brings the marks");
    lessons::end();
    lessons::start("lm.firstSound");
    settle(9);
    check(!lessons::faded(), "and they come by themselves after a wait");
    lessons::end();
    app->frame().prefs.set("lessons.done", frame::Json("{}"));
    lessons::quick = false;
  }

  // the friend-test report and teach mode (report.h)
  if (part("rounds")) {
    lessons::clearReport(*app);
    app->frame().prefs.set("lessons.done", frame::Json("{}"));
    app->frame().prefs.set("developer.teach", frame::Json(true));
    clean(lessonSong());
    check(lessons::reportText(*app) == "Nothing noted yet.", "an empty report says so");
    check(lessons::start("lm.firstSound"), "round 1 for the report");
    settle(1);
    press({700, 40});
    settle(.2);
    check(button("Explain another way") && button("Like"), "teach mode: a way can be marked");
    lessons::setWay(0);
    button("Close tutorial");
    settle(.3);
    const std::string r = lessons::reportText(*app);
    check(r.find("wrong press") != std::string::npos && r.find("gave up") != std::string::npos && r.find("liked Steps") != std::string::npos, "the report has the wrong press, the giving up and the mark: " + r);
    app->frame().cmds.run("help.lessons");
    lessons::openReport(*app);
    settle(.4);
    check(layer("help.report") != nullptr, "the report opens");
    shot("report");
    if (ui::View* l = layer("help.report")) app->ui().closeLayer(l);
    if (ui::View* l = layer("help.lessons")) app->ui().closeLayer(l);
    app->frame().prefs.set("developer.teach", frame::Json(false));
    lessons::end();
  }

  // going on: inside a step by itself, at its end only by the arrow, never while the mouse is down
  if (part("flow")) {
    lessons::goesOn = true;
    for (const char* id : {"lm.lookAround", "lm.recordVoice", "lm.sidechain", "lm.mixDrop"}) {
      clean(lessonSong());
      lessons::start(id);
      settle(1);
      const lessons::LessonDef& l = *lessons::find(id);
      for (int p = 0; p < (int)l.parts.size(); ++p) {
        const std::string what = std::string(id) + " step " + std::to_string(p + 1);
        bool good = lessons::partIndex() == p;
        for (int hop = 0; hop < 8 && !R->partDone(p) && lessons::partIndex() == p; ++hop) {
          const int i = lessons::stepIndex();
          if (!lessons::stepOk()) button("Do it for me");
          double t = 0;
          for (; t < 20 && lessons::stepIndex() == i && !R->partDone(p); t += 1 / 60.0) { frame(); hear(); }
          good = good && (lessons::stepIndex() != i || R->partDone(p));
        }
        for (double t = 0; t < 4; t += 1 / 60.0) { frame(); hear(); }
        check(good && R->partDone(p) && lessons::partIndex() == p && !lessons::atEnd(), what + ": its actions follow by themselves, then it waits (at " + std::to_string(lessons::stepIndex()) + ")");
        shot("flow-" + std::string(id).substr(3) + "-" + std::to_string(p + 1));
        check(button(p + 1 == (int)l.parts.size() ? "Finish" : "Next step"), what + ": the arrow");
        settle(1);
      }
      check(lessons::atEnd(), std::string(id) + " comes to its end");
      lessons::end();
    }
    // the mouse is down: it stays
    clean(lessonSong());
    lessons::start("lm.sidechain");
    settle(1);
    A->togglePlay();
    PointerEvent e{PointerEvent::Down, 300, 300};
    ui::View* own = find(layer("tutorial"), "Close tutorial");
    const SkPoint at = centre(own->winRect());
    e.x = at.x(); e.y = at.y();
    e.clicks = 1;
    app->pointer({PointerEvent::Move, at.x(), at.y()});
    app->pointer(e);
    settle(2.5);
    check(lessons::stepOk() && lessons::stepIndex() == 0, "it does not go on while the mouse is down");
    e.kind = PointerEvent::Up;
    e.x = 700; e.y = 20;
    app->pointer(e);
    settle(1.5);
    check(lessons::stepIndex() == 1, "and goes on when it is up");
    // one that is done, looked at again, stays
    check(button("Picture: Play") && lessons::stepIndex() == 0, "a click on what is done shows it again");
    settle(3);
    check(lessons::stepIndex() == 0, "and it stays there");
    A->stop();
    lessons::end();
    // saved by an earlier version, when a tutorial had more steps or fewer
    app->frame().prefs.set("lessons.progress", frame::Json("{\"lm.lookAround\":5,\"lm.rollingBass\":4,\"lm.sidechain\":\"done\",\"lm.levels\":9}"));
    check(lessons::resumeAt("lm.rollingBass") == 3 && lessons::resumeAt("lm.sidechain") == 0 && lessons::doneCount() == 1, "progress goes on at the first action of its step, and done stays done");
    for (auto& l : lessons::all()) { const int k = lessons::resumeAt(l.id); if (k < 0 || k >= (int)l.steps.size() || l.parts[(size_t)l.partAt(k)].from != k) check(false, std::string(l.id) + " goes on at the start of a step"); }
    app->frame().prefs.set("lessons.progress", frame::Json("{}"));
    // the picture moves twice, then nothing asks for another frame
    clean(lessonSong());
    lessons::start("lm.rollingBass");
    settle(3);
    auto painted = [&](double secs) { const auto a = app->ui().stats(); settle(secs); const auto b = app->ui().stats(); return std::pair<int, int>{(int)((b.framesDrawn - b.framesBlitOnly) - (a.framesDrawn - a.framesBlitOnly)), (int)(b.layouts - a.layouts)}; };
    const auto moves = painted(1);
    settle(6);
    const auto rests = painted(2);
    check(moves.first > 40 && moves.second < 4 && rests.first < 4 && rests.second < 3, "the picture moves (" + std::to_string(moves.first) + " pictures and " + std::to_string(moves.second) + " layouts a second), then all rests (" + std::to_string(rests.first) + " and " + std::to_string(rests.second) + " in two)");
    lessons::end();
    lessons::goesOn = false;
  }

  if (part("pics")) {
    std::vector<std::pair<std::string, std::string>> L;
    std::set<std::string> had;
    for (auto& l : lessons::all()) for (auto& st : l.steps) if (had.insert(st.check).second) L.push_back({st.check, st.title});
    const float k = 1.6f, w = lessons::kPicW * k + 8, h = lessons::kPicH * k + 22;
    const int per = 12;
    for (size_t from = 0; from < L.size(); from += per) {
      auto sheet = SkSurfaces::Raster(SkImageInfo::MakeN32Premul((int)(5 * w), (int)(per * h)));
      SkCanvas* c = sheet->getCanvas();
      const ui::Theme& th = app->ui().theme();
      const ui::Ctx x{th.screen ? *th.screen : th, app->ui().text(), 0};
      c->clear(x.th.bg);
      for (size_t i = from; i < std::min(L.size(), from + per); ++i)
        for (int q = 0; q < 5; ++q) {
          c->save();
          c->translate(q * w + 4, (float)(i - from) * h + 18);
          SkPaint g; g.setColor(x.th.well);
          c->drawRect(SkRect::MakeWH(lessons::kPicW * k, lessons::kPicH * k), g);
          SkPaint ink; ink.setColor(x.th.ink);
          if (!q) c->drawString((L[i].first + " · " + L[i].second).c_str(), 0, -5, x.text.inter(500, 12), ink);
          c->clipRect(SkRect::MakeWH(lessons::kPicW * k, lessons::kPicH * k));
          c->scale(k, k);
          lessons::drawPic(c, x, L[i].first, std::vector<double>{.12, .36, .52, .7, lessons::kPicRest}[(size_t)q], k);
          c->restore();
        }
      SkPixmap pm;
      sheet->peekPixels(&pm);
      SkFILEWStream f((out + "/pics-" + std::to_string(from / per) + ".png").c_str());
      SkPngEncoder::Encode(&f, pm, {});
    }
    check(L.size() > 60, std::to_string(L.size()) + " pictures");
  }

  for (size_t k = 0; k < cases.size(); ++k)
    if (part("alone" + std::to_string(k))) { lessons::quick = true; alone(cases[k], false); lessons::quick = false; }

  auto mine = [&](const lessons::LessonDef& l) { return tut.empty() || tut.find("," + std::string(l.id).substr(3) + ",") != std::string::npos; };
  // what the marks promise: a press there does it. In the lesson song, in an empty one and in one with only a piano
  for (const auto& [name, at] : {std::pair<const char*, int>{"mouse", 5}, {"mouseEmpty", 0}, {"mousePiano", 1}}) {
    if (!part(name)) continue;
    auto fresh = [&, at = at] { return cases[(size_t)at].json.empty() ? lessonSong() : songOf(cases[(size_t)at].json); };
    clean(fresh());
    for (const auto& les : lessons::all()) {
      if (!mine(les)) continue;
      clean(fresh());
      lessons::start(les.id);
      for (int i = 0; i < (int)les.steps.size(); ++i) {
        settle(.5);
        const std::string what = std::string(name) + " " + les.id + " step " + std::to_string(i + 1) + " (" + les.steps[i].check + ")";
        lessons::Place p;
        std::string way;
        for (int hop = 0; hop < 12 && !lessons::stepOk(); ++hop) {
          p = R->place();
          if (p.act == lessons::Place::Keys) {
            for (auto& id : p.keys) {
              way += " " + id;
              if (id == "edit.delete") app->key({true, false, Key::Delete}); else app->frame().cmds.run(id);
              settle(.2);
            }
            settle(.3);
            continue;
          }
          if (p.r.isEmpty() && A->playing()) { way += " wait"; for (int k = 0; k < 90 && !lessons::stepOk(); ++k) { frame(); hear(); } continue; }
          if (p.r.isEmpty()) { way += " no place"; break; }
          const SkPoint at = p.hold.x() >= 0 ? p.hold : p.act != lessons::Place::Drag ? SkPoint{p.r.left() + std::min(p.r.width() / 2, 60.f), p.r.centerY()} : centre(p.r);
          way += p.first.empty() ? (p.act == lessons::Place::Draw ? " draw" : p.act == lessons::Place::Drag ? " drag" : p.act == lessons::Place::Twice ? " twice" : p.act == lessons::Place::Right ? " right" : p.act == lessons::Place::Sweep ? " sweep" : !p.type.empty() ? " type" : " click") : " (" + p.first + ")";
          if (p.act == lessons::Place::Draw) for (auto& g : p.ghost) press({g.left() + std::min(3.f, g.width() / 2), g.centerY()}, p.way.empty() ? 2 : 1);
          else if (p.act == lessons::Place::Drag) drag(p.hold.x() < 0 && std::fabs(p.by.x()) > 1 ? SkPoint{at.x() - p.by.x() / 2, at.y()} : at, p.by);
          else if (p.act == lessons::Place::Sweep) drag({p.r.left() + 4, p.r.top() + 6}, {p.r.width() - 8, p.r.height() - 12}, 1);
          else if (p.way == "Shift-click") for (size_t k = 0; k < p.ghost.size(); ++k) press(centre(p.ghost[k]), 1, 0, k ? kShift : 0);
          else press(at, p.act == lessons::Place::Twice ? 2 : 1, p.act == lessons::Place::Right ? 1 : 0);
          if (!p.type.empty()) {
            type(p.type);
            settle(.3);
            app->key({true, false, Key::Enter});
          }
          settle(p.act == lessons::Place::Drag ? 1.5 : .4);
          for (int k = 0; k < 200 && app->fileServices().exporter() && app->fileServices().exporter()->busy(); ++k) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); settle(.05); }
          hear();
          settle(.3);
        }
        if (app->ui().dialogOpen() && lessons::stepOk()) { bool asks = false; for (ui::View* l : app->ui().layers()) asks = asks || (l->winId != "tutorial" && lessons::findView(l, [](ui::View* v) { return v->describe() == "OK"; })); if (asks) { app->key({true, false, Key::Enter}); settle(.3); } }
        if (!lessons::stepOk()) shot("mouse-" + std::string(les.id).substr(3) + "-" + std::to_string(i + 1));
        // a song that has nothing for this step says so, and what adds it
        const bool says = lessons::liveLine().find("Do it for me adds") != std::string::npos && std::string(name) != "mouse";
        check(lessons::stepOk() || says, what + " by hand:" + way + " | " + lessons::liveLine());
        while (A->window()->menuOpen(nullptr) || (app->ui().topLayer() && app->ui().topLayer()->winId != "tutorial" && !app->ui().dialogOpen())) app->ui().closeLayer(app->ui().topLayer());
        if (!lessons::stepOk()) { lessons::quick = true; lessons::doIt(); for (double t = 0; t < 14 && !lessons::stepOk(); t += 1 / 60.0) { frame(); hear(); } lessons::quick = false; }
        lessons::next();
      }
      lessons::end();
      settle(.1);
    }
  }

  // the box slides to the next thing: never a jump, its arrow is there first, then it stands
  if (part("slide")) {
    int n = 0;
    for (const char* id : {"lm.lookAround", "lm.mixDrop"}) {
      clean(lessonSong());
      if (!lessons::start(id)) { check(false, std::string(id) + " starts"); continue; }
      settle(1);
      const int steps = (int)R->les->steps.size();
      for (int i = 1; i < steps; ++i) {
        const std::string what = std::string(id) + " to step " + std::to_string(i + 1);
        lessons::Guide* g = R->guide;
        const SkRect b0 = g->boxRect();
        const SkPoint t0 = g->tip();
        lessons::jump(i);
        frame();
        SkRect last = R->guide->boxRect();
        check(std::hypot(last.x() - b0.x(), last.y() - b0.y()) < 2, what + ": it starts where it stood, not " + std::to_string((int)(last.x() - b0.x())) + ", " + std::to_string((int)(last.y() - b0.y())) + " beside it");
        std::vector<std::pair<SkPoint, SkPoint>> way;  // box, tip
        float most = 0;
        double end = 0;
        for (double t = 0; t < 1.5; t += 1 / 60.0) {
          frame();
          g = R->guide;
          const SkRect b = g->boxRect();
          most = std::max(most, (float)std::hypot(b.x() - last.x(), b.y() - last.y()));
          if (g->slides()) end = t;
          last = b;
          way.push_back({{b.x(), b.y()}, g->tip()});
          if (n < 3 && (way.size() == 8 || way.size() == 16 || way.size() == 22 || way.size() == 28)) shot("slide-" + std::to_string(n) + "-" + std::to_string(way.size()));
        }
        const float far1 = std::hypot(last.x() - b0.x(), last.y() - b0.y()), tipWay = std::hypot(g->tip().x() - t0.x(), g->tip().y() - t0.y());
        check(!g->slides() && end < .9, what + ": it stands after " + std::to_string(end).substr(0, 4) + " s");
        if (far1 < 60) continue;
        ++n;
        check(most < far1 * .2f + 4, what + ": no jump, " + std::to_string((int)most) + " of " + std::to_string((int)far1) + " in one picture");
        auto there = [&](bool tip, float all) { for (size_t k = 0; k < way.size(); ++k) { const SkPoint a = tip ? way[k].second : way[k].first, e = tip ? way.back().second : way.back().first; if (std::hypot(a.x() - e.x(), a.y() - e.y()) < all * .1f + 2) return k; } return way.size(); };
        if (tipWay > 60) check(there(true, tipWay) < there(false, far1), what + ": the arrow is there first");
      }
      lessons::end();
      settle(.1);
    }
    check(n >= 4, "it slides (" + std::to_string(n) + " times)");
  }

  if (part("look")) {
    for (const auto& les : lessons::all()) {
      if (!mine(les)) continue;
      clean(lessonSong());
      lessons::start(les.id);
      for (int i = 0; i < (int)les.steps.size(); ++i) {
        const std::string n = std::string(les.id).substr(3) + "-" + std::to_string(i + 1), what = std::string(les.id) + " step " + std::to_string(i + 1);
        settle(.8);  // it has slid there
        lessons::Guide* g = R->guide;
        const SkRect b = g->boxRect();
        SkRect m = g->marks().r;
        for (auto& q : g->marks().ghost) m.join(q);
        check(!g->marks().r.isEmpty() || lessons::stepOk() || (g->marks().act == lessons::Place::Keys && !app->frame().cmds.keyText(g->marks().keys[0]).empty()), what + ": the thing it is about is marked");
        check(SkRect::MakeWH(W, H).contains(b) && (g->side() == 0 || !b.intersects(m)), what + ": the box is on the screen and does not cover it");
        shot(n);
        if (!lessons::stepOk()) {
          const size_t n0 = A->song()->history().undoSteps().size();
          check(button("Show me") && lessons::handBusy(), what + ": the hand shows it");
          bool pic = false;
          double t = 0;
          for (; t < 20 && lessons::handBusy(); t += 1 / 60.0) { frame(); hear(); if (!pic && R->hand.ph == lessons::Runner::Hand::Act && now - R->hand.t0 > .5 * R->hand.secs) { shot(n + "-hand"); pic = true; } }
          settle(.3);
          check(!lessons::handBusy() && !lessons::stepOk() && R->turn && A->song()->history().undoSteps().size() <= n0 + 1, what + ": shown in " + std::to_string((int)(t * 10) / 10.0).substr(0, 4) + " s and put back (" + lessons::liveLine() + ")");
          button("Do it for me");
          for (t = 0; t < 20 && !lessons::stepOk(); t += 1 / 60.0) { frame(); hear(); }
          settle(.4);
          check(lessons::stepOk(), what + ": done by the hand (" + lessons::liveLine() + ")");
          shot(n + "-ok");
        }
        lessons::next();
      }
      settle(.3);
      shot(std::string(les.id).substr(3) + "-end");
      lessons::end();
      settle(.1);
    }
  }

  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::printf("%d checks, %d failed, %.1f s\n", gChecks, gFails, secs);
  return gFails ? 1 : 0;
}
