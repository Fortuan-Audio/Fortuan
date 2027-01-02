// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Speaker calibration uses the room worker and input stream, with the probe sent to a physical output after spreading.
static std::string speakerRoomStatus() {
    std::lock_guard<std::mutex> g(NPK.m);
    std::string s = std::string("\"ok\":true,\"frozen\":") + tf(NPK.frozen) + ",\"measuring\":" + tf(NPK.calibrating.load()) +
        ",\"canUndo\":" + tf(NPK.canUndo) + ",\"curves\":[";
    bool comma = false;
    for (const auto& p : NPK.correction.profiles) {
        s += std::string(comma ? "," : "") + "{\"id\":" + jstr(p.key.id) + ",\"uid\":" + jstr(p.key.uid) +
            ",\"ch\":" + std::to_string(p.key.ch) + ",\"bells\":[";
        for (size_t i = 0; i < p.cuts.size(); ++i) {
            const auto& b = p.cuts[i];
            s += std::string(i ? ",[" : "[") + jnum(b.hz) + "," + jnum(b.db) + "," + jnum(b.q) + "]";
        }
        s += "]}";
        comma = true;
    }
    const auto& bass = NPK.correction.bass;
    s += "],\"bass\":{\"from\":" + jstr(bass.from.id) + ",\"to\":" + jstr(bass.to.id) +
        ",\"hz\":" + jnum(bass.hz) + "},\"changes\":[";
    comma = false;
    for (const auto& c : NPK.changes) {
        s += std::string(comma ? "," : "") + "{\"timeMs\":" + std::to_string(c.time) + ",\"reason\":" + jstr(c.reason) + ",\"ids\":[";
        for (size_t i = 0; i < c.ids.size(); ++i) s += std::string(i ? "," : "") + jstr(c.ids[i]);
        s += "]}";
        comma = true;
    }
    return s + "]";
}

