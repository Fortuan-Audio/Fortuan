// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Sound history, see sound_history.h.
#include "rest/sound_history.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <utility>

#include "../dsp/al_mixmeasure.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "json.h"
#include "rest/analysis.h"
#include "rest/foresight.h"
#include "rest/mixstore.h"
#include "rest/rest_util.h"
#include "samples/install.h"

namespace fn::rest {
using fm::Value;

namespace soundhist {
namespace {
using al::mm::Track;
constexpr double kLevel = .3, kMoment = 1.5, kTone = .8, kSide = .6;  // dB: smaller is not heard, or is the same noise drawn again
double db(double p) { return 10 * std::log10(std::max(p, 1e-12)); }
std::string num(double v) { char b[24]; std::snprintf(b, sizeof b, "%.1f", v); return b; }

struct Sum { double level = -120, left = 0, right = 0; std::vector<double> band; };
Sum sum(const Track& t, double lead) {
  Sum s;
  double p = 0;
  size_t n = 0;
  for (size_t i = (size_t)(lead / al::mm::kPowSec); i < t.powOut.size(); ++i, ++n) p += t.powOut[i];
  s.level = db(n ? p / (double)n : 0);
  for (size_t i = (size_t)(lead * t.waveRate) * 2; i + 1 < t.wave.size(); i += 2) {
    const double l = t.wave[i] / 16384., r = t.wave[i + 1] / 16384.;
    s.left += l * l;
    s.right += r * r;
  }
  s.band.assign(al::mm::kBandsN, 0);
  for (int k = (int)(lead / al::mm::kSpecSec); k < t.specs(); ++k)
    for (int b = 0; b < al::mm::kBandsN; ++b) s.band[(size_t)b] += std::pow(10, t.mid[(size_t)(k * al::mm::kBandsN + b)] / 10.) + std::pow(10, t.side[(size_t)(k * al::mm::kBandsN + b)] / 10.);
  return s;
}

// one track: how far apart (0 = the same), and in words
double apart(const Track& a, const Track& b, double lead, std::string& how) {
  const Sum x = sum(a, lead), y = sum(b, lead);
  if (x.level < -70 && y.level < -70) return 0;
  if (x.level < -70) { how = "was silent before"; return 40; }
  if (y.level < -70) { how = "went silent"; return 40; }
  const double d = y.level - x.level;
  // the tone: bands within 40 dB of the loudest, without the level
  const double top = std::max(*std::max_element(x.band.begin(), x.band.end()), *std::max_element(y.band.begin(), y.band.end())) * 1e-4;
  std::vector<std::pair<int, double>> e;
  double mean = 0;
  for (int i = 0; i < al::mm::kBandsN; ++i)
    if (x.band[(size_t)i] > top || y.band[(size_t)i] > top) { e.push_back({i, std::clamp(db(y.band[(size_t)i]) - db(x.band[(size_t)i]), -30., 30.)}); mean += e.back().second; }
  double tone = 0, tilt = 0;
  if (!e.empty()) {
    mean /= (double)e.size();
    const double mid = (e.front().first + e.back().first) / 2.;
    for (auto& [i, v] : e) { tone += std::fabs(v - mean); tilt += (v - mean) * (i - mid); }
    tone /= (double)e.size();
  }
  const double side = std::clamp(db(y.right) - db(y.left), -30., 30.) - std::clamp(db(x.right) - db(x.left), -30., 30.);
  // the moments: a tenth of a second at a time, without the level
  double most = 0;
  const size_t from = (size_t)(lead / al::mm::kPowSec), n = std::min(a.powOut.size(), b.powOut.size());
  float peak = 0;
  for (size_t i = from; i < n; ++i) peak = std::max({peak, a.powOut[i], b.powOut[i]});
  size_t off = 0;
  for (size_t i = from; i < n; ++i)
    if (std::max(a.powOut[i], b.powOut[i]) > peak * 1e-3f)
      if (const double m = std::fabs(db(b.powOut[i]) - db(a.powOut[i]) - d); m > kMoment) { ++off; most = std::max(most, std::min(m, 30.)); }
  if (off < 2) most = 0;
  double w = 0;
  auto say = [&](double v, double least, const std::string& t) { if (v > least && v / least > w) { w = v / least; how = t; } };
  say(std::fabs(d), kLevel, num(std::fabs(d)) + " dB " + (d > 0 ? "louder" : "quieter"));
  say(tone, kTone, std::fabs(tilt) > 10 * tone ? (tilt > 0 ? "brighter" : "darker") : "other tone");
  say(std::fabs(side), kSide, side > 0 ? "further right" : "further left");
  say(most, kMoment * 2, "played differently");
  return w;
}
}  // namespace

std::string changed(const al::mm::Result& was, const al::mm::Result& is, double lead, const std::map<std::string, std::string>& names) {
  if (std::fabs(was.seconds - is.seconds) > .02 * std::max(was.seconds, is.seconds)) return "Tempo changed";
  auto name = [&](const std::string& id) { const auto n = names.find(id); return id == "@master" ? std::string("Master") : n != names.end() && !n->second.empty() ? n->second : std::string("A track"); };
  std::vector<std::pair<double, std::string>> all;
  std::string how;
  const Track *m0 = was.find("@master"), *m1 = is.find("@master");
  const double whole = m0 && m1 ? apart(*m0, *m1, lead, how) : 0;
  if (whole <= 0) return "";  // the song sounds the same: a track nobody hears does not count
  const std::string wholeHow = how;
  for (auto& t : is.tracks) {
    if (t.id == "@master") continue;
    const Track* o = was.find(t.id);
    if (!o) { if (sum(t, lead).level > -70) all.push_back({50, name(t.id) + ": added"}); continue; }
    if (const double d = apart(*o, t, lead, how); d > 0) all.push_back({d, name(t.id) + ": " + how});
  }
  for (auto& t : was.tracks) if (t.id != "@master" && !is.find(t.id) && sum(t, lead).level > -70) all.push_back({50, name(t.id) + ": removed"});
  if (all.empty()) return "Master: " + wholeHow;
  std::stable_sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.first > b.first; });
  return all[0].second + (all.size() > 1 ? ". " + all[1].second : "") + (all.size() > 2 ? ". " + std::to_string(all.size() - 2) + " more" : "");
}
}  // namespace soundhist

