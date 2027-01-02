// Fortuan Native: see client.h.
#include "community/client.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>

#include "core/safe_text.h"
#include "samples/library.h"

namespace fn::community {
using frame::Json;
namespace fs = std::filesystem;
namespace {
constexpr const char* kKey = "fortuan.session";  // as account/client.cpp keeps it
constexpr const char* kLevels = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";  // waves.js

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
std::string lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
std::string ending(const std::string& name) {
  const size_t dot = name.find_last_of('.');
  return dot == std::string::npos ? "" : lower(name.substr(dot + 1));
}

struct Answer {
  int status = 0;
  std::string body;
  Json json;
  Trouble trouble = Trouble::None;
};
// the key only ever goes to https, or to a server on this computer (tests)
Answer ask(ai::Http& http, ai::KeyStore* keys, const std::string& server, const std::string& method, const std::string& path,
           const std::string& body = {}, const std::string& type = {}, bool json = true) {
  Answer a;
  const std::string key = keys ? keys->get(kKey) : "";
  if (key.empty()) { a.trouble = Trouble::SignedOut; return a; }
  if (server.rfind("https://", 0) != 0 && server.rfind("http://127.0.0.1", 0) != 0) { a.trouble = Trouble::Away; return a; }
  ai::HttpRequest r;
  r.method = method;
  r.url = server + "/api/community/" + path;
  r.timeoutS = 30;
  r.body = body;
  r.allowCookies = false;
  if (!type.empty()) r.headers.push_back({"Content-Type", type});
  r.headers.push_back({"Authorization", "Bearer " + key});
  ai::HttpResponse res = http.send(r);
  a.status = res.status;
  a.body = std::move(res.body);
  bool ok = false;
  if (json || a.status / 100 != 2) a.json = Json::parse(a.body, &ok);
  if (a.status == 401) a.trouble = Trouble::SignedOut;
  else if (a.status == 403) a.trouble = Trouble::Closed;
  else if (a.status == 404 && !ok) a.trouble = Trouble::NotThere;  // a server without a community yet
  else if (a.status == 0 || a.status >= 500 || (json && !ok)) a.trouble = Trouble::Away;
  return a;
}
// one short line for something that was to be written or fetched
std::string saidOf(const Answer& a) {
  if (a.status / 100 == 2 && a.trouble == Trouble::None) return {};
  if (a.trouble == Trouble::SignedOut) return "Signed out. Sign in again";
  const std::string e = clean(a.json.get("error"));
  if (!e.empty()) return utf8::cut(e, 120);
  if (a.trouble == Trouble::NotThere) return "Community is not online yet";
  return a.status ? "Did not go through. Try again" : "No connection. Try again";
}
}  // namespace

std::string clean(const std::string& s, bool lines) {
  std::string o;
  o.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    const unsigned char c = (unsigned char)s[i];
    if (c < 0x20 || c == 0x7f) {
      if (c == '\n' && lines) o += '\n';
      else if (c == '\n' || c == '\t') o += ' ';
      continue;
    }
    // U+202A..202E and U+2066..2069 turn the reading direction around: a file name could show another ending than it has
    if (c == 0xE2 && i + 2 < s.size()) {
      const unsigned char b = (unsigned char)s[i + 1], d = (unsigned char)s[i + 2];
      if ((b == 0x80 && d >= 0xAA && d <= 0xAE) || (b == 0x81 && d >= 0xA6 && d <= 0xA9)) { i += 2; continue; }
    }
    o += (char)c;
  }
  return o;
}

bool goodId(const std::string& id) {
  if (id.size() < 10 || id.size() > 60) return false;
  for (unsigned char c : id)
    if (!std::isalnum(c) && c != '-' && c != '_') return false;
  return true;
}

bool isAudio(const std::string& name) {
  const std::string e = ending(name);
  return e == "wav" || e == "flac" || e == "mp3" || e == "ogg" || e == "m4a" || e == "aif" || e == "aiff";
}

