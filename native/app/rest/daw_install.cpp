// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Bridge puts itself where other DAWs look. The app carries the plug-ins in "daw-bridge" (Mac: in its Resources, else
// beside the program); at start they go into the user's own plug-in folders, only when they differ. No installer, no password.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <thread>

#include "rest/daw_install.h"

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace fn::rest {
namespace {
namespace fs = std::filesystem;

fs::path programFolder() {
  std::error_code ec;
#if defined(_WIN32)
  wchar_t b[4096];
  const DWORD n = GetModuleFileNameW(nullptr, b, 4096);
  return n && n < 4096 ? fs::path(b).parent_path() : fs::path();
#elif defined(__APPLE__)
  char b[4096];
  uint32_t n = sizeof b;
  return _NSGetExecutablePath(b, &n) == 0 ? fs::weakly_canonical(b, ec).parent_path() : fs::path();
#else
  return fs::read_symlink("/proc/self/exe", ec).parent_path();
#endif
}

fs::path envPath(const char* name) {
#if defined(_WIN32)
  const std::wstring w(name, name + std::string(name).size());
  const wchar_t* v = _wgetenv(w.c_str());
#else
  const char* v = std::getenv(name);
#endif
  return v && *v ? fs::path(v) : fs::path();
}

bool same(const fs::path& a, const fs::path& b) {
  std::error_code ec;
  const auto n = fs::file_size(a, ec);
  if (ec || fs::file_size(b, ec) != n || ec) return false;
  std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
  return x && y && std::equal(std::istreambuf_iterator<char>(x), {}, std::istreambuf_iterator<char>(y));
}

void put(const fs::path& from, const fs::path& to) {  // a file, or a bundle file by file
  std::error_code ec;
  if (fs::is_directory(from, ec)) {
    for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) put(it->path(), to / it->path().filename());
    return;
  }
  if (same(from, to)) return;
  fs::create_directories(to.parent_path(), ec);
  fs::remove(to, ec);  // a new file, never written over: a DAW may have the old one loaded
  fs::copy_file(from, to, ec);  // refused (Windows, while a DAW has it): the next start tries again
}

}  // namespace

void installBridgePlugins() {
  fs::path from = programFolder();
  if (from.empty()) return;
#if defined(__APPLE__)
  from = from.parent_path() / "Resources";
#endif
  from /= "daw-bridge";
  std::error_code ec;
  if (!fs::is_directory(from, ec)) return;  // a build without them (and every test program)
#if defined(_WIN32)
  const fs::path base = envPath("LOCALAPPDATA");
  if (base.empty()) return;
  const fs::path vst = base / "Programs" / "Common" / "VST3", clap = base / "Programs" / "Common" / "CLAP";
#else
  const fs::path home = envPath("HOME");
  if (home.empty()) return;
#if defined(__APPLE__)
  const fs::path vst = home / "Library/Audio/Plug-Ins/VST3", clap = home / "Library/Audio/Plug-Ins/CLAP";
#else
  const fs::path vst = home / ".vst3", clap = home / ".clap";
#endif
#endif
  // kept and joined when the app closes, so the copy is never cut off half done
  static struct Copy { std::thread t; ~Copy() { if (t.joinable()) t.join(); } } copy;
  if (copy.t.joinable()) return;
  copy.t = std::thread([from, vst, clap] {
    std::error_code e;
    if (fs::exists(from / "FortuanBridge.vst3", e)) put(from / "FortuanBridge.vst3", vst / "FortuanBridge.vst3");
    if (fs::exists(from / "Fortuan Bridge.clap", e)) put(from / "Fortuan Bridge.clap", clap / "Fortuan Bridge.clap");
  });
}

}  // namespace fn::rest