struct SoundHistory::Heard {
  size_t key = 0;
  std::string scene, rest;
  double bpm = 120, lead = 0;  // seconds of lead
  std::map<std::string, std::string> names;
  std::shared_ptr<al::mm::Result> r;
};
struct SoundHistory::Run {
  explicit Run(int n) : s(n) {}
  std::vector<Version> line;
  std::function<void(const Told&)> tell;
  soundhist::Search s;
  std::map<int, Heard> heard;
  const void* song = nullptr;
  double from = 0, a = 0, b = 0;
  std::string bars, told;
  double due = 0;
  bool rendering = false, failed = false;
};

SoundHistory::SoundHistory(AppCore& app) : fApp(app) { setHidden(true); }
SoundHistory::~SoundHistory() { fRun.reset(); }

void SoundHistory::find(std::vector<Version> line, std::function<void(const Told&)> tell) {
  stop();
  song::Song* S = songOf(fApp);
  fRun = std::make_shared<Run>((int)line.size());
  fRun->line = std::move(line);
  fRun->tell = std::move(tell);
  fRun->song = S;
  if (!S) return finish(0, "No song is open");
  if (fRun->line.size() < 2) return finish(0, "No older version");
  for (int i = 0; i < (int)S->tracks.size(); ++i) if (!S->standbyPlugs(i).empty()) return finish(0, "Not for songs with plug-ins yet");
  for (auto& f : S->masterFx) if (f.type == "vst3") return finish(0, "Not for songs with plug-ins yet");
  MixStore::of(fApp, MixStore::Bars).bars(fRun->a, fRun->b);
  if (fRun->b <= fRun->a) return finish(0, "No bars to compare");
  fRun->from = std::max(0., fRun->a - foresight::kLead);
const std::string first = S->sigs.bar(fRun->a), last = S->sigs.bar(fRun->b - .05);
  fRun->bars = first == last ? "Bar " + first : "Bars " + first + " to " + last;
  if (fKept.size() > 60) fKept.clear();
  say("Listening…");
  wakeAt(now() + .05);
}

void SoundHistory::stop() {
  if (!fRun) return;
  const bool r = fRun->rendering;
  fRun.reset();
  if (r) fApp.arrangement()->engine().cancelBounce();
}

void SoundHistory::say(const std::string& text) {
  if (fRun->told == text) return;
  fRun->told = text;
  fRun->tell({false, 0, text});
}
void SoundHistory::finish(int id, const std::string& text) {
  auto run = std::move(fRun);
  fRun.reset();
  run->tell({true, id, text});
}

void SoundHistory::wake(double t) {
  if (!fRun || fRun->rendering) return;
  if (t < fRun->due - 1e-6) return wakeAt(fRun->due);
  step();
}

