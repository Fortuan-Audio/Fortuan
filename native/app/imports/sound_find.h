// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: finds a project's recording again: where the file said, beside the project, then by its name anywhere
// in the project's folder (a moved or copied project). Used by the Cubase and Logic readers.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

namespace fn::imports {

// what a sound file's own header says (0 = not known)
struct SoundInfo { double rate = 0; int channels = 0; };
inline SoundInfo soundInfo(const std::string& path) {
  std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
  std::string h(65536, '\0');
  f.read(h.data(), (std::streamsize)h.size());
  h.resize((size_t)(f.gcount() > 0 ? f.gcount() : 0));
  auto b = [&](size_t p, int n, bool big) {
    uint64_t v = 0;
    if (p + n > h.size()) return v;
    for (int i = 0; i < n; ++i) v = v << 8 | (uint8_t)h[p + (big ? i : n - 1 - i)];
    return v;
  };
  SoundInfo s;
  if (h.size() < 24) return s;
  const bool wav = h.compare(8, 4, "WAVE") == 0, aif = h.compare(8, 3, "AIF") == 0;
  if (wav || aif) for (size_t p = 12; p + 8 <= h.size();) {
    const size_t n = (size_t)b(p + 4, 4, aif);
    if (wav && h.compare(p, 4, "fmt ") == 0) { s.channels = (int)b(p + 10, 2, false); s.rate = (double)b(p + 12, 4, false); break; }
    if (aif && h.compare(p, 4, "COMM") == 0) {
      s.channels = (int)b(p + 8, 2, true);
      s.rate = std::ldexp((double)b(p + 18, 8, true), (int)(b(p + 16, 2, true) & 0x7fff) - 16383 - 63);
      break;
    }
    p += 8 + n + (n & 1);
  }
  if (h.compare(0, 4, "caff") == 0) if (const size_t p = h.find("desc"); p != std::string::npos) {
    const uint64_t v = b(p + 12, 8, true);
    std::memcpy(&s.rate, &v, 8);
    s.channels = (int)b(p + 36, 4, true);
  }
  return s;
}

struct SoundFinder {
  std::filesystem::path root;  // the project's folder
  std::map<std::string, std::string> seen;
  bool listed = false;
  std::string find(const std::string& saved, const std::string& name) {
    namespace fs = std::filesystem;
    auto U = [](const fs::path& p) { const auto s = p.generic_u8string(); return std::string(s.begin(), s.end()); };
    std::error_code ec;
    if (!saved.empty() && fs::is_regular_file(fs::u8path(saved), ec)) return saved;
    if (name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos) return "";
    for (const char* sub : {"Audio", "", "Media/Audio Files", "Audio Files"}) {
      const fs::path p = root / sub / fs::u8path(name);
      if (fs::is_regular_file(p, ec)) return U(p);
    }
    if (!listed) {
      listed = true;
      int left = 20000;  // a project in a big folder (Desktop, Downloads) must not walk the whole disk
      for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && left-- > 0; it.increment(ec)) {
        if (it.depth() >= 3) it.disable_recursion_pending();
        std::error_code e2;
        if (it->is_regular_file(e2)) seen.emplace(U(it->path().filename()), U(it->path()));
      }
    }
    const auto i = seen.find(name);
    return i == seen.end() ? "" : i->second;
  }
};

}  // namespace fn::imports
