// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// See rehearsal.h.
#include "core/rehearsal.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <random>
#include <set>
#include <thread>

#include "ai/child.h"
#include "ai/limits.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/set_list.h"
#include "core/sound_page.h"
#include "frame/frame.h"
#include "frame/store.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "platform/fontmgr.h"
#include "plugins/plugins.h"
#include "rest/rest.h"
#include "rest/rest_util.h"
#include "song/live_play.h"
#include "song/part_macros.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fn {
namespace fs = std::filesystem;
using frame::Json;
namespace rehearse {
std::function<void(AppCore&, int, int)> onPress;
namespace {

fs::path P(const std::string& s) { return fs::u8path(s); }
std::string U(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
std::string lastFile(AppCore& a) { return a.host().settingsDir() + "/rehearsal.json"; }

// ============================================================================================ the program beside the app

struct Quiet : Host {  // no window, no clipboard, nothing to ask
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  std::atomic<bool> woken{false};
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
  void wakeFromThread() override { woken = true; }
};

double steady() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void tell(const std::string& l) { std::printf("%s\n", l.c_str()); std::fflush(stdout); }

class Show {
 public:
  Show(const std::string& folder, const Json& job) : fDir(folder), fRnd((unsigned)job.getNum("seed", 1)), fSecs(job.getNum("seconds", 20)) {
    fHost.dir = folder + "/settings";
    AppCore::rehearses = true;
    fApp = std::make_unique<AppCore>(fHost, 0, false);
    auto& p = fApp->frame().prefs;
    for (const char* k : {"project.autosave", "project.saveFile", "general.blackBox", "general.checkUpdates", "live.readyCheck", "live.lock", "performance.foresight"}) p.set(k, Json(false));
    for (const char* k : {"link.on", "link.audio", "audio.direct"}) p.set(k, Json(std::string("off")));
    if (fApp->sound()) fApp->sound()->hush(true);
    rest::syncHold(true);
    fSurf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(640, 400, SkColorSpace::MakeSRGB()));
    auto was = fApp->plugins().onTrouble;
    fApp->plugins().onTrouble = [this, was](const std::string& key, const std::string& k, const std::string& why) {
      if (was) was(key, k, why);
      if (k == "back") return;
      std::string name = "A plug-in";
      for (auto& x : fApp->plugins().list().plugins) if (key.find(x.uid) != std::string::npos && !x.uid.empty()) name = x.name;
      find(name + (k == "crash" ? " stopped" : " stopped and stayed off"));
    };
  }

  int play(const std::vector<std::string>& files, int from) {
    fFiles = files;
    bool open = false;
    for (int i = from; i < (int)files.size(); ++i) {
      fAt = i;
      fTold.clear();
      tell("song " + std::to_string(i));
      if (!open && !begin(i)) { tell("done " + std::to_string(i)); continue; }
      perform(i);
      open = i + 1 < (int)files.size() && on(i + 1);
      tell("load " + std::to_string(i) + " " + std::to_string((int)std::lround(fTop)) + " " + std::to_string(fPresses));
      tell("done " + std::to_string(i));
    }
    tell("end");
    return 0;
  }

 private:
  ui::ArrangeScreen* A() { return fApp->arrangement(); }
  void find(const std::string& what) { if (fTold.insert(what).second) tell("say " + std::to_string(fAt) + " " + what); }

  void frame() {
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
    const double now = steady() - fT0;
    if (fHost.woken.exchange(false)) fApp->engineReady();
    if (fApp->needsFrame(now)) {
      fApp->draw(fSurf->getCanvas(), 640, 400, 0.5f, now);
      fApp->frameDone({2.0, -1, 1000 / 60.0});
    }
  }
  bool until(double most, const std::function<bool()>& is) {
    for (const double end = steady() + most; steady() < end;) { if (is && is()) return true; frame(); }
    return is && is();
  }

  bool begin(int i) {
    if (A()->playing()) A()->stop();
    const int before = (int)A()->stats.loads;
    if (!fApp->openSong(fFiles[(size_t)i])) { find("could not be opened"); return false; }
    if (!until(60, [&] { return !A()->engine().loading() && (int)A()->stats.loads > before; })) { find("was not loaded after a minute"); return false; }
    if (!until(2, [&] { return A()->stats.loadOk; })) find("did not load as a whole");
    if (!A()->livePlay().on()) fApp->frame().cmds.run("live.on");
    until(0.3, nullptr);
    if (!A()->playing()) {
      const auto& parts = A()->song()->sections;
      if (!parts.empty()) A()->livePlay().launch(parts[0].id, 0); else A()->togglePlay();
    }
    if (!until(10, [&] { return A()->playing(); })) { find("did not start"); return false; }
    if (!until(8, [&] { return A()->engine().engineLoad() >= 0; })) { tell("nocard"); std::_Exit(0); }
    return true;
  }

  long long late() {
    bool ok = false;
    const Json j = Json::parse(A()->engine().statusJson(), &ok);
    long long n = std::max(0LL, A()->engine().dropouts());
    if (!ok) return n;
    n += (long long)j.getNum("overloads");
    if (const Json* t = j.find("twoBuf"); t && t->get("state") != "off") n += (long long)std::max(0.0, t->getNum("late", 0));
    return n;
  }

  void perform(int i) {
    song::Song* s = A()->song();
    if (const size_t n = fApp->missingSounds().size()) find(std::to_string(n) + (n == 1 ? " sound is missing" : " sounds are missing"));
    for (const std::string& n : s->missingPlugs()) find(n + " is not on this computer");
    s->nameParts();
    until(1, nullptr);  // the start is louder on the processor than the song: it is not what plays on
    A()->engine().engineLoad();
    const long long was = late();
    fTop = 0;
    fPresses = 0;
    double next = steady(), look = steady() + 1;
    for (const double end = steady() + fSecs; steady() < end;) {
      if (steady() >= next) {
        press(i);
        next = steady() + std::uniform_real_distribution<>(0.08, 0.5)(fRnd);
      }
      if (steady() >= look) {
        fTop = std::max(fTop, A()->engine().engineLoad());
        look = steady() + 1;
      }
      frame();
    }
    if (const long long n = late() - was; n > 0) find("sound came late " + std::to_string(n) + (n == 1 ? " time" : " times"));
    if (fTop >= kClose) find("close to the limit: " + std::to_string((int)std::lround(fTop)) + " % at most");
    if (!A()->playing()) find("stopped by itself");
  }

  void press(int i) {
    song::Song* s = A()->song();
    if (!s) return;
    auto pick = [&](size_t n) { return (size_t)std::uniform_int_distribution<int>(0, (int)n - 1)(fRnd); };
    const int kind = (int)pick(10);
    std::string what;
    std::function<void()> f;
    if (kind < 4 && !s->sections.empty()) {
      const song::Section x = s->sections[pick(s->sections.size())];
      what = "part " + x.name;
      f = [this, id = x.id] { A()->livePlay().launch(id, A()->beatNow()); };
    } else if (kind < 6 && !s->tracks.empty()) {
      const int t = (int)pick(s->tracks.size());
      what = "Mute " + s->tracks[(size_t)t].name;
      f = [this, t] { A()->toggleTrack(t, "mute"); };
    } else if (kind < 8 && !s->tracks.empty()) {
      const std::string id = s->tracks[pick(s->tracks.size())].id;
      const bool on = !A()->livePlay().held(id);
      what = on ? "hold a track" : "let a track go";
      f = [this, id, on] { A()->livePlay().hold(id, on); };
    } else if (const int part = A()->handsPart(); part >= 0) {
      const int m = (int)pick(song::kPartHands);
      const double v = (double)pick(101) / 100;
      what = m < song::kPartMacros ? "macro " + std::to_string(m + 1) : "XY pad";
      f = [this, part, m, v] { A()->turnPartHand(part, m, v); };
    }
    if (!f) return;
    tell("press " + what);  // before it: the last line of a program that fell is what it fell over
    ++fPresses;
    f();
    if (onPress) onPress(*fApp, i, fPresses);
  }

  // the change to the next song, as in the show. false = it has to be opened anew
  bool on(int i) {
    SetList& set = fApp->setList();
    const std::string to = fFiles[(size_t)i];
    if (set.now() < 0 || set.next() != i) return false;
    A()->livePlay().releaseAll();
    const bool ready = until(60, [&] {
      const SetList::Look l = set.look(i);
      return l == SetList::Look::Ready || l == SetList::Look::Break || l == SetList::Look::Missing;
    });
    const SetList::Look l = set.look(i);
    if (l == SetList::Look::Missing) return false;  // said by its own turn
    if (!ready) find("the next song was not ready after a minute");
    else if (l == SetList::Look::Break) find("the next song needs a short stop");
    tell("press next song");
    const long long was = late();
    set.step(1);
    const double bar = 60.0 / std::max(20.0, A()->song()->bpm) * 4;
    const bool there = until(std::min(40.0, bar * 2 + 15), [&] { return A()->song() && A()->song()->path == to && A()->playing(); });
    if (!there) { find("the next song did not take over"); return false; }
    until(1, nullptr);
    if (late() > was) find("sound came late at the change to the next song");
    return true;
  }

  Quiet fHost;
  std::string fDir;
  std::unique_ptr<AppCore> fApp;
  sk_sp<SkSurface> fSurf;
  std::vector<std::string> fFiles;
  std::mt19937 fRnd;
  double fSecs, fTop = 0;
  const double fT0 = steady();
  int fAt = 0, fPresses = 0;
  std::set<std::string> fTold;
};

}  // namespace

bool child(int argc, const char* const* argv, int& code) {
  if (argc < 3 || std::string(argv[1]) != "--rehearse") return false;
  code = 1;
#ifndef __EMSCRIPTEN__
  const std::string dir = argv[2];
#ifdef _WIN32
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);  // the app says what fell, no window of Windows does
#endif
  static std::thread* ends = new std::thread([] {  // the app is gone: so is this
    for (std::string l; std::getline(std::cin, l);) {}
    std::_Exit(0);
  });
  (void)ends;  // it waits for the app's last word, and the program ends with _Exit before it
  std::string text;
  if (!frame::readFile(dir + "/job.json", &text)) return true;
  const Json job = Json::parse(text);
  const Json* all = job.find("songs");
  if (!all) return true;
  std::error_code ec;
  const int from = (int)job.getNum("from");
  std::vector<std::string> files;
  Json sets = Json::object(), L = Json::array(), one = Json::object(), many = Json::array();
  int i = 0;
  for (const Json& q : all->a) {  // the set as it is, of copies: nothing here can write into a song
    const fs::path src = P(q.get("path")), to = P(dir) / "songs" / std::to_string(i) / src.filename();
    if (i++ >= from) {
      fs::create_directories(to.parent_path(), ec);
      fs::copy_file(src, to, fs::copy_options::overwrite_existing, ec);
    }
    files.push_back(U(to));
    Json x = Json::object();
    x.set("path", U(to)).set("name", q.get("name")).set("from", q.get("from")).set("bpm", 0.0);
    L.push(std::move(x));
  }
  one.set("name", "Rehearsal").set("songs", std::move(L));
  many.push(std::move(one));
  sets.set("set", 0.0).set("sets", std::move(many));
  frame::writeFileAtomic(dir + "/settings/set-list.json", sets.dump());
  {
    Show* show = new Show(dir, job);  // never taken apart: the program ends here
    code = show->play(files, from);
  }
  std::fflush(stdout);
  std::_Exit(code);
#endif
  return true;
}

