// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// A microphone that listens along during a show (dsp/al_showwatch.h; docs/native-ui/listening-mic.md). It only says what it finds.
//   {"cmd":"showwatch","on":true[,"uid":input][,"ch":0..][,"check":"[[dB,sure],...]"]}: starts; check = an earlier soundcheck
//   {"cmd":"showwatch","action":"check"}: how it sounds now is the soundcheck, {"cmd":"showwatch","action":"same"}: the microphone stands
//     where it stood after all; {"cmd":"showwatch","on":false}: ends
//   {"ev":"showwatch","state":"silent"|"finding"|"watching"|"unsure"|"resting"|"gone","late":ms,"share":0..1,"peak":dB,"moved":b,
//     "compares":b,"level":dB,"bands":[dB or null, 22 of them],"warnings":[{"id","db","hz"}],"fresh":[the same, what just came],
//     "check":[[dB,sure],...] once, after "action":"check"; "more": the same list, when a later song added pitches}: every second. resting = something else is measured. gone = no microphone any more, it has ended
static void showWatchRun() {
    using namespace al::show;
    const double rate = E.rate.load(); Listener ear(rate); Watchman man; Learner learner; Heard h; double counted = 0; uint64_t o = SWT.ow.load(), i = SWT.iw.load(); double part = 0;
    const uint64_t epoch0 = gInputEpoch.load(); uint64_t epoch = epoch0; int still = 0; bool rested = false; std::string ended;
    std::vector<float> a, b, c; auto next = std::chrono::steady_clock::now();
    for (int k = 0; !SWT.quit.load(); k++) {
        next += std::chrono::milliseconds(250);
        while (!SWT.quit.load() && std::chrono::steady_clock::now() < next) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (!E.inOn.load() || !E.isOpen.load() || E.rate.load() != rate) { if (++still > 8) { ended = E.rate.load() != rate ? "the output runs at another rate" : "no microphone"; break; } ear.gap(); o = SWT.ow.load(); i = SWT.iw.load(); continue; }
        const bool rests = NPW.on() || NPW.working.load() || NPX.working.load() || NPK.working.load();   // a sweep is no song
        const double step = E.input.rate / rate;                   // the microphone's samples for one of the output's
        const uint64_t ow = SWT.ow.load(std::memory_order_acquire), iw = SWT.iw.load(std::memory_order_acquire);
        const double lo = (double)(ow - o), li = (double)(iw - i) / step; still = iw == i ? still + 1 : 0;
        if (still > 8) { ended = "no microphone"; break; }
        if (rests || rested || epoch != gInputEpoch.load() || std::fabs(lo - li) > .35 * rate || ow - o > al::np::ShowWatch::SIZE / 2 || iw - i > al::np::ShowWatch::SIZE / 2) {
            epoch = gInputEpoch.load(); rested = rests; ear.gap(); o = ow; i = iw; part = 0;
        } else {
            const size_t n = (size_t)std::max(0.0, std::floor(std::min(lo, li)) - 2); a.resize(n); b.resize(n); c.resize(n);
            for (size_t q = 0; q < n; q++) {
                const size_t z = (size_t)((o + q) & (al::np::ShowWatch::SIZE - 1)); a[q] = SWT.l[z]; b[q] = SWT.r[z];
                const double at = part + (double)q * step; const uint64_t w = i + (uint64_t)at; const float f = (float)(at - std::floor(at)), x = SWT.m[(size_t)(w & (al::np::ShowWatch::SIZE - 1))];
                c[q] = f == 0 ? x : x + (SWT.m[(size_t)((w + 1) & (al::np::ShowWatch::SIZE - 1))] - x) * f;
            }
            o += n; const double at = part + (double)n * step; i += (uint64_t)at; part = at - std::floor(at);
            ear.feed(a.data(), b.data(), c.data(), n);
        }
        if (k % 4 != 3) continue;
        h = ear.look(); std::string took;
        if (SWT.same.exchange(false)) { ear.forgetMoved(); h.moved = false; }
        Check check;
        const auto listed = [](const Check& x) { std::string s = "["; for (int q = 0; q < kBands; q++) s += (q ? ",[" : "[") + jnum(std::round(x.level[q] * 100) / 100) + (x.sure[q] ? ",1]" : ",0]"); return s + "]"; };
        if (SWT.take.load() && h.state == Heard::Watching && h.seconds >= 8) {   // enough sound since it began to count
            SWT.take = false; ear.forgetMoved(); h.moved = false; man.reset(); learner.reset(); check.ok = true;
            for (int q = 0; q < kBands; q++) { check.level[q] = h.level[q]; check.sure[q] = h.sure[q]; }
            took = ",\"check\":" + listed(check); std::lock_guard<std::mutex> g(SWT.cm); SWT.check = check;
        } else { std::lock_guard<std::mutex> g(SWT.cm); check = SWT.check; }
        const Differs d = h.moved ? Differs() : differs(h, check); std::vector<Warning> fresh;
        const std::vector<Warning> now = man.look(d, std::max(0.0, h.seconds < counted ? 0 : h.seconds - counted), &fresh);
        if (check.ok && learner.look(check, h, d, now.empty() && !h.moved, std::max(0.0, h.seconds - counted))) { took += ",\"more\":" + listed(check); std::lock_guard<std::mutex> g(SWT.cm); if (!SWT.take.load()) SWT.check = check; }
        counted = h.seconds;
        const auto list = [](const std::vector<Warning>& v) { std::string s = "["; for (size_t q = 0; q < v.size(); q++) s += std::string(q ? "," : "") + "{\"id\":" + jstr(v[q].id) + ",\"db\":" + jnum(std::round(v[q].db * 10) / 10) + ",\"hz\":" + jnum(std::round(v[q].hz)) + "}"; return s + "]"; };
        static const char* const names[] = {"silent", "finding", "watching", "unsure"};
        std::string s = std::string("{\"ev\":\"showwatch\",\"state\":\"") + (rests ? "resting" : names[h.state]) + "\",\"late\":" + jnum(std::round(h.lateMs * 10) / 10) + ",\"share\":" + jnum(std::round(h.share * 100) / 100) + ",\"peak\":" + jnum(dbOf(SWT.peak.exchange(0)))
            + ",\"moved\":" + tf(h.moved) + ",\"waits\":" + tf(SWT.take.load()) + ",\"compares\":" + tf(d.ok) + ",\"level\":" + jnum(std::round(d.level * 10) / 10) + ",\"bands\":[";
        for (int q = 0; q < kBands; q++) s += std::string(q ? "," : "") + (d.ok && d.sure[q] ? jnum(std::round(d.off[q] * 10) / 10) : std::string("null"));
        say(s + "],\"warnings\":" + list(now) + ",\"fresh\":" + list(fresh) + took + "}");
    }
    SWT.on = false; (void)epoch0;
    while (!SWT.quit.load()) {                                     // the input it opened closes again, unless someone else needs it by now
        std::unique_lock<std::mutex> g(E.cmdM, std::try_to_lock); if (!g.owns_lock()) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); continue; }
        inputIdle(); break;
    }
    if (!ended.empty()) say("{\"ev\":\"showwatch\",\"state\":\"gone\",\"error\":" + jstr(ended) + "}");
}
static std::string showWatchCmd(const Msg& m) {
    const std::string action = m.str("action");
    if (action == "check") { if (!SWT.on.load()) return "\"ok\":false,\"error\":\"it does not listen\""; SWT.take = true; return "\"ok\":true"; }
    if (action == "same") { SWT.same = true; return "\"ok\":true"; }
    if (!m.flag("on")) { const bool was = SWT.on.exchange(false); SWT.end(); if (was) inputIdle(); return "\"ok\":true,\"on\":false"; }
    if (!E.isOpen.load()) return "\"ok\":false,\"error\":\"no output is open\"";
    if (NPX.working.load() || NPW.working.load() || NPK.working.load()) return "\"ok\":false,\"error\":\"it is measuring\"";
    al::show::Check check;
    if (m.has("check")) {
        JValue a; std::string err; if (!parseJson(m.str("check"), a, err) || a.t != JValue::Array || a.a.size() != (size_t)al::show::kBands) return "\"ok\":false,\"error\":\"check: 22 of [dB, sure]\"";
        for (size_t b = 0; b < a.a.size(); b++) { const JValue& q = a.a[b]; if (q.t != JValue::Array || q.a.size() != 2 || !(std::fabs(q.a[0].num(999)) <= 200)) return "\"ok\":false,\"error\":\"check: 22 of [dB, sure]\""; check.level[b] = q.a[0].num(); check.sure[b] = q.a[1].num() != 0; }
        check.ok = true;
    }
    SWT.on = false; SWT.end();
    if (const std::string err = roomInput(m); !err.empty()) return err;
    if (!(E.input.rate >= 16000)) { inputIdle(); return "\"ok\":false,\"error\":\"this microphone runs below 16 kHz\""; }
    gRoomOpened = false;                                           // it stays open: inputIdle() knows who listens
    for (auto* v : {&SWT.l, &SWT.r, &SWT.m}) v->assign((size_t)al::np::ShowWatch::SIZE, 0.f);
    { std::lock_guard<std::mutex> g(SWT.cm); SWT.check = check; }
    SWT.ch = (int)std::clamp(m.num("ch", 0), 0.0, 63.0); SWT.peak = 0; SWT.take = SWT.same = false; SWT.on.store(true, std::memory_order_release);
    SWT.th = std::thread(showWatchRun);
    return "\"ok\":true,\"on\":true";
}
