// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan's own model: its commands and the song (own_tools.h).
#include "ai/own_tools.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>

#include "ai/song_edit.h"
#include "devices/catalog.h"
#include "edits.h"
#include "scene.h"
#include "song/song_key.h"
#include "song/tempo.h"

namespace fn::ai {

using frame::Json;

const char* const kOwnSystem =
    "You control a music program. Answer ONLY with a JSON list of tool calls,\n"
    "e.g. [{\"tool\":\"set_tempo\",\"bpm\":120}]. If the request cannot be done with the\n"
    "tools or is unclear, answer [{\"tool\":\"ask\",\"question\":\"...\"}].\n"
    "Tools and JSON field names:\n"
    "set_tempo(bpm)\nadd_track(kind, name)\nrename_track(track, name)\nset_volume(track, db)\nset_pan(track, pan)\n"
    "mute(track, on)\nsolo(track, on)\nadd_device(track, device)\nset_param(track, device, param, value)\n"
    "group_tracks(tracks, name)\nset_loop(start_bar, end_bar)\ntranspose_clip(track, clip, semitones)\n"
    "quantize_clip(track, clip, grid, strength)\nduplicate_clip(track, clip, times)\ndelete_track(track)\nask(question)\n"
    "Track references are IDs or names. Track kinds are audio and midi. Devices are\n"
    "EQ, Compressor, Reverb, Delay, Limiter and Saturator. Use parameter names shown\n"
    "in the state. Mix, pan, feedback and quantize strength use whole percentage\n"
    "units. Pan runs from -100 to 100. Quantize grids are 1/4, 1/8 and 1/16.\n"
    "Transpose is a relative change in semitones, and duplicate times counts extra\n"
    "copies. Loop bars are inclusive unless you specify end_exclusive: true.";

namespace {

// ---- JSON as Python's json.dumps(sort_keys=True) writes it: the model learned that spelling
void text(const std::string& s, std::string& o) {
  o += '"';
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
    else if (c == '\n') o += "\\n";
    else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
    else o += (char)c;
  }
  o += '"';
}
void write(const Json& j, std::string& o) {
  switch (j.type) {
    case Json::Null: o += "null"; break;
    case Json::Bool: o += j.b ? "true" : "false"; break;
    case Json::Num: {
      char b[32];
      if (j.n == std::floor(j.n) && std::fabs(j.n) < 1e15) std::snprintf(b, sizeof b, "%.0f", j.n);
      else std::snprintf(b, sizeof b, "%.10g", j.n);
      o += b;
      break;
    }
    case Json::Str: text(j.s, o); break;
    case Json::Arr:
      o += '[';
      for (size_t i = 0; i < j.a.size(); ++i) { if (i) o += ", "; write(j.a[i], o); }
      o += ']';
      break;
    case Json::Obj: {
      std::map<std::string, const Json*> sorted;
      for (auto& kv : j.o) sorted[kv.first] = &kv.second;
      o += '{';
      bool first = true;
      for (auto& [k, v] : sorted) { if (!first) o += ", "; first = false; text(k, o); o += ": "; write(*v, o); }
      o += '}';
      break;
    }
  }
}

double round1(double v) { return std::round(v * 10) / 10; }
std::string num(double v) { char b[32]; std::snprintf(b, sizeof b, "%g", round1(v)); return b; }

// ---- the six devices it knows, and the song's names for them
struct Device { const char* model; const char* type; };
constexpr Device kDevices[] = {{"EQ", "eq"}, {"Compressor", "comp"}, {"Reverb", "reverb"}, {"Delay", "delay"}, {"Limiter", "limit"}, {"Saturator", "sat"}};
const char* typeOf(const std::string& model) {
  for (auto& d : kDevices) if (model == d.model) return d.type;
  return nullptr;
}
Value fxOfType(const Value& track, const char* type) {
  for (auto& f : listOf(track.get("fx"))) if (textOf(f.get("type")) == type) return f;
  return Value();
}
double dial(const Value& fx, const char* type, const char* k) {
  const Value v = fx.get("p").get(k);
  if (v.isNum()) return v.num();
  if (const dev::DeviceDef* d = dev::Catalog::get().fx(type))
    for (auto& p : d->params) if (p.k == k) return p.def;
  return 0;
}
// the three EQ places it knows: the low shelf, a bell in the middle, the high shelf
int midBand(const Value& fx) {
  const Value B = fx.get("p").get("bands");
  for (int i = 2; i <= 4; ++i) if (numOf(B.at((size_t)i).get("g")) != 0) return i;
  return 3;
}
Json deviceState(const char* type, const Value& fx) {
  Json o = Json::object();
  const std::string t = type;
  if (t == "eq") {
    const Value B = fx.get("p").get("bands");
    const Value m = B.at((size_t)midBand(fx));
    o.set("mid_freq", std::round(numOf(m.get("f"), 1000))).set("mid_gain", round1(numOf(m.get("g"))))
        .set("low_gain", round1(numOf(B.at(1).get("g")))).set("high_gain", round1(numOf(B.at(5).get("g"))));
  } else if (t == "comp") o.set("threshold", round1(dial(fx, type, "threshold"))).set("ratio", round1(dial(fx, type, "ratio")));
  else if (t == "reverb") o.set("mix", std::round(dial(fx, type, "mix"))).set("decay", round1(dial(fx, type, "decay")));
  else if (t == "delay") o.set("mix", std::round(dial(fx, type, "mix"))).set("feedback", std::round(dial(fx, type, "feedback")));
  else if (t == "limit") o.set("ceiling", round1(dial(fx, type, "ceil")));
  else o.set("drive", std::round(dial(fx, type, "d2") * .36));
  return o;
}

std::string keyName(const Value& song) {
  static const char* n[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  const song::ChosenKey k = song::chosenKey(song);
  if (k.root < 0) return "C major";
  return std::string(n[k.root % 12]) + (k.minor ? " minor" : " major");
}

// the bars it reads and names are the ruler's: as long as the song's time signature says. The bar a stretch ends in, its first is `from`
double endBar(const song::SigMap& sigs, double from, double to) { return std::max(from, (double)sigs.number(sigs.barEnd(to - 1e-6)) - 1); }

// its clips are "A", "B", ... in the order they start
std::vector<Value> clipsInOrder(const Value& track) {
  std::vector<Value> c = listOf(track.get("clips"));
  std::stable_sort(c.begin(), c.end(), [](const Value& a, const Value& b) { return numOf(a.get("start")) < numOf(b.get("start")); });
  if (c.size() > 8) c.resize(8);  // a long song would not fit in what it can read
  return c;
}

bool plain(const Value& track) {
  const std::string k = textOf(track.get("kind"));
  return k != "group" && k != "return";
}

}  // namespace

std::string ownState(const Value& song, std::vector<std::string>& ids) {
  const std::vector<Value> tracks = listOf(song.get("tracks"));
  const song::SigMap sigs = song::sigsOf(song);
  ids.clear();
  Json list = Json::array();
  std::map<std::string, int> number;
  for (const Value& t : tracks) {
    if (!plain(t)) continue;
    ids.push_back(textOf(t.get("id")));
    const int n = (int)ids.size();
    number[ids.back()] = n;
    const double vol = numOf(t.get("vol"), .8);
    Json o = Json::object(), devs = Json::object(), order = Json::array(), clips = Json::object();
    o.set("id", n).set("name", textOf(t.get("name"))).set("kind", textOf(t.get("kind")) == "audio" ? "audio" : "midi");
    o.set("volume", round1(vol > 1e-3 ? 20 * std::log10(vol) : -60.0)).set("pan", std::round(numOf(t.get("pan")) * 100));
    o.set("mute", fm::scene::truthy(t.get("mute"))).set("solo", fm::scene::truthy(t.get("solo")));
    for (const Value& f : listOf(t.get("fx")))
      for (auto& d : kDevices)
        if (textOf(f.get("type")) == d.type && !devs.find(d.model)) { devs.set(d.model, deviceState(d.type, f)); order.push(d.model); }
    o.set("devices", devs).set("device_order", order);
    const std::vector<Value> cs = clipsInOrder(t);
    for (size_t i = 0; i < cs.size(); ++i) {
      const double a = numOf(cs[i].get("start")), len = numOf(cs[i].get("len"), 4);
      Json c = Json::object();
      const double first = sigs.number(a);
      c.set("start_bar", first).set("end_bar", endBar(sigs, first, a + len));
      c.set("transpose", 0).set("grid", Json()).set("strength", 0).set("repeats", 0);
      clips.set(std::string(1, (char)('A' + i)), c);
    }
    o.set("clips", clips);
    list.push(o);
  }
  Json groups = Json::object();
  for (const Value& g : tracks) {
    if (textOf(g.get("kind")) != "group") continue;
    Json m = Json::array();
    for (const Value& t : tracks)
      if (textOf(t.get("grp")) == textOf(g.get("id")))
        if (auto it = number.find(textOf(t.get("id"))); it != number.end()) m.push(it->second);
    if (!m.a.empty()) groups.set(textOf(g.get("name")), m);
  }
  Json s = Json::object();
  s.set("tempo", numOf(song.get("bpm"), 120)).set("key", keyName(song)).set("tracks", list).set("groups", groups);
  s.set("next_track_id", (int)ids.size() + 1);
  Json loop;
  if (fm::scene::truthy(song.get("loop"))) {
    const Value r = song.get("loopRange");
    loop = Json::array();
    const double first = sigs.number(numOf(r.get("a")));
    loop.push(first);
    loop.push(endBar(sigs, first, numOf(r.get("b"), 16)));
  }
  s.set("loop", loop);
  std::string out;
  write(s, out);
  return out;
}

std::string ownUser(const Value& song, const std::string& request, std::vector<std::string>& ids) {
  return "Song state: " + ownState(song, ids) + "\nRequest: " + request;
}

bool ownParse(const std::string& answer, Json& calls) {
  const size_t a = answer.find('['), b = answer.rfind(']');
  if (a == std::string::npos || b == std::string::npos || b < a) return false;
  bool ok = false;
  calls = Json::parse(answer.substr(a, b - a + 1), &ok);
  if (!ok || calls.type != Json::Arr) return false;
  for (auto& c : calls.a) if (c.type != Json::Obj || c.get("tool").empty()) return false;
  return true;
}

// ---- doing what it says
namespace {

struct Run {
  Value song;
  Edit e;
  std::vector<std::string> ids;
  OwnDone out;
  Run(const Value& s, const std::vector<std::string>& i) : song(s), e(s), ids(i) {}