// ============================================================================================ the app's side

struct Run::Sys {
  std::mutex m;
  std::vector<std::string> lines;  // from the reading thread
  bool ended = false;
  int code = 0;
  std::string dir;
  ai::Child program;  // the last one: its thread ends before what it writes to
};

Run::Run(AppCore& app) : fA(app) {}
Run::~Run() { onChange = nullptr; if (fS) { const std::string dir = fS->dir; fS.reset(); std::error_code ec; fs::remove_all(P(dir), ec); } }

bool Run::on() const { return fS != nullptr; }
int Run::toLook() const { return (int)std::count_if(fR.begin(), fR.end(), [](const Result& r) { return !r.says.empty(); }); }

bool Run::start(const std::string& set, const std::vector<SetSong>& songs) {
  if (on()) return false;
  if (songs.empty()) { fA.ui().notify("Add songs to set first", 0); return false; }
  if (fA.arrangement()->playing() || fA.arrangement()->recording()) { fA.ui().notify("Stop the song first: the rehearsal needs the sound card", 0); return false; }
  fR.clear();
  for (const SetSong& s : songs) {
    Result r;
    r.path = s.path;
    r.name = s.name;
    fR.push_back(std::move(r));
  }
  fSet = set;
  fSaid.clear();
  fWhole = fNoCard = false;
  if (fA.sound()) fA.sound()->lend(true);
  launch(0);
  return true;
}

