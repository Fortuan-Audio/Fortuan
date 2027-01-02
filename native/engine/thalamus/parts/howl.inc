// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Stage 1. Analyse on the meter thread. Only the device thread reads and
// filters the live monitor copy; raw capture and offline graphs never see it.
static struct HowlGuard {
    enum Mode { Off, Watch, Freeze };
    std::mutex control;
    al::howl::Memory memory;
    al::howl::Feed feed;
    al::howl::Detector detector;
    std::atomic<int> mode{Off};
    std::atomic<bool> cutting{false};  // false = only watching: no dip, notch or ceiling
    double watched = 0;                // seconds looked at and not yet told to the app
    std::atomic<uint32_t> epoch{0};
    std::array<std::atomic<uint64_t>, al::howl::notchSlots> targets{};
    std::atomic<uint32_t> watch{0};
    std::atomic<bool> recording{false};
    std::atomic<unsigned> inputGen{0};
    std::atomic<bool> physicalInput{false};
    uint32_t session = 0, reset = 0, seenReset = 0;
    std::atomic<uint32_t> config{0};
    uint32_t seenEpoch = 0, startEpoch = 0;
    bool undo = false, deviceClosed = false;
    std::atomic<bool> needsMeasure{false};

    // Device callback state.
    BusGraph* graph = nullptr;
    uint64_t loads = 0;
    unsigned mask = 0, inputSeen = 0, monitorSeen = 0, configSeen = 0;
    double rate = 0;
    struct Filter {
        al::howl::Notch notch;
        uint64_t applied = 0;
        int channel = -1, probeFrames = -1;
    };
    std::array<Filter, al::howl::notchSlots> filters{};
    int lastProbe = -1;
    bool guardedQuantum = false, guardedBlock = false;
    bool ceilingQuantum = false, ceilingBlock = false;
    std::array<float, 4096 * al::howl::inputs> filtered;

    void disconnect() {
        std::lock_guard<std::mutex> lock(control);
        if (mode.exchange(Off) != Off) deviceClosed = true;
        publish({}, 0);
        ++reset;
        needsMeasure.store(true, std::memory_order_release);
    }

    void resetAudio() {
        epoch.fetch_add(1, std::memory_order_release);
        feed.reset();
    }

    void idle(BusGraph* fading = nullptr) {
        if (mask) {
            mask = 0;
            resetAudio();
            for (auto& f : filters) {
                if (f.notch.active()) f.notch.set({}, rate, al::howl::quickRelease);
                f.applied = 0;
                f.probeFrames = -1;
            }
            lastProbe = -1;
        }
        if (fading) filterMonitor(*fading);
        else filters = {};
    }

    void filterMonitor(BusGraph& g) {
        bool copied = false;
        for (auto& f : filters) {
            if (f.channel < 0 || !f.notch.active()) continue;
            if (!copied) {
                std::copy_n(g.monIn, g.quantum * al::howl::inputs, filtered.data());
                copied = true;
            }
            for (int i = 0; i < g.quantum; ++i) {
                float& x = filtered[i * al::howl::inputs + f.channel];
                x = f.notch.tick(x);
            }
        }
        if (copied) {
            g.monGuarded = filtered.data();
            guardedQuantum = guardedBlock = true;
        }
    }

    // Only the ordinary master speaker path. Auxiliary hardware, multi-card
    // routes and network copies can have a different destination.
    unsigned routes(BusGraph& g) {
        if (!(g.master > 0) || g.nodes.size() > Eng::TBN || E.hwLive) return 0;
        std::array<bool, Eng::TBN> heard{};
        for (const auto& n : g.nodes) if (n.spk >= 0 || n.tap >= 0) return 0;
        auto mark = [&](const auto& edges) {
            for (const auto& c : edges) {
                if (c.aux >= 0 || c.stage || !cbOwns(c.from)) continue;
                const auto& from = g.nodes[c.from];
                if (!from.hush && (c.pre || from.vol > 0) && (!c.send || c.level > 0))
                    heard[c.from] = true;
            }
        };
        mark(g.masterIn);
        for (auto it = g.topo.rbegin(); it != g.topo.rend(); ++it)
            if (heard[*it]) mark(g.nodes[*it].in);
        unsigned result = 0;
        for (int i = 0; i < E.monMapN; ++i) {
            const int k = E.monMap[i];
            if (k < 0 || !heard[k]) continue;
            const auto& n = g.nodes[k];
            if (!n.monOn || (n.monGain <= 0 && n.monAdd) || (n.inst && !n.monAdd)) continue;
            if (n.monC0 >= 0 && n.monC0 < g.monCh) result |= 1u << n.monC0;
            if (n.monC1 >= 0 && n.monC1 < g.monCh) result |= 1u << n.monC1;
        }
        return result;
    }

