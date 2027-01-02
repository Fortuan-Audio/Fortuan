// ARA, a song opened while the one before still holds its plug-ins: its saved edits are read, for the same file names too.
// A stand-in plug-in (no plug-in is loaded): it notes which saved edits it was given and which sound files it holds.
#include "../engine/plug/ara_link.cpp"
#include <cstdio>
#include <set>

namespace al { void plugUiSync(const std::function<void()>& f) { f(); } bool plugUiWindows() { return false; } }
namespace al {   // no plug-in is kept apart here (engine/plug/apart_ara.inc, apart_ara_song.inc)
std::shared_ptr<AraLink> araFarMake(std::shared_ptr<PluginInstance>, const std::string&, std::string&, bool& is) { is = false; return nullptr; }
void araFarSong() {} void araFarStore(std::vector<AraArchive>&, long) {} std::string araFarStatus() { return ""; } bool araFarAny() { return false; } void araFarQuit(bool) {}
}
using namespace al;

static int fails = 0;
static void ok(bool c, const char* what) { if (!c) fails++; printf("%s %s\n", c ? "ok  " : "FAIL", what); }

static std::string lastRead; static bool lastDoc = false; static int reads = 0, clashes = 0, made = 0;
static std::map<intptr_t, std::string> held;   // audio source -> persistent id
static const ARADocumentControllerHostInstance* theHost = nullptr;
static void hold(intptr_t ref, const char* id) { for (auto& h : held) if (h.first != ref && h.second == id) clashes++; held[ref] = id; }

static const ARAFactory* factory() {
    static ARADocumentControllerInterface d{}; static ARADocumentControllerInstance di{}; static ARAFactory f{};
    d.destroyDocumentController = [](ARADocumentControllerRef) {};
    d.beginEditing = [](ARADocumentControllerRef) {}; d.endEditing = [](ARADocumentControllerRef) {};
    d.createMusicalContext = [](ARADocumentControllerRef, ARAMusicalContextHostRef, const ARAMusicalContextProperties*) { return (ARAMusicalContextRef)1; };
    d.updateMusicalContextContent = [](ARADocumentControllerRef, ARAMusicalContextRef, const ARAContentTimeRange*, ARAContentUpdateFlags) {};
    d.destroyMusicalContext = [](ARADocumentControllerRef, ARAMusicalContextRef) {};
    d.createRegionSequence = [](ARADocumentControllerRef, ARARegionSequenceHostRef, const ARARegionSequenceProperties*) { return (ARARegionSequenceRef)1; };
    d.destroyRegionSequence = [](ARADocumentControllerRef, ARARegionSequenceRef) {};
    d.createAudioSource = [](ARADocumentControllerRef, ARAAudioSourceHostRef, const ARAAudioSourceProperties* p) { const intptr_t r = ++made; hold(r, p->persistentID); return (ARAAudioSourceRef)r; };
    d.updateAudioSourceProperties = [](ARADocumentControllerRef, ARAAudioSourceRef s, const ARAAudioSourceProperties* p) { hold((intptr_t)s, p->persistentID); };
    d.updateAudioSourceContent = [](ARADocumentControllerRef, ARAAudioSourceRef, const ARAContentTimeRange*, ARAContentUpdateFlags) {};
    d.enableAudioSourceSamplesAccess = [](ARADocumentControllerRef, ARAAudioSourceRef, ARABool) {};
    d.destroyAudioSource = [](ARADocumentControllerRef, ARAAudioSourceRef s) { held.erase((intptr_t)s); };
    d.createAudioModification = [](ARADocumentControllerRef, ARAAudioSourceRef s, ARAAudioModificationHostRef, const ARAAudioModificationProperties*) { return (ARAAudioModificationRef)s; };
    d.updateAudioModificationProperties = [](ARADocumentControllerRef, ARAAudioModificationRef, const ARAAudioModificationProperties*) {};
    d.destroyAudioModification = [](ARADocumentControllerRef, ARAAudioModificationRef) {};
    d.createPlaybackRegion = [](ARADocumentControllerRef, ARAAudioModificationRef, ARAPlaybackRegionHostRef, const ARAPlaybackRegionProperties*) { return (ARAPlaybackRegionRef)1; };
    d.updatePlaybackRegionProperties = [](ARADocumentControllerRef, ARAPlaybackRegionRef, const ARAPlaybackRegionProperties*) {};
    d.destroyPlaybackRegion = [](ARADocumentControllerRef, ARAPlaybackRegionRef) {};
    d.restoreObjectsFromArchive = [](ARADocumentControllerRef, ARAArchiveReaderHostRef r, const ARARestoreObjectsFilter* flt) -> ARABool {
        ARAByte b = 0; theHost->archivingControllerInterface->readBytesFromArchive(theHost->archivingControllerHostRef, r, 0, 1, &b);
        lastRead = std::string(1, (char)b); lastDoc = flt->documentData != kARAFalse; reads++; return kARATrue;
    };
    d.storeObjectsToArchive = [](ARADocumentControllerRef, ARAArchiveWriterHostRef w, const ARAStoreObjectsFilter*) -> ARABool {
        const ARAByte b = 'S'; return theHost->archivingControllerInterface->writeBytesToArchive(theHost->archivingControllerHostRef, w, 0, 1, &b);
    };
    f.structSize = sizeof f; f.lowestSupportedApiGeneration = f.highestSupportedApiGeneration = kHostGen; f.factoryID = "fake"; f.plugInName = "Fake"; f.documentArchiveID = "arch";
    f.initializeARAWithConfiguration = [](const ARAInterfaceConfiguration*) {};
    f.uninitializeARA = [] {};
    f.createDocumentControllerWithDocument = [](const ARADocumentControllerHostInstance* h, const ARADocumentProperties*) -> const ARADocumentControllerInstance* {
        theHost = h; di.documentControllerRef = (ARADocumentControllerRef)1; di.documentControllerInterface = &d; return &di; };
    return &f;
}

