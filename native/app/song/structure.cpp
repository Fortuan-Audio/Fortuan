// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// See structure.h. The parts, their matches and the five shapes are the Structure Builder page's (29 and 30 Dec 2026), which
// came from two of Ilja's songs and from counted structures of other songs. They are hints, not laws.
#include "song/structure.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>

#include "song/song.h"

namespace fn::song {

const std::vector<PartType>& partTypes() {
  using K = PartKind;
  static const std::vector<PartType> t = {
      {"IN1", "Cold start", K::Opening, 2, 4},       {"IN2", "Filtered intro", K::Opening, 1, 8},  {"IN3", "Beat intro", K::Opening, 2, 8},
      {"IN4", "Vocal intro", K::Opening, 1, 4},      {"IN5", "Beat and vocals", K::Opening, 2, 8}, {"IN6", "Ambient intro", K::Opening, 1, 8},
      {"IN7", "Melody intro", K::Opening, 1, 8},     {"VS1", "Verse", K::Voice, 2, 8},             {"VS2", "Lifted verse", K::Voice, 3, 8},
      {"GR1", "Groove", K::Voice, 3, 8},             {"GR2", "Growing groove", K::Voice, 3, 16},   {"GR3", "Percussion", K::Voice, 2, 8},
      {"MD1", "Melody", K::Voice, 2, 8},             {"BU1", "Riser build", K::Rise, 3, 4},        {"BU2", "Vocal build", K::Rise, 2, 4},
      {"BU3", "Stop", K::Rise, 0, 1},                {"BU4", "Slow-down", K::Rise, 1, 2},          {"BU5", "Fill", K::Rise, 3, 2},
      {"BU6", "Fake-out", K::Rise, 3, 4},            {"BU7", "Drum roll", K::Rise, 3, 4},          {"BU8", "Filter sweep", K::Rise, 3, 8},
      {"BU9", "Bass cut", K::Rise, 2, 2},            {"BU10", "Echo out", K::Rise, 1, 1},          {"BU11", "Climbing melody", K::Rise, 3, 4},
      {"DR1", "Bass drop", K::Peak, 4, 8},           {"DR2", "Full drop", K::Peak, 5, 8},          {"DR3", "Anthem drop", K::Peak, 5, 8},
      {"DR4", "Twist drop", K::Peak, 5, 8},          {"DR5", "Half-time drop", K::Peak, 4, 8},     {"DR6", "Stripped drop", K::Peak, 3, 8},
      {"DR7", "Melody drop", K::Peak, 5, 16},        {"DR8", "Rolling drop", K::Peak, 5, 16},      {"DR9", "Bare drop", K::Peak, 3, 8},
      {"DR10", "Call and answer", K::Peak, 4, 8},    {"BK1", "Breakdown", K::Calm, 2, 8},          {"BK2", "Wind-down", K::Calm, 3, 4},
      {"BK3", "Ambient break", K::Calm, 1, 8},       {"BK4", "Piano break", K::Calm, 1, 8},        {"BK5", "Choir break", K::Calm, 1, 8},
      {"SW1", "Switch-up", K::Turn, 3, 8},           {"SW2", "Half-time switch", K::Turn, 3, 8},   {"SW3", "Key lift", K::Turn, 4, 8},
      {"OU1", "Reprise", K::Ending, 3, 8},           {"OU2", "Hard stop", K::Ending, 1, 1},        {"OU3", "Fade out", K::Ending, 2, 8},
      {"OU4", "Peeling off", K::Ending, 2, 8},       {"OU5", "Soft ending", K::Ending, 1, 8},
  };
  return t;
}

const char* partKindName(PartKind k) {
  static const char* n[] = {"Opening", "Vocals and groove", "Rise", "Peak", "Calm", "Turn", "Ending"};
  return n[(int)k];
}
SkColor partColour(PartKind k) {
  static const SkColor c[] = {0xff94a3b8, 0xff4cc9f0, 0xfffacc15, 0xfff87171, 0xff2dd4bf, 0xffb388ff, 0xffd6b48c};  // colour: the kind of part, the same in every theme
  return c[(int)k];
}

const PartType* partCoded(const char* code) {
  for (const PartType& t : partTypes())
    if (!std::strcmp(t.code, code)) return &t;
  return nullptr;
}

const PartType* partNamed(const std::string& name) {
  std::string s;
  for (unsigned char c : name) s += (char)std::tolower(c);
  while (!s.empty() && (std::isdigit((unsigned char)s.back()) || s.back() == ' ')) s.pop_back();
  if (s.empty()) return nullptr;
  for (const PartType& t : partTypes()) {
    std::string n = t.name;
    for (char& c : n) c = (char)std::tolower((unsigned char)c);
    if (n == s) return &t;
  }
  static const std::map<std::string, const char*> words = {
      {"intro", "IN3"},      {"verse", "VS1"},      {"chorus", "DR3"},    {"hook", "DR3"},       {"drop", "DR2"},       {"build", "BU1"},
      {"build-up", "BU1"},   {"buildup", "BU1"},    {"build up", "BU1"},  {"pre-chorus", "BU2"}, {"prechorus", "BU2"},  {"riser", "BU1"},
      {"break", "BK1"},      {"bridge", "SW1"},     {"switch", "SW1"},    {"outro", "OU3"},      {"ending", "OU3"},     {"end", "OU3"},
      {"solo", "MD1"},       {"interlude", "MD1"},  {"fade", "OU3"},      {"silence", "BU3"}};
  const auto w = words.find(s);
  return w == words.end() ? nullptr : partCoded(w->second);
}

int partFit(const PartType& a, const PartType& b, const PartType* before) {
  using K = PartKind;
  // build -> drop matches
  static const std::map<std::string, std::map<std::string, int>> match = {
      {"BU1", {{"DR2", 3}, {"DR3", 3}, {"DR1", 2}, {"DR4", 2}, {"DR5", 1}, {"DR6", 1}}},
      {"BU2", {{"DR2", 3}, {"DR3", 3}, {"DR1", 2}, {"DR4", 2}, {"DR5", 2}, {"DR6", 1}}},
      {"BU3", {{"DR4", 3}, {"DR2", 3}, {"DR5", 3}, {"DR1", 2}, {"DR3", 2}, {"DR6", 1}, {"SW1", 3}}},
      {"BU4", {{"SW1", 3}, {"DR5", 3}, {"DR4", 2}, {"DR1", 2}, {"DR2", 1}, {"DR3", 1}, {"DR6", 1}, {"BU3", 3}}},
      {"BU5", {{"DR2", 2}, {"DR3", 2}, {"DR1", 2}, {"DR4", 2}, {"DR5", 2}, {"DR6", 2}}},
      {"BU6", {{"DR6", 3}, {"DR1", 3}, {"BU1", 3}, {"BU3", 2}, {"DR2", 1}, {"DR3", 1}, {"DR4", 1}, {"DR5", 2}, {"DR9", 3}}},
      {"BU7", {{"DR4", 3}, {"DR8", 3}, {"DR1", 3}}},
      {"BU8", {{"DR8", 3}, {"DR1", 3}, {"DR2", 3}}},
      {"BU9", {{"DR1", 3}, {"DR8", 3}, {"DR10", 3}}},
      {"BU10", {{"DR9", 3}, {"DR5", 3}, {"DR10", 3}}},
      {"BU11", {{"DR7", 3}, {"DR3", 3}, {"DR2", 3}}},
  };
  if (b.kind == K::Opening) return 0;
  if (a.kind == K::Ending) return b.kind == K::Ending ? 2 : 0;
  if (!std::strcmp(a.code, "BU5") && b.kind == K::Peak) return before == &b ? 3 : 2;  // a fill back into the same drop
  if (const auto m = match.find(a.code); m != match.end())
    if (const auto v = m->second.find(b.code); v != m->second.end()) return v->second;
  if (b.kind == K::Peak) {
    if (a.kind == K::Peak) return &a == &b || b.energy >= a.energy ? 2 : 1;
    if (a.kind == K::Rise) return 2;
    return a.energy <= b.energy - 2 ? 2 : 1;  // straight in is normal, a clear step up is better
  }
  if (a.kind == K::Peak) return b.kind == K::Calm || b.kind == K::Rise || b.kind == K::Ending ? 3 : b.kind == K::Turn ? 2 : 1;
  if (!std::strcmp(a.code, "BU3")) return 2;  // after a stop anything may start
  if (a.kind == K::Rise) return b.kind == K::Rise || b.kind == K::Turn ? 2 : 1;  // a build that leads nowhere
  if (a.kind == K::Calm) return b.kind == K::Rise ? 3 : 2;
  if (a.kind == K::Opening) return b.kind == K::Voice || b.kind == K::Rise ? 3 : 2;
  if (b.kind == K::Ending) return 3;
  return 2;
}

const char* partFitWord(int fit) {
  static const char* w[] = {"clashes", "weak", "fine", "fits well"};
  return w[std::clamp(fit, 0, 3)];
}

std::vector<const PartType*> partsAfter(const PartType* a, const PartType* before) {
  std::vector<std::pair<int, const PartType*>> r;
  for (const PartType& t : partTypes()) {
    const int fit = a ? partFit(*a, t, before) : t.kind == PartKind::Opening ? 2 : 0;
    if (fit > 0) r.push_back({fit, &t});
  }
  std::stable_sort(r.begin(), r.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
  std::vector<const PartType*> out;
  for (const auto& p : r) out.push_back(p.second);
  return out;
}

const std::vector<SongShape>& songShapes() {
  static const std::vector<SongShape> s = {
      {"Arch", "Rises to one long middle", {{"IN2", 8}, {"VS1", 8}, {"VS2", 8}, {"BU1", 4}, {"DR2", 16}, {"DR3", 8}, {"BK2", 4}, {"OU1", 8}, {"OU3", 4}}},
      {"Staircase", "Each drop higher than the last", {{"IN3", 8}, {"VS1", 8}, {"BU2", 4}, {"DR1", 8}, {"BK1", 8}, {"BU1", 4}, {"DR2", 8}, {"BU3", 1}, {"DR4", 16}, {"OU2", 1}}},
      {"Wave", "Verse and drop come round again", {{"IN4", 4}, {"VS1", 8}, {"BU2", 4}, {"DR3", 8}, {"VS1", 8}, {"BU2", 4}, {"DR3", 8}, {"BK1", 8}, {"BU1", 4}, {"DR3", 16}, {"OU3", 4}}},
      {"Ramp", "One long climb", {{"IN2", 8}, {"GR1", 16}, {"VS2", 8}, {"GR1", 8}, {"BU1", 8}, {"DR2", 16}, {"BK2", 4}, {"OU3", 8}}},
      {"Episodes", "New scenes, switches between", {{"IN1", 4}, {"VS1", 16}, {"BU4", 2}, {"SW1", 16}, {"BU3", 1}, {"DR5", 8}, {"VS2", 8}, {"BU4", 2}, {"SW1", 8}, {"OU2", 1}}},
  };
  return s;
}

std::string partName(const PartType& t, const std::vector<Section>& have) {
  std::string name = t.name;
  for (int n = 2;; ++n) {
    if (std::none_of(have.begin(), have.end(), [&](const Section& s) { return s.name == name; })) return name;
    name = std::string(t.name) + " " + std::to_string(n);
  }
}

namespace {
std::vector<int> inOrder(const std::vector<Section>& L) {  // the song's own sections, by their start
  std::vector<int> r;
  for (int i = 0; i < (int)L.size(); ++i)
    if (!L[(size_t)i].side) r.push_back(i);
  std::stable_sort(r.begin(), r.end(), [&](int x, int y) { return L[(size_t)x].start < L[(size_t)y].start; });
  return r;
}
}  // namespace

std::vector<Seam> seamsOf(const std::vector<Section>& L) {
  std::vector<Seam> out;
  const std::vector<int> o = inOrder(L);
  for (size_t k = 1; k < o.size(); ++k) {
    const Section &x = L[(size_t)o[k - 1]], &y = L[(size_t)o[k]];
    const PartType *a = partNamed(x.name), *b = partNamed(y.name);
    if (!a || !b || std::fabs(x.start + x.len - y.start) > 1e-6) continue;
    const PartType* before = k >= 2 ? partNamed(L[(size_t)o[k - 2]].name) : nullptr;
    out.push_back({y.start, o[k - 1], o[k], partFit(*a, *b, before)});
  }
  return out;
}

Structure judge(const std::vector<Section>& L) {
  Structure r;
  std::vector<std::pair<const Section*, const PartType*>> p;
  for (int i : inOrder(L))
    if (const PartType* t = partNamed(L[(size_t)i].name)) p.push_back({&L[(size_t)i], t});
  if (p.size() < 3) return r;
  int score = 100;
  std::vector<std::pair<int, std::string>> said;  // what it costs, what to say
  auto say = [&](int cost, std::string s) { score -= cost; said.push_back({cost, std::move(s)}); };
  for (const Seam& s : seamsOf(L))
    if (s.fit < 2) say(s.fit == 0 ? 15 : 8, L[(size_t)s.a].name + " into " + L[(size_t)s.b].name + (s.fit == 0 ? " clashes" : " is weak"));
  using K = PartKind;
  int drops = 0, calm = 0;
  for (const auto& x : p) {
    drops += x.second->kind == K::Peak;
    calm += x.second->kind == K::Calm || x.second->kind == K::Rise;
  }
  if (!drops) say(20, "No drop or chorus yet");
  if (drops > 1 && !calm) say(12, "No rise or rest between drops");
  if (p.front().second->kind != K::Opening) say(5, "No intro");
  if (p.back().second->kind != K::Ending) say(8, "No ending");
  int same = 1;
  for (size_t i = 1; i < p.size(); ++i) {
    same = p[i].second == p[i - 1].second ? same + 1 : 1;
    if (same == 3) say(8, std::string(p[i].second->name) + " three times in a row");
  }
  std::stable_sort(said.begin(), said.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
  for (size_t i = 0; i < said.size() && i < 3; ++i) r.hints.push_back(said[i].second);
  r.score = std::clamp(score, 0, 100);
  return r;
}

}  // namespace fn::song
