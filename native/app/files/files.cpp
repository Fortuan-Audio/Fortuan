// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 16): see files.h.
#include "../../common/wav64.h"
#include "files/files.h"

#include "edits.h"
#include "core/ui/materials.h"
#include "core/ui/notice_heard.h"
#include "pianoroll/midi_file.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <random>
#include <fstream>
#include <set>

#include "arrange/arrange.h"
#include "arrange/draw_util.h"
#include "cmds/track_menu.h"
#include "clips/clips.h"
#include "core/ui/live_sign.h"
#include "core/ui/view.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "frame/settings.h"
#include "imports/unbuild.h"
#include "include/codec/SkCodec.h"
#include "include/codec/SkJpegDecoder.h"
#include "include/codec/SkPngDecoder.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkRRect.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkJpegEncoder.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/platform.h"
#include "samples/library.h"
#include "song/engine.h"
#include "song/song.h"
#include "../../model/scene.h"
#include "timing/auto_warp.h"
#include "core/ui/win_tab.h"
#include "core/safe_text.h"

namespace fn::files {
namespace fs = std::filesystem;
using frame::Json;

// ------------------------------------------------------------------------------------------------ settings

static double choiceNum(const frame::Prefs& p, const char* id, double def) {
  Json v = p.get(id);
  if (v.type == Json::Num) return v.num();
  std::string s = v.str();
  if (s.empty() || s == "off" || s == "project") return def;
  char* e = nullptr;
  double d = std::strtod(s.c_str(), &e);
  return e && e != s.c_str() ? d : def;
}

double ExportSettings::renderRate() const {
  int n = std::max(render, 1);
  while (n > 1 && rate * n > 384000) n /= 2;
  return rate * n;
}

ExportSettings ExportSettings::fromPrefs(const frame::Prefs& p) {
  ExportSettings e;
  std::string f = p.text("export.format");
  if (f == "flac") e.format = Format::Flac;
  if (f == "mp3") e.format = Format::Mp3;
  if (f == "iamf") e.format = Format::Iamf;
  e.bits = (int)choiceNum(p, "export.bitDepth", 24);
  if (e.format == Format::Flac) e.bits = std::min(e.bits, 24);
  e.mp3Kbps = (int)choiceNum(p, "export.mp3", 320);
  e.rate = choiceNum(p, "export.rate", 48000);
  if (e.format == Format::Mp3 && e.rate != 44100 && e.rate != 48000) e.rate = 48000;
  if (e.format == Format::Iamf) {
    e.rate = kIamfRate;
    e.bits = kIamfBits;
  }
  e.range = p.text("export.range");
  if (e.range.empty()) e.range = "song";
  e.tail = choiceNum(p, "export.tail", 2);
  e.lufs = choiceNum(p, "export.loudness", 0);
  e.normPeak = choiceNum(p, "export.normalize", 1);
  e.limiter = p.get("export.truePeak").boolean(true);
  e.twoMasters = p.text("export.preset") == "both";
  e.ceiling = choiceNum(p, "export.ceiling", -1);
  e.dither = p.text("export.dither");
  if (e.dither.empty()) e.dither = "tpdf";
  e.flacBest = p.text("export.flac") != "fast";
  e.render = std::clamp((int)choiceNum(p, "export.render", 1), 1, 8);
  e.cleanDevices = e.render > 1 || p.text("export.render") == "clean";
  al::dsp::HqPreset hq;
  if (al::dsp::hqPresetById(p.text("export.filter"), hq)) e.filter = p.text("export.filter");
  e.report = p.get("export.report").boolean(true);
  e.stems = p.flag("export.stems");
  e.midi = p.flag("export.midi");
  e.stemsByGroup = p.flag("export.stemsByGroup");
  e.fileName = p.text("export.fileName");
  if (const std::string r = p.text("export.returns"); r == "separate" || r == "both") e.returnsMode = r;
  if (e.fileName.empty()) e.fileName = "{song}";
  return e;
}

namespace {
using Values = std::vector<std::pair<std::string, Json>>;
const char* const kKept[] = {"export.format", "export.bitDepth", "export.mp3", "export.rate", "export.range", "export.tail", "export.loudness",
                             "export.normalize", "export.truePeak", "export.ceiling", "export.dither",
                             "export.render", "export.filter", "export.flac", "export.midi", "export.stems",
                             "export.stemsByGroup", "export.returns"};
constexpr const char* kOwn = "own:";  // a preset of your own: "own:<name>", its rows in the pref "export.own"

Values presetValues(const frame::Prefs& p, const std::string& preset) {
  if (preset == "streaming") return {{"export.format", "wav"}, {"export.bitDepth", "24"}, {"export.rate", "44100"}, {"export.loudness", "-14"}, {"export.truePeak", true}, {"export.ceiling", "-1"}};
  if (preset == "apple") return {{"export.format", "wav"}, {"export.bitDepth", "24"}, {"export.rate", "48000"}, {"export.loudness", "-16"}, {"export.truePeak", true}, {"export.ceiling", "-1"}};
  if (preset == "club") return {{"export.format", "wav"}, {"export.bitDepth", "24"}, {"export.rate", "48000"}, {"export.loudness", "-9"}, {"export.truePeak", true}, {"export.ceiling", "-0.5"}};
  if (preset == "both") return presetValues(p, "club");  // the Streaming one comes from its own preset (Exporter)
  if (preset == "cd") return {{"export.format", "wav"}, {"export.bitDepth", "16"}, {"export.rate", "44100"}, {"export.dither", "shaped"}, {"export.truePeak", true}, {"export.ceiling", "-1"}};
  if (preset == "archive") return {{"export.format", "wav"}, {"export.bitDepth", "32"}, {"export.rate", "project"}, {"export.loudness", "off"}, {"export.normalize", "off"}, {"export.truePeak", false}};
  if (preset.rfind(kOwn, 0) == 0) {
    const Json all = p.get("export.own");
    if (const Json* one = all.find(preset.substr(4))) return one->o;
  }
  return {};
}
}  // namespace

void applyExportPreset(frame::Prefs& p, const std::string& preset) {
  for (auto& [id, v] : presetValues(p, preset)) p.set(id, v);
}

void listExportPresets(const frame::Prefs& p) {
  std::vector<std::string> o;
  for (auto& t : frame::settingsSchema()) for (auto& r : t.rows) if (r.id == "export.preset") o = r.options;
  for (auto& kv : p.get("export.own").o) o.push_back(kOwn + kv.first + "|" + kv.first);
  frame::settingChoices()["export.preset"] = std::move(o);
}

void saveExportPreset(frame::Prefs& p, const std::string& typed) {
  std::string name;
  for (char c : utf8::cut(typed, 60)) if (c != '|') name += c;  // '|' parts a choice's value from its name
  if (name.empty()) return;
  Json all = p.get("export.own"), one = Json::object();
  for (const char* id : kKept) one.set(id, p.get(id));
  all.set(name, one);
  p.set("export.own", all);
  listExportPresets(p);
  p.set("export.preset", kOwn + name);
}

bool deleteExportPreset(frame::Prefs& p) {
  const std::string cur = p.text("export.preset");
  if (cur.rfind(kOwn, 0) != 0) return false;
  Json all = p.get("export.own"), left = Json::object();
  for (auto& kv : all.o) if (kv.first != cur.substr(4)) left.set(kv.first, kv.second);
  p.set("export.own", left);
  p.set("export.preset", "custom");
  listExportPresets(p);
  return true;
}

// picking a preset fills the rows; changing one of its rows by hand makes it "Your own choices" again
void watchExportPresets(frame::Prefs& p) {
  listExportPresets(p);
  auto busy = std::make_shared<bool>(false);
  p.observe([&p, busy](const std::string& id) {
    if (*busy || id.rfind("export.", 0) != 0) return;
    const std::string cur = p.text("export.preset");
    if (id == "export.preset") {
      *busy = true;
      applyExportPreset(p, cur);
      *busy = false;
      return;
    }
    for (auto& [k, v] : presetValues(p, cur))
      if (k == id && p.get(id).dump() != v.dump()) { p.set("export.preset", "custom"); return; }
  });
}

std::string exportFileName(const std::string& pattern, const std::string& songName) {
  std::string out, pat = pattern.empty() ? "{song}" : pattern;
  char date[16];
  std::time_t t = std::time(nullptr);
  std::strftime(date, sizeof date, "%Y-%m-%d", std::localtime(&t));
  for (size_t i = 0; i < pat.size();) {
    if (pat.compare(i, 6, "{song}") == 0) { out += songName.empty() ? "Song" : songName; i += 6; }
    else if (pat.compare(i, 6, "{date}") == 0) { out += date; i += 6; }
    else out += pat[i++];
  }
  for (char& c : out) if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '-';
  return out.empty() ? "Song" : out;
}

static void exportRange(const song::Song& s, const ExportSettings& es, double cursor, double& from, double& to) {
  if (es.range == "loop" && s.loopB > s.loopA) { from = s.loopA; to = s.loopB; }
  else if (es.range == "film" && es.to > es.from) { from = es.from; to = es.to; }
  else if (es.range == "playhead") { from = std::max(0.0, cursor); to = std::max(from + 1, s.endBeat); }
  else { from = 0; to = std::max(1.0, s.endBeat); }
}

// a track that can be heard: it has clips, or it sounds without them
// the song's own Limiter (mode Master) is the last on the Master and holds the ceiling of the export: it is not limited twice
static bool heldByMaster(const song::Song& s, double ceiling) {
  const fm::Value fx = s.value().get("mfx");
  for (size_t i = fx.size(); i-- > 0;) {
    const fm::Value f = fx.at(i), on = f.get("on"), p = f.get("p");
    const std::string t(f.get("type").str());
    if ((on.isBool() && !on.boolean()) || t == "measure" || t == "spec" || t == "loud") continue;
    if (t != "mlim") return false;
    const fm::Value tp = p.get("tp"), c = p.get("ceil");
    return !(tp.isBool() && !tp.boolean()) && (c.isNull() ? -1. : c.num()) <= ceiling + .001;
  }
  return false;
}
static bool hasStem(const song::Song& s, int track) { return !s.tracks[track].clips.empty() || fm::scene::soundsWithoutClips(s.trackValue(track)); }

std::vector<std::string> exportCheck(const song::Song& s, const ExportSettings& es, double cursor, const std::string& outDir) {
  std::vector<std::string> o;
  auto n = [](size_t k, const char* one, const char* many) { return std::to_string(k) + " " + (k == 1 ? one : many); };
  double from = 0, to = 0;
  exportRange(s, es, cursor, from, to);
  size_t inside = 0, lost = 0, muted = 0, stems = 0;
  std::string solo;
  size_t solos = 0;
  std::set<std::string> gone;
  std::error_code ec;
  for (int i = 0; i < (int)s.tracks.size(); ++i) {
    const song::Track& t = s.tracks[i];
    if (t.solo) { ++solos; if (solo.empty()) solo = t.name; }
    if (t.bus) continue;
    if (t.mute && !t.clips.empty()) ++muted;
    if (!t.mute && hasStem(s, i)) ++stems;
    for (auto& c : t.clips) {
      if (c.mute || c.start + c.len <= from || c.start >= to) continue;
      ++inside;
      if (c.midi || c.buf.empty() || t.mute) continue;
      const std::string w = s.wavPath(c.buf);
      if ((w.empty() || !fs::exists(fs::u8path(w), ec)) && gone.insert(c.buf).second) ++lost;
    }
  }
  if (!inside) o.push_back(es.range == "song" ? "Song has no clips yet" : es.range == "loop" ? "There is nothing inside loop" : "There is nothing after playhead");
  if (solos) o.push_back(solos == 1 ? "“" + solo + "” is on solo: only what it lets through is exported" : n(solos, "track is", "tracks are") + " on solo: only those are exported");
  if (muted) o.push_back(n(muted, "track with clips is", "tracks with clips are") + " muted and will not be heard");
  if (lost) o.push_back(n(lost, "sample is", "samples are") + " missing and will be silent");
  if (s.masterDb <= -59.9) o.push_back("The master fader is all the way down");
  if (!es.limiter && es.lufs == 0 && es.normPeak > 0 && es.bits < 32) o.push_back("No limiter and no loudness target: peaks above 0 dB will clip");
  if (!outDir.empty()) {
    const double secs = (to - from) * 60 / std::max(20.0, s.bpm) + es.tail;
    const double per = es.format == Format::Mp3 ? es.mp3Kbps * 125.0 : es.rate * 2 * es.bits / 8 * (es.format == Format::Flac ? 0.7 : 1);
    const double need = secs * per * (double)((es.mix || !es.stems ? 1 : 0) + (es.stems ? stems : 0)) + secs * es.rate * 8;
    const fs::space_info sp = fs::space(fs::u8path(outDir), ec);
    if (!ec && (double)sp.available < need) {
      char b[96];
      std::snprintf(b, sizeof b, "The disk has %.1f GB left, this export needs about %.1f GB", (double)sp.available / 1e9, need / 1e9);
      o.push_back(b);
    }
  }
  return o;
}

std::string nextVersion(const std::string& path) {
  const fs::path p = fs::u8path(path);
  auto u = [](const fs::path& x) { auto s = x.u8string(); return std::string(s.begin(), s.end()); };
  std::string stem = u(p.stem());
  int v = 1;
  size_t k = stem.size();
  while (k > 0 && std::isdigit((unsigned char)stem[k - 1])) --k;
  if (k < stem.size() && stem.size() - k < 6 && k >= 2 && stem[k - 1] == 'v' && stem[k - 2] == ' ') { v = std::atoi(stem.c_str() + k); stem.resize(k - 2); }
  std::error_code ec;
  for (;;) {
    const fs::path f = p.parent_path() / fs::u8path(stem + " v" + std::to_string(++v) + u(p.extension()));
    if (!fs::exists(f, ec)) return u(f);
  }
}

// ------------------------------------------------------------------------------------------------ exporter

Tags songTags(const song::Song& s, const std::string& artist) {
  const fm::Value I = s.value().get("info");
  auto info = [&](const char* k) { fm::Value v = I.get(k); return v.isStr() ? std::string(v.str()) : std::string(); };
  Tags t;
  t.title = !info("title").empty() ? info("title") : s.name;
  t.artist = !info("artist").empty() ? info("artist") : artist;
  const fm::Value b = I.get("tagBpm");  // typed in the Export window; else the song's tempo
  t.bpm = b.isStr() && !b.str().empty() ? std::atoi(std::string(b.str()).c_str()) : (int)std::lround(s.bpm);
  t.key = info("key");
  if (t.key.empty()) {
    const KeyFit k = fittingKey(s);
    static const char* kNames[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    if (k.root >= 0) t.key = std::string(kNames[k.root % 12]) + (k.minor ? " minor" : " major");
  }
  t.picture = s.cover(info("coverId"));
  // a phone reads the picture from every file: a big one is carried 1400 points wide
  if (t.picture.size() > 600u << 10) {
    if (sk_sp<SkImage> im = decodePicture(t.picture)) {
      const float k = std::min(1.f, 1400.f / (float)std::max(im->width(), im->height()));
      sk_sp<SkSurface> surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(std::max(1, (int)std::lround(im->width() * k)), std::max(1, (int)std::lround(im->height() * k))));
      SkPixmap pm;
      SkDynamicMemoryWStream out;
      SkJpegEncoder::Options jo;
      jo.fQuality = 90;
      if (surf) {
        surf->getCanvas()->drawImageRect(im, SkRect::MakeWH((float)surf->width(), (float)surf->height()), SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
        if (surf->peekPixels(&pm) && SkJpegEncoder::Encode(&out, pm, jo)) { sk_sp<SkData> d = out.detachAsData(); t.picture.assign((const char*)d->data(), d->size()); }
      }
    }
  }
  return t;
}

Exporter::Exporter(song::Song& s, song::Engine& e, std::string workDir) : fSong(s), fEngine(e), fWork(std::move(workDir)) {}
Exporter::~Exporter() {
  if (fState == Bouncing) fEngine.cancelBounce();
  if (fWorker.joinable()) fWorker.join();
}

static std::string withExt(const std::string& path, Format f) {
  fs::path p(path);
  p.replace_extension(formatExt(f));
  return p.string();
}

// at most `most` bytes, never through the middle of a letter
static void cutName(std::string& name, size_t most) {
  if (name.size() <= most) return;
  size_t k = most;
  while (k > 0 && (static_cast<unsigned char>(name[k]) & 0xC0) == 0x80) --k;
  name.resize(k);
}

bool Exporter::start(const ExportSettings& es, const std::string& outPath, double cursor, std::string& err) {
  if (busy()) { err = "an export is already running"; return false; }
  if (fSong.tracks.empty()) { err = "the song is empty"; return false; }
  fES = es;
  exportRange(fSong, es, cursor, fFrom, fTo);
  const double seconds = fSong.tempo.span(fFrom, fTo) + es.tail;
  while (fES.render > 1 && seconds * fES.renderRate() * 8 > 4.0e9) { fES.render /= 2; fES.cleanDevices = true; }
  if (seconds * fES.renderRate() * 8 > 4.0e9) { err = "song is too long for one file at this sample rate"; return false; }
  fMain = withExt(outPath, es.format);
  fJobs.clear();
  fWritten.clear();
  fSummary.clear();
  fOk = false;
  fCancel = false;
  const std::string main = withExt(outPath, es.format);
  // two masters: the names the save window never asked about, so a file that is there stays and this one gets a version number
  auto master = [&](const char* which) {
    const fs::path p = fs::u8path(main);
    const auto u = (p.parent_path() / p.stem()).u8string();
    const std::string path = withExt(std::string(u.begin(), u.end()) + " " + which + formatExt(es.format), es.format);
    std::error_code ec;
    return fs::exists(fs::u8path(path), ec) ? nextVersion(path) : path;
  };
  fStreaming = es.twoMasters && (es.mix || !es.stems) ? master("Streaming") : std::string();
  if (es.mix || !es.stems) fJobs.push_back({"the song", es.twoMasters ? master("Club") : main, {}});
  const size_t first = fJobs.size();
  if (es.stems) {
    fs::path base(main);
    const std::string dir = es.stemDir.empty() ? (base.parent_path() / (base.stem().string() + " stems")).string() : es.stemDir;
    std::error_code ec;
    fs::create_directories(dir, ec);
    // which tracks each stem keeps: one per playing track, or one per top-level group (its members) and loose track
    std::vector<std::pair<std::string, std::vector<std::string>>> stems;
    auto rootOf = [&](const song::Track& t) {
      std::string g = t.grp, top;
      for (int guard = 0; !g.empty() && guard < 64; ++guard) {
        top = g;
        int gi = fSong.trackIndex(g);
        g = gi >= 0 ? fSong.tracks[gi].grp : "";
      }
      return top;
    };
    for (int i = 0; i < (int)fSong.tracks.size(); ++i) {
      const song::Track& t = fSong.tracks[i];
      if (std::find(es.returns.begin(), es.returns.end(), t.id) != es.returns.end()) {
        stems.push_back({t.id, {t.id}});
        fJobs.push_back({t.name, "", {}, true});
        continue;
      }
      if (es.only.empty() && !es.returns.empty()) continue;
      if (!es.only.empty() && std::find(es.only.begin(), es.only.end(), t.id) == es.only.end()) continue;
      if (t.bus || (t.mute && !es.preFader) || !hasStem(fSong, i)) continue;
      std::string key = es.stemsByGroup ? rootOf(t) : "";
      std::string name = t.name;
      if (!key.empty()) { int gi = fSong.trackIndex(key); name = gi >= 0 ? fSong.tracks[gi].name : key; }
      else key = t.id;
      auto it = std::find_if(stems.begin(), stems.end(), [&](auto& s) { return s.first == key; });
      if (it == stems.end()) {
        stems.push_back({key, {t.id}});
        fJobs.push_back({name, "", {}});
      } else {
        it->second.push_back(t.id);
      }
    }
    // the returns as stems of their own, after the tracks'
    if (es.returnsMode != "each" && es.only.empty() && es.returns.empty())
      for (const std::string& id : imports::returnsFor(fSong)) {
        const int i = fSong.trackIndex(id);
        if (i < 0) continue;
        stems.push_back({id, {id}});
        fJobs.push_back({fSong.tracks[i].name, "", {}, true});
      }
    // file names (unique) and the kept tracks: song, number and track, so a stem sent alone still says its song
    std::string song;
    if (es.songInStemName) {
      song = fSong.name.empty() ? base.stem().string() : exportFileName("{song}", fSong.name);
      cutName(song, 80);  // song, number and track must fit one file name
      song += " ";
    }
    std::set<std::string> used;
    for (size_t i = 0; i < stems.size(); ++i) {
      Job& j = fJobs[first + i];
      std::string n = exportFileName(j.name, "");
      cutName(n, 150);
      std::string u = n;
      for (int k = 2; used.count(u); ++k) u = n + " " + std::to_string(k);
      used.insert(u);
      j.out = withExt((fs::path(dir) / fs::u8path(song + std::to_string(i + 1) + " " + u)).string(), es.format);
      j.only = stems[i].second;
    }
  }
  if (fJobs.empty()) { err = "no track has clips to export"; return false; }
  std::error_code ec;
  fs::create_directories(fWork, ec);
  fAt = 0;
  if (ready && !ready()) fState = Waiting; else next();
  return true;
}

void Exporter::next() {
  if (fCancel) { finish(false, "Export cancelled"); return; }
  if (fAt >= fJobs.size()) {
    if (fES.midi) {
      const std::string notes = pr::midiFile(fSong, {}), out = fs::path(fMain).replace_extension(".mid").string();
      if (!notes.empty()) {
        std::ofstream o(out, std::ios::binary);
        o << notes;
        o.close();
        if (!o) { finish(false, "Could not write " + out); return; }
        fWritten.push_back(out);
      }
    }
    char b[160];
    std::snprintf(b, sizeof b, "Exported %zu file%s", fWritten.size(), fWritten.size() == 1 ? "" : "s");
    finish(true, b + (fSummary.empty() ? "" : "\n" + fSummary));
    return;
  }
  const Job& j = fJobs[fAt];
  song::Engine::BounceJob b;
  const bool raw = fES.preFader;
  auto lanes = [&](const Job& x) {
    if (x.ret) {
      song::Song::AutoArgs a;
      for (auto& t : fSong.tracks) a.only.push_back(t.id);
      return fSong.autoListJson(a);
    }
    if (raw && !x.only.empty()) return cmds::recordingAuto(fSong, fSong.trackIndex(x.only[0]), true);  // the lanes of its devices, not of its fader
    song::Song::AutoArgs a;
    a.only = x.only;
    return fSong.autoListJson(a);  // a stem: no lane opens a muted track
  };
  // a high-quality render: every device's "clean" switch on, and the engine may play at a multiple of the file's rate
  const double rate = fES.renderRate();
  const bool cleaned = fES.cleanDevices || rate > fES.rate;
  const fm::Value clean = cleaned ? fm::objWith(fSong.value(), fm::key("sq"), fm::Value::str("clean")) : fm::Value();
  auto scene = [&](const Job& x) {
    if (x.ret) return imports::returnScene(fSong, rate, fSong.audioDir(), x.only[0]);
    if (raw && !x.only.empty()) {
      song::Song::BouncePart p;
      p.tracks = x.only;
      p.level = p.sends = false;
      return fSong.sceneJsonPart(rate, fSong.audioDir(), p);
    }
    if (fES.returnsMode == "separate" && !x.only.empty()) {  // a dry stem: no return is heard
      fm::Value S = cleaned ? clean : fSong.value();
      const fm::Value T = S.get("tracks");
      std::vector<fm::Value> out;
      for (size_t i = 0; i < T.size(); ++i) {
        const fm::Value t = T.at(i);
        out.push_back(t.get("kind").str() == "return" ? fm::objWith(t, fm::key("mute"), fm::Value::boolean(true)) : t);
      }
      return fSong.sceneJsonOf(fm::objWith(S, fm::key("tracks"), fm::makeArr(std::move(out))), rate, fSong.audioDir(), x.only);
    }
    if (cleaned) return fSong.sceneJsonOf(clean, rate, fSong.audioDir(), x.only);
    return x.only.empty() ? fSong.sceneJson(rate, fSong.audioDir()) : fSong.sceneJsonOnly(rate, fSong.audioDir(), x.only);
  };
  b.scene = scene(j);
  b.autoList = lanes(j);
  b.out = bounceFile(0);
  // stems are made side by side, one on each core but one. A plug-in has one copy in the whole app: then one after the other
  fN = 1;
  // each stem is held whole in memory, several times longer in a high-quality render: then fewer at once
  const size_t side = rate >= fES.rate * 4 ? 2 : std::clamp<size_t>(std::thread::hardware_concurrency(), 2, 9) - 1;
  if (!j.only.empty() && b.scene.find("\"vst3\"") == std::string::npos)
    for (; fN < side && fAt + fN < fJobs.size(); ++fN) {
      const Job& x = fJobs[fAt + fN];
      b.more.push_back({scene(x), bounceFile(fN), lanes(x)});
    }
  b.from = fFrom;
  b.to = fTo;
  b.tail = fES.tail;
  b.rate = rate;
  b.seed = fSong.exportSeed();
  fState = Bouncing;
  fWave.start(b.out, fSong.tempo.span(fFrom, fTo) * rate + fES.tail * rate);
  fEngine.bounce(b, fWork, [this](bool ok, std::string res) { bounced(ok, res); });
}

void Exporter::bounced(bool ok, const std::string& res) {
  fWave.done();
  if (!ok) { finish(false, "421Thalamus could not render " + fJobs[fAt].name + ": " + utf8::cut(res, 200)); return; }
  if (fCancel) { finish(false, "Export cancelled"); return; }
  fState = Processing;
  fWorkDone = false;
  if (fWorker.joinable()) fWorker.join();
  std::vector<Job> js(fJobs.begin() + (long)fAt, fJobs.begin() + (long)(fAt + fN));
  std::vector<std::string> srcs;
  for (size_t k = 0; k < fN; ++k) srcs.push_back(bounceFile(k));
  const ExportSettings es = fES;
  const long long seed = fSong.exportSeed();
  std::vector<imports::Level> levels;
  for (const Job& j : js) levels.push_back(es.level && es.preFader && !j.only.empty() && !j.ret ? imports::levelOf(fSong, j.only[0]) : imports::Level());
  const double allow = heldByMaster(fSong, fES.ceiling) ? .15 : 0;
  // the Streaming master of two: -14 LUFS under -1 dBTP at 44.1 kHz, as the Streaming preset
  const std::string streaming = fStreaming;
  const double allowS = heldByMaster(fSong, -1) ? .15 : 0;
  const double played = es.renderRate();
  const Tags tags = es.songTags ? songTags(fSong, es.artist) : Tags();
  fWorker = std::thread([this, js, es, srcs, seed, allow, allowS, streaming, levels, played, tags] {
    // one file: read, finished and written; "" = done, else what went wrong
    auto write = [&](size_t k) -> std::string {
      const Job& j = js[k];
      const std::string& src = srcs[k];
      const bool mainFile = j.only.empty();
      Pcm pcm;
      std::string err;
      bool ok = readAudio(src, pcm, err);
      std::error_code ec;
      fs::remove(src, ec);
      if (ok && played > es.rate && std::lround(pcm.sr) != std::lround(es.rate)) {
        // the render came at `played`: down to the file's rate, before the loudness, the limiter and the dither
        al::dsp::HqPreset preset = al::dsp::HqPreset::reference;
        al::dsp::hqPresetById(es.filter, preset);
        al::dsp::HqConverter conv((int)std::lround(pcm.sr), (int)std::lround(es.rate), preset);
        const size_t m = conv.frames(pcm.frames());
        for (std::vector<float>* v : {&pcm.L, &pcm.R}) {
          if (v->empty()) continue;
          std::vector<float> down(m);
          if (!conv.convert(v->data(), v->size(), 1, down.data(), 1, [this](double) { return !fCancel.load(); })) return std::string("cancelled");
          v->swap(down);
        }
        pcm.sr = es.rate;
      }
      if (ok) {
        imports::applyLevel(levels[k], pcm);
        Pcm other;
        if (mainFile && !streaming.empty()) other = pcm;
        PostOpts po;
        // the loudness target and normalise act on the song only: stems keep their share of the mix
        po.lufsTarget = mainFile ? es.lufs : 0;
        po.normalizePeak = mainFile ? es.normPeak : 1;
        po.limiter = es.limiter && mainFile;
        po.allow = allow;
        po.ceiling = es.ceiling;
        PostReport r = postProcess(pcm, po);
        WriteOpts wo;
        wo.format = es.format;
        wo.bits = es.bits;
        wo.mp3Kbps = es.mp3Kbps;
        wo.dither = es.dither != "off";
        wo.shape = shapeFor(es.dither, es.format, es.bits);
        wo.flacBest = es.flacBest;
        wo.madeBy = true;
        if (es.songTags) {
          wo.tags = tags;
          if (!mainFile) {  // a stem says which track it is, and carries no picture
            wo.tags.title += " - " + j.name;
            wo.tags.picture.clear();
          }
        }
        // the dither's noise: the song's own, or another one each time
        if (seed != 1) wo.seed = seed < 0 ? std::random_device{}() | 1u : (uint32_t)(seed * 2654435761u) | 1u;
        ok = writeAudio(j.out, pcm, wo, err);
        if (ok && mainFile && es.report) {
          std::string t = reportText("Fortuan export report", r, fs::path(j.out).filename().string());
          FILE* f = std::fopen((fs::path(j.out).replace_extension("").string() + " report.txt").c_str(), "wb");
          if (f) { std::fwrite(t.data(), 1, t.size(), f); std::fclose(f); }
        }
        if (ok && mainFile) {
          char b[160];
          std::snprintf(b, sizeof b, "%.1f LUFS, true peak %.1f dBTP", r.after.integrated, r.after.truePeak);
          fWorkErr = b;
          if (!streaming.empty()) fWorkErr = "Club: " + fWorkErr;
          if (played > es.rate) {
            std::snprintf(b, sizeof b, ", rendered inside at %g kHz", played / 1000);
            fWorkErr += b;
          }
        }
        if (ok && mainFile && !streaming.empty()) {  // the second master, from the same render
          if (std::lround(other.sr) != 44100) {
            al::dsp::HqPreset preset = al::dsp::HqPreset::reference;
            al::dsp::hqPresetById(es.filter, preset);
            al::dsp::HqConverter conv((int)std::lround(other.sr), 44100, preset);
            const size_t m = conv.frames(other.frames());
            for (std::vector<float>* v : {&other.L, &other.R}) {
              if (v->empty()) continue;
              std::vector<float> down(m);
              if (!conv.convert(v->data(), v->size(), 1, down.data(), 1, [this](double) { return !fCancel.load(); })) return std::string("cancelled");
              v->swap(down);
            }
            other.sr = 44100;
          }
          po.lufsTarget = -14;
          po.ceiling = -1;
          po.allow = allowS;
          po.limiter = true;
          const PostReport r = postProcess(other, po);
          wo.shape = shapeFor(es.dither, es.format, es.bits);
          ok = writeAudio(streaming, other, wo, err);
          if (!ok) return streaming + ": " + (err.empty() ? "it did not work" : err);
          if (es.report) {
            const std::string t = reportText("Fortuan export report", r, fs::path(streaming).filename().string());
            FILE* f = std::fopen((fs::path(streaming).replace_extension("").string() + " report.txt").c_str(), "wb");
            if (f) { std::fwrite(t.data(), 1, t.size(), f); std::fclose(f); }
          }
          char b[160];
          std::snprintf(b, sizeof b, "\nStreaming: %.1f LUFS, true peak %.1f dBTP", r.after.integrated, r.after.truePeak);
          fWorkErr += b;
        }
      }
      return ok ? "" : j.out + ": " + (err.empty() ? "it did not work" : err);
    };
    std::atomic<size_t> next{0};
    std::vector<std::string> errs(js.size());
    auto work = [&] {
      for (size_t k; (k = next++) < js.size();) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)   // the browser build has none
        try { errs[k] = write(k); }
        catch (const std::exception&) { errs[k] = js[k].out + ": not enough memory for a file this long"; }
#else
        errs[k] = write(k);
#endif
      }
    };
    std::vector<std::thread> team;
    for (size_t t = 1; t < std::min<size_t>({js.size(), played > es.rate ? 2u : 4u, std::max(1u, std::thread::hardware_concurrency())}); ++t) team.emplace_back(work);  // at most 4: each holds its whole file in memory
    work();
    for (auto& t : team) t.join();
    fWorkOk = true;
    for (auto& e : errs) if (!e.empty() && fWorkOk) { fWorkOk = false; fWorkErr = e; }
    fWorkDone = true;
  });
}

