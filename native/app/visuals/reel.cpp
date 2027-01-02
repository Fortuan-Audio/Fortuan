#include "visuals/reel.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <set>

#include "visuals/show.h"

namespace fn::visuals {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
std::string stem(const std::string& path) { return lower(std::filesystem::path(path).stem().string()); }
// the words of a file's name: "Kick_drum-02" -> kick, drum, 02
std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> out(1);
  for (char c : s)
    if (std::isalnum((unsigned char)c)) out.back() += c;
    else if (!out.back().empty()) out.emplace_back();
  if (out.back().empty()) out.pop_back();
  return out;
}
// a word without the number behind it: "clap2" -> "clap"
std::string bare(std::string w) {
  while (!w.empty() && std::isdigit((unsigned char)w.back())) w.pop_back();
  return w;
}
int rank(const std::string& sound) {
  return sound == "kick" ? 4 : sound == "snare" || sound == "clap" ? 3 : sound == "cymbal" || sound == "tom" ? 2 : 1;
}

}  // namespace

std::string soundKey(int pitch, bool drum) {
  if (!drum) return "note";
  switch (pitch) {  // the General MIDI places, which Fortuan's kits follow from 36 up
    case 35: case 36: return "kick";
    case 37: case 38: case 40: return "snare";
    case 39: return "clap";
    case 42: case 44: case 46: return "hat";
    case 49: case 51: case 52: case 53: case 55: case 57: case 59: return "cymbal";
    case 41: case 43: case 45: case 47: case 48: case 50: return "tom";
    default: return "perc";
  }
}

std::string roleOf(const std::string& path) {
  static const std::pair<const char*, const char*> known[] = {
      {"kick", "kick"}, {"kicks", "kick"}, {"bd", "kick"}, {"bassdrum", "kick"}, {"snare", "snare"}, {"snares", "snare"}, {"rimshot", "snare"},
      {"clap", "clap"}, {"claps", "clap"}, {"hat", "hat"}, {"hats", "hat"}, {"hihat", "hat"}, {"hh", "hat"}, {"cymbal", "cymbal"},
      {"crash", "cymbal"}, {"ride", "cymbal"}, {"tom", "tom"}, {"toms", "tom"}, {"perc", "perc"}, {"percussion", "perc"}, {"shaker", "perc"},
      {"conga", "perc"}, {"note", "note"}, {"notes", "note"}, {"synth", "note"}, {"stab", "note"}, {"idle", "idle"}, {"intermission", "idle"}};
  // "kick_drum", "hi-hat": two words that are one
  std::vector<std::string> w = words(stem(path));
  for (size_t i = 0; i + 1 < w.size(); ++i)
    if ((w[i] == "hi" && bare(w[i + 1]) == "hat") || (w[i] == "bass" && bare(w[i + 1]) == "drum")) w[i] = w[i] == "hi" ? "hihat" : "bassdrum";
  for (const std::string& x : w)
    for (const auto& [word, role] : known)
      if (bare(x) == word) return role;
  return "";
}

double bpmOf(const std::string& path) {
  const std::vector<std::string> w = words(stem(path));
  for (size_t i = 0; i < w.size(); ++i) {
    const std::string& x = w[i];
    const size_t at = x.find("bpm");
    if (at == std::string::npos) continue;
    std::string n = x.substr(0, at);
    if (n.empty() && i > 0) n = w[i - 1];
    if (n.empty() || n.size() > 3 || !std::all_of(n.begin(), n.end(), [](char c) { return std::isdigit((unsigned char)c); })) continue;
    const double v = std::stod(n);
    if (v >= 40 && v <= 300) return v;
  }
  return 0;
}

double clipBeats(double seconds, double bpm) {
  if (bpm > 0) return std::max(1.0, std::round(seconds * bpm / 60));
  const double at120 = std::max(.01, seconds * 2);
  return std::pow(2.0, std::clamp(std::round(std::log2(at120)), 0.0, 6.0));
}

bool Set::has(const std::string& clip) const { return std::find(clips.begin(), clips.end(), clip) != clips.end(); }
void Set::add(const std::string& clip) {
  if (!has(clip)) clips.push_back(clip);
}
void Set::remove(const std::string& clip) {
  std::erase(clips, clip);
  std::erase_if(hits, [&](const auto& e) { return e.second == clip; });
  std::erase_if(parts, [&](const auto& e) { return e.second == clip; });
  if (idle == clip) idle.clear();
}