static std::string speakerRoomMeasure(const Msg& m) {
    using Cards = al::np::Cards;
    const double db = m.num("db", -24);
    al::room::Plan plan;
    plan.speakers = 1;
    plan.seconds = std::round(m.num("sec", 2) * 20) / 20;
    if (!(db >= -60 && db <= -20 && plan.seconds >= 2 && plan.seconds <= 4))
        return "\"ok\":false,\"error\":\"db is -60 to -20, sec is 2 to 4\"";
    if (E.recArmed.load() || E.recRun.load() || E.bouncing.load())
        return "\"ok\":false,\"error\":\"recording or exporting\"";
    if (!E.isOpen.load()) return "\"ok\":false,\"error\":\"no output is open\"";
    if (NPX.working.load() || NPW.working.load() || NPK.working.load())
        return "\"ok\":false,\"error\":\"it is measuring already\"";

    struct Target { int slot; Cards::SpeakerKey key; double rate, lo, hi; };
    std::vector<Target> targets;
    const std::string id = m.str("id");
    uint64_t layout;
    const double outRate = E.rate.load();
    if (!(outRate >= 8000 && outRate <= 192000))
        return "\"ok\":false,\"error\":\"choose an output with a rate from 8 to 192 kHz\"";
    const double lead = (NPQ.leadFrames() + E.cbFrames.load()) / outRate;
    double settle = 0.5;
    {
        std::lock_guard<std::mutex> g(NPK.m);
        if (NPK.frozen) return "\"ok\":false,\"error\":\"speaker curves are frozen\"";
        layout = NPK.layout.load();
        for (size_t i = 0; i < NPK.speakers.size(); ++i) {
            const auto& p = NPK.speakers[i];
            if (p.card < 0) continue;
            const auto* card = p.card == 0 ? nullptr : NPK.cards[(size_t)p.card - 1].get();
            const double delay = card ? card->follow.lag.load() + card->block : NPK.leadFrames() / outRate;
            settle = std::max(settle, lead + p.ms / 1000 + delay + 0.02);
            if (!id.empty() && p.id != id) continue;
            if (NPK.speakersOn(p.card, p.ch) != 1) return "\"ok\":false,\"error\":\"give each measured speaker its own output\"";
            if (card && card->follow.state.load() != al::follow::Follower::inStep)
                return "\"ok\":false,\"error\":\"wait for the speaker card to find the clock\"";
            targets.push_back({(int)i, NPK.key(p), card ? card->rate : outRate, p.lo, p.hi});
        }
    }
    if (targets.empty() || targets.size() > (size_t)al::room::kMostSpeakers)
        return "\"ok\":false,\"error\":\"choose one to eight playing speakers\"";

    NPW.waited = true;
    roomFree();
    NPW.waited = false;
    const std::string err = roomInput(m);
    if (!err.empty()) return err;
    const double inRate = E.input.rate, channel = m.num("ch", 0);
    if (!inCard() || !(channel >= 0 && channel < E.input.channels && std::floor(channel) == channel) ||
        !(inRate >= 8000 && inRate <= 192000)) {
        if (gRoomOpened.exchange(false)) inputIdle();
        return "\"ok\":false,\"error\":\"choose a microphone channel with a rate from 8 to 192 kHz\"";
    }
    const int ch = (int)channel;
    const uint64_t inputEpoch = gInputEpoch.load();
    if (E.playing.load()) E.stopReq = true;
    NPK.find(-1, 0, 0);
    NPK.cancel = false;
    NPK.working = true;
    NPK.sweepLayout = layout;
    NPK.sweep(-1);
    NPK.songStopped = false;
    NPK.calibrating = true;
    gRoomThread = std::thread([targets, plan, db, layout, inRate, outRate, inputEpoch, ch, settle] {
        auto held = [&] {
            return NPK.cancel.load() || NPK.layout.load() != layout || E.rate.load() != outRate ||
                !E.isOpen.load() || !E.inOn.load() || gInputEpoch.load() != inputEpoch || E.recArmed.load() || E.recRun.load() || E.bouncing.load();
        };
        const auto pause = [] { std::this_thread::sleep_for(std::chrono::milliseconds(10)); };
        for (int i = 0; i < 50 && !held() && !NPK.songStopped.load(std::memory_order_acquire); ++i) pause();
        const bool stopped = NPK.songStopped.load(std::memory_order_acquire) && !E.playing.load();
        if (stopped) {
            // Let the stopped song drain through the speaker delays before selecting the probe path.
            for (int i = 0; i < (int)std::ceil(settle * 100) && !held() && !E.playing.load(); ++i) pause();
            if (!held() && !E.playing.load()) NPK.sweeping = true;
        }
        std::vector<Cards::Profile> profiles;
        std::string reason, failed;
        for (const Target& target : targets) {
            if (!NPK.sweeping.load() || held() || E.playing.load()) break;
            failed = target.key.id;
            auto probe = plan;
            probe.top = al::room::topHz(target.rate);
            probe.tickRate = target.rate;
            probe.partFrom = target.lo;
            probe.partTo = target.hi;
            NPW.arm(outRate, inRate, ch, std::pow(10.0, db / 20), probe, false);
            NPK.sweep(target.slot);
            for (int i = 0; i < (int)((plan.length() + 2) * 100) && !held() && !E.playing.load() && !NPW.done(); ++i) pause();
            const bool full = NPW.done();
            NPK.sweep(-1);
            NPW.disarm();
            if (held() || E.playing.load()) break;
            if (!full) { reason = "microphone capture timed out"; break; }
            const auto spot = NPW.measure();
            if (!al::np::speakerCoherent(spot)) { reason = "microphone did not match the probe"; break; }
            profiles.push_back({target.key, al::np::fitSpeaker(spot, std::min({inRate, outRate, target.rate}), target.lo, target.hi)});
            failed.clear();
        }
        // Keep ownership until the command lock is available. The next command must see either the entire batch or none.
        bool applied = false;
        while (!gRoomQuit.load()) {
            std::unique_lock<std::mutex> command(E.cmdM, std::try_to_lock);
            if (!command.owns_lock()) { pause(); continue; }
            {
                std::lock_guard<std::mutex> g(NPK.m);
                if (profiles.size() == targets.size() && !held() && !E.playing.load() && !NPK.frozen) {
                    auto next = NPK.correction;
                    std::vector<std::string> ids;
                    for (auto& profile : profiles) {
                        auto& all = next.profiles;
                        all.erase(std::remove_if(all.begin(), all.end(), [&](const auto& p) { return p.key == profile.key; }), all.end());
                        ids.push_back(profile.key.id);
                        profile.revision = ++NPK.revision;
                        all.push_back(std::move(profile));
                    }
                    NPK.apply(std::move(next), "coherent microphone sweep", ids);
                    applied = true;
                }
            }
            if (gRoomOpened.exchange(false)) inputIdle();
            break;
        }
        NPK.sweeping = false;
        NPK.calibrating = false;
        NPK.working = false;
        if (!gRoomQuit.load()) say(std::string("{\"ev\":\"speakerroom\",\"ok\":") + tf(applied) +
            ",\"id\":" + jstr(applied ? "" : failed) + ",\"reason\":" +
            jstr(applied ? "coherent microphone sweep" : reason.empty() ? "calibration held" : reason) + "}");
    });
    return "\"ok\":true,\"seconds\":" + jnum(targets.size() * plan.length() + settle);
}

