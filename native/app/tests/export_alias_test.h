// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once

#include "files/audio.h"
#include "files/files.h"
#include "json.h"
#include "song/engine.h"
#include "song/song.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

namespace fn::tests {

inline void checkExportAliasing(song::Engine& engine, const std::string& path,
                               void (*check)(bool, const std::string&)) {
  constexpr int rate = 48000, toneHz = 9000;
  constexpr double turn = 2 * std::numbers::pi;
  std::vector<float> tone(rate);
  for (size_t i = 0; i < tone.size(); ++i)
    tone[i] = static_cast<float>(0.8 * std::sin(turn * toneHz * i / rate));

  // Pin the Clipper to 1x in both exports so only the whole-song rate changes its processing rate.
  song::Song fixture;
  fm::Value project;
  std::string err;
  const bool opened = fm::json::read(R"({"bpm":120,"master":0,"tracks":[
    {"id":"tone","name":"Test Tone","kind":"audio","vol":1,"pan":0,"clips":[],
     "fx":[{"id":"clipper","type":"clip","on":true,"p":{"os":"1x","tp":false,"gain":12,"ceil":-6,"knee":50}}]}]})", project, err)
      && fixture.openValue(project, "Export Aliasing");
  if (!opened) { check(false, "High-quality render aliasing fixture: " + err); return; }
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path audioDir = fs::absolute(fs::path(path) / "audio", ec);
  if (ec) { check(false, "High-quality render aliasing fixture: " + ec.message()); return; }
  fixture.writeAudio(audioDir.string(), err);
  const std::string sample = fixture.addAudio(tone, tone, rate, err);
  if (sample.empty() || fixture.addAudioClip(0, sample, 0, "Test Tone").empty()) {
    check(false, "High-quality render aliasing fixture: could not add the test tone " + err);
    return;
  }

  // The engine resolves a relative clip path beside the bounce scene.
  fm::Value scene;
  const bool readScene = fm::json::read(fixture.sceneJson(rate, fixture.audioDir()), scene, err);
  const fs::path clipFile{std::string(scene.get("nodes").at(0).get("aclips").at(0).get("file").str())};
  const fs::path resolved = fs::path(path) / clipFile;
  const bool clipReady = readScene && !clipFile.empty() && fs::is_regular_file(resolved, ec);
  check(clipReady, "High-quality render aliasing fixture: engine can find the tone at " + resolved.string());
  if (!clipReady) return;

  auto render = [&](int multiple, files::Pcm& pcm) {
    files::ExportSettings settings;
    settings.rate = rate;
    settings.bits = 32;
    settings.range = "film";
    settings.to = 2;  // 1 second at 120 BPM
    settings.tail = 0;
    settings.limiter = settings.report = false;
    settings.render = multiple;
    const std::string wav = path + "/clip-" + std::to_string(multiple) + "x.wav";
    files::Exporter exporter(fixture, engine, path);
    std::string error;
    if (!exporter.start(settings, wav, 0, error)) {
      check(false, "High-quality render aliasing: " + error);
      return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (exporter.busy() && std::chrono::steady_clock::now() < deadline) {
      exporter.poll();
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (exporter.busy()) {
      check(false, std::to_string(multiple) + "x aliasing test export timed out");
      std::exit(EXIT_FAILURE);  // the engine still owns a callback to this exporter
    }
    const bool ready = exporter.ok() && files::readAudio(wav, pcm, error) && pcm.sr == rate && pcm.frames() == rate;
    check(ready, std::to_string(multiple) + "x aliasing test export: one second at 48 kHz. " + exporter.summary() + " " + error);
    return ready;
  };

  files::Pcm normal, high;
  if (!render(1, normal) || !render(4, high)) return;

  // The middle half-second avoids boundary transients and has whole cycles at every measured frequency.
  // A symmetric clipper produces odd harmonics. At 48 kHz these fold onto 3, 9, 15 and 21 kHz.
  // Leave the 9 kHz fundamental out of the alias sum and use its power as the reference.
  auto powerAt = [&](const files::Pcm& pcm, int hz) {
    double real = 0, imag = 0;
    for (size_t i = rate / 4; i < 3 * rate / 4; ++i) {
      const double phase = turn * hz * i / rate;
      real += pcm.L[i] * std::cos(phase);
      imag += pcm.L[i] * std::sin(phase);
    }
    return real * real + imag * imag;
  };
  auto aliasesDb = [&](const files::Pcm& pcm, double carrier) {
    const double aliasPower = powerAt(pcm, 3000) + powerAt(pcm, 15000) + powerAt(pcm, 21000);
    return 10 * std::log10(std::max(aliasPower / carrier, 1e-20));
  };
  const double normalCarrier = powerAt(normal, toneHz), highCarrier = powerAt(high, toneHz);
  const double levelChange = 10 * std::log10(highCarrier / normalCarrier);
  const double normalAlias = aliasesDb(normal, normalCarrier), highAlias = aliasesDb(high, highCarrier);
  const double reduction = normalAlias - highAlias;
  char result[220];
  std::snprintf(result, sizeof result,
                "High-quality render: alias power %.2f dBc at 1x, %.2f dBc at 4x (%.2f dB lower, need 10 dB); 9 kHz tone changed %.2f dB",
                normalAlias, highAlias, reduction, levelChange);
  check(normalAlias > -35 && std::abs(levelChange) < 1 && reduction >= 10, result);
}

}  // namespace fn::tests
