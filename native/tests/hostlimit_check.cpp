// The plug-in host's two limits, with stand-ins (no plug-in is loaded). This program is its own scanner child.
//   a plug-in that prints without end while it is looked at, and LV2 state files larger than a song takes
#include "../host/plugin_api.h"
#include "../host/lv2_parts.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include "../host/scan_limits.h"
using namespace al;

namespace al {
PluginFormat* vst3Format() { return nullptr; }
PluginFormat* clapFormat() { return nullptr; }
PluginFormat* lv2Format() { return nullptr; }
#ifdef __APPLE__   // elsewhere scan.cpp has it
PluginFormat* auFormat() { return nullptr; }
#endif
namespace lv2 { std::string pathOf(const std::string&) { return ""; } }   // the rest of LV2 is not needed
}

static int fails = 0;
static void ok(bool c, const char* what) { if (!c) fails++; printf("%s %s\n", c ? "ok  " : "FAIL", what); fflush(stdout); }

int main(int argc, char** argv) {
    if (argc > 2 && !std::strcmp(argv[1], "--al-scan-one")) {   // the child: 32 MB of chatter, then a clean end
        const std::string line(1023, 'x');
        for (int i = 0; i < 32 * 1024; i++) puts(line.c_str());
        puts("END");
        return 0;
    }
    const std::string self = std::filesystem::absolute(argv[0]).string();
    const ScanResult r = scanOutOfProcess(self, "/nowhere.vst3", 30);
    ok(r.error == kScannerOutputTooLarge, "a scan that prints without end is cut off");

    lv2::Files files; lv2::Settings s;
    for (const char* n : {"a", "b", "c"}) {   // 300 MB of holes: nothing is written to the disk
        const std::string p = files.make(n);
        std::ofstream(p).put('x');
        std::filesystem::resize_file(p, 100u << 20);
    }
    files.take(s);
    ok(s.files.empty() || s.files.size() == 3, "state too large for a song is not saved as a part of itself");
    return fails ? 1 : 0;
}
