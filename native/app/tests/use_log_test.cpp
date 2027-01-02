// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the use log (crash/use_log.h). The file as a script beside the app reads it while it is written, a program that
// is killed in the middle, the limits, and what must never stand in it. --bench: what a line and a drawn picture cost.
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "crash/crash.h"
#include "crash/use_log.h"

namespace fs = std::filesystem;
using namespace fn;
static int gBad = 0, gAll = 0;
static void check(bool ok, const std::string& what) { ++gAll; if (!ok) ++gBad; std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str()); }

static std::vector<fs::path> files(const std::string& dir) {
  std::vector<fs::path> v;
  for (auto& e : fs::directory_iterator(dir)) if (e.path().extension() == ".use") v.push_back(e.path());
  std::sort(v.begin(), v.end());
  return v;
}
struct Read { uint64_t pid = 0, start = 0; uint32_t busy = 0, used = 0; std::string text; };
static Read read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  Read r;
  if (s.size() < 64 || s.compare(0, 7, "FNUSE1\n")) return r;
  std::memcpy(&r.pid, &s[8], 8); std::memcpy(&r.start, &s[16], 8); std::memcpy(&r.busy, &s[24], 4); std::memcpy(&r.used, &s[28], 4);
  r.text = s.substr(64, r.used - 64);
  return r;
}
static bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
static size_t count(const std::string& s, const std::string& w) { size_t n = 0; for (size_t a = 0; (a = s.find(w, a)) != std::string::npos; a += w.size()) ++n; return n; }

