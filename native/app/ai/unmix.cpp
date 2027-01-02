// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Unmix and splits in a program of their own (unmix.h).
#include "ai/unmix.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <thread>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

#include "ai/child.h"
#include "ai/find.h"
#include "ai/limits.h"
#include "core/ui/resources.h"
#include "frame/json.h"
#include "miniz/miniz.h"

namespace fn::ai {

namespace fs = std::filesystem;
using frame::Json;

namespace {
fs::path P(const std::string& s) { return fs::u8path(s); }
std::string U(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }
std::string readAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
bool writeAll(const fs::path& p, const std::string& d) {  // whole or not at all
  fs::path part = p;
  part += ".part";
  {
    std::ofstream f(part, std::ios::binary);
    f.write(d.data(), (std::streamsize)d.size());
    if (!f.flush()) return false;
  }
  std::error_code ec;
  fs::rename(part, p, ec);
  return !ec;
}
bool wants(const std::vector<bool>& keep, int part) { return keep.empty() ? !isMore(part) : (part < (int)keep.size() && keep[(size_t)part]); }

// the wind model's weights: 699 half-precision tensors, the first 451 are the shared part, the others its last layer
constexpr int kWindShared = 451, kWindAll = 699;
constexpr size_t kWindSharedBytes = 52657544, kWindHeadBytes = 24729616;
const char* const kWindFiles[4] = {"trunk.bin", "head.bin", "trunk.onnx", "head.onnx"};

bool unzipped(const char* name, std::string& out) {  // a .gz that comes with the app (written by gzip -n: a header of 10 bytes)
  const res::Blob* b = res::find(name);
  if (!b || b->size < 18) return false;
  size_t n = 0;
  void* p = tinfl_decompress_mem_to_heap(b->data + 10, b->size - 18, &n, 0);
  if (!p) return false;
  out.assign((const char*)p, n);
  mz_free(p);
  return true;
}

int stemOf(const StemModel& m, int part) {  // where a model has this part
  const auto& names = stemModel("um")->stems;
  for (size_t i = 0; i < m.stems.size(); ++i) if (m.stems[i] == names[(size_t)part]) return (int)i;
  return -1;
}
}  // namespace

namespace {
// the usual order is the enum's, with the synth in front: a guitar or piano model that hears it first takes all of it
int turn(int part) { return part == kSynth ? -1 : part; }
bool usual(int a, int b) { return turn(a) < turn(b); }
}  // namespace

std::vector<int> unmixOrder(const std::vector<int>& order) {
  std::vector<int> o, all;
  auto add = [&](int p) { if (p >= 0 && p < kUnmixParts && p != kOther && !isKit(p) && std::find(o.begin(), o.end(), p) == o.end()) o.push_back(p); };
  if (std::find(order.begin(), order.end(), (int)kSynth) == order.end()) add(kSynth);
  for (int p : order) add(p);
  for (int p = 0; p < kUnmixParts; ++p) add(p);
  for (int p : o) {
    all.push_back(p);
    if (p == kDrums) all.insert(all.end(), {kKick, kSnare, kToms});
  }
  all.push_back(kOther);
  return all;
}

std::vector<UnmixStep> unmixPlan(const std::vector<bool>& keep, int quality, const std::vector<int>& order) {
  std::vector<UnmixStep> v;
  const std::vector<int> all{kVocals, kDrums, kBass, kGuitar, kPiano};
  const std::string six = quality > 0 ? "sw6" : "n6";
  const double step = quality > 0 ? .5 : .75;
  auto more = [&](const std::vector<int>& parts, const std::vector<int>& minus) { v.push_back({"wind", parts, minus, -1, step}); };
  auto band = [&](const std::vector<int>& parts, const std::vector<int>& minus) {
    if (parts.empty()) return;
    if (quality < 2) { v.push_back({six, parts, minus}); return; }
    std::vector<int> front, back;  // High: Stem Fission knows vocals, drums and bass only
    for (int p : parts) (p <= kBass ? front : back).push_back(p);
    if (!front.empty()) v.push_back({"fis", front, minus});
    if (!back.empty()) v.push_back({six, back, minus});
  };
  std::vector<int> want, kit;
  for (int p : {kKick, kSnare, kToms}) if (wants(keep, p)) kit.push_back(p);
  for (int p : unmixOrder(order)) if (p != kOther && !isKit(p) && (wants(keep, p) || (p == kDrums && !kit.empty()))) want.push_back(p);
  auto ofBand = [](int p) { return p <= kPiano; };
  if (std::is_sorted(want.begin(), want.end(), usual)) {
    std::vector<int> gone;
    if (!want.empty() && want[0] == kSynth) {
      more({kSynth}, {});
      gone = {kSynth};
      want.erase(want.begin());
    }
    const std::vector<int> mine(want.begin(), std::find_if_not(want.begin(), want.end(), ofBand)), others(want.begin() + (long)mine.size(), want.end());
    auto with = [&](std::vector<int> p) { p.insert(p.end(), gone.begin(), gone.end()); return p; };
    if (others.empty()) band(mine, gone);
    else {
      v.push_back({six, all, gone});
      more(others, with(all));
      if (quality > 1) band(mine, with(others));  // again, now that the others are gone
    }
  } else {
    std::vector<int> run, gone;
    for (size_t i = 0; i < want.size(); ++i) {
      run.push_back(want[i]);
      if (i + 1 < want.size() && usual(want[i], want[i + 1]) && ofBand(want[i + 1]) == ofBand(want[i])) continue;
      if (ofBand(run[0])) band(run, gone);
      else more(run, gone);
      gone.insert(gone.end(), run.begin(), run.end());
      run.clear();
    }
  }
  if (!kit.empty()) v.push_back({"wind", kit, {}, kDrums, step});
  return v;
}

std::vector<const StemModel*> modelsFor(const SplitWant& w) {
  std::vector<const StemModel*> v;
  const StemModel* m = stemModel(w.key);
  if (!m || m->family == 0) return v;
  if (w.key != "um") return {m};
  static const std::pair<int, const char*> inst[] = {{kHorns, "wind"}, {kKick, "kick"}, {kSnare, "snare"}, {kToms, "toms"}, {kStrings, "strings"}, {kSynth, "synth"}};
  auto add = [&](const std::string& key) { if (auto* q = stemModel(key); std::find(v.begin(), v.end(), q) == v.end()) v.push_back(q); };
  for (auto& s : unmixPlan(w.keep, w.quality, w.order)) {
    if (s.model != "wind") add(s.model);
    else for (auto& [p, key] : inst) if (std::find(s.parts.begin(), s.parts.end(), p) != s.parts.end()) add(key);
  }
  return v;
}

namespace { fs::path trunkOf(const fs::path& dir) { return dir.parent_path() / "wind"; } }  // what all instruments share

std::vector<std::pair<std::string, std::string>> modelPaths(const ModelStore& store, const std::vector<const StemModel*>& models) {
  std::vector<std::pair<std::string, std::string>> v;
  for (auto* m : models) {
    const fs::path file = P(store.pathOf(m->file)), dir = file.parent_path();
    v.push_back({m->key, U(m->finds ? dir.parent_path() : m->wind || m->fission ? dir : file)});
    if ((m->wind || m->finds) && std::none_of(v.begin(), v.end(), [](auto& q) { return q.first == "trunk"; })) v.push_back({"trunk", U(trunkOf(file.parent_path()))});
  }
  return v;
}

bool haveModel(const ModelStore& store, const StemModel& m) {
  if (m.finds) return std::all_of(instruments().begin(), instruments().end(), [&](auto& i) { return haveModel(store, *stemModel("one:" + std::string(i.key))); });
  if (!m.wind) return m.family == 0 || (store.installed(m.file) && (m.file2.url.empty() || store.installed(m.file2)));
  const fs::path dir = P(store.pathOf(m.file)).parent_path();
  std::error_code ec;
  const fs::path file[4] = {trunkOf(dir) / kWindFiles[0], dir / kWindFiles[1], trunkOf(dir) / kWindFiles[2], dir / kWindFiles[3]};
  for (auto& f : file) if (!fs::is_regular_file(f, ec)) return false;
  return fs::file_size(file[0], ec) == kWindSharedBytes && fs::file_size(file[1], ec) == kWindHeadBytes;
}

namespace {
// a published weights file (a zip whose members lie in it as they are), read piece by piece: the big one is 1.4 GB
class Weights {
 public:
  Weights(const fs::path& file, const std::string& inside) : fF(file, std::ios::binary), fInside(inside) {
    std::error_code ec;
    const uint64_t size = fs::file_size(file, ec), tail = std::min<uint64_t>(size, 65557);
    if (ec || size > 0xffffffffull) return;
    const std::string end = take(size - tail, tail);
    const size_t e = end.rfind("PK\5\6");
    if (e == std::string::npos || e + 22 > end.size()) return;
    const std::string dir = take(num(end, e + 16, 4), num(end, e + 12, 4));
    for (size_t p = 0; p + 46 <= dir.size() && dir.compare(p, 4, "PK\1\2") == 0;) {
      const size_t name = num(dir, p + 28, 2);
      if (num(dir, p + 10, 2) == 0) fAt[dir.substr(p + 46, name)] = {num(dir, p + 42, 4), num(dir, p + 24, 4)};
      p += 46 + name + num(dir, p + 30, 2) + num(dir, p + 32, 2);
    }
  }
  bool add(int tensor, std::string& to) {
    const auto it = fAt.find(fInside + "/data/" + std::to_string(tensor));
    if (it == fAt.end()) return false;
    const std::string head = take(it->second.first, 30);
    if (head.size() < 30) return false;
    const std::string d = take(it->second.first + 30 + num(head, 26, 2) + num(head, 28, 2), it->second.second);
    to += d;
    return d.size() == it->second.second;
  }