    // The peak ceiling belongs to acting: watching changes no sound. Also read after a dropout repair.
    bool outputEligible() const {
        return cutting.load(std::memory_order_acquire) && mode.load(std::memory_order_acquire) != Off &&
            E.source.load(std::memory_order_relaxed) == 4 && E.monWant.load(std::memory_order_relaxed) &&
            physicalInput.load(std::memory_order_acquire) && E.inOn.load() &&
            !recording.load(std::memory_order_relaxed) && !E.recArmed.load() && !E.recRun.load() && !E.bouncing.load() &&
            !(NPR.from.load() == 0 && NPR.cur.load()) && !RFT.on.load() &&
            !NPT.on.load() && !NPT.live.load() && !NPW.on() && !NPX.working.load() && !SPT.on.load() &&
            !PUL.on() && !NPK.speaks() && !NPK.lining();
    }

    // Called after the raw input has been gathered, before this quantum uses
    // it. qL/qR hold the preceding master speaker quantum, so the two windows
    // have a fixed displacement across callback sizes.
    void monitor(BusGraph& g, bool continuous) {
        static_assert(Eng::MONS == al::howl::inputs);
        // Before the tests below: the output can still be fading while they already say no.
        if (outputEligible() && g.monIn && !(LNK.s && LNK.s->sends()) && routes(g)) ceilingQuantum = ceilingBlock = true;
        const uint32_t watchVersion = watch.load(std::memory_order_acquire);
        const int watching = mode.load(std::memory_order_acquire);
        const unsigned in = inputGen.load(std::memory_order_acquire);
        const bool sameInput = graph == &g && loads == E.loads && rate == g.sr &&
                               inputSeen == in && monitorSeen == E.monSeen;
        if (watching == Off || !g.monIn || !E.monPrimed ||
            !physicalInput.load(std::memory_order_acquire) || !E.inOn.load() ||
            recording.load(std::memory_order_relaxed) || E.recArmed.load() || E.recRun.load() || E.bouncing.load() ||
            (NPR.from.load() == 0 && NPR.cur.load()) || RFT.on.load() ||
            NPT.on.load() || NPT.live.load() || NPW.on() || NPX.working.load() || SPT.on.load() ||
            PUL.on() || (LNK.s && LNK.s->sends()) || NPO.to.load() <= 0 ||
            g.sr < 24000 || g.sr > 384000 || g.quantum > 4096) {
            idle(sameInput && g.monIn && g.quantum <= 4096 ? &g : nullptr);
            return;
        }
        const unsigned next = routes(g);
        const uint32_t version = config.load(std::memory_order_acquire);
        if (!next) { idle(); return; }
        if (mask != next || !sameInput || configSeen != version) {
            const bool wasActive = mask != 0;
            idle(sameInput ? &g : nullptr);
            if (!wasActive) resetAudio();
            graph = &g; loads = E.loads; rate = g.sr; mask = next; inputSeen = in; monitorSeen = E.monSeen; configSeen = version;
            return;  // the previous speaker quantum belongs to the old route
        }

        const uint32_t now = epoch.load(std::memory_order_relaxed);
        if (!continuous) feed.reset();
        else if (watching == Watch) feed.push(now, mask, rate, g.monIn, E.qL.data(), E.qR.data(), g.quantum,
                                              lastProbe, watchVersion);
        lastProbe = -1;
        for (int i = 0; i < al::howl::notchSlots; ++i) {
            auto& f = filters[i];
            const uint64_t requested = targets[i].load(std::memory_order_acquire);
            const uint64_t value = (requested >> 32) == now ? requested : 0;
            if (value != f.applied) {
                const bool wasProbe = int((f.applied >> 21) & 31) == -al::howl::probeDb;
                f.applied = value;
                al::howl::Setting cut;
                if (value) {
                    cut = {static_cast<float>(value & 0x1ffff) / 10, int((value >> 17) & 15), -int((value >> 21) & 31)};
                    if (!cut.db || !(mask & (1u << cut.input))) cut = {};
                }
                if (cut.db) {
                    if (f.channel != cut.input) f.notch = {};
                    f.channel = cut.input;
                }
                f.notch.set(cut, rate, wasProbe ? al::howl::quickRelease : .6);
                f.probeFrames = cut.db == al::howl::probeDb ? static_cast<int>(.65 * rate) : -1;
            }
            if (f.probeFrames >= 0) {
                if (watching != Watch || f.probeFrames < g.quantum) {
                    f.probeFrames = -1;
                    f.notch.set({}, rate, al::howl::quickRelease);
                } else {
                    lastProbe = i;
                    f.probeFrames -= g.quantum;
                }
            }
        }
        filterMonitor(g);
    }

