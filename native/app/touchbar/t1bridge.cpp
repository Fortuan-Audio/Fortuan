// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "touchbar/t1bridge.h"

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

#include "include/core/SkCanvas.h"

extern char** environ;

namespace fn::tbar {
namespace {
enum : uint16_t { Hello = 1, RegisterBuffer = 2, SubmitFrame = 3, TapKeys = 4, SetScreen = 5, SetKeys = 6, HelloAck = 0x8001, Ack = 0x8002, Error = 0x8003, FrameReleased = 0x9001, InputFrame = 0x9002 };
enum : uint64_t { kFrames = 1, kInput = 2, kTaps = 4, kScreenLight = 8, kKeysLight = 16 };
constexpr size_t kHead = 16;
constexpr int kMostRects = 64;
constexpr double kLightEvery = 0.025;  // the service refuses a light that changes again within 20 ms
constexpr int kAnswer = 1500;  // ms without an answer: another program has the Touch Bar

double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Bytes {  // little-endian, as this computer is
  std::vector<uint8_t> b;
  template <class T> Bytes& put(T v) { const size_t n = b.size(); b.resize(n + sizeof v); std::memcpy(b.data() + n, &v, sizeof v); return *this; }
};
template <class T> T at(const uint8_t* p, size_t i) { T v; std::memcpy(&v, p + i, sizeof v); return v; }

struct Fd {
  int fd = -1;
  Fd() = default;
  explicit Fd(int f) : fd(f) {}
  ~Fd() { shut(); }
  Fd(const Fd&) = delete;
  Fd& operator=(const Fd&) = delete;
  void shut() { if (fd >= 0) ::close(fd); fd = -1; }
  void take(int f) { shut(); fd = f; }
  explicit operator bool() const { return fd >= 0; }
};

struct Buffer {
  uint32_t* px = nullptr;
  size_t bytes = 0;
  bool out = false;      // the service reads it
  uint32_t asked = 0;    // the number of the request that sent it
  ~Buffer() { if (px) ::munmap(px, bytes); }
};

// The last times of one kind, ms: the middle one and the worst say how the glass answers
struct Times {
  std::array<float, 64> ms{};
  uint32_t n = 0;
  void add(double v) { ms[n++ % ms.size()] = (float)v; }
  std::string say() const {
    const size_t m = std::min<size_t>(n, ms.size());
    if (!m) return "-";
    std::array<float, 64> s = ms;
    std::sort(s.begin(), s.begin() + (long)m);
    char b[48];
    std::snprintf(b, sizeof b, "%.1f ms (worst %.1f)", s[m / 2], s[m - 1]);
    return b;
  }
};
constexpr int kSmall = 12000;  // pixels: about one button
constexpr int kSweep = 24;     // pictures of each size measured once after the start

class T1Strip final : public Strip {
 public:
  explicit T1Strip(T1Options o) : fO(std::move(o)), fWake(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) {}
  ~T1Strip() override {
    fStop = true;
    poke();
    if (fThread.joinable()) fThread.join();
  }
  void start() override { fThread = std::thread([this] { run(); }); }
  SkISize size() const override { std::lock_guard<std::mutex> l(fMu); return fSize; }
  int connection() const override { return fCount; }
  bool dark() const override { return fDark; }
  bool has(Light w) const override { return fFeatures & (w == Light::Screen ? kScreenLight : kKeysLight); }
  float level(Light w) const override { return fLamp[(int)w].level; }
  void setLevel(Light w, float v) override {
    { std::lock_guard<std::mutex> l(fMu); lamp((int)w, v); }
    poke();
  }
  bool slide(const Slide* s) override {
    std::lock_guard<std::mutex> l(fMu);
    fSliding = s != nullptr;
    if (s) fSlide = *s, fSlideX = s->x0;
    return true;
  }
  void show(const SkPixmap& whole, const SkRegion& changed) override {
    {
      std::lock_guard<std::mutex> l(fMu);
      if (fSize.isEmpty() || whole.dimensions() != fSize) return;
      fPic.resize((size_t)fSize.width() * (size_t)fSize.height());
      SkRegion in(SkIRect::MakeSize(fSize));
      in.op(changed, SkRegion::kIntersect_Op);
      for (SkRegion::Iterator i(in); !i.done(); i.next()) {
        const SkIRect& r = i.rect();
        whole.readPixels(SkImageInfo::Make(r.size(), kBGRA_8888_SkColorType, kPremul_SkAlphaType), fPic.data() + (size_t)r.top() * (size_t)fSize.width() + (size_t)r.left(), (size_t)fSize.width() * 4, r.left(), r.top());
      }
      for (auto it = fLit.begin(); it != fLit.end();)  // the bar drew over a lit button: nothing to put back
        it = in.intersects(it->r) ? fLit.erase(it) : it + 1;
      if (fSliding) paintSlide(fSlide.line());  // the finger may be further than the bar knew when it drew
      fChanged.op(in, SkRegion::kUnion_Op);
    }
    poke();
  }
  void pressable(const std::vector<SkIRect>& r) override {
    std::lock_guard<std::mutex> l(fMu);
    fButtons = r;
  }
  std::vector<std::string> report() const override {
    std::lock_guard<std::mutex> l(fMu);
    if (fSize.isEmpty()) return {};
    std::vector<std::string> o{"Touch Bar picture   whole " + fWhole.say() + ", button " + fSmall.say()};
    o.push_back("Touch Bar fingers   " + (fGap.n ? "a report every " + fGap.say() : std::string("not touched yet")));
    return o;
  }
  bool take(Input& in) override {
    std::lock_guard<std::mutex> l(fMu);
    if (fIn.empty()) return false;
    in = std::move(fIn.front());
    fIn.pop_front();
    return true;
  }
  void key(int code) override { ask({TapKeys, Bytes().put<uint8_t>(1).put<uint8_t>(0).put<uint16_t>(0).put<uint16_t>((uint16_t)code).put<uint16_t>(0).put<uint32_t>(0).b}); }

