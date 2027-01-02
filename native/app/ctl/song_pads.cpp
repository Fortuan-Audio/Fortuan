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
#include "core/safe_text.h"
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
      if (text(e.path().filename())[0] != '.' && (fs::exists(e.path() / "song.json", ec) || fs::exists(e.path() / "arrangement.json", ec))) r.push_back(text(e.path()));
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
  std::vector<Part> parts;
  const Json a = readJson(fs::u8path(folder) / "arrangement.json");
  if (const Json* all = a.find("parts"))
    for (auto& x : all->a) if (const std::string f = x.get("folder"); !f.empty() && f.find_first_of("/\\") == std::string::npos && f[0] != '.') parts.push_back({text(fs::u8path(folder) / fs::u8path(f)), x.get("name", f), x.getNum("beats", 16)});
  fDeck->play(false);
  save();
  fParts.clear();
  requeue();
  fWasLoop = nullptr; fWasMap = {}; fGone.clear();
  fPlayed.clear(); fOwnFrom = -1; fRound.clear();  // timing that was not kept was of another song
  fParts = std::move(parts);
  fStay = false;
  if (!fParts.empty()) { openPart(0); return; }
  fErr.clear();
  fOpening = folder;
  fRead = std::async(std::launch::async, [folder] {
    std::string err;
    auto l = readPadSong(folder, err);
    return std::make_pair(std::move(l), err);
  });
}

// ---------------------------------------------------------------- the parts of a whole song
void SongPads::openPart(int k) {
  if (loading() || k < 0 || k >= (int)fParts.size()) return;
  fDeck->play(false);
  save();
  if (ready() && !fDeck->learned().links.empty()) fWasLoop = fDeck->loop(), fWasMap = fDeck->learned();
  requeue();
  fPart = k;
  fErr.clear();
  const std::string folder = fOpening = fParts[(size_t)k].folder;
  fRead = std::async(std::launch::async, [folder] {
    std::string err;
    auto l = readPadSong(folder, err);
    return std::make_pair(std::move(l), err);
  });
}

// what was going to come is forgotten; prepare() asks again
void SongPads::requeue() {
  if (fQueued) fDeck->after(nullptr);
  fQueued = nullptr; fAheadLoop = nullptr;
  fNext = fGo = -1;
  fDeck->end(false);
}
void SongPads::go(int k) {
  if (k < 0 || k >= (int)fParts.size()) return;
  if (!fDeck->playing()) { openPart(k); return; }
  fGo = k == fGo ? -1 : k;  // once more: it does not jump
  prepare();
  if (changed) changed();
}
void SongPads::stay(bool on) {
  if (fParts.empty()) return;
  fStay = on; fGo = -1;
  prepare();
  if (changed) changed();
}

// The map a part is played with: its own, and for pads that are free there what they played in the part before
perform::Learned SongPads::mapFor(const std::string& folder, const Loop& l) const {
  perform::Learned own = kept(folder, l);
  const bool here = ready() && fDeck->loop().get() != &l && !fDeck->learned().links.empty();
  const auto& from = here ? fDeck->loop() : fWasLoop;
  if (fParts.empty() || !from) return own;
  perform::Learned more = perform::carried(*from, here ? fDeck->learned() : fWasMap, l);
  if (own.links.empty()) return more;
  for (auto& k : more.links) {
    if (own.of(k.pad)) continue;
    const auto has = [&](int id) { return std::any_of(own.links.begin(), own.links.end(), [&](auto& o) { return std::find(o.slices.begin(), o.slices.end(), id) != o.slices.end(); }); };
    std::erase_if(k.slices, has); std::erase_if(k.heads, has);
    if (!k.slices.empty()) own.links.push_back(std::move(k));
  }
  return own;
}

