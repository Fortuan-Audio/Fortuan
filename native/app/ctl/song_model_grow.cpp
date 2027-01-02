// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what Grow reads from the open song and writes back (ctl::Model, see ctl/grow_pads.h). A clip's notes inside
// what is heard of it, and the knobs of the track's instrument and effects that Grow may move. A knob with automation or a
// clip envelope is left out: turning it would switch that off.
#include <algorithm>
#include <cmath>

#include "arrange/arrange.h"
#include "ctl/song_model.h"
#include "edits.h"
#include "json.h"
#include "song/knobs.h"

namespace fn::ctl {
namespace grow = perform::grow;

CGrow SongModel::growRead(int track, const std::string& clipId) {
  CGrow r;
  auto* s = fArr.song();
  if (!s || track < 0 || track >= (int)s->tracks.size()) return r;
  const CClip w = clipId.empty() ? clip(track) : CClip();
  const std::string id = clipId.empty() ? w.id : clipId;
  int t, ci;
  if (id.empty() || w.slot || !s->findClip(id, t, ci) || t != track) return r;
  const song::Clip& c = s->tracks[(size_t)t].clips[(size_t)ci];
  if (!c.midi || c.len <= 0) return r;
  r.clip = c.id;
  r.name = c.name;
  grow::Clip& g = r.now;
  g.len = c.len;
  g.bar = std::max(1.0, s->sigs.at(c.start).barLen());
  g.root = keyRoot();
  g.mask = 0;
  for (int d : scale()) g.mask |= 1u << (((g.root + d) % 12 + 12) % 12);
  if (!g.mask) g.mask = 0xfff;
  g.drums = tracks()[(size_t)track].drum;
  for (const auto& n : s->clipNotes(c.id))
    if (!n.m && n.s >= c.off - 1e-6 && n.s < c.off + c.len - 1e-6)
      g.notes.push_back({n.s - c.off, n.l, n.p, (float)n.v, n.raw.isObj() ? fm::json::toText(n.raw) : std::string()});

  // ---- the song around it: where its phrases (4 bars, counted from its section) and sections end ...
  const double end = c.start + c.len, phrase = 4 * g.bar;
  double from = 0;
  for (const song::Section& x : s->sections)
    if (!x.side && x.start <= c.start + 1e-6 && c.start < x.start + x.len) from = x.start;
  const bool repeats = (!c.rg.empty() || !c.link.empty()) && c.len < phrase - 1e-6;  // one content in several places
  if (!repeats) {
    for (double e = from + (std::floor((c.start - from) / phrase) + 1) * phrase; e <= end + 1e-6; e += phrase) g.ends.push_back({e - c.start, false});
    for (const song::Section& x : s->sections) {
      const double e = x.start + x.len - c.start;
      if (x.side || e <= 1e-6 || e > c.len + 1e-6) continue;
      const auto at = std::find_if(g.ends.begin(), g.ends.end(), [&](const grow::End& y) { return std::fabs(y.at - e) < .05; });
      if (at != g.ends.end()) at->section = true;
      else g.ends.push_back({e, true});
    }
    std::sort(g.ends.begin(), g.ends.end(), [](const grow::End& a, const grow::End& b) { return a.at < b.at; });
  }
  g.mid = g.ends.empty();

  // ... and, under a bass line, the kick: the lowest drum of each drum track, where it sounds along with this clip
  std::vector<int> pitches;
  for (auto& n : g.notes) pitches.push_back(n.p);
  std::sort(pitches.begin(), pitches.end());
  if (!g.drums && !pitches.empty() && pitches[pitches.size() / 2] < 52) {
    const auto all = tracks();
    for (size_t k = 0; k < s->tracks.size() && k < all.size(); ++k) {
      if ((int)k == track || !all[k].drum) continue;
      int kick = 128;  // General MIDI's kick, else the lowest drum the track plays
      for (const song::Clip& x : s->tracks[k].clips)
        if (x.midi)
          for (const auto& n : x.notes) kick = std::min(kick, n.p == 35 || n.p == 36 ? 0 : (int)n.p);
      for (const song::Clip& x : s->tracks[k].clips) {
        if (!x.midi || x.mute || x.start >= end || x.start + x.len <= c.start) continue;
        for (const auto& n : x.notes) {
          const double at = x.start + n.s - c.start;  // a drawn clip's notes count from its start
          if ((kick == 0 ? n.p == 35 || n.p == 36 : n.p == kick) && n.s >= -1e-6 && n.s < x.len - 1e-6 && at >= -.05 && at < c.len) g.ties.push_back(std::max(0.0, at));
        }
      }
    }
    std::sort(g.ties.begin(), g.ties.end());
  }

  // ... and what harmony sounds: the chord lane, else three notes or more the other instruments play together, half a bar at a time
  if (!g.drums) {
    const auto all = tracks();
    const auto lane = s->chords();
    const double half = std::max(1.0, g.bar / 2);
    for (double at = 0; at < g.len - 1e-6; at += half) {
      const double a = c.start + at, b = std::min(c.start + g.len, a + half), mid = (a + b) / 2;
      unsigned mask = 0;
      for (const auto& h : lane)
        if (mid >= h.b && mid < h.b + h.l) {
          const char* q = h.q.c_str();
          const std::string_view k = q;
          const unsigned shape = k == "min" ? 0x089 : k == "dim" ? 0x049 : k == "aug" ? 0x111 : k == "sus2" ? 0x085 : k == "sus4" ? 0x0a1
                                 : k == "maj7" ? 0x891 : k == "min7" ? 0x489 : k == "dom7" ? 0x491 : 0x091;
          const int root = ((h.r % 12) + 12) % 12;
          mask = ((shape << root) | (shape >> (12 - root))) & 0xfff;
        }
      if (!mask) {
        for (size_t k = 0; k < s->tracks.size() && k < all.size(); ++k) {
          if ((int)k == track || all[k].drum || s->tracks[k].mute) continue;
          for (const song::Clip& x : s->tracks[k].clips) {
            if (!x.midi || x.mute || x.start >= b || x.start + x.len <= a) continue;
            for (const auto& n : x.notes) {
              const double from = x.start + std::max(0.0, (double)n.s), to = x.start + std::min(x.len, (double)n.s + n.l);
              if (std::min(to, b) - std::max(from, a) >= .25) mask |= 1u << (n.p % 12);
            }
          }
        }
        int notes = 0;
        for (int p = 0; p < 12; ++p) notes += (mask >> p) & 1;
        if (notes < 3) mask = 0;  // a bass root alone is no chord
      }
      if (mask) g.harmony.push_back({at, at + half, mask});
    }
  }

  for (const CDevice& d : devices(track)) {
    if (d.track) continue;
    for (const std::string& id : d.params) {
      if (g.knobs.size() >= 24) break;
      const std::string q = pid(id);
      const CParam p = param(id);
      if (!p.valid() || s->pauto.count(q) || c.env.count("e:" + q)) continue;
      if (const grow::Role role = grow::roleOf(p.name); role != grow::Role::None) g.knobs.push_back({id, role, (float)p.norm});
    }
  }

  for (const song::Track& o : s->tracks)
    for (const song::Clip& x : o.clips) {
      if (x.id == c.id || !x.midi || x.mute || x.notes.empty() || r.others.size() >= 8) continue;
      grow::Other other;
      other.len = std::max(1.0, x.len);
      for (auto& n : x.notes) if (n.s < x.len) other.onsets.push_back(n.s);
      std::sort(other.onsets.begin(), other.onsets.end());
      other.onsets.erase(std::unique(other.onsets.begin(), other.onsets.end(), [](double a, double b) { return b - a < .06; }), other.onsets.end());
      if (other.onsets.size() > 1) r.others.push_back(std::move(other));
    }

  const fm::Value kept = s->clipValue(c.id).get("grow");
  if (kept.isStr()) r.saved = std::string(kept.str());
  return r;
}

bool SongModel::growWrite(const std::string& id, const std::vector<grow::Knob>& knobs, const grow::Child& v, const std::string& saved) {
  auto* s = fArr.song();
  int t, ci;
  if (!s || !s->findClip(id, t, ci)) return false;
  const song::Clip& c = s->tracks[(size_t)t].clips[(size_t)ci];
  const double off = c.off, len = c.len;
  std::vector<song::Song::ENote> out;
  for (auto& n : s->clipNotes(id))  // muted notes and those outside what is heard stay as they are
    if (n.m || n.s < off - 1e-6 || n.s >= off + len - 1e-6) out.push_back(n);
  for (const grow::Note& n : v.notes) {
    song::Song::ENote e;
    fm::Value raw;
    std::string err;
    if (!n.extra.empty() && fm::json::read(n.extra, raw, err)) e = song::Song::notesFrom(fm::makeArr({raw})).front();
    e.s = off + n.s, e.l = n.l, e.p = n.p, e.v = n.v;
    out.push_back(std::move(e));
  }
  s->endGesture();
  const bool ok = s->editClip(id, "Grow variation", [&](fm::Value& x) {
    x = fm::objWith(x, fm::key("notes"), song::Song::notesValue(out));
    x = fm::objWith(x, fm::key("grow"), fm::Value::str(saved));
    return true;
  });
  if (!ok) return false;
  if (!autoRecording())  // a write mode would record the knobs as automation
    for (size_t i = 0; i < knobs.size() && i < v.knobs.size(); ++i) {
      const std::string q = pid(knobs[i].id);
      const double now = fArr.knobNow(q);
      if (now < 0 || std::fabs(now - v.knobs[i]) < 2e-3 || s->pauto.count(q)) continue;
      fArr.turnKnob(q, v.knobs[i]);
      fArr.holdKnob(q, false);
    }
  fArr.edited(true);
  return true;
}

}  // namespace fn::ctl