 private:
  static uint32_t num(const std::string& s, size_t at, int bytes) {
    uint32_t v = 0;
    for (int i = bytes; i-- > 0;) v = v << 8 | (unsigned char)s[at + (size_t)i];
    return v;
  }
  std::string take(uint64_t at, uint64_t n) {
    std::string s((size_t)n, '\0');
    fF.clear();
    fF.seekg((std::streamoff)at);
    fF.read(s.data(), (std::streamsize)n);
    s.resize((size_t)std::max<std::streamsize>(0, fF.gcount()));
    return s;
  }
  std::ifstream fF;
  std::string fInside;
  std::map<std::string, std::pair<uint32_t, uint32_t>> fAt;  // where, how long
};

// what all instruments share, and each one's own (`own`: its first tensor in the file, its folder); both get their graph
bool layWind(Weights& w, const fs::path& shared, const std::vector<std::pair<int, fs::path>>& own, const std::atomic<bool>* cancel, std::string& err) {
  std::string trunk, head, bin;
  if (!unzipped("ai/bsr53-trunk.onnx.gz", trunk) || !unzipped("ai/bsr53-head.onnx.gz", head)) { err = "the Sax & Brass graphs are damaged"; return false; }
  auto lay = [&](const fs::path& dir, int first, int count, size_t bytes, const char* weights, const char* graph, const std::string& g) {
    std::error_code ec;
    if (fs::file_size(dir / weights, ec) != bytes || ec) {
      bin.clear();
      for (int i = 0; i < count; ++i) if (!w.add(first + i, bin)) { err = "the model's file is damaged"; return false; }
      if (bin.size() != bytes) { err = "the model has an unexpected size"; return false; }
      fs::create_directories(dir, ec);
      if (!writeAll(dir / weights, bin)) { err = "could not write the model to disk"; return false; }
    }
    if (!writeAll(dir / graph, g)) { err = "could not write the model to disk"; return false; }
    return true;
  };
  if (!lay(shared, 0, kWindShared, kWindSharedBytes, kWindFiles[0], kWindFiles[2], trunk)) return false;
  for (auto& [first, dir] : own) {
    if (cancel && *cancel) { err = "stopped"; return false; }
    if (!lay(dir, first, kWindAll - kWindShared, kWindHeadBytes, kWindFiles[1], kWindFiles[3], head)) return false;
  }
  return true;
}
}  // namespace

bool unpackWind(const std::string& ckpt, const std::string& name, const std::string& dir, std::string& err) {
  {
    Weights w(P(ckpt), "bs_mega_53stem_" + name + "_mvsep");
    if (!layWind(w, trunkOf(P(dir)), {{kWindShared, P(dir)}}, nullptr, err)) return false;
  }
  std::error_code ec;
  fs::remove(P(ckpt), ec);
  return true;
}

bool unpackAll(const std::string& ckpt, const std::string& stems, const std::atomic<bool>& cancel, std::string& err) {
  {
    Weights w(P(ckpt), "raw_checkpoint_inf");
    std::vector<std::pair<int, fs::path>> own;
    for (size_t i = 0; i < instruments().size(); ++i) own.push_back({kWindShared + (int)i * (kWindAll - kWindShared), P(stems) / instruments()[i].key});
    if (!layWind(w, trunkOf(own[0].second), own, &cancel, err)) return false;
  }
  std::error_code ec;
  fs::remove(P(ckpt), ec);
  return true;
}

bool layFission(const std::string& dir, std::string& err) {
  for (const char* n : {"encoder", "separator"}) {
    std::string g;
    if (!unzipped(("ai/fission-" + std::string(n) + ".onnx.gz").c_str(), g)) { err = "the graphs of Stem Fission are damaged"; return false; }
    const fs::path p = P(dir) / (std::string(n) + ".onnx");
    if (readAll(p) != g && !writeAll(p, g)) { err = "could not write to disk"; return false; }
  }
  return true;
}

bool runSplit(const SplitWant& w, const Audio& in, const ModelOpen& open, std::vector<Audio>& out, const StepSay& say,
              const std::atomic<bool>& cancel, std::string& err, std::vector<FoundPart>* found) {
  // one model over `a`: only one is in memory at a time
  auto run = [&](const StemModel& m, const Audio& a, const std::vector<bool>& keep, std::vector<Audio>& o, double step,
                 const std::function<void(double)>& p) {
    const ModelRun r = open(m, keep, err);
    if (!r) return false;
    if (m.fission) return StemSplitter::fission(m, r, a, keep, o, p, cancel, err);
    return m.family == 1 ? StemSplitter::demucs(m, r, a, keep, o, p, cancel, err) : StemSplitter::roformer(m, r, a, keep, o, p, cancel, err, step);
  };
  const StemModel* top = stemModel(w.key);
  if (!top) { err = "unknown model " + w.key; return false; }
  if (top->finds) {
    const ModelRun r = open(*top, {}, err);
    std::vector<FoundPart> f;
    return r && findInstruments(r, in, w.mark, out, found ? *found : f, [&](double p) { say(0, 1, p); }, cancel, err);
  }
  if (w.key != "um") return run(*top, in, w.keep, out, top->wind ? .5 : .75, [&](double f) { say(0, 1, f); });

  const auto plan = unmixPlan(w.keep, w.quality, w.order);
  out.assign(kUnmixParts, Audio{});
  auto add = [](Audio& to, const Audio& a, float by) {
    for (size_t c = 0; c < 2; ++c) for (size_t j = 0; j < a.ch[c].size(); ++j) to.ch[c][j] += by * a.ch[c][j];
  };
  for (size_t k = 0; k < plan.size(); ++k) {
    const UnmixStep& s = plan[k];
    const StemModel& m = *stemModel(s.model);
    std::vector<bool> keep(m.stems.size(), false);
    for (int p : s.parts) keep[(size_t)stemOf(m, p)] = true;
    Audio rest = s.from < 0 ? in : out[(size_t)s.from];
    for (int p : s.minus) add(rest, out[(size_t)p], -1);
    std::vector<Audio> o;
    if (!run(m, rest, keep, o, s.step, [&](double f) { say((int)k, (int)plan.size(), f); })) return false;
    for (int p : s.parts) {
      out[(size_t)p] = std::move(o[(size_t)stemOf(m, p)]);
      if (s.from >= 0) add(out[(size_t)s.from], out[(size_t)p], -1);
    }
  }
  for (int p = 0; p < kUnmixParts; ++p) if (!wants(w.keep, p)) out[(size_t)p] = Audio{};  // taken for the others' sake: back into Other
  return true;
}

// ---- beside the app
bool runSplitApart(const std::string& program, const std::string& folder, const SplitWant& w, const SplitFiles& f, const Audio& in,
                   std::vector<Audio>& out, const StepSay& say, const std::atomic<bool>& cancel, std::string& err,
                   std::vector<FoundPart>* found) {
  const fs::path dir = P(folder);
  std::error_code ec;
  for (auto& e : fs::directory_iterator(dir.parent_path(), ec)) {  // what a run that never ended left behind, a day or more ago
    std::error_code e2;
    if (U(e.path().filename()).rfind("split-work-", 0) == 0 && fs::file_time_type::clock::now() - fs::last_write_time(e.path(), e2) > std::chrono::hours(24) && !e2)
      fs::remove_all(e.path(), e2);
  }
  struct Gone { fs::path d; ~Gone() { std::error_code e; fs::remove_all(d, e); } } gone{dir};
  fs::create_directories(dir, ec);
  const size_t stems = stemModel(w.key)->stems.size();
  const uint64_t room = (uint64_t)in.frames() * 8 * (stems + 1) + (500ull << 20);
  const auto space = fs::space(dir, ec);
  if (!ec && space.available < room) { err = "not enough free disk space"; return false; }
  const uint64_t ram = physicalMemory();
  if (tooMuch(0, freeMemory(), ram)) { err = "too little free memory. Close other programs first"; return false; }

  Json j = Json::object(), keep = Json::array(), order = Json::array(), models = Json::object();
  for (bool k : w.keep) keep.push(k);
  for (int p : w.order) order.push(p);
  for (auto& [k, p] : f.models) models.set(k, p);
  j.set("key", w.key).set("keep", keep).set("quality", w.quality).set("order", order).set("runtime", f.runtime).set("models", models);
  Json mark = Json::array();
  for (double q : {w.mark.t0, w.mark.t1, w.mark.f0, w.mark.f1}) mark.push(q);
  j.set("mark", mark);
  if (!writeAll(dir / "work.json", j.dump()) || !writeWav(U(dir / "in.wav"), in, err)) { if (err.empty()) err = "could not write to disk"; return false; }

  std::mutex m;
  std::string bad;
  std::atomic<bool> ok{false}, ended{false};
  Child c;
  const bool on = c.start({program, "--split-work", folder}, U(dir / "errors.txt"), [&](const std::string& l) {
    int k = 0, n = 1;
    double p = 0;
    if (std::sscanf(l.c_str(), "step %d %d %lf", &k, &n, &p) == 3) say(k, n, p);
    else if (l.rfind("found ", 0) == 0) {
      const size_t at = l.rfind(' ');
      const std::string key = l.substr(6, at - 6);
      std::lock_guard<std::mutex> g(m);
      for (auto& i : instruments()) if (found && key == i.key) found->push_back({key, i.name, std::atof(l.c_str() + at)});
    } else if (l == "ok") ok = true;
    else if (l.rfind("error ", 0) == 0) { std::lock_guard<std::mutex> g(m); bad = l.substr(6); }
  }, [&](int) { ended = true; });
  if (!on) { err = "could not start the split"; return false; }
  bool heavy = false;
  while (!ended) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    if (cancel || ok) break;  // ok = everything is written
    if (tooMuch(memoryOf(c.id()), freeMemory(), ram)) { heavy = true; break; }
  }
  if (!ended) c.kill();
  while (!ended) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  if (cancel) { err = "stopped"; return false; }
  if (heavy) { err = "stopped to keep memory free for everything else. Close other programs, or pick Fast"; return false; }
  if (!ok) {
    std::lock_guard<std::mutex> g(m);
    err = bad.empty() ? "it ended by itself. Fortuan and your song are fine" : bad;
    return false;
  }
  out.assign(stems, Audio{});
  for (size_t i = 0; i < stems; ++i) {
    const fs::path p = dir / ("stem-" + std::to_string(i) + ".wav");
    if (fs::is_regular_file(p, ec) && !readWav(U(p), out[i], err)) return false;
  }
  return true;
}