// reads version i, and what its bars depend on
bool SoundHistory::prepare(int i) {
  song::Song* S = songOf(fApp);
  Value v;
  song::Song old;
  if (!fRun->line[(size_t)i].read(v) || !old.openValue(v, S->name)) return false;
  Heard h;
  h.scene = S->sceneJsonOf(v, 48000, S->audioDir());
  h.rest = old.autoListJson();
  h.bpm = old.bpm;
  h.lead = old.tempo.secOf(fRun->a) - old.tempo.secOf(fRun->from);
  for (auto& t : old.tracks) h.names[t.id] = t.name;
  double top = old.bpm;
  for (auto& p : old.tempo.pts) top = std::max(top, p.bpm);
  Value sc;
  std::string e;
  if (!fm::json::read(h.scene, sc, e)) return false;
  // where the mix begins is a part of the key: keys() holds the piece's own ends
  h.key = foresight::keys(sc, h.rest + fm::json::toText(v.get("tempo")), {{fRun->a, fRun->b}}, top)[0];
  if (const auto k = fKept.find(h.key); k != fKept.end()) h.r = k->second;
  fRun->heard[i] = std::move(h);
  return true;
}

void SoundHistory::step() {
  ui::ArrangeScreen* A = fApp.arrangement();
  song::Song* S = songOf(fApp);
  auto later = [&](const char* why) { say(why); fRun->due = now() + quietSec; wakeAt(fRun->due); };
  if (!A || S != fRun->song) return finish(0, "Another song is open");
  if (A->playing() || A->recording()) return later("Waits until you stop");
  if (A->engine().loading() || pendingBounces()) return later("Waits for its turn");
  auto& s = fRun->s;
  const int n = (int)fRun->line.size(), i = s.next();
  auto ready = [&](int k) { return fRun->heard.count(k) || prepare(k); };
  if (!ready(0)) return finish(0, "This version could not be read");
  if (i < 0) {
    if (s.hi >= n) return finish(0, fRun->bars + (fRun->bars[3] == 's' ? " sound" : " sounds") + " the same in all " + std::to_string(n) + " versions");
    Heard &is = fRun->heard[s.lo], &was = fRun->heard[s.hi];
    if (!is.r) return render(s.lo);  // it was known by its content alone
    auto names = was.names;
    for (auto& [id, nm] : is.names) names[id] = nm;
    std::string what = soundhist::changed(*was.r, *is.r, is.lead, names);
    return finish(fRun->line[(size_t)s.lo].id, fRun->bars + " began to sound like this here. " + (what.empty() ? "Many small changes" : what) + ".");
  }
  if (!ready(i)) {  // one that cannot be read: the one beside it, as long as there is one
    fRun->line.erase(fRun->line.begin() + i);
    std::map<int, Heard> h;
    for (auto& [k, x] : fRun->heard) h[k > i ? k - 1 : k] = std::move(x);
    fRun->heard = std::move(h);
    if (s.hi > i) --s.hi;
    return wakeAt(now() + .01);
  }
  Heard &ref = fRun->heard[0], &h = fRun->heard[i];
  if (h.key == ref.key) { s.tell(i, true); return wakeAt(now() + .01); }
  if (!ref.r) return render(0);
  if (!h.r) return render(i);
  s.tell(i, soundhist::changed(*h.r, *ref.r, ref.lead, {}).empty());
  wakeAt(now() + .01);
}

void SoundHistory::render(int i) {
  Heard& h = fRun->heard[i];
  if (const auto k = fKept.find(h.key); k != fKept.end()) { h.r = k->second; return wakeAt(now() + .01); }
  int left = 1;
  for (int w = fRun->s.hi - fRun->s.lo; w > 1; w = (w + 1) / 2) ++left;
  say("Listening… " + std::to_string(left) + (left > 1 ? " versions to go" : " version to go"));
  song::Engine::BounceJob j;
  j.scene = h.scene;
  j.autoList = h.rest;
  j.from = fRun->from;
  j.to = fRun->b;
  static int count = 0;
  j.out = renderDir() + "/sound-history-" + std::to_string(++count) + ".mixm";
  fRun->rendering = true;
  AppCore* ap = &fApp;
  bouncePending(*ap, 1);
  fApp.arrangement()->engine().measure(j, renderDir(), [this, ap, w = std::weak_ptr<Run>(fRun), i, out = j.out](bool ok, std::string res) {
    bouncePending(*ap, -1);
    auto r = std::make_shared<al::mm::Result>();
    const bool got = ok && al::mm::read(out, *r);
    std::error_code ec;
    std::filesystem::remove(out, ec);
    const auto run = w.lock();
    if (!run || run != fRun) return;  // stopped, or another question
    run->rendering = false;
    if (got) {
      ++fRenders;
      fKept[run->heard[i].key] = run->heard[i].r = r;
    } else if (res.find("cancelled") == std::string::npos && res.find("busy") == std::string::npos && res.find("already running") == std::string::npos) {
      return finish(0, "A version could not be rendered");
    } else run->due = now() + quietSec;
    wakeAt(std::max(now(), run->due));
  });
}

}  // namespace fn::rest