std::string safeFile(const std::string& name) {
  std::string s;
  for (char c : clean(name))
    s += std::strchr("/\\:*?\"<>|", c) ? '_' : c;
  while (!s.empty() && (s.front() == '.' || s.front() == ' ')) s.erase(s.begin());
  while (!s.empty() && (s.back() == '.' || s.back() == ' ')) s.pop_back();
  const std::string e = ending(s);
  if (!isAudio(s) && e != "421" && e != "json" && e != "mid" && e != "fxp" && e != "vstpreset") return {};
  std::string stem = s.substr(0, s.size() - e.size() - 1);
  if (stem.size() > 80) {  // never half a sign
    size_t n = 80;
    while (n > 0 && ((unsigned char)stem[n] & 0xC0) == 0x80) --n;
    stem.resize(n);
  }
  std::string base = lower(stem.substr(0, stem.find('.')));
  const bool device = base == "con" || base == "prn" || base == "aux" || base == "nul" ||
                      (base.size() == 4 && (base.rfind("com", 0) == 0 || base.rfind("lpt", 0) == 0) && std::isdigit((unsigned char)base[3]));
  if (stem.empty() || device) stem = "Shared " + stem;
  return stem + "." + e;
}

std::string safeLink(const std::string& url) {
  if (url.size() > 500 || lower(url.substr(0, 8)) != "https://") return {};
  for (unsigned char c : url)
    if (c <= 0x20 || c >= 0x7f || c == '"' || c == '\\' || c == '<' || c == '>') return {};
  const std::string host = url.substr(8, url.find_first_of("/?#", 8) == std::string::npos ? std::string::npos : url.find_first_of("/?#", 8) - 8);
  if (host.empty() || host.find('@') != std::string::npos) return {};
  return url;
}
std::string linkHost(const std::string& url) {
  const std::string u = safeLink(url);
  if (u.empty()) return {};
  const size_t end = u.find_first_of("/?#", 8);
  return u.substr(8, end == std::string::npos ? std::string::npos : end - 8);
}

std::vector<std::pair<float, float>> waveOf(const std::string& peaks) {
  std::vector<std::pair<float, float>> out;
  if (peaks.size() < 4 || peaks.size() > 1600 || peaks.size() % 2) return out;
  auto level = [](char c, bool& ok) {
    const char* p = c ? std::strchr(kLevels, c) : nullptr;
    if (!p) ok = false;
    return p ? 1.f - (float)(p - kLevels) / 31.5f : 0.f;
  };
  bool ok = true;
  for (size_t i = 0; i + 1 < peaks.size(); i += 2) out.push_back({level(peaks[i], ok), level(peaks[i + 1], ok)});
  if (!ok) out.clear();
  return out;
}

bool readPreview(const std::string& w, Sound& out) {
  auto u32 = [&](size_t i) { return (uint32_t)(unsigned char)w[i] | (uint32_t)(unsigned char)w[i + 1] << 8 | (uint32_t)(unsigned char)w[i + 2] << 16 | (uint32_t)(unsigned char)w[i + 3] << 24; };
  auto u16 = [&](size_t i) { return (unsigned)(unsigned char)w[i] | (unsigned)(unsigned char)w[i + 1] << 8; };
  if (w.size() < 44 || w.size() > kPreview || w.compare(0, 4, "RIFF") || w.compare(8, 4, "WAVE")) return false;
  unsigned ch = 0;
  uint32_t rate = 0;
  for (size_t at = 12; at + 8 <= w.size();) {
    const uint32_t n = u32(at + 4);
    const size_t body = at + 8, left = w.size() - body;
    if (!w.compare(at, 4, "fmt ")) {
      if (n < 16 || left < 16 || u16(body) != 1 || u16(body + 14) != 16) return false;
      ch = u16(body + 2);
      rate = u32(body + 4);
    } else if (!w.compare(at, 4, "data")) {
      if (ch < 1 || ch > 2 || rate < 8000 || rate > 96000) return false;
      const size_t frames = std::min<size_t>(std::min<size_t>(n, left) / (2 * ch), (size_t)rate * 30);
      if (!frames) return false;
      out = Sound();
      out.rate = rate;
      out.L.resize(frames);
      if (ch == 2) out.R.resize(frames);
      for (size_t f = 0; f < frames; ++f) {
        out.L[f] = (float)(int16_t)u16(body + f * 2 * ch) / 32768.f;
        if (ch == 2) out.R[f] = (float)(int16_t)u16(body + f * 2 * ch + 2) / 32768.f;
      }
      return true;
    }
    if (n > left) return false;
    at = body + n + (n & 1);
  }
  return false;
}