// {"action":"set","curves":"[{\"id\":..,\"bells\":[[hz,dB,q],...]},...]"}: the curves of an earlier measurement, for the outputs these
// speakers have now. What may be set is what a measurement may find: cuts of at most 3 dB, 6 dB together. An empty list: none
static std::string speakerRoomSet(const Msg& m) {   // NPK.m is held
    JValue list; std::string err;
    if (!parseJson(m.str("curves"), list, err) || list.t != JValue::Array) return "\"ok\":false,\"error\":\"curves: a list of {id, bells}\"";
    std::vector<al::np::Cards::Profile> profiles; std::vector<std::string> ids;
    for (const auto& x : list.a) {
        const JValue *id = x.get("id"), *bells = x.get("bells");
        if (!id || !bells || bells->t != JValue::Array || bells->a.size() > 6) return "\"ok\":false,\"error\":\"a curve has an id and up to 6 bells\"";
        const al::np::Cards::Speaker* who = nullptr;
        for (const auto& s : NPK.speakers) if (s.id == id->s) who = &s;
        if (!who) return "\"ok\":false,\"error\":\"no such speaker\"";
        al::np::Cards::Profile p; p.key = NPK.key(*who); double all = 0;
        for (const auto& b : bells->a) {
            if (b.t != JValue::Array || b.a.size() != 3) return "\"ok\":false,\"error\":\"a bell is [Hz, dB, Q]\"";
            al::room::Bell q; q.hz = b.a[0].num(0); q.db = b.a[1].num(9); q.q = b.a[2].num(0); all -= q.db;
            if (!(q.hz >= 20 && q.hz <= 20000 && q.db >= -3.001 && q.db <= 0 && q.q >= 0.1 && q.q <= 20)) return "\"ok\":false,\"error\":\"a bell cuts up to 3 dB between 20 Hz and 20 kHz, Q 0.1 to 20\"";
            p.cuts.push_back(q);
        }
        if (all > 6.01) return "\"ok\":false,\"error\":\"cuts of more than 6 dB together\"";
        p.revision = ++NPK.revision; ids.push_back(p.key.id); profiles.push_back(std::move(p));
    }
    auto next = NPK.correction; next.profiles = std::move(profiles);
    NPK.apply(std::move(next), "set from your setup", ids);
    return "";
}

static std::string speakerRoomCmd(const Msg& m) {
    const std::string action = m.has("action") ? m.str("action") : "status";
    if (action == "status") return speakerRoomStatus();
    if (action == "measure") return speakerRoomMeasure(m);
    if (action == "stop") {
        if (NPK.calibrating.load()) NPK.cancel = true;
        return "\"ok\":true";
    }
    {
        std::lock_guard<std::mutex> g(NPK.m);
        if (action == "freeze") {
            const bool frozen = m.flag("on");
            if (frozen && NPK.calibrating.load()) NPK.cancel = true;
            if (NPK.frozen != frozen) {
                NPK.frozen = frozen;
                NPK.change(frozen ? "freeze speaker curves" : "unfreeze speaker curves");
            }
        } else {
            if (NPK.calibrating.load() || E.recRun.load() || E.recArmed.load() || E.bouncing.load())
                return "\"ok\":false,\"error\":\"speaker calibration, recording or export in progress\"";
            if (NPK.frozen) return "\"ok\":false,\"error\":\"speaker curves are frozen\"";
            if (action == "undo") {
                if (!NPK.canUndo) return "\"ok\":false,\"error\":\"no correction change to undo\"";
                NPK.undo();
            } else if (action == "set") {
                if (const std::string e = speakerRoomSet(m); !e.empty()) return e;
            } else if (action == "clear") {
                if (!NPK.correction.profiles.empty() || NPK.correction.bass.hz > 0) {
                    std::vector<std::string> ids;
                    for (const auto& p : NPK.correction.profiles) ids.push_back(p.key.id);
                    if (NPK.correction.bass.hz > 0) {
                        ids.push_back(NPK.correction.bass.from.id);
                        ids.push_back(NPK.correction.bass.to.id);
                    }
                    std::sort(ids.begin(), ids.end());
                    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
                    NPK.apply({}, "clear speaker correction", ids);
                }
            } else if (action == "bass") {
                const double hz = m.num("hz", 0);
                if (!(hz == 0 || (hz >= 40 && hz <= 150))) return "\"ok\":false,\"error\":\"bass crossover is 40 to 150 Hz, or 0 to clear\"";
                al::np::Cards::BassRoute bass;
                if (hz > 0) {
                    const al::np::Cards::Speaker* from = nullptr;
                    const al::np::Cards::Speaker* to = nullptr;
                    const auto fromId = m.str("from"), toId = m.str("to");
                    for (const auto& s : NPK.speakers) {
                        if (s.id == fromId) from = &s;
                        if (s.id == toId) to = &s;
                    }
                    if (!from || !to || from->card < 0 || from->card != to->card || from->ch == to->ch ||
                        NPK.speakersOn(from->card, from->ch) != 1 || NPK.speakersOn(to->card, to->ch) != 1)
                        return "\"ok\":false,\"error\":\"choose two separate outputs on one playing card\"";
                    bass = {NPK.key(*from), NPK.key(*to), hz};
                }
                if (hz > 0 || NPK.correction.bass.hz > 0) {
                    const auto& changed = hz > 0 ? bass : NPK.correction.bass;
                    const std::vector<std::string> ids{changed.from.id, changed.to.id};
                    auto next = NPK.correction;
                    next.bass = std::move(bass);
                    NPK.apply(std::move(next), hz > 0 ? "route bass to larger speaker" : "clear bass routing", ids);
                }
            } else return "\"ok\":false,\"error\":\"unknown speaker room action\"";
        }
    }
    return speakerRoomStatus();
}