void Run::launch(int from) {
  std::error_code ec;
  static int count = 0;
  const fs::path base = fs::temp_directory_path(ec) / ("fortuan-rehearsal-" + std::to_string((long long)std::time(nullptr)) + "-" + std::to_string(++count));
  auto S = std::make_unique<Sys>();
  S->dir = U(base);
  fs::create_directories(base / "settings", ec);
  const fs::path mine = P(fA.host().settingsDir());
  fA.frame().prefs.save();
  for (const char* f : {"settings.json", "plugins.json", "plug-stops.json"}) fs::copy_file(mine / f, base / "settings" / f, fs::copy_options::overwrite_existing, ec);
  Json job = Json::object(), L = Json::array();
  const std::vector<SetSong>& now = fA.setList().songs();
  for (const Result& r : fR) {
    Json q = Json::object();
    q.set("path", r.path).set("name", r.name);
    for (const SetSong& s : now) if (s.path == r.path) { q.set("from", s.from); break; }
    L.push(std::move(q));
  }
  job.set("songs", std::move(L)).set("from", (double)from).set("seconds", seconds).set("seed", (double)(seed ? seed : (int)(std::random_device()() & 0x7fffffff)));
  frame::writeFileAtomic(S->dir + "/job.json", job.dump());
  S->program.gentle = false;  // as loud on the processor as in the show
  Sys* q = S.get();
  Host* host = &fA.host();
  fAt = from - 1;
  fPress.clear();
  const bool ok = S->program.start({ai::ownProgram(), "--rehearse", S->dir}, S->dir + "/errors.txt",
    [q, host](const std::string& l) { { std::lock_guard<std::mutex> g(q->m); q->lines.push_back(l); } host->wakeFromThread(); },
    [q, host](int code) { { std::lock_guard<std::mutex> g(q->m); q->ended = true; q->code = code; } host->wakeFromThread(); });
  fS = std::move(S);
  if (!ok) stop("It could not start");
  else if (onChange) onChange();
}