  // a track by the model's number or by name; -1 = none
  int track(const Json& ref) const {
    if (ref.type == Json::Num) {
      const int n = (int)std::lround(ref.n);
      return n >= 1 && n <= (int)ids.size() ? e.track(ids[(size_t)n - 1]) : -1;
    }
    const std::string w = lower(ref.str());
    for (size_t i = 0; i < e.tracks.size(); ++i) if (!w.empty() && lower(e.name((int)i)) == w) return (int)i;
    return -1;
  }
  static std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
  }
  static bool number(const Json& c, const char* k, double lo, double hi, double& v) {
    const Json* j = c.find(k);
    if (!j || j->type != Json::Num || j->n < lo - 1e-9 || j->n > hi + 1e-9) return false;
    v = j->n;
    return true;
  }
  void did(const std::string& s) { out.did.push_back(s); }
  void miss(const std::string& s) { out.missed.push_back(s); }

  void call(const Json& c) {
    const std::string tool = c.get("tool");
    double v = 0, w = 0;
    if (tool == "ask") { out.question = c.get("question", "Say it another way?"); return; }
    if (tool == "set_tempo") {
      if (!number(c, "bpm", 20, 400, v)) return miss("Tempo must be 20 to 400");
      out.bpm = v;
      return did("Tempo " + num(v) + " BPM");
    }
    if (tool == "set_loop") {
      if (!number(c, "start_bar", 1, 9999, v) || !number(c, "end_bar", 1, 10000, w)) return miss("Loop needs two bar numbers");
      const Json* ex = c.find("end_exclusive");
      const double last = ex && ex->boolean() ? w - 1 : w;
      if (last < v) return miss("Loop ends before it starts");
      fm::ObjBuilder r;
      const song::SigMap sigs = song::sigsOf(song);
      r.set(fm::key("a"), vNum(sigs.startOfNumber((int)std::lround(v))));
      r.set(fm::key("b"), vNum(sigs.startOfNumber((int)std::lround(last) + 1)));
      e.setTop("loop", vBool(true));
      e.setTop("loopRange", r.build());
      return did("Loop bars " + num(v) + " to " + num(last));
    }
    if (tool == "add_track") {
      const std::string kind = c.get("kind"), name = c.get("name");
      if ((kind != "audio" && kind != "midi") || name.empty() || name.size() > 80) return miss("New track needs a kind and a name");
      const int t = e.addTrack(kind == "audio" ? "audio" : "inst", name, "#7a8bff");
      ids.push_back(e.id(t));
      return did("Added " + kind + " track " + name);
    }
    if (tool == "group_tracks") {
      const Json* l = c.find("tracks");
      const std::string name = c.get("name");
      std::vector<std::string> g;
      if (l && l->type == Json::Arr)
        for (auto& r : l->a) {
          const int t = track(r);
          if (t < 0) return miss("Group: no such track");
          g.push_back(e.id(t));
        }
      if (g.size() < 2 || name.empty() || name.size() > 80) return miss("Group needs two tracks and a name");
      e.group(g, name);
      return did("Grouped " + std::to_string(g.size()) + " tracks as " + name);
    }
    const Json* ref = c.find("track");
    const int t = ref ? track(*ref) : -1;
    if (t < 0) return miss("No such track" + (ref && ref->type == Json::Str ? ": " + ref->s : std::string()));
    const std::string name = e.name(t);
    if (tool == "rename_track") {
      const std::string to = c.get("name");
      if (to.empty() || to.size() > 80) return miss("New name is missing");
      e.set(t, "name", vStr(to));
      return did(name + " is now " + to);
    }
    if (tool == "set_volume") {
      if (!number(c, "db", -60, 12, v)) return miss(name + ": volume must be -60 to 12 dB");
      const double lin = std::min(std::pow(10, v / 20), 1.25);  // the fader's top
      e.set(t, "vol", vNum(lin));
      return did(name + ": " + num(20 * std::log10(lin)) + " dB");
    }
    if (tool == "set_pan") {
      if (!number(c, "pan", -100, 100, v)) return miss(name + ": pan must be -100 to 100");
      e.set(t, "pan", vNum(v / 100));
      return did(name + ": pan " + num(v));
    }
    if (tool == "mute" || tool == "solo") {
      const Json* on = c.find("on");
      if (!on || on->type != Json::Bool) return miss(name + ": on or off?");
      e.set(t, tool.c_str(), vBool(on->b));
      return did(name + ": " + tool + (on->b ? " on" : " off"));
    }
    if (tool == "delete_track") {
      e.removeTrack(e.id(t));
      return did("Deleted " + name);
    }
    if (tool == "add_device") {
      const char* type = typeOf(c.get("device"));
      if (!type) return miss("No device called " + c.get("device"));
      if (e.addFx(t, type, "", {}).empty()) return miss("Could not add " + c.get("device"));
      return did("Added " + c.get("device") + " to " + name);
    }
    if (tool == "set_param") return param(c, t);
    if (tool == "transpose_clip" || tool == "quantize_clip" || tool == "duplicate_clip") return clip(c, t, tool);
    miss("Unknown command " + tool);
  }