// the wave of the file being rendered, read from the part that is on disk already (a float WAV, two channels)
void BounceWave::start(const std::string& path, double frames) {
  if (fFile) std::fclose(fFile);
  fFile = nullptr;
  fPath = path;
  fFrames = std::max(1.0, frames);
  fAt = 0;
  peaks.assign(kBins, 0);
  std::error_code ec;
  fs::remove(path, ec);  // never the wave of the file before
}
void BounceWave::done() {
  if (fFile) std::fclose(fFile);
  fFile = nullptr;
}
bool BounceWave::read() {
  if (!fFile) {
    fFile = fPath.empty() ? nullptr : std::fopen(fPath.c_str(), "rb");
    if (!fFile) return false;
  }
  float buf[2 * 8192];
  bool any = false;
  for (int k = 0; k < 24; ++k) {  // at most 1.5 MB a call: it catches up over the next frames
    al::wav64::seek(fFile, kHead + fAt * 8);
    const size_t n = std::fread(buf, 8, 8192, fFile);
    if (!n) break;
    for (size_t i = 0; i < n; ++i) {
      const size_t bin = std::min((size_t)kBins - 1, (size_t)((double)(fAt + i) / fFrames * kBins));
      const float a = std::max(std::fabs(buf[2 * i]), std::fabs(buf[2 * i + 1]));
      if (a > peaks[bin]) peaks[bin] = a;
    }
    fAt += n;
    any = true;
  }
  return any;
}