void Run::stop(const std::string& why) {
  if (!fS) return;
  const std::string dir = fS->dir;
  fS.reset();  // ends the program
  std::error_code ec;
  fs::remove_all(P(dir), ec);
  ended(why);
}

void Run::ended(const std::string& why) {  // before its end
  fSaid = why;
  for (Result& r : fR) if (r.state == Result::Plays) r.state = Result::Waits;
  if (fA.sound()) fA.sound()->lend(false);
  if (onChange) onChange();
}

void Run::line(const std::string& l) {
  const size_t a = l.find(' ');
  const std::string k = l.substr(0, a), rest = a == std::string::npos ? "" : l.substr(a + 1);
  if (k == "press") { fPress = rest; return; }
  if (k == "end") { fWhole = true; return; }
  if (k == "nocard") { fNoCard = true; return; }
  const int i = std::atoi(rest.c_str());
  if (i < 0 || i >= (int)fR.size()) return;
  Result& r = fR[(size_t)i];
  const size_t b = rest.find(' ');
  const std::string more = b == std::string::npos ? "" : rest.substr(b + 1);
  if (k == "song") { fAt = i; r.state = Result::Plays; fPress.clear(); }
  else if (k == "say" && !more.empty()) { r.says.push_back(more); char& c = r.says.back()[0]; if (c >= 'a' && c <= 'z') c = (char)(c - 32); }
  else if (k == "load") { int p = -1, n = 0; std::sscanf(more.c_str(), "%d %d", &p, &n); r.load = p; r.presses = n; }
  else if (k == "done") r.state = Result::Done;
}