Preview makePreview(const std::vector<float>& L, const std::vector<float>& R, double rate) {
  Preview p;
  const size_t n = L.size();
  if (n < 2 || !(rate >= 8000)) return p;
  std::vector<float> mix(n);
  for (size_t i = 0; i < n; ++i) {
    const float v = R.size() == n ? 0.5f * (L[i] + R[i]) : L[i];
    mix[i] = std::isfinite(v) ? v : 0.f;
  }
  const size_t points = std::min<size_t>(400, n);
  const double step = (double)n / (double)points;
  std::vector<double> energy(points);
  auto level = [](float v) { return kLevels[std::clamp((int)std::lround(31.5 - v * 31.5), 0, 63)]; };
  for (size_t q = 0; q < points; ++q) {
    float hi = 0, lo = 0;
    double e = 0;
    for (size_t i = (size_t)(q * step), end = std::min(n, (size_t)((q + 1) * step)); i < end; ++i) {
      hi = std::max(hi, mix[i]);
      lo = std::min(lo, mix[i]);
      e += (double)mix[i] * mix[i];
    }
    p.peaks += level(hi);
    p.peaks += level(lo);
    energy[q] = e;
  }
  const size_t want = (size_t)(15 * rate), wide = std::max<size_t>(1, (size_t)std::lround(want / step));
  size_t best = 0;
  double sum = 0, most = -1;
  for (size_t q = 0; q < points; ++q) {
    sum += energy[q] - (q >= wide ? energy[q - wide] : 0);
    if (sum > most) { most = sum; best = q + 1 >= wide ? q + 1 - wide : 0; }
  }
  const size_t from = std::min((size_t)(best * step), n > want ? n - want : 0), len = std::min(want, n - from);
  // to 32 kHz through a windowed sinc, so that nothing folds back into what is heard
  constexpr double kOut = 32000, kPi = 3.14159265358979323846;
  const double ratio = rate / kOut, cut = std::min(1.0, kOut / rate) * 0.95;
  const int half = (int)std::ceil(16 / cut);
  const size_t frames = std::max<size_t>(1, (size_t)(len / ratio));
  std::string& w = p.wav;
  auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) w += (char)(v >> (8 * i) & 255); };
  auto u16 = [&](uint32_t v) { for (int i = 0; i < 2; ++i) w += (char)(v >> (8 * i) & 255); };
  w.reserve(44 + frames * 2);
  w += "RIFF";
  u32((uint32_t)(36 + frames * 2));
  w += "WAVEfmt ";
  u32(16); u16(1); u16(1); u32((uint32_t)kOut); u32((uint32_t)kOut * 2); u16(2); u16(16);
  w += "data";
  u32((uint32_t)(frames * 2));
  for (size_t f = 0; f < frames; ++f) {
    const double at = (double)f * ratio;
    const long mid = (long)std::floor(at);
    double v = 0, total = 0;
    for (long k = mid - half + 1; k <= mid + half; ++k) {
      const double x = at - (double)k, t = x / half;
      if (t <= -1 || t >= 1) continue;
      const double s = x == 0 ? cut : std::sin(kPi * cut * x) / (kPi * x);
      const double win = 0.42 + 0.5 * std::cos(kPi * t) + 0.08 * std::cos(2 * kPi * t);
      total += s * win;
      if (k >= 0 && k < (long)len) v += s * win * mix[from + (size_t)k];
    }
    if (total != 0) v /= total;
    u16((uint16_t)(int16_t)std::lround(std::clamp(v, -1.0, 1.0) * 32767));
  }
  return p;
}

