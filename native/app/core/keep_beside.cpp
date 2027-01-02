// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "core/keep_beside.h"

#include <chrono>
#include <exception>
#ifdef __APPLE__
#include <pthread.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "frame/store.h"

namespace fn {

void KeepBeside::start(song::Song::CopyJob job, const std::string& id, uint64_t mark, const std::string& file, const std::string& sideFile, const std::string& side, std::function<void()> wake) {
  if (busy()) return;
  if (fT.joinable()) fT.join();
  if (!fPieces || fPiecesOf != id) fPieces = std::make_shared<fm::pf::PieceCache>();
  fPiecesOf = id;
  auto j = std::make_shared<Job>();
  j->song = std::move(job);
  j->done.id = id;
  j->done.mark = mark;
  j->file = file;
  j->sideFile = sideFile;
  j->side = side;
  j->wake = std::move(wake);
  j->slowS = slowS;
  j->pieces = fPieces;
  fJob = j;
#ifdef __EMSCRIPTEN__  // the browser preview has no second thread
  work(j);
  j->song = {};
  j->ended = true;
  j->wake();
#else
  fT = std::thread([j] {
#ifdef __APPLE__
    pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#elif defined(_WIN32)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
    try { work(j); }
    catch (const std::exception& e) { j->done.err = e.what(); }  // no memory for it: said as any other failure
    j->song = {};
    j->ended = true;
    j->wake();
  });
#endif
}

void KeepBeside::work(const std::shared_ptr<Job>& j) {
  fm::pf::Song written;
  if (!j->song.pack(written, *j->pieces, j->done.err)) return;
  const std::string tmp = fm::pf::dirOf(j->file) + "/.~" + fm::pf::baseOf(j->file) + ".beside.nosync";
  if (!fm::pf::writeSync(tmp, written.bytes)) { j->done.err = "cannot write " + tmp; fm::pf::removeFile(tmp); return; }
  if (j->slowS > 0) std::this_thread::sleep_for(std::chrono::duration<double>(j->slowS));
  std::lock_guard<std::mutex> g(j->m);
  if (j->dropped) { fm::pf::removeFile(tmp); return; }
  if (!fm::pf::replace(tmp, j->file)) { j->done.err = "cannot replace " + j->file; fm::pf::removeFile(tmp); return; }
  frame::writeFileAtomic(j->sideFile, j->side);
  j->done.ok = true;
}

void KeepBeside::drop() {
  if (!fJob) return;
  std::lock_guard<std::mutex> g(fJob->m);
  fJob->dropped = true;
}

bool KeepBeside::take(Done& out) {
  if (!fJob || !fJob->ended) return false;
  if (fT.joinable()) fT.join();
  const std::shared_ptr<Job> j = std::move(fJob);
  fJob.reset();
  if (j->dropped) return false;
  out = std::move(j->done);
  return true;
}

}  // namespace fn