void Exporter::poll() {
  fEngine.poll();  // the engine's answers (the bounce) come through its poll
  if (fState == Waiting && (fCancel || ready())) next();
  if (fState == Processing && fWorkDone.load()) {
    fWorker.join();
    fState = Idle;
    if (!fWorkOk) { finish(false, "Could not write " + fWorkErr); return; }
    for (size_t k = 0; k < fN; ++k) fWritten.push_back(fJobs[fAt + k].out);
    if (fJobs[fAt].only.empty()) fSummary = fWorkErr;
    if (fJobs[fAt].only.empty() && !fStreaming.empty()) fWritten.push_back(fStreaming);
    fAt += fN;
    fN = 1;
    next();
  }
}

std::vector<Exporter::Stem> Exporter::stems() const {
  std::vector<Stem> v;
  for (const Job& j : fJobs) if (!j.only.empty()) v.push_back({j.only.front(), j.out});
  return v;
}

void Exporter::finish(bool ok, const std::string& msg) {
  fState = Idle;
  fOk = ok;
  fSummary = msg;
  if (onDone) onDone();
}

double Exporter::progress() const {
  if (fJobs.empty()) return 0;
  double part = fState == Bouncing ? 0.8 * std::clamp(fEngine.bounceProgress(), 0.0, 1.0) : fState == Processing ? 0.9 : 0;
  return std::min(1.0, (fAt + part * fN) / (double)fJobs.size());
}