// keeps the next part ready: read while this one plays, then handed to the deck
void SongPads::prepare() {
  if (fParts.empty() || loading() || !ready()) return;
  if (fAhead.valid() && fAhead.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    auto [l, err] = fAhead.get();
    if (fNext >= 0 && fAheadOf == fParts[(size_t)fNext].folder) { if (l) fAheadLoop = std::move(l); else { fErr = err; if (fGo >= 0) fGo = -1; else fParts.resize((size_t)fNext); } }  // it ends before a part that is broken
  }
  const int want = fGo >= 0 ? fGo : fStay ? -1 : fPart + 1 < (int)fParts.size() ? fPart + 1 : -1;
  fDeck->end(want < 0 && !fStay);
  if (want != fNext) {
    if (fQueued) fDeck->after(nullptr);
    fQueued = nullptr; fAheadLoop = nullptr;
    fNext = want;
  }
  if (fNext < 0) return;
  const std::string& folder = fParts[(size_t)fNext].folder;
  if (!fAheadLoop) {
    if (fAhead.valid()) return;
    fAheadOf = folder;
    fAhead = std::async(std::launch::async, [folder] { std::string err; auto l = readPadSong(folder, err); return std::make_pair(std::move(l), err); });
  } else if (!fQueued || fQueuedJump != (fGo >= 0)) {  // at its end, or at the next bar
    fQueued = fAheadLoop; fQueuedJump = fGo >= 0;
    fDeck->after(fQueued, mapFor(folder, *fQueued), fGo >= 0 ? 4 : 0);
  }
}

// the deck went on: the part that was next is the one that plays
bool SongPads::arrived() {
  if (!fQueued || fDeck->loop() != fQueued) return false;
  const int t = fDeck->target();
  if (t >= 0) {  // the effects stay with their part
    const auto& was = fWasLoop ? fWasLoop->stemNames : std::vector<std::string>{};
    const auto& now = fQueued->stemNames;
    const auto at = t < (int)was.size() ? std::find(now.begin(), now.end(), was[(size_t)t]) : now.end();
    fDeck->target(at == now.end() ? -1 : (int)(at - now.begin()));
  }
  fPart = fNext; fFolder = fParts[(size_t)fPart].folder; fKept.clear();
  fNext = fGo = -1; fQueued = nullptr; fAheadLoop = nullptr;
  fMapped = false;
  fSaid = {};
  if (fDeck->learning()) fDeck->know(mapFor(fFolder, *fDeck->loop()));  // what was learned since it was made ready
  learned();
  prepare();
  if (changed) changed();
  return true;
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
    const std::string end = name.substr(std::max<size_t>(tail, 60));
    name = utf8::cut(name, 60) + end;
  }
  const fs::path to = fs::u8path(fDir) / fs::u8path(name);
  std::error_code ec;
  // the same bars again: the map fits if the parts do. At another speed or length they are other parts
  const Json old = readJson(to / "song.json");
  const Json* at = old.find("sections");
  if (at && !at->a.empty() && std::fabs(old.getNum("bpm") - bpm) < .5 && std::fabs(at->a[0].getNum("to") - at->a[0].getNum("from") - beats) < .5)
    fs::copy_file(to / "map.json", fs::u8path(tmp) / "map.json", ec);
  const Json whole = readJson(to / "arrangement.json"), now = readJson(fs::u8path(tmp) / "arrangement.json");
  if (const Json *p = whole.find("parts"), *q = now.find("parts"); p && q)
    for (auto& x : q->a)
      for (auto& y : p->a)
        if (x.get("name") == y.get("name") && x.getNum("beats") == y.getNum("beats")) { fs::copy_file(to / fs::u8path(y.get("folder")) / "map.json", fs::u8path(tmp) / fs::u8path(x.get("folder")) / "map.json", ec); break; }
  fs::remove_all(to, ec);
  fs::rename(fs::u8path(tmp), to, ec);
  if (ec) { err = "Loop could not be saved"; return {}; }
  return text(to);
}

void SongPads::stopMaking() {
  fStopMake = true;
  fRender.reset();
}

