// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: see scorer.h.
#include "video/scorer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/resources.h"
#include "files/files.h"
#include "frame/frame.h"
#include "song/song.h"
#include "timing/auto_warp.h"
#include "video/film_row.h"
#include "video/mix_in.h"
#include "video/picture.h"
#include "video/steps.h"
#include "yoga/Yoga.h"

namespace fn::video {
namespace fs = std::filesystem;
using fm::Value;
using ui::MenuItem;

namespace {
fs::path P(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string U(const fs::path& p) { const auto s = p.u8string(); return {s.begin(), s.end()}; }
bool there(const std::string& p) { std::error_code ec; return !p.empty() && fs::is_regular_file(P(p), ec); }

// asks for the next frame while something is under way (an export); it draws nothing
class Pump : public ui::View {
 public:
  explicit Pump(std::function<bool()> f) : fF(std::move(f)) { width(0).height(0); YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute); outset = 0; }
  bool tick(double) override { return fF && fF(); }
  bool hitSelf(SkPoint) const override { return false; }
  std::function<bool()> fF;
};

// a small picture of a shot: its first frame and its middle, to find it again in another version of the film
std::vector<Shot> shotsOf(const std::string& path, const std::vector<double>& cuts, double dur, double fps, std::atomic<float>& progress, float from, float to, const std::atomic<bool>& stop, std::string& err) {
  std::vector<Shot> r;
  auto src = openVideo(path, err, &stop);
  if (!src) return r;
  for (size_t i = 0; i <= cuts.size() && !stop; ++i) {
    Shot s;
    s.a = i ? cuts[i - 1] : 0;
    s.b = i < cuts.size() ? cuts[i] : dur;
    for (double t : {s.a + 1.5 / fps, s.a + std::min(0.5, (s.b - s.a) / 2)}) {  // both near its start: an editor mostly shortens the end
      Frame f;
      if (!src->frame(std::min(t, s.b - 0.5 / fps), 64, 64, f) || f.w < 8 || f.h < 5) { s.look.insert(s.look.end(), 16 * 9 * 3, 0); continue; }
      for (int y = 0; y < 9; ++y)
        for (int x = 0; x < 16; ++x) {
          const int x0 = x * f.w / 16, x1 = std::max(x0 + 1, (x + 1) * f.w / 16), y0 = y * f.h / 9, y1 = std::max(y0 + 1, (y + 1) * f.h / 9);
          int sum[3] = {0, 0, 0}, n = 0;
          for (int q = y0; q < y1; ++q) for (int k = x0; k < x1; ++k, ++n) for (int j = 0; j < 3; ++j) sum[j] += f.rgba[(size_t)(q * f.w + k) * 4 + (size_t)j];
          for (int j = 0; j < 3; ++j) s.look.push_back((uint8_t)(sum[j] / std::max(1, n)));
        }
    }
    r.push_back(std::move(s));
    progress = from + (to - from) * (float)(i + 1) / (float)(cuts.size() + 1);
  }
  return r;
}
}  // namespace

struct Scorer::Export {
  std::unique_ptr<files::Exporter> ex;
  std::thread worker;
  std::atomic<float> done{0};
  std::atomic<bool> stop{false}, ended{false};
  bool ok = false, muxing = false;
  std::string film, wav, out, err;
  ~Export() { stop = true; if (worker.joinable()) worker.join(); std::error_code ec; if (!wav.empty()) fs::remove(P(wav), ec); }
};
struct Scorer::Next {
  std::string path;
  std::unique_ptr<Film> film;
  std::thread worker;
  std::atomic<float> done{0};
  std::atomic<bool> stop{false}, ended{false};
  std::vector<Shot> was, now;
  std::string err;
  ~Next() { stop = true; if (worker.joinable()) worker.join(); }
};

Scorer::Scorer(AppCore& app) : fApp(app) {
  ui::ArrangeScreen* A = app.arrangement();
  A->filmRow->scorer = this;
  A->filmHead->scorer = this;
  fSteps = A->filmBar->add<Steps>(*this);
  A->onHead = [this](double b) { playhead(b); };
  A->onSongChanged = [this, before = A->onSongChanged] { if (before) before(); songChanged(); };
  installCommands();
  songChanged();
}
Scorer::~Scorer() {
  fNext.reset();
  fExport.reset();
  fFilm.reset();
  ui::ArrangeScreen* A = fApp.arrangement();
  if (!A) return;
  A->onHead = nullptr;
  A->filmRow->scorer = nullptr;
  A->filmHead->scorer = nullptr;
  if (fPicture) fApp.ui().closeLayer(fPicture);
  A->filmBar->clearChildren();
}

bool Scorer::playing() const { return fApp.arrangement()->playing(); }

// ============================================================================================ the song and its film

void Scorer::write(const char* label) {
  song::Song* S = fApp.arrangement()->song();
  if (!S) return;
  sc.sort();
  keep(*S, sc, label);
  fSeen = S->value().get("video");
  fApp.arrangement()->edited(false);
  changed();
}

void Scorer::changed() {
  ui::ArrangeScreen* A = fApp.arrangement();
  A->filmRow->sync();
  A->filmRow->invalidate();
  A->filmHead->clock();
  A->filmHead->invalidate();
  A->timeline()->invalidate();
  fSteps->refresh();
  if (fPicture) fPicture->refresh();
}

std::string Scorer::find(const std::string& path) const {  // where it was, else beside the song
  if (there(path)) return path;
  const song::Song* S = fApp.arrangement()->song();
  if (!S || S->path.empty() || path.empty()) return "";
  size_t at = path.find_last_of("/\\");
  const std::string near_ = U(P(S->path).parent_path() / P(path.substr(at == std::string::npos ? 0 : at + 1)));
  return there(near_) ? near_ : "";
}

void Scorer::songChanged() {
  ui::ArrangeScreen* A = fApp.arrangement();
  song::Song* S = A->song();
  const Value v = S ? S->value().get("video") : Value();
  const bool other = (const void*)S != fSong;
  if (other) { fSong = S; picked.clear(); fits.clear(); fNext.reset(); fAdding.clear(); }
  if (other || !v.sameNode(fSeen)) {
    fSeen = v;
    const bool had = sc.on;
    sc = Score::of(v);
    if (sc.on && (other || !had)) fShown = true;
    if (sc.moment(picked) < 0 && sc.need(picked) < 0) picked.clear();
    if (fAdding.empty() && sc.path != fFilmPath) load(sc.on ? sc.path : "");
  }
  const bool on = fShown && S;
  A->filmBar->setHidden(!on);
  A->showFilmRow(on && sc.on);
  if (fPicture && !sc.on) showPicture(false);
  if (S) fNow = secOf(A->beatNow());
  changed();
}

void Scorer::load(const std::string& path) {
  fFilm.reset();
  fApp.arrangement()->filmRow->otherFilm();
  fFilmPath = path;
  const std::string at = find(path);
  if (at.empty()) return;
  fFilm = std::make_unique<Film>(at, [this] { fApp.host().wakeFromThread(); });
  hook(fFilm.get());
  if (fPicture == nullptr) fFilm->rest(false);
}

void Scorer::hook(Film* f) {
  f->onReady = [this, f] {
    if (!f->error().empty()) {
      const std::string why = f->error();
      fAdding.clear();
      fFilm.reset();
      fApp.ui().notify("Could not open film: " + why, 3);
      changed();
      return;
    }
    if (!fAdding.empty()) {
      const Info& i = f->info();
      const bool again = sc.on;  // the same film from another place, or another one: what was marked stays
      sc.on = true;
      sc.path = fFilmPath;
      sc.name = U(P(fFilmPath).filename());
      sc.dur = i.dur;
      sc.fps = i.fps > 0 ? i.fps : 25;
      sc.w = i.w;
      sc.h = i.h;
      sc.tc = i.tc;
      sc.sound = i.sound;
      for (Moment& m : sc.moments) m.s = std::min(m.s, sc.dur);
      for (Need& n : sc.needs) { n.b = std::min(n.b, sc.dur); n.a = std::min(n.a, n.b); }
      sc.cuts.erase(std::remove_if(sc.cuts.begin(), sc.cuts.end(), [this](double c) { return c >= sc.dur; }), sc.cuts.end());
      fAdding.clear();
      write(again ? "Other film" : "Add film");
      songChanged();
      showPicture(true);
      if (!again) if (ui::ArrangeScreen* A = fApp.arrangement(); beatOf(sc.dur) > A->view().x0 + A->timeline()->frame().width() / A->view().ppb) A->showBeats(0, beatOf(sc.dur));
      if (sc.cuts.empty()) f->findCuts();
    }
    changed();
  };
  f->onFrame = [this] { if (fPicture) fPicture->frameCame(); };
  f->onStrip = [this] { fApp.arrangement()->filmRow->invalidate(); };
  f->onCuts = [this, f] {
    if (f->cutsProgress() < 1) { fSteps->refresh(); return; }
    std::vector<double> c;
    for (const Cut& q : f->cuts()) c.push_back(q.at);
    const bool same = c.size() == sc.cuts.size() && std::equal(c.begin(), c.end(), sc.cuts.begin(), [](double a, double b) { return std::fabs(a - b) < 1e-4; });
    if (same) { changed(); return; }
    sc.cuts = std::move(c);
    if (song::Song* S = fApp.arrangement()->song(); S && S->undoLabel() == "Add film") S->amendNext();  // one step with the film
    write("Find cuts");
  };
}

void Scorer::choose() {
  if (!fApp.arrangement()->song()) { fApp.ui().notify("Open a song first", 0); return; }
  fApp.host().openFileDialog([this](std::vector<std::string> p) { if (!p.empty()) open(p[0]); });
}

// A film of 16 seconds, drawn for this (tools/native-app/make_practice_film.py). What is known of it stands here, so the song
// has all of it at once
namespace {
constexpr const char* kPractice = "Practice film.mp4";
constexpr double kPracticeCuts[] = {4, 8, 11};
}  // namespace
bool Scorer::practiceFilm(const std::string& path) { return U(P(path).filename()) == kPractice; }

void Scorer::practice() {
  song::Song* S = fApp.arrangement()->song();
  if (!S) { fApp.ui().notify("Open a song first", 0); return; }
  const res::Blob* b = res::find("video/practice.mp4");
  const std::string dir = fApp.host().settingsDir(), at = U(P(dir) / kPractice);
  std::error_code ec;
  if (b && (!there(at) || fs::file_size(P(at), ec) != b->size)) {
    fs::create_directories(P(dir), ec);
    std::ofstream f(P(at), std::ios::binary);
    f.write((const char*)b->data, (std::streamsize)b->size);
  }
  if (!there(at)) { fApp.ui().notify("Practice film cannot be written to disk", 3); return; }
  sc = Score();
  sc.on = true;
  sc.path = at;
  sc.name = "Practice film";
  sc.dur = 16;
  sc.fps = 25;
  sc.w = 640;
  sc.h = 360;
  sc.sound = true;
  sc.cuts.assign(std::begin(kPracticeCuts), std::end(kPracticeCuts));
  fShown = true;
  step = Step::Film;
  picked.clear();
  fAdding.clear();
  write("Add film");
  load(at);
  songChanged();
  showPicture(true);
  ui::ArrangeScreen* A = fApp.arrangement();
  if (beatOf(sc.dur) > A->view().x0 + A->timeline()->frame().width() / A->view().ppb) A->showBeats(0, beatOf(sc.dur));
}

void Scorer::open(const std::string& path) {
  song::Song* S = fApp.arrangement()->song();
  if (!S) { fApp.ui().notify("Open a song first", 0); return; }
  if (!isVideoFile(path)) { fApp.ui().notify("That is not a film. MP4 and MOV work everywhere", 2); return; }
  fShown = true;
  fAdding = path;
  load(path);
  if (!fFilm) { fAdding.clear(); fApp.ui().notify("Film is not there any more", 2); }
  songChanged();
}

void Scorer::close() {
  sc = Score();
  picked.clear();
  fits.clear();
  write("Remove film");
  songChanged();
}

void Scorer::searchCuts() { if (fFilm && fFilm->ready()) { fFilm->findCuts(); fSteps->refresh(); } }

void Scorer::startHere() {
  sc.at = std::max(0.0, secOf(fApp.arrangement()->beatNow()) + sc.at);
  write("Film starts here");
  playhead(fApp.arrangement()->beatNow());
}

void Scorer::addSound() {
  if (!fFilm || !fFilm->ready()) return;
  fApp.ui().notify("Reading film's sound…", 0);
  fFilm->readSound([this](Film::Sound&& w) {
    ui::ArrangeScreen* A = fApp.arrangement();
    song::Song* S = A->song();
    if (!S || !w.err.empty() || w.L.empty()) { fApp.ui().notify("Could not read film's sound" + (w.err.empty() ? std::string() : ": " + w.err), 3); return; }
    files::Pcm p;
    p.L = std::move(w.L);
    p.R = std::move(w.R);
    p.sr = w.rate;
    const size_t steps = S->history().undoSteps().size();
    std::string err;
    const bool warp = std::exchange(A->autoWarp, false);  // it has to stay as it is
    const std::string id = fApp.fileServices().placePcm(p, "Film sound", -1, S->tempo.beatOf(sc.at), err);
    A->autoWarp = warp;
    if (id.empty()) { fApp.ui().notify("Could not add film's sound: " + err, 3); return; }
    S->setMixValue(A->selTrack, "film", Value::boolean(true));
    S->squashSince(steps, "Add film's sound");
    A->edited(true);
  });
}

// ============================================================================================ time

double Scorer::beatOf(double s) const {
  const song::Song* S = fApp.arrangement()->song();
  return S ? S->tempo.beatOf(sc.at + s) : 0;
}
double Scorer::secOf(double beat) const {
  const song::Song* S = fApp.arrangement()->song();
  return S ? S->tempo.secOf(beat) - sc.at : 0;
}
void Scorer::go(double s) { fApp.arrangement()->locate(std::max(0.0, beatOf(s))); }

double Scorer::offBeat(const Moment& m) const {
  const song::Song* S = fApp.arrangement()->song();
  if (!S) return 0;
  const double b = beatOf(m.s), near_ = ask.bars && m.must ? S->sigs.nearestBar(b) : std::round(b);
  return (S->tempo.secOf(b) - S->tempo.secOf(near_)) * 1000;
}

void Scorer::playhead(double beat) {
  if (!sc.on || !fShown) return;
  fNow = secOf(beat);
  if (fPicture) fPicture->playhead();
  fApp.arrangement()->filmHead->clock();
}

// ============================================================================================ moments

void Scorer::pick(const std::string& id) { if (id != picked) { picked = id; changed(); } }

std::string Scorer::addMoment(Kind k, double s, bool must) {
  if (!sc.on) return "";
  Moment m;
  m.id = newId();
  m.kind = k;
  m.s = std::clamp(s, 0.0, sc.dur);
  if (k == Kind::Silence) m.len = std::min(1.0, std::max(0.1, sc.dur - m.s));
  m.must = must;
  sc.moments.push_back(m);
  picked = m.id;
  write("Add moment");
  return m.id;
}

void Scorer::tap() {
  if (!sc.on || fNow < 0 || fNow > sc.dur) return;
  addMoment(Kind::Action, playing() ? fNow : sc.frame(fNow));
  if (playing()) { picked.clear(); changed(); }  // the next one follows soon: the tools stay as they are
}

void Scorer::momentsFromCuts() {
  int n = 0;
  for (double c : sc.cuts) {
    if (std::any_of(sc.moments.begin(), sc.moments.end(), [c](const Moment& m) { return std::fabs(m.s - c) < 0.02; })) continue;
    Moment m;
    m.id = newId();
    m.kind = Kind::Cut;
    m.s = c;
    sc.moments.push_back(m);
    ++n;
  }
  if (n) write("Moments from cuts");
}

void Scorer::setMoment(const Moment& m, const char* label) {
  const int i = sc.moment(m.id);
  if (i < 0) return;
  sc.moments[(size_t)i] = m;
  write(label);
}

void Scorer::remove(const std::string& id) {
  if (const int i = sc.moment(id); i >= 0) sc.moments.erase(sc.moments.begin() + i);
  else if (const int n = sc.need(id); n >= 0) sc.needs.erase(sc.needs.begin() + n);
  else return;
  if (picked == id) picked.clear();
  write("Delete");
}

void Scorer::riser(const std::string& id, double beats) {
  ui::ArrangeScreen* A = fApp.arrangement();
  song::Song* S = A->song();
  const int i = sc.moment(id);
  if (!S || i < 0) return;
  const double end = beatOf(sc.moments[(size_t)i].s), from = std::max(0.0, end - beats), len = S->tempo.span(from, end);
  if (len < 0.2) { fApp.ui().notify("There is no room before this moment", 2); return; }
  // noise through a band that opens, two tones that climb two octaves, both louder and faster to the end
  files::Pcm p;
  p.sr = 48000;
  const size_t n = (size_t)std::llround(len * p.sr), out = 96;
  p.L.resize(n);
  p.R.resize(n);
  uint32_t r[2] = {0x1234567u, 0x7654321u};
  double low[2] = {0, 0}, band[2] = {0, 0}, ph = 0, ph2 = 0;
  for (size_t k = 0; k < n; ++k) {
    const double u = (double)k / (double)n, hz = 110 * std::pow(4, u * u), f = 2 * std::sin(3.14159265 * std::min(9000.0, 250 * std::pow(30, u)) / p.sr);
    ph += hz / p.sr;
    ph2 += hz * 1.503 / p.sr;
    const double wob = 0.75 + 0.25 * std::sin(6.2831853 * (2 * u + 14 * u * u * u) * len / 2);
    const double tone = 0.5 * std::sin(6.2831853 * ph) + 0.35 * std::sin(6.2831853 * ph2) + 0.2 * std::sin(12.5663706 * ph);
    const double g = 0.5 * std::pow(u, 1.7) * (n - k < out ? (double)(n - k) / out : 1);
    for (int c = 0; c < 2; ++c) {
      r[c] = r[c] * 1664525u + 1013904223u;
      const double white = (double)(r[c] >> 8) / 8388608.0 - 1;
      low[c] += f * band[c];
      band[c] += f * (white - low[c] - 0.7 * band[c]);
      (c ? p.R : p.L)[k] = (float)(g * (0.8 * band[c] + 0.45 * tone * wob));
    }
  }
  int track = -1;
  for (size_t t = 0; t < S->tracks.size(); ++t) if (S->tracks[t].film && S->tracks[t].name == "Risers") track = (int)t;
  const size_t steps = S->history().undoSteps().size();
  std::string err;
  const bool warp = std::exchange(A->autoWarp, false);
  const std::string clip = fApp.fileServices().placePcm(p, track < 0 ? "Risers" : "Riser", track, from, err);
  A->autoWarp = warp;
  if (clip.empty()) { fApp.ui().notify("Could not make riser: " + err, 3); return; }
  S->setMixValue(A->selTrack, "film", Value::boolean(true));
  S->squashSince(steps, "Riser");
  A->edited(true);
}

// ============================================================================================ tempo

FitAsk Scorer::hits(std::vector<int>* which) const {
  FitAsk q = ask;
  q.hits.clear();
  if (which) which->clear();
  for (size_t i = 0; i < sc.moments.size(); ++i) {
    q.hits.push_back({sc.at + sc.moments[i].s, sc.moments[i].must});
    if (which) which->push_back((int)i);
  }
  if (withCuts)
    for (double c : sc.cuts) {
      if (std::any_of(sc.moments.begin(), sc.moments.end(), [c](const Moment& m) { return std::fabs(m.s - c) < 0.02; })) continue;
      q.hits.push_back({sc.at + c, false});
      if (which) which->push_back(-1);
    }
  if (const song::Song* S = fApp.arrangement()->song()) { q.bar = S->sigs.list[0].barLen(); q.now = S->tempo.pts.back().bpm; }
  return q;
}
void Scorer::search() {
  fits = fitTempos(hits(&fitHits));
  changed();
}
void Scorer::take(double bpm) {
  song::Song* S = fApp.arrangement()->song();
  if (!S) return;
  const double s = fNow;
  if (!S->setTempoMap({song::TempoPt{0, bpm, false, 0}}, false, "Tempo for film")) return;
  fApp.arrangement()->edited(true);
  if (!playing()) go(s);  // the picture stays where it was
}
void Scorer::bend() {
  song::Song* S = fApp.arrangement()->song();
  if (!S) return;
  if (!sc.musts()) { fApp.ui().notify("Mark moments that must land first", 0); return; }
  const Bend b = bendTempo(hits(), S->tempo.pts.back().bpm);  // the tempo it has after the last change is the one it was bent from
  const double s = fNow;
  if (S->setTempoMap(b.pts, false, "Bend tempo to film")) fApp.arrangement()->edited(true);
  if (!playing()) go(s);
  if (b.pts.size() > 1) fApp.arrangement()->showTempoLane(true);
  if (b.missed) fApp.ui().notify((b.missed == 1 ? std::string("One must is") : std::to_string(b.missed) + " musts are") + " too far from a beat. Try another tempo", 2);
}
void Scorer::straight() {
  song::Song* S = fApp.arrangement()->song();
  if (S && S->tempo.on()) take(S->tempo.pts.back().bpm);
}

std::vector<Scorer::EditNote> Scorer::editNotes(size_t most) const {
  std::vector<EditNote> r;
  const song::Song* S = fApp.arrangement()->song();
  if (!S) return r;
  for (double c : sc.cuts) {
    if (r.size() >= most) break;
    if (std::any_of(sc.moments.begin(), sc.moments.end(), [c](const Moment& m) { return m.must && std::fabs(m.s - c) < 0.02; })) continue;
    const double b = beatOf(c), off = S->tempo.secOf(b) - S->tempo.secOf(std::round(b));
    if (std::fabs(off) * 1000 <= kLands || std::fabs(off) > 0.17) continue;
    r.push_back({c, std::max(1, (int)std::lround(std::fabs(off) * sc.fps)), off > 0});
  }
  return r;
}
std::string Scorer::say(const EditNote& n) const {
  return "Cut at " + sc.clock(n.s) + ": " + std::to_string(n.frames) + (n.frames == 1 ? " frame " : " frames ") + (n.earlier ? "earlier" : "later") + " would land";
}
void Scorer::copyNotes() {
  std::string t;
  for (const EditNote& n : editNotes(1000)) t += say(n) + "\n";
  if (t.empty()) return;
  fApp.host().setClipboardText(t);
  fApp.ui().notify("Notes copied", 1);
}

// ============================================================================================ takes

int Scorer::take() const {
  const song::Song* S = fApp.arrangement()->song();
  return S ? S->take() : 0;
}
void Scorer::useTake(int i) {
  ui::ArrangeScreen* A = fApp.arrangement();
  song::Song* S = A->song();
  if (!S || i == S->take()) return;
  if (const char* no = fApp.fileServices().recording() ? "Stop recording first." : S->noTakes()) { fApp.ui().notify(no, 0); return; }
  const double s = fNow;
  const song::TempoMap was = S->tempo;
  const bool fresh = !S->takeUsed(i);
  if (!S->useTake(i)) return;
  fits.clear();
  A->edited(true);
  if (!(was == S->tempo)) go(s);  // the film stays where it was
  const std::string name(1, (char)('A' + i));
  if (fresh) fApp.ui().notify("Take " + name + " begins as a copy. Change its music and tempo", 0);
  changed();
}

// ============================================================================================ sounds

void Scorer::setRoom(bool on) {
  sc.room = on;
  write(on ? "Room for speech" : "No room for speech");
}

std::string Scorer::addNeed(Sound k, double a, double b) {
  if (!sc.on) return "";
  Need n;
  n.id = newId();
  n.kind = k;
  n.a = std::clamp(a, 0.0, sc.dur);
  n.b = std::clamp(b, n.a, sc.dur);
  sc.needs.push_back(n);
  picked = n.id;
  write("Add sound");
  return n.id;
}
void Scorer::setNeed(const Need& n, const char* label) {
  const int i = sc.need(n.id);
  if (i < 0) return;
  sc.needs[(size_t)i] = n;
  write(label);
}

void Scorer::makeTracks() {
  ui::ArrangeScreen* A = fApp.arrangement();
  song::Song* S = A->song();
  if (!S) return;
  std::vector<Value> T;
  const Value was = S->value().get("tracks");
  for (size_t i = 0; i < was.size(); ++i) T.push_back(was.at(i));
  static const char* cols[] = {"#ff9a45", "#d9b04a", "#6fc48a", "#45c4d9"};
  int n = 0;
  for (int k = 0; k < 4; ++k) {  // music is what the song's own tracks are for
    const std::string name = soundName((Sound)k);
    if (std::any_of(S->tracks.begin(), S->tracks.end(), [&](const song::Track& t) { return t.film && t.name == name; })) continue;
    fm::ObjBuilder o;
    auto set = [&](const char* key, Value v) { o.set(fm::key(key), std::move(v)); };
    set("id", Value::str("t" + newId()));
    set("name", Value::str(name));
    set("kind", Value::str("audio"));
    set("color", Value::str(cols[k]));
    set("vol", Value::num(0.8));
    set("pan", Value::num(0));
    set("fx", fm::emptyArr());
    set("clips", fm::emptyArr());
    set("film", Value::boolean(true));
    T.push_back(o.build());
    ++n;
  }
  if (!n) { fApp.ui().notify("These tracks are there already", 0); return; }
  S->setSongKey("tracks", fm::makeArr(std::move(T)), "Tracks for film");
  A->edited(true);
}

// ============================================================================================ level and export

void Scorer::setLufs(double v) {
  sc.lufs = v;
  write("Loudness target");
}

double Scorer::exported() const {
  if (!fExport) return 0;
  return fExport->muxing ? 0.8 + 0.2 * fExport->done : 0.8 * fExport->ex->progress();
}

void Scorer::exportFilm() {
  if (!sc.on || !fFilm || fExport) return;
  std::string why;
  if (!canTakeMix(fFilm->path(), &why)) { fApp.ui().notify("Mix cannot go into this film: " + why, 3); return; }
  const fs::path p = P(fFilm->path());
  const std::string name = U(p.parent_path() / P(U(p.stem()) + " with music.mov"));
  fApp.host().saveFileDialog(name, [this](std::string out) { if (!out.empty()) exportFilm(out); });
}

void Scorer::exportFilm(const std::string& to) {
  ui::ArrangeScreen* A = fApp.arrangement();
  song::Song* S = A->song();
  if (!S || !fFilm || fExport || A->held()) return;
  if (A->playing()) A->stop();
  auto E = std::make_unique<Export>();
  std::error_code ec;
  const std::string work = U(fs::temp_directory_path(ec) / "fortuan-film");
  E->film = fFilm->path();
  E->out = to;
  if (fs::path e = P(to).extension(); e != ".mov") E->out += ".mov";
  E->wav = work + "/mix-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count() % 1000000) + ".wav";
  fs::create_directories(P(work), ec);
  files::ExportSettings q;
  q.format = files::Format::Wav;
  q.bits = 24;
  q.rate = 48000;
  q.range = "film";
  q.from = beatOf(0);
  q.to = std::max(q.from + 0.1, beatOf(sc.dur));
  q.tail = 0;
  q.lufs = sc.lufs;
  q.limiter = sc.lufs < 0;
  q.ceiling = sc.lufs <= -20 ? -2 : -1;
  q.report = false;
  E->ex = std::make_unique<files::Exporter>(*S, A->engine(), work);
  std::string err;
  if (!E->ex->start(q, E->wav, 0, err)) { fApp.ui().notify("Could not start export: " + err, 3); return; }
  fExport = std::move(E);
  auto step = [this]() -> bool {
    Export* e = fExport.get();
    if (!e) return false;
    if (!e->muxing) {
      e->ex->poll();
      if (e->ex->busy()) { fSteps->refresh(); return true; }
      if (!e->ex->ok()) {
        const std::string why = e->ex->summary();
        fExport.reset();
        fApp.ui().notify("Could not export: " + why, 3);
        changed();
        return false;
      }
      e->muxing = true;
      e->worker = std::thread([e, wake = [this] { fApp.host().wakeFromThread(); }] {
        e->ok = mixIntoFilm(e->film, e->wav, e->out, e->err, &e->done, &e->stop);
        e->ended = true;
        wake();
      });
    }
    fSteps->refresh();
    return !e->ended;
  };
  ui::View* pump = nullptr;
  for (auto& k : A->filmBar->children()) if (k->winId == "pump") pump = k.get();
  if (!pump) { pump = A->filmBar->add<Pump>(nullptr); pump->winId = "pump"; }
  static_cast<Pump*>(pump)->fF = step;
  pump->animate();
  changed();
}

std::string Scorer::cueText() const {
  const song::Song* S = fApp.arrangement()->song();
  std::string o = "Cue sheet\n" + sc.name + "\nLength " + sc.clock(sc.dur) + "\n\nNo.\tStart\tEnd\tLength\tMusic\tTrack\n";
  if (!S) return o;
  struct Cue { double a, b; std::string name, track; };
  std::vector<Cue> L;
  for (const song::Track& t : S->tracks) {
    if (t.film || t.bus || t.group || t.mute) continue;
    size_t first = L.size();
    for (const song::Clip& c : t.clips) {
      if (c.mute) continue;
      const double a = std::max(0.0, secOf(c.start)), b = std::min(sc.dur, secOf(c.start + c.len));
      if (b - a < 0.01) continue;
      // clips of one track that touch are one piece of music
      if (L.size() > first && a - L.back().b < 0.05) L.back().b = std::max(b, L.back().b);
      else L.push_back({a, b, c.name.empty() ? t.name : c.name, t.name});
    }
  }
  std::stable_sort(L.begin(), L.end(), [](const Cue& x, const Cue& y) { return x.a < y.a; });
  int n = 0;
  Score plain = sc;
  plain.tc = -1;  // a length has no time code
  for (const Cue& c : L) o += std::to_string(++n) + "\t" + sc.clock(c.a) + "\t" + sc.clock(c.b) + "\t" + plain.clock(c.b - c.a) + "\t" + c.name + "\t" + c.track + "\n";
  if (!sc.moments.empty()) o += "\nMoments\n";
  for (const Moment& m : sc.moments) o += sc.clock(m.s) + "\t" + kindName(m.kind) + (m.must ? ", must land" : "") + (m.name.empty() ? "" : "\t" + m.name) + "\n";
  if (const auto N = editNotes(1000); !N.empty()) { o += "\nFor the editor\n"; for (const EditNote& n : N) o += say(n) + "\n"; }
  if (!sc.needs.empty()) o += "\nSounds\n";
  for (const Need& q : sc.needs) o += sc.clock(q.a) + "\t" + sc.clock(q.b) + "\t" + soundName(q.kind) + "\t" + (q.done ? "done" : "open") + (q.name.empty() ? "" : "\t" + q.name) + "\n";
  return o;
}

void Scorer::cueSheet() {
  if (!sc.on) return;
  fApp.host().saveFileDialog(U(P(sc.name).stem()) + " cue sheet.txt", [this](std::string out) {
    if (out.empty()) return;
    std::ofstream f(P(out), std::ios::binary);
    const std::string t = cueText();
    f.write(t.data(), (std::streamsize)t.size());
    f.close();
    if (f) fApp.ui().notify("Cue sheet saved", 1); else fApp.ui().notify("Nothing can be written there", 3);
  });
}

// ============================================================================================ a new cut

double Scorer::compared() const {
  if (!fNext) return 0;
  return fNext->worker.joinable() ? 0.7 + 0.3 * fNext->done : 0.7 * std::max(0.0, fNext->film->cutsProgress());
}
void Scorer::newCut() {
  if (!sc.on || fNext) return;
  fApp.host().openFileDialog([this](std::vector<std::string> p) { if (!p.empty()) newCut(p[0]); });
}
void Scorer::newCut(const std::string& path) {
  if (!sc.on || fNext) return;
  if (!isVideoFile(path) || !there(path)) { fApp.ui().notify("That is not a film. MP4 and MOV work everywhere", 2); return; }
  if (!fFilm || !fFilm->ready()) { fApp.ui().notify("Film of now is not there, so nothing can be compared. Use Find film first", 3); return; }
  std::error_code ec;
  if (fs::equivalent(P(path), P(fFilm->path()), ec)) { fApp.ui().notify("That is film of now", 0); return; }
  fNext = std::make_unique<Next>();
  Next* n = fNext.get();
  n->path = path;
  n->film = std::make_unique<Film>(path, [this] { fApp.host().wakeFromThread(); });
  n->film->rest(true);
  n->film->onReady = [this, n] {
    if (!n->film->error().empty()) { const std::string e = n->film->error(); fNext.reset(); fApp.ui().notify("Could not open film: " + e, 3); changed(); return; }
    n->film->findCuts();
  };
  n->film->onCuts = [this, n] { if (n->film->cutsProgress() >= 1 && !n->worker.joinable()) newCutReady(); else fSteps->refresh(); };
  changed();
}

void Scorer::newCutReady() {
  Next* n = fNext.get();
  std::vector<double> c;
  for (const Cut& q : n->film->cuts()) c.push_back(q.at);
  n->worker = std::thread([n, c, old = fFilm->path(), cuts = sc.cuts, dur = sc.dur, fps = sc.fps, info = n->film->info(), wake = [this] { fApp.host().wakeFromThread(); }] {
    n->was = shotsOf(old, cuts, dur, fps, n->done, 0, 0.5f, n->stop, n->err);
    if (n->err.empty()) n->now = shotsOf(n->path, c, info.dur, info.fps > 0 ? info.fps : 25, n->done, 0.5f, 1, n->stop, n->err);
    n->ended = true;
    wake();
  });
}

void Scorer::newCutDone() {
  Next* n = fNext.get();
  if (n->was.empty() || n->now.empty()) {
    const std::string e = n->err;
    fNext.reset();
    fApp.ui().notify("Could not compare films" + (e.empty() ? std::string() : ": " + e), 3);
    changed();
    return;
  }
  const std::vector<Match> M = matchShots(n->was, n->now);
  int same = 0, went = 0, gone = 0, fresh = 0;
  for (const Match& m : M) {
    if (m.from < 0) ++fresh;
    else if (m.to < 0) ++gone;
    else if (std::fabs(n->was[(size_t)m.from].a - n->now[(size_t)m.to].a) < 0.02) ++same;
    else ++went;
  }
  auto shots = [](int k) { return std::to_string(k) + (k == 1 ? " shot" : " shots"); };
  const std::string body = shots(same) + " where they were, " + std::to_string(went) + " moved, " + std::to_string(gone) + " gone, " + std::to_string(fresh) +
                           " new.\n\nMoments, sounds and clips on film tracks go to their new places. What belongs to a shot that is gone is muted or left out. Music stays: open Tempo afterwards.";
  ui::openDialog(fApp.ui(), "New cut", body, {"Cancel", "Take new cut"}, [this, M](int b) {
    if (!fNext) return;
    std::unique_ptr<Next> n = std::move(fNext);
    ui::ArrangeScreen* A = fApp.arrangement();
    song::Song* S = A->song();
    if (b != 1 || !S) { changed(); return; }
    auto to = [&](double s) { return moved(s, n->was, n->now, M); };
    const Score old = sc;
    const Info& i = n->film->info();
    sc.path = n->path;
    sc.name = U(P(n->path).filename());
    sc.dur = i.dur;
    sc.fps = i.fps > 0 ? i.fps : 25;
    sc.w = i.w;
    sc.h = i.h;
    sc.tc = i.tc;
    sc.sound = i.sound;
    sc.cuts.clear();
    for (size_t k = 1; k < n->now.size(); ++k) sc.cuts.push_back(n->now[k].a);
    sc.moments.clear();
    for (Moment m : old.moments) if (const double s = to(m.s); s >= 0) { m.s = s; sc.moments.push_back(m); }
    sc.needs.clear();
    for (Need q : old.needs) if (const double s = to(q.a); s >= 0) { q.b = std::min(sc.dur, s + q.b - q.a); q.a = s; sc.needs.push_back(q); }
    sc.mood.clear();
    for (Mood q : old.mood) if (const double s = to(q.s); s >= 0) { q.s = s; sc.mood.push_back(q); }
    sc.sort();
    // the clips on tracks that stay with the film
    std::vector<Value> T;
    const Value was = S->value().get("tracks");
    for (size_t t = 0; t < was.size(); ++t) {
      Value v = was.at(t);
      if (t < S->tracks.size() && S->tracks[t].film) {
        std::vector<Value> C;
        const Value L = v.get("clips");
        for (size_t c = 0; c < L.size(); ++c) {
          Value k = L.at(c);
          const double start = k.get("start").isNum() ? k.get("start").num() : 0, len = k.get("len").isNum() ? k.get("len").num() : 1;
          const double a = S->tempo.secOf(start) - old.at, z = S->tempo.secOf(start + len) - old.at;
          const bool whole = z - a > old.dur * 0.8;  // the old film's own sound
          const double s = whole ? -1 : to(std::max(0.0, a));
          if (s >= 0) {
            const double b0 = S->tempo.beatOf(sc.at + s);
            k = fm::objWith(k, fm::key("start"), Value::num(b0));
            k = fm::objWith(k, fm::key("len"), Value::num(std::max(1 / 64.0, S->tempo.beatOf(sc.at + s + z - a) - b0)));
          } else k = fm::objWith(k, fm::key("mute"), Value::boolean(true));
          C.push_back(k);
        }
        v = fm::objWith(v, fm::key("clips"), fm::makeArr(std::move(C)));
      }
      T.push_back(v);
    }
    const size_t steps = S->history().undoSteps().size();
    S->setSongKey("tracks", fm::makeArr(std::move(T)), "New cut");
    keep(*S, sc, "New cut");
    if (S->history().undoSteps().size() > steps + 1) S->squashSince(steps, "New cut");
    fits.clear();
    A->edited(true);
    songChanged();
  });
}

// ============================================================================================ the steps

void Scorer::setStep(Step s) {
  step = s;
  tools = true;
  if (sc.moment(picked) >= 0 && s != Step::Moments) picked.clear();
  if (sc.need(picked) >= 0 && s != Step::Sounds) picked.clear();
  if (s != Step::Moments) drawMood = false;
  if (s == Step::Tempo && fits.empty() && !sc.moments.empty()) fits = fitTempos(hits(&fitHits));
  changed();
}

StepState Scorer::state(Step s) const {
  if (!sc.on) return StepState::Todo;
  switch (s) {
    case Step::Film: return missing() ? StepState::Asks : StepState::Done;
    case Step::Moments: return sc.moments.empty() ? StepState::Todo : StepState::Done;
    case Step::Tempo:
      if (!sc.musts()) return StepState::Todo;
      return std::all_of(sc.moments.begin(), sc.moments.end(), [this](const Moment& m) { return !m.must || std::fabs(offBeat(m)) <= kLands; }) ? StepState::Done : StepState::Asks;
    case Step::Sounds: return sc.needs.empty() ? StepState::Todo : sc.open() ? StepState::Asks : StepState::Done;
    default: return StepState::Todo;
  }
}

std::string Scorer::count(Step s) const {
  if (!sc.on) return "";
  char t[32];
  switch (s) {
    case Step::Film: std::snprintf(t, sizeof t, "%d:%02d", (int)sc.dur / 60, (int)sc.dur % 60); return t;
    case Step::Moments: return sc.moments.empty() ? "" : std::to_string(sc.moments.size());
    case Step::Tempo: { const song::Song* S = fApp.arrangement()->song(); if (!S) return ""; std::snprintf(t, sizeof t, "%.5g", S->tempo.pts.back().bpm); return t; }
    case Step::Sounds: return sc.needs.empty() ? "" : std::to_string(sc.needs.size() - (size_t)sc.open()) + "/" + std::to_string(sc.needs.size());
    case Step::Level: if (sc.lufs >= 0) return ""; std::snprintf(t, sizeof t, "%.0f", sc.lufs); return t;
    default: return "";
  }
}

void Scorer::show(bool on) {
  fShown = on;
  songChanged();
  if (!on) showPicture(false);
}

void Scorer::showPicture(bool on) {
  if (on == (fPicture != nullptr)) return;
  if (!on) {
    Picture* p = fPicture;
    fPicture = nullptr;
    fApp.ui().closeLayer(p);
    if (fFilm) fFilm->want(std::clamp(fNow, 0.0, sc.dur), false, 64, 36);
  } else if (sc.on) {
    fPicture = Picture::open(*this);
    fPicture->playhead();
  }
  changed();
}

std::vector<MenuItem> Scorer::menu(const std::string& id) {
  std::vector<MenuItem> v;
  auto add = [&](std::string l, std::function<void()> f, bool check = false, bool on = false) -> MenuItem& {
    MenuItem m;
    m.label = std::move(l);
    m.run = std::move(f);
    m.check = check;
    m.checked = on;
    v.push_back(std::move(m));
    return v.back();
  };
  auto name = [this, id](const std::string& now, std::function<void(const std::string&)> put) { ui::askText(fApp.ui(), "Name", now, std::move(put)); };
  if (const int i = sc.moment(id); i >= 0) {
    Moment m = sc.moments[(size_t)i];
    add("Must Land", [this, m]() mutable { m.must = !m.must; setMoment(m, m.must ? "Must land" : "Nice to land"); }, true, m.must);
    add("Name…", [name, this, m] { name(m.name, [this, m](const std::string& t) mutable { m.name = t; setMoment(m, "Name moment"); }); });
    MenuItem& k = add("Kind", nullptr);
    for (int q = 0; q < kKinds; ++q) {
      MenuItem o;
      o.label = kindName((Kind)q);
      o.check = true;
      o.checked = (int)m.kind == q;
      o.run = [this, m, q]() mutable { m.kind = (Kind)q; if (m.kind == Kind::Silence && m.len <= 0) m.len = 1; setMoment(m, "Kind of moment"); };
      k.kids.push_back(std::move(o));
    }
    add("-", nullptr);
    MenuItem& r = add("Riser to Here", nullptr);
    for (int bars : {1, 2, 4}) { MenuItem o; o.label = std::to_string(bars) + (bars == 1 ? " Bar" : " Bars"); o.run = [this, id, bars] { const song::Song* S = fApp.arrangement()->song(); riser(id, bars * (S ? S->sigs.at(beatOf(0)).barLen() : 4)); }; r.kids.push_back(std::move(o)); }
    add("-", nullptr);
    add("Delete", [this, id] { remove(id); }).danger = true;
    return v;
  }
  if (const int i = sc.need(id); i >= 0) {
    Need n = sc.needs[(size_t)i];
    add("Done", [this, n]() mutable { n.done = !n.done; setNeed(n, n.done ? "Sound done" : "Sound open"); }, true, n.done);
    add("Name…", [name, this, n] { name(n.name, [this, n](const std::string& t) mutable { n.name = t; setNeed(n, "Name sound"); }); });
    add("-", nullptr);
    add("Delete", [this, id] { remove(id); }).danger = true;
    return v;
  }
  add("Show Picture", [this] { showPicture(!pictureShown()); }, true, pictureShown());
  add("Other Film…", [this] { choose(); });
  add("New Cut…", [this] { newCut(); }).disabled = !sc.on || comparing();
  add("-", nullptr);
  add("Hide Film and Steps", [this] { show(false); });
  if (sc.on) add("Remove Film from Song", [this] { close(); }).danger = true;
  return v;
}

void Scorer::pump() {
  if (fFilm) fFilm->pump();
  if (fNext) {
    fNext->film->pump();
    if (fNext && fNext->ended) {
      fNext->ended = false;
      fNext->worker.join();
      newCutDone();
    }
  }
  if (fExport && fExport->ended) {
    std::unique_ptr<Export> e = std::move(fExport);
    e->worker.join();
    if (e->ok) fApp.ui().notify("Film saved with your mix: " + U(P(e->out).filename()), 1);
    else fApp.ui().notify("Could not write film: " + e->err, 3);
    changed();
  }
}

void Scorer::installCommands() {
  frame::Registry& R = fApp.frame().cmds;
  auto C = [&](const char* id, const char* title, const char* group, const char* kw, std::function<void()> run, std::function<bool()> checked = nullptr) {
    if (R.find(id)) return;
    frame::CommandDef d;
    d.id = id;
    d.title = title;
    d.group = group;
    d.keywords = kw;
    d.run = std::move(run);
    d.checked = std::move(checked);
    R.add(std::move(d));
  };
  auto film = [this] { if (!sc.on) fApp.ui().notify("Add a film first", 0); return sc.on; };
  C("video.open", "Add film…", "Film", "video movie picture trailer clip import score", [this] { choose(); });
  C("video.show", "Film and its steps", "Film", "video movie picture trailer music to picture score hit points", [this] { show(!fShown); }, [this] { return fShown; });
  C("video.picture", "Film picture", "Film", "video movie window screen", [this, film] { if (film()) showPicture(!pictureShown()); }, [this] { return pictureShown(); });
  C("video.moment", "Mark a moment in film here", "Film", "video hit point marker tap spotting", [this, film] { if (film()) tap(); });
  C("video.cuts", "Find cuts of film", "Film", "video scene detection shots", [this, film] { if (film()) searchCuts(); });
  C("video.fit", "Find tempo that fits film", "Film", "video bpm hit points match", [this, film] { if (film()) { setStep(Step::Tempo); search(); } });
  C("video.bend", "Bend tempo so musts land", "Film", "video bpm hit points tempo map", [this, film] { if (film()) bend(); });
  C("video.sound", "Add film's sound", "Film", "video audio dialogue speech track", [this, film] { if (film()) addSound(); });
  C("video.export", "Put mix into film…", "Film", "video export render movie", [this, film] { if (film()) exportFilm(); });
  C("video.cueSheet", "Cue sheet…", "Film", "video list television music rights", [this, film] { if (film()) cueSheet(); });
  C("video.practice", "Add practice film", "Film", "video movie example demo tutorial try", [this] { practice(); });
  C("video.room", "Room for speech", "Film", "video duck dialogue voice music lower", [this, film] { if (film()) setRoom(!sc.room); }, [this] { return sc.on && sc.room; });
  C("video.notes", "Copy notes for editor", "Film", "video cuts frames earlier later beat", [this, film] { if (film()) copyNotes(); });
  for (int i = 0; i < song::Song::kTakes; ++i) {
    static const char* const id[] = {"video.takeA", "video.takeB", "video.takeC"};
    static const char* const name[] = {"Music for film: Take A", "Music for film: Take B", "Music for film: Take C"};
    C(id[i], name[i], "Film", "video version alternative other music compare", [this, film, i] { if (film()) useTake(i); }, [this, i] { return sc.on && take() == i; });
  }
  C("video.newCut", "New cut of film…", "Film", "video conform reconform version edit", [this, film] { if (film()) newCut(); });
  C("video.lockTrack", "Selected track stays with film", "Film", "video lock seconds timecode tempo", [this] {
    ui::ArrangeScreen* A = fApp.arrangement();
    song::Song* S = A->song();
    if (!S || A->selTrack < 0 || A->selTrack >= (int)S->tracks.size()) return;
    const bool on = !S->tracks[(size_t)A->selTrack].film;
    S->setMixValue(A->selTrack, "film", on ? Value::boolean(true) : Value());
    A->edited(true);
    fApp.ui().notify(on ? "Its clips keep their place in film when the tempo changes" : "Its clips follow tempo again", 0);
  }, [this] {
    const song::Song* S = fApp.arrangement()->song();
    const int t = fApp.arrangement()->selTrack;
    return S && t >= 0 && t < (int)S->tracks.size() && S->tracks[(size_t)t].film;
  });
}

}  // namespace fn::video
