// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the open song as a loop for the pads (see own_song.h).
#include "ctl/own_song.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <map>
#include <thread>

#include "ai/studio.h"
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

void ownStretch(const song::Song& s, double at, double& from, double& to, std::string& name) {
  const double bar = s.barBeats(at);
  name.clear();
  if (s.loopOn && s.loopB - s.loopA >= 4) from = s.loopA, to = s.loopB, name = "Loop";
  else if (const int i = s.sectionAt(at); i >= 0 && !s.sections[(size_t)i].side && s.sections[(size_t)i].len >= 4) {
    const auto& x = s.sections[(size_t)i];
    from = x.start; to = x.start + x.len; name = x.name;
  } else from = s.sigs.barAt(at), to = from + 8 * bar;
  if (name.empty() || name == "Loop") name = "Bar " + std::to_string(s.sigs.number(from));
  // whole beats, 32 at most, and whole bars of them
  int n = (int)std::floor(to - from + 1e-6);
  if (n > kOwnBeats) n = std::max(4, (int)(std::floor(kOwnBeats / bar + 1e-9) * bar));
  to = from + std::max(4, n);
}

bool planOwn(const song::Song& s, double from, double to, OwnPlan& out, std::string& err) {
  out.from = from;
  out.beats = (int)std::lround(to - from);
  if (out.beats < 4) { err = "Too short"; return false; }
  const double secs = s.tempo.span(from, to);
  out.bpm = out.beats * 60. / std::max(1e-6, secs);
  for (int b = 0; b <= out.beats; ++b)  // a loop has one speed
    if (std::fabs(s.tempo.secOf(from + b) - s.tempo.secOf(from) - b * 60 / out.bpm) > .002) { err = "Tempo changes in this part"; return false; }

  struct Group { std::vector<std::string> ids; std::vector<PadNote> notes; std::string kit; };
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
      for (const auto& n : s.clipNotes(c.id)) {
        const double at = c.start + n.s - c.off;
        if (n.m || n.s < c.off - 1e-6 || n.s >= c.off + c.len - 1e-6 || at >= end - 1e-6 || at + n.l <= from) continue;
        notes.push_back({at - from, std::min(n.l, c.start + c.len - at), n.p});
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
      song::Song::AutoArgs a;
      a.only = g.ids;
      p.autoList = s.autoListJson(a);
      p.scene = g.kit.empty() ? s.sceneJsonOnly(rate, dir, g.ids) : s.sceneJsonOf(onlyDrum(s.value(), g.kit, k.kind), rate, dir, g.ids);
      out.parts.push_back(std::move(p));
    }
  }
  return true;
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

OwnRender::OwnRender(song::Engine& e, const song::Song& s, OwnPlan p, std::string dir, Done done, std::function<void()> ended) : fS(std::make_shared<State>()) {
  fS->e = &e; fS->dir = std::move(dir); fS->done = std::move(done); fS->ended = std::move(ended);
  fS->out = std::make_shared<OwnSound>();
  OwnSound& o = *fS->out;
  o.plan = std::move(p);
  o.seed = s.exportSeed();
  fS->from = std::max(0., o.plan.from - 16);  // what still rings from before the loop is there when it begins
  o.before = s.tempo.span(fS->from, o.plan.from);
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
  dropOwn(*fS->out);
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
  j.to = o.plan.from + o.plan.beats + 4;  // a bar behind it: how the song goes on
  j.tail = .1;
  j.rate = 44100;
  j.seed = o.seed;
  s->running = true;
  s->e->bounce(j, s->dir, [s, end](bool ok, std::string res) {
    s->running = false;
    if (s->over) { dropOwn(*s->out); if (s->ended) s->ended(); return; }
    if (!ok) { dropOwn(*s->out); end(nullptr, res.find("cancelled") != std::string::npos ? "" : "Song could not be rendered"); return; }
    s->at += s->n;
    next(s);
  });
}

void dropOwn(const OwnSound& s) {
  std::error_code ec;
  fs::remove(fs::u8path(s.mix), ec);
  for (auto& f : s.files) fs::remove(fs::u8path(f), ec);
}

bool readOwn(const OwnSound& s, ai::Audio& mix, std::vector<PadPart>& parts, PadGround& g, std::string& err) {
  const double beat = 44100 * 60 / s.plan.bpm;
  // the file begins `before` seconds ahead of the loop; at the song's start there is less, and silence makes up for it
  const long long lack = std::max(0ll, std::llround(5 * beat) - std::llround(s.before * 44100));
  auto read = [&](const std::string& f, ai::Audio& a) {
    if (!ai::readWav(f, a, err)) return false;
    a = ai::stereo(a);
    if (lack) for (auto& c : a.ch) c.insert(c.begin(), (size_t)lack, 0.f);
    return true;
  };
  bool ok = read(s.mix, mix);
  for (size_t i = 0; ok && i < s.files.size(); ++i) {
    PadPart p{s.plan.parts[i].name, s.plan.parts[i].kind, {}, s.plan.parts[i].notes};
    ok = read(s.files[i], p.sound);
    parts.push_back(std::move(p));
  }
  dropOwn(s);
  g.name = s.plan.name; g.bpm = s.plan.bpm; g.beats = s.plan.beats; g.scale = s.plan.scale;
  g.first = (double)lack + s.before * 44100;
  return ok;
}

}  // namespace fn::ctl