std::string Set::hitClip(const std::string& sound) const {
  if (const auto it = hits.find(sound); it != hits.end()) return it->second == "-" ? "" : it->second;
  auto named = [&](const std::string& role) -> std::string {
    for (const std::string& c : clips)
      if (roleOf(c) == role) return c;
    return "";
  };
  std::string c = named(sound);
  // a clap and a snare stand in for each other when only one of them has a clip
  if (c.empty() && sound == "clap") c = named("snare");
  if (c.empty() && sound == "snare") c = named("clap");
  return c;
}

std::string Set::mainClip(const std::string& part, int scene) const {
  if (const auto it = parts.find(part); !part.empty() && it != parts.end() && has(it->second)) return it->second;
  std::vector<std::string> mains;
  for (const std::string& c : clips)
    if (roleOf(c).empty()) mains.push_back(c);
  if (mains.empty()) return "";
  // "Chorus 2" takes a clip with "chorus" in its name
  for (const std::string& w : words(lower(part))) {
    if (w.size() < 3) continue;
    for (const std::string& c : mains)
      if (const auto n = words(stem(c)); std::find(n.begin(), n.end(), w) != n.end()) return c;
  }
  return mains[(size_t)std::max(0, scene) % mains.size()];
}

std::string Set::idleClip() const {
  if (!idle.empty() && has(idle)) return idle;
  for (const std::string& c : clips)
    if (roleOf(c) == "idle") return c;
  return "";
}

fm::Value Set::value() const {
  auto map = [](const std::map<std::string, std::string>& m) {
    fm::ObjBuilder b;
    for (const auto& [k, v] : m) b.set(fm::key(k), fm::Value::str(v));
    return b.build();
  };
  std::vector<fm::Value> list;
  for (const std::string& c : clips) list.push_back(fm::Value::str(c));
  fm::ObjBuilder b;
  b.set(fm::key("clips"), fm::makeArr(std::move(list)));
  b.set(fm::key("hits"), map(hits));
  b.set(fm::key("parts"), map(parts));
  b.set(fm::key("idle"), fm::Value::str(idle));
  b.set(fm::key("style"), fm::Value::num((int)style));
  b.set(fm::key("intensity"), fm::Value::num(intensity));
  b.set(fm::key("colour"), fm::Value::num(colour));
  b.set(fm::key("lights"), fm::Value::boolean(lights));
  b.set(fm::key("hitsOn"), fm::Value::boolean(hitsOn));
  b.set(fm::key("title"), fm::Value::str(title));
  b.set(fm::key("titleAtStart"), fm::Value::boolean(titleAtStart));
  b.set(fm::key("partNames"), fm::Value::boolean(partNames));
  b.set(fm::key("texts"), map(texts));
  std::map<std::string, std::string> fx;
  for (const auto& [k, e] : effects) fx[k] = std::to_string((int)e);
  b.set(fm::key("effects"), map(fx));
  b.set(fm::key("light"), fm::Value::num((int)light));
  return b.build();
}

Set Set::from(const fm::Value& v) {
  Set s;
  if (!v.isObj()) return s;
  const fm::Value list = v.get("clips");
  for (uint32_t i = 0; list.isArr() && i < list.size() && i < 200; ++i)
    if (list.at(i).isStr()) s.add(std::string(list.at(i).str()));
  auto map = [&](const char* key, std::map<std::string, std::string>& to, const std::vector<std::string>& names) {
    const fm::Value o = v.get(key);
    for (const std::string& n : names)
      if (const fm::Value x = o.get(n); x.isStr()) to[n] = std::string(x.str());
  };
  map("hits", s.hits, std::vector<std::string>(std::begin(kSounds), std::end(kSounds)));
  if (const fm::Value o = v.get("parts"); o.isObj())
    for (uint32_t i = 0; i < o.obj()->size(); ++i)
      if (const fm::Value& x = o.obj()->valAt(i); x.isStr()) s.parts[fm::keyText(o.obj()->keyAt(i))] = std::string(x.str());
  s.idle = std::string(v.get("idle").str());
  s.style = (Style)std::clamp((int)v.get("style").num(), 0, 2);
  if (const fm::Value x = v.get("intensity"); x.isNum()) s.intensity = std::clamp(x.num(), 0.0, 1.0);
  s.colour = std::clamp((int)v.get("colour").num(), 0, 5);
  s.lights = v.get("lights").boolean();
  s.hitsOn = v.get("hitsOn").boolean();
  s.title = std::string(v.get("title").str());
  s.titleAtStart = v.get("titleAtStart").boolean();
  s.partNames = v.get("partNames").boolean();
  if (const fm::Value o = v.get("texts"); o.isObj())
    for (uint32_t i = 0; i < o.obj()->size(); ++i)
      if (const fm::Value& x = o.obj()->valAt(i); x.isStr()) s.texts[fm::keyText(o.obj()->keyAt(i))] = std::string(x.str());
  std::map<std::string, std::string> fx;
  map("effects", fx, std::vector<std::string>(std::begin(kSounds), std::end(kSounds)));
  for (const auto& [k, e] : fx)
    if (e.size() == 1 && e[0] > '0' && e[0] <= '5') s.effects[k] = (Effect)(e[0] - '0');
  s.light = (Light)std::clamp((int)v.get("light").num(), 0, 2);
  return s;
}

