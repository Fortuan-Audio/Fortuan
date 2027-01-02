// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan's own model: the helper process, its mistakes and the self-test (own_model.h).
#include "ai/own_model.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <thread>

#include "ai/own_tools.h"
#include "ai/song_edit.h"

namespace fs = std::filesystem;

namespace fn::ai {

using frame::Json;

Brain::Brain(Jobs& jobs, Http* http, std::string dir) : fJobs(jobs), fHttp(http), fDir(std::move(dir)) {}
Brain::~Brain() { unload(); }

bool Brain::installed() const {
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
  return false;  // no helper for these yet
#else
  std::error_code ec;
  return fs::exists(fs::u8path(folder() + "/fortuan-4b.gguf"), ec) && fs::exists(fs::u8path(folder() + "/llama-server"), ec);
#endif
}

bool Brain::running() const { return fServer && fEnded && !*fEnded; }

bool Brain::start() {
  if (running()) return true;
  unload();
  std::random_device rd;
  const int port = 20000 + (int)(rd() % 40000);
  char key[33];
  std::snprintf(key, sizeof key, "%08x%08x%08x%08x", rd(), rd(), rd(), rd());
  fKey = key;
  fUrl = "http://127.0.0.1:" + std::to_string(port);
  const unsigned cores = std::thread::hardware_concurrency();
  const int threads = (int)std::max(1u, std::min(4u, cores > 2 ? cores - 2 : 1u));  // leave cores to the sound
  std::error_code ec;
  fs::create_directories(fs::u8path(folder()), ec);  // the helper's log lies there
  std::vector<std::string> run = program;
  if (run.empty()) run = {folder() + "/llama-server"};
  run.insert(run.end(), {"-m", folder() + "/fortuan-4b.gguf", "--host", "127.0.0.1", "--port", std::to_string(port),
                         "--api-key", fKey, "-c", "8192", "-t", std::to_string(threads), "--jinja", "--no-webui"});
  // a shell stands between: when the app goes, also by a crash, its pipe closes and the server is ended. And when the server
  // ends by itself (no memory, a broken file, its port taken) so does the shell, and the app hears of it
  std::vector<std::string> args = {"/bin/sh", "-c", "exec 3<&0; \"$0\" \"$@\" >/dev/null 3<&- & p=$!; (read x <&3; kill $p) >/dev/null 2>&1 & r=$!; wait $p; kill $r 2>/dev/null"};
  args.insert(args.end(), run.begin(), run.end());
  auto ended = std::make_shared<std::atomic<bool>>(false);
  fServer = std::make_unique<Child>();
  if (!fServer->start(args, folder() + "/log.txt", [](const std::string&) {}, [ended](int) { *ended = true; })) {
    fServer.reset();
    return false;
  }
  fEnded = ended;
  return true;
}

void Brain::unload() {
  if (!fServer) return;
  fServer->closeInput();  // the shell ends the server
  for (int i = 0; i < 300 && fEnded && !*fEnded; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  fServer.reset();
}

void Brain::ask(const std::string& user, std::function<void(std::string, std::string, double)> done) {
  if (!fHttp) { done("", "This copy of Fortuan cannot reach its helper", 0); return; }
  if (!installed() && program.empty()) { done("", "Model is not on this computer yet", 0); return; }
  if (user.size() > 24000) { done("", "This song is too big for Fortuan's own model so far. Pick another AI", 0); return; }
  if (!start()) { done("", "Could not start model", 0); return; }
  Json msgs = Json::array(), sys = Json::object(), usr = Json::object(), kw = Json::object(), body = Json::object();
  sys.set("role", "system").set("content", kOwnSystem);
  usr.set("role", "user").set("content", user);
  msgs.push(sys);
  msgs.push(usr);
  kw.set("enable_thinking", false);
  body.set("messages", msgs).set("temperature", 0).set("max_tokens", 512).set("cache_prompt", true).set("chat_template_kwargs", kw);
  HttpRequest r;
  r.method = "POST";
  r.url = fUrl + "/v1/chat/completions";
  r.headers = {{"content-type", "application/json"}, {"Authorization", "Bearer " + fKey}};
  r.body = body.dump();
  r.timeoutS = 120;
  HttpRequest health;
  health.url = fUrl + "/health";
  health.timeoutS = 2;
  fJobs.run([http = fHttp, r, health, ended = fEnded, done](Jobs::Cancel cancel) -> std::function<void()> {
    const auto fail = [done](const char* why) -> std::function<void()> { return [done, why] { done("", why, 0); }; };
    // a model of this size takes some seconds to load
    for (int i = 0;; ++i) {
      if (cancel || *ended) return fail("Model stopped while loading");
      if (http->send(health).status == 200) break;
      if (i > 600) return fail("Model did not load in time");
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    const auto from = std::chrono::steady_clock::now();
    const HttpResponse res = http->send(r);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
    if (res.status != 200) return fail("Model gave no answer");
    const Json j = Json::parse(res.body);
    std::string say;
    if (const Json* ch = j.find("choices"); ch && !ch->a.empty())
      if (const Json* m = ch->a[0].find("message")) say = m->get("content");
    return [done, say, s] { done(say, say.empty() ? "Model gave an empty answer" : "", s); };
  });
  if (wake) wake();
}

double Brain::memoryGb() const {
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
  return 0;
#else
  if (!running()) return 0;
  FILE* p = popen("ps -A -o rss=,command=", "r");
  if (!p) return 0;
  char line[4096];
  double kb = 0;
  const std::string model = folder() + "/fortuan-4b.gguf";
  while (std::fgets(line, sizeof line, p)) {
    const std::string l = line;
    if (l.find(model) != std::string::npos && l.find("/bin/sh") == std::string::npos) kb += std::atof(line);
  }
  pclose(p);
  return kb / 1048576;
#endif
}

void keepMiss(const std::string& dir, const std::string& why, const std::string& request, const std::string& state,
              const std::string& answer) {
  std::error_code ec;
  fs::create_directories(fs::u8path(dir + "/own-ai"), ec);
  Json j = Json::object();
  j.set("when", (double)std::time(nullptr)).set("why", why).set("request", request).set("state", state).set("answer", answer);
  std::ofstream(fs::u8path(dir + "/own-ai/misses.jsonl"), std::ios::app) << j.dump() << "\n";
}

// ---- the self-test: requests from exam v0, which the model never trained on
const std::vector<OwnCase>& ownCases() {
  static const std::vector<OwnCase> c = {
      {"Set the tempo to 145", R"([{"tool":"set_tempo","bpm":145}])"},
      {"Make it 10 bpm slower", R"([{"tool":"set_tempo","bpm":118}])"},
      {"Add a MIDI track called Atmosphere", R"([{"tool":"add_track","kind":"midi","name":"Atmosphere"}])"},
      {"Rename the lead to Acid", R"([{"tool":"rename_track","track":3,"name":"Acid"}])"},
      {"Turn the pad down by 3 dB", R"([{"tool":"set_volume","track":4,"db":-12}])"},
      {"Mute the vocal", R"([{"tool":"mute","track":5,"on":true}])"},
      {"Solo kick and bass", R"([{"tool":"solo","track":1,"on":true},{"tool":"solo","track":2,"on":true}])"},
      {"Put a compressor on the bass", R"([{"tool":"add_device","track":2,"device":"Compressor"}])"},
      {"Loop bars 5 to 8", R"([{"tool":"set_loop","start_bar":5,"end_bar":8}])"},
      {"Transpose the lead up an octave", R"([{"tool":"transpose_clip","track":3,"clip":"A","semitones":12}])"},
      {"Quantize the lead to sixteenths, half strength", R"([{"tool":"quantize_clip","track":3,"clip":"A","grid":"1/16","strength":50}])"},
      {"Group lead and pad as Music", R"([{"tool":"group_tracks","tracks":[3,4],"name":"Music"}])"},
      {"Delete the pad", R"([{"tool":"delete_track","track":4}])"},
      {"Make the vocal as loud as the bass", R"([{"tool":"set_volume","track":5,"db":-3}])"},
      {"Bass and kick both 2 dB quieter", R"([{"tool":"set_volume","track":1,"db":-2},{"tool":"set_volume","track":2,"db":-5}])"},
      {"Make it sound better", "ask"},
      {"Turn down the guitar", "ask"},
      {"Put an autotune on the vocal", "ask"},
  };
  return c;
}

Value ownTestSong() {
  Edit e{fm::ObjBuilder().build()};
  e.setTop("bpm", vNum(128));
  struct T { const char *name, *kind; double db; const char* fx; };
  static constexpr T kTracks[] = {{"Kick", "audio", 0, ""}, {"Bass", "inst", -3, "eq"}, {"Lead", "inst", -6, ""}, {"Pad", "inst", -9, "reverb"}, {"Vocal", "audio", -4, ""}};
  int i = 0;
  for (const T& t : kTracks) {
    const int at = e.addTrack(t.kind, t.name, "#7a8bff", "own" + std::to_string(++i));
    e.set(at, "vol", vNum(std::pow(10, t.db / 20)));
    if (*t.fx) e.addFx(at, t.fx, "", {});
    std::vector<GNote> notes;
    if (std::string(t.kind) == "inst")
      for (int n = 0; n < 8; ++n) notes.push_back({n * 4 + .1, 1, 48 + n, .8});
    e.addClip(at, 0, 32, t.name, notes);
  }
  return e.build();
}

namespace {

// Are two songs the same, all of them: notes, dials, loop? ownState, which the model reads, leaves the notes out, so an octave of
// 11 semitones looked right there (planted mistakes, 2 Jan 2027). New things get a random id each time: an id only has to
// stand for the same thing everywhere. Missing, off, 0 and empty are one.
struct SameSong {
  std::map<std::string, std::string> there, back;  // ids of one song -> the other's, both ways

  static bool nothing(const Value& v) {
    return v.isNull() || (v.isBool() && !v.boolean()) || (v.isNum() && v.num() == 0) || (v.isStr() && v.str().empty()) || ((v.isArr() || v.isObj()) && v.size() == 0);
  }
  static std::string id(const Value& v) { return std::string(v.get("id").str()); }
  void pair(const Value& a, const Value& b) {
    if (a.isArr() && b.isArr())
      for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) pair(a.at(i), b.at(i));
    if (!a.isObj() || !b.isObj()) return;
    if (const std::string x = id(a), y = id(b); !x.empty() && !y.empty()) there.emplace(x, y), back.emplace(y, x);
    for (uint32_t i = 0; i < a.obj()->size(); ++i)
      if (const Value* o = b.find(a.obj()->keyAt(i))) pair(a.obj()->valAt(i), *o);
  }
  bool text(const std::string& x, const std::string& y) const {
    const auto i = there.find(x);
    const auto j = back.find(y);
    return (i == there.end() ? x : i->second) == y && (j == back.end() ? y : j->second) == x;
  }
  bool same(const Value& a, const Value& b) const {
    if (nothing(a) && nothing(b)) return true;
    if (a.tag() != b.tag()) return false;
    if (a.isNum()) return std::fabs(a.num() - b.num()) <= 1e-6 * std::max(1.0, std::fabs(a.num()));
    if (a.isStr()) return text(std::string(a.str()), std::string(b.str()));
    if (a.isArr()) {
      if (a.size() != b.size()) return false;
      for (size_t i = 0; i < a.size(); ++i) if (!same(a.at(i), b.at(i))) return false;
      return true;
    }
    if (!a.isObj()) return true;
    for (uint32_t i = 0; i < a.obj()->size(); ++i) {
      const Value* o = b.find(a.obj()->keyAt(i));
      if (!same(a.obj()->valAt(i), o ? *o : Value())) return false;
    }
    for (uint32_t i = 0; i < b.obj()->size(); ++i)
      if (!a.find(b.obj()->keyAt(i)) && !nothing(b.obj()->valAt(i))) return false;
    return true;
  }
};

}  // namespace

bool ownRight(const Value& song, const OwnCase& c, const std::string& answer) {
  Json got;
  if (!ownParse(answer, got)) return false;
  std::vector<std::string> ids;
  ownState(song, ids);
  const OwnDone a = ownRun(song, got, ids);
  if (c.right == "ask") return !a.question.empty() && a.did.empty();
  const OwnDone b = ownRun(song, Json::parse(c.right), ids);
  if (!a.missed.empty() || !a.question.empty() || a.bpm != b.bpm) return false;
  std::vector<std::string> x, y;
  if (ownState(a.song, x) != ownState(b.song, y)) return false;
  SameSong s;
  s.pair(a.song, b.song);
  return s.same(a.song, b.song);
}

}  // namespace fn::ai
