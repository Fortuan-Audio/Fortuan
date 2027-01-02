// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the assistant says what it hears (ears.h): the selected or named track, or the song, rendered and listened to.
// It never changes anything.
#include <atomic>

#include "ai/ai.h"
#include "ai/ear.h"
#include "ai/ears.h"
#include "ai/rx.h"
#include "ai/studio.h"
#include "samples/sound_model.h"
#include "song/song.h"
#include "song/tempo.h"

namespace fn::ai {
namespace {

// id "" = the whole song
std::string tell(Studio& S, const std::string& id) {
  if (!S.song()) return "Open a song first, then I can listen to it.";
  const std::string models = S.ai.dir + "/models", platform = S.ai.platform;
  return S.listen("Listening…", [id, models, platform](Ear& ear) -> Studio::Then {
    std::vector<std::string> ids;
    if (!id.empty()) {
      const Edit e(ear.song);
      const int at = e.track(id);
      if (e.kind(at) == "return") return [] { return std::string("I can't listen to a return on its own yet. Ask about the song or a track."); };
      if (e.kind(at) != "group") ids = {id};
      else {  // a group is what goes into it
        for (int i = 0; i < (int)e.tracks.size(); ++i) {
          if (e.kind(i) == "group" || e.kind(i) == "return") continue;
          for (int up = e.track(textOf(e.tracks[(size_t)i].get("grp"))), deep = 0; up >= 0 && deep < 32; up = e.track(textOf(e.tracks[(size_t)up].get("grp"))), ++deep)
            if (up == at) { ids.push_back(e.id(i)); break; }
        }
        if (ids.empty()) return [] { return std::string("That group is empty."); };
      }
    }
    const Ear::Span w = ear.busiest(16, ids);
    const Audio a = ear.render(ear.song, ids, w.from, w.to, id.empty());
    if (ear.off()) return nullptr;
    std::string name = "the song";
    if (!id.empty()) { const Edit e(ear.song); name = e.name(e.track(id)); }
    Ears e = listenTo(a, id.empty() ? "" : name);
    std::string note;
    if (!e.silent()) {
      auto m = smp::testSoundModel ? smp::testSoundModel() : std::make_shared<smp::SoundModel>(models, platform, nullptr);
      if (!m->installed()) note = "\nSwitch on Search by sound in the Samples tab, then I can also say what it sounds like.";
      else {
        std::string err;
        const std::atomic<bool> go{false};
        if (!m->ready(nullptr, go, err) || !judgeSound(*m, a, [&ear] { return ear.off(); }, e, err)) note = "\nThe sound model did not answer: " + err + ".";
      }
    }
    if (ear.off()) return nullptr;
    const fm::Value own = ear.song.get("bpm");
    const song::TempoMap tempo = song::tempoOf(ear.song, own.isNum() ? own.num() : ear.bpm);
    const std::string said = "I listened to " + name + ", " + w.where + ".\n" + describeEars(e, id.empty(), tempo.bpmAt(w.from), tempo.bpmAt(w.to - 1e-3)) + note;
    return [said] { return said; };
  });
}

std::string selectedId(const Studio& S) {
  if (!S.song()) return "";
  const Edit e(S.song()->value());
  const int i = S.selectedTrack();
  return i >= 0 && i < (int)e.tracks.size() ? e.id(i) : std::string();
}

std::string rule(Studio& S, const std::string& text) {
  const std::string s = rxErase(trimText(lowerText(text)), "^please\\s+|[.?!]+$");
  if (!rx(s, "\\bwhat (do|can|are) you hear(ing)?\\b|\\bwhat does (this|it|the .+) sound like\\b|^(listen to|describe) (this|the selected)( (track|sound))?$|^describe (the|this|my) (song|track|sound)$")) return "";
  if (rx(s, "\\bsong\\b|\\bmix\\b") || rx(s, "\\bwhat (do|can|are) you hear(ing)?$")) return tell(S, "");
  if (S.song()) {
    const Edit e(S.song()->value());
    int longest = -1;  // "bass lead" is the track Bass Lead, not the track Bass
    size_t len = 1;
    for (int i = 0; i < (int)e.tracks.size(); ++i) {
      const std::string nm = trimText(lowerText(e.name(i)));
      if (nm.size() > len && s.find(nm) != std::string::npos) { longest = i; len = nm.size(); }
    }
    if (longest >= 0) return tell(S, e.id(longest));
    const std::vector<std::string> named = S.find(e, s);
    if (!named.empty()) return tell(S, named.front());
  }
  return tell(S, selectedId(S));
}

}  // namespace

void addHearSkills(Studio& st) {
  Studio* S = &st;
  Skill s;
  s.id = "hear";
  s.title = "What I hear";
  s.menu = {{"Mix", "Listen", "What do you hear?"}, {"Mix", "Listen", "Describe this track"}};
  s.local = [S](const std::string& t) { return rule(*S, t); };
  s.sys = [] { return std::string("Hearing: listen_to says what a track or the song sounds like (words from a model on this computer) and what was measured. It never changes anything."); };
  s.tools = {{"listen_to", "Listen to one track, or the whole song when no track is given: what it sounds like, style, feel, key, loudness, tone and width.", toolSchema({{"track", "string", "default the whole song"}}),
              [S](const Json& in) {
                if (!S->song()) return std::string("Open a song first.");
                if (in.get("track").empty()) return tell(*S, "");
                const Edit e(S->song()->value());
                const std::string id = S->trackArg(e, Json(in.get("track")));
                if (id.empty()) return std::string("No track called " + in.get("track") + ".");
                return tell(*S, id);
              }}};
  st.ai.skills.add(std::move(s), true);
}

}  // namespace fn::ai