std::string Exporter::status() const {
  if (!busy()) return fSummary;
  if (fState == Waiting) return "Finishing clipsâ¦";
  char b[200];
  const Job& j = fJobs[std::min(fAt, fJobs.size() - 1)];
  const char* what = fState == Bouncing ? "Rendering" : "Writing";
  const int pct = (int)std::round(progress() * 100);
  if (fN > 1) std::snprintf(b, sizeof b, "%s %zu to %zu of %zu at once · %d%%", what, fAt + 1, fAt + fN, fJobs.size(), pct);
  else std::snprintf(b, sizeof b, "%s %s (%zu of %zu) · %d%%", what, j.name.c_str(), fAt + 1, fJobs.size(), pct);
  return b;
}

void Exporter::cancel() {
  fCancel = true;
  if (fState == Bouncing) fEngine.cancelBounce();
}

// ------------------------------------------------------------------------------------------------ the Export window
namespace {
using namespace ui;

// the picture of the render: what is done so far, from left to right
class WaveView : public ui::View {
 public:
  explicit WaveView(Exporter& ex) : fEx(ex) { height(64); }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const SkRect b = bounds();
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(x.th.display);
    c->drawRoundRect(b, ui::ctlCorner(6), ui::ctlCorner(6), p);
    const auto& w = fEx.wave().peaks;
    if (w.empty()) return;
    p.setColor(x.th.accent);
    const float step = b.width() / (float)w.size(), mid = b.centerY(), half = b.height() / 2 - 4;
    for (size_t i = 0; i < w.size(); ++i) {
      const float h = std::min(1.f, w[i]) * half;
      if (w[i] > 0) c->drawRect(SkRect::MakeLTRB(b.left() + step * i, mid - h - 0.5f, b.left() + step * (i + 1) - 0.4f, mid + h + 0.5f), p);
    }
  }
  std::string describe() const override { return "export wave"; }

 private:
  Exporter& fEx;
};

// Settings > Look > Sunrise on long jobs: a sun that rises over the horizon while the file is rendered, a tick every 10 %
class SunView : public ui::View {
 public:
  explicit SunView(Exporter& ex) : fEx(ex) { height(76); }
  void step() {  // drawn again only when the sun has moved
    const double q = fEx.progress();
    if (std::fabs(q - fQ) >= 0.004) { fQ = q; invalidate(); }
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const SkRect b = bounds();
    const float r = 46, cx = b.centerX(), cy = b.bottom() - 8;
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(1);
    p.setColor(ui::withAlpha(x.th.mut, 0.6f));
    c->drawLine(cx - r - 16, cy, cx + r + 16, cy, p);
    p.setColor(x.th.mut);
    for (int i = 0; i <= 10; ++i) {
      const float a = 3.14159265f * i / 10, k = r + 5, l = k + (i % 5 ? 4 : 8);
      c->drawLine(cx - k * std::cos(a), cy - k * std::sin(a), cx - l * std::cos(a), cy - l * std::sin(a), p);
    }
    const SkRect o = SkRect::MakeLTRB(cx - r, cy - r, cx + r, cy + r);
    p.setStrokeWidth(2);
    p.setColor(ui::withAlpha(x.th.unit, 0.18f));
    c->drawArc(o, 180, 180, false, p);
    p.setColor(x.th.unit);
    c->drawArc(o, 180, (float)(180 * fQ), false, p);
    p.setStyle(SkPaint::kFill_Style);
    p.setColor(x.th.unit);
    const float a = (float)(3.14159265 * fQ);
    c->drawCircle(cx - r * std::cos(a), cy - r * std::sin(a), 5, p);
  }
  std::string describe() const override { return "export sunrise"; }

 private:
  Exporter& fEx;
  double fQ = 0;
};

// one of the large choices at the top of the window: lit while its preset is the picked one
class BigChoice : public View {
 public:
  BigChoice(frame::Prefs& p, std::string preset, std::string title, std::string what) : fPrefs(p), fPreset(std::move(preset)), fTitle(std::move(title)) {
    height(56).padding(9).gap(2).grow();
    fHead = add<Label>(fTitle, 3, Label::Ink, 600);
    fHead->colorFn = [this](const ui::Theme& t) { return t.flat && lit() ? t.onAccent : t.ink; };
    fWhat = add<Label>(std::move(what), 1, Label::Lab);
    fWhat->colorFn = [this](const ui::Theme& t) { return t.flat && lit() ? ui::withAlpha(t.onAccent, 0.85f) : t.lab; };
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    ui::Face f;
    f.on = lit();
    f.hot = hovered();
    f.down = fDown;
    if (f.on != fWas) { fWas = f.on; fHead->refresh(); fWhat->refresh(); }  // their writing is another one on the accent
    ui::Lit lit(this, c, x);
    if (f.on) lit.lamp(bounds(), x.th.onTop);
    lit.ready();
    lit.button(bounds(), f);
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down && e.button == 0) { fDown = true; invalidate(); return true; }
    if (e.kind == PointerEvent::Up && fDown) {
      fDown = false;
      invalidate();
      if (bounds().contains(p.x(), p.y())) fPrefs.set("export.preset", Json(fPreset));
      return true;
    }
    return false;
  }
  bool key(const KeyEvent& e) override {
    if (e.key != Key::Enter) return false;
    fPrefs.set("export.preset", Json(fPreset));
    return true;
  }
  bool canFocus() const override { return true; }
  bool lit() const { return fPrefs.text("export.preset") == fPreset; }
  std::string describe() const override { return fTitle; }

 private:
  Label *fHead, *fWhat;
  bool fWas = false;
  frame::Prefs& fPrefs;
  std::string fPreset, fTitle;
  bool fDown = false;
};

// how far an export is: a bar, the percent, the time that is left (Ilja's pick XP1, 30 Dec 2026). Drawn again only when one of them changes
class ExportBar : public ui::View {
 public:
  explicit ExportBar(Exporter& ex) : fEx(ex) { height(34); }
  void begin(double now) { fT0 = now; fQ = 0; fPct = "0 %"; fLeft.clear(); invalidate(); }
  void step(double now) {
    const double q = std::clamp(fEx.progress(), 0.0, 1.0);
    if (now - fSaid >= 1 && now - fT0 >= 3 && q >= 0.03) {  // once a second, when there is something to reckon with
      fSaid = now;
      const double s = (now - fT0) * (1 - q) / q;
      const int n = s < 10 ? (int)std::ceil(s) : s < 60 ? (int)std::ceil(s / 5) * 5 : (int)std::ceil(s / 60);
      const std::string t = q >= 1 || n < 1 ? "" : std::to_string(n) + (s < 60 ? n == 1 ? " second left" : " seconds left" : n == 1 ? " minute left" : " minutes left");
      if (t != fLeft) { fLeft = t; invalidate(); }
    }
    if (std::fabs(q - fQ) * bounds().width() < 0.5 && q < 1) return;
    if (q == fQ) return;
    fQ = q;
    fPct = std::to_string((int)std::round(q * 100)) + " %";
    invalidate();
  }
  void full() { fQ = 1; fPct = "100 %"; fLeft.clear(); invalidate(); }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const float W = bounds().width();
    c->drawRect(SkRect::MakeXYWH(0, 0, W, 10), ui::fillP(x.th.display));
    c->drawRect(SkRect::MakeXYWH(0, 0, std::round(W * (float)fQ), 10), ui::fillP(x.th.accentFill));
    ui::textAt(c, x, fPct, 0, 28, 13, x.th.ink);
    if (!fLeft.empty()) ui::textAt(c, x, fLeft, W - ui::textW(x, fLeft, 13), 28, 13, x.th.lab);
  }
  std::string describe() const override { return "export bar"; }
  double shown() const { return fQ; }

 private:
  Exporter& fEx;
  double fQ = 0, fT0 = 0, fSaid = 0;
  std::string fPct = "0 %", fLeft;
};
// what it is doing, without the percent: the bar says it
std::string doing(const Exporter& ex) {
  const std::string s = ex.status();
  const size_t at = ex.busy() ? s.rfind(" · ") : std::string::npos;
  return at == std::string::npos ? s : s.substr(0, at);
}
// what a high-quality render does, in one line of boxes, and what the picked filter is for. Hidden while it is off.
class RenderPath : public ui::View {
 public:
  explicit RenderPath(frame::Prefs& p) : fPrefs(p) {
    gap(4);
    View* row = add<View>();
    row->row().alignItems(1).gap(6);
    for (int i = 0; i < 4; ++i) {
      if (i) row->add<Label>("→", 2, Label::Mut);
      auto* box = row->add<Box>(Box::Panel, 6, true);
      box->padding(6);
      fStep[i] = box->add<Label>("", 1, i == 1 ? Label::Accent : Label::Ink);
    }
    fWhy = add<Label>("", 1, Label::Lab);
    look();
  }
  void look() {
    const ExportSettings es = ExportSettings::fromPrefs(fPrefs);
    const double played = es.renderRate();
    setHidden(played <= es.rate);
    if (played <= es.rate) return;
    char a[48], b[48];
    std::snprintf(a, sizeof a, "Song plays at %g kHz", played / 1000);
    std::snprintf(b, sizeof b, "File at %g kHz", es.rate / 1000);
    al::dsp::HqPreset preset = al::dsp::HqPreset::reference;
    al::dsp::hqPresetById(es.filter, preset);
    const auto& f = al::dsp::hqPresetInfo(preset);
    fStep[0]->setText("Your song");
    fStep[1]->setText(a);
    fStep[2]->setText(std::string(f.name) + " filter");
    fStep[3]->setText(b);
    fWhy->setText(f.line);
  }

