// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 15): what the analysis and AI features need from outside the core: HTTP (the assistant's
// providers, model downloads), a key store (API keys, never in a file), and background work whose results come back on
// the UI thread. Platforms fill in Http and KeyStore (net_mac.mm: NSURLSession + Keychain, net_win.cpp: WinHTTP +
// Credential Manager); headless and the browser build get none (tests inject fakes).
// No own loop or timer: results wait in an inbox that a hidden view drains on frames (Pump, see ai.h).
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fn::ai {

struct HttpRequest {
  std::string method = "GET", url, body;
  std::vector<std::pair<std::string, std::string>> headers;
  double timeoutS = 120;
  bool allowCookies = true;
};
struct HttpResponse {
  int status = 0;      // 0 = no answer (network error, see err)
  std::string body, err;
  std::vector<std::pair<std::string, std::string>> headers;  // of the answer, names as the server wrote them (send() only)
};

// Blocking calls, always made from a worker thread (Jobs), never from the UI thread.
class Http {
 public:
  std::atomic<bool> stop{false};  // the app closes: running requests end soon, or closing would wait for a big download
  virtual ~Http() = default;
  virtual HttpResponse send(const HttpRequest& r) = 0;
  // Streams a big file to `path` (written as path + ".part", renamed when whole). progress(got, total) may be called often.
  // Setting `cancel` (or stop) ends it within about a second, also while nothing arrives; no file is left then.
  virtual HttpResponse download(const std::string& url, const std::string& path,
                                const std::function<void(int64_t, int64_t)>& progress, const std::atomic<bool>* cancel = nullptr);
};

class KeyStore {
 public:
  virtual ~KeyStore() = default;
  virtual std::string where() const = 0;  // "your Mac's Keychain", "Windows Credential Manager", "memory (tests)"
  virtual std::string get(const std::string& account) = 0;
  virtual bool set(const std::string& account, const std::string& secret) = 0;
  virtual bool remove(const std::string& account) = 0;
};

class MemoryKeyStore : public KeyStore {
 public:
  std::string where() const override { return "memory (tests)"; }
  std::string get(const std::string& a) override;
  bool set(const std::string& a, const std::string& s) override;
  bool remove(const std::string& a) override;

 private:
  std::vector<std::pair<std::string, std::string>> fKeys;
};

// The platform's (null where there is none).
std::unique_ptr<Http> makePlatformHttp();
extern std::unique_ptr<Http> (*testHttp)();  // tests: what makePlatformHttp gives instead, on every system, so that no test ever talks to a real server
std::unique_ptr<KeyStore> makePlatformKeyStore();

// Background work: two low-priority worker threads (the engine's ajob rule), results posted back and run by pump() on the
// UI thread. stop() asks running work to end (work polls the cancel flag it gets).
class Jobs {
 public:
  explicit Jobs(int threads = 2);
  ~Jobs();
  using Cancel = const std::atomic<bool>&;
  // work runs on a worker; its returned function runs on the UI thread in pump().
  void run(std::function<std::function<void()>(Cancel)> work);
  void post(std::function<void()> ui);  // from any thread: run this on the UI thread at the next pump
  int pump();                           // UI thread; returns how many ran
  bool busy() const;                    // one look under the lock: a job being picked up is never missed
  bool pending() const;
  void cancelAll();                     // what runs and what waits; work given after it runs as usual
  void wait();                          // tests: until no work is left, pumping as results arrive

 private:
  void worker();
  std::vector<std::thread> fT;
  mutable std::mutex fM;
  std::condition_variable fCv;
  struct Work { std::function<std::function<void()>(Cancel)> f; std::shared_ptr<std::atomic<bool>> off; };
  std::deque<Work> fWork;
  std::deque<std::function<void()>> fDone;
  std::atomic<int> fBusy{0};
  std::shared_ptr<std::atomic<bool>> fCancel = std::make_shared<std::atomic<bool>>(false);  // one for all work since the last cancelAll
  bool fQuit = false;
};

// SHA-256 of bytes / of a file (model checks); hex lower case. "" when the file cannot be read or `cancel` was set.
std::string sha256(const void* data, size_t n);
std::string sha256File(const std::string& path, const std::atomic<bool>* cancel = nullptr);

}  // namespace fn::ai
