// Fortuan Native: the song in words, for a screen reader (core/ui/reader.h): the tracks, the clips in sight, and what the
// arrow keys and the letter keys work on now.
#include <cmath>

#include "arrange/arrange.h"

namespace fn::ui {

namespace {
std::string kindOf(const song::Track& t) {
  return t.group ? "group" : t.bus ? "return" : t.audioKind() ? "audio track" : "instrument track";
}
std::string stateOf(const ArrangeScreen& s, const song::Track& t) {
  std::string v = kindOf(t);
  if (t.mute) v += ", muted";
  if (t.solo) v += ", solo";
  if (s.armed(t.id)) v += ", armed";
  if (t.frozen) v += ", frozen";
  return v;
}
// "bar 5 to 9", "bar 5.3 to 6"
std::string barsOf(const song::Song& s, double a, double b) {
  auto at = [&](double beat) {
    const std::string t = s.sigs.barBeat(beat);
    return t.size() > 2 && t.compare(t.size() - 2, 2, ".1") == 0 ? t.substr(0, t.size() - 2) : t;
  };
  return "bar " + at(a) + " to " + at(b);
}
std::string clipName(const song::Clip& k) { return k.name.empty() ? (k.midi ? "Note clip" : "Audio clip") : k.name; }
std::string clipState(const song::Song& s, const song::Clip& k) {
  std::string v = barsOf(s, k.start, k.start + k.len);
  if (k.mute) v += ", muted";
  if (k.held) v += ", locked";
  return v;
}
constexpr size_t kMost = 300;  // clips read out at once: a far zoomed-out song has thousands in sight
}  // namespace

void ArrHeaders::spokenParts(std::vector<SpokenPart>& out) const {
  const song::Song* s = fS->song();
  if (!s) return;
  for (int t = 0; t < (int)s->tracks.size() && t < (int)fS->fRowY.size(); ++t) {
    const song::Track& k = s->tracks[(size_t)t];
    const float top = fS->fRowY[(size_t)t] - fS->fV.y0;
    if (k.hidden || top + fS->rowHeight(t) < area().top() || top > area().bottom()) continue;
    SkRect r = nameRect(t);
    if (r.isEmpty() || r.left() < 0) r = SkRect::MakeXYWH(4, top + 2, bounds().width() - 8, 12);
    SpokenPart p{"track:" + k.id, {}, r};
    p.say.role = Role::Row;
    p.say.name = k.name;
    p.say.value = stateOf(*fS, k);
    p.say.chosen = fS->trackShown(t);
    out.push_back(std::move(p));
  }
}

void ArrTimeline::spokenParts(std::vector<SpokenPart>& out) const {
  const song::Song* s = fS->song();
  if (!s) return;
  const SkRect seen = area();
  for (int t = 0; t < (int)s->tracks.size() && t < (int)fS->fRowY.size() && out.size() < kMost; ++t) {
    const song::Track& k = s->tracks[(size_t)t];
    if (k.hidden) continue;
    for (int c = 0; c < (int)k.clips.size() && out.size() < kMost; ++c) {
      SkRect r = clipRect(t, c);
      if (!r.intersect(seen)) continue;
      const song::Clip& q = k.clips[(size_t)c];
      SpokenPart p{"clip:" + q.id, {}, r};
      p.say.role = Role::Row;
      p.say.name = clipName(q) + ", " + k.name;
      p.say.value = clipState(*s, q);
      p.say.chosen = fS->sel.count(q.id) > 0;
      out.push_back(std::move(p));
    }
  }
}

std::string ArrangeScreen::spokenNow() const {
  const song::Song* s = song();
  if (!s) return {};
  if (sel.size() > 1) return std::to_string(sel.size()) + " clips";
  if (sel.size() == 1)
    for (const song::Track& t : s->tracks)
      for (const song::Clip& c : t.clips) if (c.id == *sel.begin()) return clipName(c) + ", " + t.name + ", " + clipState(*s, c);
  if (masterSelected()) return "Master";
  if (selTrack < 0 || selTrack >= (int)s->tracks.size() || !trackShown(selTrack)) return {};
  const song::Track& t = s->tracks[(size_t)selTrack];
  return t.name + ", " + stateOf(*this, t);
}

}  // namespace fn::ui
