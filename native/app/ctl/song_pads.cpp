// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a song played from the pads (see song_pads.h).
#include "ctl/song_pads.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

#include "clipfx/audio.h"
#include "ctl/song_maker.h"
#include "frame/json.h"
#include "samples/library.h"

namespace fn::ctl {
namespace fs = std::filesystem;
using frame::Json;
using perform::Loop;

static std::string text(const fs::path& p) { const auto u = p.u8string(); return std::string(u.begin(), u.end()); }

static Json readJson(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return Json::parse(std::string(std::istreambuf_iterator<char>(f), {}));
}

std::shared_ptr<const Loop> readPadSong(const std::string& folder, std::string& err) {
  const fs::path dir = fs::u8path(folder);
  const Json s = readJson(dir / "song.json");
  const Json *at = s.find("loop"), *stems = s.find("stems"), *slices = s.find("slices"), *sections = s.find("sections");
  auto fail = [&](const std::string& t) { err = t; return nullptr; };
  if (!at || !stems || !slices || !sections || sections->a.empty() || stems->a.empty()) return fail("song.json can't be read");
  static const char* kinds[] = {"kick", "snare", "hat", "perc", "bass", "chord", "lead", "vocal", "fx"};
  auto kind = [&](const Json& j) { const std::string k = j.get("kind"); for (int i = 0; i < 9; ++i) if (k == kinds[i]) return i; return 8; };
  auto out = std::make_shared<Loop>();
  auto a = std::make_shared<perform::Stems>();
  out->name = s.get("name", text(dir.filename()));
  a->rate = at->getNum("sr", 44100);
  a->frames = (long long)at->getNum("samples");
  a->pre = (long long)at->getNum("preSamples");
  a->lead = (int)at->getNum("leadSamples");
  out->song.bpm = s.getNum("bpm", 120);
  out->song.len = sections->a[0].getNum("to") - sections->a[0].getNum("from");
  if (a->frames <= 0 || a->rate < 8000 || out->song.len <= 0 || out->song.bpm < 20 || stems->a.size() > (size_t)perform::Stage::STEMS) return fail("song.json can't be used");
  auto sound = [&](const std::string& file, perform::Sound& to) {
    clipfx::Buf b;
    if (file.empty() || !clipfx::readWav(text(dir / fs::u8path(file)), b) || b.ch.empty() || std::fabs(b.sr - a->rate) > .5) return false;
    to.l = std::move(b.ch[0]);
    if (b.ch.size() > 1) to.r = std::move(b.ch[1]);
    return true;
  };
  auto hold = [](const Json& j, int& h0, int& h1, bool& alike) {
    const Json* h = j.find("hold");
    if (!h || h->a.size() < 3) return false;
    h0 = (int)h->a[0].num(); h1 = (int)h->a[1].num(); alike = h->a[2].num() >= .6;
    return h1 > h0;
  };
  for (auto& x : stems->a) {
    a->stem.emplace_back();
    out->stemNames.push_back(x.get("id"));
    if (!sound(x.get("file"), a->stem.back())) return fail(x.get("file") + " can't be read");
  }
  for (auto& x : slices->a) {
    perform::Slice c;
    c.id = (int)x.getNum("id");
    c.stem = (int)(std::find(out->stemNames.begin(), out->stemNames.end(), x.get("stem")) - out->stemNames.begin());
    if (c.stem == (int)out->stemNames.size()) return fail("song.json has a part without a sound");
    c.kind = kind(x); c.note = (int)x.getNum("note", -1);
    c.at = x.getNum("from"); c.len = x.getNum("to") - c.at; c.gain = (float)x.getNum("gain", 1);
    out->song.slices.push_back(c);
    perform::Stems::Hold h;
    h.slice = c.id;
    if (hold(x, h.a, h.b, h.alike)) a->holds.push_back(h);
  }
  for (const Json v = readJson(dir / "variations.json"); auto& x : v.a) {  // a missing one is no reason to refuse the song
    perform::Sound y;
    if (!sound(x.get("file"), y)) continue;
    hold(x, y.hold0, y.hold1, y.alike);
    out->varied.push_back({(int)x.getNum("id"), (int)x.getNum("of"), (float)x.getNum("amount")});
    a->varied.push_back({out->varied.back().id, std::move(y)});
  }
  std::sort(a->holds.begin(), a->holds.end(), [](auto& p, auto& q) { return p.slice < q.slice; });
  std::sort(a->varied.begin(), a->varied.end(), [](auto& p, auto& q) { return p.first < q.first; });
  out->stems = a;
  perform::matchVaried(*a, out->song, out->varied);
  if (!perform::Set::make(out->stems, out->song, {}, out->varied, 8, 8)) return fail("the parts do not fit the song");
  return out;
}

std::vector<std::string> SongPads::songs() const {
  std::vector<std::string> r;
  std::error_code ec;
  if (!fDir.empty())
    for (auto& e : fs::directory_iterator(fs::u8path(fDir), ec))
      if (text(e.path().filename())[0] != '.' && fs::exists(e.path() / "song.json", ec)) r.push_back(text(e.path()));
  std::sort(r.begin(), r.end());
  return r;
}

void SongPads::show(bool on) {
  if (on == fOn) return;
  fOn = on;
  fDeck->shown(on);
  if (on) {
    if (!fTold && sounds) { fTold = true; sounds(fDeck); }
    if (!ready() && !loading()) choose(fAt);
  } else {
    fDeck->play(false);
    save();
  }
  if (routed) routed();
}

void SongPads::choose(int i) {
  const auto all = songs();
  if (all.empty()) { fErr = "No song yet"; return; }
  fAt = ((i % (int)all.size()) + (int)all.size()) % (int)all.size();
  open(all[(size_t)fAt]);
}
void SongPads::open(const std::string& folder) {
  if (loading()) return;
  fDeck->play(false);
  save();
  fErr.clear();
  fOpening = folder;
  fRead = std::async(std::launch::async, [folder] {
    std::string err;
    auto l = readPadSong(folder, err);
    return std::make_pair(std::move(l), err);
  });
}

SongPads::~SongPads() { fAlive.reset(); stopMaking(); save(); }

void SongPads::recut(double bpm, int bars) {
  const Source was = fSource;
  fSource.set = bpm; fSource.want = bars;  // make() takes them along
  make(was.file, was.from);
  fSource.set = was.set; fSource.want = was.want;  // until the new loop is there
}

void SongPads::make(const std::string& file, double start) {
  if (making()) return;
  if (!split || fDir.empty()) { fErr = "Can't split songs here"; return; }
  fErr.clear();
  fStopMake = false;
  fStep = (int)Step::Reading; fDone = 0;
  const bool same = fSound && file == fSource.file;
  fMake = std::async(std::launch::async, [this, file, start, dir = fDir, from = same ? fSource : Source{}, sound = same ? fSound : nullptr]() -> Made {
    Made m;
    m.from = from; m.sound = sound;
    m.from.file = file;
    if (!m.sound) {
      smp::Pcm p;
      if (!smp::decodeFile(file, p, 1200, &m.err)) { m.err = "This file can't be read"; return m; }
      ai::Audio a;
      a.sr = p.sr; a.ch = {std::move(p.L), std::move(p.R)};
      if (a.ch[1].size() != a.ch[0].size()) a.ch[1] = a.ch[0];
      m.sound = std::make_shared<const ai::Audio>(ai::resample(a, 44100));
      m.from.name = text(fs::u8path(file).stem());
      m.from.secs = m.sound->seconds();
      const size_t n = m.sound->frames();
      m.from.peaks.assign(600, 0);
      for (size_t i = 0; i < n; ++i) { float& q = m.from.peaks[std::min<size_t>(599, i * 600 / n)]; q = std::max(q, std::max(std::fabs(m.sound->L()[i]), std::fabs(m.sound->R()[i]))); }
    }
    const std::string tmp = text(fs::u8path(dir) / fs::u8path(".making"));  // songs() sees it only with its name
    SongCut cut{m.from.name, start, m.from.want, m.from.set};
    SongGrid g;
    const bool ok = makePadSong(*m.sound, cut, tmp, [this](const ai::Audio& in, std::vector<ai::Audio>& out, std::string& err) {
      const bool r = split(in, out, [this](Step s, double d) { fStep = (int)s; fDone = (float)d; }, fStopMake, err);
      fStep = (int)Step::Cutting; fDone = 0;
      return r;
    }, [this](double d) { if (d >= .65) fDone = (float)((d - .65) / .35); }, fStopMake, g, m.err);
    std::error_code ec;
    if (!ok) { fs::remove_all(fs::u8path(tmp), ec); if (m.err.empty()) m.err = "Song can't be used"; return m; }
    m.from.bars = g.bars;
    m.from.from = g.first / 44100; m.from.bpm = g.bpm; m.from.to = m.from.from + g.bars * 240 / g.bpm;
    char at[16];  // "Name 1-05": every place of a song is a loop of its own
    std::snprintf(at, sizeof at, " %d-%02d", (int)m.from.from / 60, (int)m.from.from % 60);
    m.folder = place(tmp, m.from.name + at, g.bpm, g.bars * 4, m.err);
    return m;
  });
}

// a loop that is made, under its name among the others. Names are cut at 60 bytes, never inside a letter, and the end is kept
std::string SongPads::place(const std::string& tmp, std::string from, double bpm, int beats, std::string& err) const {
  std::string name;
  for (char c : from) if ((unsigned char)c >= 32 && !std::strchr("/\\:*?\"<>|", c)) name += c;
  while (!name.empty() && (name[0] == '.' || name[0] == ' ')) name.erase(0, 1);
  if (name.empty()) name = "Song";
  if (name.size() > 66) {
    size_t tail = name.rfind(' ');
    if (tail == std::string::npos || name.size() - tail > 20) tail = name.size();
    size_t cut = 60;
    while (cut && ((unsigned char)name[cut] & 0xC0) == 0x80) --cut;
    name = name.substr(0, cut) + name.substr(std::max(tail, cut));
  }
  const fs::path to = fs::u8path(fDir) / fs::u8path(name);
  std::error_code ec;
  // the same bars again: the map fits if the parts do. At another speed or length they are other parts
  const Json old = readJson(to / "song.json");
  const Json* at = old.find("sections");
  if (at && !at->a.empty() && std::fabs(old.getNum("bpm") - bpm) < .5 && std::fabs(at->a[0].getNum("to") - at->a[0].getNum("from") - beats) < .5)
    fs::copy_file(to / "map.json", fs::u8path(tmp) / "map.json", ec);
  fs::remove_all(to, ec);
  fs::rename(fs::u8path(tmp), to, ec);
  if (ec) { err = "Loop could not be saved"; return {}; }
  return text(to);
}

void SongPads::stopMaking() {
  fStopMake = true;
  fRender.reset();
}

void SongPads::own() {
  if (making()) return;
  if (!record || fDir.empty()) { fErr = "Can't use this song here"; return; }
  fErr.clear();
  fStopMake = false;
  fDeck->play(false);
  fRender = record([this, alive = std::weak_ptr<bool>(fAlive)](std::shared_ptr<OwnSound> sound, std::string err) {
    if (alive.expired()) { if (sound) dropOwn(*sound); return; }
    fRender.reset();
    if (!sound) { fErr = err; if (changed) changed(); return; }
    fStep = (int)Step::Cutting; fDone = 0;
    fMake = std::async(std::launch::async, [this, sound]() -> Made {
      Made m;
      m.own = sound->plan.name;
      ai::Audio mix;
      std::vector<PadPart> parts;
      PadGround g;
      if (!readOwn(*sound, mix, parts, g, m.err)) { m.err = "Song could not be read back"; return m; }
      const std::string tmp = text(fs::u8path(fDir) / fs::u8path(".making"));
      if (makePadParts(mix, std::move(parts), g, tmp, [this](double d) { if (d >= .65) fDone = (float)((d - .65) / .35); }, fStopMake, m.err)) m.folder = place(tmp, g.name, g.bpm, g.beats, m.err);
      else { std::error_code ec; fs::remove_all(fs::u8path(tmp), ec); if (m.err.empty()) m.err = "Song can't be used"; }
      return m;
    });
  }, fErr);
  if (changed) changed();
}

// ---------------------------------------------------------------- the map
void SongPads::learn(bool on) {
  fDeck->learn(on);
  learned();
  if (!on) save();
  if (changed) changed();
}
void SongPads::forget() {
  if (!ready()) return;
  fDeck->forget();
  learned();
  save();
  if (changed) changed();
}
void SongPads::undo() {
  if (!canUndo()) return;
  fDeck->undo();
  learned();
  save();
  if (changed) changed();
}
bool SongPads::hold(int pad) { return ready() && fDeck->hold(pad); }

void SongPads::save() {
  if (!ready() || fFolder.empty()) return;
  const auto& l = fDeck->learned();
  Json links = Json::array();
  for (auto& k : l.links) {
    if (k.stem < 0) continue;
    Json x = Json::object(), all = Json::array(), heads = Json::array();
    for (int i : k.slices) all.push(i);
    for (int i : k.heads) heads.push(i);
    x.set("pad", k.pad).set("stem", fDeck->loop()->stemNames[(size_t)k.stem]).set("kind", k.kind).set("note", k.note).set("sure", (double)k.sure).set("parts", all).set("hit", heads);
    links.push(x);
  }
  Json out = Json::object();
  out.set("version", 1).set("of", (int)fDeck->loop()->song.slices.size()).set("late", l.late).set("pads", links);
  std::string t = links.a.empty() ? "" : out.dump();
  if (t == fKept) return;
  const fs::path to = fs::u8path(fFolder) / "map.json", tmp = fs::u8path(fFolder) / "map.tmp";
  std::error_code ec;
  if (t.empty()) fs::remove(to, ec);
  else {
    bool ok = false;
    { std::ofstream f(tmp, std::ios::binary); f << t; f.flush(); ok = f.good(); }
    if (!ok) return;
    fs::rename(tmp, to, ec);
    if (ec) return;
  }
  fKept = std::move(t);
}
perform::Learned SongPads::kept(const Loop& loop) const {
  perform::Learned l;
  const Json m = readJson(fs::u8path(fFolder) / "map.json");
  const Json* pads = m.find("pads");
  if (!pads || (size_t)m.getNum("of") != loop.song.slices.size()) return l;
  l.late = std::clamp(m.getNum("late"), -.2, .2);
  for (auto& x : pads->a) {
    perform::Link k;
    const auto stem = std::find(loop.stemNames.begin(), loop.stemNames.end(), x.get("stem"));
    k.pad = (int)x.getNum("pad", -1);
    if (k.pad < 0 || k.pad > 63 || l.of(k.pad) || stem == loop.stemNames.end()) continue;
    k.stem = (int)(stem - loop.stemNames.begin()); k.kind = (int)x.getNum("kind", -1); k.note = (int)x.getNum("note", -1); k.sure = (float)std::clamp(x.getNum("sure"), 0., 1.);
    auto ids = [&](const char* name, std::vector<int>& to) {
      if (const Json* a = x.find(name))
        for (auto& i : a->a) if (const int id = (int)i.num(-1); std::any_of(loop.song.slices.begin(), loop.song.slices.end(), [&](auto& s) { return s.id == id && s.stem == k.stem; })) to.push_back(id);
    };
    ids("parts", k.slices); ids("hit", k.heads);
    l.links.push_back(std::move(k));
  }
  return l;
}

void SongPads::learned() {
  fKnown = {};
  fHome = perform::homePad(fDeck->learned(), 8, 8);
  const auto& l = fDeck->learned();
  const auto& loop = fDeck->loop();
  if (!loop) return;
  for (auto& k : l.links) {
    if (k.pad < 0 || k.pad >= 64) continue;
    Known& to = fKnown[(size_t)k.pad];
    to.linked = true; to.sure = k.sure; to.stem = to.look = k.stem;
    const auto& hit = k.heads.empty() ? k.slices : k.heads;
    for (auto& s : loop->song.slices) {
      if (std::find(k.slices.begin(), k.slices.end(), s.id) == k.slices.end()) continue;
      if (std::find(hit.begin(), hit.end(), s.id) != hit.end()) to.at.push_back(s.at);
      if (to.stem < 0) to.stem = to.look = s.stem;
    }
  }
  for (auto& x : l.shapes) {  // one colour: that of most of its pads
    std::array<int, perform::Stage::STEMS> n{};
    int top = -1;
    for (int p : x.pads) if (const int t = fKnown[(size_t)p].stem; t >= 0 && t < (int)n.size()) ++n[(size_t)t];
    for (int p : x.pads) if (const int t = fKnown[(size_t)p].stem; t >= 0 && t < (int)n.size() && (top < 0 || n[(size_t)t] > n[(size_t)top])) top = t;
    for (int p : x.pads) if (fKnown[(size_t)p].linked) fKnown[(size_t)p].look = top;
  }
  for (auto& f : perform::freePads(l, 8, 8)) {
    Known& to = fKnown[(size_t)f.pad];
    to.ring = f.ring; to.stem = fKnown[(size_t)f.lead].stem; to.look = fKnown[(size_t)f.lead].look;
  }
}

bool SongPads::tick() {
  bool news = false;
  if (fMake.valid() && fMake.wait_for(std::chrono::seconds(0)) == std::future_status::ready && !loading()) {
    Made m = fMake.get();
    fStep = 0;
    if (!m.err.empty()) { fErr = fStopMake ? "" : m.err; if (m.own.empty() && m.sound && fSource.file.empty()) fSource = m.from, fSound = m.sound; }
    else {
      fSource = std::move(m.from); fSound = std::move(m.sound);
      open(m.folder);
      const auto all = songs();
      fAt = std::max(0, (int)(std::find(all.begin(), all.end(), m.folder) - all.begin()) % std::max(1, (int)all.size()));
    }
    news = true;
  }
  if (fRead.valid() && fRead.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    auto [l, err] = fRead.get();
    fErr = err;
    if (l) { fFolder = fOpening; fKept.clear(); fDeck->load(std::move(l)); fDeck->follow(fFollow); fDeck->reach(fReach); fDeck->band(fBand); fDeck->rescue(fRescue); fDeck->atBar(fAtBar); fDeck->adapt(fAdapt); fSaid = {};
      if (auto m = kept(*fDeck->loop()); !m.links.empty()) fDeck->restore(std::move(m)), save();
      if (changed) changed();
    }
    learned();
    if (routed) routed();
    news = true;
  }
  if (fDeck->tick()) { learned(); news = true; }
  if (const auto o = offerText(); o != fOffered) { fOffered = o; news = true; if (changed) changed(); }
  for (auto& h : fDeck->heard()) if (h.pad >= 0 && h.pad < 64) { fSaid[(size_t)h.pad] = h; news = true; }
  return news;
}

SongPads::Pad SongPads::pad(int i, double sinceHit) const {
  const Known& k = fKnown[(size_t)i];
  const auto& said = fSaid[(size_t)i];
  const auto& loop = fDeck->loop();
  if (!loop) return {};
  int stem = k.stem, look = k.look;
  if (i == fHome && !fDeck->learning()) return {Says::Home, fDeck->homing() ? 1.f : 0.f};
  if (said.slice >= 0 && sinceHit < .12)
    for (auto& s : loop->song.slices) if (s.id == said.slice && s.stem != stem) stem = look = s.stem;
  if (sinceHit < .12) return {!fDeck->learning() && said.kind == perform::Plays::Nothing ? Says::OffSong : Says::Now, 1, stem, look};
  if (fDeck->learning()) return k.linked ? Pad{Says::Learning, k.sure, stem, look} : sinceHit < 8 ? Pad{Says::Heard, 1, -1} : Pad{};
  if (k.linked) {
    if (fDeck->playing()) {
      const double len = loop->song.len, now = std::floor(fDeck->beat() * 2) / 2;
      for (int ahead = 1; ahead < 3; ++ahead) {  // the half beat that comes, and the one after it
        const double from = std::fmod(now + .5 * ahead, len);
        for (double x : k.at) if (x >= from - 1e-6 && x < from + .5 - 1e-6) return {Says::Next, 1.f / (float)ahead, stem, look};
      }
    }
    return {Says::Linked, k.sure, stem, look};
  }
  return k.ring && k.ring <= fDeck->open() ? Pad{fDeck->held(i) ? Says::Held : Says::Variation, 1, stem, look} : Pad{};
}

int SongPads::dialOf(perform::Macro m) const {
  for (int d = 0; d < perform::kMacroDials; d++) if (slot(d, (int)m & 1) == m) return d;
  return 0;
}
void SongPads::put(int dial, int row, perform::Macro m) {
  const auto was = slot(dial, row);
  if (was == m || ((int)m & 1) != row) return;
  auto& x = fDeck->macros();
  const bool a = x.on(was), b = x.on(m);
  fSlot[(size_t)dialOf(m)][(size_t)row] = was;
  fSlot[(size_t)dial][(size_t)row] = m;
  x.on(m, a);
  x.on(was, b);
}

const char* SongPads::dialName(int i) { static const char* n[] = {"Follow", "Vary", "Backing", "Takeover", "Adapt", "Timing", "Variants", "Shapes"}; return n[i & 7]; }
std::string SongPads::dialText(int i) const {
  switch (i) {
    case 0: return fFollow < .005f ? "Grid" : std::fabs(fFollow - 1) < .005f ? "Player" : std::to_string((int)std::lround(fFollow * 100)) + "%";
    case 1: return std::to_string((int)std::lround(fReach * 100)) + "%";
    default: return flag(i) ? "On" : "Off";
  }
}
void SongPads::follow(float f) {
  const bool was = leads();
  fFollow = std::clamp(f, 0.f, 2.f);
  fDeck->follow(fFollow);
  if (leads() == was) return;
  if (keepLead) keepLead(leads());
  if (changed) changed();
}
void SongPads::lead(bool on) {
  if (on == leads()) return;
  if (on) fBefore = fFollow;
  follow(on ? 0 : fBefore);
}
void SongPads::turn(int i, int c) {
  if (i == 0) follow(fFollow + .02f * (float)c);
  if (i == 1) {  // five steps
    fClicks += c;
    if (const int go = fClicks / 6) { fClicks -= go * 6; fReach = std::clamp(fReach + .25f * (float)go, 0.f, 1.f); fDeck->reach(fReach); }
  }
  if (i > 1 && c) flip(i, c > 0);
}
void SongPads::press(int i) { if (i > 1 && i < DIALS) flip(i, !flag(i)); }
bool SongPads::flag(int i) const {
  const bool f[] = {fBand, fRescue, fAdapt.on, fAdapt.timing, fAdapt.variants, fAdapt.shapes};
  return i > 1 && i < DIALS && f[i - 2];
}
void SongPads::flip(int i, bool on) {
  if (flag(i) == on) return;
  if (i == 2) { fBand = on; fDeck->band(on); return; }
  if (i == 3) { fRescue = on; fDeck->rescue(on); return; }
  auto a = fAdapt;
  (i == 4 ? a.on : i == 5 ? a.timing : i == 6 ? a.variants : a.shapes) = on;
  adapt(a);
}
void SongPads::adapt(perform::Adapting a) {
  if (a == fAdapt) return;
  fAdapt = a;
  fDeck->adapt(a);
  fOffered = offerText();
  if (keep) keep(a);
  if (changed) changed();
}
void SongPads::atBar(bool on) {
  if (on == fAtBar) return;
  fAtBar = on;
  fDeck->atBar(on);
  if (keepBar) keepBar(on);
  if (changed) changed();
}
void SongPads::answer(bool map) {
  if (map) fDeck->map(), learned(), save(); else fDeck->refuse();
  fOffered = offerText();
  if (changed) changed();
}
std::string SongPads::offerText() const {
  const auto& o = fDeck->offer();
  if (!o.any() || !ready()) return {};
  std::vector<int> stems;
  std::string t = o.shape.name();
  for (auto& k : o.links)
    if (std::find(stems.begin(), stems.end(), k.stem) == stems.end()) stems.push_back(k.stem), t += ", " + fDeck->loop()->stemNames[(size_t)k.stem];
  return t;
}

}  // namespace fn::ctl
