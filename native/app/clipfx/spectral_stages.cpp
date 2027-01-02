// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP clipfx): the repair (50) and spectral (55) stages of native/app/spectral/ (worker spectral)
// registered into the render pipeline. Their settings live in c.cd.sp, which the render key already holds.
#include "clipfx/pipeline.h"
#include "frame/json.h"
#include "clipfx/pitch.h"
#include "json.h"
#include "spectral/edits.h"
#include "spectral/layers.h"
#include "spectral/repair.h"

namespace fn::clipfx {

namespace {
frame::Json spOf(const fm::Value& clip) {
  fm::Value sp = clip.get("cd").get("sp");
  if (!sp.isObj()) return frame::Json();
  return frame::Json::parse(fm::json::toText(sp));
}
}  // namespace

// the layers of an unmixed clip (spectral/layers.h): first of all, on the recording itself
bool layersOn(const ClipJob& j) { return j.clip.get("cd").get("sp").get("ly").isObj() && spectral::layersSound(spOf(j.clip), j.buf); }
void renderLayers(const ClipJob& j, Buf& rec) {
  spectral::mixLayers(rec.ch, rec.sr, spOf(j.clip), j.buf, [&](const std::string& buf) -> std::shared_ptr<const spectral::Chans> {
    for (auto& [id, file] : j.layerFiles)
      if (Buf b; id == buf && readWav(file, b) && b.sr == rec.sr) return std::make_shared<spectral::Chans>(std::move(b.ch));
    return nullptr;
  }, rawMap(j, rec.seconds()));
}

void registerSpectralStages() {
  registerStage(50, "repair", [](Buf& b, const StageCtx& c) { spectral::repairStage(b.ch, b.sr, spOf(c.clip)); },
                [](const fm::Value& clip) { frame::Json sp = spOf(clip); return !sp.isNull() && spectral::parseRepair(sp).any(); });
  registerStage(55, "spectral", [](Buf& b, const StageCtx& c) { spectral::spectralStage(b.ch, b.sr, spOf(c.clip), b.sr * c.spb(), c.off); },
                [](const fm::Value& clip) { frame::Json sp = spOf(clip); return !sp.isNull() && !spectral::clipEdits(sp).empty(); });
}

}  // namespace fn::clipfx