namespace {
int splitWork(const std::string& folder) {
  const fs::path dir = P(folder);
#if defined(__GLIBC__)
  mallopt(M_MMAP_THRESHOLD, 256 << 10);  // what a model lets go of goes back to the computer at once (2 GB instead of 7)
  mallopt(M_TRIM_THRESHOLD, 256 << 10);
#endif
  std::thread([] {  // the app has gone: so does this
    char b[64];
    while (std::cin.read(b, sizeof b)) {}
    std::_Exit(3);
  }).detach();
  auto line = [](const std::string& s) { std::fputs((s + "\n").c_str(), stdout); std::fflush(stdout); };
  auto fail = [&](const std::string& s) {  // the models' library says it in its own way
    line("error " + (s.find("bad_alloc") != std::string::npos ? "not enough memory. Close other programs, or pick Fast" : s));
    return 1;
  };
  const Json j = Json::parse(readAll(dir / "work.json"));
  SplitWant w;
  w.key = j.get("key");
  w.quality = (int)j.getNum("quality");
  if (auto* o = j.find("order")) for (auto& p : o->a) w.order.push_back((int)p.num());
  if (auto* k = j.find("keep")) for (auto& b : k->a) w.keep.push_back(b.boolean());
  if (auto* k = j.find("mark"); k && k->a.size() == 4) w.mark = {k->a[0].num(), k->a[1].num(), k->a[2].num(), k->a[3].num()};
  const Json* models = j.find("models");
  if (!stemModel(w.key) || !models) return fail("the split's order is damaged");
  std::string err;
  Audio in;
  if (!readWav(U(dir / "in.wav"), in, err)) return fail(err);
  in = stereo(in);
  if (!OnnxRuntime::load(j.get("runtime"), err)) return fail(err);
  int threads = std::clamp((int)std::thread::hardware_concurrency() - 2, 1, 8);  // two stay with the app and its sound
  if (const char* t = std::getenv("FN_SPLIT_THREADS")) threads = std::max(1, std::atoi(t));  // measuring

  std::unique_ptr<OnnxSession> a, b;
  std::vector<std::unique_ptr<OnnxSession>> heads;  // one for each instrument that is asked for
  const ModelOpen open = [&](const StemModel& m, const std::vector<bool>& keep, std::string& e) -> ModelRun {
    const std::string path = models->get(m.key);
    a.reset();
    b.reset();
    heads.clear();
    a = OnnxRuntime::loaded()->open(m.wind || m.finds ? models->get("trunk") + "/trunk.onnx" : m.fission ? path + "/encoder.onnx" : path, threads, e, true);
    if (!a) return {};
    if (m.finds)
      return [&, path, mid = std::make_shared<std::vector<Tensor>>()](const std::vector<std::pair<std::string, const Tensor*>>& x, std::vector<Tensor>& o, std::string& e) {
        if (mid->empty()) {  // once for all instruments; each has its small part in memory only for its turn
          Tensor spec = *x[0].second;
          spec.shape = {spec.shape[1], spec.shape[2]};
          if (!a->run({{"spec", &spec}}, {"x"}, *mid, e)) return false;
          a.reset();
        }
        const auto h = OnnxRuntime::loaded()->open(path + "/" + instruments()[(size_t)x[1].second->ints[0]].key + "/head.onnx", threads, e, true);
        return h && h->run({{"x", &(*mid)[0]}}, {"mask"}, o, e);
      };
    if (m.ns == 1 && m.wind) {
      heads.push_back(OnnxRuntime::loaded()->open(path + "/head.onnx", threads, e, true));
      if (!heads.back()) return {};
    } else if (m.wind) {
      static const char* const name[] = {"wind", "kick", "snare", "toms", "strings", "synth"};  // as the model's stems
      for (size_t i = 0; i < 6; ++i) {
        if (i >= keep.size() || !keep[i]) continue;
        heads.push_back(OnnxRuntime::loaded()->open(models->get(name[i]) + "/head.onnx", threads, e, true));
        if (!heads.back()) return {};
      }
    }
    if (m.fission) {
      b = OnnxRuntime::loaded()->open(path + "/separator.onnx", threads, e, true);
      if (!b) return {};
      return [&](const std::vector<std::pair<std::string, const Tensor*>>& x, std::vector<Tensor>& o, std::string& e) {
        Tensor one;  // the graphs keep their sizes open with it, or the library holds on to gigabytes (make_fission_graphs.py)
        one.shape = {1};
        one.ints = {1};
        std::vector<Tensor> heard;  // 80 MB for 8 seconds
        return a->run({{"mel", x[1].second}, {"one", &one}}, {"features"}, heard, e) &&
               b->run({{"spec", x[0].second}, {"features", &heard[0]}, {"one", &one}}, {"masks"}, o, e);
      };
    }
    if (m.wind)
      return [&](const std::vector<std::pair<std::string, const Tensor*>>& x, std::vector<Tensor>& o, std::string& e) {
        Tensor spec = *x[0].second;
        spec.shape = {spec.shape[1], spec.shape[2]};
        std::vector<Tensor> mid, one;
        if (!a->run({{"spec", &spec}}, {"x"}, mid, e)) return false;
        o.clear();
        for (auto& h : heads) {
          if (!h->run({{"x", &mid[0]}}, {"mask"}, one, e)) return false;
          o.push_back(std::move(one[0]));
        }
        return true;
      };
    return [&, &m = m](const std::vector<std::pair<std::string, const Tensor*>>& x, std::vector<Tensor>& o, std::string& e) {
      if (!m.kara && m.family != 1) return a->run(x, {"out_spec_real", "out_spec_imag"}, o, e);
      return a->run({{a->inputs().at(0), x[0].second}}, {a->outputs().at(0)}, o, e);  // the graph's first ones, whatever their names
    };
  };
  std::vector<Audio> out;
  std::vector<FoundPart> found;
  const std::atomic<bool> never{false};
  std::set_new_handler([] {  // no memory left (the browser build has no exceptions)
    std::fputs("error not enough memory. Close other programs, or pick Fast\n", stdout);
    std::fflush(stdout);
    std::_Exit(1);
  });
  if (!runSplit(w, in, open, out, [&](int k, int n, double p) {
        char t[64];
        std::snprintf(t, sizeof t, "step %d %d %.4f", k, n, p);
        line(t);
      }, never, err, &found)) return fail(err);
  for (auto& f : found) {
    char t[32];
    std::snprintf(t, sizeof t, " %.4f", f.share);
    line("found " + f.key + t);
  }
  for (size_t i = 0; i < out.size(); ++i)
    if (!out[i].ch.empty() && !writeWav(U(dir / ("stem-" + std::to_string(i) + ".wav")), out[i], err)) return fail(err);
  line("ok");
  return 0;
}
}  // namespace

bool splitChild(int argc, const char* const* argv, int& code) {
  if (argc < 3 || std::string(argv[1]) != "--split-work") return false;
  code = splitWork(argv[2]);
  std::fflush(stdout);
  std::_Exit(code);  // not exit(): it waits for the thread that reads stdin, for ever
}

}  // namespace fn::ai
