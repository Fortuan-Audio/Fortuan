// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the open song as a loop for the pads (see own_song.h).
#include "ctl/own_song.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <map>
#include <thread>

#include "ai/studio.h"
#include "ctl/model.h"
#include "edits.h"
#include "song/engine.h"
#include "song/knobs.h"
#include "song/song.h"
#include "value.h"

namespace fn::ctl {
namespace fs = std::filesystem;
using fm::Value;

namespace {
std::string str(const Value& v) { return v.isStr() ? std::string(v.str()) : std::string(); }

// what a kit's note strikes: its own pads, else the General MIDI places
std::string strikes(const Value& inst, int p) {
  const Value pads = inst.get("pads");
  if (pads.isArr() && pads.size()) {
    const std::string t = p >= 36 && (size_t)(p - 36) < pads.size() ? str(pads.at((size_t)(p - 36)).get("type")) : std::string();
    if (t == "kick" || t == "kd") return "kick";
    if (t == "snare" || t == "clap" || t == "rim") return "snare";
    if (t.find("hat") != std::string::npos || t == "ride" || t == "crash" || t == "shaker") return "hat";
    return "perc";
  }
  if (p == 35 || p == 36) return "kick";
  if (p >= 37 && p <= 40) return "snare";
  return p == 42 || p == 44 || p == 46 || p == 49 || (p >= 51 && p <= 55) || p == 57 || p == 59 ? "hat" : "perc";
}

// the song with only those notes of one track that strike `kind`
Value onlyDrum(const Value& S, const std::string& track, const std::string& kind) {
  const Value T = S.get("tracks");
  std::vector<Value> tracks;
  for (size_t i = 0; i < T.size(); ++i) {
    Value t = T.at(i);
    if (str(t.get("id")) == track) {
      const Value C = t.get("clips"), inst = t.get("inst");
      std::vector<Value> clips;
      for (size_t k = 0; k < C.size(); ++k) {
        const Value N = C.at(k).get("notes");
        if (!N.isArr()) { clips.push_back(C.at(k)); continue; }
        std::vector<Value> notes;
        for (size_t j = 0; j < N.size(); ++j) if (strikes(inst, (int)N.at(j).get("p").num()) == kind) notes.push_back(N.at(j));
        clips.push_back(fm::objWith(C.at(k), fm::key("notes"), fm::makeArr(std::move(notes))));
      }
      t = fm::objWith(t, fm::key("clips"), fm::makeArr(std::move(clips)));
    }
    tracks.push_back(t);
  }
  return fm::objWith(S, fm::key("tracks"), fm::makeArr(std::move(tracks)));
}
struct Kind { const char *kind, *name; };
constexpr Kind kKinds[] = {{"kick", "kick"}, {"snare", "snare"}, {"hat", "hats"}, {"perc", "perc"}, {"bass", "bass"}, {"chord", "chords"}, {"lead", "lead"}, {"vocal", "vocals"}, {"fx", "fx"}};
}  // namespace

// bars that fit a loop: whole beats, and whole bars of them
static int ownBeats(double len, double bar) {
  int n = (int)std::floor(len + 1e-6);
  if (n > kOwnBeats) n = std::max(4, (int)(std::floor(kOwnBeats / bar + 1e-9) * bar));
  return std::max(4, n);
}

OwnBars ownStretch(const song::Song& s, double at) {
  const double bar = s.barBeats(at);
  OwnBars b;
  double to = 0;
  if (s.loopOn && s.loopB - s.loopA >= 4) b.from = s.loopA, to = s.loopB;
  else if (const int i = s.sectionAt(at); i >= 0 && !s.sections[(size_t)i].side && s.sections[(size_t)i].len >= 4) {
    const auto& x = s.sections[(size_t)i];
    b.from = x.start; to = x.start + x.len; b.name = x.name;
  } else b.from = s.sigs.barAt(at), to = b.from + 8 * bar;
  if (b.name.empty()) b.name = "Bar " + std::to_string(s.sigs.number(b.from));
  b.beats = ownBeats(to - b.from, bar);
  return b;
}

std::vector<OwnBars> ownArrangement(const song::Song& s) {
  double end = 0;
  const auto heard = s.heard();
  for (size_t i = 0; i < s.tracks.size(); ++i)
    if (s.tracks[i].sound() && heard[i]) for (const song::Clip& c : s.tracks[i].clips) if (!c.mute) end = std::max(end, c.start + c.len);
  struct Part { std::string name; double a, b; };
  std::vector<Part> part;
  auto sections = s.sections;
  std::erase_if(sections, [&](auto& x) { return x.side || x.start >= end - 1e-6 || x.len < 1; });
  std::sort(sections.begin(), sections.end(), [](auto& p, auto& q) { return p.start < q.start; });
  double at = 0;
  for (size_t i = 0; i < sections.size(); ++i) {
    const double a = std::max(at, std::ceil(sections[i].start - 1e-6)), b = std::ceil(sections[i].start + sections[i].len - 1e-6);
    if (a > at) part.push_back({"", at, a});
    if (b > a) part.push_back({sections[i].name, a, b}), at = b;
  }
  if (end > at) part.push_back({"", at, std::ceil(end - 1e-6)});
  std::vector<OwnBars> out;
  for (auto& p : part) {
    std::vector<OwnBars> in;
    for (double a = p.a; a < p.b - 1e-6;) {
      const int n = ownBeats(p.b - a, s.barBeats(a));
      in.push_back({p.name, a, std::min(n, std::max(1, (int)std::lround(p.b - a)))});
      a += in.back().beats;
    }
    if (in.size() > 1 && in.back().beats < 4) { const int n = in.back().beats; in.pop_back(); in.back().beats += n; }
    else if (in.size() == 1 && in[0].beats < 4 && !out.empty()) { out.back().beats += in[0].beats; continue; }  // a pick-up of a beat or two
    for (size_t k = 0; k < in.size(); ++k)
      in[k].name = in[k].name.empty() ? "Bar " + std::to_string(s.sigs.number(in[k].from)) : in.size() > 1 ? in[k].name + (std::isdigit((unsigned char)in[k].name.back()) ? "-" : " ") + std::to_string(k + 1) : in[k].name;
    out.insert(out.end(), in.begin(), in.end());
  }
  if (!out.empty()) {  // how it dies away, a bar more
    const OwnBars& l = out.back();
    out.push_back({"End", l.from + l.beats, std::max(4, (int)std::lround(s.barBeats(l.from)))});
  }
  return out;
}

bool planOwn(const song::Song& s, std::vector<OwnBars> bars, OwnPlan& out, std::string& err) {
  if (bars.empty() || bars[0].beats < 4) { err = "No track plays here"; return false; }
  const double from = bars[0].from, to = bars.back().from + bars.back().beats;
  for (auto& x : bars) {
    x.at = s.tempo.span(from, x.from);
    x.bpm = x.beats * 60. / std::max(1e-6, s.tempo.span(x.from, x.from + x.beats));
    for (int b = 0; b <= x.beats; ++b)  // a loop has one speed
      if (std::fabs(s.tempo.secOf(x.from + b) - s.tempo.secOf(x.from) - b * 60 / x.bpm) > .002) { err = "Tempo changes in " + x.name; return false; }
  }
  out.bars = std::move(bars);

  struct Group { std::vector<std::string> ids; std::vector<PadNote> notes; std::string kit; bool recorded = false; };
  std::map<std::string, Group> by;  // kind, or kind and a kit's track
  const auto heard = s.heard();
  const double end = to;
  for (size_t i = 0; i < s.tracks.size(); ++i) {
    const song::Track& t = s.tracks[i];
    if (!t.sound() || !heard[i]) continue;
    std::vector<PadNote> notes;
    bool recording = false;
    for (const song::Clip& c : t.clips) {
      if (c.mute || c.start >= end - 1e-6 || c.start + c.len <= from + 1e-6) continue;
      if (!c.midi) { recording = true; continue; }
      int index = -1;
      for (const auto& n : s.clipNotes(c.id)) {
        ++index;
        const double at = c.start + n.s - c.off;
        if (n.m || n.s < c.off - 1e-6 || n.s >= c.off + c.len - 1e-6 || at >= end - 1e-6 || at + n.l <= from) continue;
        notes.push_back({at - from, std::min(n.l, c.start + c.len - at), n.p, c.id, index});
      }
    }
    if (notes.empty() && !recording) continue;
    const Value v = s.trackValue((int)i), inst = v.get("inst");
    const std::string role = ai::roleOf(v);
    const bool kit = !notes.empty() && song::playsAsKit(str(inst.get("preset")), t.name);
    if (kit && !recording) {  // each drum is a part: its notes alone, rendered alone
      for (const auto& n : notes) {
        const std::string k = strikes(inst, n.pitch);
        Group& g = by[k + " " + t.id];
        g.kit = t.id; g.ids = {t.id}; g.notes.push_back(n);
      }
      continue;
    }
    std::string kind = role == "kick" || role == "snare" || role == "perc" || role == "bass" || role == "lead" || role == "vocal" || role == "fx" ? role
                       : role == "hats" ? "hat" : role == "drums" ? "perc" : role == "sub" ? "bass" : role == "pad" || role == "chords" || role == "keys" ? "chord" : "";
    if (kind.empty()) {  // by what it plays: chords, low notes, or a melody
      std::map<long long, int> at;
      std::vector<int> p;
      for (auto& n : notes) ++at[std::llround(n.at * 10)], p.push_back(n.pitch);
      std::sort(p.begin(), p.end());
      const auto many = std::count_if(at.begin(), at.end(), [](auto& a) { return a.second > 1; });
      kind = !at.empty() && many * 5 > (long)at.size() * 2 ? "chord" : !p.empty() && p[p.size() / 2] < 45 ? "bass" : "lead";
    }
    Group& g = by[kind];
    g.ids.push_back(t.id);
    g.recorded |= recording;
    g.notes.insert(g.notes.end(), notes.begin(), notes.end());
  }
  if (by.empty()) { err = "No track plays here"; return false; }

  const std::string dir = s.audioDir();
  constexpr double rate = 44100;
  out.scene = s.sceneJson(rate, dir);
  out.autoList = s.autoListJson();
  for (auto& k : kKinds) {
    int n = 0;
    for (auto& [id, g] : by) {
      if (id.substr(0, id.find(' ')) != k.kind || out.parts.size() >= 14) continue;
      OwnPlan::Part p;
      p.name = k.name + (n++ ? " " + std::to_string(n) : std::string());
      p.kind = k.kind;
      p.notes = g.notes;
      p.recorded = g.recorded;
      song::Song::AutoArgs a;
      a.only = g.ids;
      p.autoList = s.autoListJson(a);
      p.scene = g.kit.empty() ? s.sceneJsonOnly(rate, dir, g.ids) : s.sceneJsonOf(onlyDrum(s.value(), g.kit, k.kind), rate, dir, g.ids);
      out.parts.push_back(std::move(p));
    }
  }
  return true;
}

// ---------------------------------------------------------------- the player's timing
int keepTiming(song::Song& s, const std::vector<OwnTiming>& parts, std::string& err) {
  std::vector<double> all;
  for (auto& t : parts) for (auto& h : t.hits) all.push_back(h.off);
  if (all.empty()) { err = "Play the pads first"; return 0; }
  std::sort(all.begin(), all.end());
  const double common = all[all.size() / 2];
  std::map<std::string, std::vector<song::Song::ENote>> clips;
  size_t found = 0;
  int moved = 0;
  for (auto& t : parts) {
   OwnPlan p;
   if (!planOwn(s, {{"Loop", t.from, t.beats}}, p, err)) return 0;
   for (auto& h : t.hits) {
    const auto part = std::find_if(p.parts.begin(), p.parts.end(), [&](auto& x) { return x.name == h.part; });
    if (part == p.parts.end()) continue;
    bool any = false;
    for (auto& n : part->notes) {
      if (n.at < h.at - .02 || n.at > h.at + .099) continue;  // the notes of one part, as ctl/song_maker.cpp joins them
      any = true;
      auto [it, fresh] = clips.try_emplace(n.clip);
      if (fresh) it->second = s.clipNotes(n.clip);
      int ti, ci;
      if (n.index < 0 || n.index >= (int)it->second.size() || !s.findClip(n.clip, ti, ci)) continue;
      const song::Clip& c = s.tracks[(size_t)ti].clips[(size_t)ci];
      auto& e = it->second[(size_t)n.index];
      const double to = std::clamp(e.s + std::clamp(h.off - common, -.25, .25), c.off, c.off + c.len - .01);
      if (std::fabs(to - e.s) < 1e-4) continue;
      e.s = to;
      ++moved;
    }
    found += any;
   }
  }
  if (found * 2 < all.size()) { err = "Song has changed here"; return 0; }
  if (!moved) { err = "Your timing is the song's"; return 0; }
  std::vector<std::pair<std::string, std::vector<song::Song::ENote>>> put(clips.begin(), clips.end());
  return s.setNotesOf(put, "Your timing") ? moved : 0;
}

// ---------------------------------------------------------------- the sound
struct OwnRender::State {
  song::Engine* e = nullptr;
  std::shared_ptr<OwnSound> out;
  std::string dir;
  Done done;
  std::function<void()> ended;
  size_t at = 0, n = 1;             // jobs made, and being made: 0 = the mix
  size_t side = 1;
  double from = 0;                  // song beat of the files' start
  bool running = false, over = false;
};

OwnSound::~OwnSound() {
  std::error_code ec;
  fs::remove(fs::u8path(mix), ec);
  for (auto& f : files) fs::remove(fs::u8path(f), ec);
}

OwnRender::OwnRender(song::Engine& e, const song::Song& s, OwnPlan p, std::string dir, Done done, std::function<void()> ended) : fS(std::make_shared<State>()) {
  fS->e = &e; fS->dir = std::move(dir); fS->done = std::move(done); fS->ended = std::move(ended);
  fS->out = std::make_shared<OwnSound>();
  OwnSound& o = *fS->out;
  o.plan = std::move(p);
  o.seed = s.exportSeed();
  fS->from = std::max(0., o.plan.bars[0].from - 16);  // what still rings from before the loop is there when it begins
  o.before = s.tempo.span(fS->from, o.plan.bars[0].from);
  const std::string own = fS->dir + "/pads-" + fm::edits::newId();
  o.mix = own + "-mix.wav";
  for (size_t i = 0; i < o.plan.parts.size(); ++i) o.files.push_back(own + "-" + std::to_string(i) + ".wav");
  // a plug-in has one copy in the whole app: then one after the other. Else side by side, a core each but one
  if (o.plan.scene.find("\"vst3\"") == std::string::npos) fS->side = std::clamp<size_t>(std::thread::hardware_concurrency(), 2, 9) - 1;
  std::error_code ec;
  fs::create_directories(fs::u8path(fS->dir), ec);
  next(fS);
}
OwnRender::~OwnRender() {
  if (fS->over) return;
  fS->over = true;
  if (fS->running) fS->e->cancelBounce();
}
double OwnRender::progress() const {
  const double all = (double)fS->out->plan.parts.size() + 1;
  return std::min(1., ((double)fS->at + (fS->running ? fS->e->bounceProgress() * (double)fS->n : 0)) / all);
}
void OwnRender::next(std::shared_ptr<State> s) {
  const OwnSound& o = *s->out;
  const size_t all = o.plan.parts.size() + 1;
  const auto end = [s](std::shared_ptr<OwnSound> out, const std::string& err) { s->over = true; if (s->ended) s->ended(); s->done(std::move(out), err); };
  if (s->at >= all) { end(s->out, ""); return; }
  song::Engine::BounceJob j;
  auto scene = [&](size_t k) -> const std::string& { return k ? o.plan.parts[k - 1].scene : o.plan.scene; };
  auto lanes = [&](size_t k) -> const std::string& { return k ? o.plan.parts[k - 1].autoList : o.plan.autoList; };
  auto file = [&](size_t k) { return k ? o.files[k - 1] : o.mix; };
  j.scene = scene(s->at); j.autoList = lanes(s->at); j.out = file(s->at);
  s->n = std::min(s->side, all - s->at);
  for (size_t k = 1; k < s->n; ++k) j.more.push_back({scene(s->at + k), file(s->at + k), lanes(s->at + k)});
  j.from = s->from;
  j.to = o.plan.bars.back().from + o.plan.bars.back().beats + 4;  // a bar behind it: how the song goes on
  j.tail = .1;
  j.rate = 44100;
  j.seed = o.seed;
  s->running = true;
  s->e->bounce(j, s->dir, [s, end](bool ok, std::string res) {
    s->running = false;
    if (s->over) { if (s->ended) s->ended(); return; }
    if (!ok) { end(nullptr, res.find("cancelled") != std::string::npos ? "" : "Song could not be rendered"); return; }
    s->at += s->n;
    next(s);
  });
}

bool readOwn(const OwnSound& s, size_t k, long long& pos, ai::Audio& mix, std::vector<PadPart>& parts, PadGround& g, std::string& err) {
  const OwnBars& b = s.plan.bars[k];
  const double beat = 44100 * 60 / b.bpm;
  if (!k) pos = 0;
  // five beats ahead and behind are needed; what the files do not have is silence
  const long long ahead = std::llround(5 * beat), from = std::llround(s.before * 44100) + pos - ahead, all = std::llround((b.beats + 10) * beat);
  auto read = [&](const std::string& f, ai::Audio& a) {
    if (!ai::readWav(f, a, err, std::max(0LL, from), all + std::min(0LL, from))) return false;
    a = ai::stereo(a);
    for (auto& c : a.ch) { if (from < 0) c.insert(c.begin(), (size_t)-from, 0.f); c.resize((size_t)all, 0.f); }
    return true;
  };
  if (!read(s.mix, mix)) return false;
  const double off = b.from - s.plan.bars[0].from;
  for (size_t i = 0; i < s.files.size(); ++i) {
    PadPart p{s.plan.parts[i].name, s.plan.parts[i].kind, {}, {}, s.plan.parts[i].recorded};
    for (auto n : s.plan.parts[i].notes) if (n.at -= off; n.at < b.beats && n.at + n.len > 0) p.notes.push_back(n);
    if (!read(s.files[i], p.sound)) return false;
    parts.push_back(std::move(p));
  }
  g.name = b.name; g.bpm = b.bpm; g.beats = b.beats; g.scale = s.plan.scale;
  g.first = (double)ahead;
  pos += std::llround(b.beats * beat);  // as long as its loop is
  return true;
}

std::unique_ptr<OwnRender> Model::ownSong(bool, std::function<void(std::shared_ptr<OwnSound>, std::string)>, std::string& err) { err = "No song is open"; return nullptr; }

}  // namespace fn::ctl
