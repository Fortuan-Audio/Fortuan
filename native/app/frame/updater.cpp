// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "frame/updater.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "frame/store.h"

extern "C" {
#include "monocypher-ed25519.h"
}

namespace fn::frame {

int compareVersions(const std::string& a, const std::string& b) {
  auto parts = [](const std::string& s) {
    std::vector<int> v;
    std::string cur;
    for (char c : s + ".") {
      if (c == '.') { v.push_back(cur.empty() ? 0 : std::atoi(cur.c_str())); cur.clear(); }
      else if (c >= '0' && c <= '9') cur += c;
    }
    return v;
  };
  auto x = parts(a), y = parts(b);
  for (size_t i = 0; i < std::max({x.size(), y.size(), (size_t)3}); ++i) {
    int d = (i < x.size() ? x[i] : 0) - (i < y.size() ? y[i] : 0);
    if (d) return d > 0 ? 1 : -1;
  }
  return 0;
}

std::vector<std::string> updateFeeds(const std::string& platform) {
  const std::string repo = "https://github.com/Fortuan421/Fortuan/releases/";
  // our own address first; a copy there that is behind does not hide a newer list on GitHub (tryFeed)
  std::vector<std::string> r = {"https://downloads.fortuan421.com/latest/fortuan-native-manifest.json"};
  if (platform.rfind("mac-", 0) == 0) r.push_back(repo + "download/update-lists/fortuan-native-manifest-mac.json");
  if (platform.rfind("win-", 0) == 0) r.push_back(repo + "download/update-lists/fortuan-native-manifest-win.json");
  if (platform.rfind("linux-", 0) == 0) r.push_back(repo + "download/update-lists/fortuan-native-manifest-linux.json");
  r.push_back(repo + "latest/download/fortuan-native-manifest.json");
  r.push_back("https://github.com/Audio-lab-DAW/Fortuan421/releases/latest/download/fortuan-native-manifest.json");  // the name before the rename
  // GitLab, which builds the releases: still there when GitHub is not (tools/native-app/gitlab_mirror.py)
  const std::string os = platform.substr(0, platform.find('-'));
  r.push_back("https://gitlab.com/api/v4/projects/90964595/packages/generic/updates/latest/fortuan-native-manifest-" + os + ".json");
  return r;
}

// ---- SHA-256 (FIPS 180-4)
namespace {
struct Sha {
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  uint8_t buf[64];
  size_t n = 0;
  uint64_t total = 0;
  static uint32_t rr(uint32_t x, int k) { return (x >> k) | (x << (32 - k)); }
  void block(const uint8_t* p) {
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
        0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
        0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
      uint32_t s0 = rr(w[i - 15], 7) ^ rr(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = rr(w[i - 2], 17) ^ rr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
      uint32_t t1 = hh + (rr(e, 6) ^ rr(e, 11) ^ rr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
      uint32_t t2 = (rr(a, 2) ^ rr(a, 13) ^ rr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  void add(const uint8_t* p, size_t len) {
    total += len;
    while (len) {
      size_t k = std::min(len, 64 - n);
      std::copy(p, p + k, buf + n);
      n += k; p += k; len -= k;
      if (n == 64) { block(buf); n = 0; }
    }
  }
  std::string done() {
    uint64_t bits = total * 8;
    uint8_t pad = 0x80;
    add(&pad, 1);
    uint8_t z = 0;
    while (n != 56) add(&z, 1);
    uint8_t l[8];
    for (int i = 0; i < 8; ++i) l[i] = uint8_t(bits >> (56 - 8 * i));
    add(l, 8);
    char out[65];
    for (int i = 0; i < 8; ++i) std::snprintf(out + i * 8, 9, "%08x", h[i]);
    return out;
  }
};
}  // namespace

std::string sha256Hex(const std::string& s) {
  Sha h;
  h.add((const uint8_t*)s.data(), s.size());
  return h.done();
}

bool sha256File(const std::string& path, std::string* hex) {
  std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
  if (!f) return false;
  Sha h;
  std::vector<char> b(1 << 16);
  while (f) {
    f.read(b.data(), b.size());
    h.add((const uint8_t*)b.data(), (size_t)f.gcount());
  }
  *hex = h.done();
  return true;
}

// ---- manifest

Manifest Manifest::parse(const Json& j, const std::string& platform) {
  Manifest m;
  if (j.type != Json::Obj) return m;
  const Json* src = &j;
  const char* alt = platform == "win-x64" ? "win" : platform == "mac-x64" ? "macx64" : platform == "linux-x64" ? "linux" : nullptr;
  if (alt) {  // Intel Mac, Windows and Linux read only their own block, never the Apple Silicon zip
    src = j.find(alt);
    if (!src || src->type != Json::Obj) return m;
  }
  m.version = j.get("version");
  m.notes = j.get("notes");
  m.changes = j.get("changes");
  m.date = j.get("date");
  m.build = (int)j.getNum("build");
  m.url = src->get("url", j.get("url"));
  m.sha256 = src->get("sha256", j.get("sha256"));
  m.size = src->getNum("size", j.getNum("size"));
  m.sig = src->get("sig");
  bool hex = m.sha256.size() == 64;
  for (char c : m.sha256) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) hex = false;
  m.valid = !m.version.empty() && !m.url.empty() && hex && m.size > 0;  // an incomplete manifest = "still being published"
  return m;
}

// ---- our seal

static std::vector<uint8_t> unbase64(const std::string& s) {
  std::vector<uint8_t> out;
  int bits = 0, have = 0;
  for (char c : s) {
    const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
    if (v < 0) continue;
    bits = (bits << 6 | v) & 0xffffff;
    have += 6;
    if (have >= 8) out.push_back(uint8_t(bits >> (have -= 8)));
  }
  return out;
}

std::string signedText(const Manifest& m, const std::string& platform) {
  char size[32];
  std::snprintf(size, sizeof size, "%.0f", m.size);
  return "fortuan-update-1\n" + platform + "\n" + m.version + "\n" + std::to_string(m.build) + "\n" + m.url + "\n" + m.sha256 + "\n" + size + "\n";
}

bool signedBy(const std::string& keyBase64, const Manifest& m, const std::string& platform) {
  const auto key = unbase64(keyBase64), sig = unbase64(m.sig);
  if (key.size() != 32 || sig.size() != 64) return false;
  const std::string text = signedText(m, platform);
  return crypto_ed25519_check(sig.data(), key.data(), (const uint8_t*)text.data(), text.size()) == 0;
}

// ---- updater

Updater::Updater(std::string cur, std::string plat, std::string dir, UpdateIO io)
    : fCur(std::move(cur)), fPlat(std::move(plat)), fDir(std::move(dir)), fIO(std::move(io)) {}

const char* Updater::stateName(State s) {
  static const char* n[] = {"idle", "checking", "up to date", "update available", "downloading", "preparing", "ready to install", "failed"};
  return n[s];
}

bool Updater::newer(const Manifest& m) const {
  const int d = compareVersions(m.version, fCur);
  return d > 0 || (d == 0 && fBuild > 0 && m.build > fBuild);  // the same version built again
}

void Updater::check(bool quiet) {
  if (fState == Checking) { fQuiet = fQuiet && quiet; return; }
  if (fState == Downloading || fState == Preparing || fState == Ready) return;
  fError.clear();
  fBack = false;
  fQuiet = quiet;
  if (!fIO.fetch || fFeeds.empty()) { if (!quiet) fail("No update feed is set"); return; }
  fSeen.clear();
  set(Checking);
  tryFeed(0);
}

// Every place is asked and the newest good answer wins: one that is behind never hides a newer one, a dead one costs only
// its time limit.
void Updater::tryFeed(size_t i, Manifest best) {
  if (i >= fFeeds.size()) {
    if (best.valid) acceptFeed(best);
    else if (!fError.empty()) set(UpToDate);
    else if (fQuiet) set(Idle);
    else fail("Could not reach the update page. Are you online?");
    return;
  }
  fIO.fetch(fFeeds[i], [this, i, best](bool ok, std::string body) {
    bool parsed = false;
    Json j = ok ? Json::parse(body, &parsed) : Json();
    if (!parsed) { tryFeed(i + 1, best); return; }
    Manifest m = Manifest::parse(j, fPlat);
    if (!m.valid || !fromOrigin(m.url) || (!fKey.empty() && !signedBy(fKey, m, fPlat))) {
      fError = "New version is still being published";
      tryFeed(i + 1, best);
      return;
    }
    fSeen.push_back(m);
    const int d = best.valid ? compareVersions(m.version, best.version) : 1;
    tryFeed(i + 1, d > 0 || (d == 0 && m.build > best.build) ? m : best);
  });
}

void Updater::acceptFeed(const Manifest& m) {
  fError.clear();
  fTop = fMan = m;
  lastCheck = (double)std::time(nullptr);
  if (onChecked) onChecked();
  const bool found = newer(fMan);
  fNewest = found ? fMan.label() : "";
  set(found ? Available : UpToDate);
  if (found && fQuiet && onFound) onFound();
}

void Updater::download(bool go) {
  if (fState != Available) return;
  stay();
  fGoing = go;
  fSelf = false;
  start();
}

void Updater::fetchBySelf() {
  if (fState != Available) return;
  stay();
  fSelf = true;
  start();
}

void Updater::goOn() {
  if (!fHeld || !waitFor().empty()) return;
  fHeld = false;
  verify();
}

void Updater::takeOver(const Manifest& m, const std::string& payload) {
  if ((fState != Idle && fState != UpToDate) || !newer(m)) return;
  fMan = m;
  fPayload = payload;
  fBack = false;
  fSelf = true;
  set(Ready);
}

void Updater::measure() {
  if (fMeasured || !fIO.appSize) return;
  fMeasured = true;
  auto work = [this, size = fIO.appSize]() -> std::function<void()> {
    const double b = size();
    return [this, b] { fAppSize = b; if (onChange) onChange(); };
  };
  if (fIO.background) fIO.background(work);
  else work()();
}

void Updater::findOlder() {
  if (fOlderState == Asking) return;
  fOlder.clear();
  if (!fIO.fetch || fOlderFeed.empty()) { fOlderState = NoAnswer; if (onChange) onChange(); return; }
  fOlderState = Asking;
  if (onChange) onChange();
  tryOlder(false);
}

void Updater::tryOlder(bool fallback) {
  fIO.fetch(fallback ? fOlderFallback : fOlderFeed, [this, fallback](bool ok, std::string body) {
    bool parsed = false;
    Json j = ok ? Json::parse(body, &parsed) : Json();
    const Json* v = parsed && j.type == Json::Obj ? j.find("versions") : nullptr;
    const bool listed = v && v->type == Json::Arr;
    if (listed)
      for (auto& e : v->a) {
        Manifest m = Manifest::parse(e, fPlat);
        if (m.valid && fromOrigin(m.url) && compareVersions(m.version, fCur) < 0) fOlder.push_back(std::move(m));
      }
    if (!fallback && fOlder.empty() && !fOlderFallback.empty()) {
      tryOlder(true);
      return;
    }
    fOlderState = listed ? Listed : NoAnswer;
    std::stable_sort(fOlder.begin(), fOlder.end(), [](const Manifest& a, const Manifest& b) { return compareVersions(a.version, b.version) > 0; });
    if (onChange) onChange();
  });
}

void Updater::revert(const Manifest& m) {
  if (fState == Checking || fState == Downloading || fState == Preparing || !m.valid) return;
  fMan = Manifest(m);
  fBack = true;
  fSelf = false;
  stay();
  fError.clear();
  start();
}

void Updater::cancelRevert() {
  if (!fBack || fState != Ready) return;
  fBack = fArmed = false;
  fError.clear();
  set(Idle);
}

void Updater::arm() {
  fArmed = true;
  if (fBack && onRevert) onRevert(!fNewest.empty() ? fNewest : fCur + (fBuild ? " (build " + std::to_string(fBuild) + ")" : ""));
}

void Updater::disarm() {
  if (fArmed && fBack && onRevert) onRevert("");
  fArmed = false;
}

// Only map an allowed GitHub release URL. Keep the published URL intact for retries.
static std::string releasePath(const std::string& url) {
  const std::string github = "https://github.com/", marker = "/releases/download/";
  if (url.rfind(github, 0) != 0 || url.find_first_of("?#") != std::string::npos) return {};
  const auto owner = url.find('/', github.size());
  if (owner == std::string::npos || owner == github.size()) return {};
  const auto repo = url.find('/', owner + 1);
  if (repo == std::string::npos || repo == owner + 1 || url.compare(repo, marker.size(), marker) != 0) return {};
  const auto path = url.substr(repo + marker.size());
  const auto slash = path.find('/');
  if (slash == std::string::npos || !slash || slash + 1 == path.size() || path.find('/', slash + 1) != std::string::npos) return {};
  return path;
}

void Updater::start() {
  if (!fIO.download || !fromOrigin(fMan.url) || !whyNot().empty()) return;
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::u8path(fDir + "/updates"), ec);
  const size_t dot = fMan.url.find_last_of('.');
  std::string ext = dot == std::string::npos ? "" : fMan.url.substr(dot);
  if (ext.size() > 6) ext.clear();
  fFile = fDir + "/updates/Fortuan-Native-" + fMan.version + ext;
  // our server first, then where the list says, then the other places that named this very file
  std::vector<std::string> from;
  auto add = [&](const std::string& u) {
    if (std::find(from.begin(), from.end(), u) == from.end()) from.push_back(u);
  };
  const auto path = fServer.empty() ? std::string() : releasePath(fMan.url);
  if (!path.empty()) add(fServer + path);
  add(fMan.url);
  for (const auto& m : fSeen)
    if (m.sha256 == fMan.sha256) add(m.url);
  fMore.assign(from.begin() + 1, from.end());
  downloadFrom(from.front());
}

bool Updater::retryDownload() {
  if (fMore.empty()) return false;
  const std::string next = fMore.front();
  fMore.erase(fMore.begin());
  downloadFrom(next);
  return true;
}

void Updater::downloadFrom(const std::string& url) {
  fShare = 0;
  set(Downloading);
  fIO.download(url, fFile,
               [this](double share) {
                 if (fState != Downloading) return;
                 fShare = std::clamp(share, 0.0, 1.0);
                 if (onChange) onChange();
               },
               [this](bool ok, std::string err) {
                 if (!ok && retryDownload()) return;
                 if (!ok) { fail("Download did not finish" + (err.empty() ? "." : ": " + err)); return; }
                 fHeld = fSelf && !waitFor().empty();  // unpacking and the trial start would take power from the song
                 set(Preparing);
                 if (!fHeld) verify();
                 else if (onHeld) onHeld();
               });
}

// size and checksum, then unpacking and the trial start: all on the worker
void Updater::verify() {
  auto work = [this, file = fFile, man = fMan, prepare = fIO.prepare]() -> std::function<void()> {
    std::error_code ec;
    const auto p = std::filesystem::u8path(file);
    std::string hex, why, payload;
    if ((double)std::filesystem::file_size(p, ec) != man.size || ec) why = "The downloaded file has the wrong size, so it was not used.";
    else if (!sha256File(file, &hex) || hex != man.sha256) why = "The downloaded file failed the check, so it was not used.";
    const bool wrongFile = !why.empty();
    if (!wrongFile && prepare && !prepare(file, man, &payload, &why) && why.empty()) why = "Update could not be unpacked.";
    if (!why.empty() || prepare) std::filesystem::remove(p, ec);  // refused, or unpacked: the zip is not needed any more
    return [this, why, payload, wrongFile] {
      if (wrongFile && retryDownload()) return;
      if (!why.empty()) { fail(why); return; }
      fPayload = payload;
      set(Ready);
      if (onReady) onReady();
    };
  };
  if (fIO.background) fIO.background(work);
  else work()();
}

void Updater::installNow() {
  if (fState != Ready) return;
  if (fIO.notNow) {
    fError = fIO.notNow();
    if (!fError.empty()) { if (onChange) onChange(); return; }
  }
  stay();  // asked once: when the app does not close after all, only another click tries again
  if (onChange) onChange();
  if (fIO.beforeInstall) fIO.beforeInstall();
  arm();
  if (fIO.quit) fIO.quit();
  else closing();
}

void Updater::closing(bool bySelf, bool systemEnds) {
  const bool asked = std::exchange(fArmed, false);
  if (!asked && !(bySelf && installsOnClose())) return;
  if (!asked && systemEnds) {
    if (fIO.keep) fIO.keep(fPayload, fMan);
    return;
  }
  if (fIO.install) fIO.install(fPayload, fMan.label(), asked);
}

std::vector<std::string> Updater::newSince() const {
  std::vector<std::string> r;
  std::istringstream is(fMan.changes.empty() ? fMan.notes : fMan.changes);
  for (std::string l; std::getline(is, l);) {
    size_t i = l.find_first_not_of('v');
    std::string rest = l.substr(i == std::string::npos ? 0 : i);
    std::string ver = rest.substr(0, rest.find_first_of(" :"));
    if (!ver.empty() && ver[0] >= '0' && ver[0] <= '9' && compareVersions(ver, fCur) > 0) r.push_back(l);
  }
  return r;
}

}  // namespace fn::frame
