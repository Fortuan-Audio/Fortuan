// Fortuan Native: makes a song file and its sound from a plain description, with the app's own song code and exporter.
// The minute of music on the listening page (listen/) was made with this from tools/demo/first-light.py.
//   fortuan_native_make_demo --in SONG.json --song OUT.421 --wav OUT.wav [--list type]
// In the description an instrument is {"preset": type, "use": "preset name", settings...}, an effect
// {"id", "type", "on", "p": {settings}}; everything not said is as in a new device.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "devices/catalog.h"
#include "devices/song_link.h"
#include "files/files.h"
#include "json.h"
#include "song/engine.h"
#include "song/song.h"

namespace fs = std::filesystem;
using namespace fn;
using fm::Value;

namespace {
Value merge(Value base, const Value& over) {
  const fm::ObjRep* o = over.obj();
  for (uint32_t i = 0; o && i < o->size(); ++i) {
    const std::string k(fm::keyText(o->keyAt(i)));
    if (k != "use" && k != "preset" && k != "p") base = fm::objWith(base, fm::key(k), o->valAt(i));
  }
  return base;
}
}  // namespace

int main(int argc, char** argv) {
  std::string in, songOut, wav, list;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string a = argv[i];
    if (a == "--in") in = argv[i + 1];
    else if (a == "--song") songOut = argv[i + 1];
    else if (a == "--wav") wav = argv[i + 1];
    else if (a == "--list") list = argv[i + 1];
  }
  const auto& cat = dev::Catalog::get();
  if (!list.empty()) {
    if (auto* d = cat.inst(list)) for (const auto& p : d->presets) std::printf("%s\n", p.name.c_str());
    return 0;
  }
  std::ifstream f(in);
  std::stringstream ss;
  ss << f.rdbuf();
  Value v;
  std::string err;
  if (!fm::json::read(ss.str(), v, err)) { std::printf("FAIL %s: %s\n", in.c_str(), err.c_str()); return 1; }

  std::vector<Value> tracks;
  const Value list0 = v.get("tracks");
  for (size_t t = 0; t < list0.size(); ++t) {
    Value tr = list0.at(t);
    const Value want = tr.get("inst");
    const std::string type(want.get("preset").str());
    const auto* d = cat.inst(type);
    if (!d) { std::printf("FAIL no instrument %s\n", type.c_str()); return 1; }
    Value inst = dev::newInst(*d);
    if (const std::string use(want.get("use").str()); !use.empty()) {
      bool found = false;
      for (const auto& p : d->presets)
        if (p.name == use) { inst = merge(inst, p.full); found = true; }
      if (!found) { std::printf("FAIL %s has no preset %s\n", type.c_str(), use.c_str()); return 1; }
    }
    inst = merge(inst, want);
    tr = fm::objWith(tr, fm::key("inst"), inst);
    std::vector<Value> fx;
    const Value wantFx = tr.get("fx");
    for (size_t i = 0; i < wantFx.size(); ++i) {
      const Value w = wantFx.at(i);
      const std::string ft(w.get("type").str());
      const auto* e = cat.fx(ft);
      if (!e) { std::printf("FAIL no effect %s\n", ft.c_str()); return 1; }
      Value n = dev::newFx(*e, std::string(w.get("id").str()));
      n = fm::objWith(n, fm::key("p"), merge(n.get("p"), w.get("p")));
      fx.push_back(n);
    }
    tracks.push_back(fm::objWith(tr, fm::key("fx"), fm::makeArr(std::move(fx))));
  }
  v = fm::objWith(v, fm::key("tracks"), fm::makeArr(std::move(tracks)));

  song::useThalamus(argv[0]);
  auto engine = song::makeEngine();
  song::Song s;
  s.openValue(v, fs::path(songOut).stem().string());
  if (!s.save(songOut, err)) { std::printf("FAIL not saved: %s\n", err.c_str()); return 1; }
  const fs::path work = fs::temp_directory_path() / "fortuan-make-demo";
  fs::remove_all(work);
  fs::create_directories(work);
  files::Exporter x(s, *engine, work.string());
  files::ExportSettings es;
  es.format = files::Format::Wav;
  es.bits = 24;
  es.lufs = -14;
  es.tail = 2.5;
  es.report = false;
  if (!x.start(es, wav, 0, err)) { std::printf("FAIL export: %s\n", err.c_str()); return 1; }
  for (int i = 0; i < 60000 && x.busy(); ++i) {
    engine->poll();
    x.poll();
    x.wave().read();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  std::printf("%s %s\n", x.ok() ? "ok  " : "FAIL", x.summary().c_str());
  return x.ok() ? 0 : 1;
}
