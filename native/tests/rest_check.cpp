// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Energy saver, "Engine rests when stopped" (engine/thalamus/parts/rest.inc, 27 Dec 2026). The engine itself is compiled into this
// program and its device callback is called by hand, one block after the other, so every run is the same to the sample:
//   - it rests five seconds after the last sound, only when asked, and its meters read silence then;
//   - each thing that wakes it does so in the same callback, and what is heard from there on is the same, bit for bit, as in a run
//     that never rested: Play, Play with a count-in, a jump, a key, a preview, the click;
//   - it never rests while the song plays, something is armed, listens, measures, is exported, sounds or shows.
//   - pads played while a file is written are not in it (2 Jan 2027).
//   alrestcheck [folder for its scene file]
#include <filesystem>
#include <future>
#include "../engine/thalamus/engine.cpp"

static int bad = 0, good = 0;
static void check(bool ok, const std::string& what, const std::string& more = "") {
    (ok ? good : bad)++; printf("%s %s%s%s\n", ok ? "ok  " : "FAIL", what.c_str(), more.empty() ? "" : "  ", more.c_str()); fflush(stdout);
}
static const int SR = 48000;
static std::string scenePath;
// A played note sounds a fixed moment after it was played (steady timing, clips_live.inc), and the blocks here come faster than real
// time: so the engine gets this clock, and a key the time it has there.
static double CLOCK = 0;
static void playedNow() { for (uint64_t r = E.lvR.load(), w = E.lvW.load(); r < w; r++) E.liveQ[r % Eng::LIVEN].ns = (int64_t)(CLOCK + .5e9 / SR); }   // (half a sample: never on the line between two)
static void block(int n, std::vector<float>* out = nullptr) {
    if (!CLOCK) CLOCK = (double)steadyNs();
    playedNow(); CLOCK += n * 1e9 / SR; tlBlockNs = (int64_t)CLOCK;
    static std::vector<float> L(8192), R(8192); float* o[2] = {L.data(), R.data()};
    render(nullptr, o, 2, n);
    if (out) for (int i = 0; i < n; i++) { out->push_back(L[i]); out->push_back(R[i]); }
}
static void run(double sec, int n, std::vector<float>* out = nullptr) { for (long k = 0, to = std::lround(sec * SR / n); k < to; k++) block(n, out); }
static void cmd(const std::string& l) { commandLine(l); }
static float loudest(const std::vector<float>& x) { float m = 0; for (float v : x) m = std::max(m, std::fabs(v)); return m; }

static void writeScene() {
    std::string notes; for (int i = 0; i < 16; i++) notes += (i ? "," : "") + std::string("{\"s\":") + std::to_string(i * 0.5) + ",\"l\":0.4,\"p\":" + std::to_string(45 + i * 5 % 24) + ",\"v\":0.9}";
    const std::string clip = "\"clips\":[{\"s\":0,\"l\":16,\"off\":0,\"notes\":[" + notes + "]}]";
    std::ofstream f(scenePath);
    f << "{\"sr\":48000,\"quantum\":128,\"bpm\":120,\"master\":0.8,\"masterFx\":[{\"type\":\"comp\",\"p\":{}}],\"nodes\":["
      << "{\"id\":\"kick\",\"kind\":\"inst\",\"vol\":0.6,\"pan\":0,\"inst\":{\"preset\":\"kick\"},\"clips\":[{\"s\":0,\"l\":16,\"off\":0,\"notes\":[{\"s\":0,\"l\":0.25,\"p\":36,\"v\":1},{\"s\":1,\"l\":0.25,\"p\":36,\"v\":1}]}]},"
      << "{\"id\":\"lead\",\"kind\":\"inst\",\"vol\":0.5,\"pan\":0.1,\"inst\":{\"preset\":\"acid\"}," << clip
      << ",\"fx\":[{\"type\":\"delay\",\"p\":{\"time\":0.25,\"feedback\":50,\"mix\":40,\"sync\":\"free\"}},{\"type\":\"reverb\",\"p\":{}}]}"
      << "],\"inputs\":{\"@master\":[{\"from\":\"kick\"},{\"from\":\"lead\"}]}}";
}
// the song loaded, played for a second, stopped; then `quiet` seconds of nothing
static void setup(bool rest, int n, double quiet) {
    RST.want = false; RST.now = false; RST.quiet = 0;
    const std::string r = loadProject(scenePath);
    if (r.compare(0, 9, "\"ok\":true") != 0) { printf("FAIL the scene loads: %s\n", r.c_str()); exit(1); }
    std::fill(std::begin(E.tbLastNote), std::end(E.tbLastNote), 0);
    RST.after = 5000; RST.want = rest;
    playAt(0, 0); run(1, n); stopNow(false); run(quiet, n);
}