void Form::field(const std::string& name, const std::string& value) {
  if (boundary.empty()) {
    std::mt19937_64 g{std::random_device{}()};
    boundary = "fortuan" + std::to_string(g()) + std::to_string(g());
  }
  body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + name + "\"\r\n\r\n" + value + "\r\n";
}
void Form::file(const std::string& name, const std::string& filename, const std::string& bytes) {
  if (boundary.empty()) field("v", "1");
  std::string safe;
  for (char c : clean(filename))
    if (c != '"' && c != '\\' && c != '/') safe += c;
  body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + name + "\"; filename=\"" + safe +
          "\"\r\nContent-Type: application/octet-stream\r\n\r\n" + bytes + "\r\n";
}
void Form::end() { body += "--" + boundary + "--\r\n"; }

Client::Client(Setup s) : fS(std::move(s)) {
  if (fS.http) fHttp = fS.http();
  if (fS.keys) fKeys = fS.keys();
}

Client::~Client() {
  changed = nullptr;
  if (fHttp) fHttp->stop = true;
  fJobs.cancelAll();
}

void Client::run(std::function<std::function<void()>(ai::Jobs::Cancel)> work) {
  fJobs.run([this, work = std::move(work)](ai::Jobs::Cancel quit) -> std::function<void()> {
    if (auto ui = work(quit)) {
      fJobs.post(std::move(ui));
      if (fS.wake) fS.wake();
    }
    return {};
  });
}

void Client::forget() {
  ++fGen;
  fPages.clear();
}

const Client::Page& Client::want(const std::string& what, double now, double maxAge) {
  Page& p = fPages[what];
  if (!available()) { p.trouble = Trouble::Away; return p; }
  if (p.loading || (p.trouble != Trouble::None ? maxAge > 0 && now - p.at < 10 : p.have && now - p.at < maxAge)) return p;
  p.loading = true;
  const int asked = p.asked = ++fAsked, gen = fGen;
  run([this, http = fHttp, keys = fKeys, server = fS.server, what, now, asked, gen](ai::Jobs::Cancel) -> std::function<void()> {
    Answer a = ask(*http, keys.get(), server, "GET", what);
    return [this, a = std::move(a), what, now, asked, gen] {
      if (gen != fGen) return;
      auto it = fPages.find(what);
      if (it == fPages.end() || it->second.asked != asked) return;
      Page& p = it->second;
      p.loading = false;
      p.at = now;
      const bool gone = a.status == 404 && a.trouble == Trouble::None && what.rfind("post?", 0) == 0;  // deleted meanwhile
      p.trouble = a.status / 100 == 2 || gone || a.trouble != Trouble::None ? a.trouble : Trouble::NotThere;
      if (p.trouble == Trouble::None) { p.body = a.json; p.have = true; }
      else if (p.trouble != Trouble::Away) { p.body = Json(); p.have = false; }  // offline: what was fetched stays readable
      if (p.trouble == Trouble::SignedOut && fS.signedOut) fS.signedOut();
      if (changed) changed();
    };
  });
  return p;
}

void Client::send(const std::string& what, const Json& body, Done done) {
  if (!available()) { done("This copy of Fortuan cannot go online", Json()); return; }
  run([this, http = fHttp, keys = fKeys, server = fS.server, what, text = body.dump(), done = std::move(done)](ai::Jobs::Cancel) -> std::function<void()> {
    const Answer a = ask(*http, keys.get(), server, "POST", what, text, "application/json");
    return [this, a, done] {
      const std::string said = saidOf(a);
      if (said.empty()) forget();
      if (a.trouble == Trouble::SignedOut && fS.signedOut) fS.signedOut();
      done(said, a.json);
    };
  });
}

