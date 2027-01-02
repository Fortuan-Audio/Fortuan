// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the use log (see use_log.h): the mapped files and the lines.
#include "crash/use_log.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>

#include "crash/crash.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define FN_USE_LOG 1
#elif !defined(__EMSCRIPTEN__)
#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <unistd.h>
#define FN_USE_LOG 1
#endif

namespace fn::use {
namespace {
// The first 64 bytes; tools/use-log/use.py reads them too: change both.
struct Head {
  char magic[8];       // "FNUSE1\n"
  uint64_t pid;
  uint64_t start;      // ms since 1970: every line counts from here
  uint32_t busy;       // ms since start + 1 when the UI thread began what it does now, 0 = it waits
  uint32_t used;       // bytes in the file
  char rest[32];
};
static_assert(sizeof(Head) == 64);

char* gMap = nullptr;
std::string gDir, gStem, gAbout, gFile;
int gPart = 0;
std::string gKeep;  // the folder for the texts
bool gBox = false;
uint32_t gSize = 0;  // of the mapped file
uint64_t gStart = 0;
uint32_t gSecond = 0;
int gInSecond = 0, gLost = 0;
struct Pending { std::string kind, id, text; uint32_t from = 0, times = 0; } gWait;

Head& head() { return *reinterpret_cast<Head*>(gMap); }
uint64_t wall() { return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
uint32_t ms() { const uint64_t n = wall(); return n > gStart ? (uint32_t)(n - gStart) : 0; }
[[maybe_unused]] std::filesystem::path path(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

#ifdef FN_USE_LOG
#ifdef _WIN32
HANDLE gFd = INVALID_HANDLE_VALUE;
uint64_t myPid() { return GetCurrentProcessId(); }
// nobody else writes into it while it is open: a second copy of the app gets nothing. (A fresh file: what was in it is gone)
char* mapFile(const std::filesystem::path& p, uint32_t size) {
  gFd = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (gFd == INVALID_HANDLE_VALUE) return nullptr;
  const HANDLE m = CreateFileMappingW(gFd, nullptr, PAGE_READWRITE, 0, size, nullptr);
  void* v = m ? MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, size) : nullptr;
  if (m) CloseHandle(m);
  if (!v) { CloseHandle(gFd); gFd = INVALID_HANDLE_VALUE; }
  return static_cast<char*>(v);
}
void unmapFile(uint32_t used) {
  UnmapViewOfFile(gMap);
  SetFilePointer(gFd, (LONG)used, nullptr, FILE_BEGIN);
  SetEndOfFile(gFd);
  CloseHandle(gFd);
  gFd = INVALID_HANDLE_VALUE;
}
bool inUse(const std::filesystem::path& p) {
  const HANDLE f = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
  CloseHandle(f);
  return false;
}
#else
int gFd = -1;
uint64_t myPid() { return (uint64_t)getpid(); }
char* mapFile(const std::filesystem::path& p, uint32_t size) {
  gFd = ::open(p.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (gFd < 0) return nullptr;
  void* v = ::flock(gFd, LOCK_EX | LOCK_NB) == 0 && ::ftruncate(gFd, 0) == 0 && ::ftruncate(gFd, size) == 0 ? ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, gFd, 0) : MAP_FAILED;
  if (v == MAP_FAILED) { ::close(gFd); gFd = -1; return nullptr; }
  return static_cast<char*>(v);
}
void unmapFile(uint32_t used) {
  ::munmap(gMap, gSize);
  if (::ftruncate(gFd, used)) {}
  ::close(gFd);
  gFd = -1;
}
bool inUse(const std::filesystem::path& p) {  // the lock goes with the program that holds it, whatever ended it
  const int f = ::open(p.c_str(), O_RDWR | O_CLOEXEC);
  if (f < 0) return false;
  const bool free = ::flock(f, LOCK_EX | LOCK_NB) == 0;
  ::close(f);
  return !free;
}
#endif

void shutFile() {
  if (!gMap) return;
  head().busy = 0;
  unmapFile(head().used);
  gMap = nullptr;
}

bool openFile() {
  std::error_code ec;
  const auto dir = path(gDir);
  std::filesystem::create_directories(dir, ec);
  const auto room = std::filesystem::space(dir, ec);
  if (ec || room.available < (500ull << 20)) return false;  // writing into a mapped file on a full disk would end the program
  if (gBox) gFile = gDir + "/now.use";
  else {
    std::vector<std::filesystem::path> old;
    for (std::filesystem::directory_iterator it(dir, ec), e; !ec && it != e; it.increment(ec))
      if (it->path().extension() == ".use") old.push_back(it->path());
    std::sort(old.begin(), old.end());  // their names begin with the time
    for (size_t i = 0; i + kFiles <= old.size(); ++i) std::filesystem::remove(old[i], ec);
    char part[24];
    std::snprintf(part, sizeof part, "-%03d.use", ++gPart);
    gFile = gDir + "/" + gStem + part;
  }
  gSize = gBox ? kBox : kFile;
  gMap = mapFile(path(gFile), gSize);
  if (!gMap) return false;
  std::memcpy(head().magic, "FNUSE1\n", 8);
  head().pid = myPid();
  head().start = gStart;
  head().used = sizeof(Head);
  return true;
}
#else
void shutFile() {}
bool openFile() { return false; }
bool inUse(const std::filesystem::path&) { return true; }
#endif

// the box is full: what is older than it has to keep makes room, and at least half of it
void turnBox(uint32_t at) {
  const char* const first = static_cast<const char*>(std::memchr(gMap + sizeof(Head), '\n', head().used - sizeof(Head)));
  const uint32_t keep = first ? (uint32_t)(first - gMap) + 1 : (uint32_t)sizeof(Head);  // the first line says which Fortuan this is
  char* const from = gMap + keep;
  const uint32_t n = head().used - keep;
  uint32_t cut = 0;
  while (cut < n) {
    const char* e = static_cast<const char*>(std::memchr(from + cut, '\n', n - cut));
    if (!e || (cut >= n / 2 && (uint32_t)std::strtoul(from + cut, nullptr, 10) + kBoxMs >= at)) break;
    cut = (uint32_t)(e - from) + 1;
  }
  head().used = keep;  // (a crash in the middle of this leaves an empty box, never a broken one)
  std::memmove(from, from + cut, n - cut);
  head().used = keep + n - cut;
}

// The last half minute of a file's lines, readable: seconds before the end, then what happened
std::string tail(const char* p, size_t n, std::string& about) {
  std::vector<std::pair<uint32_t, std::string>> all;
  for (size_t a = 0; a < n;) {
    const char* e = static_cast<const char*>(std::memchr(p + a, '\n', n - a));
    if (!e) break;
    std::string l(p + a, e);
    a = (size_t)(e - p) + 1;
    const size_t sp = l.find(' ');
    if (sp == std::string::npos || !sp || l.find_first_not_of("0123456789") != sp) continue;
    const uint32_t at = (uint32_t)std::strtoul(l.c_str(), nullptr, 10);
    l.erase(0, sp + 1);
    if (l.rfind("start ", 0) == 0) about = l.substr(6);
    all.push_back({at, std::move(l)});
  }
  std::string out;
  for (auto& [at, l] : all) {
    if (at + kBoxMs < all.back().first) continue;
    char t[24];
    std::snprintf(t, sizeof t, "%6.1f s  ", -(double)(all.back().first - std::min(at, all.back().first)) / 1000);
    out += t + l + "\n";
  }
  return out;
}

std::string store(const std::string& dir, const std::string& why, uint64_t when, const std::string& about, const std::string& lines) {
  if (lines.empty()) return "";
  const std::time_t t = (std::time_t)(when / 1000);
  char stem[40] = "", day[40] = "";
  if (const std::tm* l = std::localtime(&t)) { std::strftime(stem, sizeof stem, "%Y%m%d-%H%M%S", l); std::strftime(day, sizeof day, "%Y-%m-%d %H:%M:%S", l); }
  std::error_code ec;
  std::filesystem::create_directories(path(dir), ec);
  std::vector<std::filesystem::path> old;
  for (std::filesystem::directory_iterator it(path(dir), ec), e; !ec && it != e; it.increment(ec))
    if (it->path().extension() == ".txt") old.push_back(it->path());
  std::sort(old.begin(), old.end(), [](const auto& a, const auto& b) {  // the rest goes before a crash does
    const auto crash = [](const auto& p) { return p.filename().string().find("crash") != std::string::npos; };
    return crash(a) != crash(b) ? crash(b) : a < b;
  });
  for (size_t i = 0; i + kKept <= old.size(); ++i) std::filesystem::remove(old[i], ec);
  std::string name = why;
  for (char& c : name) if (c == ' ') c = '-';
  const std::string file = dir + "/" + stem + "-" + name + ".txt";
  std::ofstream f(path(file), std::ios::binary | std::ios::trunc);
  f << "Fortuan: " << why << ", " << day << "\n" << (about.empty() ? "" : about + "\n") << "The last half minute, seconds before the end:\n\n" << lines;
  return f ? file : "";
}

// what a program that did not end by itself left in the box
void putAway(const std::string& dir) {
  const auto p = path(dir + "/now.use");
  std::error_code ec;
  if (!std::filesystem::exists(p, ec) || inUse(p)) return;
  std::ifstream f(p, std::ios::binary);
  const std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (s.size() <= sizeof(Head) || std::memcmp(s.data(), "FNUSE1\n", 8)) return;
  Head h;
  std::memcpy(&h, s.data(), sizeof h);
  if (h.used <= sizeof(Head) || h.used > s.size()) return;
  std::string about, lines = tail(s.data() + sizeof(Head), h.used - sizeof(Head), about);
  if (lines.size() > 12 && lines.find("  end closed\n") != std::string::npos) return;
  const size_t last = s.rfind('\n', h.used - 2);
  const uint64_t at = h.start + std::strtoull(s.c_str() + (last == std::string::npos || last < sizeof(Head) ? sizeof(Head) : last + 1), nullptr, 10);
  if (h.busy) lines += "It did not finish what it was doing then.\n";
  store(dir, h.busy ? "crash or hang" : "crash", at, about, lines);
}

void put(uint32_t at, std::string_view kind, std::string_view text) {
  char b[kLineMax + 48];
  size_t n = std::min<size_t>(text.size(), kLineMax);
  if (n < text.size()) while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) --n;  // never half a sign
  const int k = std::snprintf(b, sizeof b, "%u %.*s %.*s\n", at, (int)std::min<size_t>(kind.size(), 16), kind.data(), (int)n, text.data());
  for (int i = 0; i + 1 < k; ++i) if ((unsigned char)b[i] < 32) b[i] = ' ';
  if (gBox && head().used + (uint32_t)k > gSize) turnBox(at);
  if (head().used + (uint32_t)k > gSize) {
    const uint32_t busy = head().busy;
    shutFile();
    if (!openFile()) return;
    head().busy = busy;
    put(at, "start", gAbout);
  }
  std::memcpy(gMap + head().used, b, (size_t)k);
  head().used += (uint32_t)k;
}

void write(uint32_t at, std::string_view kind, std::string_view text) {
  if (at / 1000 != gSecond) {
    gSecond = at / 1000;
    gInSecond = 0;
    if (gLost) { put(at, "lost", std::to_string(gLost) + " lines"); gLost = 0; }
  }
  if (!gMap) return;
  if (++gInSecond > kPerSecond) { ++gLost; return; }
  put(at, kind, text);
}

void settle() {
  if (gWait.kind.empty()) return;
  const Pending w = std::exchange(gWait, Pending{});
  write(w.from, w.kind, w.times > 1 ? w.text + " x" + std::to_string(w.times) : w.text);
}
}  // namespace

bool on() { return gMap != nullptr; }
bool isLog() { return gMap && !gBox; }

static bool open(const std::string& dir, const std::string& about, bool box) {
  gBox = box;
  gStart = wall();
  gDir = dir;
  gAbout = about;
  gPart = 0;
  gWait = Pending{};
  gSecond = 0;
  gInSecond = gLost = 0;
  const std::time_t t = (std::time_t)(gStart / 1000);
  char stem[40] = "";
  if (const std::tm* l = std::localtime(&t)) std::strftime(stem, sizeof stem, "%Y%m%d-%H%M%S", l);
  gStem = stem;
  gStem += "-" + std::to_string(gStart % 1000);
  if (!openFile()) return false;
  line("start", about);
  return true;
}

bool begin(const std::string& dir, const std::string& about) {
  if (isLog()) return true;
  end();
  return open(dir, about, false);
}

bool beginBox(const std::string& dir, const std::string& about) {
  if (gMap) return gBox;
  keepIn(dir);
  putAway(dir);
  return open(dir, about, true);
}

void keepIn(const std::string& dir) { gKeep = dir; }

std::string keep(const std::string& why) {
  if (!gMap || gKeep.empty()) return "";
  static std::map<std::string, uint64_t> last;
  const uint64_t now = wall();
  uint64_t& l = last[why];
  if (l && now >= l && now - l < 60000) return "";
  l = now;
  line("fault", why);
  std::string about = gAbout;
  const std::string lines = tail(gMap + sizeof(Head), head().used - sizeof(Head), about);
  return store(gKeep, why, now, about, lines);
}

void end() {
  if (!gMap) return;
  line("end", "closed");
  shutFile();
}

void line(std::string_view kind, std::string_view text) {
  if (!gMap) return;
  settle();
  if (gMap) write(ms(), kind, text);
}

void clean(std::string_view kind, const std::string& text) {
  if (gMap) line(kind, crash::without(text, crash::names ? crash::names() : std::vector<std::string>{}));
}

void merge(std::string_view kind, const std::string& id, const std::string& text) {
  if (!gMap) return;
  if (gWait.kind != kind || gWait.id != id) {
    settle();
    gWait.kind = kind;
    gWait.id = id;
    gWait.from = ms();
  }
  gWait.text = text;
  ++gWait.times;
}

std::string valuesOf(const std::vector<fm::Op>& ops) {
  std::vector<std::string> seen;
  std::string out;
  int more = 0;
  for (size_t i = ops.size(); i-- > 0;) {  // the newest first: a drag sets the same thing again and again
    if (ops.size() - i > 16) break;
    const fm::Op& o = ops[i];
    std::string p;
    for (const fm::Seg& s : o.p) p += (p.empty() ? "" : ".") + (s.isIndex ? std::to_string(s.i) : fm::keyText(s.k));
    if (std::find(seen.begin(), seen.end(), p) != seen.end()) continue;
    seen.push_back(p);
    if (seen.size() > 5) { ++more; break; }
    std::string v;
    char n[32];
    if (o.kind == fm::Op::Del || o.kind == fm::Op::Rm) v = "gone";
    else if (o.v.isNum()) { std::snprintf(n, sizeof n, "%.5g", o.v.num()); v = n; }
    else if (o.v.isBool()) v = o.v.boolean() ? "on" : "off";
    else if (o.v.isStr()) v = "(text)";
    else if (o.v.isArr()) v = "[" + std::to_string(o.v.size()) + "]";
    else if (o.v.isObj()) v = "{" + std::to_string(o.v.size()) + "}";
    else v = "none";
    out += (out.empty() ? "" : " ") + p + (o.kind == fm::Op::Ins ? "+" : "=") + v;
  }
  if (more) out += " ...";
  return out;
}

void edited(const std::string& label, double step, bool back, const std::vector<fm::Op>& ops) {
  if (!gMap) return;
  const std::string id = std::to_string(step) + (back ? "b" : "");
  static std::string gLabel, gClean;  // a drag comes here at every move with the same label
  if (gWait.kind != "edit" || gWait.id != id || gLabel != label) {
    gLabel = label;
    gClean = crash::without(label, crash::names ? crash::names() : std::vector<std::string>{});
  }
  merge("edit", id, back ? gClean + " | is the last step now" : gClean + " | " + valuesOf(ops));
}

Busy::Busy(const char* what) {
  if (!gMap || head().busy) return;  // off, or inside another one
  fWhat = what;
  fFrom = ms();
  head().busy = fFrom + 1;
}

Busy::~Busy() {
  if (!fWhat || !gMap) return;
  head().busy = 0;
  const uint32_t took = ms() - fFrom;
  if (took >= 100 && took < 0x7fffffff) {
    line("stall", std::to_string(took) + " ms in " + fWhat);
    if (took >= 3000) keep("frozen");
  }
}

}  // namespace fn::use