    void publish(const al::howl::Settings& cuts, uint64_t which) {
        for (int i = 0; i < al::howl::notchSlots; ++i) {
            const auto& cut = cuts[i];
            targets[i].store(cut.db ? ((which << 32) | (uint64_t(-cut.db) << 21) |
                             (uint64_t(cut.input) << 17) | uint64_t(std::lround(10 * cut.hz))) : 0,
                             std::memory_order_release);
        }
    }

    void report(const char* action, al::howl::Setting cut, const char* reason) const {
        say("{\"ev\":\"howl\",\"session\":" + std::to_string(session) + ",\"action\":" + jstr(action) +
            ",\"hz\":" + jnum(cut.hz) + ",\"input\":" + std::to_string(cut.input + 1) +
            ",\"db\":" + std::to_string(cut.db) + ",\"reason\":" + jstr(reason) + "}");
    }

    // Meter thread, one window per tick. No watch is needed while bypassed.
    void measure() {
        if (mode.load(std::memory_order_acquire) == Off && !needsMeasure.load(std::memory_order_acquire)) return;
        std::lock_guard<std::mutex> lock(control);
        needsMeasure.store(false, std::memory_order_relaxed);
        const uint32_t now = epoch.load(std::memory_order_acquire);
        if (deviceClosed) { report("off", {}, "Output changed"); deviceClosed = false; }
        if (seenReset != reset || seenEpoch != now) {
            for (const auto& cut : detector.settings())
                if (cut.db && cut.db != al::howl::probeDb)
                    report(undo ? "release" : "clear", {cut.hz, cut.input, 0}, undo ? "Undo" : "Monitor path bypassed or changed");
            publish({}, now);
            detector.reset();
            seenReset = reset; seenEpoch = now; undo = false;
        }
        feed.pop([&](const al::howl::Window& f) {
            if (mode.load() != Watch || f.epoch != now || now == startEpoch || f.watch != watch.load()) return;
            if ((watched += f.size / f.rate) >= 10) {
                say("{\"ev\":\"howl\",\"session\":" + std::to_string(session) + ",\"action\":\"time\",\"seconds\":" + jnum(watched) + "}");
                watched = 0;
            }
            detector.run(f, memory, [&](al::howl::Event event) {
                using al::howl::Action;
                if (epoch.load(std::memory_order_acquire) != now) return;
                switch (event.action) {
                    case Action::Warn: report("warn", event.cut, "Narrow tone on input and speakers"); break;
                    case Action::Cut:
                        if (std::none_of(memory.hz.begin(), memory.hz.end(), [&](float hz) { return std::abs(hz - event.cut.hz) < 6; })) {
                            std::rotate(memory.hz.begin(), memory.hz.begin() + 1, memory.hz.end());
                            memory.hz.back() = event.cut.hz;
                        }
                        report("cut", event.cut, "Tone fell during monitor gain check");
                        break;
                    case Action::Deepen: report("cut", event.cut, "Tone kept growing"); break;
                    case Action::Release: report("release", event.cut, "Tone settled"); break;
                    case Action::Return: report("cut", event.cut, "Tone returned. Holding longer"); break;
                    case Action::Would: report("would", event.cut, "Only watching. Nothing changed"); break;
                }
            });
            publish(detector.settings(), now);
        });
    }
} HG;

