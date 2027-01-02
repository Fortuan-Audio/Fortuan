// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace fn::ctl {

// The MIDI callback queues a hit light after playing the note. Only the sender calls the driver.
class PadLightSender {
 public:
  using Write = std::function<void(const std::string&, const uint8_t*, size_t)>;
  explicit PadLightSender(Write write) : fWrite(std::move(write)), fThread([this] { run(); }) {}
  ~PadLightSender() {
    { std::lock_guard<std::mutex> g(fMutex); fStop = true; }
    fWake.notify_one();
    fThread.join();
  }

  void push(const std::string& port, const uint8_t* bytes, size_t size) {
    {
      std::lock_guard<std::mutex> g(fMutex);
      // When output falls behind, the app's normal paint still writes the pad's current state.
      if (fStop || !size || size > fQueue.front().bytes.size() || fQueued - fWritten == fQueue.size()) return;
      auto& msg = fQueue[fQueued % fQueue.size()];
      msg.port = port;
      std::copy_n(bytes, size, msg.bytes.begin());
      msg.size = size;
      ++fQueued;
    }
    fWake.notify_one();
  }

  // A normal paint or port close must follow the hit lights that had already been queued.
  void flush() {
    std::unique_lock<std::mutex> g(fMutex);
    const uint64_t through = fQueued;
    fFlushed.wait(g, [&] { return fWritten >= through; });
  }

 private:
  void run() {
    std::unique_lock<std::mutex> g(fMutex);
    for (;;) {
      fWake.wait(g, [&] { return fStop || fWritten != fQueued; });
      if (fWritten == fQueued) return;
      const auto& msg = fQueue[fWritten % fQueue.size()];  // this slot belongs to the sender until fWritten advances
      g.unlock();
      fWrite(msg.port, msg.bytes.data(), msg.size);
      g.lock();
      ++fWritten;
      fFlushed.notify_all();
    }
  }

  struct Message { std::string port; std::array<uint8_t, 16> bytes; size_t size = 0; };
  std::array<Message, 64> fQueue;
  Write fWrite;
  std::mutex fMutex;
  std::condition_variable fWake, fFlushed;
  bool fStop = false;
  uint64_t fQueued = 0, fWritten = 0;
  std::thread fThread;
};

}  // namespace fn::ctl
