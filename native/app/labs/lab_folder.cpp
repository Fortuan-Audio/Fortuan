// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "labs/lab_folder.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace fn::labs {
namespace {
fs::path at(const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }
std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::ostringstream s;
  if (f) s << f.rdbuf();
  return s.str();
}
}  // namespace

LabFolder::LabFolder(const std::string& settingsDir, const std::string& id) : fDir(settingsDir + "/labs/" + id) {}

bool LabFolder::ready() const {
  std::error_code e;
  return fs::is_regular_file(at(fDir + "/site/index.html"), e);
}

std::string LabFolder::file(const std::string& path) const {
  std::string p = path;
  while (!p.empty() && p[0] == '/') p.erase(0, 1);
  if (p.empty()) p = "index.html";
  if (p.find('\\') != std::string::npos || p.find(':') != std::string::npos) return {};
  std::istringstream parts(p);
  for (std::string s; std::getline(parts, s, '/');) if (s.empty() || s[0] == '.') return {};
  return fDir + "/site/" + p;
}

std::string LabFolder::in() const { return read(at(fDir + "/in.json")); }

std::vector<std::string> LabFolder::out() const {
  std::vector<fs::path> l;
  std::error_code e;
  for (fs::directory_iterator i(at(fDir + "/out"), e), end; !e && i != end; i.increment(e))
    if (i->path().extension() == ".json") l.push_back(i->path());
  std::sort(l.begin(), l.end());
  std::vector<std::string> r;
  for (auto& p : l) if (std::string s = read(p); !s.empty()) r.push_back(std::move(s));
  return r;
}

bool LabFolder::put(const std::string& text) {
  std::error_code e;
  fs::create_directories(at(fDir + "/out"), e);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
  char name[64];
  std::snprintf(name, sizeof name, "%014lld-%04d", (long long)ms, ++fCount % 10000);
  const std::string to = fDir + "/out/" + name;
  {
    std::ofstream f(at(to + ".part"), std::ios::binary);
    f << text;
    if (!f.flush()) return false;
  }
  fs::rename(at(to + ".part"), at(to + ".json"), e);
  if (!e && onPut) onPut(text);
  return !e;
}

bool LabFolder::changed() {
  std::error_code e;
  std::string s;
  if (auto t = fs::last_write_time(at(fDir + "/in.json"), e); !e) s += std::to_string((long long)t.time_since_epoch().count());
  s += '/';
  if (auto t = fs::last_write_time(at(fDir + "/out"), e); !e) s += std::to_string((long long)t.time_since_epoch().count());
  if (s == fStamp) return false;
  fStamp = s;
  return true;
}

std::function<void(const std::string&)> LabFolder::onPut;

double LabFolder::linkAge() const {
  std::error_code e;
  const auto t = fs::last_write_time(at(fDir + "/link.txt"), e);
  if (e) return -1;
  return std::max(0.0, std::chrono::duration<double>(fs::file_time_type::clock::now() - t).count());
}

std::string LabFolder::mime(const std::string& path) {
  const size_t dot = path.rfind('.');
  const std::string x = dot == std::string::npos ? "" : path.substr(dot + 1);
  static const char* const k[][2] = {{"html", "text/html"}, {"js", "text/javascript"}, {"css", "text/css"}, {"json", "application/json"}, {"txt", "text/plain"},
                                     {"mp3", "audio/mpeg"}, {"wav", "audio/wav"}, {"flac", "audio/flac"}, {"jpg", "image/jpeg"}, {"png", "image/png"},
                                     {"webp", "image/webp"}, {"svg", "image/svg+xml"}, {"woff2", "font/woff2"}, {"mp4", "video/mp4"}};
  for (auto& m : k) if (x == m[0]) return m[1];
  return "application/octet-stream";
}

}  // namespace fn::labs