int main(int argc, char** argv) {
#ifdef _WIN32
  {  // the same lines on Windows: written, read back after the end, and the half minute before a fault
    const std::string dir = (fs::temp_directory_path() / ("use-log-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))).string();
    check(use::beginBox(dir, "Fortuan 9.9") && use::on() && !use::isLog(), "the black box starts");
    use::line("press", "left 1,2 Mute");
    std::ifstream f(use::keep("sound gap"), std::ios::binary);
    const std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();
    check(has(s, "press left 1,2 Mute\n") && has(s, "Fortuan 9.9"), "a fault keeps what came before it");
    use::end();
    check(has(read(fs::path(dir) / "now.use").text, " end closed\n"), "closed");
    std::error_code ec;
    fs::remove_all(dir, ec);
  }
  return gBad;
#else
  if (argc > 2 && !std::strcmp(argv[1], "--second")) return use::beginBox(argv[2], "second") ? 1 : 0;
  const std::string dir = (fs::temp_directory_path() / ("use-log-" + std::to_string(getpid()))).string();
  use::line("press", "nothing");  // off: no file, no crash
  check(!use::on() && !fs::exists(dir), "off: nothing is written");
  crash::names = [] { return std::vector<std::string>{"My secret song", "Vocals"}; };
  check(use::begin(dir, "Fortuan 9.9"), "it starts");
  crash::step("edit: Volume Vocals");
  crash::step("window Vocals");
  { const crash::Doing d("command song.play"); }
  Read r = read(files(dir).at(0));  // while it runs
  check(r.pid == (uint64_t)getpid() && has(r.text, "start Fortuan 9.9") && has(r.text, " do command song.play\n"), "a script reads it while the app runs");
  check(!has(r.text, "Vocals") && has(r.text, "do window *") && !has(r.text, "edit:"), "names are taken out");
  auto op = [](double v) { fm::Op o; o.p = fm::path({fm::Seg::key("tracks"), fm::Seg::idx(2), fm::Seg::key("vol")}); o.hasV = true; o.v = fm::Value::num(v); return o; };
  std::vector<fm::Op> ops;
  for (int i = 0; i <= 100; ++i) { ops.push_back(op(i / 100.0)); use::edited("Volume Vocals", 5, false, ops); }
  fm::Op name = op(0);
  name.v = fm::Value::str("My secret song");
  use::edited("Rename track", 6, false, {name});
  use::edited("Volume Vocals", 5, true, ops);
  use::line("x", "y\nz");
  r = read(files(dir).at(0));
  check(count(r.text, " edit ") == 3 && has(r.text, "edit Volume * | tracks.2.vol=1 x101\n"), "a drag is one line, with the value it ended at");
  check(has(r.text, "tracks.2.vol=(text)") && !has(r.text, "secret"), "never a text");
  check(has(r.text, "is the last step now") && has(r.text, " x y z\n"), "undo is told apart, a line stays a line");
  {
    const use::Busy a("a press");
    const use::Busy inside("drawing");
    check(read(files(dir).at(0)).busy != 0, "at work: the file says since when");
    usleep(130000);
  }
  r = read(files(dir).at(0));
  check(r.busy == 0 && count(r.text, " stall ") == 1 && has(r.text, "ms in a press"), "what took too long is a line");
  usleep(1000000);
  for (int i = 0; i < 1000; ++i) use::line("flood", std::to_string(i));
  usleep(1000000);
  use::line("after", "it");
  r = read(files(dir).at(0));
  check(count(r.text, " flood ") <= 2 * use::kPerSecond && has(r.text, " lost "), "a flood is counted, not written");
  use::end();
  check(!use::on() && has(read(files(dir).at(0)).text, " end closed\n") && fs::file_size(files(dir).at(0)) < 20000, "closed: the file is as long as what is in it");
  // ended from outside in the middle of something
  if (const pid_t kid = fork(); kid == 0) {
    use::begin(dir, "killed");
    use::line("press", "the last thing");
    const use::Busy b("a press");
    raise(SIGKILL);
  } else { int s; waitpid(kid, &s, 0); }
  r = read(files(dir).back());
  check(has(r.text, "press the last thing\n") && !has(r.text, " end ") && r.busy, "killed: the last line is there, and what it was in");
  // full files and old ones
  for (int i = 0; i < 60; ++i) std::ofstream(dir + "/20000101-0000" + std::to_string(10 + i) + ".use") << "old";
  use::begin(dir, "again");
  const std::string first = files(dir).back().string(), much(270, 'x');
  check((int)files(dir).size() <= use::kFiles && !fs::exists(dir + "/20000101-000010.use"), "never more than " + std::to_string(use::kFiles) + " files, the oldest go");
  const auto t0 = std::chrono::steady_clock::now();
  int n = 0;
  while (files(dir).back().string() == first && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(40)) for (int i = 0; i < 100; ++i, ++n) { use::line("fill", much); if (i % 50 == 0) usleep(200000); }
  r = read(files(dir).back());
  check(files(dir).back().string() != first && has(r.text, "start again"), "a full file: the next one, which says again what it is");
  if (argc > 1 && !std::strcmp(argv[1], "--bench")) {
    auto per = [](const char* what, int n, auto f) {
      const auto a = std::chrono::steady_clock::now();
      for (int i = 0; i < n; ++i) f(i);
      std::printf("%s: %.0f ns\n", what, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - a).count() / n);
    };
    per("a drag's step", 200000, [&](int i) { use::edited("Volume Vocals", 7, false, ops); });
    per("one Busy (two a picture)", 200000, [](int) { const use::Busy b("drawing"); });
    per("a line", 150, [](int) { use::line("press", "left 100,200 Mute < track header < arrangement"); });
  }
  use::end();
  // ---- the black box: one small file, and a text for each fault
  const std::string box = dir + "/box";
  const auto texts = [&](const char* w) { std::vector<std::string> v; for (auto& e : fs::directory_iterator(box)) if (has(e.path().filename().string(), w)) v.push_back(e.path().string()); std::sort(v.begin(), v.end()); return v; };
  const auto textOf = [](const std::string& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
  check(use::beginBox(box, "Fortuan 9.9 box") && use::on() && !use::isLog(), "the black box starts");
  check(texts(".txt").empty(), "nothing went wrong yet: no text");
  for (int i = 0; i < 2000; ++i) { use::line("press", "left 100," + std::to_string(i) + " " + std::string(150, 'x')); if (i % 180 == 0) usleep(1000000); }
  check(fs::file_size(box + "/now.use") == use::kBox, "it stays one small file (" + std::to_string(use::kBox / 1024) + " KB) however much is done");
  const std::string one = use::keep("sound gap"), two = use::keep("sound gap");
  std::string t = one.empty() ? "" : textOf(one);
  check(!one.empty() && two.empty() && has(t, "press left 100,1999 ") && has(t, "fault sound gap") && has(t, "Fortuan 9.9 box"), "a fault: what came before it is kept, the same fault once a minute");
  check(t.size() > 4000 && !has(t, "press left 100,0 "), "not everything, the last stretch");
  use::end();
  use::beginBox(box, "after a clean end");
  check(texts("crash").empty(), "closed as it should: nothing is kept");
  use::end();
  if (const pid_t kid = fork(); kid == 0) {
    use::beginBox(box, "Fortuan that crashes");
    use::line("press", "the last thing before it");
    const use::Busy b("a press");
    raise(SIGKILL);
  } else { int s; waitpid(kid, &s, 0); }
  use::beginBox(box, "the next start");
  const auto crashed = texts("crash");
  t = crashed.empty() ? "" : textOf(crashed[0]);
  check(crashed.size() == 1 && has(t, "press the last thing before it\n") && has(t, "Fortuan that crashes") && has(t, "did not finish"), "after a crash the next start keeps what came before it");
  {  // another Fortuan while this one runs: it gets no box and takes nothing away
    std::fflush(stdout);
    const std::string cmd = std::string(argv[0]) + " --second " + box;
    check(std::system(cmd.c_str()) == 0 && texts("crash").size() == 1, "a second Fortuan leaves the box of the first alone");
  }
  for (int i = 0; i < 40; ++i) std::ofstream(box + "/20000101-0000" + std::to_string(10 + i) + "-sound-gap.txt") << "old";
  check(!use::keep("frozen").empty() && (int)texts(".txt").size() == use::kKept && texts("crash").size() == 1, "never more than " + std::to_string(use::kKept) + " texts, and the crash stays longest");
  check(use::begin(dir, "the whole log") && use::isLog(), "the whole log takes over");
  use::end();
  fs::remove_all(dir);
  std::printf("use log: %d checks, %d failed\n", gAll, gBad);
  return gBad ? 1 : 0;
#endif
}