static std::string howlCommand(const Msg& m) {
    const std::string action = m.str("action");
    if (action == "recording") {
        HG.recording.store(m.flag("on"), std::memory_order_release);
        return "\"ok\":true";
    }
    if (action == "start") {
        // Device changes take these locks in this order too.
        std::lock_guard<std::mutex> device(E.devLock);
        const std::string uid = m.str("output");
        const uint32_t dev = E.dev.load();
        const double session = m.num("session", 0), pair = m.num("pair", -1);
        if (!E.isOpen || uid.empty() || !dev || !(session > 0 && session <= UINT32_MAX) ||
            !(pair >= 0 && pair <= 31)) return "\"ok\":false,\"error\":\"Choose an open speaker output\"";
        const DeviceInfo out = deviceInfo(dev);
        if (out.uid != uid || al::outFirst(out.outChannels) != pair * 2)
            return "\"ok\":false,\"error\":\"Speaker output changed\"";
        al::howl::Memory memory;
        JValue list; std::string err;
        if (parseJson(m.str("frequencies"), list, err) && list.t == JValue::Array) {
            for (size_t i = 0; i < std::min(list.a.size(), memory.hz.size()); ++i) {
                const double hz = list.a[i].num(0);
                if (hz >= 120 && hz <= 9000) memory.hz[i] = static_cast<float>(hz);
            }
        }
        std::lock_guard<std::mutex> lock(HG.control);
        HG.session = static_cast<uint32_t>(session);
        HG.memory = memory;
        HG.startEpoch = HG.epoch.load(std::memory_order_acquire);
        HG.publish({}, 0);
        HG.detector.reset();
        HG.cutting.store(m.flag("cut"), std::memory_order_release);
        HG.detector.watchOnly = !HG.cutting.load();
        HG.watched = 0;
        HG.deviceClosed = false;
        ++HG.reset;
        HG.config.fetch_add(1, std::memory_order_release);
        HG.mode.store(HowlGuard::Watch, std::memory_order_release);
        return "\"ok\":true";
    }
    std::lock_guard<std::mutex> lock(HG.control);
    if (action == "stop") {
        HG.mode = HowlGuard::Off;
        HG.publish({}, 0);
        ++HG.reset;
        HG.needsMeasure.store(true, std::memory_order_release);
    } else if (HG.mode.load() == HowlGuard::Off) {
        return "\"ok\":false,\"error\":\"Howl guard is off\"";
    } else if (action == "mode") {
        const bool cut = m.flag("cut");
        HG.cutting.store(cut, std::memory_order_release);
        HG.detector.watchOnly = !cut;
        HG.publish({}, 0);
        ++HG.reset;  // the meter thread drops what it holds and says so
    } else if (action == "freeze" || action == "resume") {
        HG.detector.forgetEvidence();
        const uint32_t epoch = HG.epoch.load(std::memory_order_acquire);
        if (HG.seenEpoch == epoch && HG.seenReset == HG.reset) HG.publish(HG.detector.settings(), epoch);
        HG.watch.fetch_add(1, std::memory_order_release);
        HG.mode = action == "freeze" ? HowlGuard::Freeze : HowlGuard::Watch;
    } else if (action == "undo") {
        HG.mode = HowlGuard::Freeze;
        HG.undo = true;
        HG.publish({}, 0);
        ++HG.reset;
    } else return "\"ok\":false,\"error\":\"Unknown howl guard action\"";
    return "\"ok\":true";
}
