// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// "Compare With Old Take" (docs/native-ui/same-as-last-time.md): somebody comes back to redo a line, sings a little into the armed
// track and asks. What the microphone heard just now (the sound kept before Record, early.cpp) is measured as the old take is
// (ai/take_compare.h), and the differences are told in words. Nothing is recorded and no sound is changed.
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "ai/take_compare.h"
#include "arrange/arrange.h"
#include "files/audio.h"
#include "files/files.h"
#include "frame/frame.h"
#include "core/ui/view.h"
#include "song/engine.h"
#include "song/song.h"

namespace fs = std::filesystem;
namespace fn::files {

namespace {
using Json = frame::Json;
std::string quoted(const std::string& s) { return Json(s).dump(); }
// the last `most` seconds of a file, or its first ones
ai::Audio part(Pcm&& p, double most, bool last) {
  ai::Audio a;
  a.sr = p.sr;
  const size_t n = p.L.size(), keep = std::min(n, (size_t)(most * p.sr)), at = last ? n - keep : 0;
  a.ch.emplace_back(p.L.begin() + (long)at, p.L.begin() + (long)(at + keep));
  if (p.R.size() == n) a.ch.emplace_back(p.R.begin() + (long)at, p.R.begin() + (long)(at + keep));
  return a;
}
}  // namespace

void FileServices::compareTake(int ti) {
  auto said = [this](const std::string& text, int kind) { takeSaid = text; fWin.notify(text, kind); };
  song::Song* s = fArr ? fArr->song() : nullptr;
  if (!s || ti < 0 || ti >= (int)s->tracks.size()) return;
  const song::Track& t = s->tracks[(size_t)ti];
  if (!earlySeconds()) { said("Nothing is kept: switch on \"Keep sound before Record\" in Settings > Audio.", 0); return; }
  if (!fArr->armed(t.id)) { said("Arm this track, sing a line, then compare.", 0); return; }
  if (!fEarlyWhy.empty()) { said(fEarlyWhy, 2); return; }
  // the take under the playhead, else the one that ended last before it, else the first one
  const song::Clip* old = nullptr;
  const double at = fArr->cursor();
  for (auto& c : t.clips)
    if (!c.buf.empty() && (!old || (c.start <= at + 1e-6 ? old->start > at + 1e-6 || c.start > old->start : old->start > at && c.start < old->start))) old = &c;
  if (!old) { said("No old take on this track", 0); return; }
  const std::string was = s->wavPath(old->buf), name = old->name;
  const std::string dir = (s->audioDir().empty() ? fs::temp_directory_path().string() : fs::path(s->audioDir()).parent_path().string()) + "/takes";
  std::error_code ec;
  fs::create_directories(dir, ec);
  const std::string list = "[{\"id\":" + quoted(t.id) + ",\"ch\":" + inputChannels(trackInput(ti)) + "}]";
  fArr->engine().send("{\"cmd\":\"early\",\"keep\":" + quoted(list) + ",\"dir\":" + quoted(dir) + "}", [this, s, was, said](const std::string& a) {
    bool ok = false;
    const Json j = Json::parse(a, &ok);
    const Json* T = j.find("takes");
    std::string now;
    if (ok && T && !T->a.empty()) now = T->a[0].get("path");
    if (fArr->song() != s || now.empty()) {
      if (!now.empty()) { std::error_code e; fs::remove(now, e); }
      else said("Microphone heard nothing yet. Sing a line, then compare.", 0);
      return;
    }
    auto work = [was, now, said]() -> std::function<void()> {
      Pcm a, b;
      std::string err, say;
      const bool read = readAudio(was, a, err) && readAudio(now, b, err);
      std::error_code e;
      fs::remove(now, e);   // it was only to be measured
      if (!read) say = "Old take could not be read";
      else {
        const ai::TakeLook o = ai::lookAt(part(std::move(a), 60, false)), n = ai::lookAt(part(std::move(b), 20, true));
        if (!o.ok()) say = "Old take is too short to compare";
        else if (!n.ok()) say = "Sing a little longer, then compare";
        else {
          for (auto& d : ai::differs(o, n)) say += (say.empty() ? "Now: " : ", ") + d.what + " (" + d.how + ")";
          if (say.empty()) say = "Sounds like old take";
        }
      }
      return [say, said] { said(say, 0); };
    };
    if (offThread) offThread(std::move(work));
    else if (auto then = work()) then();
  });
}

}  // namespace fn::files