  void param(const Json& c, int t) {
    const std::string device = c.get("device"), p = c.get("param"), name = e.name(t);
    const char* type = typeOf(device);
    const Value fx = type ? fxOfType(e.tracks[(size_t)t], type) : Value();
    double v = 0;
    if (!type || fx.isNull()) return miss(name + " has no " + device);
    const std::string id = textOf(fx.get("id")), ty = type, said = name + " " + device + ": " + p + " ";
    auto set = [&](const char* k, double x) { e.setParam(t, id, k, vNum(x)); };
    if (ty == "eq") {
      if (p == "mid_freq" && number(c, "value", 20, 20000, v)) e.setBand(t, id, midBand(fx), {{"f", vNum(v)}, {"on", vBool(true)}});
      else if (p == "mid_gain" && number(c, "value", -24, 24, v)) e.setBand(t, id, midBand(fx), {{"g", vNum(v)}, {"on", vBool(true)}});
      else if (p == "low_gain" && number(c, "value", -24, 24, v)) e.setBand(t, id, 1, {{"t", vStr("lowshelf")}, {"g", vNum(v)}, {"on", vBool(true)}});
      else if (p == "high_gain" && number(c, "value", -24, 24, v)) e.setBand(t, id, 5, {{"t", vStr("highshelf")}, {"g", vNum(v)}, {"on", vBool(true)}});
      else return miss("Cannot set " + said);
      return did(said + num(v));
    }
    // the song's dial behind each name, and its own range
    struct Dial { const char* type; const char* model; const char* song; };
    static constexpr Dial kDials[] = {{"comp", "threshold", "threshold"}, {"comp", "ratio", "ratio"}, {"reverb", "mix", "mix"},
                                      {"reverb", "decay", "decay"},       {"delay", "mix", "mix"},     {"delay", "feedback", "feedback"},
                                      {"limit", "ceiling", "ceil"},       {"sat", "drive", "d2"}};
    for (auto& d : kDials) {
      if (ty != d.type || p != d.model) continue;
      if (!number(c, "value", -1000, 20000, v)) return miss("Cannot set " + said);
      const dev::DeviceDef* def = dev::Catalog::get().fx(type);
      double x = ty == "sat" ? std::clamp(v / .36, 0.0, 100.0) : v;
      if (def) for (auto& pd : def->params) if (pd.k == d.song) x = std::clamp(x, pd.lo, pd.hi);
      if (ty == "sat") { set("d1", x); set("d2", x); set("d3", x); return did(said + num(v) + " dB"); }
      set(d.song, x);
      return did(said + num(x));
    }
    miss("Cannot set " + said);
  }