video::Film* Reel::film(const std::string& path) {
  auto& f = fFilms[path];
  if (!f) f = std::make_unique<video::Film>(path, nullptr);  // no wake: the screen's clock runs while there is video
  return f.get();
}

bool Reel::ready(const std::string& clip) const {
  const auto it = fFilms.find(clip);
  return it != fFilms.end() && it->second->ready();
}

void Reel::hit(const std::string& sound, double at) {
  if (!set.hitsOn) return;
  const std::string clip = set.hitClip(sound);
  if (clip.empty()) return;
  const int r = rank(sound);
  const bool together = at - fHitStart < .03;  // two sounds of one step: the stronger one wins
  if (at - fHitStart < kCutGap && !(together && r > fHitRank)) return;
  if (!together) fHitStart = at;
  fHit = clip;
  fHitRank = r;
  fHitImg = nullptr;
}

Layers Reel::frames(const Moment& m, int w, int h, bool calm) {
  Layers out;
  out.style = calm && set.style == Style::Cut ? Style::Blend : set.style;
  out.intensity = (float)set.intensity * (calm ? .5f : 1.f);
  out.colour = set.colour;
  out.lights = set.lights || set.clips.empty();
  out.light = set.light;
  out.effects = &set.effects;

  // the beat: the song's while it plays, else it goes on at the tempo from where it stood
  if (m.playing || fLast < 0) fBeat = m.beat;
  else fBeat += std::clamp(m.now - fLast, 0.0, 1.0) * m.bpm / 60;
  fLast = m.now;

  std::set<std::string> used;
  auto main = [&](const std::string& path, double at) {
    if (path.empty()) return;
    used.insert(path);
    video::Film* f = film(path);
    f->want(at, true, w, h);
    if (sk_sp<SkImage> img = f->now(at)) fMainImg = img;  // until the new clip's first frame is there, the last one stays
  };
  const std::string idle = m.playing ? std::string() : set.idleClip();
  std::string path = !idle.empty() ? idle : set.mainClip(m.partName, m.part >= 0 ? m.part + variation : (int)std::floor(std::max(0.0, fBeat) / 32) + variation);
  // a knob's variation goes past a part's own clip too
  if (idle.empty() && variation != 0 && set.parts.count(m.partName)) path = set.mainClip("", std::max(0, m.part) + variation);
  if (path != fMain) fMain = path;
  if (path.empty()) fMainImg = nullptr;
  else {
    video::Film* f = film(path);
    const double dur = f->info().dur;
    if (dur > 0) {
      if (!idle.empty()) fMainAt = std::fmod(std::max(0.0, m.now), dur);
      else {
        const double beats = clipBeats(dur, bpmOf(path));
        double u = std::fmod(fBeat, beats) / beats;
        if (u < 0) u += 1;
        fMainAt = u * dur;
      }
    } else fMainAt = 0;
    main(path, fMainAt);
  }
  out.main = fMainImg;

  if (!fHit.empty() && (!set.has(fHit) || !set.hitsOn)) fHit.clear();
  if (!fHit.empty()) {
    video::Film* f = film(fHit);
    const double age = std::max(0.0, m.now - fHitStart);
    if ((f->ready() && age >= f->info().dur) || !f->error().empty() || age > 30) fHit.clear(), fHitImg = nullptr;
    else {
      used.insert(fHit);
      f->want(age, true, w, h);
      if (sk_sp<SkImage> img = f->now(age)) fHitImg = img;
      out.hit = fHitImg;
    }
  }
  // the other hit clips stand ready at their first frame, so a hit shows at once
  for (const char* s : kSounds) {
    const std::string c = set.hitsOn ? set.hitClip(s) : "";
    if (c.empty() || used.count(c)) continue;
    used.insert(c);
    film(c)->want(0, false, w, h);
  }
  if (const std::string c = set.idleClip(); !c.empty() && !used.count(c)) used.insert(c), film(c)->want(0, false, w, h);
  std::erase_if(fFilms, [&](const auto& e) { return !used.count(e.first); });
  return out;
}

}  // namespace fn::visuals