void Client::share(const Share& s, Done done) {
  if (!available()) { done("This copy of Fortuan cannot go online", Json()); return; }
  run([this, http = fHttp, keys = fKeys, server = fS.server, s, done = std::move(done)](ai::Jobs::Cancel quit) -> std::function<void()> {
    auto no = [done](std::string why) -> std::function<void()> { return [done, why] { done(why, Json()); }; };
    const std::string link = s.link.empty() ? "" : safeLink(s.link);
    if (!s.link.empty() && link.empty()) return no("Link must start with https://");
    Form f;
    f.field("title", s.title);
    f.field("about", s.about);
    f.field("link", link);
    if (!s.path.empty()) {
      const fs::path path = u8(s.path);
      const std::string name = str(path.filename());
      if (safeFile(name).empty()) return no("Share audio, MIDI, presets or .421 songs");
      std::error_code ec;
      const auto size = fs::file_size(path, ec);
      if (ec) return no("That file could not be read");
      Preview made;
      if (isAudio(name)) {  // made here, on this computer; ten minutes of a long file are looked at
        smp::Pcm pcm;
        std::string err;
        if (smp::decodeFile(s.path, pcm, 600, &err) && !quit) made = makePreview(pcm.L, pcm.ch > 1 ? pcm.R : std::vector<float>(), pcm.sr);
      }
      if (size > kFile && made.wav.empty() && link.empty()) return no("Over 2 MB: add a link to it in your cloud");
      if (size <= kFile) {
        std::ifstream in(path, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!in || bytes.empty() || bytes.size() > kFile) return no("That file could not be read");
        f.file("file", name, bytes);
      }
      if (!made.wav.empty()) {
        f.field("peaks", made.peaks);
        f.file("preview", "preview.wav", made.wav);
      }
    }
    f.end();
    if (quit) return {};
    const Answer a = ask(*http, keys.get(), server, "POST", "share", f.body, f.type());
    return [this, a, done] {
      const std::string said = saidOf(a);
      if (said.empty()) forget();
      if (a.trouble == Trouble::SignedOut && fS.signedOut) fS.signedOut();
      done(said, a.json);
    };
  });
}

void Client::preview(const std::string& id, std::function<void(std::shared_ptr<const Sound>, const std::string&)> done) {
  if (auto it = fSounds.find(id); it != fSounds.end()) { done(it->second, ""); return; }
  if (!available() || !goodId(id)) { done(nullptr, "No preview"); return; }
  run([this, http = fHttp, keys = fKeys, server = fS.server, id, done = std::move(done)](ai::Jobs::Cancel) -> std::function<void()> {
    const Answer a = ask(*http, keys.get(), server, "GET", "preview/" + id, {}, {}, false);
    std::string said = saidOf(a);
    auto sound = std::make_shared<Sound>();
    if (said.empty() && !readPreview(a.body, *sound)) said = "That preview could not be read";
    return [this, id, said, sound, done] {
      if (!said.empty()) { done(nullptr, said); return; }
      if (fSounds.size() >= 24) fSounds.clear();  // about 20 MB at most
      fSounds[id] = sound;
      done(sound, "");
    };
  });
}

void Client::fetch(const std::string& id, const std::string& name, const std::string& folder,
                   std::function<void(const std::string&, const std::string&)> done) {
  std::error_code ec;
  if (auto it = fFiles.find(id); it != fFiles.end() && fs::exists(u8(it->second), ec)) { done(it->second, ""); return; }
  const std::string safe = safeFile(name);
  if (!available() || !goodId(id) || safe.empty()) { done("", "That file cannot be fetched"); return; }
  run([this, http = fHttp, keys = fKeys, server = fS.server, id, safe, folder, done = std::move(done)](ai::Jobs::Cancel) -> std::function<void()> {
    const Answer a = ask(*http, keys.get(), server, "GET", "file/" + id, {}, {}, false);
    std::string said = saidOf(a), path;
    if (said.empty() && (a.body.empty() || a.body.size() > kFile)) said = "That file did not arrive whole";
    if (said.empty()) {
      std::error_code ec;
      const fs::path dir = u8(folder);
      fs::create_directories(dir, ec);
      const fs::path n = u8(safe);
      fs::path to = dir / n;
      for (int i = 2; fs::exists(to, ec) && i < 1000; ++i) to = dir / u8(str(n.stem()) + " " + std::to_string(i) + str(n.extension()));
      const fs::path part = dir / (id + ".part");
      std::ofstream out(part, std::ios::binary);
      out.write(a.body.data(), (std::streamsize)a.body.size());
      out.close();
      if (out && !fs::exists(to, ec)) fs::rename(part, to, ec);
      else ec = std::make_error_code(std::errc::io_error);
      if (ec) { fs::remove(part, ec); said = "Could not save the file"; }
      else path = str(to);
    }
    return [this, id, path, said, done] {
      if (!path.empty()) fFiles[id] = path;
      done(path, said);
    };
  });
}

}  // namespace fn::community
