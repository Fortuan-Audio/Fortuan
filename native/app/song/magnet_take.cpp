// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "song/magnet_take.h"

#include "engine/core/key_magnet.h"
#include "scene.h"
#include "song/song.h"

namespace fn::song {
using fm::Value;

bool takeNote(const Value& n, int& pressed, int& heard, TakeAs& as) {
  const Value take = n.get("kmPlayed");
  if (!take.isArr() || take.size() < 2 || !take.at(0).isNum() || !take.at(1).isNum()) return false;
  pressed = (int)take.at(0).num();
  heard = (int)take.at(1).num();
  const int how = take.at(2).isNum() ? (int)take.at(2).num() : 0;
  as = how == 1 ? TakeAs::Pressed : how == 2 ? TakeAs::Now : TakeAs::Heard;
  // a note that was moved since is a written one
  return heard >= 0 && heard <= 127 && n.get("p").isNum() && (int)n.get("p").num() == pressed;
}

int heardElsewhere(const Value& note, int pitch) {
  int p, h;
  TakeAs as;
  return note.isObj() && takeNote(note, p, h, as) && as == TakeAs::Heard && p == pitch && h != p ? h : -1;
}

MagnetTake magnetTake(const Value& clip) {
  MagnetTake r;
  const Value notes = clip.get("notes");
  for (size_t i = 0; i < notes.size(); ++i) {
    int p, h;
    TakeAs as;
    if (!takeNote(notes.at(i), p, h, as)) continue;
    if (!r.notes++) r.as = as;
    else r.mixed |= as != r.as;
    r.moved += p != h;
  }
  return r;
}

bool recallsTakes(const Value& kmag) {
  const auto mode = al::magnet::trackMode(kmag.get("mode").str(), kmag.get("role").str());
  return kmag.get("on").boolean() && mode != al::magnet::Mode::Off && mode != al::magnet::Mode::Guide;
}

static int change(Song& s, const std::vector<std::string>& clips, const char* label, const std::function<bool(Value&, int, int, TakeAs)>& f) {
  const size_t steps = s.history().undoSteps().size();
  int n = 0;
  for (const auto& id : clips)
    n += s.editClip(id, label, [&](Value& clip) {
      const Value notes = clip.get("notes");
      std::vector<Value> out;
      bool any = false;
      for (size_t i = 0; i < notes.size(); ++i) {
        Value note = notes.at(i);
        int p, h;
        TakeAs as;
        if (takeNote(note, p, h, as)) any |= f(note, p, h, as);
        out.push_back(std::move(note));
      }
      if (any) clip = fm::objWith(clip, fm::key("notes"), fm::makeArr(std::move(out)));
      return any;
    });
  if (n > 1) s.squashSince(steps, label);
  return n;
}

int setMagnetTake(Song& s, const std::vector<std::string>& clips, TakeAs to) {
  return change(s, clips, "Key Magnet take", [to](Value& note, int p, int h, TakeAs as) {
    if (as == to) return false;
    std::vector<Value> take{Value::num(p), Value::num(h)};
    if (to != TakeAs::Heard) take.push_back(Value::num((int)to));
    note = fm::objWith(note, fm::key("kmPlayed"), fm::makeArr(std::move(take)));
    return true;
  });
}

int writeHeard(Song& s, const std::vector<std::string>& clips) {
  return change(s, clips, "Write heard notes", [](Value& note, int, int h, TakeAs) {
    note = fm::objWithout(fm::objWith(note, fm::key("p"), Value::num(h)), fm::key("kmPlayed"));
    return true;
  });
}

}  // namespace fn::song