void SongPads::own(bool whole) {
  if (making()) return;
  if (!record || fDir.empty()) { fErr = "Can't use this song here"; return; }
  fErr.clear();
  fStopMake = false;
  fDeck->play(false);
  fRender = record(whole, [this, alive = std::weak_ptr<bool>(fAlive)](std::shared_ptr<OwnSound> sound, std::string err) {
    if (alive.expired()) return;
    fRender.reset();
    if (!sound) { fErr = err; if (changed) changed(); return; }
    fStep = (int)Step::Cutting; fDone = 0;
    fMake = std::async(std::launch::async, [this, sound]() -> Made {
      Made m;
      m.own = sound->plan.name;
      m.folder = made(*sound, m.err);
      if (m.folder.empty() && m.err.empty()) m.err = "Song can't be used";
      return m;
    });
  }, fErr);
  if (changed) changed();
}

// the rendered tracks cut into a loop, or a loop for every part. On a thread of its own
std::string SongPads::made(const OwnSound& s, std::string& err) {
  const std::string tmp = text(fs::u8path(fDir) / fs::u8path(".making"));
  std::error_code ec;
  const size_t n = s.plan.bars.size();
  std::vector<std::vector<int>> chords;
  Json parts = Json::array();
  long long pos = 0;
  double beats = 0;
  fs::remove_all(fs::u8path(tmp), ec);
  for (size_t k = 0; k < n; ++k) {
    ai::Audio mix;
    std::vector<PadPart> tracks;
    PadGround g;
    const auto& b = s.plan.bars[k];
    char no[8] = "";
    std::snprintf(no, sizeof no, "%03d", (int)k + 1);
    bool ok = readOwn(s, k, pos, mix, tracks, g, err);
    if (!ok) err = "Song could not be read back";
    if (s.plan.whole) g.most = 2;  // a whole song has many parts: two variations of each keep it a gigabyte at most
    if (ok && s.plan.whole && !k) fs::create_directories(fs::u8path(tmp), ec);
    ok = ok && makePadParts(mix, std::move(tracks), g, s.plan.whole ? tmp + "/" + no : tmp, [&](double d) { if (d >= .65) fDone = (float)(((double)k + (d - .65) / .35) / (double)n); }, fStopMake, err, s.plan.whole ? &chords : nullptr);
    if (!ok) { fs::remove_all(fs::u8path(tmp), ec); return {}; }
    {  // where it is in the song: for keepTiming()
      std::ofstream f(fs::u8path(s.plan.whole ? tmp + "/" + no : tmp) / "own.json", std::ios::binary);
      Json own = Json::object();
      own.set("song", s.plan.name).set("from", b.from).set("beats", b.beats);
      f << own.dump();
    }
    Json x = Json::object();
    x.set("folder", std::string(no)).set("name", b.name).set("beats", b.beats);
    parts.push(x);
    beats += b.beats;
  }
  if (!s.plan.whole) return place(tmp, s.plan.name + " " + s.plan.bars[0].name, s.plan.bars[0].bpm, s.plan.bars[0].beats, err);
  Json a = Json::object();
  a.set("version", 1).set("name", s.plan.name).set("bpm", s.plan.bars[0].bpm).set("beats", beats).set("parts", parts);
  std::ofstream f(fs::u8path(tmp) / "arrangement.json", std::ios::binary);
  f << a.dump();
  f.close();
  if (!f.good()) { fs::remove_all(fs::u8path(tmp), ec); err = "Disk is full or can't be written"; return {}; }
  return place(tmp, s.plan.name, s.plan.bars[0].bpm, (int)beats, err);
}