void Run::over(int code) {
  const std::string dir = fS->dir;
  fS.reset();
  std::error_code ec;
  fs::remove_all(P(dir), ec);
  if (!fWhole && (fNoCard || fAt < 0)) {
    ended(fNoCard ? "The sound card plays for one program at a time. Choose it without ASIO for the rehearsal" : "It could not start");
    return;
  }
  if (!fWhole) {
    Result& r = fR[(size_t)fAt];
    if (r.state != Result::Done) {
      r.says.push_back(fPress.empty() ? "Fortuan stopped while it opened" : "Fortuan stopped after: " + fPress);
      r.state = Result::Done;
    }
    (void)code;
    if (fAt + 1 < (int)fR.size()) return launch(fAt + 1);  // the rest of the set, in a new one
  }
  if (fA.sound()) fA.sound()->lend(false);
  Json j = Json::object(), L = Json::array();
  for (const Result& r : fR) { Json q = Json::object(); q.set("path", r.path).set("fine", r.says.empty()); L.push(std::move(q)); }
  j.set("set", fSet).set("when", (double)std::time(nullptr)).set("look", (double)toLook()).set("songs", std::move(L));
  frame::writeFileAtomic(lastFile(fA), j.dump());
  if (onChange) onChange();
  const int n = toLook();
  if (rest::findSheet("rehearsal")) return;  // it says so itself
  fA.ui().notify("rehearsal", n ? "Rehearsal: " + std::to_string(n) + (n == 1 ? " song" : " songs") + " to look at" : "Rehearsal: every song is fine", n ? 2 : 1, {{"Show", [a = &fA] { if (!rest::findSheet("rehearsal")) openRehearsal(*a); }}}, 10);
}

void Run::frame() {
  if (!fS) return;
  if (fA.arrangement()->playing() || fA.arrangement()->recording()) return stop("Stopped because you play");
  std::vector<std::string> v;
  bool ended = false;
  int code = 0;
  {
    std::lock_guard<std::mutex> g(fS->m);
    v.swap(fS->lines);
    ended = fS->ended;
    code = fS->code;
  }
  for (const std::string& l : v) line(l);
  if (ended) return over(code);
  if (!v.empty() && onChange) onChange();
}

std::string Run::last(AppCore& a, const std::string& set, bool& fine) {
  fine = true;
  std::string text;
  if (!frame::readFile(lastFile(a), &text)) return {};
  const Json j = Json::parse(text);
  if (j.get("set") != set) return {};
  const int n = (int)j.getNum("look"), days = (int)((std::time(nullptr) - j.getNum("when")) / 86400);
  fine = n == 0;
  const std::string when = days <= 0 ? "today" : days == 1 ? "a day ago" : std::to_string(days) + " days ago";
  return (n ? std::to_string(n) + (n == 1 ? " song" : " songs") + " to look at, " : std::string("fine, ")) + when;
}

}  // namespace rehearse

// ============================================================================================ the window