 private:
  frame::Prefs& fPrefs;
  Label* fStep[4] = {};
  Label* fWhy = nullptr;
};

// "Upsample and add detail": one finished file, the choices, one button. The work runs on the Improver's thread.
class ImprovePanel : public Box {
 public:
  ImprovePanel(FileServices& fsv, frame::AppFrame& fr, Improver& im, const std::string& path)
      : Box(Box::Panel2, 8, true), fFr(fr), fIm(im), fPath(path) {
    width(560).padding(14).gap(8);
    outset = 14;
    View* top = add<View>();
    top->row().alignItems(1).gap(10);
    ui::addWinTab(this, top, "Upsample File", [this] { window()->closeLayer(this); }, [] { return std::vector<ui::MenuItem>{}; });
    const auto name = fs::path(fs::u8path(path)).filename().u8string();
    add<Label>(std::string(name.begin(), name.end()), 2, Label::Ink)->typed();
    add<Label>("Your file stays. A new one is made beside it.", 1, Label::Lab);
    auto* sv = add<ScrollView>();
    sv->height(330);
    sv->content()->addChild(frame::makeSettingsList(fr.prefs, {"improve.rate", "improve.filter", "improve.detail", "improve.clarity", "improve.sharpen",
                                                             "improve.air", "improve.texture", "improve.warmth", "improve.crunch", "improve.bits", "improve.format"},
                                                    [this](const std::string& id) { fFr.cmds.run(id); }));
    fStatus = add<Label>(fIm.busy() ? "Still making another file…" : "", 2, Label::Lab);
    View* row = add<View>();
    row->row().alignItems(1).gap(8);
    row->add<Button>("Other file…", [&fsv, this] {
      FileServices* f = &fsv;
      window()->closeLayer(this);
      f->openImprove();
    });
    row->add<View>()->grow();
    fClose = row->add<Button>("Close", [this] {
      if (fMine && fIm.busy()) fIm.cancel();
      else window()->closeLayer(this);
    });
    fStart = row->add<Button>("Make new file", [this] {
      if (fIm.busy()) return;
      fIm.start(fPath, ImproveSettings::fromPrefs(fFr.prefs));
      fMine = true;
      fClose->setText("Cancel");
      animate();
    });
    fStart->setOn(true);
  }
  bool tick(double) override {
    if (!fMine) return false;
    if (fIm.busy()) {
      char b[32];
      std::snprintf(b, sizeof b, "Working… %d %%", (int)(fIm.progress() * 100));
      if (fStatus->text() != b) fStatus->setText(b);
      return true;
    }
    if (fIm.done()) fStatus->setText(fIm.note());
    fClose->setText("Close");
    fMine = false;
    return false;
  }
  bool key(const KeyEvent& e) override {
    if (e.key == Key::Escape && !(fMine && fIm.busy())) { window()->closeLayer(this); return true; }
    return false;
  }

 private:
  frame::AppFrame& fFr;
  Improver& fIm;
  std::string fPath;
  Label* fStatus = nullptr;
  Button *fClose = nullptr, *fStart = nullptr;
  bool fMine = false;
};

// what the file will say about the song, filled in from it; a change is kept in Song info (tempo and the song stay as they are)
class SongTags : public ui::View {
 public:
  class Thumb : public ui::View {
   public:
    Thumb() { width(40).height(40); }
    sk_sp<SkImage> im;
    void paint(SkCanvas* c, const ui::Ctx& x) override {
      const SkRect b = bounds();
      SkPaint p;
      p.setColor(ui::pageC(0xff0b0c11));
      c->drawRect(b, p);
      if (im) c->drawImageRect(im, b, SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
    }
  };
  SongTags(Host& host, std::function<song::Song*()> song, std::string artist, std::function<void()> changed)
      : fHost(host), fSong(std::move(song)), fArtist(std::move(artist)), fChanged(std::move(changed)) {
    gap(4);
    add<Label>("In the file", 2, Label::Lab);
    View* a = add<View>();
    a->row().alignItems(1).gap(6);
    field(0, a, "Title", 200);
    field(1, a, "Artist", 200);
    View* b = add<View>();
    b->row().alignItems(1).gap(6);
    field(2, b, "BPM", 60);
    field(3, b, "Key", 100);
    fThumb = b->add<Thumb>();
    b->add<Button>("Picture…", [this] { pick(); });
    b->add<Button>("No picture", [this] { setCover(""); });
    look();
  }
  void look() {
    song::Song* s = fSong();
    if (!s) return;
    const Tags t = songTags(*s, fArtist);
    const std::string v[4] = {t.title, t.artist, t.bpm > 0 ? std::to_string(t.bpm) : std::string(), t.key};
    for (int i = 0; i < 4; ++i) { fShown[i] = v[i]; fField[i]->setValue(v[i]); }
    fThumb->im = t.picture.empty() ? nullptr : decodePicture(t.picture);
    fThumb->invalidate();
  }
  // only what was changed is written into the song: what was filled in keeps following it
  void commit() {
    static const char* kKeys[4] = {"title", "artist", "tagBpm", "key"};
    song::Song* s = fSong();
    if (!s) return;
    fm::Value I = s->value().get("info");
    if (!I.isObj()) I = fm::emptyObj();
    bool any = false;
    for (int i = 0; i < 4; ++i)
      if (fField[i]->value() != fShown[i]) { fShown[i] = fField[i]->value(); I = fm::objWith(I, fm::key(kKeys[i]), fm::Value::str(fShown[i])); any = true; }
    if (!any) return;
    s->setSongKey("info", I, "Song info");
    if (fChanged) fChanged();
  }

 private:
  void field(int i, View* row, const char* name, float w) {
    row->add<Label>(name, 1, Label::Mut)->width(36);
    fField[i] = row->add<TextField>("", name, w);
    fField[i]->onEnter = [this](const std::string&) { commit(); };
  }
  void pick() {
    fHost.openFileDialog([this, alive = std::weak_ptr<bool>(fAlive)](std::vector<std::string> paths) {
      if (alive.expired() || paths.empty()) return;
      std::string bytes, err;
      song::Song* s = fSong();
      if (!s || !frame::readFile(paths[0], &bytes)) { window()->notify("Picture could not be read", 2); return; }
      if (!prepCover(bytes, err)) { window()->notify(err, 2); return; }
      setCover(s->keepCover(std::move(bytes)));
    });
  }
  void setCover(const std::string& id) {
    song::Song* s = fSong();
    if (!s) return;
    commit();
    fm::Value I = s->value().get("info");
    if (!I.isObj()) I = fm::emptyObj();
    I = id.empty() ? fm::objWithout(I, fm::key("coverId")) : fm::objWith(I, fm::key("coverId"), fm::Value::str(id));
    s->setSongKey("info", I, "Song info");
    if (fChanged) fChanged();
    look();
  }
  Host& fHost;
  std::function<song::Song*()> fSong;
  std::string fArtist, fShown[4];
  std::function<void()> fChanged;
  TextField* fField[4] = {};
  Thumb* fThumb = nullptr;
  std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
};

class ExportPanel : public Box {
 public:
  ExportPanel(FileServices& fsv, frame::AppFrame& fr, Exporter& ex, bool stemsOnly, std::function<void(ExportPanel*)> go,
              std::function<std::vector<std::string>()> look, std::string again)
      : Box(Box::Panel2, 8, true), fFr(fr), fEx(ex), fGo(std::move(go)), fLook(std::move(look)) {
    width(560).padding(14).gap(8);
    outset = 14;
    View* top = add<View>();
    top->row().alignItems(1).gap(10);
    if (stemsOnly) top->add<Label>("One file per track", 2, Label::Lab);
    ui::addWinTab(this, top, stemsOnly ? "Export stems" : "Export", [this] {
      if (fEx.busy()) fEx.cancel();
      else { fTags->commit(); window()->closeLayer(this); }
    }, [this] {
      return std::vector<ui::MenuItem>{{"Save as preset…", [this] { fFr.cmds.run("export.savePreset"); }},
                                       {"Delete preset", [this] { fFr.cmds.run("export.deletePreset"); }}};
    });
    View* big = add<View>();
    big->row().gap(8);
    fBig = {big->add<BigChoice>(fr.prefs, "streaming", "Streaming", "Spotify, YouTube: -14 LUFS"),
            big->add<BigChoice>(fr.prefs, "club", "Club", "Loud and full: -9 LUFS"),
            big->add<BigChoice>(fr.prefs, "both", "Both", "Club and Streaming files"),
            big->add<BigChoice>(fr.prefs, "archive", "Archive", "Exactly as mixed, 32 bit")};
    auto* sv = add<ScrollView>();
    sv->height(330);
    fTags = sv->content()->add<SongTags>(fsv.host(), [&fsv] { return fsv.song(); }, fr.prefs.text("names.mine"), [&fsv] { fsv.songEdited(); });
    sv->content()->addChild(frame::makeSettingsList(fr.prefs, {"export.preset", "export.format", "export.bitDepth", "export.flac", "export.mp3", "export.rate", "export.range",
                                                             "export.tail", "export.loudness", "export.normalize", "export.truePeak", "export.ceiling",
                                                             "export.dither", "export.render", "export.filter", "export.seedOn", "export.seed", "export.midi", "export.stems", "export.stemsByGroup", "export.returns", "export.report", "export.fileName"},
                                                       [this](const std::string& id) { fFr.cmds.run(id); }));
    View* pre = add<View>();
    pre->row().gap(8);
    pre->add<Button>("Save as preset…", [this] { fFr.cmds.run("export.savePreset"); });
    pre->add<Button>("Delete preset", [this] { fFr.cmds.run("export.deletePreset"); });
    pre->add<View>()->grow();
    pre->add<Button>("Upsample file…", [this] { fFr.cmds.run("file.improve"); });
    fPathView = add<RenderPath>(fr.prefs);
    fSun = add<SunView>(fEx);
    fSun->setHidden(true);
    fWave = add<WaveView>(fEx);
    fWave->setHidden(true);
    fCheck = add<View>();
    fCheck->gap(2);
    View* now = add<View>();
    now->row().alignItems(1).gap(12);
    fStatus = now->add<Label>("", 2, Label::Lab);
    fStatus->shrink(1);
    fBar = add<ExportBar>(fEx);
    fBar->setHidden(true);
    View* row = add<View>();
    row->row().alignItems(1).gap(8);
    row->add<View>()->grow();
    fClose = row->add<Button>("Close", [this] {
      if (fEx.busy()) fEx.cancel();
      else { fTags->commit(); window()->closeLayer(this); }
    });
    fAgain = row->add<Button>("Export again", [this, &fsv] { if (!fEx.busy()) { fTags->commit(); fsv.exportAgain(); } });
    fAgain->tip = again.empty() ? "Once more with these choices, as the next version" : "Once more with these choices, as " + again;
    fAgain->setHidden(again.empty());  // this song was not exported yet
    row->add<Button>("Hear as stream…", [this, &fsv] { if (!fEx.busy()) { fTags->commit(); fsv.openStream(); } })->tip = "Hear the song as Spotify or YouTube will send it";
    fStart = row->add<Button>("Export…", [this] { if (!fEx.busy() && fGo) { fTags->commit(); fGo(this); } });
    fStart->setOn(true);
    lookNow();
    fObs = fr.prefs.observe([this](const std::string& id) {
      if (id.rfind("export.", 0) != 0) return;
      for (BigChoice* b : fBig) b->invalidate();
      fPathView->look();
      if (!fEx.busy()) lookNow();
    });
  }
  ~ExportPanel() override { fFr.prefs.unobserve(fObs); }
  // the short check: what this export would do that may not be meant
  void lookNow() {
    fCheck->clearChildren();
    for (auto& l : fLook ? fLook() : std::vector<std::string>{}) fCheck->add<Label>("⚠ " + l, 2, Label::Ink);
    fCheck->setHidden(fCheck->children().empty());
  }
  void running() {
    fClose->setText("Cancel");
    fWave->setHidden(false);
    fAgain->setHidden(false);
    fAgain->tip = "Once more with these choices, as the next version";
    fSun->setHidden(!fFr.prefs.flag("look.sunrise"));
    fStatus->setText(doing(fEx));
    fBar->setHidden(false);
    fBar->begin(window() ? window()->now() : 0);
    animate();
  }
  bool tick(double now) override {
    fEx.poll();
    if (const std::string s = doing(fEx); fStatus->text() != s) fStatus->setText(s);
    if (!fSun->hidden()) fSun->step();
    if (fEx.busy()) fBar->step(now);
    if (fEx.busy()) {
      if (now - fWaveT > 0.1 && fEx.wave().read()) { fWaveT = now; fWave->invalidate(); }
      return true;
    }
    fClose->setText("Close");
    fSun->setHidden(true);
    if (fEx.ok()) fBar->full();
    else fBar->setHidden(true);
    return false;
  }
  bool key(const KeyEvent& e) override {
    if (e.key == Key::Escape && !fEx.busy()) { fTags->commit(); window()->closeLayer(this); return true; }
    return false;
  }
  Label* status() const { return fStatus; }