// ---------------------------------------------------------------- the map
void SongPads::learn(bool on) {
  fDeck->learn(on);
  learned();
  if (on) fMapped = true; else save();
  if (!fParts.empty()) requeue(), prepare();
  if (changed) changed();
}
void SongPads::forget() {
  if (!ready()) return;
  fDeck->forget();
  learned();
  save();
  if (!fParts.empty()) {  // of the whole song
    fGone.clear(); fWasLoop = nullptr; fWasMap = {};
    std::error_code ec;
    for (int k = 0; k < (int)fParts.size(); ++k) {
      const fs::path f = fs::u8path(fParts[(size_t)k].folder) / "map.json";
      if (k == fPart || !fs::exists(f, ec)) continue;
      fGone.push_back({text(f), readJson(f).dump()});
      fs::remove(f, ec);
    }
    fMapped = true;
    requeue(); prepare();
  }
  if (changed) changed();
}
void SongPads::undo() {
  if (!canUndo()) return;
  fDeck->undo();
  for (auto& [f, t] : std::exchange(fGone, {})) { std::ofstream o(fs::u8path(f), std::ios::binary); o << t; }
  learned();
  fMapped = true;
  save();
  if (!fParts.empty()) requeue(), prepare();
  if (changed) changed();
}
bool SongPads::hold(int pad) { return ready() && fDeck->hold(pad); }

void SongPads::save() {
  if (!ready() || fFolder.empty() || (!fParts.empty() && !fMapped)) return;  // a map that only came along from another part is not this part's own
  keepMap(fFolder, *fDeck->loop(), fDeck->learned());
}
void SongPads::keepMap(const std::string& folder, const Loop& loop, const perform::Learned& l) {
  Json links = Json::array();
  for (auto& k : l.links) {
    if (k.stem < 0) continue;
    Json x = Json::object(), all = Json::array(), heads = Json::array();
    for (int i : k.slices) all.push(i);
    for (int i : k.heads) heads.push(i);
    x.set("pad", k.pad).set("stem", loop.stemNames[(size_t)k.stem]).set("kind", k.kind).set("note", k.note).set("sure", (double)k.sure).set("parts", all).set("hit", heads);
    links.push(x);
  }
  Json out = Json::object();
  out.set("version", 1).set("of", (int)loop.song.slices.size()).set("late", l.late).set("pads", links);
  std::string t = links.a.empty() ? "" : out.dump();
  if (t == fKept) return;
  const fs::path to = fs::u8path(folder) / "map.json", tmp = fs::u8path(folder) / "map.tmp";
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
perform::Learned SongPads::kept(const std::string& folder, const Loop& loop) const {
  perform::Learned l;
  const Json m = readJson(fs::u8path(folder) / "map.json");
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
  fDoubts = fDeck->loop() ? perform::doubts(fDeck->loop()->song, fDeck->learned()) : std::vector<perform::Doubt>{};
  if (fDeck->loop() != fRehearsed) {
    fPlayed = played();
    const Json own = readJson(fs::u8path(fFolder) / "own.json");
    fOwnFrom = own.getNum("from", -1); fOwnSong = own.get("song");
    fRehearsedIn = fFolder; fRehearsed = fDeck->loop();
    fRehearsal.load(fRehearsed ? &fRehearsed->song : nullptr);
  }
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
    if (l) { fFolder = fOpening; fKept.clear(); fDeck->load(std::move(l)); fDeck->follow(fFollow); fDeck->reach(fReach); fDeck->band(fBand); fDeck->rescue(fRescue); fDeck->atBar(fAtBar); fDeck->adapt(fAdapt); fSaid = {}; fMapped = false;
      if (!fDeck->left) fDeck->left = [this](const std::shared_ptr<const Loop>& l, const perform::Learned& m) {
        takeHeard();
        if (fRehearsal.finish(m)) told();
        if (fDeck->learning() || fMapped) keepMap(fFolder, *l, m);
        if (!m.links.empty()) fWasLoop = l, fWasMap = m;
      };
      if (auto m = mapFor(fFolder, *fDeck->loop()); !m.links.empty()) fDeck->restore(std::move(m)), save();
      if (changed) changed();
    }
    learned();
    if (routed) routed();
    news = true;
  }
  if (fDeck->tick()) { if (!arrived()) learned(), fMapped |= fDeck->learning(); news = true; }
  if (!fParts.empty()) {
    if (fDeck->ended()) openPart(0);  // from the top, when it is started again
    const int was = fNext;
    prepare();
    news |= was != fNext;
  }
  if (const auto o = askText(); o != fOffered) { fOffered = o; news = true; if (changed) changed(); }
  news |= takeHeard();
  if (fDeck->loop() && fDeck->playing() && !fDeck->learning()) fRehearsal.look(fDeck->learned(), fDeck->beat()); else fRehearsal.begin();
  if (fRounds != fRehearsal.rounds()) { told(); news = true; if (changed) changed(); }
  return news;
}

