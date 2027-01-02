// Fortuan Native: the manual's pictures, taken by the app itself. Every page of docs/manual that is about a device gets
// that device as it stands in the app, saved as docs/manual/img/PAGE.webp with a line under the page's title.
//   cmake --build build --target fortuan_native_manual_pics
//   build/fortuan_native_manual_pics --manual docs/manual [--only PAGE]      (exit 0 = every device page has its picture)
// Run it again after a device's look changes. A new page finds its device by its title; else add it to kPages.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "devices/catalog.h"
#include "devices/dock.h"
#include "devices/song_link.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkWebpEncoder.h"
#include "json.h"
#include "platform/fontmgr.h"
#include "song/engine.h"
#include "song/song.h"

namespace fs = std::filesystem;
using namespace fn;
using fm::Value;

namespace {
struct PicHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void saveFileDialog(const std::string&, std::function<void(std::string)> done) override { done(""); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};
Value parse(const std::string& t) { Value v; std::string e; if (!fm::json::read(t, v, e)) std::printf("json: %s\n", e.c_str()); return v; }

std::string plain(const std::string& s) {
  std::string t;
  for (char c : s) if (std::isalnum((unsigned char)c)) t += (char)std::tolower((unsigned char)c);
  return t;
}
// pages whose title is not the device's name: "i:" an instrument, "f:" an effect
const std::map<std::string, std::string> kPages = {
    {"analog-synths", "i:saw"}, {"chorus", "f:chorus"}, {"comb", "f:comb"}, {"drum-bus", "f:dbus"},
    {"midi-toolkit", "f:mutil"}, {"tape-stop", "f:tstop"}, {"throat", "i:thrt"}, {"fx", "i:sfx"}, {"venom", "i:venom"}, {"vst3", ""}};

struct Page { std::string name, title; const dev::DeviceDef* d = nullptr; };

const dev::DeviceDef* deviceFor(const Page& p) {
  const auto& cat = dev::Catalog::get();
  if (auto it = kPages.find(p.name); it != kPages.end()) {
    if (it->second.empty()) return nullptr;
    const std::string type = it->second.substr(2);
    return it->second[0] == 'i' ? cat.inst(type) : cat.fx(type);
  }
  for (const auto* list : {&cat.instruments(), &cat.effects()})
    for (const auto& d : *list)
      if (d.offered && (plain(d.name) == plain(p.title) || plain(d.name) == plain(p.name))) return &d;
  return nullptr;
}

// the page's picture line, under its title
void link(const fs::path& md, const Page& p) {
  std::ifstream in(md, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  std::string text = ss.str();
  in.close();
  const std::string at = "](img/" + p.name + ".webp)";
  if (text.find(at) != std::string::npos) return;
  const size_t eol = text.find('\n');
  if (eol == std::string::npos) return;
  text.insert(eol + 1, "\n![" + p.d->name + " in Fortuan" + at + "\n");
  std::ofstream(md, std::ios::binary) << text;
}
}  // namespace

int main(int argc, char** argv) {
  std::string manual = "docs/manual", only;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string a = argv[i];
    if (a == "--manual") manual = argv[i + 1];
    else if (a == "--only") only = argv[i + 1];
  }
  const fs::path state = fs::temp_directory_path() / "fortuan-manual-pics";
  fs::remove_all(state);
  fs::create_directories(state);
  fs::create_directories(manual + "/img");
  song::useThalamus(argv[0]);

  std::vector<Page> pages;
  for (const auto& e : fs::directory_iterator(manual)) {
    if (e.path().extension() != ".md" || e.path().stem() == "index") continue;
    Page p;
    p.name = e.path().stem().string();
    std::ifstream in(e.path());
    std::getline(in, p.title);
    p.title = p.title.substr(std::min(p.title.find_first_not_of("# "), p.title.size()));
    p.title = p.title.substr(0, p.title.find(':'));
    p.d = deviceFor(p);
    pages.push_back(p);
  }
  std::sort(pages.begin(), pages.end(), [](const Page& a, const Page& b) { return a.name < b.name; });