static void playDuringLoad() {
    setup(true, 128, 6);
    check(RST.now, "engine rests before Play during a load");
    E.isOpen = true;   // the test calls the output callback by hand
    const uint32_t song = VS.song;
    const long long start = std::llround(framesPerBeat());
    std::future<bool> started;
    bool ready;
    {
        std::lock_guard<std::mutex> busy(E.cmdM);
        E.loadBusy = true;
        started = std::async(std::launch::async, [song, start] {
            const bool sent = thal::playAtOnce(1, song);
            std::vector<float> samples;
            block(128, &samples);
            const bool first = E.playing && !RST.now && E.outPub == start;
            run(0.03, 128, &samples);
            return sent && first && loudest(samples) > 0.01f;
        });
        ready = started.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    }
    const bool played = started.get();
    check(ready && played, "Play wakes and sounds at the requested beat while the command lock is held");
    const bool stopped = thal::stopAtOnce();
    run(0.03, 128);
    const bool armed = thal::playAtOnce(1, song);
    thal::stopAtOnce();
    block(128);
    check(stopped && armed && !E.playing, "Stop cancels a Play waiting for the next block");

    check(!thal::playAtOnce(1, song + 1), "Play for a song still loading uses the ordered path");
    NPC.put(new al::np::CinSet());
    check(!thal::playAtOnce(1, song), "an armed count-in uses the ordered path");
    NPC.put(nullptr);

    SceneDoc next;
    std::string err;
    const bool read = readScene(scenePath, next, err);
    const bool sent = thal::playAtOnce(1, song);
    const bool swapped = read && thal::applyScene(next, true, song + 1).rfind("\"ok\":true", 0) == 0;
    block(128);
    check(sent && swapped && !E.playing, "a pending Play for the old song cannot start its replacement");
    E.loadBusy = false;
    E.isOpen = false;
}

