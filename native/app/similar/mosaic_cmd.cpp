// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Rebuild a Loop from My Samples, the app's side of mosaic.h.
#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>

#include "rest/analysis.h"
#include "rest/clip_menu.h"
#include "rest/rest_util.h"
#include "samples/install.h"
#include "similar/mosaic.h"

namespace fn::sim {

void rebuildFromSamples(AppCore& app, const std::string& clipId, int stray) {
  song::Song* S = rest::songOf(app);
  smp::SamplesFeature* F = app.samples();
  int ti = 0, ci = 0;
  if (!S || !F || !S->findClip(clipId, ti, ci)) return;
  const song::Clip c = S->tracks[(size_t)ti].clips[(size_t)ci];
  if (c.midi || c.buf.empty()) return;
  if (S->tempo.span(c.start, c.start + c.len) > kMosaicMaxSecs) { app.ui().notify("This clip is longer than a minute. Split out the loop first", 2); return; }
  // the one-shots the library has listened to
  auto pool = std::make_shared<std::vector<smp::Sample>>();
  for (auto& s : F->lib.all()) if (s.a.v == 1 && s.a.kind == "one-shot" && s.a.fp.size() == 34) pool->push_back(s);
  if (pool->empty()) {
    if (!F->lib.size()) { app.frame().cmds.run("smp.panel"); app.ui().notify("Add a folder of samples first, then the loop is rebuilt from them", 0); }
    else app.ui().notify(F->lib.todo() ? "Fortuan is still listening to your samples. Try again in a moment" : "No one-shot samples in your folders yet", 2);
    return;
  }
  static uint64_t turn = 0;  // another try, another choice
  const uint64_t seed = std::hash<std::string>{}(clipId) + 7919 * turn++;
  const std::string track = S->tracks[(size_t)ti].id;
  app.ui().notify("Rebuilding the loop…", 0);
  song::Song::BouncePart part;
  part.tracks = {track};
  part.clips = {clipId};
  part.fx = false;
  part.level = false;
  AppCore* ap = &app;
  rest::renderPart(app, part, c.start, c.start + c.len, 0, [ap, S, c, track, pool, stray, seed, bpm = S->bpm](files::Pcm a) {
    auto loop = std::make_shared<ai::Audio>();
    loop->sr = a.sr;
    loop->ch = {a.L};
    if (!a.R.empty()) loop->ch.push_back(a.R);
    rest::background(*ap, [ap, S, c, track, pool, stray, seed, bpm, loop]() -> std::function<void()> {
      const std::vector<size_t> cuts = mosaicCuts(*loop, bpm);
      const std::vector<Print> pieces = mosaicPrints(*loop, cuts);
      std::vector<Print> prints;
      for (const smp::Sample& s : *pool) prints.push_back(printOf(s.a));
      std::vector<const Print*> refs;
      for (const Print& p : prints) refs.push_back(&p);
      std::map<int, ai::Audio> read;  // by place in the pool
      std::vector<const ai::Audio*> sounds;
      std::vector<int> picks;
      // a file that cannot be read any more leaves the pool, and the choice is made again
      for (;;) {
        picks = mosaicPick(pieces, refs, stray, seed);
        bool again = false;
        for (int p : picks) {
          if (p < 0 || read.count(p) || !refs[(size_t)p]) continue;
          smp::Pcm f;
          if (!smp::decodeFile((*pool)[(size_t)p].path, f, kMosaicMaxSecs) || f.L.empty()) { refs[(size_t)p] = nullptr; again = true; continue; }
          ai::Audio x;
          x.sr = f.sr;
          x.ch = {std::move(f.L)};
          if (f.ch > 1) x.ch.push_back(std::move(f.R));
          read[p] = ai::resample(x, loop->sr);
        }
        if (!again) break;
      }
      size_t used = 0;
      for (int p : picks) { sounds.push_back(p < 0 ? nullptr : &read[p]); used += p >= 0; }
      const ai::Audio made = mosaicRender(*loop, cuts, sounds);
      auto out = std::make_shared<files::Pcm>();
      out->sr = made.sr;
      out->L = made.ch[0];
      if (made.ch.size() > 1) out->R = made.ch[1];
      return [ap, S, c, track, out, used, files = read.size()] {
        int t = 0, i = 0;
        if (rest::songOf(*ap) != S || !S->findClip(c.id, t, i)) return;  // closed or deleted meanwhile
        if (!used) { ap->ui().notify("Nothing to rebuild: this clip is silent", 2); return; }
        rest::Placed p;
        p.name = c.name + " Mosaic";
        p.trackName = "Mosaic";
        p.src = track;
        p.at = c.start;
        p.len = c.len;
        p.keepLevel = true;
        p.mute = {c.id};
        if (rest::placeAudio(*ap, *out, p, "Rebuild from samples"))
          ap->ui().notify("Rebuilt from " + std::to_string(files) + (files == 1 ? " sample" : " samples") + " on a new track. The loop is muted", 1);
      };
    });
  });
}

}  // namespace fn::sim