 private:
  frame::AppFrame& fFr;
  Exporter& fEx;
  std::function<void(ExportPanel*)> fGo;
  std::function<std::vector<std::string>()> fLook;
  std::vector<BigChoice*> fBig;
  RenderPath* fPathView = nullptr;
  SongTags* fTags = nullptr;
  int fObs = 0;
  View* fCheck;
  Label* fStatus;
  Button *fClose, *fStart, *fAgain;
  WaveView* fWave;
  ExportBar* fBar;
  SunView* fSun;
  double fWaveT = 0;
};

// an export without the Export window: how far it is, and a way out. The exporter goes on only while somebody asks it
class RenderBox : public Box {
 public:
  RenderBox(Exporter& ex, const std::string& title) : Box(Box::Panel2, 8, true), fEx(ex) {
    width(380).padding(16).gap(10);
    outset = 14;
    add<Label>(title, 1, Label::Ink);
    fBar = add<ExportBar>(ex);
    fStatus = add<Label>(doing(ex), 2, Label::Lab);
    fStatus->shrink(1);
    View* row = add<View>();
    row->row();
    row->add<View>()->grow();
    row->add<Button>("Cancel", [this] { fEx.cancel(); });
  }
  void attached() { fBar->begin(window()->now()); animate(); }
  bool tick(double now) override {
    ui::Window* w = window();
    fEx.poll();  // may open the next window: this one is only closed after it
    if (!fEx.busy()) { w->closeLayer(this); return false; }
    if (const std::string s = doing(fEx); fStatus->text() != s) fStatus->setText(s);
    fBar->step(now);
    return true;
  }
  bool key(const KeyEvent& e) override {
    if (e.key == Key::Escape) fEx.cancel();
    return true;
  }

 private:
  Exporter& fEx;
  Label* fStatus;
  ExportBar* fBar;
};
// asked: the command that started it must not end it when pressed again, only its own Cancel does
void showRender(ui::Window& w, Exporter& ex, const std::string& title, bool asked = false) {
  auto* box = static_cast<RenderBox*>(w.openLayer(std::make_unique<RenderBox>(ex, title), {0, 0}, true));
  box->question = asked;
  box->attached();
}

// an audio file as the song's own: WAV, FLAC, OGG, M4A and MP3 by their bytes, AIFF through the Sample browser's reader. It keeps its
// own sample rate; the engine converts it when the song is loaded.
bool loadForSong(const std::string& path, Pcm& p, std::string& err) {
  std::string low = path;
  for (char& c : low) c = (char)std::tolower((unsigned char)c);
  if (fs::path(low).extension().string().rfind(".aif", 0) == 0) {
    smp::Pcm a;
    if (!smp::decodeFile(path, a, 1e9, &err)) return false;
    p.sr = a.sr;
    p.loop = a.loop;
    p.L = std::move(a.L);
    if (a.ch > 1) p.R = std::move(a.R); else p.R.clear();
    return true;
  }
  return readAudio(path, p, err);
}
}  // namespace

// ------------------------------------------------------------------------------------------------ services

FileServices::FileServices(Host& host, ui::Window& win, frame::AppFrame& frame, ui::ArrangeScreen* arr)
    : fHost(host), fWin(win), fFrame(frame), fArr(arr) {
  sk_sp<SkFontMgr> fonts = host.fontMgr();
  song::Song::previews = [fonts, this](const song::Song& s) -> std::vector<std::pair<std::string, std::string>> {
    if (!fFrame.prefs.flag("project.pictures")) return {{"preview/icon.png", ""}, {"preview/wide.png", ""}};
    return songPreviews(s, fonts);
  };
  frame.songPicture = [](const std::string& path, int width) { return songPicture(path, width); };
  watchExportPresets(fFrame.prefs);
  registerCommands();
  installRecord();
  if (fArr) installSound();
}
FileServices::~FileServices() {
  fFrame.prefs.unobserve(fImproveObs);
  fImprove.reset();  // waits for a file in the making
  frame::settingLive()["export.seed"] = {};
  frame::settingLive()["export.filter"] = {};
  frame::settingLive()["improve.filter"] = {};
  uninstallRecord();
  uninstallSound();
  if (fTracksDir.empty()) return;  // closed while the tracks were rendered
  fExp.reset();
  std::error_code ec;
  fs::remove_all(fTracksDir, ec);
}

void FileServices::openImprove(const std::string& path) {
  if (path.empty()) {
    fHost.openFileDialog([this](std::vector<std::string> paths) {
      if (!paths.empty()) openImprove(paths.front());
    });
    return;
  }
  if (!fImprove) fImprove = std::make_unique<Improver>();
  fWin.openLayer(std::make_unique<ImprovePanel>(*this, fFrame, *fImprove, path), {0, 0}, true);
}

void FileServices::registerCommands() {
  for (const char* id : {"export.filter", "improve.filter"}) {
    frame::settingLive()[id].hint = [this, id] {
      al::dsp::HqPreset p = al::dsp::HqPreset::reference;
      al::dsp::hqPresetById(fFrame.prefs.text(id), p);
      return std::string(al::dsp::hqPresetInfo(p).line);
    };
  }
  // a picked detail preset fills the five sliders; a slider moved by hand makes it "my own"
  fImproveObs = fFrame.prefs.observe([this](const std::string& id) {
    if (fSettingDetail || id.rfind("improve.", 0) != 0) return;
    fSettingDetail = true;
    if (id == "improve.detail") applyDetailPreset(fFrame.prefs, fFrame.prefs.text("improve.detail"));
    else if (id == "improve.clarity" || id == "improve.sharpen" || id == "improve.air" || id == "improve.texture" || id == "improve.warmth")
      fFrame.prefs.set("improve.detail", Json("custom"));
    fSettingDetail = false;
  });
  auto C = [this](const char* id, const char* title, const char* group, std::function<void()> run, Key key = Key::Unknown, uint32_t mods = 0,
                  const char* kw = "") {
    frame::CommandDef d;
    d.id = id; d.title = title; d.group = group; d.run = std::move(run); d.key = key; d.mods = mods; d.keywords = kw;
    fFrame.cmds.add(std::move(d));
  };
  C("file.saveAs", "Save As…", "File", [this] { saveAs(); }, Key::S, kPrimary | kShift, "save copy new name");
  C("file.export", "Export…", "File", [this] { openExport(false); }, Key::E, kPrimary | kShift, "bounce render mixdown wav flac mp3");
  C("file.improve", "Upsample file…", "File", [this] { openImprove(); }, Key::Unknown, 0, "upsample resample clarity sharpen enhance detail wav hqplayer");
  C("file.quickMix", "Quick export: mixdown", "File", [this] { quickExport(false); }, Key::Unknown, 0, "bounce render fast");
  C("file.quickStems", "Quick export: stems", "File", [this] { quickExport(true); }, Key::Unknown, 0, "bounce render tracks fast");
  C("file.hearStream", "Hear as Stream…", "File", [this] { openStream(); }, Key::Unknown, 0, "spotify youtube codec lossy ogg opus streaming preview");
  C("file.exportStems", "Export stems…", "File", [this] { openExport(true); }, Key::Unknown, 0, "bounce render tracks separately");
  if (fArr) fArr->importAudioAt = [this](int track, double beat) {  // a double-click on an empty audio track
    fHost.openFileDialog([this, track, beat](std::vector<std::string> paths) {
      if (addAudio) { addAudio(std::move(paths), track, beat); return; }
      int n = 0;
      std::string err;
      for (auto& p : paths) if (placeAudioAt(p, track, beat, err)) ++n;
      if (!n && !paths.empty()) fWin.notify("Could not place audio: " + err, 3);
    });
  };
  C("file.exportStemsOnly", "Export stems (one file per track)…", "File", [this] { openExport(true, true); }, Key::Unknown, 0, "bounce render tracks only");
  C("file.exportAgain", "Export again (next version)", "File", [this] { exportAgain(); }, Key::E, kPrimary | kAlt, "bounce render repeat version last");
  C("export.savePreset", "Save export choices as a preset…", "File", [this] {
    ui::askText(fWin, "Name this export preset", "My export", [this](const std::string& n) {
      if (n.empty()) return;
      saveExportPreset(fFrame.prefs, n);
      fWin.notify("Export preset “" + n + "” saved on this computer", 1);
    });
  }, Key::Unknown, 0, "mixdown settings");
  C("export.seed", "New seed for this song's renders", "File", [this] {
    song::Song* s = fArr ? fArr->song() : nullptr;
    if (!s) { fWin.notify("Open a song first", 0); return; }
    s->setSongKey("seed", fm::Value::num((double)(std::random_device{}() % 1000000000u)));
    fArr->edited(false);
    fWin.notify("New seed: " + std::to_string((long long)s->value().get("seed").num()) + ". Reverbs and dither come out a little differently, then stay that way", 1);
  }, Key::Unknown, 0, "random export same sound reverb dither");
  frame::settingLive()["export.seed"].button = [] { return std::string("New seed"); };
  frame::settingLive()["export.seed"].hint = [this] {
    const song::Song* s = fArr ? fArr->song() : nullptr;
    const long long n = s ? s->exportSeed() : -1;
    return n < 0 ? std::string("Fixed seed is off: every export draws new random numbers") : "Now " + std::to_string(n) + ", saved in the song. The same song with the same seed gives the same file";
  };
  C("export.deletePreset", "Delete picked export preset", "File", [this] {
    if (deleteExportPreset(fFrame.prefs)) fWin.notify("Preset deleted", 1);
    else fWin.notify("Pick one of your own presets to delete it. The built-in ones stay", 0);
  }, Key::Unknown, 0, "mixdown settings");
  C("arr.placeAudio", "Place an audio file at playhead…", "File", [this] { importAudio(); }, Key::I, kPrimary | kShift, "import wav flac mp3 aiff ogg m4a aac caf acid apple loop");
  C("transport.record", "Record", "Transport", [this] { toggleRecord(); }, Key::R, 0, "record take input microphone notes midi overdub");
  if (auto* r = fFrame.cmds.find("transport.record")) {
    frame::CommandDef d = *r;
    d.checked = [this] { return recording(); };
    fFrame.cmds.add(std::move(d));
  }
  C("file.importElectron", "Bring over projects from the old Fortuan app", "File", [this] {
      std::string msg;
      importFromElectron(electronMigrateDir(), msg);
      fWin.notify(msg, 0);
    }, Key::Unknown, 0, "migrate electron import projects");
}