 private:
  struct Ask { uint16_t type; std::vector<uint8_t> body; };
  void ask(Ask a) {
    { std::lock_guard<std::mutex> l(fMu); if (fSize.isEmpty()) return; fAsks.push_back(std::move(a)); }
    poke();
  }
  void poke() { const uint64_t one = 1; (void)!::write(fWake.fd, &one, sizeof one); }
  void said() { if (tell) tell(); }

  // ---- under fMu
  void paintSlide(const SkIRect& clip) {
    auto c = SkCanvas::MakeRasterDirect(SkImageInfo::Make(fSize, kBGRA_8888_SkColorType, kPremul_SkAlphaType), fPic.data(), (size_t)fSize.width() * 4);
    if (!c) return;
    c->clipIRect(clip);
    fSlide.paint(c.get(), fSlideX);
  }
  // What the eye sees as even steps is not even for the lamp: the square of it. The screen never goes out altogether
  void lamp(int w, float v) {
    Lamp& q = fLamp[w];
    q.level = v = std::clamp(v, 0.f, 1.f);
    q.want = v <= 0.004f ? (w == (int)Light::Screen ? 1 : 0) : std::max(1, (int)std::lround(v * v * 100));
  }
  struct Lit { std::vector<int> fingers; SkIRect r; std::vector<uint32_t> was; };
  // A new finger on a button lights it at once; the last one lifted before the bar drew anything, it is as it was again
  void light(const Input& in) {
    if (fPic.empty()) return;
    const size_t w = (size_t)fSize.width();
    const auto there = [&](int id) { return std::any_of(in.down.begin(), in.down.end(), [&](const Finger& f) { return f.id == id; }); };
    for (auto it = fLit.begin(); it != fLit.end();) {
      std::erase_if(it->fingers, [&](int id) { return !there(id); });
      if (!it->fingers.empty()) { ++it; continue; }
      const SkIRect& r = it->r;
      for (int y = r.top(), i = 0; y < r.bottom(); ++y, i += r.width()) std::memcpy(&fPic[(size_t)y * w + (size_t)r.left()], &it->was[(size_t)i], (size_t)r.width() * 4);
      fChanged.op(r, SkRegion::kUnion_Op);
      it = fLit.erase(it);
    }
    for (const Finger& f : in.down) {
      if (fDark || fSliding || std::find(fHeld.begin(), fHeld.end(), f.id) != fHeld.end()) continue;
      for (SkIRect r : fButtons) {
        if (f.x < (float)r.left() || f.x >= (float)r.right() || !r.intersect(SkIRect::MakeSize(fSize))) continue;
        const auto lit = std::find_if(fLit.begin(), fLit.end(), [&](const Lit& l) { return l.r == r; });
        if (lit != fLit.end()) { lit->fingers.push_back(f.id); break; }  // lit already: what was there is kept once
        Lit q{{f.id}, r, {}};
        for (int y = r.top(); y < r.bottom(); ++y)
          for (int x = r.left(); x < r.right(); ++x) {
            uint32_t& p = fPic[(size_t)y * w + (size_t)x];
            q.was.push_back(p);
            uint32_t o = p & 0xff000000u;
            for (int s = 0; s < 24; s += 8) o |= std::min(255u, ((p >> s) & 255u) + 38u) << s;
            p = o;
          }
        fChanged.op(r, SkRegion::kUnion_Op);
        fLit.push_back(std::move(q));
        break;
      }
    }
    fHeld.clear();
    for (const Finger& f : in.down) fHeld.push_back(f.id);
  }
  void follow(const Input& in) {  // the open slider goes with its finger
    if (!fSliding || fPic.empty()) return;
    for (const Finger& f : in.down) {
      if (f.id != fSlide.finger || f.x == fSlideX) continue;
      SkIRect r = fSlide.between(fSlideX, f.x);
      fSlideX = f.x;
      if (!r.intersect(SkIRect::MakeSize(fSize))) return;
      paintSlide(r);
      fChanged.op(r, SkRegion::kUnion_Op);
      if (fSlide.light >= 0) lamp(fSlide.light, fSlide.value(f.x));
    }
  }