  void clip(const Json& c, int t, const std::string& tool) {
    const std::string name = e.name(t), letter = c.get("clip", "A");
    const std::vector<Value> cs = clipsInOrder(e.tracks[(size_t)t]);
    const int i = letter.size() == 1 ? std::toupper((unsigned char)letter[0]) - 'A' : -1;
    if (i < 0 || i >= (int)cs.size()) return miss(name + " has no clip " + letter);
    const Value was = cs[(size_t)i];
    const std::string id = textOf(was.get("id"));
    double v = 0, w = 0;
    auto notes = [&](const std::function<void(double& s, int& p)>& f) {
      std::vector<Value> out;
      for (Value n : listOf(was.get("notes"))) {
        double s = numOf(n.get("s"));
        int p = (int)std::lround(numOf(n.get("p"), 60));
        f(s, p);
        n = fm::objWith(n, fm::key("s"), vNum(s));
        out.push_back(fm::objWith(n, fm::key("p"), vNum(p)));
      }
      e.editClips(t, [&](std::vector<Value>& all) {
        for (auto& x : all) if (textOf(x.get("id")) == id) x = fm::objWith(x, fm::key("notes"), fm::makeArr(std::move(out)));
      });
    };
    if (tool != "duplicate_clip" && !was.get("notes").size()) return miss(name + ": clip " + letter + " has no notes (audio clips not yet)");
    if (tool == "transpose_clip") {
      if (!number(c, "semitones", -48, 48, v)) return miss("Transpose by -48 to 48 semitones");
      notes([&](double&, int& p) { p = std::clamp(p + (int)std::lround(v), 0, 127); });
      return did(name + " " + letter + ": " + (v > 0 ? "+" : "") + num(v) + " semitones");
    }
    if (tool == "quantize_clip") {
      const std::string g = c.get("grid");
      const double grid = g == "1/4" ? 1 : g == "1/8" ? .5 : g == "1/16" ? .25 : 0;
      if (!grid || !number(c, "strength", 0, 100, v)) return miss("Quantize needs 1/4, 1/8 or 1/16 and a strength");
      notes([&](double& s, int&) { s += (std::round(s / grid) * grid - s) * v / 100; });
      return did(name + " " + letter + ": quantized to " + g + " at " + num(v) + " %");
    }
    if (!number(c, "times", 1, 32, w)) return miss("Repeat 1 to 32 times");
    const double start = numOf(was.get("start")), len = numOf(was.get("len"), 4), end = start + len * (1 + std::round(w));
    for (auto& o : listOf(e.tracks[(size_t)t].get("clips")))  // never over another clip, also one it was not told about
      if (textOf(o.get("id")) != id && numOf(o.get("start")) < end - 1e-6 && numOf(o.get("start")) + numOf(o.get("len")) > start + len + 1e-6)
        return miss(name + ": no room after clip " + letter);
    e.editClips(t, [&](std::vector<Value>& all) {
      for (int k = 1; k <= (int)std::lround(w); ++k) {
        Value x = fm::objWith(was, fm::key("id"), vStr("c" + fm::edits::newId()));
        x = fm::objWithout(fm::objWithout(x, fm::key("rg")), fm::key("link"));
        all.push_back(fm::objWith(x, fm::key("start"), vNum(start + len * k)));
      }
    });
    did(name + " " + letter + ": " + num(w) + " more");
  }
};

}  // namespace

OwnDone ownRun(const Value& song, const Json& calls, const std::vector<std::string>& ids) {
  Run r(song, ids);
  for (auto& c : calls.a) r.call(c);
  r.out.song = r.e.build();
  if (r.out.did.empty()) r.out.song = song;
  return std::move(r.out);
}

}  // namespace fn::ai