std::string FileServices::electronMigrateDir() const {
  // the Electron app's MG1 export: <appData>/AudioLab/migrate (docs/native-migration.md section 4); our settings
  // folder is <appData>/Fortuan Native
  return (fs::path(fHost.settingsDir()).parent_path() / "AudioLab" / "migrate").string();
}

song::Song* FileServices::song() const { return fArr ? fArr->song() : nullptr; }
void FileServices::songEdited() { if (fArr) fArr->edited(false); }

void FileServices::openStream() {
  if (!fArr || !fArr->song()) { fWin.notify("Open a song first", 2); return; }
  if (fExp && fExp->busy()) { fWin.notify("An export is still running", 2); return; }
  if (fArr->playing()) fArr->stop();
  std::function<void()> begin;
  const std::string work = (fs::temp_directory_path() / ("fortuan-stream-" + std::to_string(std::random_device{}()))).string();
  auto panel = makeStreamPanel(*fArr->song(), fArr->engine(), ExportSettings::fromPrefs(fFrame.prefs), fArr->cursor(), work, begin);
  fWin.openLayer(std::move(panel), {0, 0}, true);
  begin();
}

void FileServices::openExport(bool stems, bool only) {
  if (!fArr || !fArr->song()) { fWin.notify("Open a song first", 2); return; }
  if (stems && !only) fFrame.prefs.set("export.stems", Json(true));
  song::Song& s = *fArr->song();
  const std::string work = s.audioDir().empty() ? (fs::temp_directory_path() / "fortuan-export").string() : fs::path(s.audioDir()).parent_path().string();
  if (!fExp || fExp->busy() == false) fExp = std::make_unique<Exporter>(s, fArr->engine(), work);
  Exporter* ex = fExp.get();
  ex->ready = [a = fArr] { return a->clipsReady(); };
  auto settings = [this, only] {
    ExportSettings es = ExportSettings::fromPrefs(fFrame.prefs);
    es.songTags = true;
    es.artist = fFrame.prefs.text("names.mine");
    if (only) { es.stems = true; es.mix = false; }
    return es;
  };
  auto panel = std::make_unique<ExportPanel>(*this, fFrame, *ex, only, [this, ex, only, settings](ExportPanel* p) {
    ExportSettings es = settings();
    song::Song& s = *fArr->song();
    std::string name = exportFileName(es.fileName, s.name) + formatExt(es.format);
    std::string dir = s.path.empty() ? "" : fs::path(s.path).parent_path().string();
    fHost.saveFileDialog(dir.empty() ? name : (fs::path(dir) / name).string(), [this, ex, p, es, only](std::string out) {
      if (!out.empty()) runExport(ex, p, es, out, only);
    });
  }, [this, settings]() -> std::vector<std::string> {
    if (!fArr->song()) return {};
    const std::string last = lastExport(), dir = !last.empty() ? last : fArr->song()->path;
    return exportCheck(*fArr->song(), settings(), fArr->cursor(), dir.empty() ? "" : fs::path(dir).parent_path().string());
  }, [this] { const std::string l = lastExport(); return l.empty() ? l : "“" + fs::path(nextVersion(l)).filename().string() + "”"; }());
  fPanel = fWin.openLayer(std::move(panel), {0, 0}, true);
}

void FileServices::runExport(Exporter* ex, ui::View* panel, const ExportSettings& es, const std::string& out, bool only) {
  auto* p = static_cast<ExportPanel*>(panel);
  if (fArr->playing()) fArr->stop();
  std::string err;
  if (!ex->start(es, out, fArr->cursor(), err)) { p->status()->setText("Could not start: " + err); return; }
  rememberExport(out, only);
  ex->onDone = [this, ex, note = exportNote ? exportNote() : std::string()] {
    fWin.notify(ex->summary() + (ex->ok() && !note.empty() ? ". " + note : ""), !ex->ok() ? 3 : note.empty() ? 1 : 2);
  };
  p->running();
}

// where each song was exported to last, by its file (or its name while it has none): the newest 40
static std::string exportKey(const song::Song& s) { return s.path.empty() ? s.name : s.path; }
void FileServices::rememberExport(const std::string& out, bool only) {
  const std::string key = exportKey(*fArr->song());
  Json all = fFrame.prefs.get("export.last"), next = Json::object(), one = Json::object();
  size_t skip = all.o.size() >= 40 ? all.o.size() - 39 : 0;
  for (auto& kv : all.o) { if (skip) { --skip; continue; } if (kv.first != key) next.set(kv.first, kv.second); }
  one.set("out", out);
  one.set("only", only);
  next.set(key, one);
  fFrame.prefs.set("export.last", next);
}
std::string FileServices::lastExport(bool* only) const {
  if (!fArr || !fArr->song()) return "";
  const Json all = fFrame.prefs.get("export.last");
  const Json* one = all.find(exportKey(*fArr->song()));
  if (!one) return "";
  if (only) *only = one->find("only") && one->find("only")->boolean(false);
  return one->get("out");
}

void FileServices::exportAgain() {
  if (!fArr || !fArr->song()) { fWin.notify("Open a song first", 2); return; }
  if (fExp && fExp->busy()) { fWin.notify("An export is still running", 2); return; }
  bool only = false;
  const std::string last = lastExport(&only);
  std::error_code ec;
  if (last.empty() || !fs::is_directory(fs::path(last).parent_path(), ec)) { openExport(false); return; }  // not exported yet, or its folder is gone
  bool open = false;
  for (ui::View* l : fWin.layers()) open = open || l == fPanel;
  if (!open) openExport(only, only);
  ExportSettings es = ExportSettings::fromPrefs(fFrame.prefs);
  es.songTags = true;
  es.artist = fFrame.prefs.text("names.mine");
  if (only) { es.stems = true; es.mix = false; }
  runExport(fExp.get(), fPanel, es, nextVersion(withExt(last, es.format)), only);
}

void FileServices::quickExport(bool stems) {
  if (!fArr || !fArr->song()) { fWin.notify("Open a song first", 2); return; }
  if (fExp && fExp->busy()) { fWin.notify("An export is running already", 2); return; }
  song::Song& s = *fArr->song();
  ExportSettings es = ExportSettings::fromPrefs(fFrame.prefs);
  es.stems = stems;
  es.songTags = true;
  es.artist = fFrame.prefs.text("names.mine");
  const std::string work = s.audioDir().empty() ? (fs::temp_directory_path() / "fortuan-export").string() : fs::path(s.audioDir()).parent_path().string();
  const std::string name = exportFileName(es.fileName, s.name) + formatExt(es.format);
  const std::string dir = s.path.empty() ? "" : fs::path(s.path).parent_path().string();
  fHost.saveFileDialog(dir.empty() ? name : (fs::path(dir) / name).string(), [this, es, work](std::string out) {
    if (out.empty() || !fArr->song()) return;
    if (fArr->playing()) fArr->stop();
    fExp = std::make_unique<Exporter>(*fArr->song(), fArr->engine(), work);
    Exporter* ex = fExp.get();
    ex->ready = [a = fArr] { return a->clipsReady(); };
    ex->onDone = [this, ex, note = exportNote ? exportNote() : std::string()] {
    fWin.notify(ex->summary() + (ex->ok() && !note.empty() ? ". " + note : ""), !ex->ok() ? 3 : note.empty() ? 1 : 2);
  };
    std::string err;
    if (!ex->start(es, out, fArr->cursor(), err)) { fWin.notify("Could not start export: " + err, 3); return; }
    rememberExport(out, false);
    showRender(fWin, *ex, es.stems ? "Exporting stems" : "Exporting song");
  });
}

void FileServices::renderTracks(const TrackRender& how, std::function<void(const std::vector<Exporter::Stem>&)> done) {
  if (!fArr || !fArr->song()) { fWin.notify("Open a song first", 2); return; }
  if (fExp && fExp->busy()) { fWin.notify("An export is running already", 2); return; }
  if (fArr->playing()) fArr->stop();
  ExportSettings es;  // the plain sound: nothing made louder, nothing limited
  es.mix = es.report = es.limiter = false;
  es.stems = true;
  es.dither = "off";  // 24 bit; silence stays silence and takes no room
  es.only = how.only;
  es.preFader = how.preFader;
  es.returns = how.returns;
  es.level = how.level;
  es.stemDir = how.dir;
  es.songInStemName = false;
  if (how.flac) es.format = Format::Flac;
  else if (how.level) es.bits = 32;  // a loud track is not cut
  const std::string dir = (fs::temp_directory_path() / ("fortuan-tracks-" + fm::edits::newId())).string();
  std::error_code ec;
  fs::create_directories(dir, ec);
  fTracksDir = dir;
  fExp = std::make_unique<Exporter>(*fArr->song(), fArr->engine(), dir);
  Exporter* ex = fExp.get();
  ex->ready = [a = fArr] { return a->clipsReady(); };
  ex->onDone = [this, ex, dir, done] {
    if (!ex->ok()) fWin.notify(ex->summary(), 3);
    done(ex->ok() ? ex->stems() : std::vector<Exporter::Stem>());
    std::error_code e2;
    fs::remove_all(dir, e2);
    fTracksDir.clear();
  };
  std::string err;
  if (!ex->start(es, (fs::path(dir) / (how.flac ? "song.flac" : "song.wav")).string(), 0, err)) {
    fs::remove_all(dir, ec);
    fWin.notify("Could not start export: " + err, 3);
    return done({});
  }
  showRender(fWin, *ex, "Rendering tracks", true);
}

