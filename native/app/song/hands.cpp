// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "song/hands.h"

#include <cmath>

#include "../engine/core/mod_watch.h"
#include "../engine/core/note_sense.h"
#include "../model/scene.h"
#include "song/knobs.h"
#include "song/song.h"

namespace fn::song {
using fm::Value;
namespace h = al::hands;

namespace {
constexpr double kPlays = 1500;  // ms after the last note that still count as playing
Value written(const std::vector<h::Moment>& L) {
  std::vector<Value> o;
  auto put = [&](double v) { o.push_back(Value::num(std::round(v * 1e4) / 1e4)); };
  for (const h::Moment& m : L) { for (double x : m.f) put(x); put(m.v); }
  return fm::makeArr(std::move(o));
}
Value changed(const Value& list, size_t at, const Value& v) {
  std::vector<Value> o;
  for (size_t i = 0; i < list.size(); ++i) o.push_back(i == at ? v : list.at(i));
  return fm::makeArr(std::move(o));
}
bool learns(const Value& m) {
  const Value l = m.get("p").get("learn");
  return m.get("type").str() == "hands" && !modOff(m) && !(l.isBool() ? !l.boolean() : l.isNum() && l.num() == 0);
}
}  // namespace

std::vector<h::Moment> handsMoments(const Value& route) {
  std::vector<h::Moment> o;
  const Value x = route.get("ex");
  for (size_t i = 0; i + h::N < x.size() && o.size() < (size_t)h::MOST; i += h::N + 1) {
    h::Moment m;
    bool good = true;
    for (size_t k = 0; k <= h::N; ++k) {
      const Value v = x.at(i + k);
      good = good && v.isNum() && std::isfinite(v.num());
      (k < h::N ? m.f[k] : m.v) = good ? h::clip(v.num()) : 0;
    }
    if (good) o.push_back(m);
  }
  h::fit(o);
  return o;
}

size_t handsLearned(const Value& mod) {
  size_t n = 0;
  const Value R = mod.get("routes");
  for (size_t i = 0; i < R.size(); ++i) n += handsMoments(R.at(i)).size();
  return n;
}

Value handsForget(const Value& mod) {
  Value R = mod.get("routes");
  for (size_t i = 0; i < R.size(); ++i) R = changed(R, i, fm::objWithout(R.at(i), fm::key("ex")));
  return fm::objWith(mod, fm::key("routes"), R);
}

std::string handsWatch(const std::string& pid, const std::string& mod) { return pid + "#" + mod; }

std::vector<HandsLesson> handsAsk(const Song& s, const std::string& pid, double at) {
  std::vector<HandsLesson> o;
  const int ti = s.trackIndex(pidTrack(pid));
  if (ti < 0) return o;
  const Value M = s.value().get("tracks").at((size_t)ti).get("mods");
  for (size_t i = 0; i < M.size(); ++i) {
    const Value m = M.at(i), R = m.get("routes");
    if (!learns(m)) continue;
    for (size_t r = 0; r < R.size(); ++r) {
      if (R.at(r).get("pid").str() != pid) continue;
      const std::string id(m.get("id").str());
      const auto w = al::modWatch(handsWatch(pid, id), false);
      if (!w || !w->fresh() || w->v[h::N + 1].load() > kPlays) continue;
      HandsLesson l{pid, id, {}};
      for (int k = 0; k < h::N; ++k) l.m.f[k] = h::clip(w->v[k].load());
      l.m.v = h::clip(at + w->v[h::N].load());  // what was heard: the hand's place and what this one added
      o.push_back(l);
    }
  }
  return o;
}

bool handsWrite(Song& s, const std::vector<HandsLesson>& L) {
  if (L.empty()) return false;
  bool any = false;
  s.reopenStep();  // the turn ended its step; what it taught belongs to it
  for (const HandsLesson& l : L) {
    const int ti = s.trackIndex(pidTrack(l.pid));
    if (ti < 0) continue;
    s.amendNext();
    any |= s.editTrack(ti, "Learn from your hand", [&](Value& t) {
      const Value M = t.get("mods");
      for (size_t i = 0; i < M.size(); ++i) {
        if (M.at(i).get("id").str() != l.mod) continue;
        const Value R = M.at(i).get("routes");
        for (size_t r = 0; r < R.size(); ++r) {
          if (R.at(r).get("pid").str() != l.pid) continue;
          auto ex = handsMoments(R.at(r));
          h::learn(ex, l.m);
          const Value m = fm::objWith(M.at(i), fm::key("routes"), changed(R, r, fm::objWith(R.at(r), fm::key("ex"), written(ex))));
          t = fm::objWith(t, fm::key("mods"), changed(M, i, m));
          return true;
        }
      }
      return false;
    });
    s.amendNext(false);
  }
  s.endGesture();
  return any;
}

bool keepSungNotes(Song& s, int ti) {
  if (ti < 0 || ti >= (int)s.tracks.size()) return false;
  bool any = false;
  auto kept = [&](const Value& t) {
    const Value F = t.get("fx");
    Value next = F;
    for (size_t i = 0; i < F.size(); ++i) {
      const Value f = F.at(i), p = f.get("p");
      if (f.get("type").str() != "voice" || !fm::scene::truthy(p.get("sense"))) continue;
      const auto n = al::noteSense(s.tracks[(size_t)ti].id + ":" + std::string(f.get("id").str()), false);
      const std::string text = n ? n->text() : "";
      if (text.empty() || p.get("mem").str() == text) continue;
      next = changed(next, i, fm::objWith(f, fm::key("p"), fm::objWith(p, fm::key("mem"), Value::str(text))));
      any = true;
    }
    return any ? fm::objWith(t, fm::key("fx"), next) : t;
  };
  kept(s.value().get("tracks").at((size_t)ti));
  if (!any) return false;
  return s.editTrack(ti, "Record", [&](Value& t) { t = kept(t); return true; });
}

}  // namespace fn::song
