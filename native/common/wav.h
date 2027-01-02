// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Minimal 32-bit float WAV reading and writing (task NM1 tests).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "wav64.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace al {
// The folder part of a file path, "." when there is none. Windows paths use '\\' (and may mix in '/'), so both count.
inline std::string pathDir(const std::string& p) {
    const size_t k = p.find_last_of("/\\");
    return k == std::string::npos ? std::string(".") : p.substr(0, k);
}
// fopen for UTF-8 paths: on Windows the narrow fopen reads the path in the ANSI code page, so a user name with accents fails.
inline FILE* fopenUtf8(const std::string& path, const char* mode) {
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    if (n > 0) {
        std::wstring w((size_t)n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], n);
        std::wstring m; for (const char* c = mode; *c; ++c) m += (wchar_t)*c;
        if (FILE* f = _wfopen(w.c_str(), m.c_str())) return f;
    }
#endif
    return fopen(path.c_str(), mode);
}
struct Wav {
    int sr = 48000, ch = 2;
    std::vector<float> data;  // interleaved
    size_t frames() const { return ch ? data.size() / ch : 0; }
};

inline bool wavRead(const std::string& path, Wav& w, std::string& err) {   // piece by piece into place: a long one is several GB
    FILE* f = fopenUtf8(path, "rb");
    if (!f) { err = "cannot open " + path; return false; }
    struct C { FILE* f; ~C() { fclose(f); } } closer{f};
    wav64::Info i;
    if (const char* e = wav64::find(f, i)) { err = e; return false; }
    if (i.sr < 1000 || i.sr > 3072000) { err = "the WAV file's sample rate cannot be used"; return false; }
    if (i.fmt != 3 || i.bits != 32) { err = "only 32-bit float WAV is supported"; return false; }
    w.ch = i.ch; w.sr = (int)i.sr;
    w.data.resize((size_t)(i.len / 4));
    if (fread(w.data.data(), 4, w.data.size(), f) != w.data.size()) { err = "short WAV file"; return false; }
    return true;
}

inline bool wavWrite(const std::string& path, const Wav& w) {
    FILE* f = fopenUtf8(path, "wb");
    if (!f) return false;
    uint8_t h[wav64::kRoom]; const uint32_t ch = (uint32_t)(w.ch > 0 ? w.ch : 1);
    fwrite(h, 1, wav64::head(h, (uint32_t)w.sr, ch, w.data.size() / ch, false), f);
    fwrite(w.data.data(), 4, w.data.size(), f);
    fclose(f); return true;
}
}  // namespace al