void FileServices::saveAs(std::function<void(bool)> done) {
  if (!fArr || !fArr->song()) { fWin.notify("Open a song first", 2); return; }
  song::Song& s = *fArr->song();
  std::string name = (s.name.empty() ? std::string("Song") : s.name) + ".421";
  std::string dir = s.path.empty() ? fFrame.prefs.text("project.folder") : fs::path(s.path).parent_path().string();
  auto save = [this, done](std::string p) {
    if (p.empty() || !fArr->song()) { if (done) done(false); return; }
    if (fs::path(p).extension() != ".421") p += ".421";
    std::string err;
    fArr->finishAutoTrim();
    song::Song& s = *fArr->song();
    if (!s.save(p, err)) { fWin.notify("Could not save: " + err, ui::kMustSee); if (done) done(false); return; }
    s.name = fs::path(p).stem().string();
    if (onSavedAs) onSavedAs();
    fFrame.session.project = p;
    fFrame.session.addRecent(p);
    fWin.notify("Saved " + fm::pf::baseOf(p), 1);
    if (done) done(true);
  };
  const std::string at = dir.empty() ? name : (fs::path(dir) / name).string();
  if (done || !saveOther) return fHost.saveFileDialog(at, save);  // somebody waits for the song itself
  const std::vector<Host::SaveKind> kinds = {{"Fortuan Song", "421"}, {"Save for Live (.als)", "als"}, {"DAWproject", "dawproject"}};
  fHost.saveFileDialog(at, kinds, [this, save, kinds](std::string p, int kind) {
    if (p.empty() || kind <= 0 || kind >= (int)kinds.size()) return save(std::move(p));
    const std::string& ext = kinds[(size_t)kind].ext;
    fs::path to(p);
    if (to.extension() == ".421") to.replace_extension();
    if (to.extension() != "." + ext) to += "." + ext;
    saveOther(to.string(), ext);  // the song stays the one it is
  });
}

bool FileServices::placeAudio(const std::string& path, std::string& err) {
  return fArr ? placeAudioAt(path, fArr->selTrack, fArr->cursor(), err) : (err = "no song is open", false);
}

bool FileServices::placeAudioAt(const std::string& path, int track, double beat, std::string& err) {
  if (!fArr || !fArr->song()) { err = "no song is open"; return false; }
  Pcm p;
  return loadForSong(path, p, err) && !placePcm(p, fs::path(path).stem().string(), track, beat, err).empty();
}

bool FileServices::readForSong(const std::string& path, Pcm& p, std::string& err) { return loadForSong(path, p, err); }

std::string FileServices::placePcm(const Pcm& p, const std::string& name, int track, double beat, std::string& err) {
  if (!fArr || !fArr->song()) { err = "no song is open"; return ""; }
  song::Song& s = *fArr->song();
  std::string buf = s.addAudio(p.L, p.R, p.sr, err);
  if (buf.empty()) return "";
  int t = -1;
  const size_t steps = s.history().undoSteps().size();
  std::string id = s.addAudioClip(track, buf, beat, name, &t);
  if (id.empty()) { err = "the clip could not be added"; return ""; }
  timing::settleNewClip(s, id, fArr->autoWarp, p.loop.get(), p.L.data(), p.R.empty() ? nullptr : p.R.data(), p.frames(), p.sr, name, steps);
  fArr->selTrack = t;
  fArr->edited(true);
  return id;
}

void FileServices::importAudio() {
  if (!fArr || !fArr->song()) { fWin.notify("Open a song first", 2); return; }
  fHost.openFileDialog([this](std::vector<std::string> paths) {
    if (addAudio) { addAudio(std::move(paths), fArr->selTrack, fArr->cursor()); return; }
    int n = 0;
    std::string err;
    for (auto& p : paths) if (placeAudio(p, err)) ++n;
    if (n) fWin.notify("Placed " + std::to_string(n) + " audio file" + (n == 1 ? "" : "s") + " at the playhead", 1);
    else if (!paths.empty()) fWin.notify("Could not place audio: " + err, 3);
  });
}

std::string recordProblem(const std::string& answer) {
  bool ok = false;
  const Json j = Json::parse("{" + answer + "}", &ok);
  const std::string e = ok ? j.get("error") : answer;
  auto has = [&](const char* w) { return e.find(w) != std::string::npos; };
#ifdef _WIN32
  const char* privacy = "Allow it in Windows Settings > Privacy & security > Microphone, then press Record again.";
#else
  const char* privacy = "Allow Fortuan in System Settings > Privacy & Security > Microphone, then start Fortuan again.";
#endif
  if (has("microphone asked")) return "macOS asks if Fortuan may use the microphone. Allow it, then press Record again.";
  if (has("microphone refused") || has("0x80070005")) return std::string("Fortuan is not allowed to use the microphone. ") + privacy;
  if (has("no input is connected")) return "No microphone or audio input is connected. Connect one, then press Record again.";
  if (has("the chosen input is not connected")) return "The input chosen in Settings > Audio is not connected. Connect it or choose another one there.";
  if (has("has no inputs")) return "The input chosen in Settings > Audio has no inputs. Choose another one there.";
  if (has("the input has ")) return "This input has fewer channels than the track asks for. Choose another input channel for the track.";
  if (has("exporting")) return "An export is running. Record again when it is finished.";
  if (has("already recording")) return "The last recording is still being finished. Press Record again in a moment.";
  return e.empty() ? "The sound engine gave no reason. Check the input in Settings > Audio." : "Input could not be opened (" + utf8::cut(e, 160) + "). Check it in Settings > Audio.";
}

void FileServices::importSample(std::function<void(const std::string&)> done, const std::string& path) {
  if (!fArr || !fArr->song()) { fWin.notify("Open a song first", 2); return; }
  auto take = [this, done = std::move(done)](std::vector<std::string> paths) {
    if (paths.empty() || !fArr->song()) return;
    Pcm p;
    std::string err, id;
    if (loadForSong(paths[0], p, err)) id = fArr->song()->addAudio(p.L, p.R, p.sr, err);
    if (id.empty()) { fWin.notify("Could not read that file: " + err, 3); return; }
    done(id);
    fWin.notify(fs::path(paths[0]).filename().string() + " loaded into the instrument", 1);
  };
  if (path.empty()) fHost.openFileDialog(std::move(take)); else take({path});
}

// ---- the Electron app's migrate folder (first start)
void FileServices::autoImportFromElectron() {
  std::string dir = electronMigrateDir(), ready, done;
  if (!frame::readFile(dir + "/READY", &ready)) return;
  frame::readFile(fHost.settingsDir() + "/migrated-from-electron.txt", &done);
  if (done == ready) return;
  std::string msg;
  importFromElectron(dir, msg);
  fWin.notify(msg, 0);
}

int FileServices::importFromElectron(const std::string& dir, std::string& msg) {
  std::error_code ec;
  if (!fs::exists(fs::path(dir) / "READY", ec)) { msg = "The old app has not handed over any projects"; return 0; }
  std::string idx;
  frame::readFile(dir + "/projects/index.json", &idx);
  // the projects go into Music/Fortuan/From the old app (as .audiolab files, which open as they are; a save makes a .421)
  fs::path home = fs::path(fHost.settingsDir()).parent_path().parent_path().parent_path();
  const char* h = std::getenv("HOME");
  if (h && *h) home = h;
  else if (const char* u = std::getenv("USERPROFILE")) home = u;
  fs::path to = home / "Music" / "Fortuan" / "From old app";
  fs::create_directories(to, ec);
  int n = 0;
  for (auto& e : fs::directory_iterator(fs::path(dir) / "projects", ec)) {
    if (e.path().extension() != ".audiolab" && e.path().extension() != ".421") continue;
    fs::path dst = to / e.path().filename();
    if (!fs::exists(dst, ec)) fs::copy_file(e.path(), dst, ec);
    if (!ec) { fFrame.session.addRecent(dst.string()); ++n; }
  }
  // remember that this hand-over was taken (the READY stamp), so a later start does not import it again
  std::string ready;
  frame::readFile(dir + "/READY", &ready);
  frame::writeFileAtomic(fHost.settingsDir() + "/migrated-from-electron.txt", ready);
  msg = n ? "Brought over " + std::to_string(n) + " project" + (n == 1 ? "" : "s") + " from the old Fortuan app into " + to.string()
          : "Old app's hand-over had no projects";
  return n;
}

// ------------------------------------------------------------------------------------------------ cover pictures

sk_sp<SkImage> decodePicture(const std::string& bytes) {
  auto data = SkData::MakeWithCopy(bytes.data(), bytes.size());
  SkCodec::Result r;
  std::unique_ptr<SkCodec> c = SkPngDecoder::IsPng(bytes.data(), bytes.size()) ? SkPngDecoder::Decode(data, &r)
                             : SkJpegDecoder::IsJpeg(bytes.data(), bytes.size()) ? SkJpegDecoder::Decode(data, &r) : nullptr;
  if (!c || c->dimensions().width() > 8192 || c->dimensions().height() > 8192) return nullptr;
  return SkCodecs::DeferredImage(std::move(c));
}

bool prepCover(std::string& bytes, std::string& err) {
  constexpr size_t kMax = 8u << 20;
  if (bytes.size() > kMax) { err = "Picture is bigger than 8 MB"; return false; }
  sk_sp<SkImage> im = decodePicture(bytes);
  if (!im) { err = "Pick a JPEG or PNG picture, 8192 pixels at most"; return false; }
  const int big = std::max(im->width(), im->height());
  if (big > 2048) {
    const float k = 2048.f / (float)big;
    sk_sp<SkSurface> surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(std::max(1, (int)std::lround(im->width() * k)), std::max(1, (int)std::lround(im->height() * k))));
    if (!surf) { err = "Not enough memory for picture"; return false; }
    surf->getCanvas()->drawImageRect(im, SkRect::MakeWH((float)surf->width(), (float)surf->height()), SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
    SkPixmap pm;
    SkDynamicMemoryWStream out;
    const bool isPng = bytes[0] != '\xff';
    SkJpegEncoder::Options jo;
    jo.fQuality = 90;
    if (!surf->peekPixels(&pm) || !(isPng ? SkPngEncoder::Encode(&out, pm, {}) : SkJpegEncoder::Encode(&out, pm, jo))) { err = "That picture could not be used"; return false; }
    sk_sp<SkData> d = out.detachAsData();
    bytes.assign((const char*)d->data(), d->size());
    if (bytes.size() > kMax) { err = "Picture is bigger than 8 MB"; return false; }
  }
  return true;
}

}  // namespace fn::files