  // ---- the thread
  static int number(const std::string& file) { int v = -1; std::ifstream(file) >> v; return v; }
  // the one folder there is, as T1Bridge looks for it
  void findLamps() {
    for (int w = 0; w < 2; ++w) {
      Lamp& q = fLamp[w];
      q.dir.clear();
      q.told = -1;
      std::error_code e;
      for (std::filesystem::directory_iterator i(fO.sys + (w ? "/leds" : "/backlight"), e), end; !e && i != end; i.increment(e)) {
        const std::string n = i->path().filename().string();
        if (!w || n == "kbd_backlight" || n.ends_with(":kbd_backlight")) q.dir = i->path().string();
      }
      q.most = q.dir.empty() ? 0 : number(q.dir + "/max_brightness");
    }
  }
  void readLamps() {  // somebody else may have changed them
    int now[2] = {-1, -1};
    for (int w = 0; w < 2; ++w) if (fLamp[w].most > 0) now[w] = number(fLamp[w].dir + "/brightness");
    std::lock_guard<std::mutex> l(fMu);
    for (int w = 0; w < 2; ++w) {
      Lamp& q = fLamp[w];
      if (now[w] < 0) { if (q.told < 0) q.level = 0.5f, q.told = q.want = 25; continue; }
      const double is = 100.0 * now[w] / q.most;
      if (q.told >= 0 && (q.want != q.told || std::fabs(is - q.told) < 1.5)) continue;
      q.level = (float)std::sqrt(std::min(1.0, is / 100));
      q.want = q.told = (int)std::lround(is);
    }
  }
  // sends what is due; ms until the next one is, -1 = nothing waits
  int sendLamps(bool& on) {
    int wait = -1;
    for (int w = 0; w < 2 && on; ++w) {
      Lamp& q = fLamp[w];
      int want;
      { std::lock_guard<std::mutex> l(fMu); want = q.want; }
      if (q.told == want || !has((Light)w)) continue;
      const double left = q.at + kLightEvery - now();
      if (left > 0) { const int ms = (int)(left * 1000) + 1; wait = wait < 0 ? ms : std::min(wait, ms); continue; }
      on = send(w ? SetKeys : SetScreen, Bytes().put<uint8_t>((uint8_t)want).b);
      { std::lock_guard<std::mutex> l(fMu); q.told = want; }
      q.at = now();
    }
    return wait;
  }
  bool send(uint16_t type, const std::vector<uint8_t>& body, int file = -1) {
    Bytes p;
    p.b = {'T', '1', 'H', 'W'};
    p.put<uint16_t>(1).put<uint16_t>(type).put<uint32_t>((uint32_t)body.size()).put<uint32_t>(++fAsked);
    p.b.insert(p.b.end(), body.begin(), body.end());
    iovec io{p.b.data(), p.b.size()};
    msghdr m{};
    m.msg_iov = &io;
    m.msg_iovlen = 1;
    alignas(cmsghdr) char extra[CMSG_SPACE(sizeof(int))] = {};
    if (file >= 0) {
      m.msg_control = extra;
      m.msg_controllen = sizeof extra;
      cmsghdr* c = CMSG_FIRSTHDR(&m);
      c->cmsg_level = SOL_SOCKET;
      c->cmsg_type = SCM_RIGHTS;
      c->cmsg_len = CMSG_LEN(sizeof(int));
      std::memcpy(CMSG_DATA(c), &file, sizeof file);
    }
    return ::sendmsg(fSock.fd, &m, MSG_NOSIGNAL) == (ssize_t)p.b.size();
  }
  // one packet: its type, 0 = nothing within ms or woken to stop, -1 = the connection is gone
  int receive(std::vector<uint8_t>& body, uint32_t& answers) {
    uint8_t b[4096];
    const ssize_t n = ::recv(fSock.fd, b, sizeof b, MSG_DONTWAIT);
    if (n < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
    if (n < (ssize_t)kHead || std::memcmp(b, "T1HW", 4) || at<uint16_t>(b, 4) != 1 || at<uint32_t>(b, 8) != (size_t)n - kHead) return -1;
    answers = at<uint32_t>(b, 12);
    body.assign(b + kHead, b + n);
    return at<uint16_t>(b, 6);
  }
  int await(std::vector<uint8_t>& body, uint32_t& answers, int ms) {
    const double end = now() + ms / 1000.0;
    while (!fStop) {
      if (const int t = receive(body, answers)) return t;
      const int left = (int)((end - now()) * 1000);
      if (left <= 0) return 0;
      pollfd p[2] = {{fSock.fd, POLLIN, 0}, {fWake.fd, POLLIN, 0}};
      ::poll(p, 2, left);
      if (p[1].revents) calm();
    }
    return -1;
  }
  void calm() { uint64_t n; (void)!::read(fWake.fd, &n, sizeof n); }

  bool dial() {
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (fO.socket.size() >= sizeof a.sun_path) return false;
    std::memcpy(a.sun_path, fO.socket.c_str(), fO.socket.size());
    fSock.take(::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
    return fSock && ::connect(fSock.fd, (sockaddr*)&a, sizeof a) == 0;
  }
  void askToLeave() {
    if (fO.leave.empty()) return;
    const char* arg[] = {"/bin/sh", "-c", fO.leave.c_str(), nullptr};
    pid_t pid = 0;
    if (::posix_spawn(&pid, arg[0], nullptr, nullptr, (char**)arg, environ) == 0) ::waitpid(pid, nullptr, 0);
  }

  // the first words: the service names the size. The lights are extras a computer may not have, so less is asked for each time
  bool greet(SkISize& size, uint32_t& most) {
    for (uint64_t lights : {kScreenLight | kKeysLight, (uint64_t)kKeysLight, (uint64_t)kScreenLight, (uint64_t)0}) {
      if (!dial()) return false;
      if (!send(Hello, Bytes().put<uint16_t>(1).put<uint16_t>(0).put<uint64_t>(kFrames | kInput | kTaps | lights).b)) return false;
      std::vector<uint8_t> b;
      uint32_t to = 0;
      int t = await(b, to, kAnswer);
      if (t == 0 && !fStop) {  // its line is long: somebody else is being served
        askToLeave();
        t = await(b, to, kAnswer);
      }
      if (t == Error && b.size() == 4 && at<uint32_t>(b.data(), 0) == 2) continue;  // not these lights
      if (t != HelloAck || b.size() != 20) return false;
      size = SkISize::Make((int)at<uint32_t>(b.data(), 4), (int)at<uint32_t>(b.data(), 8));
      most = at<uint32_t>(b.data(), 16);
      if (size.width() < 100 || size.width() > 10000 || size.height() < 10 || size.height() > 1000 || at<uint32_t>(b.data(), 12) != 1 || !most) return false;
      fFeatures = at<uint16_t>(b.data(), 0) >= 1 ? lights : 0;  // steps came with minor one
      return true;
    }
    return false;
  }
  bool buffers(SkISize size, uint32_t most) {
    fBufs.clear();
    const uint32_t stride = (uint32_t)size.width() * 4;
    const uint64_t bytes = (uint64_t)stride * (uint64_t)size.height();
    for (uint32_t i = 1; i <= std::min(1u, most); ++i) {
      Fd f(::memfd_create("fortuan-touchbar", MFD_CLOEXEC | MFD_ALLOW_SEALING));
      if (!f || ::ftruncate(f.fd, (off_t)bytes) || ::fcntl(f.fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL)) return false;
      void* m = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, f.fd, 0);
      if (m == MAP_FAILED) return false;
      auto b = std::make_unique<Buffer>();
      b->px = (uint32_t*)m;
      b->bytes = bytes;
      fBufs.push_back(std::move(b));
      if (!send(RegisterBuffer, Bytes().put<uint32_t>(i).put<uint32_t>(stride).put<uint64_t>(bytes).b, f.fd)) return false;
      std::vector<uint8_t> a;
      uint32_t to = 0;
      for (int t; (t = await(a, to, kAnswer)) != Ack;) if (t != InputFrame) return false;
    }
    return true;
  }
  // One picture is on its way at a time: sending it to the glass takes the service some milliseconds, and a second one that waits
  // there would be old when its turn comes. What changes meanwhile goes with the next.
  bool submit() {
    if (fBufs.empty() || fBufs[0]->out) return true;
    sweep();
    Buffer& b = *fBufs[0];
    Bytes list;
    uint32_t n = 0;
    {
      std::lock_guard<std::mutex> l(fMu);
      if (fChanged.isEmpty() || fPic.size() * 4 != b.bytes) return true;
      int rects = 0;
      for (SkRegion::Iterator i(fChanged); !i.done(); i.next()) ++rects;
      if (rects > kMostRects) fChanged.setRect(fChanged.getBounds());
      const size_t w = (size_t)fSize.width();
      fSentPx = 0;
      for (SkRegion::Iterator i(fChanged); !i.done(); i.next(), ++n) {
        const SkIRect& r = i.rect();
        fSentPx += r.width() * r.height();
        for (int y = r.top(); y < r.bottom(); ++y) std::memcpy(b.px + (size_t)y * w + (size_t)r.left(), fPic.data() + (size_t)y * w + (size_t)r.left(), (size_t)r.width() * 4);
        list.put<uint32_t>((uint32_t)r.left()).put<uint32_t>((uint32_t)r.top()).put<uint32_t>((uint32_t)r.width()).put<uint32_t>((uint32_t)r.height());
      }
      fSent.swap(fChanged);
      fChanged.setEmpty();
    }
    b.out = true;
    fSentAt = now();
    Bytes m;
    m.put<uint32_t>(1).put<uint64_t>(++fFrame).put<uint32_t>(n);
    m.b.insert(m.b.end(), list.b.begin(), list.b.end());
    const bool ok = send(SubmitFrame, m.b);
    b.asked = fAsked;
    return ok;
  }
  bool got(int type, const std::vector<uint8_t>& b, uint32_t to) {
    if (type == FrameReleased && b.size() == 12) {
      const uint32_t id = at<uint32_t>(b.data(), 0);
      if (id >= 1 && id <= fBufs.size()) {
        fBufs[id - 1]->out = false, fRefused = 0;
        std::lock_guard<std::mutex> l(fMu);
        if (fSentPx <= kSmall) fSmall.add((now() - fSentAt) * 1000);
        else if (fSentPx >= fSize.width() * fSize.height() * 9 / 10) fWhole.add((now() - fSentAt) * 1000);
      }
    } else if (type == Error) {  // refused, so it is ours again
      for (auto& q : fBufs) if (q->out && q->asked == to) {
        q->out = false;
        std::lock_guard<std::mutex> l(fMu);
        if (!fRefused++) fChanged.op(fSent, SkRegion::kUnion_Op);  // once more, not for ever
      }
    } else if (type == InputFrame && b.size() >= 12) {
      const size_t n = b[9];
      if (b.size() != 12 + n * 12) return false;
      Input in;
      in.fn = b[8];
      for (size_t i = 0; i < n; ++i) {
        const uint8_t* c = b.data() + 12 + i * 12;
        if (c[1]) in.down.push_back({c[0], (float)at<uint32_t>(c, 4), (float)at<uint32_t>(c, 8)});
      }
      if (fFingers && !in.down.empty() && b.size() >= 12) {  // how often a finger that stays is reported
        const double gap = (double)(at<uint64_t>(b.data(), 0) - fReported) / 1e6;
        std::lock_guard<std::mutex> l(fMu);
        if (gap > 0 && gap < 100) fGap.add(gap);
      }
      fReported = at<uint64_t>(b.data(), 0);
      if (!in.down.empty()) fSweepLeft = 0;  // a finger comes before any measuring
      if (in.down.size() > fFingers) readLamps();  // before the bar hears of the touch
      fFingers = in.down.size();
      {
        std::lock_guard<std::mutex> l(fMu);
        light(in);
        follow(in);
        // a finger that only moved: the newest place counts
        const auto same = [](const Input& p, const Input& q) {
          return p.fn == q.fn && std::equal(p.down.begin(), p.down.end(), q.down.begin(), q.down.end(), [](const Finger& f, const Finger& g) { return f.id == g.id; });
        };
        if (fIn.size() > 1 && same(fIn.back(), in) && same(fIn[fIn.size() - 2], in)) fIn.back() = std::move(in);
        else fIn.push_back(std::move(in));
      }
      said();
    }
    return true;
  }
  // Once, a moment after the start: the picture that is there is sent again, whole and as one button, to measure how long the
  // glass takes. Nothing of it can be seen.
  void sweep() {
    if (!fSweepLeft || now() < fSweepFrom) return;
    std::lock_guard<std::mutex> l(fMu);
    if (!fChanged.isEmpty() || fPic.empty() || fDark) return;
    fChanged.setRect(--fSweepLeft % 2 ? SkIRect::MakeSize(fSize) : SkIRect::MakeWH(std::min(fSize.width(), 140), fSize.height()));
  }
  void lookDark() {
    const bool d = !fO.darkFile.empty() && ::access(fO.darkFile.c_str(), F_OK) == 0;
    if (d != fDark.exchange(d)) said();
  }

  void serve() {
    SkISize size;
    uint32_t most = 0;
    if (!greet(size, most) || !buffers(size, most)) return;
    fServed = true;
    {
      std::lock_guard<std::mutex> l(fMu);
      fSize = size;
      fPic.clear();
      fChanged.setEmpty();
      fIn.clear();
      fAsks.clear();
      fSliding = false;
      fButtons.clear();
      fLit.clear();
      fHeld.clear();
      fWhole = fSmall = fGap = Times{};
    }
    fFingers = 0;
    fSweepLeft = fO.sweepAfter < 0 ? 0 : 2 * kSweep;
    fSweepFrom = now() + fO.sweepAfter;
    findLamps();
    readLamps();
    ++fCount;
    Fd notes(fO.darkFile.empty() ? -1 : ::inotify_init1(IN_CLOEXEC | IN_NONBLOCK));
    if (notes) ::inotify_add_watch(notes.fd, fO.darkFile.substr(0, fO.darkFile.rfind('/') + 1).c_str(), IN_CREATE | IN_DELETE | IN_MOVED_TO);
    lookDark();
    said();
    int wait = -1;
    for (bool on = true; on && !fStop;) {
      pollfd p[3] = {{fSock.fd, POLLIN, 0}, {fWake.fd, POLLIN, 0}, {notes.fd, POLLIN, 0}};
      int until = wait;
      if (const double left = fSweepFrom - now(); fSweepLeft && left > 0) until = until < 0 ? (int)(left * 1000) + 1 : std::min(until, (int)(left * 1000) + 1);
      ::poll(p, notes ? 3 : 2, until);
      if (p[1].revents) calm();
      if (notes && p[2].revents) {
        char junk[4096];
        while (::read(notes.fd, junk, sizeof junk) > 0) {}
        lookDark();
      }
      std::vector<uint8_t> b;
      uint32_t to = 0;
      for (int t; on && (t = receive(b, to)) != 0;) on = t > 0 && got(t, b, to);
      std::deque<Ask> asks;
      { std::lock_guard<std::mutex> l(fMu); asks.swap(fAsks); }
      for (auto& a : asks) on = on && send(a.type, a.body);
      on = on && submit();  // before the lights: the picture under the finger first
      wait = sendLamps(on);
    }
    { std::lock_guard<std::mutex> l(fMu); fSize = SkISize::MakeEmpty(); }
    if (!fStop) said();
  }
  // It may come later than Fortuan and may be started again: looked for at first often, then every half minute
  void run() {
    for (int wait = 500; !fStop; wait = std::min(30000, wait * 2)) {
      fServed = false;
      serve();
      fSock.shut();
      fBufs.clear();
      if (fServed) wait = 500;
      if (fStop) return;
      pollfd p{fWake.fd, POLLIN, 0};
      ::poll(&p, 1, wait);
      calm();
    }
  }

  struct Lamp {
    std::atomic<float> level{0};
    int want = 0, told = -1;  // percent for the service: asked for, sent. want under fMu
    int most = 0;             // the rest is the thread's own
    double at = 0;
    std::string dir;
  };
  Lamp fLamp[2];
  size_t fFingers = 0;
  int fRefused = 0;
  const T1Options fO;
  Fd fWake, fSock;
  std::vector<std::unique_ptr<Buffer>> fBufs;
  uint32_t fAsked = 0;
  uint64_t fFrame = 0;
  bool fServed = false;
  std::atomic<bool> fStop{false}, fDark{false};
  std::atomic<uint64_t> fFeatures{0};
  std::atomic<int> fCount{0};
  mutable std::mutex fMu;
  SkISize fSize = SkISize::MakeEmpty();  // under fMu
  std::vector<uint32_t> fPic;
  SkRegion fChanged, fSent;                // not sent yet; in the picture that is on its way
  bool fSliding = false;
  Slide fSlide;
  float fSlideX = 0;
  std::deque<Input> fIn;
  std::deque<Ask> fAsks;
  std::vector<SkIRect> fButtons;           // under fMu, as the four below
  std::vector<Lit> fLit;
  std::vector<int> fHeld;
  Times fWhole, fSmall, fGap;
  int fSentPx = 0, fSweepLeft = 0;         // the thread's own, as the two below
  double fSentAt = 0, fSweepFrom = 0;
  uint64_t fReported = 0;
  std::thread fThread;
};
}  // namespace

std::unique_ptr<Strip> makeT1Strip(const T1Options& o) { return std::make_unique<T1Strip>(o); }

// Only in Fortuan's own system: on another Linux the Touch Bar belongs to the desktop. FORTUAN_TOUCHBAR names a socket for tests.
std::unique_ptr<Strip> makeStrip() {
  const char *own = std::getenv("FORTUAN_SYSTEM"), *test = std::getenv("FORTUAN_TOUCHBAR"), *run = std::getenv("XDG_RUNTIME_DIR");
  if (!test && !(own && !std::strcmp(own, "1"))) return nullptr;
  T1Options o;
  if (test) o.socket = test;
  else o.leave = "systemctl --user stop t1-touchbar.service";
  if (run) o.darkFile = std::string(run) + "/fortuan.dark";
  return makeT1Strip(o);
}

}  // namespace fn::tbar