struct Fake : PluginInstance {
    PluginInfo i; ARAPlaybackRendererInterface pr{}; ARAPlugInExtensionInstance ext{};
    const PluginInfo& info() const override { return i; }
    BusLayout buses() const override { return {}; }
    std::vector<ParamInfo> params() const override { return {}; }
    double getParam(uint32_t) const override { return 0; }
    void setParam(uint32_t, double) override {}
    std::string paramText(uint32_t, double) const override { return ""; }
    bool prepare(double, int, bool, std::string&) override { return true; }
    bool process(const float* const*, int, float**, int, int, const NoteEvent*, int, const ProcessContext&) override { return true; }
    int latencySamples() const override { return 0; }
    int64_t tailSamples() const override { return 0; }
    bool getState(std::vector<uint8_t>&) const override { return false; }
    bool setState(const std::vector<uint8_t>&) override { return false; }
    bool hasEditor() override { return false; }
    bool openEditor(void*, int&, int&, std::function<void(int, int)>, std::string&) override { return false; }
    void closeEditor() override {}
    bool takeLatencyChanged() override { return false; }
    int editsFromEditor() const override { return 0; }
    const void* araFactory() override { return factory(); }
    const void* araBind(void*, uint32_t, uint32_t) override {
        pr.addPlaybackRegion = [](ARAPlaybackRendererRef, ARAPlaybackRegionRef) {}; pr.removePlaybackRegion = pr.addPlaybackRegion;
        ext.playbackRendererInterface = &pr; return &ext;
    }
    bool araSuspend(bool) override { return true; }
};

static std::vector<AraClip> vocal() {
    AraClip c; c.len = 64; c.L = std::make_shared<std::vector<float>>(64, .1f); c.src = "Vocal.wav"; c.id = "c1"; return {c};
}
static void open(char edits) { araSetArchives({AraArchive{"fake", "arch", "Fake", {(uint8_t)edits}}}); }

int main() {
    std::string err;
    open('A');
    auto a = AraLink::make(std::make_shared<Fake>(), "Track", err);
    if (!a) { ok(false, err.c_str()); return 1; }
    a->setClips(vocal(), 48000, 120);
    ok(lastRead == "A" && lastDoc, "the first song gets its saved edits");
    open('B');   // the next song, while the first one's plug-in is still there
    auto b = AraLink::make(std::make_shared<Fake>(), "Track", err);
    b->setClips(vocal(), 48000, 120);
    ok(lastRead == "B" && lastDoc, "the next song gets its own, with a file of the same name");
    open('C');   // the same instance goes on into a third song
    b->setClips(vocal(), 48000, 120);
    ok(lastRead == "C" && lastDoc, "an instance that stays gets the new song's edits");
    ok(clashes == 0, "no two sound files carry one name in the plug-in");
    a.reset(); araStoreArchives();
    ok(held.size() == 1, "sound files of earlier songs are let go before a save");
    b.reset(); araShutdown();
    printf("%s\n", fails ? "ARA checks FAILED" : "ARA checks passed");
    return fails ? 1 : 0;
}