  PicHost host;
  host.dir = state.string();
  auto app = std::make_unique<AppCore>(host, 0, false);
  const int W = 2400, H = 1000;  // points; wide enough for the widest device
  const float scale = 1.5f;
  auto surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul((int)(W * scale), (int)(H * scale), SkColorSpace::MakeSRGB()));
  double now = 0;
  auto settle = [&](double s) {
    for (double t = 0; t < s; t += 1 / 60.0) {
      now += 1 / 60.0;
      if (app->arrangement()) app->arrangement()->engine().poll();
      if (app->needsFrame(now)) app->draw(surf->getCanvas(), (int)(W * scale), (int)(H * scale), scale, now);
      app->frameDone({2.0, -1, 16.7});
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
  };
  settle(0.3);

  int taken = 0, failed = 0;
  std::vector<std::string> without;
  for (const auto& p : pages) {
    if (!only.empty() && p.name != only) continue;
    if (!p.d) { without.push_back(p.name); continue; }
    const dev::DeviceDef& d = *p.d;
    Value t = parse("{\"id\":\"t1\",\"name\":\"Track\",\"kind\":\"inst\",\"color\":\"#7a8bff\",\"vol\":0.8,\"pan\":0,\"fx\":[],\"sends\":{},\"lanes\":[],"
                    "\"clips\":[{\"id\":\"c1\",\"name\":\"C\",\"start\":0,\"len\":4,\"off\":0,\"notes\":[{\"s\":0,\"l\":2,\"p\":48,\"v\":0.9}]}]}");
    const auto* saw = dev::Catalog::get().inst("saw");
    t = fm::objWith(t, fm::key("inst"), dev::newInst(d.inst ? d : *saw));
    if (!d.inst) t = fm::objWith(t, fm::key("fx"), fm::makeArr({dev::newFx(d, "x1")}));
    const Value s = fm::objWith(parse("{\"bpm\":120,\"master\":0}"), fm::key("tracks"), fm::makeArr({t}));
    const std::string file = (state / (p.name + ".421")).string();
    {
      song::Song out;
      out.openValue(s, p.name);
      std::string err;
      if (!out.save(file, err)) { std::printf("FAIL %s: %s\n", p.name.c_str(), err.c_str()); ++failed; continue; }
    }
    if (!app->openSong(file)) { std::printf("FAIL %s: does not open\n", p.name.c_str()); ++failed; continue; }
    while (app->tabCount() > 1 && app->closeTab(app->tab() ? 0 : 1, AppCore::Close::Keep)) {}
    app->showArrangement(true);
    app->showDevices(true);
    app->arrangement()->selectTrack(0);
    settle(0.4);
    auto* chain = app->devicesDock()->chain();
    const std::string id = d.inst ? "inst" : "x1";
    chain->reveal(id);
    settle(1.0);
    auto* panel = chain->panel(id);
    if (!panel) { std::printf("FAIL %s: no panel\n", p.name.c_str()); ++failed; continue; }
    const float k = app->ui().zoom() * scale;
    const SkRect r = panel->winRect();
    SkIRect box = SkRect::MakeLTRB(r.left() * k, r.top() * k, r.right() * k, r.bottom() * k).roundOut();
    if (!box.intersect(SkIRect::MakeWH(surf->width(), surf->height())) || box.width() < 60 || box.height() < 60) {
      std::printf("FAIL %s: panel out of sight\n", p.name.c_str()); ++failed; continue;
    }
    app->draw(surf->getCanvas(), (int)(W * scale), (int)(H * scale), scale, now, true);
    SkPixmap all, part;
    surf->peekPixels(&all);
    all.extractSubset(&part, box);
    SkWebpEncoder::Options o;
    o.fQuality = 84;
    SkFILEWStream f((manual + "/img/" + p.name + ".webp").c_str());
    if (!f.isValid() || !SkWebpEncoder::Encode(&f, part, o)) { std::printf("FAIL %s: not written\n", p.name.c_str()); ++failed; continue; }
    link(manual + "/" + p.name + ".md", p);
    std::printf("ok   %-22s %s %dx%d\n", p.name.c_str(), d.type.c_str(), box.width(), box.height());
    ++taken;
  }
  std::printf("%d pictures, %d failed, %zu pages without a device:", taken, failed, without.size());
  for (const auto& w : without) std::printf(" %s", w.c_str());
  std::printf("\n");
  return failed ? 1 : 0;
}
