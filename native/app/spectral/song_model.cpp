// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP, worker spectral): SpectralModel over today's song::Song and the arrangement's selection, and
// the one call AppCore makes (install). c.cd.sp is written into the song value as one undo step; the clip's audio is the
// decoded buffer (Song::writeAudio's float WAV). Extract puts the sound on a new audio track (Song::addAudio, saved in the
// .421); Hear plays the selection through 421Thalamus's preview voice (task NGP2).
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <filesystem>
#include <fstream>

#include "arrange/arrange.h"
#include "clipfx/pitch.h"
#include "clipfx/settings.h"
#include "json.h"
#include "song/song.h"
#include "spectral/view.h"

namespace fn::spectral {
namespace {

bool readWavF32(const std::string& path, Chans& out, double& sr) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::string b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (b.size() < 44 || b.compare(0, 4, "RIFF") != 0 || b.compare(8, 4, "WAVE") != 0) return false;
  size_t p = 12;
  int ch = 0, fmt = 0, bits = 0;
  uint32_t rate = 0;
  while (p + 8 <= b.size()) {
    uint32_t sz;
    std::memcpy(&sz, b.data() + p + 4, 4);
    std::string id = b.substr(p, 4);
    if (id == "fmt ") {
      uint16_t v16;
      std::memcpy(&v16, b.data() + p + 8, 2); fmt = v16;
      std::memcpy(&v16, b.data() + p + 10, 2); ch = v16;
      std::memcpy(&rate, b.data() + p + 12, 4);
      std::memcpy(&v16, b.data() + p + 22, 2); bits = v16;
    } else if (id == "data") {
      if (fmt != 3 || bits != 32 || ch < 1) return false;
      size_t frames = std::min<size_t>(sz, b.size() - p - 8) / (4 * ch);
      out.assign(std::min(ch, 2), std::vector<float>(frames));
      const char* d = b.data() + p + 8;
      for (size_t i = 0; i < frames; ++i)
        for (int c = 0; c < (int)out.size(); ++c) std::memcpy(&out[c][i], d + (i * ch + c) * 4, 4);
      sr = rate;
      return true;
    }
    p += 8 + sz + (sz & 1);
  }
  return false;
}


// the layers' sounds while the view is open: read once, up to 600 MB of them, else from the disk each time
struct Keep {
  std::mutex m;
  std::map<std::string, std::shared_ptr<const Chans>> had;
  size_t bytes = 0;
  std::shared_ptr<const Chans> get(const std::string& file) {
    std::lock_guard<std::mutex> g(m);
    if (auto it = had.find(file); it != had.end()) return it->second;
    auto x = std::make_shared<Chans>();
    double sr = 0;
    if (!readWavF32(file, *x, sr) || x->empty()) return nullptr;
    const size_t n = x->size() * (*x)[0].size() * sizeof(float);
    if (bytes + n <= 600u << 20) { had[file] = x; bytes += n; }
    return x;
  }
  void drop() { std::lock_guard<std::mutex> g(m); had.clear(); bytes = 0; }
};

class SongModel : public SpectralModel {
 public:
  SongModel(ui::ArrangeScreen* a, ui::Window& w) : fArr(a), fWin(&w) {
    std::error_code ec;
    fDir = (std::filesystem::temp_directory_path(ec) / "fortuan-spectral").string();
  }
  song::Song* song() const { return fArr ? fArr->song() : nullptr; }
  const song::Clip* clip(const std::string& id, int& ti, int& ci) const {
    song::Song* s = song();
    if (!s || !s->findClip(id, ti, ci)) return nullptr;
    return &s->tracks[ti].clips[ci];
  }
  std::string selectedAudioClip() const override {
    if (!fArr) return "";
    int ti, ci;
    for (auto& id : fArr->selected())
      if (const song::Clip* c = clip(id, ti, ci); c && !c->midi && !c->buf.empty()) return id;
    return "";
  }
  std::string clipName(const std::string& id) const override {
    int ti, ci;
    const song::Clip* c = clip(id, ti, ci);
    if (!c) return "";  // gone
    return !c->name.empty() ? c->name : "Audio clip";
  }
  bool clipAudio(const std::string& id, Chans& out, double& sr, double& spb) override {
    ClipSource s;
    if (!clipSource(id, s)) return false;
    out = s.laid ? s.laid(*s.raw) : *s.raw;
    sr = s.sr;
    spb = s.spb;
    return true;
  }
  bool clipSource(const std::string& id, ClipSource& out) override {
    int ti, ci;
    const song::Clip* c = clip(id, ti, ci);
    if (!c) return false;
    // the song's own WAV of the buffer; decoded into the song's audio folder first if it is not there yet (task NGP2:
    // never move the song's audio folder, the engine and new audio use it)
    std::string err, p = song()->wavPath(c->buf);
    if (p.empty()) {
      std::string dir = song()->audioDir();
      if (dir.empty()) { std::filesystem::create_directories(fDir); dir = fDir; }
      song()->writeAudio(dir, err);
      p = song()->wavPath(c->buf);
    }
    auto raw = std::make_shared<Chans>();
    if (p.empty() || !readWavF32(p, *raw, out.sr) || raw->empty()) return false;
    // a warped clip as it plays: its edits are laid on the warped sound
    const clipfx::ClipJob j = clipfx::parseClip(song()->value().get("tracks").at(ti).get("clips").at(ci), std::max(1.0, song()->bpm), &song()->tempo);
    out.recording = c->buf;
    out.spb = out.sr * j.spb();
    out.map = clipfx::rawMap(j, (double)(*raw)[0].size() / out.sr);
    out.raw = std::move(raw);
    if (j.warp.on)
      out.laid = [j, sr = out.sr](Chans x) {
        clipfx::Buf b;
        b.sr = sr;
        b.ch = std::move(x);
        return clipfx::warpRender(b, j).ch;
      };
    return true;
  }
  LoadFn layerSound(const std::string& id) override {
    std::map<std::string, std::string> files;
    int ti, ci;
    if (const song::Clip* c = clip(id, ti, ci))
      for (const Layer& l : parseLayers(sp(id), c->buf).v) {
        std::string p = song()->wavPath(l.buf), err;
        if (p.empty() && !song()->audioDir().empty()) { song()->writeAudio(song()->audioDir(), err); p = song()->wavPath(l.buf); }
        files[l.buf] = p;
      }
    return [files, keep = fKeep](const std::string& buf) -> std::shared_ptr<const Chans> {
      auto f = files.find(buf);
      return f == files.end() || f->second.empty() ? nullptr : keep->get(f->second);
    };
  }
  // the song beat at a time of the clip's audio
  double inSong(const song::Clip& c, double sec) const { return c.start + song()->beatsFor(c.start, sec - song()->offSec(c)); }
  void clipRange(const std::string& id, double& b0, double& b1) const override {
    int ti, ci;
    if (const song::Clip* c = clip(id, ti, ci); c && c->len > 0) { const double bps = song()->bpm / 60; b0 = song()->offSec(*c) * bps; b1 = b0 + song()->tempo.span(c->start, c->start + c->len) * bps; }  // beats of the audio, at the first tempo
  }
  std::string barText(const std::string& id, double beat) const override {
    int ti, ci;
    const song::Clip* c = clip(id, ti, ci);
    if (!c) return "";
    return song()->sigs.barBeat(inSong(*c, beat * 60 / song()->bpm));
  }
  SkColor color(const std::string& id) const override {
    int ti, ci;
    return clip(id, ti, ci) ? song()->tracks[(size_t)ti].color : 0xfff0c060;
  }
  double gainDb(const std::string& id) const override {
    int ti, ci;
    const song::Clip* c = clip(id, ti, ci);
    return c ? c->gain : 0;
  }
  void heard(bool live) override {
    if (!live) { fArr->edited(true); return; }
    fArr->liveEdited();  // a drag step: the render waits for the drag to pause
    if (fArr->onClipsChanged) fArr->onClipsChanged();
  }
  frame::Json sp(const std::string& id) const override {
    int ti, ci;
    if (!clip(id, ti, ci)) return frame::Json::object();
    fm::Value v = song()->value().get("tracks").at(ti).get("clips").at(ci).get("cd").get("sp");
    if (!v.isObj()) return frame::Json::object();
    bool ok = false;
    frame::Json j = frame::Json::parse(fm::json::toText(v), &ok);
    return ok ? j : frame::Json::object();
  }
  void setSp(const std::string& id, const frame::Json& sp, const std::string& label) override {
    int ti, ci;
    if (!clip(id, ti, ci)) return;
    fm::Value spv;
    std::string err;
    if (!fm::json::read(sp.dump(), spv, err)) return;
    fm::Tx t = song()->store().begin(label);
    fm::Value c = t.root().get("tracks").at(ti).get("clips").at(ci);
    fm::Value cd = c.get("cd");
    if (!cd.isObj()) cd = fm::emptyObj();
    cd = fm::objWith(cd, fm::key("sp"), spv);
    c = fm::objWith(c, fm::key("cd"), cd);
    t.set({fm::Seg::key(fm::key("tracks")), fm::Seg::idx((uint32_t)ti), fm::Seg::key(fm::key("clips")), fm::Seg::idx((uint32_t)ci)}, c);
    t.commit();
  }
  void extracted(const std::string& id, const Chans& buf, double sr, int64_t start) override {
    // task NGP2: the extracted sound goes into the song (saved in the .421) on a new audio track, where it played
    int ti, ci;
    const song::Clip* c = clip(id, ti, ci);
    song::Song* s = song();
    if (!c || !s || buf.empty() || buf[0].empty()) return;
    const double beat = std::max(0.0, inSong(*c, start / sr));
    const std::string name = clipName(id) + " (extract)";
    std::string err;
    std::string b = s->addAudio(buf[0], buf.size() > 1 ? buf[1] : std::vector<float>(), sr, err);
    if (b.empty()) { fWin->notify("Could not add extracted audio: " + err, 3); return; }
    int t = -1;
    if (s->addAudioClip(-1, b, beat, name, &t).empty()) { fWin->notify("Could not add extracted clip", 3); return; }
    if (fArr) fArr->edited(true);
  }
  void closed() override { fKeep->drop(); }
  void previewStop() override { fArr->engine().previewStop(); }
  void preview(const Chans& buf, double sr) override {
    // task NGP2: heard through 421Thalamus's preview voice
    if (!fArr || buf.empty() || buf[0].empty()) return;
    fArr->engine().previewStop();
    fArr->engine().preview(buf[0], buf.size() > 1 ? buf[1] : std::vector<float>(), sr);
  }

 private:
  ui::ArrangeScreen* fArr;
  ui::Window* fWin;
  std::string fDir;
  std::shared_ptr<Keep> fKeep = std::make_shared<Keep>();
};

std::weak_ptr<SongModel> gModel;
}  // namespace

SpectralModel* installedModel() { return gModel.lock().get(); }

void install(frame::Registry& r, ui::Window& w, ui::ArrangeScreen* arr) {
  auto m = std::make_shared<SongModel>(arr, w);
  gModel = m;
  registerCommands(r, w, [m]() -> SpectralModel* { return m.get(); });
  auto before = arr->onSongChanged;
  arr->onSongChanged = [before, m] { if (before) before(); editorSongChanged(m.get()); };
}

}  // namespace fn::spectral