// "Your playing" with Shapeshift's pads on (2 Jan 2027): somebody plays the pads while a file is written. The pads are no part of
// the file, and the file's own run leaves nothing in what the take of the song keeps (ModTape).
struct Pads : thal::LiveSource {
    mutable std::atomic<uint32_t> n{0}; std::atomic<bool> hit{false};
    bool active() const override { return false; }
    void mix(float*, float*, int, double, int64_t) override {}
    Played played() const override { if (hit) n++; return {n.load(), 1.f, .9f}; }
};
static void padsDuringExport() {
    auto pads = std::make_shared<Pads>(); thal::liveSource(pads);
    setup(false, 128, 1);
    const std::string lanes = R"([{"n":"lead","k":"vol","pts":[],"b":0.3,"map":[0,0.8],"mods":[{"t":"hands","pads":1,"rl":90,"mo":0.3,"d":0.6,"w":"rest-pads"}]}])";
    auto file = [&](bool hit) {
        const std::string out = scenePath + (hit ? ".hit.wav" : ".still.wav"); std::filesystem::remove(out); pads->hit = hit;
        cmd("{\"cmd\":\"bounce\",\"scene\":" + jstr(scenePath) + ",\"out\":" + jstr(out) + ",\"from\":0,\"to\":8,\"tail\":0,\"auto\":" + jstr(lanes) + "}");
        for (int i = 0; i < 6000 && E.bouncing; i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        pads->hit = false; std::ifstream f(out, std::ios::binary); return std::string(std::istreambuf_iterator<char>(f), {});
    };
    auto w = modWatch("rest-pads", true); modTape(*w);
    const std::string still = file(false), hit = file(true);
    check(still.size() > 48000 && still == hit, "pads played during an export are not in the file", std::to_string(still.size()) + " and " + std::to_string(hit.size()) + " bytes");
    check(w->tape.load()->w.load() == 0, "and the export writes nothing into the take's own record", std::to_string(w->tape.load()->w.load()) + " moves");
    // live they still move the knob, and the take still hears of it
    cmd("{\"cmd\":\"auto\",\"list\":" + jstr(lanes) + "}"); playAt(0, 0); pads->hit = true; run(1, 128); pads->hit = false; run(.2, 128); stopNow(false);
    check(w->tape.load()->w.load() > 0, "live they move it, and the take hears of it");
    cmd("{\"cmd\":\"auto\",\"list\":\"[]\"}"); thal::liveSource(nullptr);
}

int main(int argc, char** argv) {
    if (argc > 1) std::filesystem::create_directories(argv[1]);
    scenePath = std::string(argc > 1 ? argv[1] : ".") + "/rest-scene.json"; writeScene();
    thal::setSink([](const std::string&) {}, [] {});   // the answers are not read here
    E.rate = SR; SincTable::get();

    // ---- when
    setup(false, 128, 12); check(!RST.now, "not asked: it never rests");
    setup(true, 128, 4.8); check(!RST.now, "4.8 s after Stop it is awake");
    run(0.3, 128); check(RST.now, "5.1 s after Stop it rests");
    { std::vector<float> x; run(1, 128, &x); check(loudest(x) == 0 && RST.now, "resting is silence"); }
    { bool z = true; for (int i = 0; i < 2; i++) z = z && E.mt[i].pkL == 0 && E.mt[i].rmsR == 0 && E.mt[i].luM == -70; check(z, "the tracks' meters read silence"); }

    playDuringLoad();

    // ---- waking: the same sound from the same sample
    struct Cause { const char* name; std::function<void()> wake; bool sounds; };
    std::vector<float> ding(24000); for (size_t i = 0; i < ding.size(); i++) ding[i] = 0.3f * std::sin((float)i * 0.05f) * std::exp(-(float)i / 6000);
    const std::vector<Cause> C = {
        {"Play", [] { playAt(0, 0); }, true},
        {"Play with a count-in", [] { playAt(0, 500); }, true},
        {"Play from beat 3", [] { playAt(3, 0); }, true},
        {"a key", [] { cmd("{\"cmd\":\"live\",\"n\":\"lead\",\"t\":\"on\",\"p\":57,\"v\":0.9}"); }, true},
        {"a key through the library, no command", [] { Msg m; m.v["n"] = "lead"; m.v["t"] = "on"; m.v["p"] = "50"; m.v["v"] = "1"; queueLive(m); }, true},
        {"a preview", [&] { thal::previewPlay(ding, {}, 44100, 1.f); }, true},
        {"the test tone", [] { cmd("{\"cmd\":\"tone\",\"on\":true,\"type\":\"sine\",\"hz\":440,\"db\":-20}"); }, true},
    };
    auto after = [] { cmd("{\"cmd\":\"tone\",\"on\":false}"); cmd("{\"cmd\":\"stop\",\"hush\":true}"); run(1, 128); };
    for (int n : {128, 512, 100})
        for (const Cause& c : C) {
            std::vector<float> a, a2, b;
            setup(false, n, 9); c.wake(); run(2, n, &a); after();
            setup(false, n, 9); c.wake(); run(2, n, &a2); after();
            setup(true, n, 9); const bool was = RST.now; const uint64_t w0 = RST.wakes; c.wake(); block(n, &b); const bool first = !RST.now && RST.wakes == w0 + 1; run(2, n, &b); b.resize(a.size()); after();
            const bool same = a == b, steady = a == a2;
            size_t d = 0; while (d < a.size() && a[d] == b[d]) d++;
            check(was && first && steady && same && loudest(a) > 0.01f, std::string("woken by ") + c.name + ", " + std::to_string(n) + " samples a block: the same sound",
                  same ? "" : std::string("other from sample ") + std::to_string(d / 2) + (was ? "" : ", it did not rest") + (first ? "" : ", it did not wake at once") + (steady ? "" : ", two runs without rest differ as well"));
        }

    // ---- what else wakes it
    auto wakes = [&](const char* what, const std::function<void()>& f) {
        setup(true, 128, 6); const bool was = RST.now; f(); block(128); const bool up = !RST.now; run(5.2, 128);
        check(was && up && RST.now, std::string("woken by ") + what + ", and rests again after 5 s", !was ? "it did not rest" : !up ? "it slept on" : RST.now ? "" : "it stayed awake");
    };
    wakes("a knob", [] { cmd("{\"cmd\":\"params\",\"list\":\"[{\\\"n\\\":\\\"lead\\\",\\\"k\\\":\\\"vol\\\",\\\"v\\\":0.4}]\"}"); });
    check(E.graph->nodes[1].vol == 0.4f, "and the knob arrived");
    wakes("a value by the library", [] { thal::setValues("[{\"n\":\"lead\",\"k\":\"pan\",\"v\":-0.5}]"); });
    wakes("an edit", [] { SceneDoc d; std::string e; readScene(scenePath, d, e); thal::applyScene(d); });
    {   // reading does not
        setup(true, 128, 6); const bool was = RST.now;
        for (const char* q : {"status", "running", "lat", "caps", "meters", "listenstate", "cardstat"}) cmd("{\"cmd\":\"" + std::string(q) + "\"}");
        cmd("{\"cmd\":\"eqspec\",\"ids\":\"\"}"); block(128); check(was && RST.now, "questions about it leave it asleep");
    }

    // ---- when it must not
    auto never = [&](const char* what, const std::function<void()>& on, const std::function<void()>& off) {
        setup(true, 128, 6); const bool was = RST.now; on(); run(20, 128); const bool up = !RST.now; off(); run(0.1, 128); run(5.2, 128);
        check(was && up && RST.now, std::string("never while ") + what, !was ? "it did not rest before" : !up ? "it rested" : RST.now ? "" : "it did not rest afterwards");
    };
    never("the song plays, also where it is silent", [] { playAt(100, 0); }, [] { stopNow(false); });
    never("a key is held", [] { cmd("{\"cmd\":\"live\",\"n\":\"lead\",\"t\":\"on\",\"p\":57,\"v\":0.9}"); }, [] { cmd("{\"cmd\":\"live\",\"n\":\"lead\",\"t\":\"off\",\"p\":57}"); run(10.1, 128); });
    never("a track is armed", [] { cmd("{\"cmd\":\"played\",\"now\":\"[\\\"lead\\\"]\"}"); }, [] { cmd("{\"cmd\":\"played\",\"now\":\"[]\"}"); });
    never("a take is armed", [] { E.recArmed = true; }, [] { E.recArmed = false; });
    never("an input is open", [] { E.inOn = true; }, [] { E.inOn = false; });
    never("a track listens", [] { E.monWant = true; }, [] { E.monWant = false; });
    never("an export runs", [] { E.bouncing = true; }, [] { E.bouncing = false; });
    never("MIDI clock goes out", [] { thal::syncOut(true, true, false, 25); }, [] { thal::syncOut(false, true, false, 25); });
    never("the reference is heard", [] { thal::referenceLevel(true, 1); }, [] { thal::referenceLevel(false, 1); });
    if (const uint32_t lead = deviceByUid("al-null-1"); lead && deviceByUid("al-null-2"))   // the null devices; no output is open here, so the leader is named by hand
        never("another sound card plays along", [&] { cmd("{\"cmd\":\"cards\",\"list\":\"[{\\\"uid\\\":\\\"al-null-2\\\"}]\"}"); NPK.place(lead); }, [] { cmd("{\"cmd\":\"cards\",\"list\":\"[]\"}"); });
    never("a room is measured", [] { NPW.arm(SR, SR, 0, .1, al::room::Plan{}, false); }, [] { NPW.disarm(); });
    never("a plug-in's window shows", [] { gShown.did("open", "k", true, true, true); gShown.did("frame", "k", true, true, true); }, [] { gShown.did("app", "", false, true, false); });
    gShown.did("app", "", false, true, true); gShown.gone("k"); check(gShown.n == 0, "a window that is gone is forgotten");
    {   // a tail: the key's echoes and room ring out in full, then five seconds
        setup(true, 128, 6);
        cmd("{\"cmd\":\"live\",\"n\":\"lead\",\"t\":\"on\",\"p\":57,\"v\":0.9}"); run(0.2, 128); cmd("{\"cmd\":\"live\",\"n\":\"lead\",\"t\":\"off\",\"p\":57}");
        double loud = 0, slept = 0, t = 0; std::vector<float> x;
        while (t < 30 && slept == 0) { x.clear(); block(128, &x); t += 128.0 / SR; if (loudest(x) > 1e-7f) loud = t; if (RST.now) slept = t; }
        char s[80]; snprintf(s, sizeof s, "last sound %.2f s, asleep at %.2f s", loud, slept);
        check(loud > 0.5 && slept >= loud + 4.99 && slept >= 9.9 && slept < 30, "a tail rings out first", s);
    }

    // ---- what it saves here (a song without a plug-in: the engine renders no track while the song stands anyway)
    auto cost = [&](bool rest) { setup(rest, 128, 9); const auto t0 = std::chrono::steady_clock::now(); run(20, 128); return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 20 * 100; };
    const double c0 = cost(false), c1 = cost(true); printf("     the callback, song stopped: %.4f %% of a core awake, %.4f %% resting\n", c0, c1);
    padsDuringExport();
    printf("%d checks, %d failed\n", good + bad, bad); fflush(stdout);
    std::_Exit(bad ? 1 : 0);
}