namespace {
constexpr float kW = 440, kRow = 24, kLine = 17;

class RehearsalSheet : public rest::Sheet {
 public:
  explicit RehearsalSheet(AppCore& a) : Sheet("Rehearsal", kW), fA(a) {
    fScroll = body->add<ui::ScrollView>();
    fList = fScroll->content()->add<rest::Paint>([this](SkCanvas* c, const SkRect& b, const ui::Ctx& x) { draw(c, b, x); }, 10);
    View* f = body->add<View>();
    f->row().alignItems(1).gap(8);
    fSay = f->add<ui::Label>("", 1, ui::Label::Lab);
    fSay->lines(2).grow().shrink(1);
    fGo = f->add<ui::Button>("Start", [this] {
      rehearse::Run& r = fA.setList().rehearsal();
      if (r.on()) return r.stop("Stopped");
      const SetList& s = fA.setList();
      r.start(s.names()[(size_t)s.set()], s.songs());
    });
    note->setHidden(true);
    fA.setList().rehearsal().onChange = [this] { sync(); };
    sync();
  }
  ~RehearsalSheet() override { if (SetList* s = fA.setListIf()) s->rehearsal().onChange = nullptr; }

  void sync() {
    const rehearse::Run& r = fA.setList().rehearsal();
    float h = 0;
    for (const auto& s : r.results()) h += kRow + kLine * (float)s.says.size();
    h = std::max(h, kRow);
    fList->height(h);
    const float most = std::min(h, std::max(80.f, fA.ui().size().height() - 220));
    fScroll->height(most);
    fScroll->relayout();
    fList->invalidate();
    fGo->setText(r.on() ? "Stop" : r.results().empty() ? "Start" : "Again");
    const int all = (int)r.results().size(), n = r.toLook();
    int done = 0;
    for (const auto& s : r.results()) done += s.state == rehearse::Result::Done;
    fSay->setText(r.on() ? "Plays your set silently, with random presses. " + std::to_string(done) + " of " + std::to_string(all)
                  : !r.said().empty() ? r.said()
                  : !all ? "Plays your set silently, with random presses, and says what may go wrong"
                  : n ? std::to_string(n) + " of " + std::to_string(all) + " songs to look at" : "Every song is fine");
  }

 private:
  void draw(SkCanvas* c, const SkRect& b, const ui::Ctx& x) {
    float y = b.top();
    for (const auto& s : fA.setList().rehearsal().results()) {
      const bool done = s.state == rehearse::Result::Done, plays = s.state == rehearse::Result::Plays;
      SkPaint dot;
      dot.setAntiAlias(true);
      dot.setColor(!s.says.empty() ? x.th.warn : done ? x.th.ok : plays ? x.th.accent : x.th.lab);
      if (!done && s.says.empty() && !plays) { dot.setStyle(SkPaint::kStroke_Style); dot.setStrokeWidth(1); }
      c->drawCircle(b.left() + 8, y + kRow / 2, 4.5f, dot);
      rest::drawText(c, x, s.name, b.left() + 24, y + kRow / 2 + 4.5f, 13, x.th.ink);
      const std::string say = plays ? "plays" : !done ? "" : s.load >= 0 ? std::to_string((int)s.load) + " % at most" : "";
      rest::drawText(c, x, say, b.right() - 6, y + kRow / 2 + 4.5f, 12, x.th.mut, true);
      y += kRow;
      for (const std::string& w : s.says) {
        rest::drawText(c, x, w, b.left() + 24, y + 9, 12, x.th.warn);
        y += kLine;
      }
    }
  }
  AppCore& fA;
  ui::ScrollView* fScroll = nullptr;
  rest::Paint* fList = nullptr;
  ui::Label* fSay = nullptr;
  ui::Button* fGo = nullptr;
};
}  // namespace

void openRehearsal(AppCore& app) {
  if (rest::Sheet* s = rest::findSheet("rehearsal")) { s->close(); return; }
  rest::openSheet(app, "rehearsal", std::make_unique<RehearsalSheet>(app));
}

}  // namespace fn
