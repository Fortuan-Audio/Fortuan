// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the layers of an unmixed clip (c.cd.sp.ly): its parts (Vocals, Drums ...) as sounds of the song beside the
// recording, which stays as it is. What a clip with layers sounds like is the recording plus what was changed in its layers:
//   recording + sum over the layers of (level x layer after its edits - layer)
// so with every layer on and nothing edited it is the recording itself, to the bit, and needs no render.
// ly = {of: the recording the layers were made of (another one: they are not used), solo: key | absent,
//       list: [{k, n, buf, c: "#rrggbb", on, db}]}
// Edits on layers stand with the other edits (sp.edits, edits.h): `ly` = the layer an edit works on ("" = the whole clip), and
// op "move" takes the shape out of `ly` ("" = every other layer) and puts it into `to`. They run before the clip is warped, in
// seconds of the recording (RawMap); all other edits run after it, as ever.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "frame/json.h"
#include "spectral/edits.h"

namespace fn::spectral {

struct Layer {
  std::string key, name, buf;
  uint32_t color = 0xff8e93a6;  // colour: a layer without one of its own, grey as the Other stem
  bool on = true;
  double db = 0;
};
struct Layers {
  std::string of, solo;
  std::vector<Layer> v;
  bool empty() const { return v.empty(); }
  int find(const std::string& key) const;  // -1 = none
  double gain(size_t i) const;             // what its level, its switch and Solo make of it
};
Layers parseLayers(const frame::Json& sp, const std::string& recording);
frame::Json layersJson(const Layers& l);

// where a beat of the clip's audio lies in the recording. A clip in Re-Pitch also sounds higher or lower than its recording
struct RawMap {
  std::function<double(double beat)> sec;
  bool repitch = false;
  double spb = .5;  // seconds per beat of the clip's audio, for the change of pitch
  Edit raw(Edit e) const;  // the edit in seconds of the recording
};

using LoadFn = std::function<std::shared_ptr<const Chans>(const std::string& buf)>;  // any thread; null = not there

// does a clip with these layers sound different from its recording?
bool layersSound(const frame::Json& sp, const std::string& recording);
// everything that decides how the layers sound, as text (to keep a mix that is still right)
std::string layersKey(const frame::Json& sp, const std::string& recording);
// song = the recording; becomes the clip's sound. false = stopped, or the sound of a layer is missing (the others are in)
bool mixLayers(Chans& song, double sr, const frame::Json& sp, const std::string& recording, const LoadFn& load, const RawMap& map,
               const std::function<bool()>& stop = {});
// the layers asked for after their edits, without their levels (null = not there); order of `keys`
std::vector<std::shared_ptr<const Chans>> layerSounds(const frame::Json& sp, const std::string& recording, const std::vector<std::string>& keys,
                                                      double sr, const LoadFn& load, const RawMap& map, const std::function<bool()>& stop = {});

// add g x b to a from sample `at` on: mono into stereo and back as the ear expects it
void mixInto(Chans& a, const Chans& b, float g, size_t at = 0);

}  // namespace fn::spectral