bool SongPads::takeHeard() {
  const bool perform = fDeck->loop() && fDeck->playing() && !fDeck->learning();
  bool news = false;
  for (auto& h : fDeck->heard()) if (h.pad >= 0 && h.pad < 64) {
    fSaid[(size_t)h.pad] = h; news = true;
    if (perform && h.kind == perform::Plays::Song) fRehearsal.hit(fDeck->learned(), h.slice, h.beat);
  }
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
  fOffered = askText();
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
  if (const auto d = doubt(); d.any()) {
    perform::Learned l = fDeck->learned();
    map ? perform::swapped(l, d) : perform::confirmed(l, d);
    fDeck->know(std::move(l));
    learned(); fMapped = true; save();
    if (!fParts.empty()) requeue(), prepare();
  } else
  if (map) {
    fDeck->map(); learned(); fMapped = true; save();
    if (!fParts.empty()) requeue(), prepare();
  } else fDeck->refuse();
  fOffered = askText();
  if (changed) changed();
}
std::vector<OwnTiming> SongPads::played() const {
  auto all = fPlayed;
  OwnTiming t;
  if (fOwnFrom < 0 || !fRehearsed) return all;
  t.song = fOwnSong; t.from = fOwnFrom; t.beats = (int)std::lround(fRehearsed->song.len); t.folder = fRehearsedIn;
  for (auto& [id, f] : fRehearsal.feel())
    for (auto& s : fRehearsed->song.slices) if (s.id == id) t.hits.push_back({fRehearsed->stemNames[(size_t)s.stem], s.at, f.off});
  if (t.hits.empty()) return all;
  std::erase_if(all, [&](auto& x) { return x.from == t.from; });
  all.push_back(std::move(t));
  return all;
}
bool SongPads::canKeepTiming() const {
  size_t n = 0;
  for (auto& t : fPlayed) n += t.hits.size();
  return timing && (n || fOwnFrom >= 0) && n + fRehearsal.feel().size() >= 4;
}
std::string SongPads::keepTiming() {
  if (!timing) return "No song is open";
  std::string err;
  const auto all = played();
  if (all.empty()) return fOwnFrom < 0 ? "This loop is not from the open song" : "Play the pads first";
  const int n = timing(all, err);
  if (!n) return err;
  // the loops hold the timing from before: kept twice, it would be counted twice
  std::error_code ec;
  for (auto& t : all) fs::remove(fs::u8path(t.folder) / "own.json", ec);
  fPlayed.clear(); fOwnFrom = -1;
  return "Your timing is in the song: " + std::to_string(n) + (n == 1 ? " note moved" : " notes moved");
}
std::string SongPads::askText() const {
  if (const auto t = offerText(); !t.empty()) return "New shape: " + t;
  const auto d = doubt();
  const auto *a = fDeck->learned().of(d.a), *b = fDeck->learned().of(d.b);
  if (!d.any() || !a || !b) return {};
  const auto& names = fDeck->loop()->stemNames;
  return "Swap " + names[(size_t)a->stem] + " and " + names[(size_t)b->stem] + "?";
}
void SongPads::told() {  // a round is over
  fRounds = fRehearsal.rounds();
  const auto& r = fRehearsal.last();
  if (!r.any() || !fRehearsed) return;
  std::string t = std::to_string(r.hit) + " of " + std::to_string(r.of) + " hits";
  for (auto& s : fRehearsed->song.slices) if (r.missed && s.id == r.slice) t += ". Missed: " + fRehearsed->stemNames[(size_t)s.stem] + ", bar " + std::to_string(r.bar + 1);
  fRound = fParts.empty() ? t : fRehearsed->name + ": " + t;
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
