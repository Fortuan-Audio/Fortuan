// An export at another sample rate must leave the plug-in the song plays with where it is: later edits are still its edits.
// A stand-in plug-in (no plug-in is loaded): its state is one word.
#include "../engine/plug/vst3_nodes.h"
#include "../engine/plug/plug_hooks.h"
#include "../engine/plug/plug_snap.h"
#include "../host/plugin_api.h"
#include <cstdio>
using namespace al;

static std::vector<PluginInstance*> made;
struct Fake : PluginInstance {
    PluginInfo i; std::string state = "new"; double rate = 0;
    const PluginInfo& info() const override { return i; }
    BusLayout buses() const override { return {}; }
    std::vector<ParamInfo> params() const override { return {}; }
    double getParam(uint32_t) const override { return 0; }
    void setParam(uint32_t, double) override {}
    std::string paramText(uint32_t, double) const override { return ""; }
    bool prepare(double r, int, bool, std::string&) override { rate = r; return true; }
    bool process(const float* const*, int, float**, int, int, const NoteEvent*, int, const ProcessContext&) override { return true; }
    int latencySamples() const override { return 0; }
    int64_t tailSamples() const override { return 0; }
    bool getState(std::vector<uint8_t>& o) const override { o.assign(state.begin(), state.end()); return true; }
    bool setState(const std::vector<uint8_t>& s) override { state.assign(s.begin(), s.end()); return true; }
    bool hasEditor() override { return false; }
    bool openEditor(void*, int&, int&, std::function<void(int, int)>, std::string&) override { return false; }
    void closeEditor() override {}
    bool takeLatencyChanged() override { return false; }
    int editsFromEditor() const override { return 0; }
};
struct Format : PluginFormat {
    std::string name() const override { return "VST3"; }
    std::vector<std::string> defaultFolders() const override { return {}; }
    std::vector<std::string> findBundles(const std::vector<std::string>&) const override { return {}; }
    ScanResult scanInProcess(const std::string&) override { return {}; }
    std::unique_ptr<PluginInstance> create(const PluginInfo&, std::string&) override { auto p = std::make_unique<Fake>(); made.push_back(p.get()); return p; }
};
// the plug-in formats and the pictures of plug-in windows are not built here
namespace al {
PluginFormat* vst3Format() { static Format f; return &f; }
PluginFormat* clapFormat() { return nullptr; }
PluginFormat* lv2Format() { return nullptr; }
void setPluginMainPost(std::function<void(std::function<void()>)>) {}
void setPluginHelper(std::function<bool()>, std::function<void()>) {}
#ifdef __APPLE__   // elsewhere the files built beside this one have these
PluginFormat* auFormat() { return nullptr; }
bool plugSnapWindow(const PlugSnapSpot&, const std::string&, std::string&) { return false; }
void plugShotStart() {}
void plugShotRun(double) {}
#endif
}

int main() {
    vst3Install();
    JValue spec; std::string err;
    parseJson("{\"path\":\"/x.vst3\",\"uid\":\"u\",\"key\":\"k\",\"name\":\"Fake\",\"open\":1}", spec, err);
    RenderContext live, out; live.sampleRate = 48000; out.sampleRate = 44100;
    auto playing = plugHooks().makeFx(spec, live, err);
    if (!playing) { printf("FAIL %s\n", err.c_str()); return 1; }
    Fake* mine = (Fake*)made[0]; mine->state = "my sound";
#ifndef BEFORE_FIX
    vst3Offline(true);
#endif
    auto exported = plugHooks().makeFx(spec, out, err);
#ifndef BEFORE_FIX
    vst3Offline(false);
#endif
    const bool copy = made.size() == 2 && ((Fake*)made[1])->state == "my sound" && ((Fake*)made[1])->rate == 44100;
    exported.reset();
    mine->state = "changed after the export";
    auto again = plugHooks().makeFx(spec, live, err);   // the next edit of the song
    const bool kept = made.size() == 2 && mine->state == "changed after the export";
    printf("%s the export has its own copy with the same sound\n", copy ? "ok  " : "FAIL");
    printf("%s the song keeps its own plug-in and what was changed in it (%zu made)\n", kept ? "ok  " : "FAIL", made.size());
    return copy && kept ? 0 : 1;
}
