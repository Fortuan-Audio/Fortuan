// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a finished song through the squeezing a streaming service does, and back (Roast Room, "hear it as a
// stream"). The codecs are the services' own (libvorbis: Spotify; libopus: YouTube), in memory; no file is written and the
// export is never touched.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "files/audio.h"

namespace fn::files {

struct StreamKind {
  const char *id, *name, *what;
  bool opus;
  int kbps, rate;  // rate: what the service's file plays at
};
const std::vector<StreamKind>& streamKinds();

struct Streamed {
  Pcm yours, stream, lost;  // at the service's rate, in step with each other; lost = yours - stream
  Loudness before, after;
  int newPeaks = 0;         // stretches of 10 ms over full scale in the stream that yours does not have
  double turnedDown = 0;    // dB the service turns it down to -14 LUFS (0 or below)
};
// go(done 0..1) false = stop. false + err = it did not work
bool streamSound(const Pcm& in, const StreamKind& k, Streamed& out, std::string& err, const std::function<bool(double)>& go = {});

}  // namespace fn::files
